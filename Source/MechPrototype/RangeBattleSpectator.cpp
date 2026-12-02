#include "RangeBattleSpectator.h"

#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpectatorPawn.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RangeCanyonBattle.h"
#include "RangeGameMode.h"
#include "RangePilotSystems.h"
#include "RangeWalker.h"

namespace
{
// Roster rows, in HUD units: one column per team under the match clock.
constexpr float SpectatorRosterWidth = 158.f, SpectatorRosterRowHeight = 13.f, SpectatorRosterTop = 46.f, SpectatorRosterMargin = 14.f;
// The view stays in a destroyed mech's cockpit this long before the free camera takes over.
constexpr double SpectatorWreckHoldSeconds = 2.5;
}

#include "RangeBattleSpectatorCheck.inl"

FRangeBattleSpectator::FRangeBattleSpectator(const ARangeCanyonBattle& InBattle, ASpectatorPawn& InCamera, TArray<FString> InBuildNames)
    : Battle(InBattle), Camera(&InCamera), BuildNames(MoveTemp(InBuildNames))
{
    if (FParse::Param(FCommandLine::Get(), TEXT("CanyonSpectatorCheck")))
    {
        Check = MakeShared<FRangeBattleSpectatorCheck>();
        FParse::Value(FCommandLine::Get(), TEXT("CanyonSpectatorShots="), Check->ShotDirectory);
    }
}

FRangeBattleSpectator::~FRangeBattleSpectator() = default;

const FRangeBattleSpectator* FRangeBattleSpectator::Find(const UWorld* World)
{
    const auto* Range = World ? World->GetAuthGameMode<ARangeGameMode>() : nullptr;
    const auto* Fight = Range ? Range->GetCanyonBattle() : nullptr;
    return Fight ? Fight->GetSpectator() : nullptr;
}

int32 FRangeBattleSpectator::SeatCount() const { return Battle.GetPilots().Num(); }

const ARangeWalker* FRangeBattleSpectator::GetSeat(int32 Seat) const
{
    const auto& Pilots = Battle.GetPilots();
    return Pilots.IsValidIndex(Seat) && IsValid(Pilots[Seat]) ? Pilots[Seat] : nullptr;
}

int32 FRangeBattleSpectator::SeatOf(const ARangeWalker* Mech) const
{
    return Mech ? Battle.GetPilots().IndexOfByKey(Mech) : INDEX_NONE;
}

bool FRangeBattleSpectator::IsAlive(int32 Seat) const
{
    const ARangeWalker* Mech = GetSeat(Seat);
    return Mech && !Mech->GetDamageModel().IsMechDestroyed();
}

FString FRangeBattleSpectator::SeatTag(int32 Seat) const
{
    return FString::Printf(TEXT("%c%d"), TeamOfSeat(Seat) == 0 ? TEXT('A') : TEXT('B'), Seat % FMath::Max(1, TeamSize()) + 1);
}

FLinearColor FRangeBattleSpectator::TeamColor(int32 Team)
{
    // The cockpit's own survivor tallies use the same two inks.
    return Team == 0 ? FLinearColor(.05f, .62f, 1.f) : FLinearColor(.98f, .12f, .13f);
}

FBox2D FRangeBattleSpectator::RosterRow(int32 Seat, float W) const
{
    const float Left = TeamOfSeat(Seat) == 0 ? SpectatorRosterMargin : W - SpectatorRosterMargin - SpectatorRosterWidth;
    const float Top = SpectatorRosterTop + (Seat % FMath::Max(1, TeamSize())) * SpectatorRosterRowHeight;
    return FBox2D(FVector2D(Left, Top), FVector2D(Left + SpectatorRosterWidth, Top + SpectatorRosterRowHeight - 1.f));
}

bool FRangeBattleSpectator::ScreenBox(const APlayerController& PC, int32 Seat, FBox2D& OutBox, double& OutDistanceCm) const
{
    const ARangeWalker* Mech = GetSeat(Seat);
    if (!Mech) return false;
    const FVector Centre = Mech->GetActorLocation();
    const FVector Up(0., 0., Mech->ActualHalfHeight());
    FVector2D Top, Bottom;
    if (!PC.ProjectWorldLocationToScreen(Centre + Up, Top, false) || !PC.ProjectWorldLocationToScreen(Centre - Up, Bottom, false))
        return false;
    const double Height = FMath::Abs(Bottom.Y - Top.Y);
    const double HalfWidth = FMath::Max(Height * .30, 9.);
    const double Middle = (Top.X + Bottom.X) * .5;
    OutBox = FBox2D(FVector2D(Middle - HalfWidth, FMath::Min(Top.Y, Bottom.Y)), FVector2D(Middle + HalfWidth, FMath::Max(Top.Y, Bottom.Y)));
    FVector Eye;
    FRotator Look;
    PC.GetPlayerViewPoint(Eye, Look);
    OutDistanceCm = FVector::Dist(Eye, Centre);
    return true;
}

bool FRangeBattleSpectator::ClickPoint(const APlayerController& PC, FVector2D& OutPoint) const
{
    if (PointerOverride.IsSet())
    {
        OutPoint = PointerOverride.GetValue();
        return true;
    }
    int32 Width = 0, Height = 0;
    PC.GetViewportSize(Width, Height);
    if (Width <= 0 || Height <= 0) return false;
    if (bPointerFree)
    {
        float X = 0.f, Y = 0.f;
        if (!PC.GetMousePosition(X, Y)) return false;
        OutPoint = FVector2D(X, Y);
        return true;
    }
    OutPoint = FVector2D(Width * .5, Height * .5); // the crosshair
    return true;
}

int32 FRangeBattleSpectator::SeatAt(const APlayerController& PC, const FVector2D& Point) const
{
    int32 Width = 0, Height = 0;
    PC.GetViewportSize(Width, Height);
    if (Width <= 0 || Height <= 0) return INDEX_NONE;
    const float Unit = RangeHudScale(Width, Height);
    if (bDisplay && !bCockpit)
        for (int32 Seat = 0; Seat < SeatCount(); ++Seat)
            if (RosterRow(Seat, Width / Unit).IsInside(Point / Unit)) return Seat;

    // A mech whose outline holds the point wins, the nearest to the eye first and a living mech before a wreck. Otherwise the
    // closest outline within a short reach, so a distant mech a few pixels tall can still be picked.
    int32 Inside = INDEX_NONE, Near = INDEX_NONE;
    double InsideRank = TNumericLimits<double>::Max(), NearGap = 40. * Unit;
    for (int32 Seat = 0; Seat < SeatCount(); ++Seat)
    {
        FBox2D Box;
        double Distance = 0.;
        if (!ScreenBox(PC, Seat, Box, Distance)) continue;
        const FBox2D Padded = Box.ExpandBy(6. * Unit);
        if (Padded.IsInside(Point))
        {
            const double Rank = Distance + (IsAlive(Seat) ? 0. : 1.e9);
            if (Rank < InsideRank)
            {
                InsideRank = Rank;
                Inside = Seat;
            }
            continue;
        }
        const double Gap = FMath::Sqrt(Padded.ComputeSquaredDistanceToPoint(Point));
        if (Gap < NearGap)
        {
            NearGap = Gap;
            Near = Seat;
        }
    }
    return Inside != INDEX_NONE ? Inside : Near;
}

int32 FRangeBattleSpectator::NextLivingSeat(int32 From, int32 Step) const
{
    const int32 Count = SeatCount();
    if (Count <= 0) return INDEX_NONE;
    const int32 Start = From >= 0 && From < Count ? From : (Step > 0 ? -1 : 0);
    for (int32 K = 1; K <= Count; ++K)
    {
        const int32 Seat = ((Start + K * Step) % Count + Count) % Count;
        if (IsAlive(Seat)) return Seat;
    }
    return INDEX_NONE;
}

void FRangeBattleSpectator::Select(int32 Seat)
{
    Selected = GetSeat(Seat) ? Seat : INDEX_NONE;
}

void FRangeBattleSpectator::ApplyInput(APlayerController& PC) const
{
    // The free camera pawn keeps its own WASD and mouse bindings; they are muted while a cockpit owns the view, and the look
    // alone while the pointer is released.
    PC.ResetIgnoreMoveInput();
    PC.ResetIgnoreLookInput();
    if (bCockpit) PC.SetIgnoreMoveInput(true);
    if (bCockpit || bPointerFree) PC.SetIgnoreLookInput(true);
    const bool bPointer = bPointerFree && !bCockpit;
    PC.bShowMouseCursor = bPointer;
    if (bPointer)
    {
        FInputModeGameAndUI Mode;
        Mode.SetHideCursorDuringCapture(false);
        Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        PC.SetInputMode(Mode);
    }
    else PC.SetInputMode(FInputModeGameOnly());
}

void FRangeBattleSpectator::EnterCockpit(APlayerController& PC, int32 Seat)
{
    const auto& Pilots = Battle.GetPilots();
    if (!IsAlive(Seat)) return;
    ARangeWalker* Subject = Pilots[Seat];
    ARangeWalker* Previous = bCockpit && Pilots.IsValidIndex(Selected) && IsValid(Pilots[Selected]) ? Pilots[Selected] : nullptr;
    Selected = Seat;
    bCockpit = true;
    bPointerFree = false;
    CockpitLostAt = -1.;
    // The seat is granted before the cut so the walker shows its interior and opens its hull as the view arrives.
    Subject->SetSeatObserver(&PC);
    PC.SetViewTarget(Subject);
    if (Previous && Previous != Subject) Previous->SetSeatObserver(nullptr);
    ApplyInput(PC);
}

void FRangeBattleSpectator::LeaveCockpit(APlayerController& PC)
{
    const auto& Pilots = Battle.GetPilots();
    ARangeWalker* Subject = Pilots.IsValidIndex(Selected) && IsValid(Pilots[Selected]) ? Pilots[Selected] : nullptr;
    ASpectatorPawn* Free = Camera.Get();
    if (Free && Subject)
    {
        // Step out behind and above the mech, looking at it, short of any rock in between.
        const FVector Eye = Subject->GetSightOrigin();
        FVector Back = -Subject->GetSightDirection();
        Back.Z = 0.;
        if (!Back.Normalize()) Back = -Subject->GetActorForwardVector();
        const FVector Goal = Eye + Back * 3200. + FVector(0., 0., 950.);
        FVector Spot = Goal;
        FHitResult Rock;
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(SpectatorLeaveSeat), false, Subject);
        if (PC.GetWorld()->LineTraceSingleByChannel(Rock, Eye, Goal, ECC_Camera, Query))
            Spot = Rock.ImpactPoint + (Eye - Goal).GetSafeNormal() * 120.;
        Free->SetActorLocation(Spot, false, nullptr, ETeleportType::TeleportPhysics);
        if (auto* Movement = Free->GetMovementComponent()) Movement->StopMovementImmediately();
        PC.SetControlRotation((Subject->GetRegionCenter(MechChassis::ERegion::Hull) - Spot).Rotation());
    }
    if (Free) PC.SetViewTarget(Free);
    if (Subject) Subject->SetSeatObserver(nullptr);
    bCockpit = false;
    CockpitLostAt = -1.;
    ApplyInput(PC);
}

void FRangeBattleSpectator::Tick(APlayerController& PC, float /*DeltaSeconds*/)
{
    if (!Camera.IsValid()) return;
    if (Check) Check->Step(*this, PC);
    if (bCockpit)
    {
        const double Now = PC.GetWorld()->GetTimeSeconds();
        if (!GetSeat(Selected)) LeaveCockpit(PC);
        else if (!IsAlive(Selected))
        {
            if (CockpitLostAt < 0.) CockpitLostAt = Now;
            else if (Now - CockpitLostAt > SpectatorWreckHoldSeconds) LeaveCockpit(PC);
        }
    }
    if (PC.WasInputKeyJustPressed(EKeys::F7)) bDisplay = !bDisplay;
    if (PC.WasInputKeyJustPressed(EKeys::P) && !bCockpit)
    {
        bPointerFree = !bPointerFree;
        ApplyInput(PC);
    }
    if (PC.WasInputKeyJustPressed(EKeys::Tab))
    {
        const bool bBack = PC.IsInputKeyDown(EKeys::LeftShift) || PC.IsInputKeyDown(EKeys::RightShift);
        const int32 Next = NextLivingSeat(Selected, bBack ? -1 : 1);
        if (Next != INDEX_NONE)
        {
            if (bCockpit) EnterCockpit(PC, Next);
            else Select(Next);
        }
    }
    if (PC.WasInputKeyJustPressed(EKeys::LeftMouseButton) && !bCockpit)
    {
        FVector2D Point;
        if (ClickPoint(PC, Point)) Select(SeatAt(PC, Point));
    }
    if (PC.WasInputKeyJustPressed(EKeys::F))
    {
        if (bCockpit) LeaveCockpit(PC);
        else
        {
            // The selected mech, else whatever living mech the crosshair or pointer is on, else the first one still standing.
            int32 Seat = IsAlive(Selected) ? Selected : INDEX_NONE;
            FVector2D Point;
            if (Seat == INDEX_NONE && ClickPoint(PC, Point))
                if (const int32 Under = SeatAt(PC, Point); IsAlive(Under)) Seat = Under;
            if (Seat == INDEX_NONE) Seat = NextLivingSeat(INDEX_NONE, 1);
            if (Seat != INDEX_NONE) EnterCockpit(PC, Seat);
        }
    }
}
