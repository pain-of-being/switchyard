#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RangeCataphractTrialCheck.generated.h"

class ACameraActor;
class ARangeCataphractTarget;

// Spawned by the selected Canyon study after its native mesh and hit model are installed.
UCLASS()
class ARangeCataphractTrialCheck final : public AActor
{
    GENERATED_BODY()

public:
    ARangeCataphractTrialCheck();
    static void Start(ARangeCataphractTarget& Target);
    void Tick(float Seconds) override;

private:
    void CheckArmor();
    void Capture(double Time);
    TWeakObjectPtr<ARangeCataphractTarget> Target;
    TWeakObjectPtr<ACameraActor> Camera;
    FString Frames;
    FString AtlasPhoto;
    FVector Origin = FVector::ZeroVector;
    FVector ViewSide = FVector::ZeroVector;
    FTransform Support[2];
    int32 LastContact[2]{-1,-1};
    bool bOnSupport[2]{};
    bool bSeatShot = false;
    bool bArmorChecked = false;
    bool bTargeted = false;
    bool bReadoutShot = false;
    uint32 ArmorFacings = 0;
    int32 Wounds = 0;
    int32 SupportSamples = 0;
    int32 AirSamples = 0;
    int32 Number = 0;
    double SpawnHeading = 0.;
    double MaxSlip = 0.;
    double MaxTwist = 0.;
    double Forward = 0.;
    double Reverse = 0.;
    double MaxTurn = 0.;
    double WallTime = 0.;
};
