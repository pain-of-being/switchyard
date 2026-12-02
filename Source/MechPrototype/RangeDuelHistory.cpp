#include "RangeDuelHistory.h"
#include "RangeWalker.h"
#include "TimberWolfMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

void FRangeDuelHistory::Capture(const ARangeWalker& Walker, double Time)
{
    const auto* Mesh = Walker.GetChassisMesh();
    const auto& Bones = Mesh->GetComponentSpaceTransforms();
    if (Bones.IsEmpty()) return;
    const FTransform Root = Bones[0] * Mesh->GetComponentTransform();
    if (!Frames.IsEmpty())
    {
        const auto& Last = Frames.Last();
        if (Time <= Last.Time || Last.Pose.Rig != Mesh->GetSkinnedAsset() || Bones.Num() != Last.Pose.Joints.Num() ||
            FVector::DistSquared(Root.GetLocation(), Last.Pose.Joints[0].GetLocation()) > FMath::Square(2000.))
            Frames.Reset();
    }
    while (Frames.Num() > 1 && Frames[1].Time < Time - MaxRewind - .06) Frames.RemoveAt(0, 1, EAllowShrinking::No);
    auto& Frame = Frames.AddDefaulted_GetRef();
    Frame.Time = Time;
    Frame.Pose.Rig = Mesh->GetSkinnedAsset();
    Frame.Pose.ArmorHeading = Walker.FootFrame->GetComponentQuat() * FRotator(0.,Walker.TorsoYaw,0.).Quaternion();
    Frame.Pose.Joints.Reserve(Bones.Num());
    for (int32 Index = 0; Index < Bones.Num(); ++Index)
    {
        Frame.Pose.Joints.Add(Bones[Index] * Mesh->GetComponentTransform());
        Frame.Drawn.Add(Mesh->IsBoneDrawn(Index));
    }
    for (int32 Index = 0; Index < Walker.FittedModels.Num(); ++Index)
    {
        auto* Model = Walker.FittedModels[Index].Get();
        const bool Active = Model && !Walker.IsSectionShed(Walker.GetArsenal().GetLoadout().RegionForMount(Index));
        Frame.Pose.Mounts.Add({Active ? Model->GetStaticMesh() : nullptr, Active ? Model->GetComponentTransform() : FTransform::Identity});
    }
}

bool FRangeDuelHistory::Bracket(double Time, int32& Low, int32& High, float& Alpha) const
{
    if (Frames.IsEmpty() || Time < Frames[0].Time - .002) return false;
    High = 0;
    while (High + 1 < Frames.Num() && Frames[High].Time < Time) ++High;
    Low = !High || Time >= Frames[High].Time ? High : High-1;
    Alpha = Low == High ? 0.f : FMath::Clamp(float((Time-Frames[Low].Time)/(Frames[High].Time-Frames[Low].Time)),0.f,1.f);
    return true;
}

bool FRangeDuelHistory::Sample(double Time, FFrame& Out) const
{
    int32 Low, High;
    float Alpha;
    if (!Bracket(Time,Low,High,Alpha)) return false;
    const auto& B = Frames[High];
    if (Low == High) { Out = B; return true; }
    const auto& A = Frames[Low];
    Out = A;
    Out.Time = Time;
    for (int32 I = 0; I < Out.Pose.Joints.Num(); ++I) Out.Pose.Joints[I].Blend(A.Pose.Joints[I],B.Pose.Joints[I],Alpha);
    for (int32 I = 0; I < Out.Pose.Mounts.Num(); ++I)
        if (A.Pose.Mounts[I].Mesh == B.Pose.Mounts[I].Mesh)
            Out.Pose.Mounts[I].World.Blend(A.Pose.Mounts[I].World,B.Pose.Mounts[I].World,Alpha);
    Out.Pose.ArmorHeading = FQuat::Slerp(A.Pose.ArmorHeading, B.Pose.ArmorHeading, Alpha);
    return true;
}

bool FRangeDuelHistory::GetAnchor(const ARangeWalker& Walker, FName Bone, int32 Module, double Time, FTransform& Out) const
{
    // A continuous laser asks for a single joint on each sample. Avoid copying both complete skeletons and gun arrays.
    int32 Low, High;
    float Alpha;
    if (!Bracket(Time,Low,High,Alpha)) return false;
    const auto& A = Frames[Low].Pose;
    const auto& B = Frames[High].Pose;
    if (A.Mounts.IsValidIndex(Module))
    {
        const auto& Mount = A.Mounts[Module];
        if (!Mount.Mesh.IsValid()) return false;
        Out = Mount.World;
        if (Low != High && B.Mounts.IsValidIndex(Module) && B.Mounts[Module].Mesh == Mount.Mesh)
            Out.Blend(Mount.World,B.Mounts[Module].World,Alpha);
        return true;
    }
    const int32 Index = Walker.GetChassisMesh()->GetBoneIndex(Bone);
    if (!A.Joints.IsValidIndex(Index)) return false;
    if (Low == High) Out = A.Joints[Index];
    else Out.Blend(A.Joints[Index],B.Joints[Index],Alpha);
    return true;
}
bool FRangeDuelHistory::Trace(const ARangeWalker& Walker, const FVector& Start, const FVector& End,
    double From, double To, FTimberWolfSurfaceHit& Hit) const
{
    // A late bolt can span several real poses. Sweep each interval in travel order.
    if (To-From > .017)
    {
        for (const auto& Frame : Frames)
        {
            if (Frame.Time <= From + .0001 || Frame.Time >= To - .0001) continue;
            const double T = (Frame.Time-From)/(To-From);
            const FVector Mid = FMath::Lerp(Start,End,T);
            if (Trace(Walker,Start,Mid,From,Frame.Time,Hit)) { Hit.Fraction *= float(T); return true; }
            if (!Trace(Walker,Mid,End,Frame.Time,To,Hit)) return false;
            Hit.Fraction = float(T + (1.-T)*Hit.Fraction);
            return true;
        }
    }
    FFrame Earlier, Later;
    if (!Sample(From, Earlier)) return false;
    if (To > From && !Sample(To, Later)) return false;
    return TracePoses(Walker, Start, End, Earlier.Pose, To > From ? Later.Pose : Earlier.Pose, Earlier.Drawn, Hit);
}

bool FRangeDuelHistory::TracePoses(const ARangeWalker& Walker, const FVector& Start, const FVector& End,
    const FRangeSurfacePose& StartPose, const FRangeSurfacePose& EndPose, const TArray<uint8>& Drawn, FTimberWolfSurfaceHit& Hit)
{
    Hit = {};
    bool Found = Walker.ChassisMesh->TraceMovingSurface(Start,End,StartPose.Joints,FVector2D(0.,1.),Hit,EndPose.Joints,Drawn);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(DuelFittedArmor),true);
    for (int32 I = 0; I < StartPose.Mounts.Num(); ++I)
    {
        const auto& A = StartPose.Mounts[I];
        const auto& B = EndPose.Mounts[I];
        auto* Model = Walker.FittedModels[I].Get();
        if (!A.Mesh.IsValid() || A.Mesh != B.Mesh || !Model || Model->GetStaticMesh() != A.Mesh.Get()) continue;
        const FTransform Current = Model->GetComponentTransform();
        FHitResult Contact;
        const auto TraceLocal = [&](const FVector& P, const FVector& Q,double& Fraction)
        {
            if (!Model->LineTraceComponent(Contact,Current.TransformPosition(P),Current.TransformPosition(Q),Query)) return false;
            Fraction = Contact.Time;
            return true;
        };
        RangeSurfaceMotion::FHit Intercept;
        const auto Bounds = A.Mesh->GetBounds();
        if (!RangeSurfaceMotion::Trace(Start,End,A.World,B.World,FVector2D(0.,1.),Found ? Hit.Fraction : 1.,
            Bounds.Origin.Size()+Bounds.SphereRadius,TraceLocal,Intercept) || (Found && Intercept.Time >= Hit.Fraction)) continue;
        Found = true;
        Hit.Fraction = float(Intercept.Time);
        Hit.Point = FMath::Lerp(Start,End,Intercept.Time);
        Hit.Normal = Intercept.Frame.TransformVectorNoScale(Current.InverseTransformVectorNoScale(Contact.ImpactNormal));
        Hit.Bone = Walker.ChassisMesh->GetMountPoseBone(Walker.MuzzleSockets[I]);
        Hit.Region = Walker.GetArsenal().GetLoadout().RegionForMount(I);
        Hit.Surface = Walker.FittedModels[I].Get();
        Hit.Facing = MechChassis::EArmorFacing::Undirected;
    }
    if (Found && Hit.Facing == MechChassis::EArmorFacing::Undirected)
    {
        const FVector Local = FQuat::Slerp(StartPose.ArmorHeading, EndPose.ArmorHeading, Hit.Fraction).UnrotateVector(End-Start);
        Hit.Facing = MechChassis::GetImpactFacing({float(Local.X),float(Local.Y),float(Local.Z)},0.f);
    }
    return Found;
}
