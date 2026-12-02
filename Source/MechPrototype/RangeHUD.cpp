#include "RangeHUD.h"
#include "RangeDuelWalker.h"
#include "RangeDuelController.h"
#include "RangeKeyBindings.h"
#include "RangeDuelGameState.h"
#include "GameFramework/PlayerState.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/ScopeExit.h"
#include "RangeArena.h"
#include "RangeBattleSpectator.h"
#include "RangeCanyonBattle.h"
#include "RangeGameMode.h"
#include "RangeWalker.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"

namespace
{
const FLinearColor TextWhite(.86f,.96f,.96f);
const FLinearColor Green(.22f,1.f,.64f);
const FLinearColor RackAmber(1.f,.55f,.12f);
const FLinearColor Fault(.98f,.12f,.13f);
constexpr int32 VisibleWeaponRows = 9;

FString GridCell(const ARangeWalker& Pilot, const ARangeArena* Arena)
{
    if (!Arena) return {};
    const FBox Bounds=Arena->GetSurveyBounds();
    const FVector Point=Pilot.GetActorLocation(), Span=Bounds.GetSize();
    if (Span.X<=0 || Span.Y<=0) return {};
    // Seven 500 m squares each way: rows lettered from the north, columns numbered from the west.
    const int32 Column=FMath::Clamp(FMath::FloorToInt((Point.Y-Bounds.Min.Y)*7./Span.Y),0,6);
    const int32 Row=FMath::Clamp(FMath::FloorToInt((Bounds.Max.X-Point.X)*7./Span.X),0,6);
    return FString::Printf(TEXT("%c%d"),TCHAR('A'+Row),Column+1);
}

}

const ARangeHUD::FCockpitPalette& ARangeHUD::CockpitPalette() const
{
    static const FCockpitPalette Clan{
        {.025f,.77f,.86f}, {.014f,.18f,.21f}, {.25f,.90f,.88f},
        {.008f,.047f,.055f,.67f}, {.06f,.48f,.53f,.90f}, {.22f,.74f,.78f,.83f}, {.018f,.13f,.14f,.80f},
        {.075f,.39f,.45f,.86f}, {.62f,.96f,.96f,.95f}
    };
    static const FCockpitPalette InnerSphere{
        {1.f,.69f,.24f}, {.29f,.14f,.025f}, {1.f,.75f,.39f},
        {.062f,.033f,.012f,.76f}, {.72f,.36f,.08f,.88f}, {.92f,.60f,.19f,.86f}, {.18f,.086f,.016f,.80f},
        {.22f,.10f,.028f,.90f}, {.42f,.22f,.055f,.95f}
    };
    return bInnerSphereHUD ? InnerSphere : Clan;
}

float ARangeHUD::Integrity(const ARangeWalker& Mech)
{
    return Mech.GetDamageModel().GetIntegrityPercent();
}

void ARangeHUD::DrawHUD()
{
    Super::DrawHUD();
    const auto* PC=GetOwningPlayerController();
    const auto* Pilot=PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
    // A spectator of a Canyon AI battle flies a free camera and owns no walker. The seat it watches from the cockpit is drawn
    // as the pilot, and the spectator's own display goes on top on every way out of this function.
    const FRangeBattleSpectator* Watching = PC && !Pilot ? FRangeBattleSpectator::Find(GetWorld()) : nullptr;
    if (Watching) Pilot = Watching->GetCockpitSubject();
    bWatchingCockpit = Watching && Pilot;
    ON_SCOPE_EXIT { if (Watching) DrawBattleSpectator(*PC, *Watching); };
    const auto* Duel = Cast<ARangeDuelWalker>(Pilot);
    const auto* Range = Duel ? nullptr : GetWorld()->GetAuthGameMode<ARangeGameMode>();
    if (!Canvas || !Pilot || (!Range && !Duel) || !GEngine || Canvas->ClipX<=0 || Canvas->ClipY<=0) return;

    bInnerSphereHUD = Pilot->GetArsenal().GetLoadout().Chassis().Technology == Armory::EFaction::InnerSphere;
    Unit=RangeHudScale(Canvas->ClipX,Canvas->ClipY);
    const float W=Canvas->ClipX/Unit,H=Canvas->ClipY/Unit,X=W*.5f;
    const auto& Systems=Pilot->GetSystems();
    if (!Pilot->InArtView() && !Systems.bThirdPerson && !Systems.bSpectator)
        DrawCockpitFrame(*PC,*Pilot,W,H);
    if (Systems.Page == ERangePage::Pause)
        Rect(0, 0, W, H, FLinearColor(0.f, .005f, .010f, .48f));
    if (Systems.Page == ERangePage::Controls)
    {
        DrawControls(*PC, Systems.HelpPage, W, H);
        return;
    }
    if (Range && DrawPilotDisplays(*PC,*Pilot,*Range,W,H)) return;

    if (Pilot->IsScopePanelShown()) DrawAdvancedZoom(*Pilot, X, H*.5f);
    DrawContacts(*PC,*Pilot,Range,W,H);
    DrawAim(*PC,*Pilot,Range,X,H*.5f);
    DrawIncomingDamage(*PC,*Pilot,X,H*.5f);
    if (Range) NavigationArena = Range->GetArena();
    else if (!NavigationArena.IsValid())
    {
        TActorIterator<ARangeArena> Arena(GetWorld());
        if (Arena) NavigationArena = *Arena;
    }
    DrawLance(*Pilot, Duel ? GetWorld()->GetGameState<ARangeDuelGameState>() : nullptr);
    if (Range) DrawSessionBar(*Pilot,X);
    if (Duel)
    {
        // The server's scoreboard: both pilots read the same attributed score, result and restart countdown.
        if (const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>())
        {
            CenteredLabel(Board->Headline(),{X,20},TextWhite,1.f);
            if (const FString Detail = Board->Detail(PC->GetPlayerState<APlayerState>()); !Detail.IsEmpty())
                CenteredLabel(Detail,{X,44},TextWhite,.78f);
            if (const auto* PilotController = Cast<ARangeDuelController>(PC))
            {
                const FString Notice = PilotController->BookmarkNotice();
                if (!Notice.IsEmpty()) CenteredLabel(Notice,{X,65},Green,.8f);
                else if (Board->GetRound() <= 1 && (!Board->IsPaired() || Systems.bTelemetry))
                    CenteredLabel(RangeKeyBindings::ActionLabel(TEXT("MarkExchange")) + TEXT("   Mark last 6 seconds"),{X,65},TextWhite,.72f);
            }
        }
    }
    if (const auto* Target = Pilot->GetSelectedContact(); Pilot->TracksContact(Target))
    {
        const double Scan = Pilot->GetTargetScanFraction();
        if (Scan >= 1.) DrawTargetPanel(*Target, Pilot->GetReadoutIntro(), W);
        else
        {
            const float Left = W - 153.f;
            const auto& Ink = CockpitPalette().Instrument;
            GlassPanel({{Left - 9.f, 9.f}, {W - 24.f, 9.f}, {W - 24.f, 33.f}, {Left - 9.f, 33.f}});
            FittedLabel(TEXT("SCANNING TARGET"), Left, 12.f, 116.f, Ink, .72f);
            Rect(Left, 25.f, 116.f, 2.f, CockpitPalette().SightEdge);
            Rect(Left, 25.f, 116.f * Scan, 2.f, Ink);
        }
    }

    const float L=X-433,T=H-151;
    GlassPanel({{L,T+17},{L+12,T+4},{L+150,T},{L+181,T+19},{L+207,T+99},
        {L+200,T+107},{L+168,T+111},{L+160,T+119},{L+24,T+129},{L+3,T+117},{L,T+85},{L+5,T+77}});
    DrawArmorPair(*Pilot,{L+17,T+15},177.f,false);
    CenteredLabel(Pilot->GetChassisLabel(),{L+97,T+113},TextWhite,.76f);
    DrawNavigation(*Pilot,Range,W,H);
    DrawWeaponPanel(*Pilot,X+248,H-35);
    if (Range && Pilot->ShowInspection())
        if (const auto* Subject=Pilot->GetSelectedContact() ? Pilot->GetSelectedContact() : Range->GetRangeTarget())
            DrawInspection(*Subject,W);
    if (Range) DrawPilotStatus(*PC,*Pilot,*Range,W,H);
}

void ARangeHUD::DrawLance(const ARangeWalker& Pilot, const ARangeDuelGameState* Teams)
{
    GlassPanel({{24,15},{46,2},{146,11},{164,23},{328,39},{335,46},{321,86},
        {312,92},{40,72},{31,63},{26,47}});
    Line(47,6,144,15,CockpitPalette().PanelHighlight,1.f);
    Label(TEXT("ALPHA LANCE"),51,9,Green,.74f);
    const auto* LocalPilot = Pilot.GetPlayerState();
    FString PilotName = LocalPilot && Teams ? LocalPilot->GetPlayerName() : FString(TEXT("Player"));
    if (const auto* Watch = bWatchingCockpit ? FRangeBattleSpectator::Find(GetWorld()) : nullptr)
        PilotName = Watch->SeatTag(Watch->GetSelectedSeat()) + TEXT("   AI PILOT");
    FittedLabel(PilotName,50,21,147,Green,.71f);
    int32 Row = 0;
    if (Teams && Teams->IsTeamMatch())
        for (int32 Seat = 0; Seat < ARangeDuelGameState::TeamSeats; ++Seat)
        {
            const auto* Ally = Teams->GetSeatPilot(Seat);
            if (Ally && Teams->AreAllies(LocalPilot, Ally))
            {
                FittedLabel(Ally->GetPlayerName(),49-Row,32+Row*10,147,Green,.68f);
                ++Row;
            }
        }
    const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    const auto* Battle = Range ? Range->GetCanyonBattle() : nullptr;
    if (Battle)
    {
        for (const auto* Wing : Battle->GetPilots())
        {
            if (!Wing || Wing == &Pilot || Battle->TeamOf(Wing) != Battle->TeamOf(&Pilot)) continue;
            FittedLabel(FString::Printf(TEXT("%s  %.0f%%"),Wing->GetChassisLabel(),Integrity(*Wing)),
                49-Row,32+Row*10,147,Green,.68f);
            if (++Row == 3) break;
        }
    }
    else if (!Teams)
        for (; Row < 3; ++Row) Label(TEXT("No player"),49-Row,32+Row*10,Green,.68f);
    FString ChassisCode = UTF8_TO_TCHAR(Pilot.GetArsenal().GetLoadout().Chassis().StockLabel);
    int32 Dash;
    if (ChassisCode.FindChar('-', Dash)) ChassisCode.LeftInline(Dash);
    FittedLabel(FString::Printf(TEXT("%s   %.0f%%   %s"),*ChassisCode,Integrity(Pilot),*GridCell(Pilot,NavigationArena.Get())),
        221,38,99,Green,.68f);
}

void ARangeHUD::DrawSessionBar(const ARangeWalker& Pilot, float X)
{
    for (const int Side : {-1,1})
    {
        TArray<FVector2D> Profile={{X+Side*295.,-3},{X+Side*218.,11},{X+Side*210.,21},
            {X+Side*136.,27},{X+Side*119.,9},{X+Side*32.,9},{X+Side*18.,17},{X,17},{X,-3}};
        for (int32 I=1;I<Profile.Num()-1;++I)
        {
            const auto A=Profile[I-1], B=Profile[I];
            FillPoly({{A.X,-4},{B.X,-4},B,A},FLinearColor(.005f,.011f,.014f,.93f));
            Line(A,B,CockpitPalette().PanelBorder,1.3f);
        }
    }
    GlassPanel({{X-82.,13},{X+82.,13},{X+86.,18},{X+86.,28},{X+80.,35},
        {X-80.,35},{X-86.,28},{X-86.,18}});
    const auto& S=Pilot.GetSystems();
    const auto* Range=GetWorld()->GetAuthGameMode<ARangeGameMode>();
    const auto* Battle=Range ? Range->GetCanyonBattle() : nullptr;
    const int32 Sec=Battle ? Battle->SecondsLeft() : FMath::Max(0,FMath::FloorToInt(S.Elapsed));
    if (Battle && Battle->IsFinished())
        CenteredLabel(Battle->GetResult(),{X,66},TextWhite,1.35f);
    CenteredLabel(FString::Printf(TEXT("%02d:%02d"),Sec/60,Sec%60),{X,7},TextWhite,.82f);
    CenteredLabel(FString::FromInt(Battle ? Battle->Survivors(0) : S.Kills),{X-56.,24},FLinearColor(.05f,.62f,1.f),1.0f);
    CenteredLabel(FString::FromInt(Battle ? Battle->Survivors(1) : S.IncomingHits),{X+56.,24},Fault,1.0f);
    // Stamped mech-head emblem between the two range tallies.
    FillPoly({{X-7.,22},{X-4.,20},{X+4.,20},{X+7.,22},{X+5.,28},
        {X+2.,28},{X,31},{X-2.,28},{X-5.,28}},FLinearColor(.53f,.70f,.70f));
    Line(X-4,24,X-1,25,FLinearColor(.022f,.037f,.039f),1.4f);
    Line(X+4,24,X+1,25,FLinearColor(.022f,.037f,.039f),1.4f);
}

void ARangeHUD::DrawTargetPanel(const ARangeWalker& Target, float Intro, float W)
{
    if (Intro <= 0.f) return;
    TGuardValue<float> Fade(InkOpacity, Intro);
    const FVector Offset = FVector(13.5,18.,0.) * ((1. - Intro) * Unit);
    Canvas->Canvas->PushRelativeTransform(FTranslationMatrix(Offset));
    const float L=W-242;
    GlassPanel({{L,30},{L+13,22},{L+34,21},{L+51,12},{W-48,0},{W-25,9},
        {W-24,38},{W-33,53},{W-30,109},{W-45,122},{L+53,131},{L+20,112}});
    FittedLabel(Target.GetChassisLabel(),W-153,8,118,TextWhite,.74f);
    DrawArmorPair(Target,{L+24,33},168,true);
    int32 Row=0;
    for (int32 I=0;I<static_cast<int32>(TimberWolf::Hardpoints.size());++I)
    {
        bool bOnline = false;
        const TCHAR* Name = Target.GetScanWeapon(I, bOnline);
        if (!Name) continue;
        const int32 LineIndex=Row%VisibleWeaponRows;
        const float End=L-1+LineIndex*1.25f-(Row/VisibleWeaponRows)*80.f;
        float TW=0,TH=0;
        GetTextSize(Name,TW,TH,GEngine->GetMediumFont(),.61f*Unit);
        Label(Name,End-TW/Unit,24+LineIndex*10.1f,bOnline?TextWhite:Fault,.61f);
        ++Row;
    }
    if (!Row) FittedLabel(TEXT("UNARMED"),L-61,24,58,CockpitPalette().Instrument,.61f);
    Canvas->Canvas->PopTransform();
}

void ARangeHUD::DrawWeaponPanel(const ARangeWalker& Pilot, float Left, float Bottom)
{
    const auto& Palette = CockpitPalette();
    const auto& Instrument = Palette.Instrument;
    constexpr int32 Count=static_cast<int32>(TimberWolf::Hardpoints.size());
    const float Top=Bottom-141.f;
    if (bInnerSphereHUD)
        GlassPanel({{Left,Top+14},{Left+14,Top+5},{Left+280,Top+5},{Left+287,Top+12},
            {Left+287,Bottom-9},{Left+280,Bottom-2},{Left+7,Bottom-2},{Left,Bottom-9}});
    else
        GlassPanel({{Left+9,Top+23},{Left+38,Top+5},{Left+273,Top+2},{Left+287,Top+9},
            {Left+277,Bottom-5},{Left+266,Bottom+1},{Left+166,Bottom-4},{Left+153,Bottom-12},
            {Left+9,Bottom-20},{Left,Bottom-29}});
    const auto& Arsenal=Pilot.GetArsenal();
    TimberWolf::FOnlineMounts Online{};
    TArray<int32,TInlineAllocator<Count>> Fitted;
    for (int32 I=0;I<Count;++I)
    {
        Online[I]=Pilot.IsMountOnline(I);
        if (Arsenal.MountedWeapon(I)) Fitted.Add(I);
    }
    if (Fitted.IsEmpty())
    {
        CenteredLabel(TEXT("NO WEAPONS FITTED"),{Left+146,Top+65},Instrument,.75f);
        return;
    }
    // The cockpit has nine display rows. Up/down walks the real mounts and brings the selection into view.
    const int32 CursorRow=Fitted.IndexOfByKey(Pilot.GetGroupCursorMount());
    const int32 First=FMath::Max(0,CursorRow-VisibleWeaponRows+1);
    const int32 End=FMath::Min(First+VisibleWeaponRows,Fitted.Num());
    if (Fitted.Num()>VisibleWeaponRows)
        FittedLabel(FString::Printf(TEXT("%d–%d / %d"),First+1,End,Fitted.Num()),Left+204,Top+(bInnerSphereHUD ? 6.f : 2.f),62,Instrument,.56f);
    int Next[TimberWolf::GroupCount];
    for (int G=1;G<=TimberWolf::GroupCount;++G) Next[G-1]=Arsenal.NextInChain(G,Online);

    const FLinearColor MemberInk = bInnerSphereHUD ? Instrument : TextWhite;
    const FLinearColor EmptyInk = bInnerSphereHUD ? FLinearColor(.46f,.29f,.15f) : FLinearColor(.018f,.09f,.11f);
    const FLinearColor TriggerInk = bInnerSphereHUD ? TextWhite : RackAmber;
    const auto IsArmRow = [&Arsenal](int32 Mount)
    {
        const auto Region=Arsenal.GetLoadout().RegionForMount(Mount);
        return Region==MechChassis::ERegion::LeftArm || Region==MechChassis::ERegion::RightArm;
    };
    float SectionGap=0.f;
    for (int32 R=First;R<End;++R)
    {
        const int32 I=Fitted[R], RowIndex=R-First;
        const auto Weapon=*Arsenal.MountedWeapon(I);
        const auto& Spec=TimberWolf::Weapons[static_cast<int>(Weapon)];
        const auto Read=Arsenal.Readout(I,Online[I]);
        const bool Faulted=Read.State==TimberWolf::EMountState::Offline || Read.State==TimberWolf::EMountState::Empty
            || Read.State==TimberWolf::EMountState::Shutdown;
        const bool Firing=Read.State==TimberWolf::EMountState::Firing;
        const bool bCursor=Pilot.GetGroupCursorMount()==I;
        const FLinearColor Row=Faulted ? FLinearColor(.36f,.09f,.07f,.84f) : Firing ? Palette.WeaponFlash :
            bInnerSphereHUD && bCursor ? FMath::Lerp(Palette.WeaponRow,Palette.PanelHighlight,.25f) : Palette.WeaponRow;
        const bool bNewSection=bInnerSphereHUD && R>First && IsArmRow(I)!=IsArmRow(Fitted[R-1]);
        if (bNewSection) SectionGap+=5.f;
        const float Y=Top+15+RowIndex*12.65f+SectionGap;
        const float A=Left+(bInnerSphereHUD ? 36.f : 26-RowIndex*1.95f);
        const float B=Left+(bInnerSphereHUD ? 279.f : 279-RowIndex*.94f);
        if (bInnerSphereHUD && (R==First || bNewSection))
            CenteredLabel(IsArmRow(I) ? TEXT("ARM") : TEXT("TORSO"),{Left+18,Y+5.1f},Instrument,.53f);
        FillPoly({{A+2,Y},{B,Y},{B-1,Y+10.9},{A,Y+10.9}},Row);
        for (int G=1;G<=TimberWolf::GroupCount;++G)
        {
            const float CX=A+6+(G-1)*9.4f;
            const bool Member=Arsenal.Groups.Has(I,G);
            const FLinearColor Mark = Member ? (Pilot.IsGroupTriggered(G) ? TriggerInk : MemberInk) : EmptyInk;
            const bool bSelectedGroup=Pilot.GetGroupCursorGroup()==G;
            if (bInnerSphereHUD && bSelectedGroup)
                Rect(CX-4.4f,Y,8.8f,10.9f,Instrument.CopyWithNewOpacity(.19f));
            CenteredLabel(FString::FromInt(G),{CX,Y+5.1f},Mark,.65f);
            if (Arsenal.Groups.IsChained(G) && Member)
                Line(CX-3.4f,Y+9,CX+3.4f,Y+9,Next[G-1]==I?RackAmber:Instrument,.9f);
            if (bCursor && bSelectedGroup)
            {
                Line(CX-4.5f,Y,CX+4.5f,Y,TextWhite,.8f);
                Line(CX-4.5f,Y,CX-4.5f,Y+9.5f,TextWhite,.8f);
                Line(CX+4.5f,Y,CX+4.5f,Y+9.5f,TextWhite,.8f);
            }
        }
        FittedLabel(Pilot.GetMountedWeaponName(I),A+59,Y-1.5f,bInnerSphereHUD ? 79.f : 91.f,TextWhite,.70f);
        Label(UTF8_TO_TCHAR(TimberWolf::MountLocation(Arsenal.GetLoadout().RegionForMount(I))),B-102,Y,Instrument,.55f);
        Label(FString::Printf(TEXT("%.0fM"),Spec.OptimalMeters),B-83,Y-1,TextWhite,.67f);
        Rect(B-55,Y+3,25,4.5f,bInnerSphereHUD ? Palette.Panel : FLinearColor(.012f,.051f,.061f));
        const float Remaining=FMath::Clamp(static_cast<float>(Read.Cooldown),0.f,1.f);
        if (bInnerSphereHUD)
        {
            const auto& Cycle=Arsenal.Cycles[I];
            const auto& Projectile=TimberWolf::WeaponDefinition(Weapon).Projectile;
            // A ready row has an empty recess. Red drains as the actual recycle clock runs out.
            if (!Faulted && Projectile.Charge>0. && Cycle.ChargeStart>=0.)
            {
                const float Charge=FMath::Clamp(static_cast<float>((Arsenal.Time-Cycle.ChargeStart)/Projectile.Charge),0.f,1.f);
                if (Charge>0.f) Rect(B-54,Y+4,23*Charge,2.5f,Cycle.bAtFullCharge ? Green : RackAmber);
            }
            else if (Read.State==TimberWolf::EMountState::Recycling)
                Rect(B-54,Y+4,23*Remaining,2.5f,Fault);
        }
        else
        {
            const float Ready=Faulted ? 0.f : 1.f-Remaining;
            Rect(B-54,Y+4,23*Ready,2.5f,Firing?TextWhite:Instrument);
        }
        CenteredLabel(Read.Ammo<0 ? FString(TEXT("∞")) : FString::FromInt(Read.Ammo),{B-15,Y+5},
            Faulted?RackAmber:TextWhite,Read.Ammo<0 ? .93f : .64f);
    }
}

const TCHAR* ARangeHUD::SectionName(MechChassis::ERegion Region)
{
    using MechChassis::ERegion;
    switch (Region)
    {
        case ERegion::Cockpit: return TEXT("Head");
        case ERegion::Hull: return TEXT("Center torso");
        case ERegion::LeftTorso: return TEXT("Left torso");
        case ERegion::RightTorso: return TEXT("Right torso");
        case ERegion::LeftArm: return TEXT("Left arm");
        case ERegion::RightArm: return TEXT("Right arm");
        case ERegion::LeftLeg: return TEXT("Left leg");
        case ERegion::RightLeg: return TEXT("Right leg");
    }
    return TEXT("");
}

void ARangeHUD::DrawInspection(const ARangeWalker& Target, float W)
{
    using MechChassis::ERegion;
    constexpr ERegion Order[] = {ERegion::Cockpit, ERegion::Hull, ERegion::LeftTorso, ERegion::RightTorso,
                                 ERegion::LeftArm, ERegion::RightArm, ERegion::LeftLeg, ERegion::RightLeg};
    const float L = W - 290.f, T = 143.f;
    const auto& Palette = CockpitPalette();
    const auto& Instrument = Palette.Instrument;
    Rect(L, T, 266, 172, Palette.Panel);
    Label(TEXT("TARGET COMPONENTS"), L+9, T+5, Instrument, .76f);
    Label(TEXT("SECTION"), L+9, T+25, TextWhite, .61f);
    Label(TEXT("FRONT"), L+86, T+25, TextWhite, .61f);
    Label(TEXT("REAR"), L+148, T+25, TextWhite, .61f);
    Label(TEXT("STRUCTURE"), L+202, T+25, TextWhite, .61f);
    const auto Points = [](float Current, float Max)
    {
        return FString::Printf(TEXT("%.1f/%.0f"), Current, Max);
    };
    const auto HealthColor = [&Instrument](float Current, float Max)
    {
        if (Current <= 0.f) return Fault;
        return Current < Max ? RackAmber : Instrument;
    };
    int32 Row = 0;
    for (const ERegion Region : Order)
    {
        const auto& Hp = Target.GetDamageModel().GetHealth(Region);
        const auto& Def = MechChassis::GetRegionDefinition(Target.GetDamageModel().Definition(), Region);
        const bool Rear = MechChassis::HasSeparateRearArmor(Region);
        const float Y = T + 42 + Row++ * 15;
        Rect(L+9, Y+3, 3, 7, FLinearColor(ARangeWalker::GetInspectionColor(Region)));
        Label(SectionName(Region), L+16, Y, TextWhite, .65f);
        Label(Points(Hp.FrontArmor, Def.MaxFrontArmor()), L+86, Y, HealthColor(Hp.FrontArmor, Def.MaxFrontArmor()), .63f);
        Label(Rear ? Points(Hp.RearArmor, Def.MaxRearArmor()) : FString(TEXT("—")), L+148, Y,
            Rear ? HealthColor(Hp.RearArmor, Def.MaxRearArmor()) : Instrument, .63f);
        Label(Points(Hp.Structure, Def.MaxStructure), L+202, Y, HealthColor(Hp.Structure, Def.MaxStructure), .63f);
    }
}

void ARangeHUD::FillPoly(const TArray<FVector2D>& Points, const FLinearColor& Color)
{
    if (Points.Num()<3 || !Canvas->DefaultTexture || !Canvas->DefaultTexture->GetResource()) return;
    FCanvasTriangleItem Item(FVector2D::ZeroVector,FVector2D::ZeroVector,FVector2D::ZeroVector,Canvas->DefaultTexture->GetResource());
    Item.BlendMode=SE_BLEND_Translucent;
    Item.TriangleList.Reset(Points.Num()-2);
    for (int32 I=1;I+1<Points.Num();++I)
    {
        FCanvasUVTri& Tri=Item.TriangleList.AddDefaulted_GetRef();
        Tri.V0_Pos=Points[0]*Unit;
        Tri.V1_Pos=Points[I]*Unit;
        Tri.V2_Pos=Points[I+1]*Unit;
        Tri.V0_Color=Tri.V1_Color=Tri.V2_Color=Color.CopyWithNewOpacity(Color.A*InkOpacity);
    }
    Canvas->DrawItem(Item);
}

void ARangeHUD::GlassPanel(const TArray<FVector2D>& Points)
{
    if (Points.Num()<3) return;
    FVector2D Mid=FVector2D::ZeroVector;
    for (auto P : Points) Mid+=P;
    Mid/=Points.Num();
    // Fan from inside the pane to preserve its small corner notches on the translucent fill.
    TArray<FVector2D> Fan;
    Fan.Reserve(Points.Num()+2);
    Fan.Add(Mid);
    Fan.Append(Points);
    Fan.Add(Points[0]);
    const auto& Palette = CockpitPalette();
    FillPoly(Fan,Palette.Panel);
    for (int32 I=0;I<Points.Num();++I)
    {
        const auto A=Points[I], B=Points[(I+1)%Points.Num()];
        Line(A,B,Palette.PanelShadow,2.2f);
        Line(A,B,Palette.PanelBorder,1.3f);
        Line(Mid+(A-Mid)*.96,Mid+(B-Mid)*.96,Palette.PanelBorder.CopyWithNewOpacity(.64f),.70f);
    }
}

void ARangeHUD::Rect(float L,float T,float W,float H,const FLinearColor& Color)
{
    DrawRect(Color,L*Unit,T*Unit,W*Unit,H*Unit);
}

void ARangeHUD::Label(const FString& Text,float L,float T,const FLinearColor& Color,float Size)
{
    FCanvasTextItem Item(FVector2D(L*Unit,T*Unit),FText::FromString(Text),GEngine->GetMediumFont(),Color.CopyWithNewOpacity(Color.A*InkOpacity));
    Item.Scale=FVector2D(Size*Unit);
    Item.EnableShadow(FLinearColor(0.f,.018f,.023f,.82f*InkOpacity),FVector2D(.65f,.8f)*Unit);
    Canvas->DrawItem(Item);
}

void ARangeHUD::FittedLabel(const FString& Text,float L,float T,float MaxWidth,const FLinearColor& Color,float Size)
{
    float W=0,H=0;
    GetTextSize(Text,W,H,GEngine->GetMediumFont(),Size*Unit);
    Label(Text,L,T,Color,W>MaxWidth*Unit ? Size*MaxWidth*Unit/W : Size);
}

void ARangeHUD::CenteredLabel(const FString& Text,const FVector2D& Center,const FLinearColor& Color,float Size)
{
    float W=0,H=0;
    GetTextSize(Text,W,H,GEngine->GetMediumFont(),Size*Unit);
    Label(Text,Center.X-W/(2*Unit),Center.Y-H/(2*Unit),Color,Size);
}

void ARangeHUD::Line(float X1,float Y1,float X2,float Y2,const FLinearColor& Color,float Width)
{
    DrawLine(X1*Unit,Y1*Unit,X2*Unit,Y2*Unit,Color.CopyWithNewOpacity(Color.A*InkOpacity),FMath::Max(.7f,Width*Unit));
}

void ARangeHUD::Line(const FVector2D& A,const FVector2D& B,const FLinearColor& Color,float Width)
{
    Line(A.X,A.Y,B.X,B.Y,Color,Width);
}
