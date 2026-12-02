#include "RangeDuelGameState.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Net/UnrealNetwork.h"

void ARangeDuelGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ARangeDuelGameState, PilotA);
    DOREPLIFETIME(ARangeDuelGameState, PilotB);
    DOREPLIFETIME(ARangeDuelGameState, NameA);
    DOREPLIFETIME(ARangeDuelGameState, NameB);
    DOREPLIFETIME(ARangeDuelGameState, Departed);
    DOREPLIFETIME(ARangeDuelGameState, Pairing);
    DOREPLIFETIME(ARangeDuelGameState, Round);
    DOREPLIFETIME(ARangeDuelGameState, WinsA);
    DOREPLIFETIME(ARangeDuelGameState, WinsB);
    DOREPLIFETIME(ARangeDuelGameState, Draws);
    DOREPLIFETIME(ARangeDuelGameState, LastResult);
    DOREPLIFETIME(ARangeDuelGameState, RestartTime);
    DOREPLIFETIME(ARangeDuelGameState, bTeams);
    DOREPLIFETIME(ARangeDuelGameState, bTeamsOpen);
    DOREPLIFETIME(ARangeDuelGameState, Seats);
    DOREPLIFETIME(ARangeDuelGameState, DownSeats);
    DOREPLIFETIME(ARangeDuelGameState, FinalResult);
    DOREPLIFETIME(ARangeDuelGameState, RoundDeadline);
}

int32 ARangeDuelGameState::SeatOf(const APlayerState* Pilot) const
{
    if (!bTeams || !Pilot) return INDEX_NONE;
    const int32 Seat = Seats.IndexOfByPredicate([Pilot](const APlayerState* Holder){ return Holder == Pilot; });
    return Seat < TeamSeats ? Seat : INDEX_NONE;
}

int32 ARangeDuelGameState::TeamOf(const APlayerState* Pilot) const
{
    return TeamOfSeat(SeatOf(Pilot));
}

APlayerState* ARangeDuelGameState::GetSeatPilot(int32 Seat) const
{
    return bTeams && Seats.IsValidIndex(Seat) ? Seats[Seat].Get() : nullptr;
}

bool ARangeDuelGameState::AreAllies(const APlayerState* A, const APlayerState* B) const
{
    const int32 Team = TeamOf(A);
    return A != B && Team != INDEX_NONE && Team == TeamOf(B);
}

bool ARangeDuelGameState::AreAllies(const APawn* A, const APawn* B) const
{
    return A && B && AreAllies(A->GetPlayerState(), B->GetPlayerState());
}

void ARangeDuelGameState::BeginTeams()
{
    bTeams = true;
    Seats.SetNum(TeamSeats);
    ForceNetUpdate();
}

int32 ARangeDuelGameState::TakeSeat(APlayerState* Pilot)
{
    if (!bTeams || !Pilot) return INDEX_NONE;
    if (const int32 Held = SeatOf(Pilot); Held != INDEX_NONE) return Held;
    const int32 Seat = Seats.IndexOfByPredicate([](const APlayerState* Holder){ return !IsValid(Holder); });
    if (Seat == INDEX_NONE) return INDEX_NONE;
    Seats[Seat] = Pilot;
    UE_LOG(LogTemp, Display, TEXT("Duel teams | seat %d team %d | %s"), Seat + 1, TeamOfSeat(Seat) + 1, *SeatName(Seat));
    ForceNetUpdate();
    return Seat;
}

bool ARangeDuelGameState::MusterTeams()
{
    if (!bTeams || bTeamsOpen || Seats.ContainsByPredicate([](const APlayerState* Holder){ return !IsValid(Holder); })) return false;
    bTeamsOpen = true;
    StartSeries();
    UE_LOG(LogTemp, Display, TEXT("Duel match %d | %s vs %s | score 0-0"), Pairing, *TeamNames(0), *TeamNames(1));
    ForceNetUpdate();
    return true;
}

void ARangeDuelGameState::DecideTeams(int32 Team)
{
    if (bTeams) ScoreRound(Team == 0 || Team == 1 ? Team : INDEX_NONE);
}

void ARangeDuelGameState::SetDownSeats(uint8 Down)
{
    if (DownSeats == Down) return;
    DownSeats = Down;
    ForceNetUpdate();
}

FString ARangeDuelGameState::SeatName(int32 Seat) const
{
    const APlayerState* Pilot = GetSeatPilot(Seat);
    const FString Name = Pilot ? Pilot->GetPlayerName() : FString();
    return Name.IsEmpty() ? FString::Printf(TEXT("Pilot %d"), Seat + 1) : Name;
}

FString ARangeDuelGameState::TeamNames(int32 Team) const
{
    return SeatName(Team) + TEXT(" + ") + SeatName(Team + 2);
}

bool ARangeDuelGameState::Pair(APlayerState* First, APlayerState* Second)
{
    if (!First || !Second || First == Second) return false;
    // Seats can swap between rounds; the same two pilots keep their score.
    if ((PilotA == First && PilotB == Second) || (PilotA == Second && PilotB == First)) return false;
    PilotA = First;
    PilotB = Second;
    NameA = First->GetPlayerName();
    NameB = Second->GetPlayerName();
    if (NameA.IsEmpty() || NameA == NameB) NameA = TEXT("Pilot 1");
    if (NameB.IsEmpty() || NameA == NameB) NameB = TEXT("Pilot 2");
    StartSeries();
    UE_LOG(LogTemp, Display, TEXT("Duel pairing %d | %s vs %s | score 0-0"), Pairing, *NameA, *NameB);
    ForceNetUpdate();
    return true;
}

void ARangeDuelGameState::Depart(const APlayerState* Leaving)
{
    const int32 Seat = SeriesSeat(Leaving);
    if (Seat == INDEX_NONE) return;
    FinalResult.ReadyMask = 0;
    RoundDeadline = RestartTime = -1.;
    if (bTeams)
    {
        // The seat is free for a newcomer; the others keep theirs. The match and its score end with the lineup.
        Departed = SeatName(Seat);
        Seats[Seat] = nullptr;
        if (bTeamsOpen) UE_LOG(LogTemp, Display, TEXT("Duel match %d ended | %s left | %s"), Pairing, *Departed, *Summary());
        bTeamsOpen = false;
        LastResult = -2;
        DownSeats &= ~(1u << Seat);
        ForceNetUpdate();
        return;
    }
    Departed = Leaving == PilotA ? NameA : NameB;
    UE_LOG(LogTemp, Display, TEXT("Duel pairing %d ended | %s left | %s"), Pairing, *Departed, *Summary());
    PilotA = PilotB = nullptr;
    LastResult = -2;
    ForceNetUpdate();
}

void ARangeDuelGameState::BeginCountdown(double ServerTime)
{
    RestartTime = ServerTime;
    ForceNetUpdate();
}

void ARangeDuelGameState::Decide(const APlayerState* Winner)
{
    if (!bTeams) ScoreRound(SeriesSeat(Winner));
}

int32 ARangeDuelGameState::SeriesSeat(const APlayerState* Pilot) const
{
    if (!Pilot) return INDEX_NONE;
    if (bTeams) return SeatOf(Pilot);
    return Pilot == PilotA ? 0 : Pilot == PilotB ? 1 : INDEX_NONE;
}

void ARangeDuelGameState::StartSeries()
{
    ++Pairing;
    Round = 1;
    WinsA = WinsB = Draws = 0;
    LastResult = -2;
    RestartTime = -1.;
    DownSeats = 0;
    Departed.Reset();
    FinalResult = FRangeDuelMatchResult{};
    for (double& Amount : PilotDamage) Amount = 0.;
    StartRoundClock();
}

void ARangeDuelGameState::StartRoundClock()
{
    RoundDamage[0] = RoundDamage[1] = 0.;
    RoundDeadline = IsPaired() ? GetServerWorldTimeSeconds() + RoundLength : -1.;
}

void ARangeDuelGameState::RecordDamage(const APlayerState* Shooter, const APlayerState* Victim, float Amount)
{
    if (!IsPaired() || HasRoundDecision() || IsMatchFinished() || Amount <= 0.f) return;
    const int32 From = SeriesSeat(Shooter), To = SeriesSeat(Victim);
    if (From == INDEX_NONE || To == INDEX_NONE || TeamOfSeat(From) == TeamOfSeat(To)) return;
    PilotDamage[From] += Amount;
    RoundDamage[TeamOfSeat(From)] += Amount;
}

void ARangeDuelGameState::ScoreRound(int32 WinningSide)
{
    if (!IsPaired() || HasRoundDecision() || IsMatchFinished()) return;
    LastResult = WinningSide;
    if (WinningSide == 0) ++WinsA;
    else if (WinningSide == 1) ++WinsB;
    else ++Draws;
    RoundDeadline = -1.;
    const FString Result = WinningSide < 0 ? FString(TEXT("draw"))
        : (bTeams ? FString::Printf(TEXT("team %d"), WinningSide + 1) : WinningSide == 0 ? NameA : NameB) + TEXT(" wins");
    UE_LOG(LogTemp, Display, TEXT("Duel round %d | %s | %s"), Round, *Result, *Summary());
    if (WinsA == WinsToFinish || WinsB == WinsToFinish)
    {
        FinalResult.Pairing = Pairing;
        FinalResult.Winner = WinningSide;
        FinalResult.WinsA = WinsA;
        FinalResult.WinsB = WinsB;
        FinalResult.Draws = Draws;
        for (int32 Seat = 0; Seat < (bTeams ? TeamSeats : 2); ++Seat)
        {
            const APlayerState* Pilot = bTeams ? GetSeatPilot(Seat) : Seat == 0 ? PilotA.Get() : PilotB.Get();
            auto& Row = FinalResult.Pilots.AddDefaulted_GetRef();
            Row.PlayerId = Pilot->GetPlayerId();
            Row.Name = bTeams ? SeatName(Seat) : Seat == 0 ? NameA : NameB;
            Row.Team = TeamOfSeat(Seat);
            Row.Damage = float(PilotDamage[Seat]);
        }
        RestartTime = -1.;
        UE_LOG(LogTemp, Display, TEXT("Duel series finished | %s"), *Summary());
    }
    ForceNetUpdate();
}

void ARangeDuelGameState::DecideTimeout(int32 StandingA, int32 StandingB)
{
    // Compare whole damage points, the same precision a pilot sees in the results.
    const int32 A = FMath::RoundToInt(RoundDamage[0]), B = FMath::RoundToInt(RoundDamage[1]);
    const int32 Lead = StandingA != StandingB ? StandingA - StandingB : A - B;
    UE_LOG(LogTemp, Display, TEXT("Duel time limit | standing %d-%d | damage %d-%d"), StandingA, StandingB, A, B);
    ScoreRound(Lead > 0 ? 0 : Lead < 0 ? 1 : INDEX_NONE);
}

bool ARangeDuelGameState::IsRematchReady(int32 PlayerId) const
{
    const int32 Row = FinalResult.Pilots.IndexOfByPredicate([PlayerId](const auto& Pilot){ return Pilot.PlayerId == PlayerId; });
    return Row != INDEX_NONE && (FinalResult.ReadyMask & (1u << Row)) != 0;
}

void ARangeDuelGameState::VoteRematch(const APlayerState* Pilot, int32 FinishedPairing)
{
    if (!IsPaired() || !IsMatchFinished() || FinishedPairing != FinalResult.Pairing) return;
    const int32 Seat = SeriesSeat(Pilot);
    if (!FinalResult.Pilots.IsValidIndex(Seat) || FinalResult.Pilots[Seat].PlayerId != Pilot->GetPlayerId()) return;
    const uint8 Bit = uint8(1u << Seat);
    if (FinalResult.ReadyMask & Bit) return;
    FinalResult.ReadyMask |= Bit;
    UE_LOG(LogTemp, Display, TEXT("Duel rematch vote | pairing=%d seat=%d mask=%u"), Pairing, Seat, unsigned(FinalResult.ReadyMask));
    ForceNetUpdate();
}

bool ARangeDuelGameState::StartRematchIfReady()
{
    if (!IsMatchFinished() || !IsPaired() ||
        FinalResult.ReadyMask != (1u << (bTeams ? TeamSeats : 2)) - 1u) return false;
    StartSeries();
    UE_LOG(LogTemp, Display, TEXT("Duel rematch started | %s"), *Summary());
    ForceNetUpdate();
    return true;
}

void ARangeDuelGameState::EndCountdown()
{
    if (IsPaired() && IsMatchFinished()) return;
    if (IsPaired() && HasRoundDecision()) ++Round;
    StartRoundClock();
    LastResult = -2;
    RestartTime = -1.;
    ForceNetUpdate();
}

int32 ARangeDuelGameState::SecondsToRestart() const
{
    return RestartTime < 0. ? -1 : FMath::Max(0, FMath::CeilToInt(float(RestartTime - GetServerWorldTimeSeconds())));
}

int32 ARangeDuelGameState::SecondsRemaining() const
{
    return RoundDeadline < 0. ? -1 : FMath::Max(0, FMath::CeilToInt32(RoundDeadline - GetServerWorldTimeSeconds()));
}

FString ARangeDuelGameState::RoundLabel() const
{
    const int32 Remaining = FMath::Max(0, SecondsRemaining());
    return FString::Printf(TEXT("Round %d  /  first to %d  /  %d:%02d"), Round, WinsToFinish, Remaining / 60, Remaining % 60);
}

FString ARangeDuelGameState::Headline() const
{
    if (bTeams)
    {
        const int32 Seated = Seats.FilterByPredicate([](const APlayerState* Holder){ return IsValid(Holder); }).Num();
        if (!bTeamsOpen)
            return Departed.IsEmpty() ? FString::Printf(TEXT("2v2  /  waiting for pilots  %d of 4 seated"), Seated)
                : FString::Printf(TEXT("%s left  /  waiting for pilots  %d of 4 seated"), *Departed, Seated);
        FString Line = FString::Printf(TEXT("TEAM 1  %s   %d  -  %d   %s  TEAM 2"), *TeamNames(0), WinsA, WinsB, *TeamNames(1));
        if (Draws) Line += FString::Printf(TEXT("    %d drawn"), Draws);
        return Line;
    }
    if (!IsPaired())
        return Departed.IsEmpty() ? FString(TEXT("Waiting for a second pilot"))
                                  : FString::Printf(TEXT("%s left  /  waiting for a new pilot"), *Departed);
    FString Line = FString::Printf(TEXT("%s  %d  -  %d  %s"), *NameA, WinsA, WinsB, *NameB);
    if (Draws) Line += FString::Printf(TEXT("    %d drawn"), Draws);
    return Line;
}

FString ARangeDuelGameState::Outcome(const APlayerState* Viewer) const
{
    if (Viewer && IsMatchFinished())
        for (const auto& Row : FinalResult.Pilots)
            if (Row.PlayerId == Viewer->GetPlayerId()) return Row.Team == FinalResult.Winner ? TEXT("won") : TEXT("lost");
    if (RestartTime < 0.) return TEXT("playing");
    if (LastResult == -2) return TEXT("pending");
    if (LastResult == -1) return TEXT("draw");
    if (bTeams) return Viewer && TeamOf(Viewer) == LastResult ? TEXT("won") : TEXT("lost");
    return Viewer && Viewer == (LastResult == 0 ? PilotA : PilotB) ? TEXT("won") : TEXT("lost");
}

FString ARangeDuelGameState::Detail(const APlayerState* Viewer) const
{
    if (IsMatchFinished() && IsPaired()) return TEXT("MATCH COMPLETE");
    const int32 Seconds = SecondsToRestart();
    if (bTeams) return TeamDetail(Viewer, Seconds);
    if (!IsPaired()) return Seconds < 0 ? FString() : FString::Printf(TEXT("Respawning in %d"), Seconds);
    if (Seconds < 0) return RoundLabel();
    FString Result;
    if (LastResult == -2) Result = FString::Printf(TEXT("Round %d over"), Round);
    else if (LastResult == -1) Result = FString::Printf(TEXT("DRAW  /  round %d shared"), Round);
    else Result = FString::Printf(TEXT("%s  /  round %d to %s"), Outcome(Viewer) == TEXT("won") ? TEXT("VICTORY") : TEXT("DEFEAT"),
        Round, LastResult == 0 ? *NameA : *NameB);
    return FString::Printf(TEXT("%s  /  next round in %d"), *Result, Seconds);
}

FString ARangeDuelGameState::TeamDetail(const APlayerState* Viewer, int32 Seconds) const
{
    // The viewer's own side first: its team, its wingman and who is still standing on each side.
    const int32 Seat = SeatOf(Viewer);
    const int32 Team = TeamOfSeat(Seat);
    int32 Standing[2] = {0, 0};
    for (int32 Other = 0; Other < TeamSeats; ++Other)
        if (IsValid(GetSeatPilot(Other)) && !IsSeatDown(Other)) ++Standing[TeamOfSeat(Other)];
    FString Side;
    if (Team != INDEX_NONE)
    {
        const int32 Wingman = Seat < 2 ? Seat + 2 : Seat - 2;
        const FString Mate = IsValid(GetSeatPilot(Wingman)) ? SeatName(Wingman) + (IsSeatDown(Wingman) ? TEXT(" (down)") : TEXT("")) : TEXT("open seat");
        Side = FString::Printf(TEXT("TEAM %d  with %s%s"), Team + 1, *Mate, IsSeatDown(Seat) ? TEXT("  /  you are down") : TEXT(""));
    }
    const int32 Ours = Team == 1 ? 1 : 0;
    const FString Count = FString::Printf(TEXT("%d v %d standing"), Standing[Ours], Standing[1 - Ours]);
    if (!bTeamsOpen)
    {
        FString Line = Side.IsEmpty() ? FString(TEXT("Warm-up, not scored")) : Side + TEXT("  /  warm-up, not scored");
        return Seconds < 0 ? Line : Line + FString::Printf(TEXT("  /  respawning in %d"), Seconds);
    }
    if (Seconds < 0) return FString::Printf(TEXT("%s  /  %s  /  %s"), *RoundLabel(), *Side, *Count);
    FString Result;
    if (LastResult == -2) Result = FString::Printf(TEXT("Round %d over"), Round);
    else if (LastResult == -1) Result = FString::Printf(TEXT("DRAW  /  round %d shared"), Round);
    else Result = FString::Printf(TEXT("%s  /  round %d to team %d"), Outcome(Viewer) == TEXT("won") ? TEXT("VICTORY") : TEXT("DEFEAT"),
        Round, LastResult + 1);
    return FString::Printf(TEXT("%s  /  next round in %d"), *Result, Seconds);
}

FString ARangeDuelGameState::Summary() const
{
    if (bTeams)
        return FString::Printf(TEXT("match=%d round=%d team1=%s %d-%d team2=%s draws=%d result=%d"),
            Pairing, Round, *TeamNames(0), WinsA, WinsB, *TeamNames(1), Draws, LastResult);
    return FString::Printf(TEXT("pairing=%d round=%d %s %d-%d %s draws=%d result=%d"),
        Pairing, Round, *NameA, WinsA, WinsB, *NameB, Draws, LastResult);
}
