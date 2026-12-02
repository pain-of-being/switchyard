#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "TimberWolfDoll.generated.h"

USTRUCT(BlueprintType)
struct FTimberWolfDollPart
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category="Chassis") FName Bone;
    UPROPERTY(EditAnywhere, Category="Chassis") int32 Region = 0;
    UPROPERTY(EditAnywhere, Category="Chassis") bool bGlass = false;
    // Bind-pose chassis coordinates in centimetres.
    UPROPERTY(EditAnywhere, Category="Chassis") TArray<FVector> Points;
    UPROPERTY(EditAnywhere, Category="Chassis") TArray<int32> Indices;
};

UCLASS(BlueprintType)
class UTimberWolfDoll : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, Category="Chassis") TArray<FTimberWolfDollPart> Parts;
};
