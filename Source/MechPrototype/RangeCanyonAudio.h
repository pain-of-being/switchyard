#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "RangeCanyonAudio.generated.h"

class USoundWave;

USTRUCT(BlueprintType)
struct FRangeAmbientArea
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category="Audio") TObjectPtr<USoundWave> Sound;
    UPROPERTY(EditAnywhere, Category="Audio") TArray<FVector> Polygon;
    UPROPERTY(EditAnywhere, Category="Audio") float Gain = 0.f;
    UPROPERTY(EditAnywhere, Category="Audio") float OuterRadius = 1000.f;
};

// Generated alongside the private 2017 map sounds, in the map's centimetre coordinates.
UCLASS(BlueprintType)
class URangeCanyonAudio : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, Category="Audio") TArray<FRangeAmbientArea> Beds;
    UPROPERTY(EditAnywhere, Category="Audio") TArray<FVector> GustSites;
    UPROPERTY(EditAnywhere, Category="Audio") TArray<TObjectPtr<USoundWave>> GustSounds;
    UPROPERTY(EditAnywhere, Category="Audio") TArray<FVector> WaterTriangles;
};
