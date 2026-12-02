#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RangeDuelTargetCheck.generated.h"

class APlayerController;
class ARangeDuelGameMode;
class ARangeDuelWalker;

// -DuelTargetCheck on a 2v2 loopback host and all four clients. The ordinary roster fixture runs separately.
UCLASS()
class URangeDuelTargetCheck : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
private:
    void Step();
    void Drive(APlayerController& PC, int32 Seat, double Now);
    void Inspect(ARangeDuelGameMode& Mode, double Now);
    bool CheckReceipts(const ARangeDuelGameMode& Mode) const;
    ARangeDuelWalker* Pilots[4]{};
    FTimerHandle Timer;
    double Started = -1., Fired = -1., SecondLockAt = -1., ShieldAt = -1., FriendlyHP = 0., ScreenedHP = 0.;
    double SawLeadTurnAt = -1., ExpiredAt = -1.;
    bool ShieldHit = false, ExclusiveReport = false;
    FVector FirstJoint = FVector::ZeroVector, LastAim = FVector::ZeroVector;
    double JointTravel = 0.;
    int32 Stage = 0;
    bool FirstLock = false, SwitchReset = false, SecondLock = false, Receipts = false;
    bool LeadHit = false, WingHit = false, Hidden = false;
};
