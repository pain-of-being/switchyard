// What a spectator of a Canyon AI battle sees on top of the free camera or a watched cockpit (FRangeBattleSpectator):
// a team marker over every mech, the two team rosters, the match clock, the selected mech's panel and the control hints.
#include "RangeHUD.h"

#include "CollisionQueryParams.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "RangeBattleSpectator.h"
#include "RangeCanyonBattle.h"
#include "RangePilotSystems.h"
#include "RangeWalker.h"

namespace
{
const FLinearColor WatchInk(.90f, .96f, .95f);
const FLinearColor WatchSoft(.60f, .72f, .73f);
const FLinearColor WatchPlate(.012f, .028f, .034f, .80f);
const FLinearColor WatchRail(.035f, .075f, .085f, .92f);
const FLinearColor WatchWarn(1.f, .62f, .16f);
const FLinearColor WatchLost(.98f, .16f, .15f);

FString WatchVariant(const ARangeWalker& Mech)
{
    return UTF8_TO_TCHAR(Mech.GetArsenal().GetLoadout().Chassis().StockLabel);
}

const TCHAR* WatchActivity(const ARangeWalker& Mech)
{
    const auto& S = Mech.GetSystems();
    if (Mech.GetDamageModel().IsMechDestroyed()) return TEXT("DESTROYED");
    if (Mech.IsHeatShutdown()) return TEXT("HEAT SHUTDOWN");
    if (!S.bGrounded) return S.bJets ? TEXT("AIRBORNE, JETS BURNING") : TEXT("AIRBORNE");
    return Mech.GetSpeed() > 100.f ? TEXT("ADVANCING") : Mech.GetSpeed() < -100.f ? TEXT("REVERSING") : TEXT("HOLDING");
}
}

void ARangeHUD::DrawBattleSpectator(const APlayerController& PC, const FRangeBattleSpectator& Watch)
{
    if (!Canvas || !GEngine || Canvas->ClipX <= 0 || Canvas->ClipY <= 0 || !Watch.IsDisplayOn()) return;
    Unit = RangeHudScale(Canvas->ClipX, Canvas->ClipY);
    const float W = Canvas->ClipX / Unit, H = Canvas->ClipY / Unit, X = W * .5f;
    const auto& Battle = Watch.GetBattle();
    const int32 SelectedSeat = Watch.GetSelectedSeat();
    const ARangeWalker* Chosen = Watch.GetSeat(SelectedSeat);
    const auto Outline = [this](const FBox2D& Box, const FLinearColor& Color, float Width)
    {
        Line(Box.Min.X, Box.Min.Y, Box.Max.X, Box.Min.Y, Color, Width);
        Line(Box.Max.X, Box.Min.Y, Box.Max.X, Box.Max.Y, Color, Width);
        Line(Box.Max.X, Box.Max.Y, Box.Min.X, Box.Max.Y, Color, Width);
        Line(Box.Min.X, Box.Max.Y, Box.Min.X, Box.Min.Y, Color, Width);
    };

    if (Watch.InCockpit())
    {
        // The seat's own cockpit display is already on screen. Say whose it is and how to leave.
        if (!Chosen) return;
        const FLinearColor Team = FRangeBattleSpectator::TeamColor(Watch.TeamOfSeat(SelectedSeat));
        Rect(X - 190, 84, 380, 34, WatchPlate);
        Rect(X - 190, 84, 380, 2, Team);
        CenteredLabel(FString::Printf(TEXT("WATCHING  %s  %s   /   %s"), *Watch.SeatTag(SelectedSeat), Chosen->GetChassisLabel(),
            FRangeBattleSpectator::TeamName(Watch.TeamOfSeat(SelectedSeat))), {X, 95}, Team, .80f);
        CenteredLabel(Watch.IsAlive(SelectedSeat) ? TEXT("F   free camera        Tab   next mech        F7   display")
                                              : TEXT("MECH DESTROYED   /   returning to the free camera"),
            {X, 109}, Watch.IsAlive(SelectedSeat) ? WatchSoft : WatchLost, .62f);
        return;
    }

    // Team markers: a coloured pointer, the seat and variant, and remaining health over every mech. One behind rock is dimmed.
    FVector Eye;
    FRotator Look;
    PC.GetPlayerViewPoint(Eye, Look);
    struct FMarker
    {
        int32 Seat;
        FBox2D Box;
        double Distance;
    };
    TArray<FMarker, TInlineAllocator<24>> Markers;
    for (int32 Seat = 0; Seat < Watch.SeatCount(); ++Seat)
    {
        FMarker Marker{Seat, FBox2D(ForceInit), 0.};
        if (!Watch.ScreenBox(PC, Seat, Marker.Box, Marker.Distance)) continue;
        Marker.Box.Min /= Unit;
        Marker.Box.Max /= Unit;
        if (Marker.Box.Max.X < -40 || Marker.Box.Min.X > W + 40 || Marker.Box.Max.Y < -40 || Marker.Box.Min.Y > H + 40) continue;
        Markers.Add(Marker);
    }
    // Nearer mechs keep the spot right above them; a name that would cover one already placed is lifted clear of it.
    Markers.Sort([](const FMarker& A, const FMarker& B) { return A.Distance < B.Distance; });
    TArray<FBox2D, TInlineAllocator<24>> Plates;
    for (const FMarker& Marker : Markers)
    {
        const ARangeWalker& Mech = *Watch.GetSeat(Marker.Seat);
        const bool bAlive = Watch.IsAlive(Marker.Seat), bChosen = Marker.Seat == SelectedSeat;
        const bool bBehindRock = GetWorld()->LineTraceTestByObjectType(Eye, Mech.GetRegionCenter(MechChassis::ERegion::Hull),
            FCollisionObjectQueryParams(ECC_WorldStatic));
        const float Alpha = !bAlive ? .42f : bBehindRock && !bChosen ? .58f : 1.f;
        const FLinearColor Team = FRangeBattleSpectator::TeamColor(Watch.TeamOfSeat(Marker.Seat)).CopyWithNewOpacity(Alpha);
        const float MX = Marker.Box.GetCenter().X, MY = Marker.Box.Min.Y - 4.f;
        const FString Name = Watch.SeatTag(Marker.Seat) + TEXT("  ") + (bAlive ? WatchVariant(Mech) : FString(TEXT("LOST")));
        const float Size = !bAlive ? .56f : Marker.Distance < 60000. ? .68f : .58f;
        float TextWidth = 0.f, TextHeight = 0.f;
        GetTextSize(Name, TextWidth, TextHeight, GEngine->GetMediumFont(), Size * Unit);
        const float HalfPlate = FMath::Max(TextWidth / Unit, 36.f) * .5f + 3.f, PlateHeight = bAlive ? 17.f : 11.f;
        float Lift = 0.f;
        FBox2D Plate(ForceInit);
        for (int32 Try = 0; Try < 12; ++Try, Lift += PlateHeight + 1.f)
        {
            Plate = FBox2D(FVector2D(MX - HalfPlate, MY - 9.f - PlateHeight - Lift), FVector2D(MX + HalfPlate, MY - 9.f - Lift));
            if (!Plates.ContainsByPredicate([&Plate](const FBox2D& Other) { return Other.Intersect(Plate); })) break;
        }
        Plates.Add(Plate);
        FillPoly({{MX - 5.f, MY - 8.f}, {MX + 5.f, MY - 8.f}, {MX, MY}}, Team);
        if (Lift > 0.f) Line(MX, MY - 8.f, MX, Plate.Max.Y, Team.CopyWithNewOpacity(.55f * Alpha), 1.f);
        CenteredLabel(Name, {MX, Plate.Min.Y + 5.5f},
            (bChosen ? WatchInk : FMath::Lerp(Team, WatchInk, .45f)).CopyWithNewOpacity(Alpha), Size);
        if (bAlive)
        {
            const float Health = FMath::Clamp(Integrity(Mech) / 100.f, 0.f, 1.f);
            Rect(MX - 18, Plate.Max.Y - 4.5f, 36, 3.5f, WatchPlate.CopyWithNewOpacity(.85f * Alpha));
            Rect(MX - 17.5f, Plate.Max.Y - 4.f, 35 * Health, 2.5f, Team);
        }
        if (bChosen)
        {
            // Corner brackets around the selected mech.
            const FBox2D B = Marker.Box.ExpandBy(4.);
            const double Arm = FMath::Clamp(B.GetSize().X * .28, 4., 16.);
            for (const double SX : {-1., 1.})
                for (const double SY : {-1., 1.})
                {
                    const FVector2D Corner(SX < 0 ? B.Min.X : B.Max.X, SY < 0 ? B.Min.Y : B.Max.Y);
                    Line(Corner, Corner - FVector2D(SX * Arm, 0.), WatchInk, 1.5f);
                    Line(Corner, Corner - FVector2D(0., SY * Arm), WatchInk, 1.5f);
                }
        }
    }

    // Match clock and survivors.
    const int32 Seconds = Battle.SecondsLeft();
    Rect(X - 92, 6, 184, 30, WatchPlate);
    CenteredLabel(FString::Printf(TEXT("%02d:%02d"), Seconds / 60, Seconds % 60), {X, 21}, WatchInk, 1.0f);
    for (int32 Team = 0; Team < 2; ++Team)
    {
        const float Side = Team == 0 ? -1.f : 1.f;
        const FLinearColor Ink = FRangeBattleSpectator::TeamColor(Team);
        Rect(Team == 0 ? X - 92 : X + 89, 6, 3, 30, Ink);
        CenteredLabel(Team == 0 ? TEXT("A") : TEXT("B"), {X + Side * 76, 21}, Ink, .86f);
        CenteredLabel(FString::FromInt(Battle.Survivors(Team)), {X + Side * 52, 21}, Ink, 1.15f);
    }
    if (Battle.IsFinished()) CenteredLabel(Battle.GetResult(), {X, 52}, WatchInk, 1.3f);

    // Rosters: one row per seat, in the rectangles a released pointer can click.
    for (int32 Seat = 0; Seat < Watch.SeatCount(); ++Seat)
    {
        const ARangeWalker* Mech = Watch.GetSeat(Seat);
        if (!Mech) continue;
        const FBox2D Row = Watch.RosterRow(Seat, W);
        const bool bAlive = Watch.IsAlive(Seat);
        const float L = Row.Min.X, T = Row.Min.Y, Fade = bAlive ? 1.f : .45f;
        const FLinearColor Team = FRangeBattleSpectator::TeamColor(Watch.TeamOfSeat(Seat)).CopyWithNewOpacity(Fade);
        Rect(L, T, Row.GetSize().X, Row.GetSize().Y, Seat == SelectedSeat ? WatchRail : WatchPlate);
        Rect(L, T, 3, Row.GetSize().Y, Team);
        Label(Watch.SeatTag(Seat), L + 7, T + 1, Team, .66f);
        const bool bHasJets = Mech->HasJumpJets();
        FittedLabel(WatchVariant(*Mech), L + 27, T + 1, bHasJets ? 61 : 76, WatchInk.CopyWithNewOpacity(Fade), .66f);
        if (bHasJets) Label(TEXT("JJ"), L + 91, T + 1, WatchWarn.CopyWithNewOpacity(Fade), .59f);
        if (bAlive)
        {
            const float Health = FMath::Clamp(Integrity(*Mech) / 100.f, 0.f, 1.f);
            Rect(L + 106, T + 4.5f, 26, 3.5f, FLinearColor(0.f, 0.f, 0.f, .55f));
            Rect(L + 106, T + 4.5f, 26 * Health, 3.5f, Team);
            Label(FString::Printf(TEXT("%.0f%%"), Health * 100.f), L + 136, T + 1, WatchInk, .62f);
        }
        else Label(TEXT("LOST"), L + 106, T + 1, WatchLost.CopyWithNewOpacity(.8f), .62f);
        if (Seat == SelectedSeat) Outline(Row, WatchInk, 1.f);
    }

    // The selected mech.
    if (Chosen)
    {
        const ARangeWalker& Mech = *Chosen;
        const int32 TeamIndex = Watch.TeamOfSeat(SelectedSeat);
        const FLinearColor Team = FRangeBattleSpectator::TeamColor(TeamIndex);
        const float PW = 292.f, L = W - 14.f - PW, T = Watch.RosterRow(Watch.SeatCount() - 1, W).Max.Y + 10.f;
        const auto& Fit = Mech.GetArsenal().GetLoadout();
        const auto& S = Mech.GetSystems();
        TGuardValue<bool> Palette(bInnerSphereHUD, Fit.Chassis().Technology == Armory::EFaction::InnerSphere);
        Rect(L, T, PW, 318, WatchPlate);
        Rect(L, T, PW, 3, Team);
        Label(FString::Printf(TEXT("%s   %s"), *Watch.SeatTag(SelectedSeat), FRangeBattleSpectator::TeamName(TeamIndex)), L + 10, T + 8, Team, .76f);
        Label(FString::Printf(TEXT("%d TONS"), Fit.Chassis().MaxTons), L + PW - 62, T + 8, WatchSoft, .66f);
        Label(Mech.HasJumpJets() ? FString::Printf(TEXT("JJ %.0f%%"), S.Fuel * 100.f) : FString(TEXT("NO JETS")),
            L + PW - 130, T + 8, WatchSoft, .66f);
        FittedLabel(Mech.GetChassisLabel(), L + 10, T + 21, PW - 20, WatchInk, 1.02f);
        FittedLabel(Watch.BuildName(SelectedSeat), L + 10, T + 41, PW - 20, WatchSoft, .66f);

        const bool bAlive = Watch.IsAlive(SelectedSeat);
        const float Heat = Mech.GetHeatFraction() * 100.f;
        Label(FString::Printf(TEXT("HEALTH %.0f%%"), bAlive ? Integrity(Mech) : 0.f), L + 10, T + 58, bAlive ? WatchInk : WatchLost, .70f);
        Label(FString::Printf(TEXT("HEAT %.0f%%"), Heat), L + 104, T + 58, Heat >= 85.f ? WatchWarn : WatchInk, .70f);
        Label(FString::Printf(TEXT("%.0f KPH"), FMath::Abs(Mech.GetSpeed()) * .036f), L + 190, T + 58, WatchInk, .70f);
        Label(WatchActivity(Mech), L + 10, T + 72, bAlive && !Mech.IsHeatShutdown() ? WatchSoft : WatchLost, .64f);
        Label(FString::Printf(TEXT("DAMAGE DEALT %.0f     KILLS %d"), S.DamageDealt, S.Kills), L + 138, T + 72, WatchSoft, .64f);
        const ARangeWalker* Target = bAlive ? Mech.GetSelectedContact() : nullptr;
        const int32 TargetSeat = Watch.SeatOf(Target);
        if (Target && TargetSeat != INDEX_NONE)
        {
            Label(TEXT("TARGET"), L + 10, T + 86, WatchSoft, .64f);
            Label(FString::Printf(TEXT("%s  %s   %.0f m"), *Watch.SeatTag(TargetSeat), *WatchVariant(*Target),
                FVector::Dist(Mech.GetActorLocation(), Target->GetActorLocation()) * .01), L + 52, T + 86,
                FRangeBattleSpectator::TeamColor(Watch.TeamOfSeat(TargetSeat)), .66f);
        }
        else Label(TEXT("TARGET   none"), L + 10, T + 86, WatchSoft, .64f);

        DrawArmorPair(Mech, {L + 58, T + 100}, 176.f, true);

        // Armour and structure by section.
        using MechChassis::ERegion;
        constexpr ERegion Order[] = {ERegion::Cockpit, ERegion::Hull, ERegion::LeftTorso, ERegion::RightTorso,
                                     ERegion::LeftArm, ERegion::RightArm, ERegion::LeftLeg, ERegion::RightLeg};
        const float TableTop = T + 204;
        Label(TEXT("SECTION"), L + 10, TableTop, WatchSoft, .58f);
        Label(TEXT("FRONT"), L + 104, TableTop, WatchSoft, .58f);
        Label(TEXT("REAR"), L + 166, TableTop, WatchSoft, .58f);
        Label(TEXT("STRUCTURE"), L + 222, TableTop, WatchSoft, .58f);
        const auto Points = [](float Current, float Max) { return FString::Printf(TEXT("%.0f/%.0f"), Current, Max); };
        const auto Ink = [](float Current, float Max) { return Current <= 0.f ? WatchLost : Current < Max ? WatchWarn : WatchInk; };
        int32 RowIndex = 0;
        for (const ERegion Region : Order)
        {
            const auto& Hp = Mech.GetDamageModel().GetHealth(Region);
            const auto& Def = MechChassis::GetRegionDefinition(Mech.GetDamageModel().Definition(), Region);
            const bool bRear = MechChassis::HasSeparateRearArmor(Region);
            const float Y = TableTop + 13 + RowIndex++ * 12.2f;
            Rect(L + 10, Y + 3, 3, 6, FLinearColor(ARangeWalker::GetInspectionColor(Region)));
            Label(SectionName(Region), L + 17, Y, Hp.Structure <= 0.f ? WatchLost : WatchInk, .62f);
            Label(Points(Hp.FrontArmor, Def.MaxFrontArmor()), L + 104, Y, Ink(Hp.FrontArmor, Def.MaxFrontArmor()), .62f);
            Label(bRear ? Points(Hp.RearArmor, Def.MaxRearArmor()) : FString(TEXT("-")), L + 166, Y,
                bRear ? Ink(Hp.RearArmor, Def.MaxRearArmor()) : WatchSoft, .62f);
            Label(Points(Hp.Structure, Def.MaxStructure), L + 222, Y, Ink(Hp.Structure, Def.MaxStructure), .62f);
        }
        DrawWeaponPanel(Mech, L + 2, T + 318 + 146);
    }

    // The crosshair a click selects with, while the pointer is captured.
    if (!Watch.IsPointerFree())
    {
        Line(X - 7, H * .5f, X - 2, H * .5f, WatchInk, 1.2f);
        Line(X + 2, H * .5f, X + 7, H * .5f, WatchInk, 1.2f);
        Line(X, H * .5f - 7, X, H * .5f - 2, WatchInk, 1.2f);
        Line(X, H * .5f + 2, X, H * .5f + 7, WatchInk, 1.2f);
    }

    // Controls.
    Rect(14, H - 48, 476, 34, WatchPlate);
    FittedLabel(TEXT("WASD  fly      Mouse  look      E / Q  up / down      Shift  fast      Esc  hangar"), 22, H - 45, 460, WatchSoft, .62f);
    FittedLabel(Watch.IsPointerFree()
            ? TEXT("Click  select a mech or roster row      Tab  next      F  cockpit view      P  recapture pointer      F7  display")
            : TEXT("Click  select under crosshair      Tab  next      F  cockpit view      P  release pointer      F7  display"),
        22, H - 31, 460, WatchInk, .62f);
}
