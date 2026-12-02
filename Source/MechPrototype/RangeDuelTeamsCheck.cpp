#include "RangeDuelTeamsCheck.h"
#include "RangeDuelGameMode.h"
#include "RangeDuelController.h"
#include "RangeDuelGameState.h"
#include "RangeDuelWalker.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "TimerManager.h"

using MechChassis::ERegion;

bool URangeDuelTeamsCheck::ShouldCreateSubsystem(UObject* Outer) const
{
#if UE_BUILD_SHIPPING
    return false;
#else
    const UWorld* World = Cast<UWorld>(Outer);
    return World && World->IsGameWorld() && FParse::Param(FCommandLine::Get(), TEXT("DuelTeamsCheck"));
#endif
}

void URangeDuelTeamsCheck::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    World.GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateUObject(this, &URangeDuelTeamsCheck::Step), .05f, true);
}

void URangeDuelTeamsCheck::Step()
{
    auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
    if (!Board || !Board->IsTeamMatch() || Stage < 0) return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (GetWorld()->GetAuthGameMode<ARangeDuelGameMode>()) HostStep(*Board, Now);
    else ClientStep(*Board, Now);
}

ARangeDuelWalker* URangeDuelTeamsCheck::Seated(const ARangeDuelGameState& Board, int32 Seat) const
{
    for (TActorIterator<ARangeDuelWalker> It(GetWorld()); It; ++It)
        if (IsValid(*It) && !It->IsActorBeingDestroyed() && Board.SeatOf(It->GetPlayerState()) == Seat) return *It;
    return nullptr;
}

bool URangeDuelTeamsCheck::AllStanding(const ARangeDuelGameState& Board) const
{
    for (int32 Seat = 0; Seat < ARangeDuelGameState::TeamSeats; ++Seat)
    {
        const auto* Pilot = Seated(Board, Seat);
        if (!Pilot || !Pilot->ReadyForCombat() || Pilot->GetDamageModel().IsMechDestroyed()) return false;
    }
    return true;
}

void URangeDuelTeamsCheck::Wreck(const ARangeDuelGameState& Board, int32 Seat)
{
    auto* Pilot = Seated(Board, Seat);
    if (!Pilot) return;
    // The same damage call a landed weapon makes, enough to take the cockpit, then the hull if needed.
    for (const auto Part : {ERegion::Cockpit, ERegion::Hull})
    {
        if (Pilot->GetDamageModel().IsMechDestroyed()) break;
        const auto& Health = Pilot->GetDamageModel().GetHealth(Part);
        Pilot->ApplyWeaponDamage(Part, Health.FrontArmor + Health.Structure + 1.f, MechChassis::EArmorFacing::Front);
    }
    UE_LOG(LogTemp, Display, TEXT("Duel teams check | seat %d team %d destroyed=%d"), Seat + 1,
        ARangeDuelGameState::TeamOfSeat(Seat) + 1, int(Pilot->GetDamageModel().IsMechDestroyed()));
}

void URangeDuelTeamsCheck::Next(double Now)
{
    ++Stage;
    StageAt = Now;
}

bool URangeDuelTeamsCheck::Report(const ARangeDuelGameState& Board, const TCHAR* What, bool bOk, const FString& Detail)
{
    UE_LOG(LogTemp, Display, TEXT("Duel teams check | %s | %s%s%s | %s"), What, bOk ? TEXT("ok") : TEXT("FAILED"),
        Detail.IsEmpty() ? TEXT("") : TEXT(" | "), *Detail, *Board.Summary());
    if (bOk) return true;
    // The check stops at its first failure.
    UE_LOG(LogTemp, Display, TEXT("Duel teams check FAILED | %s"), What);
    GetWorld()->GetTimerManager().ClearTimer(Timer);
    Stage = -1;
    return false;
}

bool URangeDuelTeamsCheck::CheckSpawns(const ARangeDuelGameState& Board)
{
    // Four distinct grounded spawns: wingmen apart from their leads, the teams far apart and facing each other.
    const double Half = ARangeWalker::StandingHalfHeight();
    FVector At[4];
    for (int32 Seat = 0; Seat < 4; ++Seat) At[Seat] = SpawnAt[Seat] = Seated(Board, Seat)->GetActorLocation();
    double Closest = TNumericLimits<double>::Max(), Wingmen[2], Facing = 1.;
    bool Grounded = true;
    for (int32 Seat = 0; Seat < 4; ++Seat)
    {
        for (int32 Other = Seat + 1; Other < 4; ++Other) Closest = FMath::Min(Closest, FVector::Dist(At[Seat], At[Other]));
        FHitResult Floor;
        const FCollisionQueryParams Queries(SCENE_QUERY_STAT(CanyonTeamsCheck), true, Seated(Board, Seat));
        Grounded &= GetWorld()->LineTraceSingleByObjectType(Floor, At[Seat], At[Seat] - FVector::UpVector * (Half + 600.),
            FCollisionObjectQueryParams(ECC_WorldStatic), Queries) && FMath::Abs(Floor.Distance - Half) < 300.;
        const int32 Team = ARangeDuelGameState::TeamOfSeat(Seat);
        const FVector Enemy = (At[1 - Team] + At[3 - Team]) * .5;
        Facing = FMath::Min(Facing, FVector::DotProduct(Seated(Board, Seat)->GetActorForwardVector().GetSafeNormal2D(),
            (Enemy - At[Seat]).GetSafeNormal2D()));
    }
    for (int32 Team = 0; Team < 2; ++Team) Wingmen[Team] = FVector::Dist(At[Team], At[Team + 2]);
    const double Across = FVector::Dist((At[0] + At[2]) * .5, (At[1] + At[3]) * .5);
    const bool bOk = Grounded && Closest >= 1500. && Wingmen[0] <= 6000. && Wingmen[1] <= 6000. && Across >= 5000. && Facing > .7;
    return Report(Board, TEXT("spawns"), bOk, FString::Printf(TEXT("grounded=%d closest=%.1f m wingmen=%.1f,%.1f m teams apart=%.1f m facing=%.2f"),
        int(Grounded), Closest * .01, Wingmen[0] * .01, Wingmen[1] * .01, Across * .01, Facing));
}

bool URangeDuelTeamsCheck::CheckAllies(const ARangeDuelGameState& Board)
{
    // Through the host's own duel queries: a hitscan and a projectile trace from each lead to its wingman stop on
    // the wingman's hull as protected contacts, which take no damage; a trace to the enemy lead is not protected.
    const auto* Mode = GetWorld()->GetAuthGameMode<ARangeDuelGameMode>();
    bool bOk = true;
    FString Detail;
    for (int32 Team = 0; Team < 2; ++Team)
    {
        auto* Lead = Seated(Board, Team);
        auto* Wing = Seated(Board, Team + 2);
        auto* Enemy = Seated(Board, 1 - Team);
        const FVector From = Lead->GetRegionCenter(ERegion::Hull), To = Wing->GetRegionCenter(ERegion::Hull);
        const FVector End = To + (To - From).GetSafeNormal() * 800.;
        const auto Hitscan = Mode->TraceRange(From, End, Lead);
        const auto Flight = Mode->TraceBolt(From, End, Lead, FVector2D(-1., -1.));
        const auto Absorbed = Hitscan.Walker == Wing ? Wing->ApplySurfaceDamage(Hitscan, 25.f, Lead) : MechChassis::FDamageResult{};
        const bool Blocked = Hitscan.Walker == Wing && Hitscan.bProtected && Flight.Walker == Wing && Flight.bProtected;
        const bool Spared = Absorbed.ArmorDamage == 0.f && Absorbed.StructureDamage == 0.f && Absorbed.DiscardedDamage == 25.f &&
            !ARangeDuelGameMode::IsDamaged(*Wing);
        const FVector Foe = Enemy->GetRegionCenter(ERegion::Hull);
        const auto Hostile = Mode->TraceRange(From, Foe + (Foe - From).GetSafeNormal() * 800., Lead);
        const TCHAR* Open = Hostile.Walker == Enemy ? (Hostile.bProtected ? TEXT("protected") : TEXT("open")) :
            Hostile.bWorld ? TEXT("terrain between") : TEXT("missed");
        // Terrain between the leads leaves the enemy case untested rather than failed.
        bOk &= Blocked && Spared && (Hostile.Walker == Enemy ? !Hostile.bProtected : Hostile.bWorld);
        Detail += FString::Printf(TEXT("%steam %d hitscan=%d,%d projectile=%d,%d discarded=%.0f armor=%.0f enemy=%s"),
            Team ? TEXT("; ") : TEXT(""), Team + 1, int(Hitscan.Walker == Wing), int(Hitscan.bProtected), int(Flight.Walker == Wing),
            int(Flight.bProtected), Absorbed.DiscardedDamage, Absorbed.ArmorDamage + Absorbed.StructureDamage, Open);
    }
    return Report(Board, TEXT("allies"), bOk, Detail);
}

bool URangeDuelTeamsCheck::CheckReset(const ARangeDuelGameState& Board, int32 Round)
{
    // A new round: same pilots in the same seats, fresh mechs back on their own spawns.
    bool Seats = true, Fresh = true;
    double Moved = 0.;
    for (int32 Seat = 0; Seat < 4; ++Seat)
    {
        const auto* Pilot = Seated(Board, Seat);
        Seats &= Board.GetSeatPilot(Seat) == Lineup[Seat].Get();
        Fresh &= Pilot && !ARangeDuelGameMode::IsDamaged(*Pilot);
        if (Pilot) Moved = FMath::Max(Moved, FVector::Dist2D(Pilot->GetActorLocation(), SpawnAt[Seat]));
    }
    return Report(Board, *FString::Printf(TEXT("round %d reset"), Round), Board.GetRound() == Round && Seats && Fresh && Moved < 300.,
        FString::Printf(TEXT("same seats=%d fresh mechs=%d farthest from spawn=%.1f m"), int(Seats), int(Fresh), Moved * .01));
}

void URangeDuelTeamsCheck::HostStep(ARangeDuelGameState& Board, double Now)
{
    const double Age = Now - StageAt;
    const bool Playing = Board.SecondsToRestart() < 0;
    const FString Outcome = Board.Outcome(nullptr);
    const bool Undecided = Outcome == TEXT("playing") || Outcome == TEXT("pending");
    const FString Score = Board.Summary();
    const auto Waiting = [&](int32 Round, const TCHAR* What)
    {
        if (Board.GetRound() == Round && Playing && AllStanding(Board)) return false;
        if (Age >= 15.) Report(Board, What, false, TEXT("timed out"));
        return true;
    };
    switch (Stage)
    {
    case 0: // Four pilots seated, a match open and every mech fitted.
        if (!Board.IsPaired() || !AllStanding(Board)) { StageAt = Now; return; }
        if (Age < 3.) return;
        FirstMatch = Board.GetPairing();
        for (int32 Seat = 0; Seat < 4; ++Seat) Lineup[Seat] = Board.GetSeatPilot(Seat);
        Report(Board, TEXT("seated"), true, Board.Headline());
        if (!CheckSpawns(Board) || !CheckAllies(Board)) return;
        Wreck(Board, 0);
        return Next(Now);
    case 1: // One of team 1 down: no decision while its wingman stands, and the wreck stays down.
        if (Age < 1.5) return;
        if (const auto* Down = Seated(Board, 0); !Report(Board, TEXT("lone loss"), Undecided && Playing && Board.GetRound() == 1 &&
            Down && Down->GetDamageModel().IsMechDestroyed() && Board.IsSeatDown(0), Board.Detail(Lineup[2].Get()))) return;
        Wreck(Board, 2);
        return Next(Now);
    case 2: // Team 1 out: team 2 wins once the trade window closes.
        if (Age < 1.) return;
        if (Report(Board, TEXT("team win"), !Playing && Board.Outcome(Lineup[1].Get()) == TEXT("won") &&
            Board.Outcome(Lineup[0].Get()) == TEXT("lost") && Score.Contains(TEXT(" 0-1 ")), Board.Detail(Lineup[1].Get()))) Next(Now);
        return;
    case 3:
        if (Waiting(2, TEXT("round 2 start")) || !CheckReset(Board, 2)) return;
        Wreck(Board, 1);
        Wreck(Board, 0);
        return Next(Now);
    case 4: // One down on each side, then both teams fall a quarter second apart: a trade, drawn.
        if (Age < .6) return;
        if (!Report(Board, TEXT("one each"), Undecided && Playing, Board.Detail(Lineup[3].Get()))) return;
        Wreck(Board, 3);
        return Next(Now);
    case 5:
        if (Age < .25) return;
        Wreck(Board, 2);
        return Next(Now);
    case 6:
        if (Age < 1.) return;
        if (Report(Board, TEXT("trade draw"), Outcome == TEXT("draw") && Score.Contains(TEXT("draws=1")), Board.Detail(Lineup[0].Get()))) Next(Now);
        return;
    case 7:
        if (Waiting(3, TEXT("round 3 start")) || !CheckReset(Board, 3)) return;
        Wreck(Board, 1);
        Wreck(Board, 3);
        return Next(Now);
    case 8: // Team 2 out; team 1 falls too, but after the window, so team 1 has already won.
        if (Age < .9) return;
        Wreck(Board, 0);
        Wreck(Board, 2);
        return Next(Now);
    case 9:
        if (Age < .6) return;
        if (Report(Board, TEXT("late fall"), Board.Outcome(Lineup[0].Get()) == TEXT("won") && Board.Outcome(Lineup[1].Get()) == TEXT("lost") &&
            Score.Contains(TEXT(" 1-1 ")) && Score.Contains(TEXT("draws=1")), Board.Detail(Lineup[0].Get()))) Next(Now);
        return;
    case 10:
        if (Waiting(4, TEXT("round 4 start")) || !CheckReset(Board, 4)) return;
        Report(Board, TEXT("awaiting departure"), true, TEXT("seat 4 leaves"));
        return Next(Now);
    case 11: // Seat 4 left: the match ends, the other seats hold and nothing scores.
        if (Board.GetSeatPilot(3) || Board.IsPaired())
        {
            if (Age >= 60.) Report(Board, TEXT("departure"), false, TEXT("timed out"));
            return;
        }
        {
            bool Held = true;
            for (int32 Seat = 0; Seat < 3; ++Seat) Held &= Board.GetSeatPilot(Seat) == Lineup[Seat].Get();
            if (!Report(Board, TEXT("departure"), Held && Board.Headline().Contains(TEXT(" left  /  waiting for pilots  3 of 4 seated")),
                Board.Headline())) return;
        }
        // Warm-up: a wound on seat 1 must last until the next match; a wreck in seat 2 comes back on its own.
        Seated(Board, 0)->ApplyWeaponDamage(ERegion::LeftArm, 5.f, MechChassis::EArmorFacing::Front);
        Wreck(Board, 1);
        return Next(Now);
    case 12:
        if (Age < 1.) return;
        if (Report(Board, TEXT("warm-up loss"), Outcome == TEXT("pending") && Score.Contains(TEXT(" 1-1 ")) && Score.Contains(TEXT("draws=1")) &&
            Board.SecondsToRestart() > 0, Board.Detail(Lineup[0].Get()))) Next(Now);
        return;
    case 13:
        if (const auto* Back = Seated(Board, 1); Back && Back->ReadyForCombat() && !Back->GetDamageModel().IsMechDestroyed() && Playing)
        {
            if (Report(Board, TEXT("warm-up ok"), ARangeDuelGameMode::IsDamaged(*Seated(Board, 0)) && !ARangeDuelGameMode::IsDamaged(*Back),
                TEXT("wreck respawned, wound kept"))) Next(Now);
        }
        else if (Age >= 15.) Report(Board, TEXT("warm-up respawn"), false, TEXT("timed out"));
        return;
    case 14: // A newcomer takes seat 4: a fresh 0-0 match, with fresh mechs for the three who waited.
        if (Board.GetPairing() == FirstMatch || !Board.IsPaired() || !AllStanding(Board) || !Playing)
        {
            if (Age >= 300.) Report(Board, TEXT("fresh match"), false, TEXT("timed out"));
            return;
        }
        {
            bool Held = true, Fresh = true;
            for (int32 Seat = 0; Seat < 4; ++Seat)
            {
                if (Seat < 3) Held &= Board.GetSeatPilot(Seat) == Lineup[Seat].Get();
                Fresh &= !ARangeDuelGameMode::IsDamaged(*Seated(Board, Seat));
            }
            const bool Newcomer = Board.GetSeatPilot(3) && Board.GetSeatPilot(3) != Lineup[3].Get();
            if (!Report(Board, TEXT("fresh match"), Held && Newcomer && Fresh && Board.IsFresh() && Board.GetPairing() == FirstMatch + 1,
                FString::Printf(TEXT("seats held=%d newcomer in seat 4=%d fresh mechs=%d | %s"), int(Held), int(Newcomer), int(Fresh),
                *Board.Headline()))) return;
        }
        Lineup[3] = Board.GetSeatPilot(3);
        Board.SetRoundLength(10); // The next round exercises the equal-damage, unequal-survivors tiebreak.
        Wreck(Board, 1);
        Wreck(Board, 3);
        return Next(Now);
    case 15:
        if (Waiting(2, TEXT("second match round 2"))) return;
        Wreck(Board, 1);
        return Next(Now);
    case 16:
    {
        const auto& Final = Board.GetMatchResult();
        if (!Board.IsMatchFinished() || (Final.ReadyMask & 7u) != 7u)
        {
            if (Age >= 30.) Report(Board, TEXT("three rematch votes"), false);
            return;
        }
        if (!Report(Board, TEXT("three rematch votes"), Final.ReadyMask == 7 && Final.Pilots.Num() == 4 &&
            Final.WinsA == 2 && Final.WinsB == 0 && Final.Winner == 0 && Board.SecondsToRestart() < 0)) return;
        return Next(Now);
    }
    case 17:
        if (!Board.IsFresh() || Board.GetPairing() != FirstMatch + 2 || !AllStanding(Board))
        {
            if (Age >= 30.) Report(Board, TEXT("four-pilot rematch"), false);
            return;
        }
        if (!CheckReset(Board, 1)) return;
        UE_LOG(LogTemp, Display, TEXT("Duel teams check PASSED | %s"), *Board.Summary());
        GetWorld()->GetTimerManager().ClearTimer(Timer);
        return Next(Now);
    default:
        return;
    }
}

void URangeDuelTeamsCheck::ClientStep(ARangeDuelGameState& Board, double Now)
{
    const auto* PC = GetWorld()->GetFirstPlayerController();
    const APlayerState* Me = PC ? PC->PlayerState.Get() : nullptr;
    if (!Me) return;
    const int32 Seat = Board.SeatOf(Me);
    const FString Seen = FString::Printf(TEXT("seat %d team %d | %s | %s | %s | %s"), Seat + 1, Board.TeamOf(Me) + 1,
        *Board.Summary(), *Board.Outcome(Me), *Board.Headline(), *Board.Detail(Me));
    if (Seen != LastSeen)
    {
        LastSeen = Seen;
        UE_LOG(LogTemp, Display, TEXT("Duel teams seen | %s"), *Seen);
    }
    const auto& Final = Board.GetMatchResult();
    if (Board.IsPaired() && Final.Pairing && Final.Pairing != VotedPairing && Final.Pilots.Num() == 4 && Seat != INDEX_NONE)
    {
        if (Seat == 3 && Final.ReadyMask == 7 && LastVoteAt < 0.) LastVoteAt = Now + 1.5;
        if (Seat < 3 || (LastVoteAt >= 0. && Now >= LastVoteAt))
        {
            if (auto* Pilot = Cast<ARangeDuelController>(GetWorld()->GetFirstPlayerController()))
            {
                VotedPairing = Final.Pairing;
                UE_LOG(LogTemp, Display, TEXT("Duel team result | seat=%d outcome=%s score=%d-%d rows=%d"),
                    Seat, *Board.Outcome(Me), Final.WinsA, Final.WinsB, Final.Pilots.Num());
                Pilot->ServerRequestRematch(Final.Pairing);
            }
        }
    }
    if (!FirstMatch && Board.IsPaired()) FirstMatch = Board.GetPairing();
    // The pilot in seat 4 leaves two seconds into the first match's fourth round.
    if (Seat != 3 || !Board.IsPaired() || Board.GetPairing() != FirstMatch || Board.GetRound() < 4 || Board.SecondsToRestart() >= 0) return;
    if (LeaveAt < 0.) LeaveAt = Now + 2.;
    if (Now < LeaveAt) return;
    UE_LOG(LogTemp, Display, TEXT("Duel teams seen | leaving seat 4 | %s"), *Board.Summary());
    GetWorld()->GetTimerManager().ClearTimer(Timer);
    FPlatformMisc::RequestExitWithStatus(false, 0);
}
