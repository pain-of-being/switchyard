#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RangeCanyonBattle.generated.h"

class ARangeArena;
class ARangeWalker;
class ARangeBattleCamera;
class FCanyonLivePilots;
struct FRangeContact;
namespace Armory { struct FWeaponDefinition; }

UCLASS()
class ARangeCanyonBattle : public AActor
{
    GENERATED_BODY()
public:
    ARangeCanyonBattle();
    static FString RecordingsDirectory();
    bool StartMatch(const ARangeArena& Arena, const FString& Format, const FString& Options);
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    int32 TeamOf(const ARangeWalker* Pilot) const;
    bool Opponents(const ARangeWalker* A, const ARangeWalker* B) const;
    const TArray<ARangeWalker*>& GetPilots() const { return Pilots; }
    void RecordRelease(const ARangeWalker& Pilot, const TCHAR* Weapon, int32 Count, int32 Mount);
    bool IsRecordingSweepNow() const { return !bFinished && Elapsed >= SweepFrom && Elapsed <= SweepTo; }
    void RecordBlockingSweep(int32 Seat, const TCHAR* Phase, const FVector& Delta, const FHitResult& Hit) const;
    bool IsRecordingCombat() const { return bLogCombat && !bFinished; }
    void RecordLandedHit(const ARangeWalker& Shooter, const ARangeWalker& Victim, int32 Mount,
                         const TCHAR* Weapon, const TCHAR* Region, float Armor, float Structure);
    int8 RecordBoltLaunch(const ARangeWalker& Pilot, const Armory::FWeaponDefinition& Weapon, int32 Projectiles);
    void RecordBoltResolution(const ARangeWalker& Pilot, int8 Cohort, const FRangeContact& Hit, double TravelCm, float IntentDistanceCm);
    void RecordBeamTick(const ARangeWalker& Pilot, const Armory::FWeaponDefinition& Weapon, const FRangeContact& Hit, double Nominal);
    void RecordClearedBolt(const ARangeWalker& Pilot, int8 Cohort);
    void RecordEnemyDamage(const ARangeWalker& Shooter, float Amount);
    const FString& GetResult() const { return Result; }
    double ElapsedSeconds() const { return Elapsed; }
    int32 SecondsLeft() const { return FMath::Max(0,FMath::CeilToInt(TimeLimit-Elapsed)); }
    int32 Survivors(int32 Team) const { return Alive[Team]; }
    bool IsFinished() const { return bFinished; }
    // The free camera's controls and selection (RangeBattleSpectator.h); null without a free camera.
    const class FRangeBattleSpectator* GetSpectator() const { return Spectator.Get(); }

private:
    UPROPERTY() TArray<ARangeWalker*> Pilots;
    UPROPERTY() ARangeBattleCamera* Camera = nullptr;
    TSharedPtr<FCanyonLivePilots> Brains;
    TSharedPtr<class FCanyonMatchLog> MatchLog;
    TArray<int32> BuildIndices;
    TArray<bool> WasGrounded, UsedThrust, UsedJetAssist;
    TArray<double> LastGround, SupportedSeconds, PoweredSeconds;
    TArray<double> PreviousSupportIntegral, PreviousThrustIntegral;
    int32 TeamSize = 0, Seed = 0;
    int32 Releases = 0, AirReleases = 0;
    double TeamDamage[2] = {};
    // Each pellet or shell follows one swept trajectory. Split the four weapon families by grounded/airborne at release.
    static constexpr int32 BoltCohorts = 8;
    struct FBoltCounts
    {
        int32 Launched = 0, Enemy = 0, Friendly = 0, Wreck = 0, Protected = 0, World = 0, RangeMiss = 0, Cleared = 0;
        int32 WorldWithIntent = 0, NearWorld = 0;
    };
    FBoltCounts BoltCounts[2][BoltCohorts]{};
    struct FBeamTracking
    {
        double Emitted = 0., Enemy = 0., World = 0., Friendly = 0., Wreck = 0., Protected = 0., Miss = 0.;
    };
    static constexpr int32 BeamFamilies = 4;
    FBeamTracking BeamTracking[2][BeamFamilies]{};
    void BookmarkMoment();
    void LogAccuracy() const;
    void RestoreAudioSettings();
    int32 AudioAutoTick = -1;
    float PreviousBackgroundVolume = -1.f;
    FString AudioDirectory, Result;
    int32 Alive[2] = {};
    double Elapsed = 0., TimeLimit = 150.;
    double NextMovementSample = 0.;
    double SweepFrom = 0., SweepTo = 10.;
    bool bLogMovement = false, bLogCombat = false;
    UPROPERTY() TObjectPtr<class ASpectatorPawn> FreeCamera;
    TSharedPtr<class FRangeBattleSpectator> Spectator;
    bool bFinished = false, bSpectate = false, bHoldingForColdStart = false;
};
