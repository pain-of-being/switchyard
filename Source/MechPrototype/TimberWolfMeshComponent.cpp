#include "TimberWolfMeshComponent.h"
#include "RangeCataphractAssets.h"
#include "RangeStockPort.h"
#include "RangeArena.h"
#include "RangeClassicAudio.h"
#include "RangeFootstepSurface.h"
#include "RangeGameMode.h"
#include "RangeWalker.h"
#include "TimberWolfArsenal.h"
#include "TimberWolfMounts.h"

#include "Engine/SkinnedAsset.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "ReferenceSkeleton.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundAttenuation.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/Package.h"

namespace
{
FVector2D SideView(const FVector& V) { return FVector2D(V.X, V.Z); }
double Angle(const FVector2D& V) { return FMath::RadiansToDegrees(FMath::Atan2(V.Y, V.X)); }

// Step cycles per second, two footfalls to a cycle. PGI's Timber Wolf walk covers 8.333 m in a 2.000 s cycle;
// its run covers 22.5 m forward or 15 m in reverse in 1.000 s; its standing turn covers 78.1 degrees in
// 1.467 s. Those are read from the client's animation headers. Blending walk into run by ground speed, holding
// the walk's cadence below it and the turn's cadence above its own rate are this project's reading.
double StrideRate(double Speed, bool bReverse, double TurnRate)
{
    const double Metres = Speed / 100., Walk = 8.333, Run = bReverse ? 15. : 22.5;
    const double Blend = FMath::Clamp((2.*Metres - Walk) / (Run - Walk + Metres), 0., 1.);
    return FMath::Max(1. / (2. - Blend), FMath::Min(TurnRate / 53.3, 1.) / 1.467);
}

FName PortBone(MechChassis::ERegion Region, TimberWolf::EPort Port)
{
    using MechChassis::ERegion;
    if (Region == ERegion::LeftArm) return TEXT("Forearm_L");
    if (Region == ERegion::RightArm) return TEXT("Forearm_R");
    if (Region == ERegion::Hull) return TEXT("Torso");
    if (TimberWolf::OnShoulder(Port)) return Region == ERegion::LeftTorso ? TEXT("Pod_L") : TEXT("Pod_R");
    return Region == ERegion::LeftTorso ? TEXT("Side_L") : TEXT("Side_R");
}
}

UTimberWolfMeshComponent::UTimberWolfMeshComponent(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    static ConstructorHelpers::FObjectFinderOptional<USoundWave> Left(TEXT("/Game/Switchyard/Audio/FootfallLeft.FootfallLeft"));
    static ConstructorHelpers::FObjectFinderOptional<USoundWave> Right(TEXT("/Game/Switchyard/Audio/FootfallRight.FootfallRight"));
    FootfallSound[0] = Left.Get();
    FootfallSound[1] = Right.Get();
    SetMountLayout(Armory::TimberWolfStock);
}

bool UTimberWolfMeshComponent::HasChassisBones() const
{
    static const FName Required[] = {
        "Root", "Pelvis", "Torso", "Cockpit", "Side_L", "Side_R",
        "UpperArm_L", "UpperArm_R", "Forearm_L", "Forearm_R", "Thigh_L", "Thigh_R",
        "Shin_L", "Shin_R", "Hock_L", "Hock_R", "Foot_L", "Foot_R"
    };
    if (!GetSkinnedAsset()) return false;
    for (FName Name : Required)
        if (GetBoneIndex(Name) == INDEX_NONE) return false;
    // The AS7-D has fixed torso fittings and no jump jets.
    if (RangeChassisStudy::ForSkin(GetSkinnedAsset()->GetOutermost()->GetFName()) == &RangeChassisStudy::Atlas) return true;
    static const FName Stations[] = {"Pod_L", "Pod_R", "Exhaust_L", "Exhaust_R"};
    for (FName Name : Stations)
        if (GetBoneIndex(Name) == INDEX_NONE) return false;
    return true;
}

bool UTimberWolfMeshComponent::CacheBindPose()
{
    if (GetSkinnedAsset() && BindAsset.Get() == GetSkinnedAsset() && !BindSpace.IsEmpty()) return true;
    BindAsset = GetSkinnedAsset();
    BindSpace.Reset();
    Drawn.Reset();
    CataphractGait.Reset();
    ResetGait();
    if (!HasChassisBones()) return false;
    const auto& Skeleton = GetSkinnedAsset()->GetRefSkeleton();
    BindSpace = Skeleton.GetRefBonePose();
    for (int32 I = 1; I < BindSpace.Num(); ++I)
        BindSpace[I] *= BindSpace[Skeleton.GetParentIndex(I)];

    PelvisBone = GetBoneIndex(TEXT("Pelvis"));
    if (RangeChassisStudy::ForSkin(GetSkinnedAsset()->GetOutermost()->GetFName()))
        CataphractGait = MakeUnique<FCataphractGait>();
    TorsoBone = GetBoneIndex(TEXT("Torso"));
    CockpitBone = GetBoneIndex(TEXT("Cockpit"));
    CabFairingBone = GetBoneIndex(GetBoneIndex(RangeStockPort::Eye) != INDEX_NONE ? TEXT("HullShell") : TEXT("CabFairing"));
    ExteriorVisorBone = GetBoneIndex(TEXT("VTR_Eye")) != INDEX_NONE || GetBoneIndex(TEXT("TBR_ArmBlank_L")) != INDEX_NONE
        ? TorsoBone : GetBoneIndex(TEXT("Canopy"));
    for (int32 I = 0; I < 2; ++I)
    {
        auto Bone = [this, I](const TCHAR* Base)
        {
            return GetBoneIndex(FName(*(FString(Base) + (I == 0 ? TEXT("_L") : TEXT("_R")))));
        };
        Legs[I] = {Bone(TEXT("Thigh")), Bone(TEXT("Shin")), Bone(TEXT("Hock")),
            Bone(TEXT("Foot")), Bone(TEXT("UpperArm")), Bone(TEXT("Forearm"))};
        CarrierBones[I] = Bone(TEXT("Pod"));
        Legs[I].Phase = .5f*I;
        Legs[I].Side = BindSpace[Legs[I].Foot].GetTranslation().Y < 0. ? -1.f : 1.f;
    }
    GetSurfaceCollision();
    return true;
}

FTransform UTimberWolfMeshComponent::GetBindToPose(FName Bone) const
{
    Bone = GetMountPoseBone(Bone);
    const int32 I = GetBoneIndex(Bone);
    return BindSpace.IsValidIndex(I) ? BindSpace[I].Inverse() * Super::GetSocketTransform(Bone, RTS_Component) : FTransform::Identity;
}

void UTimberWolfMeshComponent::SetMountLayout(const Armory::FLoadout& Fit)
{
    using MechChassis::ERegion;
    MountStations.Reset();
    bCarrierFitted[0] = bCarrierFitted[1] = Fit.IsDragonSlayer() || Fit.UsesStockPorts();
    HiddenFittings.Reset();
    if (Fit.IsDragonSlayer() && GetSkinnedAsset())
    {
        const auto& Skeleton = GetSkinnedAsset()->GetRefSkeleton();
        HiddenFittings.Init(false, Skeleton.GetNum());
        for (int32 Bone = 0; Bone < Skeleton.GetNum(); ++Bone)
        {
            const FString Name = Skeleton.GetBoneName(Bone).ToString();
            if (!Name.StartsWith(TEXT("VTR_Lab"))) continue;
            FString Number, Kind;
            if (Name.Mid(7).Split(TEXT("_"), &Number, &Kind))
                HiddenFittings[Bone] = Kind != DragonSlayer::PartKind(Fit, FCString::Atoi(*Number));
        }
    }
    else if (Fit.UsesStockPorts() && GetSkinnedAsset())
    {
        const auto& Skeleton = GetSkinnedAsset()->GetRefSkeleton();
        HiddenFittings.Init(false, Skeleton.GetNum());
        for (int32 Slot = 0; Slot < Armory::SocketCount; ++Slot)
        {
            const FName Gun(*FString::Printf(TEXT("Port_%d_Gun"), Slot));
            const int32 Bone = Skeleton.FindBoneIndex(Gun);
            const bool AMS = Armory::SameId(Fit.ItemIdAt(Slot), "AMS");
            if (Bone != INDEX_NONE) HiddenFittings[Bone] = !(AMS || RangeStockPort::UsesStockGun(Fit, Slot));
            const int32 Cover = Skeleton.FindBoneIndex(FName(*FString::Printf(TEXT("Port_%d_Cover"), Slot)));
            if (Cover != INDEX_NONE) HiddenFittings[Cover] = *Fit.ItemIdAt(Slot) != 0;
        }
    }
    else if (!Fit.IsDragonSlayer() && !Fit.UsesStockPorts())
    {
        bool ArmFitted[2] = {false, false};
        for (const ERegion Region : Armory::FittingSections)
        {
            const bool Left = Region == ERegion::LeftArm || Region == ERegion::LeftTorso;
            for (int Local = 0; Local < Armory::MountCount(Region); ++Local)
            {
                const int Mount = Armory::MountIndex(Region, Local);
                auto Port = TimberWolf::MountPort(Fit, Region, Local);
                if (Port == TimberWolf::EPort::None) Port = TimberWolf::ReferencePort(Region, Local);
                if (Port == TimberWolf::EPort::None) continue;
                if (TimberWolf::OnShoulder(Port) && Fit.WeaponAt(Mount)) bCarrierFitted[Left ? 0 : 1] = true;
                if ((Region == ERegion::LeftArm || Region == ERegion::RightArm) && Fit.WeaponAt(Mount))
                    ArmFitted[Left ? 0 : 1] = true;
                const auto Point = TimberWolf::PortExit(Port, Left);
                const FName Socket(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket));
                MountStations.Add(Socket, FMountStation{PortBone(Region, Port), FVector(Point.X, Point.Y, Point.Z)});
            }
        }
        if (GetSkinnedAsset())
        {
            HiddenFittings.Init(false, GetSkinnedAsset()->GetRefSkeleton().GetNum());
            for (int32 Side = 0; Side < 2; ++Side)
            {
                const TCHAR* Suffix = Side == 0 ? TEXT("L") : TEXT("R");
                const int32 Shoulder = GetBoneIndex(FName(*FString::Printf(TEXT("TBR_ShoulderBlank_%s"), Suffix)));
                const int32 Arm = GetBoneIndex(FName(*FString::Printf(TEXT("TBR_ArmBlank_%s"), Suffix)));
                if (Shoulder != INDEX_NONE) HiddenFittings[Shoulder] = bCarrierFitted[Side];
                if (Arm != INDEX_NONE) HiddenFittings[Arm] = ArmFitted[Side];
            }
        }
    }
    for (int Slot = 0; Slot < Armory::SocketCount; ++Slot)
        if (const auto* Data = RangeLargePulseStudy::Station(Fit, Slot))
        {
            const FName Socket(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Slot].Socket));
            if (Fit.IsDragonSlayer())
                MountStations.Add(Socket, FMountStation{Slot == 0 ? FName(TEXT("Forearm_L")) : FName(TEXT("Side_R")), Data->Tip});
            else if (auto* Locator = MountStations.Find(Socket)) Locator->RestTip = Data->Tip;
        }
    // A seated Victor AC/5 locates its muzzle where the client's AC/5 fire helper stands, on the forearm that carries the gun.
    for (int Slot = 0; Slot < Armory::SocketCount; ++Slot)
        if (const auto* Seat = DragonSlayer::AutoCannon5Seat(Fit, Slot))
            MountStations.Add(FName(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Slot].Socket)), FMountStation{FName(Seat->Bone), Seat->Tip});
        else if (const auto* Import = DragonSlayer::ImportedStation(Fit, Slot))
            MountStations.Add(FName(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Slot].Socket)), FMountStation{FName(Import->Bone), Import->Tip});
    if (!IsRegistered() || !CacheBindPose()) return;
    ShowDrawnBones();
    MarkRefreshTransformDirty();
    RefreshBoneTransforms();
}

FName UTimberWolfMeshComponent::GetMountPoseBone(FName Socket) const
{
    const auto* Station = MountStations.Find(Socket);
    return Station ? Station->Parent : Socket;
}

FQuat UTimberWolfMeshComponent::GetMountBasisCorrection(FName Socket) const
{
    const int32 Bone = GetBoneIndex(GetMountPoseBone(Socket));
    if (BindSpace.IsValidIndex(Bone)) return BindSpace[Bone].GetRotation().Inverse();
    return Bone != INDEX_NONE ? FQuat(GetSkinnedAsset()->GetComposedRefPoseMatrix(Bone)).Inverse() : FQuat::Identity;
}

FTransform UTimberWolfMeshComponent::GetSocketTransform(FName Name, ERelativeTransformSpace Space) const
{
    const auto* Station = MountStations.Find(Name);
    if (!Station) return Super::GetSocketTransform(Name, Space);
    const int32 Parent = GetBoneIndex(Station->Parent);
    if (Parent == INDEX_NONE) return Super::GetSocketTransform(Name, Space);
    const FTransform Bind = BindSpace.IsValidIndex(Parent) ? BindSpace[Parent] :
        FTransform(GetSkinnedAsset()->GetComposedRefPoseMatrix(Parent));
    const FTransform Local(Bind.InverseTransformPosition(Station->RestTip));
    return Space == RTS_ParentBoneSpace ? Local : Local * Super::GetSocketTransform(Station->Parent, Space);
}

bool UTimberWolfMeshComponent::DoesSocketExist(FName Name) const
{
    if (const auto* Station = MountStations.Find(Name)) return GetBoneIndex(Station->Parent) != INDEX_NONE;
    return Super::DoesSocketExist(Name);
}

void UTimberWolfMeshComponent::QuerySupportedSockets(TArray<FComponentSocketDescription>& OutSockets) const
{
    Super::QuerySupportedSockets(OutSockets);
    for (const auto& Station : MountStations)
        if (!Super::DoesSocketExist(Station.Key) && GetBoneIndex(Station.Value.Parent) != INDEX_NONE)
            OutSockets.Emplace(Station.Key, EComponentSocketType::Socket);
}

void UTimberWolfMeshComponent::RotateJoint(int32 Bone, const FRotator& Delta)
{
    // Convert a chassis-axis rotation to this joint's authored local basis.
    const FQuat Rest = BindSpace[Bone].GetRotation();
    auto& Local = BoneSpaceTransforms[Bone];
    Local.SetRotation((Local.GetRotation() * Rest.Inverse() * Delta.Quaternion() * Rest).GetNormalized());
}

void UTimberWolfMeshComponent::PlaceFoot(FLeg& Leg, float Phase, float Dt, bool bFollowGround)
{
    const FVector Hip = BindSpace[Leg.Thigh].GetTranslation(), Knee = BindSpace[Leg.Shin].GetTranslation();
    const FVector Hock = BindSpace[Leg.Hock].GetTranslation(), Ankle = BindSpace[Leg.Foot].GetTranslation();
    const bool bSwing = Phase >= .5f;
    const float T = bSwing ? (Phase-.5f)*2.f : Phase*2.f;
    const float Lift = bSwing ? FMath::Square(FMath::Sin(PI*T)) : 0.f;
    const float Stride = bSwing ? -1.f + 2.f*T*T*(3.f-2.f*T) : 1.f-2.f*T;
    const float GroundWeight = 1.f-TuckWeight;
    // A wreck's leg folds under it: the ankle comes up toward the hip and the shank lies back.
    const float Fold = Buckle[&Leg - Legs];
    const float HipHeight = static_cast<float>(Hip.Z);
    const float Reach = GroundReach * Leg.Direction * Stride * GroundWeight - .075f*HipHeight*TuckWeight;

    float GroundZ = 0.f, GroundPitch = 0.f;
    if (bFollowGround)
    {
        const FVector Sole = GetComponentTransform().TransformPosition(FVector(Ankle.X + Reach, Ankle.Y, 0));
        FHitResult Floor;
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(TimberWolfSole), false, GetOwner());
        if (GetWorld()->LineTraceSingleByObjectType(Floor, Sole + FVector(0,0,.23f*HipHeight), Sole - FVector(0,0,.27f*HipHeight),
                FCollisionObjectQueryParams(ECC_WorldStatic), Query) && Floor.ImpactNormal.Z >= .67)
        {
            GroundZ = FMath::Clamp(Floor.ImpactPoint.Z-Sole.Z, -.135*HipHeight, .135*HipHeight);
            const FVector N = GetComponentTransform().InverseTransformVectorNoScale(Floor.ImpactNormal);
            GroundPitch = FMath::Clamp(-FMath::RadiansToDegrees(FMath::Atan2(N.X,N.Z)), -19., 19.);
        }
    }
    Leg.GroundHeight = FMath::FInterpTo(Leg.GroundHeight, GroundZ, Dt, 14.f);
    Leg.GroundPitch = FMath::FInterpTo(Leg.GroundPitch, GroundPitch, Dt, 12.f);
    const float Rise = GroundWeight*(Leg.GroundHeight + .14f*HipHeight*GaitWeight*Lift) +
        HipHeight*(.165f*TuckWeight + .36f*Fold);
    const FVector2D RestLower = SideView(Ankle-Hock);
    const double C = 10.*Leg.Direction*GaitWeight*Lift*GroundWeight + 18.*TuckWeight + 22.*Fold;
    const FVector2D GoalHock = SideView(Ankle-Hip) + FVector2D(Reach,Rise) - RestLower.GetRotated(C);
    const FVector2D RestUpper = SideView(Knee-Hip), RestMiddle = SideView(Hock-Knee);
    const double L1 = RestUpper.Size(), L2 = RestMiddle.Size();
    const double D = FMath::Clamp(GoalHock.Size(), FMath::Abs(L1-L2)+.01, L1+L2-.01);
    const FVector2D Along = GoalHock.GetSafeNormal();
    const double Projection = (L1*L1-L2*L2+D*D)/(2.*D);
    // Preserve which side of the hip-to-hock line the authored knee bends toward.
    const double Bend = FVector2D::CrossProduct(RestUpper + RestMiddle, RestUpper) < 0. ? -1. : 1.;
    const FVector2D NewKnee = Along*Projection + Bend*FVector2D(-Along.Y, Along.X)*
        FMath::Sqrt(FMath::Max(0., L1*L1-Projection*Projection));
    const double A = Angle(NewKnee)-Angle(RestUpper);
    const double B = Angle(Along*D-NewKnee)-Angle(RestMiddle);
    RotateJoint(Leg.Thigh, FRotator(A,0,0));
    RotateJoint(Leg.Shin, FRotator(B-A,0,0));
    RotateJoint(Leg.Hock, FRotator(C-B,0,0));
    RotateJoint(Leg.Foot, FRotator(Leg.GroundPitch*GroundWeight + 9.*TuckWeight-C,0,0));
}

void UTimberWolfMeshComponent::PoseCataphract(float Dt, bool bFollowGround, int32 (&Contacts)[2])
{
    const FTransform& Frame = GetComponentTransform();
    const FVector Scale = Frame.GetScale3D().GetAbs();
    const double HipHeight = FMath::Max(1., Scale.Z*BindSpace[PelvisBone].GetTranslation().Z);
    FVector RestSoles[2];
    for (int32 I = 0; I < 2; ++I)
    {
        RestSoles[I] = BindSpace[Legs[I].Foot].GetTranslation();
        RestSoles[I].Z = 0.; // The authored tread rests at the chassis origin's height.
    }
    const auto Ground = [this, bFollowGround, HipHeight](const FVector& Sole, const FVector& Forward)
    {
        FVector Point = Sole, Normal = FVector::UpVector;
        FHitResult Floor;
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(CataphractSole), false, GetOwner());
        const FVector Trace = FVector::UpVector*(HipHeight*.42);
        if (bFollowGround && GetWorld() && GetWorld()->LineTraceSingleByObjectType(Floor, Sole+Trace, Sole-Trace,
            FCollisionObjectQueryParams(ECC_WorldStatic), Query) && Floor.ImpactNormal.Z >= .67)
        {
            Point = Floor.ImpactPoint;
            Normal = Floor.ImpactNormal;
        }
        return FTransform(FRotationMatrix::MakeFromZX(Normal, Forward).ToQuat(), Point);
    };
    FCataphractGait& Gait = *CataphractGait;
    Gait.Advance(Dt, Frame, RestSoles, HipHeight, Ground, Contacts);
    bGaitAirborne = false;
    TuckWeight = 0.f;
    GaitWeight = Gait.Weight;
    StepCycle = Gait.Cycle;

    FVector BodyShift = Gait.BodyOffset*FTransform::GetSafeScaleReciprocal(Scale);
    FVector Ankles[2];
    const bool bAtlas = RangeChassisStudy::ForSkin(GetSkinnedAsset()->GetOutermost()->GetFName()) == &RangeChassisStudy::Atlas;
    for (int32 I = 0; I < 2; ++I)
    {
        const FLeg& Leg = Legs[I];
        const FVector RestAnkle = BindSpace[Leg.Foot].GetTranslation();
        const FTransform& Sole = Gait.Foot[I];
        Ankles[I] = Frame.InverseTransformPosition(Sole.GetTranslation() + Sole.GetRotation().GetUpVector()*(RestAnkle.Z*Scale.Z));
        if (!bAtlas) continue;
        // Lower the pelvis only as far as needed for the real rigid links to reach the tread.
        // The Atlas has just 2 cm of unused reach in its upright bind pose.
        const FVector RestHip = BindSpace[Leg.Thigh].GetTranslation();
        const FVector RestKnee = BindSpace[Leg.Shin].GetTranslation();
        const double Reach = FVector::Dist(RestHip, RestKnee) + FVector::Dist(RestKnee, RestAnkle);
        const double HorizontalSq = FVector::DistSquared2D(RestHip + BodyShift, Ankles[I]);
        const double MaxHipZ = Ankles[I].Z + FMath::Sqrt(FMath::Max(0., Reach*Reach - HorizontalSq));
        BodyShift.Z = FMath::Min(BodyShift.Z, MaxHipZ - RestHip.Z);
    }
    const int32 Parent = GetSkinnedAsset()->GetRefSkeleton().GetParentIndex(PelvisBone);
    BoneSpaceTransforms[PelvisBone].AddToTranslation(BindSpace[Parent].InverseTransformVector(BodyShift));
    for (int32 I = 0; I < 2; ++I)
    {
        FLeg& Leg = Legs[I];
        const FVector RestHip = BindSpace[Leg.Thigh].GetTranslation();
        const FVector RestKnee = BindSpace[Leg.Shin].GetTranslation();
        const FVector RestAnkle = BindSpace[Leg.Foot].GetTranslation();
        const FTransform& Sole = Gait.Foot[I];
        const FVector Hip = RestHip+BodyShift;
        const FVector& Ankle = Ankles[I];
        const FVector Knee = FCataphractGait::SolveKnee(RestHip, RestKnee, RestAnkle, Hip, Ankle);
        // These study rigs have a single rigid shin. Hock and Foot share the ankle pivot.
        const FQuat Thigh = FQuat::FindBetweenNormals((RestKnee-RestHip).GetSafeNormal(),
            (Knee-Hip).GetSafeNormal())*BindSpace[Leg.Thigh].GetRotation();
        const FQuat Shin = FQuat::FindBetweenNormals((RestAnkle-RestKnee).GetSafeNormal(),
            (Ankle-Knee).GetSafeNormal())*BindSpace[Leg.Shin].GetRotation();
        const FQuat Hock = Frame.GetRotation().Inverse()*Sole.GetRotation()*BindSpace[Leg.Hock].GetRotation();
        BoneSpaceTransforms[Leg.Thigh].SetRotation((BindSpace[PelvisBone].GetRotation().Inverse()*Thigh).GetNormalized());
        BoneSpaceTransforms[Leg.Shin].SetRotation((Thigh.Inverse()*Shin).GetNormalized());
        BoneSpaceTransforms[Leg.Hock].SetRotation((Shin.Inverse()*Hock).GetNormalized());
        Leg.Swing = Gait.Swing[I];
        Leg.GroundHeight = Frame.InverseTransformPosition(Sole.GetTranslation()).Z;
        Leg.ContactAge += FMath::Max(Dt, 0.f);
    }
}

void UTimberWolfMeshComponent::Pose(float Dt, float TorsoYaw, float ArmYaw, float ArmPitch,
    float SignedTravel, float TurnDegrees, bool bAirborne, bool bFollowGround)
{
    if (!CacheBindPose() || BoneSpaceTransforms.Num() != BindSpace.Num()) return;
    BoneSpaceTransforms = GetSkinnedAsset()->GetRefSkeleton().GetRefBonePose();
    RotateJoint(TorsoBone, FRotator(Slump.Pitch, TorsoYaw + Slump.Yaw, Slump.Roll));
    // A wreck lies where it fell. Its soles no longer look for the floor beneath a standing chassis.
    bFollowGround &= !IsCollapsing();
    ArmPitch -= ArmDroop;
    int32 Contacts[2]{};
    if (CataphractGait && !bAirborne && !IsCollapsing())
    {
        PoseCataphract(Dt, bFollowGround, Contacts);
        FinishPose(ArmYaw, ArmPitch, Contacts);
        return;
    }
    if (CataphractGait && CataphractGait->IsInitialized()) CataphractGait->Reset();
    const float Arc = FMath::DegreesToRadians(TurnDegrees) * FMath::Abs(BindSpace[Legs[0].Foot].GetTranslation().Y);
    const float Distance = FMath::Abs(SignedTravel)+FMath::Abs(Arc);
    const float Speed = Dt > UE_SMALL_NUMBER ? Distance/Dt : 0.f;
    const float Amplitude = Distance > UE_SMALL_NUMBER ? FMath::Clamp(Speed/850.f,.18f,1.f) : 0.f;
    GaitWeight = FMath::FInterpTo(GaitWeight, bAirborne ? 0.f : Amplitude, Dt, 8.f);
    TuckWeight = FMath::FInterpTo(TuckWeight, bAirborne ? 1.f : 0.f, Dt, 7.f);
    bGaitAirborne = bAirborne;
    // A slow stride stays planted on the ground it covers. A faster one keeps the reference cadence.
    float Advance = 0.f, DesiredReach = 0.f;
    if (!bAirborne && Distance > UE_SMALL_NUMBER && Dt > UE_SMALL_NUMBER)
    {
        const double Cadence = StrideRate(FMath::Abs(SignedTravel)/Dt, SignedTravel < 0.f, FMath::Abs(TurnDegrees)/Dt);
        constexpr float WalkCycleCM = 833.3f;
        Advance = FMath::Min3(Distance/(WalkCycleCM*Amplitude), static_cast<float>(Cadence)*Dt, .45f);
        // Each foot traverses twice its reach during the planted half of a cycle.
        DesiredReach = FMath::Min(Distance/(4.f*Advance), .75f*static_cast<float>(BindSpace[Legs[0].Thigh].GetTranslation().Z));
    }
    GroundReach = FMath::FInterpTo(GroundReach, DesiredReach, Dt, 8.f);
    StepCycle = FMath::Fmod(StepCycle + Advance, 1.f);

    for (int32 I = 0; I < 2; ++I)
    {
        FLeg& Leg = Legs[I];
        const float LegTravel = SignedTravel + (I == 0 ? Arc : -Arc);
        if (Distance > UE_SMALL_NUMBER)
            Leg.Direction = FMath::FInterpTo(Leg.Direction, LegTravel/Distance, Dt, 14.f);
        // A foot lands where its phase wraps from the swing half of the cycle into the stance half.
        const float Phase = FMath::Fmod(StepCycle + .5f*I, 1.f);
        Contacts[I] = Advance > 0.f && Phase < Leg.Phase;
        Leg.Phase = Phase;
        Leg.Swing = Phase >= .5f ? FMath::Square(FMath::Sin(PI*(Phase-.5f)*2.f))*GaitWeight*(1.f-TuckWeight) : 0.f;
        Leg.ContactAge += Dt;
        if (bFollowGround || GaitWeight > .001f || TuckWeight > .001f || Buckle[I] > 0.f)
            PlaceFoot(Leg, Phase, Dt, bFollowGround && !bAirborne);
    }
    FinishPose(ArmYaw, ArmPitch, Contacts);
}

void UTimberWolfMeshComponent::FinishPose(float ArmYaw, float ArmPitch, const int32 (&Contacts)[2])
{
    for (const FLeg& Leg : Legs)
    {
        RotateJoint(Leg.UpperArm, FRotator(ArmPitch*.4f, ArmYaw, 0));
        RotateJoint(Leg.Forearm, FRotator(ArmPitch*.6f, 0, 0));
    }
    ShowDrawnBones();
    MarkRefreshTransformDirty();
    RefreshBoneTransforms();
    for (int32 I = 0; I < 2; ++I)
        for (int32 N = 0; N < Contacts[I]; ++N) Footfall(I);
}

void UTimberWolfMeshComponent::DrawBones(TConstArrayView<FName> Roots, bool bOnlyThese)
{
    const USkinnedAsset* Asset = GetSkinnedAsset();
    if (!Asset) return;
    const FReferenceSkeleton& Skeleton = Asset->GetRefSkeleton();
    TArray<bool> Under;
    Under.Init(false, Skeleton.GetNum());
    Drawn.Init(true, Skeleton.GetNum());
    // Parents come before their children, so each joint can read its parent's answer.
    for (int32 Bone = 0; Bone < Under.Num(); ++Bone)
    {
        const int32 Parent = Skeleton.GetParentIndex(Bone);
        Under[Bone] = Roots.Contains(Skeleton.GetBoneName(Bone)) || (Parent != INDEX_NONE && Under[Parent]);
        Drawn[Bone] = Under[Bone] == bOnlyThese;
    }
    if (BoneSpaceTransforms.Num() != Skeleton.GetNum() || GetNumComponentSpaceTransforms() == 0) return;
    ShowDrawnBones();
    MarkRefreshTransformDirty();
    RefreshBoneTransforms();
}

bool UTimberWolfMeshComponent::IsBoneDrawn(int32 Bone) const
{
    if ((Bone == CarrierBones[0] && !bCarrierFitted[0]) || (Bone == CarrierBones[1] && !bCarrierFitted[1])) return false;
    return (!Drawn.IsValidIndex(Bone) || Drawn[Bone]) && (!HiddenFittings.IsValidIndex(Bone) || !HiddenFittings[Bone]);
}

void UTimberWolfMeshComponent::SetPilotCockpitView(bool bInside)
{
    if (bPilotCockpitView == bInside) return;
    bPilotCockpitView = bInside;
    SetCustomPrimitiveDataFloat(17, bInside ? 1.f : 0.f);
    if (!IsRegistered() || !CacheBindPose() || GetNumComponentSpaceTransforms() == 0) return;
    ShowDrawnBones();
    MarkRefreshTransformDirty();
    RefreshBoneTransforms();
}

void UTimberWolfMeshComponent::ShowDrawnBones()
{
    // The renderer reads one flag per joint and never its parent's, so an arm can be drawn without the torso it
    // hung from. The two pose buffers swap on every refresh; the dirty mark carries the flags to both.
    TArray<uint8>& States = GetEditableBoneVisibilityStates();
    for (int32 Bone = 0; Bone < States.Num(); ++Bone)
    {
        // The native exterior shell overlaps the separate first-person interior. Hide it only
        // from the pilot seat; collision still follows the complete posed exterior.
        const bool bInsideShell = bPilotCockpitView &&
            (Bone == CockpitBone || Bone == CabFairingBone || Bone == ExteriorVisorBone);
        const bool bRenderBone = IsBoneDrawn(Bone) && !bInsideShell;
        States[Bone] = static_cast<uint8>(bRenderBone ? BVS_Visible : BVS_ExplicitlyHidden);
    }
    bBoneVisibilityDirty = true;
}

void UTimberWolfMeshComponent::CopyPose(const UTimberWolfMeshComponent& Source)
{
    if (BoneSpaceTransforms.Num() != Source.BoneSpaceTransforms.Num() || GetNumComponentSpaceTransforms() == 0) return;
    BoneSpaceTransforms = Source.BoneSpaceTransforms;
    ShowDrawnBones();
    MarkRefreshTransformDirty();
    RefreshBoneTransforms();
}

void UTimberWolfMeshComponent::SetCollapse(float LeftBuckle, float RightBuckle, const FRotator& InSlump, float InArmDroop)
{
    Buckle[0] = FMath::Clamp(LeftBuckle, 0.f, 1.f);
    Buckle[1] = FMath::Clamp(RightBuckle, 0.f, 1.f);
    Slump = InSlump;
    ArmDroop = InArmDroop;
}

void UTimberWolfMeshComponent::LoadFootfallSounds()
{
    ClassicFootsteps.Reset();
    bAlternateFootsteps = RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump;
    if (!RangeClassicAudio::IsEnabled())
    {
        OutsideSteps = nullptr;
        return;
    }
    for (const TCHAR* Surface : {TEXT("Ground"), TEXT("Water"), TEXT("Sand"), TEXT("Rock")})
        for (const TCHAR* Perspective : {TEXT(""), TEXT("Outside")})
            for (int32 Take = 1; Take <= 4; ++Take)
                ClassicFootsteps.Add(RangeClassicAudio::FindWave(FString::Printf(TEXT("Step%s%s%d"), Surface, Perspective, Take)));
    if (!ClassicFootsteps.ContainsByPredicate([](const auto& Clip) { return Clip != nullptr; }))
    {
        ClassicFootsteps.Reset();
        OutsideSteps = nullptr;
        return;
    }
    if (OutsideSteps) return;
    OutsideSteps = NewObject<USoundAttenuation>(this);
    // The 2017 exterior heavy footstep starts rolling off at 19 m and falls silent around 240 m.
    auto& Settings = OutsideSteps->Attenuation;
    Settings.DistanceAlgorithm = EAttenuationDistanceModel::Linear;
    Settings.AttenuationShapeExtents = FVector(1900.f, 0.f, 0.f);
    Settings.FalloffDistance = 22100.f;
}

void UTimberWolfMeshComponent::Footfall(int32 Index)
{
    FLeg& Leg = Legs[Index];
    const float Load = GaitWeight*(1.f-TuckWeight);
    ++Leg.Contacts;
    Leg.ContactAge = 0.f;
    Leg.ContactWeight = Load;
    auto* Pilot = Cast<ARangeWalker>(GetOwner());
    const UWorld* World = GetWorld();
    if (!Pilot || !World || !World->IsGameWorld() || World->GetNetMode() == NM_DedicatedServer || TuckWeight > .35f) return;
    const bool bPlayer = Pilot->IsPlayerControlled() && Pilot->IsLocallyControlled();
    const bool bOutside = !Pilot->IsPilotListenerInCockpit();
    const double Now = World->GetTimeSeconds();
    if (!bPlayer && (ClassicFootsteps.IsEmpty() || Now - LastFootfallSound < .2)) return;
    const FVector Contact = GetSocketLocation(GetBoneName(Leg.Foot));
    FVector Sole = Contact;
    Sole.Z = GetComponentTransform().TransformPosition(FVector(0., 0., Leg.GroundHeight)).Z;
    FName Material;
    const auto Surface = RangeFootsteps::AtSole(*Pilot, Sole, Material);
    if (bPlayer && !bGaitAirborne && Surface == RangeFootsteps::ESurface::Water) Pilot->NotifyWaterFootfall();
    if (Now - LastFootfallSound < .2) return;
    USoundWave* Wave = bAlternateFootsteps ? nullptr : FootfallSound[Index].Get();
    if (!ClassicFootsteps.IsEmpty())
    {
        const int32 Take = 2 * ((Leg.Contacts - 1) % 2) + Index;
        const int32 Variation = (bOutside ? 4 : 0) + Take;
        auto* Clip = ClassicFootsteps[8 * static_cast<int32>(Surface) + Variation].Get();
        if (!Clip && !bAlternateFootsteps) Clip = ClassicFootsteps[Variation].Get();
        if (Clip) Wave = Clip;
        else if (!bPlayer) return;
        UE_LOG(LogAudio, VeryVerbose, TEXT("Foot contact | %s | %s | %s | %s"), RangeFootsteps::Voice(Surface),
            *Material.ToString(), *GetNameSafe(Wave), *Sole.ToCompactString());
    }
    if (!Wave) return;
    LastFootfallSound = Now;
    ++FootfallSoundCount;
    const float Pitch = .95f + .05f*Load + .02f*FMath::Sin(2.4f*Leg.Contacts);
    const float Gain = .36f + .26f*Load;
    if (bOutside && OutsideSteps)
        UGameplayStatics::PlaySoundAtLocation(this, Wave, Contact, FRotator::ZeroRotator, Gain * .79f, Pitch, 0.f, OutsideSteps);
    else
        UGameplayStatics::PlaySoundAtLocation(this, Wave, Contact, Gain, Pitch);
}

bool UTimberWolfMeshComponent::IsFootPlanted(int32 Leg) const
{
    if (CataphractGait && CataphractGait->IsInitialized()) return CataphractGait->IsPlanted(Leg & 1);
    return !bGaitAirborne && Legs[Leg & 1].Swing < .02f;
}

float UTimberWolfMeshComponent::GetFootSwing(int32 Leg) const
{
    return Legs[Leg & 1].Swing;
}

FVector UTimberWolfMeshComponent::GetGaitCameraOffset() const
{
    // The hull sinks onto each landing foot, rises over it at mid-stance and leans toward it. PGI's first-person
    // walk drives the camera from the same clips that carry its footstep events; these amplitudes are authored.
    const float Weight = GaitWeight*(1.f-TuckWeight), Step = FMath::Frac(2.f*StepCycle);
    const float Heading = .5f*(Legs[0].Direction + Legs[1].Direction);
    FVector Offset(-1.2f*Heading*FMath::Sin(2.f*PI*Step), 2.2f*Legs[0].Side*FMath::Sin(2.f*PI*StepCycle),
        -3.f*FMath::Cos(2.f*PI*(Step-.1f)));
    Offset *= Weight;
    for (const FLeg& Leg : Legs)
    {
        // Each contact adds a short jolt that starts from rest and is gone within half a second.
        const float Jolt = Leg.ContactWeight*(FMath::Exp(-Leg.ContactAge/.12f) - FMath::Exp(-Leg.ContactAge/.025f));
        Offset += FVector(0., .7*Leg.Side, -1.9)*Jolt;
    }
    return Offset;
}

void UTimberWolfMeshComponent::ResetGait()
{
    if (CataphractGait) CataphractGait->Reset();
    StepCycle = GaitWeight = TuckWeight = GroundReach = 0.f;
    bGaitAirborne = false;
    for (int32 I = 0; I < 2; ++I)
    {
        FLeg& Leg = Legs[I];
        Leg.Phase = .5f*I;
        Leg.Direction = Leg.GroundHeight = Leg.GroundPitch = Leg.Swing = Leg.ContactWeight = 0.f;
        Leg.ContactAge = 100.f;
    }
}
