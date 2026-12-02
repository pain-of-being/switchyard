#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RangeDuelTeamsCheck.generated.h"

class ARangeDuelGameState;
class ARangeDuelWalker;
class APlayerState;

// -DuelTeamsCheck with a -DuelTeams host: the four-seat 2v2 rules check. The host checks seats, spawns and allied
// protection, then destroys mechs on a fixed schedule through the real round rules: a lone loss that must not end the
// round, a team win, a trade inside the window that draws, a loss just outside it, a departure into warm-up and a
// fresh match for a newcomer. Each client logs the board text it sees, and the pilot in seat four leaves on cue.
UCLASS()
class URangeDuelTeamsCheck : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;

private:
    void Step();
    void HostStep(ARangeDuelGameState& Board, double Now);
    void ClientStep(ARangeDuelGameState& Board, double Now);
    ARangeDuelWalker* Seated(const ARangeDuelGameState& Board, int32 Seat) const;
    bool AllStanding(const ARangeDuelGameState& Board) const;
    void Wreck(const ARangeDuelGameState& Board, int32 Seat);
    bool CheckSpawns(const ARangeDuelGameState& Board);
    bool CheckAllies(const ARangeDuelGameState& Board);
    bool CheckReset(const ARangeDuelGameState& Board, int32 Round);
    void Next(double Now);
    // Logs one stage's verdict; a failure stops the check.
    bool Report(const ARangeDuelGameState& Board, const TCHAR* What, bool bOk, const FString& Detail = FString());

    FTimerHandle Timer;
    int32 Stage = 0;
    double StageAt = 0.;
    int32 FirstMatch = 0;
    TWeakObjectPtr<APlayerState> Lineup[4];
    FVector SpawnAt[4]{};
    // Client side.
    FString LastSeen;
    double LeaveAt = -1., LastVoteAt = -1.;
    int32 VotedPairing = 0;
};
