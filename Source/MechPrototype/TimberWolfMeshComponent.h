#pragma once

#include "CoreMinimal.h"
#include "Components/PoseableMeshComponent.h"
#include "ChassisModel.h"
#include "RangeCataphractGait.h"
#include "TimberWolfMeshComponent.generated.h"

namespace Armory { class FLoadout; }
class FTimberWolfCollision;
class USoundWave;
class USoundAttenuation;

struct FTimberWolfSurfaceHit
{
    float Fraction = 0.f;
    FVector Point = FVector::ZeroVector;
    FVector Normal = FVector::ZeroVector;
    FName Bone;
    MechChassis::ERegion Region = MechChassis::ERegion::Hull;
    USceneComponent* Surface = nullptr;
    MechChassis::EArmorFacing Facing = MechChassis::EArmorFacing::Undirected;
};

// Every plate has one rigid bone influence. The pose drives both the skin and the weapon locators.
UCLASS()
class UTimberWolfMeshComponent : public UPoseableMeshComponent
{
    GENERATED_BODY()

public:
    UTimberWolfMeshComponent(const FObjectInitializer& ObjectInitializer);
    void Pose(float Dt, float TorsoYaw, float ArmYaw, float ArmPitch,
        float SignedTravel, float TurnDegrees, bool bAirborne, bool bFollowGround);

    // Read-outs of the step cycle that poses the feet. Leg 0 is the left.
    float GetStepCycle() const { return StepCycle; }
    float GetGaitWeight() const { return GaitWeight; }
    bool IsFootPlanted(int32 Leg) const;
    float GetFootSwing(int32 Leg) const; // 0 on the ground, 1 at the top of a full stride.
    // Cockpit sway in component space (X forward, Z up), in cm. Translation only, so it cannot turn the aim.
    FVector GetGaitCameraOffset() const;
    // Contacts posed since spawn, and how many of them the local pilot heard.
    int32 GetFootfallCount(int32 Leg) const { return Legs[Leg & 1].Contacts; }
    int32 GetFootfallSoundCount() const { return FootfallSoundCount; }
    void LoadFootfallSounds();
    bool HasFootfallAudio() const { return FootfallSound[0] && FootfallSound[1]; }
    // Stand the gait at rest without a contact, for respawns and drill resets.
    void ResetGait();
    bool HasChassisBones() const;
    FTransform GetBindToPose(FName Bone) const;
    // A fitted locator is the firing tip or the centroid of a rack, in this rig's posed space.
    void SetMountLayout(const Armory::FLoadout& Fit);
    FName GetMountPoseBone(FName Socket) const;
    FQuat GetMountBasisCorrection(FName Socket) const;
    virtual FTransform GetSocketTransform(FName Name, ERelativeTransformSpace Space = RTS_World) const override;
    virtual bool DoesSocketExist(FName Name) const override;
    virtual void QuerySupportedSockets(TArray<FComponentSocketDescription>& OutSockets) const override;
    bool TraceSurface(const FVector& Start, const FVector& End, FTimberWolfSurfaceHit& OutHit) const;
    bool TraceMovingSurface(const FVector& Start, const FVector& End, TConstArrayView<FTransform> PreviousJoints,
        FVector2D FrameRange, FTimberWolfSurfaceHit& OutHit,
        TConstArrayView<FTransform> EndWorldPose = {}, TConstArrayView<uint8> DrawnPose = {}) const;
    FBox GetSurfaceWorldBounds() const;
    void DrawSurfaceBounds() const;

    // Wreckage (RangeWreckage.cpp). A joint that is not drawn keeps its pose, so sockets and weapon locators
    // stay where they were; its plates are no longer shown and no longer stop fire.
    // Draw everything but the joints under Roots, or with bOnlyThese nothing else. No roots draws it all.
    void DrawBones(TConstArrayView<FName> Roots, bool bOnlyThese = false);
    bool IsBoneDrawn(int32 Bone) const;
    void SetPilotCockpitView(bool bInside);
    // Take the pose another chassis holds now, for a piece that is leaving it.
    void CopyPose(const UTimberWolfMeshComponent& Source);
    // A wreck's legs give way by Buckle (0 standing, 1 down; leg 0 is the left), its hull sags on the waist by
    // Slump and its arms hang by ArmDroop degrees. The next Pose applies it; all zero stands the chassis up.
    void SetCollapse(float LeftBuckle, float RightBuckle, const FRotator& Slump, float ArmDroop);
    bool IsCollapsing() const { return Buckle[0] > 0.f || Buckle[1] > 0.f; }
    // The corners of each drawn joint's plates as posed, in component space.
    void GetRestRegionBounds(TStaticArray<FBox, MechChassis::RegionCount>& Out) const;
    int32 GetDrawnTriangleCount() const;
    void GetDrawnCorners(TArray<FVector>& OutCorners) const;
    FBox GetPosedArmorBounds(const FTransform& FrameToWorld, FName OnlyBone = NAME_None) const;

private:
    struct FLeg
    {
        int32 Thigh, Shin, Hock, Foot, UpperArm, Forearm;
        float Direction = 0.f;
        float GroundHeight = 0.f;
        float GroundPitch = 0.f;
        float Phase = 0.f;
        float Swing = 0.f;
        float Side = 0.f;
        float ContactAge = 100.f;
        float ContactWeight = 0.f;
        int32 Contacts = 0;
    };
    FLeg Legs[2]{};
    TUniquePtr<FCataphractGait> CataphractGait;
    int32 PelvisBone = INDEX_NONE;
    int32 TorsoBone = INDEX_NONE;
    int32 CockpitBone = INDEX_NONE;
    int32 CabFairingBone = INDEX_NONE;
    // The Victor's exterior torso includes the visor immediately in front of its pilot.
    int32 ExteriorVisorBone = INDEX_NONE;
    bool bPilotCockpitView = false;
    TArray<FTransform> BindSpace;
    mutable TSharedPtr<const FTimberWolfCollision> SurfaceCollision;
    mutable TWeakObjectPtr<const USkinnedAsset> CollisionAsset;
    float StepCycle = 0.f;
    float GaitWeight = 0.f;
    float TuckWeight = 0.f;
    float GroundReach = 0.f;
    UPROPERTY() TObjectPtr<USoundWave> FootfallSound[2];
    UPROPERTY(Transient) TArray<TObjectPtr<USoundWave>> ClassicFootsteps;
    bool bAlternateFootsteps = false;
    UPROPERTY(Transient) TObjectPtr<USoundAttenuation> OutsideSteps;
    int32 FootfallSoundCount = 0;
    double LastFootfallSound = -100.;
    bool bGaitAirborne = false;
    struct FMountStation
    {
        FName Parent;
        FVector RestTip;
    };
    TMap<FName, FMountStation> MountStations;
    int32 CarrierBones[2]{INDEX_NONE, INDEX_NONE};
    bool bCarrierFitted[2]{true, true};
    TArray<bool> Drawn;
    TArray<bool> HiddenFittings;
    float Buckle[2]{};
    FRotator Slump = FRotator::ZeroRotator;
    float ArmDroop = 0.f;

    TWeakObjectPtr<const USkinnedAsset> BindAsset;
    bool CacheBindPose();
    const FTimberWolfCollision* GetSurfaceCollision() const;
    void RotateJoint(int32 Bone, const FRotator& Delta);
    void PlaceFoot(FLeg& Leg, float Phase, float Dt, bool bFollowGround);
    void PoseCataphract(float Dt, bool bFollowGround, int32 (&Contacts)[2]);
    void FinishPose(float ArmYaw, float ArmPitch, const int32 (&Contacts)[2]);
    void Footfall(int32 Index);
    void ShowDrawnBones();
};
