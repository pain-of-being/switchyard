#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RangeWaterReflections.generated.h"

class UMaterialParameterCollection;

// Tells the October Canyon water whether Lumen reflections are drawing. MPC_RetailWater's LumenReflections is 1 while
// they are, and the water then leaves its reflections to Lumen. It is 0 otherwise, and the water keeps its captured sky
// probe. The renderer, the shader platform and the reflection and GI quality settings are therefore all respected,
// independent of the Shading setting.
UCLASS()
class URangeWaterReflections : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Tick(float DeltaTime) override;
    // Settings can change from the pause menu.
    virtual bool IsTickableWhenPaused() const override { return true; }
    virtual TStatId GetStatId() const override;

private:
    UPROPERTY()
    TObjectPtr<UMaterialParameterCollection> Collection;

    int32 Applied = -1;
};
