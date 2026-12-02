#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "ChassisModel.h"
#include "RangeGameMode.generated.h"

class ARangeWalker;
class ARangeArena;
class FRangeSmokeCheck;
class ARangeCanyonBattle;
class USceneComponent;

struct FRangeContact
{
    FVector Point = FVector::ZeroVector;
    ARangeWalker* Walker = nullptr;
    MechChassis::ERegion Region = MechChassis::ERegion::Hull;
    bool bWorld = false;
    MechChassis::EArmorFacing Facing = MechChassis::EArmorFacing::Undirected;
    FVector Normal = FVector::ZeroVector;
    FName Bone = NAME_None;
    USceneComponent* Surface = nullptr;
    bool bProtected = false;
    double DuelTime = -1.;
    int32 ReleaseCommand = 0;
    double ReleaseView = -1.;
    FVector ReleaseMuzzle = FVector::ZeroVector;
    // Diagnostics only: the launch behind a missile contact, for duel traces. Never replicated or used for presentation.
    int32 MissileCommand = 0;
    int32 MissileTube = INDEX_NONE;
    double MissileView = -1.;
    FVector MissileMuzzle = FVector::ZeroVector;
    FVector MissileJoint = FVector::ZeroVector;
    int32 MissileJointPilot = INDEX_NONE;
    bool bMissileJoint = false;

    // Keep the same local contact through the duel's deferred damage and effect processing.
    struct FDisplayedContact
    {
        FVector ReferenceJoint = FVector::ZeroVector;
        FVector LocalPoint = FVector::ZeroVector, LocalNormal = FVector::ZeroVector;
        int8 Module = -1;
        bool HasAnchor = false;
    };
    TOptional<FDisplayedContact> Displayed;

    bool HasSurface() const { return Walker || bWorld; }
    FVector DirectionFrom(const FVector& Muzzle, const FVector& SightAxis) const
    {
        const FVector Offset = Point - Muzzle;
        return HasSurface() && FVector::DotProduct(Offset, SightAxis) > 0. ?
            Offset.GetSafeNormal(UE_SMALL_NUMBER, SightAxis) : SightAxis;
    }

    // A sensor ray ends at an anatomy reference which can lie in a gap in the skin.
    bool HasClearSightTo(const ARangeWalker* Target) const
    {
        return Target && (Walker == Target || (!Walker && !bWorld));
    }
};

UCLASS()
class ARangeGameMode : public AGameModeBase
{
    GENERATED_BODY()
    friend class ARangeDuelGameMode;

public:
    ARangeGameMode();
    virtual void StartPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    void QueueBoltFlight(ARangeWalker* Shooter, float Seconds);
    FRangeContact TraceBolt(const FVector& Start, const FVector& End, const ARangeWalker* Shooter, FVector2D FrameRange) const;
    virtual void RestartPlayer(AController* NewPlayer) override;

    FRangeContact TraceRange(const FVector& Start, const FVector& End, const ARangeWalker* Shooter,
        ARangeWalker* AdditionalTarget = nullptr) const;
    FRangeContact TraceBeam(const FVector& Muzzle, const FVector& SightAxis, double Reach,
        const FRangeContact& Sight, const ARangeWalker* Shooter) const;
    bool CycleTargetDistance();
    const ARangeArena* GetArena() const { return Arena; }
    ARangeWalker* GetFlankTarget() const { return Hostiles.IsValidIndex(1) ? Hostiles[1] : nullptr; }
    const TArray<ARangeWalker*>& GetHostiles() const { return Hostiles; }
    TConstArrayView<ARangeWalker*> GetHostilesFor(const ARangeWalker& Viewer) const;
    ARangeWalker* GetRangeFriendly() const { return RangeFriendly; }
    ARangeWalker* GetRangeTarget() const { return Hostiles.IsEmpty() ? nullptr : Hostiles[0]; }
    bool HasAlliedSpot(const ARangeWalker& Viewer, const ARangeWalker& Target) const;
    const FString& GetBuildLabel() const { return BuildLabel; }
    ARangeCanyonBattle* GetCanyonBattle() const { return CanyonBattle; }
    bool HasRangeBot() const { return bRangeBot; }

private:
    UPROPERTY() ARangeCanyonBattle* CanyonBattle = nullptr;
    UPROPERTY() TArray<ARangeWalker*> Hostiles;
    UPROPERTY() TObjectPtr<ARangeWalker> RangeFriendly;
    UPROPERTY() TObjectPtr<ARangeArena> Arena;
    bool bLongLane = false;
    bool bRangeBot = false;
    void StartRangeBot(ARangeWalker& Walker);
    FString BuildLabel = TEXT("local");
    void EnsureArena();
    void OrderWeaponTraces(AController* Controller) const;
    FVector MechSpawn(FName Site) const;
    void VerifySurveyDrop();
    void RunSmokeCheck();
    TSharedPtr<FRangeSmokeCheck> SmokeCheck;
    TArray<TPair<TWeakObjectPtr<ARangeWalker>, float>> BoltShooters;
    FRangeContact TraceSurfaces(const FVector& Start, const FVector& End, const ARangeWalker* Shooter,
        ARangeWalker* AdditionalTarget, FVector2D FrameRange) const;
};
