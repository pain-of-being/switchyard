#include "RangeCataphractTarget.h"
#include "RangeArena.h"
#include "RangeCataphractAssets.h"
#include "RangeCataphractTrialCheck.h"
#include "RangeNativeHitModel.h"
#include "TimberWolfMeshComponent.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"

namespace
{
using MechChassis::ERegion;
struct FStudyMount { const TCHAR* Bone; const TCHAR* Weapon; ERegion Region; };
constexpr FStudyMount CataphractMounts[] = {
    {TEXT("CTF_LT_PPC"), TEXT("PPC"), ERegion::LeftTorso},
    {TEXT("CTF_RT_PPC"), TEXT("PPC"), ERegion::RightTorso},
    {TEXT("CTF_RA_AC5"), TEXT("AC/5"), ERegion::RightArm}
};

constexpr FStudyMount AtlasMounts[] = {
    {TEXT("AS7_RT_AC20"), TEXT("AC/20"), ERegion::RightTorso},
    {TEXT("AS7_LT_LRM20"), TEXT("LRM 20"), ERegion::LeftTorso},
    {TEXT("AS7_LT_SRM6"), TEXT("SRM 6"), ERegion::LeftTorso},
    {TEXT("AS7_CT_ML1"), TEXT("MEDIUM LASER"), ERegion::Hull},
    {TEXT("AS7_CT_ML2"), TEXT("MEDIUM LASER"), ERegion::Hull},
    {TEXT("AS7_LA_ML"), TEXT("MEDIUM LASER"), ERegion::LeftArm},
    {TEXT("AS7_RA_ML"), TEXT("MEDIUM LASER"), ERegion::RightArm}
};

struct FStudyChassis
{
    const RangeChassisStudy::FAssets& Assets;
    const TCHAR* Label;
    const TCHAR* Eye;
    TConstArrayView<FStudyMount> Mounts;
    float TorsoLimit;
    std::array<float, MechChassis::RegionCount> Front, Rear, Structure;
};

const FStudyChassis& Chassis(bool bAtlas)
{
    // Base armor from each October stock loadout, structure and torso stops from its MDF.
    static const FStudyChassis Ctf{RangeChassisStudy::Cataphract, TEXT("CATAPHRACT CTF-3D"), TEXT("CTF_Eye"),
        CataphractMounts, 90.f,
        {52,18,44,44,38,38,32,32}, {18,0,0,0,0,0,18,18}, {44,15,22,22,30,30,30,30}};
    static const FStudyChassis As7{RangeChassisStudy::Atlas, TEXT("ATLAS AS7-D"), TEXT("AS7_Eye"),
        AtlasMounts, 80.f,
        {94,18,68,68,82,82,64,64}, {28,0,0,0,0,0,20,20}, {62,15,34,34,42,42,42,42}};
    return bAtlas ? As7 : Ctf;
}

MechChassis::FVec3 ChassisPoint(const FVector& Value)
{
    return {float(Value.X), float(Value.Y), float(Value.Z)};
}

bool ChooseLane(ARangeArena& Arena, FVector& Origin, double& Yaw)
{
    auto& World = *Arena.GetWorld();
    const auto* PC = World.GetFirstPlayerController();
    const APawn* Pilot = PC ? PC->GetPawn() : nullptr;
    const FVector Start = Pilot ? Pilot->GetActorLocation() : Arena.GetSite(TEXT("TrainingStart"));
    const FRotator Facing = Pilot ? Pilot->GetActorRotation() : Arena.GetSiteRotation(TEXT("TrainingStart"));
    const FVector Forward = FRotator(0., Facing.Yaw, 0.).Vector();
    const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
    const auto* Walker = Cast<ARangeWalker>(Pilot);
    const FVector Eye = Walker ? Walker->GetSightOrigin() : Start + FVector(0,0,1000.);
    const FCollisionObjectQueryParams Terrain(ECC_WorldStatic);
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(CataphractLane), true, Pilot);
    double Best = TNumericLimits<double>::Max();
    for (double Side : {1., -1.})
    {
        const double Heading = Facing.Yaw + Side * 108.;
        const FVector Lane = FRotator(0., Heading, 0.).Vector();
        for (double Distance : {3900., 3200., 4700., 5500.})
        {
            for (double Shift : {0., -700., 700.})
            {
                const FVector Candidate = Start + Forward * Distance + Right * (Shift - Side * 500.);
                double Cost = .07 * FMath::Abs(Distance - 3900.) + .05 * FMath::Abs(Shift);
                FVector Floor = FVector::ZeroVector;
                bool Clear = true;
                for (int32 Sample = 0; Sample <= 4; ++Sample)
                {
                    const FVector P = Candidate + Lane * (360. * Sample);
                    FHitResult Ground, Obstruction;
                    if (!World.LineTraceSingleByObjectType(Ground, P + FVector(0,0,2200.), P - FVector(0,0,7500.), Terrain, Query)
                        || Ground.ImpactNormal.Z < .82 || Arena.IsFootInWater(Ground.ImpactPoint)
                        || World.LineTraceSingleByObjectType(Obstruction, Eye, Ground.ImpactPoint + FVector(0,0,600.), Terrain, Query))
                    {
                        Clear = false;
                        break;
                    }
                    if (!Sample) Floor = Ground.ImpactPoint;
                    Cost += (1. - Ground.ImpactNormal.Z) * 1400. + FMath::Abs(Ground.ImpactPoint.Z - Floor.Z) * .15;
                }
                if (Clear && Cost < Best) { Best = Cost; Origin = Floor; Yaw = Heading; }
            }
        }
    }
    return Best < TNumericLimits<double>::Max();
}

// Quintic interpolation gives both ends of a movement zero velocity and acceleration.
double Ease(double Time, double Start, double Duration)
{
    const double T = FMath::Clamp((Time - Start) / Duration, 0., 1.);
    return T*T*T * (10. + T * (-15. + 6.*T));
}

double AlongLane(double T)
{
    return 1440.*Ease(T,1.5,8.) - 300.*Ease(T,10.,3.) - 1140.*Ease(T,24.,7.);
}

double Pivot(double T)
{
    return 180.*(Ease(T,14.,10.) - Ease(T,32.,10.));
}
}

ARangeCataphractTarget* ARangeCataphractTarget::SpawnInCanyon(ARangeArena& Arena, bool bAtlas)
{
    auto& World = *Arena.GetWorld();
    if (!World.GetOutermost()->GetName().EndsWith(TEXT("CanyonNetwork2017"))) return nullptr;
    const auto& Profile = Chassis(bAtlas);
    auto* BaseSkin = LoadObject<USkeletalMesh>(nullptr, Profile.Assets.Skin);
    auto* Skin = BaseSkin;
    FString Selected;
    if (bAtlas && FParse::Value(FCommandLine::Get(), TEXT("AtlasVariant="), Selected) &&
        !Selected.Equals(TEXT("Reaper"), ESearchCase::IgnoreCase))
    {
        Skin = nullptr;
        for (const auto& Variant : RangeChassisStudy::AtlasVariants())
        {
            if (Selected.Equals(Variant.Name, ESearchCase::IgnoreCase))
            {
                Skin = LoadObject<USkeletalMesh>(nullptr, *Variant.Package.ToString());
                break;
            }
        }
        if (!Skin)
        {
            UE_LOG(LogTemp, Error, TEXT("Atlas appearance '%s' must match an installed variant."), *Selected);
            return nullptr;
        }
        UE_LOG(LogTemp, Display, TEXT("Atlas appearance %s loaded %s"), *Selected, *Skin->GetPathName());
    }
    auto* Hull = LoadObject<URangeNativeHitModel>(nullptr, Profile.Assets.HitModel);
    if (!BaseSkin || !Hull || Hull->Parts.IsEmpty() || Hull->TargetCenters.Num() != int32(MechChassis::RegionCount)) return nullptr;
    const auto& Rig = Skin->GetRefSkeleton();
    for (auto Bone : RangeNativeHull::RegionBones) if (Rig.FindBoneIndex(Bone) == INDEX_NONE) return nullptr;
    for (const auto& Mount : Profile.Mounts) if (Rig.FindBoneIndex(Mount.Bone) == INDEX_NONE) return nullptr;
    if (Rig.FindBoneIndex(Profile.Eye) == INDEX_NONE) return nullptr;
    FVector Floor;
    double Heading;
    if (!ChooseLane(Arena, Floor, Heading))
    {
        UE_LOG(LogTemp, Error, TEXT("No dry, visible lane for %s near the Canyon drop."), Profile.Label);
        return nullptr;
    }
    const double HalfHeight = BaseSkin->GetImportedBounds().GetBox().Max.Z * .5;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Target = World.SpawnActor<ARangeCataphractTarget>(Floor + FVector(0,0,HalfHeight + 3.), FRotator(0,Heading,0), Spawn);
    if (!Target) return nullptr;
    Target->bAtlasStudy = bAtlas;
    Target->LaneYaw = Heading;
    Target->InstallStudyMesh(*Skin, *Hull, HalfHeight);
    Target->ConfigureTarget();
    UE_LOG(LogTemp, Display, TEXT("%s study on Canyon: lane starts at %s, heading %.1f, %d native hit groups."),
        bAtlas ? TEXT("Atlas") : TEXT("Cataphract"), *Floor.ToCompactString(), Heading, Hull->Parts.Num());
    if (FParse::Param(FCommandLine::Get(), bAtlas ? TEXT("AtlasStudyCheck") : TEXT("CataphractStudyCheck")))
        ARangeCataphractTrialCheck::Start(*Target);
    return Target;
}

void ARangeCataphractTarget::InstallStudyMesh(USkeletalMesh& Skin, URangeNativeHitModel& Hull, double HalfHeight)
{
    ChassisMesh->SetSkinnedAssetAndUpdate(&Skin);
    ChassisMesh->EmptyOverrideMaterials();
    NativeHitModel = &Hull;
    for (const auto& Model : FittedModels)
    {
        if (!Model) continue;
        Model->SetStaticMesh(nullptr);
        Model->SetVisibility(false);
    }
    const auto& Rig = Skin.GetRefSkeleton();
    const FVector PivotPoint = Skin.GetComposedRefPoseMatrix(Rig.FindBoneIndex(TEXT("Torso"))).GetOrigin();
    auto Definition = MechChassis::DefaultChassis;
    Definition.TorsoPivot = ChassisPoint(PivotPoint);
    const auto& Profile = Chassis(bAtlasStudy);
    Definition.MaxTorsoYawDegrees = Profile.TorsoLimit;
    TStaticArray<FBox, MechChassis::RegionCount> Boxes;
    for (auto& Box : Boxes) Box.Init();
    for (const auto& Part : Hull.Parts)
        if (Part.Region >= 0 && Part.Region < Hull.TargetCenters.Num())
            for (const auto& Point : Part.Points) Boxes[Part.Region] += Point;
    for (const auto Region : MechChassis::AllRegions)
    {
        const auto I = MechChassis::ToIndex(Region);
        const auto Frame = Definition.Regions[I].Frame;
        const FVector Center = Boxes[I].IsValid ? Boxes[I].GetCenter() : Hull.TargetCenters[I];
        Definition.Regions[I] = MechChassis::DefineRegion(Region, Frame,
            ChassisPoint(Frame == MechChassis::EFrame::Torso ? Center - PivotPoint : Center),
            ChassisPoint(Boxes[I].IsValid ? Boxes[I].GetExtent() : FVector(1.)), Profile.Front[I], Profile.Rear[I], Profile.Structure[I]);
    }
    Damage = MechChassis::FChassisDamageModel(Definition);
    CastChecked<UCapsuleComponent>(GetRootComponent())->SetCapsuleHalfHeight(HalfHeight);
    FootFrame->SetRelativeLocation(FVector(0,0,-HalfHeight));
    Torso->SetRelativeLocation(PivotPoint);
    SightMount = Skin.GetComposedRefPoseMatrix(Rig.FindBoneIndex(Profile.Eye)).GetOrigin() - PivotPoint;
    Sight->SetRelativeLocation(SightMount);
}

const TCHAR* ARangeCataphractTarget::GetChassisLabel() const
{
    return Chassis(bAtlasStudy).Label;
}

const TCHAR* ARangeCataphractTarget::GetScanWeapon(int32 Index, bool& bOnline) const
{
    const auto Mounts = Chassis(bAtlasStudy).Mounts;
    if (!Mounts.IsValidIndex(Index)) return nullptr;
    bOnline = !Damage.IsDisabled(Mounts[Index].Region);
    return Mounts[Index].Weapon;
}

void ARangeCataphractTarget::AdvanceRangeTarget(float Dt)
{
    if (Dt <= 0.f) return;
    UpdateJumpJets(Dt);
    const double Previous = CourseTime;
    const bool Limp = Damage.IsDisabled(ERegion::LeftLeg) || Damage.IsDisabled(ERegion::RightLeg);
    CourseTime += Dt * (Limp ? .35 : 1.);
    constexpr double Period = 44.;
    const double T = FMath::Fmod(CourseTime, Period);
    const double Last = FMath::Fmod(Previous, Period);
    const double Turn = FMath::FindDeltaAngleDegrees(GetActorRotation().Yaw, LaneYaw + Pivot(T));
    AddActorWorldRotation(FRotator(0,Turn,0));
    const FVector Before = GetActorLocation();
    MoveChassis(FRotator(0,LaneYaw,0).Vector() * (AlongLane(T) - AlongLane(Last)));
    const double Travel = FVector::DotProduct(GetActorLocation() - Before, GetActorForwardVector());
    SignedStep = Travel;
    TurnStep = Turn;
    Speed = Travel / Dt;
    const auto* PC = GetWorld()->GetFirstPlayerController();
    if (const APawn* Pilot = PC ? PC->GetPawn() : nullptr)
    {
        const double Bearing = (Pilot->GetActorLocation() - GetActorLocation()).Rotation().Yaw;
        const float Limit = FMath::Min(85.f, Chassis(bAtlasStudy).TorsoLimit);
        const float Demand = FMath::Clamp(float(FMath::FindDeltaAngleDegrees(GetActorRotation().Yaw, Bearing)), -Limit, Limit);
        SetTorsoYaw(FMath::FInterpConstantTo(TorsoYaw, Demand, Dt, 45.f));
    }
    ChassisMesh->Pose(Dt, TorsoYaw, 0.f, 0.f, Travel, Turn, !Systems.bGrounded, true);
    UpdateDriveAudio(Dt);
}
