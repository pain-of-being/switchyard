#pragma once

#include "CoreMinimal.h"
#include "RangeArena.h"
#include "SiltbreakArena.generated.h"

class UMaterialInterface;
class ACameraActor;

/** Survey metadata for the unique native Siltbreak level. Landscape and roof collision live in the level. */
UCLASS()
class ASiltbreakArena : public ARangeArena
{
    GENERATED_BODY()

public:
    ASiltbreakArena();
    virtual void BeginPlay() override;
    virtual bool HasRangeArt() const override { return !Sites.IsEmpty() && SurveyTexture; }
    virtual bool HasSite(FName Site) const override { return Sites.Contains(Site); }
    virtual FVector GetSite(FName Site) const override;
    virtual FRotator GetSiteRotation(FName Site) const override;
    virtual FBox GetSurveyBounds() const override;
    virtual FString SurveyName() const override { return SurveyTitle.ToUpper(); }
    virtual TArray<FName> SurveyLabels() const override { return Landmarks; }
    virtual UTexture2D* GetReliefChart() const override { return SurveyTexture; }

    UPROPERTY(EditInstanceOnly, Category="Survey") FString SurveyTitle=TEXT("Siltbreak Canyon");
    UPROPERTY(EditInstanceOnly, Category="Survey") TMap<FName,FVector> Sites;
    UPROPERTY(EditInstanceOnly, Category="Survey") TArray<FName> Landmarks;
    UPROPERTY(EditInstanceOnly, Category="Survey") TObjectPtr<UTexture2D> SurveyTexture;
    UPROPERTY(EditInstanceOnly, Category="Survey|Audit") TArray<FVector> TraverseSamples;
    UPROPERTY(EditInstanceOnly, Category="Survey|Audit") TArray<FVector> PassageSoffits;
    UPROPERTY(EditInstanceOnly, Category="Survey|Audit") TArray<FVector> PassageDecks;

    UFUNCTION(BlueprintCallable, Category="Survey")
    FVector GroundedDeployment(FVector TerrainPoint) const;

    UFUNCTION(BlueprintCallable, CallInEditor, Category="Survey")
    bool BakeLandscape(const FString& HeightFile, UMaterialInterface* Surface, float MinimumMeters, float MaximumMeters);

private:
    bool CheckTeamStarts() const;
    bool CheckTraverseAndPassageCollision() const;
    void CaptureAuditView(ACameraActor* Camera, const FString& Directory, int32 ViewIndex, bool bAuditPassed);
};
