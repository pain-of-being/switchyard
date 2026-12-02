#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RangeCanyonBrush.generated.h"

class UInstancedStaticMeshComponent;
class ARangeWalker;

// The Canyon port stores plants in merged tiles. Render the donor plants as individual instances
// so a fallen stem changes only its own transform. The server owns the persistent set of falls.
UCLASS()
class ARangeCanyonBrush : public AActor
{
    GENERATED_BODY()
public:
    ARangeCanyonBrush();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
private:
    friend class FRangeControlSmoke;
    struct FPlant
    {
        FTransform Upright;
        FVector Stem;
        double Radius, Bottom, Top;
        int32 Group, Instance;
    };
    struct FFall { int32 Plant; FVector Axis; float Age; };
    UPROPERTY() TArray<TObjectPtr<UInstancedStaticMeshComponent>> Groups;
    UPROPERTY() TArray<TObjectPtr<UInstancedStaticMeshComponent>> StemCollision;
    UPROPERTY(ReplicatedUsing=ApplyNewFalls) TArray<int32> Fallen;
    UFUNCTION() void ApplyNewFalls();
    bool Install();
    void Touch(const ARangeWalker& Mech);
    void Pose(const FFall& Fall, double Fraction);
    TArray<FPlant> Plants;
    TMap<FIntPoint,TArray<int32>> Grid;
    TBitArray<> IsDown;
    TArray<FFall> Moving;
    int32 Applied = 0;
    bool bReady = false;
};
