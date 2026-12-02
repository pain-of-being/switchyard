#pragma once
#include "RangeGameMode.h"
#include "RangeDuelGameMode.generated.h"

class ARangeDuelWalker;
class ARangeDuelGameState;

UCLASS()
class ARangeDuelGameMode : public ARangeGameMode
{
    GENERATED_BODY()
public:
    ARangeDuelGameMode();
    virtual void StartPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& Id, FString& Error) override;
    virtual void RestartPlayer(AController* Controller) override;
    virtual void PostLogin(APlayerController* NewPlayer) override;
    virtual void ChangeName(AController* Controller, const FString& NewName, bool NameChange) override;
    virtual void Logout(AController* Exiting) override;
    virtual FString InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId,
        const FString& Options, const FString& Portal) override;
    // Server: -DuelTeams on the host's command line seats four pilots on two teams. Clients ask the board instead.
    static bool UsesTeams();
    void RequestRematch(APlayerState* Pilot, int32 FinishedPairing);
    static FRangeContact SceneTrace(UWorld* World, const FVector& Start, const FVector& End,
        const ARangeWalker* Shooter, double From = -1., double To = -1.);
    void SetTraceTime(double From, double To) { TraceFrom = From; TraceTo = To; }
    FRangeContact QueryDuel(const FVector& Start, const FVector& End, const ARangeWalker* Shooter, FVector2D FrameRange) const;
    double SimulationTime() const { return SimTime; }
    // Any armor or structure lost anywhere on the mech.
    static bool IsDamaged(const ARangeWalker& Walker);
    // During the fire phase a hitscan contact waits until every pilot has fired this tick; true if it was held.
    bool DeferContact(ARangeDuelWalker& Shooter, const FRangeContact& Contact, int32 Mount, float Amount, double FlightTime);
    static constexpr double Step = 1. / 60.;
    static constexpr double RespawnDelay = 6.;
    // Shots already in flight may still land: a pilot destroyed this soon after the first loss shares a drawn round.
    static constexpr double TradeWindow = .5;
private:
    void ReportSeats(const AController* Leaving = nullptr) const;
    bool OpenPairing(TArrayView<ARangeDuelWalker*> Walkers);
    void UpdateRound(TArrayView<ARangeDuelWalker*> Walkers);
    void CheckRoundDeadline(ARangeDuelGameState& Board, int32 StandingA, int32 StandingB);
    void UpdateTeamRound(TArrayView<ARangeDuelWalker*> Walkers);
    void Respawn(TArrayView<ARangeDuelWalker* const> Pawns);
    void LandDeferredContacts();
    struct FDeferredContact
    {
        TWeakObjectPtr<ARangeDuelWalker> Shooter;
        FRangeContact Contact;
        int32 Mount = 0;
        float Amount = 0.f;
        double FlightTime = -1.;
    };
    TArray<FDeferredContact> Deferred;
    bool bFirePhase = false;
    TMap<TWeakObjectPtr<APlayerController>, FString> PilotIds;
    TMap<TWeakObjectPtr<APlayerController>, FString> Callsigns;
    void ChooseSpawns();
    void ChooseTeamSpawns();
    FVector Spawns[2]{};
    // Team match: one ground spawn per seat. Seats 0 and 1 stand at the duel's two ends, each wingman beside its lead.
    FVector SeatSpawns[4]{};
    bool bSpawnsReady = false;
    double RestartAt = -1., DecideAt = -1.;
    double SimTime = 0., Remainder = 0.;
    double TraceFrom = -1., TraceTo = -1.;
};
