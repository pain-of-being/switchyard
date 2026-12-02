#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "RangeNativeHitModel.generated.h"

namespace RangeNativeHull
{
// Semantic joints followed by the eight damage regions on a fitted native chassis.
inline const FName RegionBones[] = {TEXT("Torso"), TEXT("Cockpit"), TEXT("Forearm_L"), TEXT("Forearm_R"),
    TEXT("Shin_L"), TEXT("Shin_R"), TEXT("Side_L"), TEXT("Side_R")};
}

// One rigid part and one material from the original client's compiled physical mesh.
USTRUCT(BlueprintType)
struct FRangeNativeHitPart
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) FName Bone;
    UPROPERTY(EditAnywhere) int32 Region = 0;
    UPROPERTY(EditAnywhere) bool bRear = false;
    UPROPERTY(EditAnywhere) TArray<FVector> Points;
    UPROPERTY(EditAnywhere) TArray<int32> Indices;
};

UCLASS(BlueprintType)
class URangeNativeHitModel : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere) TArray<FRangeNativeHitPart> Parts;
    UPROPERTY(EditAnywhere) TArray<FVector> TargetCenters;
};
