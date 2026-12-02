#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RangeArena.generated.h"

class UDirectionalLightComponent;
class USkyLightComponent;
class UExponentialHeightFogComponent;
class UStaticMeshComponent;
class UTexture2D;
class UAudioComponent;
class USoundAttenuation;
class USoundWave;
class URangeCanyonAudio;

// Map-local centimetres. Each consecutive triple in Corners is one water surface triangle.
USTRUCT(BlueprintType)
struct FRangeFootstepWaterPatch
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category="Survey") FVector2D MinXY = FVector2D::ZeroVector;
    UPROPERTY(EditAnywhere, Category="Survey") FVector2D MaxXY = FVector2D::ZeroVector;
    UPROPERTY(EditAnywhere, Category="Survey") TArray<FVector> Corners;
};

UCLASS()
class ARangeArena : public AActor
{
    GENERATED_BODY()

public:
    ARangeArena();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    void RefreshAudioTrack();
    bool IsFootInWater(const FVector& Sole) const;
    virtual bool HasRangeArt() const;
    virtual bool HasSite(FName Site) const;
    virtual FVector GetSite(FName Site) const;
    virtual FRotator GetSiteRotation(FName Site) const;
    virtual FBox GetSurveyBounds() const;
    virtual UTexture2D* GetReliefChart() const { return ReliefChart; }
    virtual FString SurveyName() const;
    virtual TArray<FName> SurveyLabels() const;

protected:
    explicit ARangeArena(bool bCreateSurveyParts);

private:
    void CreateSurveyParts(USceneComponent* Origin);
    UPROPERTY(Transient) TObjectPtr<URangeCanyonAudio> CanyonAudio;
    UPROPERTY(Transient) TArray<TObjectPtr<UAudioComponent>> WaterBeds;
    UPROPERTY(Transient) TObjectPtr<USoundAttenuation> GustAttenuation;
    TArray<double> NextGustTimes;
    UPROPERTY(Transient) TArray<TObjectPtr<UAudioComponent>> GustVoices;
    UPROPERTY(Transient) TArray<TObjectPtr<USoundWave>> GustTakes;
    int32 GustSequence = 0;
    FRandomStream GustRandom{20171019};
    UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Terrain;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Crossings;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Outcrops;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Relay;
    // Placed arenas serialize their per-map lighting overrides through these native references.
    UPROPERTY() TObjectPtr<UDirectionalLightComponent> Sun;
    UPROPERTY() TObjectPtr<USkyLightComponent> Fill;
    UPROPERTY() TObjectPtr<UExponentialHeightFogComponent> Haze;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> SkyDome;
    UPROPERTY(EditInstanceOnly, Category="Survey") TObjectPtr<UTexture2D> ReliefChart;
    UPROPERTY(EditInstanceOnly, Category="Survey") TArray<FRangeFootstepWaterPatch> FootstepWaterPatches;
};
