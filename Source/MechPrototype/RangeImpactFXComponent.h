#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "RangeImpactFXComponent.generated.h"

class UDecalComponent;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USceneComponent;
class UStaticMesh;
class USoundWave;
class USoundAttenuation;
namespace Armory { struct FWeaponDefinition; enum class EDelivery; }

// Surface marks belong to the struck actor. Impacts on scenery live on the shooter's component.
UCLASS()
class URangeImpactFXComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    URangeImpactFXComponent();

    // bContinue identifies consecutive contacts in the same trigger burn. A miss or new burn breaks the stroke.
    void RecordImpact(const Armory::FWeaponDefinition& Weapon, const FVector& WorldPoint, const FVector& WorldNormal,
        USceneComponent* Surface, FName Bone, const AActor* Shooter, int32 Mount, bool bContinue = false);
    void RecordMuzzleBlast(const Armory::FWeaponDefinition& Weapon, const FVector& Muzzle, const FVector& Direction,
        const FVector& InheritedVelocity);
    void RecordDestruction(const FVector& WorldPoint, const FVector& WorldNormal, bool bMechDestroyed);
    // Fire and soot from something already destroyed: a falling piece's trail, a wreck's secondaries. Dust is
    // what it raises where it lands. Neither is a destruction burst or counts as one.
    void RecordWreckBurn(const FVector& WorldPoint, const FVector& Drift, float Scale, bool bFlash);
    void RecordWreckDust(const FVector& WorldPoint, float Scale);
    void ClearEffects();
    void ClearSurface(const USceneComponent* Surface);
    void RefreshAudioTrack();
    // The armor contact sound for Weapon under the active audio track, or null. Defined in RangeIncomingHits.cpp.
    USoundWave* GetArmorSound(const Armory::FWeaponDefinition& Weapon) const;
    USoundAttenuation* GetOrdnanceAttenuation() const { return OrdnanceAttenuation; }
    int32 GetActiveScorchCount() const;
    int32 GetActiveLaserLinkCount() const;
    int32 GetActiveBallisticCount() const;
    int32 GetActiveMissileCount() const;
    int32 GetDestructionBurstCount() const { return DestructionBursts; }

protected:
    virtual void BeginPlay() override;
    virtual void TickComponent(float Dt, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    struct FMark
    {
        TWeakObjectPtr<USceneComponent> Surface;
        TWeakObjectPtr<const AActor> Shooter;
        FName Bone;
        FVector LocalEnd = FVector::ZeroVector;
        FVector LocalNormal = FVector::UpVector;
        const Armory::FWeaponDefinition* Weapon = nullptr;
        int32 Mount = INDEX_NONE;
        double LastSample = 0;
        float Life = 0;
        uint64 Order = 0;
        bool bActive = false;
        bool bArmor = false;
        bool bAnchored = false;
        bool bLink = false;
    };

    struct FMote
    {
        FVector Origin, Velocity, Acceleration;
        FLinearColor Color;
        double Birth;
        float Life, StartSize, EndSize, Opacity, Seed;
        int32 Profile;
    };

    UPROPERTY() TObjectPtr<USoundAttenuation> OrdnanceAttenuation;
    UPROPERTY() TMap<FName, TObjectPtr<USoundWave>> ArmorSounds;
    UPROPERTY() TMap<FName, TObjectPtr<USoundWave>> TerrainSounds;
    UPROPERTY() TObjectPtr<UMaterialInterface> MarkMaterial;
    UPROPERTY() TObjectPtr<UMaterialInterface> SpriteMaterial;
    UPROPERTY() TObjectPtr<UStaticMesh> SpritePlane;
    UPROPERTY(Transient) TArray<TObjectPtr<UDecalComponent>> Projectors;
    UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> MarkInstances;
    UPROPERTY(Transient) TObjectPtr<UInstancedStaticMeshComponent> Billboards;
    TArray<FMark> Marks;
    TArray<FMote> Motes;
    uint64 NextOrder = 0;
    int32 DestructionBursts = 0;

    int32 AcquireMark();
    void AddMote(const FMote& Mote);
    void EmitDebris(const Armory::FWeaponDefinition& Weapon, bool bArmor, const FVector& Point, const FVector& Normal, double Now);
    void UpdateBillboards(double Now);
};
