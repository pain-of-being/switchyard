#pragma once
#include "GameFramework/GameStateBase.h"
#include "RangeDuelGameState.generated.h"

class APawn;

// Copied at match end so both pilots can still read the result after an opponent leaves.
USTRUCT()
struct FRangeDuelPilotResult
{
    GENERATED_BODY()
    UPROPERTY() int32 PlayerId = INDEX_NONE;
    UPROPERTY() FString Name;
    UPROPERTY() int32 Team = INDEX_NONE;
    UPROPERTY() float Damage = 0.f;
};

USTRUCT()
struct FRangeDuelMatchResult
{
    GENERATED_BODY()
    UPROPERTY() int32 Pairing = 0;
    UPROPERTY() int32 Winner = INDEX_NONE;
    UPROPERTY() int32 WinsA = 0;
    UPROPERTY() int32 WinsB = 0;
    UPROPERTY() int32 Draws = 0;
    UPROPERTY() TArray<FRangeDuelPilotResult> Pilots;
    UPROPERTY() uint8 ReadyMask = 0;
};

UCLASS()
class ARangeDuelGameState : public AGameStateBase
{
    GENERATED_BODY()
public:
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // Server: the two pilots holding mechs, seat one first. Any other pair starts a fresh 0-0 pairing with no
    // countdown; returns true when it does.
    bool Pair(APlayerState* First, APlayerState* Second);
    // Server: a pilot left. Their pairing ends and its score is not carried to the next opponent.
    void Depart(const APlayerState* Leaving);
    void BeginCountdown(double ServerTime);
    // Server: the round's winner, or nullptr for a draw.
    void Decide(const APlayerState* Winner);
    void EndCountdown();

    // Team match: four stable seats on two teams. A pilot keeps its seat across rounds; team = seat % 2, so seats 0 and
    // 2 are team one and seats 1 and 3 team two. Replicated, so these answer on every machine.
    static constexpr int32 TeamSeats = 4;
    bool IsTeamMatch() const { return bTeams; }
    // 0-3, or INDEX_NONE for an unseated pilot or a 1v1 duel.
    int32 SeatOf(const APlayerState* Pilot) const;
    // 0 or 1, or INDEX_NONE for an unseated pilot or a 1v1 duel.
    int32 TeamOf(const APlayerState* Pilot) const;
    static int32 TeamOfSeat(int32 Seat) { return Seat >= 0 && Seat < TeamSeats ? Seat % 2 : INDEX_NONE; }
    APlayerState* GetSeatPilot(int32 Seat) const;
    // Two different pilots seated on the same team; always false in a 1v1 duel.
    bool AreAllies(const APlayerState* A, const APlayerState* B) const;
    bool AreAllies(const APawn* A, const APawn* B) const;

    // Server, team match: enabled once before anyone is seated.
    void BeginTeams();
    // Server: Pilot's seat, or the lowest free one for a newcomer; INDEX_NONE when all four are taken.
    int32 TakeSeat(APlayerState* Pilot);
    // Server: four seated pilots not yet being scored start a fresh 0-0 match with no countdown; true when they do.
    // A departure (Depart) vacates that pilot's seat and ends the match.
    bool MusterTeams();
    // Server: the round's winning team, or -1 for a draw.
    void DecideTeams(int32 Team);
    // Server: the seats whose mechs are destroyed this round, bit per seat.
    void SetDownSeats(uint8 Seats);
    bool IsSeatDown(int32 Seat) const { return Seat >= 0 && Seat < TeamSeats && (DownSeats >> Seat & 1u); }

    bool IsPaired() const { return bTeams ? bTeamsOpen : PilotA && PilotB; }
    int32 GetPairing() const { return Pairing; }
    int32 GetRound() const { return Round; }
    // A pairing that has not finished a round yet.
    bool IsFresh() const { return IsPaired() && Round == 1 && !WinsA && !WinsB && !Draws; }
    static constexpr int32 WinsToFinish = 2;
    void SetRoundLength(int32 Seconds) { RoundLength = FMath::Clamp(Seconds, 10, 1800); }
    int32 SecondsRemaining() const;
    void DecideTimeout(int32 StandingA, int32 StandingB);
    void RecordDamage(const APlayerState* Shooter, const APlayerState* Victim, float Amount);
    const FRangeDuelMatchResult& GetMatchResult() const { return FinalResult; }
    bool IsMatchFinished() const { return FinalResult.Pairing != 0; }
    bool HasRoundDecision() const { return LastResult != -2; }
    bool IsRematchReady(int32 PlayerId) const;
    void VoteRematch(const APlayerState* Pilot, int32 FinishedPairing);
    bool StartRematchIfReady();
    // The attributed score, identical for both pilots.
    FString Headline() const;
    // The round and countdown from Viewer's side.
    FString Detail(const APlayerState* Viewer) const;
    // "playing", "pending", "won", "lost" or "draw" for Viewer.
    FString Outcome(const APlayerState* Viewer) const;
    // One line for logs and drills, identical on the server and both clients.
    FString Summary() const;
    // Whole seconds until the next round, or -1 when none is due.
    int32 SecondsToRestart() const;

private:
    UPROPERTY(Replicated) TObjectPtr<APlayerState> PilotA;
    UPROPERTY(Replicated) TObjectPtr<APlayerState> PilotB;
    UPROPERTY(Replicated) FString NameA;
    UPROPERTY(Replicated) FString NameB;
    UPROPERTY(Replicated) FString Departed;
    UPROPERTY(Replicated) int32 Pairing = 0;
    UPROPERTY(Replicated) int32 Round = 1;
    UPROPERTY(Replicated) int32 WinsA = 0;
    UPROPERTY(Replicated) int32 WinsB = 0;
    UPROPERTY(Replicated) int32 Draws = 0;
    // -2 while the round is undecided, -1 for a draw, 0 or 1 for the winning seat.
    UPROPERTY(Replicated) int32 LastResult = -2;
    // Server world time at which the next round starts, or -1.
    UPROPERTY(Replicated) double RestartTime = -1.;
    // Team match: WinsA/WinsB and LastResult 0/1 then belong to team one and team two.
    UPROPERTY(Replicated) bool bTeams = false;
    UPROPERTY(Replicated) bool bTeamsOpen = false;
    UPROPERTY(Replicated) TArray<TObjectPtr<APlayerState>> Seats;
    UPROPERTY(Replicated) uint8 DownSeats = 0;
    UPROPERTY(Replicated) FRangeDuelMatchResult FinalResult;
    UPROPERTY(Replicated) double RoundDeadline = -1.;
    int32 RoundLength = 300;
    double PilotDamage[TeamSeats]{};
    double RoundDamage[2]{};

    int32 SeriesSeat(const APlayerState* Pilot) const;
    void StartSeries();
    void StartRoundClock();
    void ScoreRound(int32 WinningSide);
    FString RoundLabel() const;
    FString SeatName(int32 Seat) const;
    FString TeamNames(int32 Team) const;
    FString TeamDetail(const APlayerState* Viewer, int32 Seconds) const;
};
