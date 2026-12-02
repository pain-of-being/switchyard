#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RangeGaussPreview.generated.h"

class ARangeWalker;
class UAudioComponent;
class UMaterialInstanceDynamic;
class USoundWave;
class UStaticMeshComponent;

// Range demonstration of the catalogue projectile. Only the showcase creates this actor.
// The preview never enters the arsenal, spends ammunition or applies a damage receipt.
UCLASS()
class ARangeGaussPreview : public AActor
{
    GENERATED_BODY()

public:
    ARangeGaussPreview();
    bool MountAt(ARangeWalker& Walker, int32 Index);
    virtual void BeginPlay() override;
    void RefreshAudioTrack();
    void BeginCharge();
    void Release(const FVector& AimPoint);
    void Cancel();
    virtual void Tick(float Dt) override;
    int32 ArmorContacts = 0;
    int32 TerrainContacts = 0;
    int32 Cancellations = 0;
    int32 FlightFrames = 0;
    bool IsHolding() const { return State == EState::Holding; }
    bool IsFlying() const { return State == EState::Flying; }
    FVector GetSlugTip() const { return Start + Direction * Distance; }
    UStaticMeshComponent* GetRifle() const { return Rifle; }

private:
    enum class EState { Ready, Charging, Holding, Flying };
    EState State = EState::Ready;
    double Age = 0., Distance = 0., Afterglow = 0.;
    FVector Start, Direction;
    TWeakObjectPtr<ARangeWalker> Shooter;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> Rifle;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> Slug;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> Trail;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> Aperture;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> Coil;
    UPROPERTY() TObjectPtr<UAudioComponent> Switch;
    UPROPERTY() TObjectPtr<UAudioComponent> Hold;
    UPROPERTY() TObjectPtr<USoundWave> ChargeWave;
    UPROPERTY() TObjectPtr<USoundWave> FireWave;
    UPROPERTY() TObjectPtr<USoundWave> CancelWave;
    void SetChargeLight(double Level);
};
