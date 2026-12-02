#pragma once

#include "CoreMinimal.h"
#include "Templates/UniquePtr.h"
#include <vector>

namespace CanyonAI2017 { struct FCuratedBuild; }

class ARangeWalker;
class UWorld;

// The shared trained Canyon team pilot flying real walkers. Every bot seat runs the native actor (Content/CanyonAI/pilot.bin) on a
// cockpit observation built from its own walker's instruments, injuries, terrain line of sight and its team's radio picture, and
// drives the walker only through ARangeWalker::ApplyBotCommand. Nothing here steps a separate battle: the gym types are used as a
// mirror that is rewritten from the live walkers every frame, then read by the same Observe and command layer the actor trained on.
// A seat whose walker is not IsBotPilot() (the optional human) is observed, never driven.
class FCanyonLivePilots
{
public:
    FCanyonLivePilots();
    ~FCanyonLivePilots();
    FCanyonLivePilots(const FCanyonLivePilots&) = delete;
    FCanyonLivePilots& operator=(const FCanyonLivePilots&) = delete;

    // Walkers ordered by team then slot (2 * TeamSize), BuildIndices into the supplied match roster, including any player-owned fit.
    // Loads pilot.bin, canyon_tactical_map.bin and canyon_geometry.bin from <ProjectContentDir>/CanyonAI. Returns false (and logs
    // an error naming the reason) on any missing or invalid input; a failed instance never drives anything.
    // Options: the match's travel options (StartMatch). The 2v2 wingmate keys CanyonWingmateTeam=0|1|both and CanyonWingmateRecord are
    // read from them as well as from the command line (the command line wins, as for CanyonBattleSeed). See CanyonWingmate.h.
    bool Initialize(UWorld* World, const TArray<ARangeWalker*>& Walkers, const TArray<int32>& BuildIndices,
                    std::vector<CanyonAI2017::FCuratedBuild>&& MatchRoster, int32 TeamSize, int32 Seed, double MatchSeconds, const FString& Options = FString());
    void Tick(float DeltaSeconds);

    bool IsReady() const;
    const FString& GetError() const { return Error; }

    // Jump-jet attribution for a seat: burns the actor asked for, burns started by the poptart / search-peek assist, and whether the
    // jets the walker holds right now were asked for by the assist (false for policy jets, human seats and grounded walkers).
    struct FJetStats
    {
        int32 PolicyBurns = 0;
        int32 AssistBurns = 0;
        int32 SearchPeeks = 0;
    };
    FJetStats GetJetStats(int32 Seat) const;
    bool IsJetAssisted(const ARangeWalker* Walker) const;
    int32 GetDecisionCount() const;

    // 2v2 wingmate trace (CanyonWingmate.h, log lines "CanyonWingmate {json}"). Both calls are optional and do nothing unless the trace
    // is on. NoteEnemyDamage: damage a seat landed on an enemy (fills "dealt"). FinishWingmateTrace: close the trace with the result
    // (winner -1 draw, 0 or 1); without it the trace closes with reason "shutdown" and winner -2 when this object is destroyed.
    void NoteEnemyDamage(const ARangeWalker& Shooter, float Amount);
    void FinishWingmateTrace(int32 WinningTeam, const TCHAR* Reason, double MatchElapsed);
    bool IsWingmateRecording() const;

private:
    struct FImpl;
    TUniquePtr<FImpl> Impl;
    FString Error;
};
