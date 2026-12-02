#include "TimberWolfMeshComponent.h"

#include "DrawDebugHelpers.h"
#include "RangeStockPort.h"
#include "RangeCataphractAssets.h"
#include "RangeNativeHitModel.h"
#include "RangeWalker.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "RawIndexBuffer.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"

#include <algorithm>

namespace TimberWolfCollisionPrivate
{
struct FTriangle
{
    FVector3f A, B, C;
    uint32 Index;
    MechChassis::ERegion Region;
    MechChassis::EArmorFacing Facing = MechChassis::EArmorFacing::Undirected;
};

struct FNode
{
    FBox3f Bounds{ForceInit};
    int32 First = 0, Count = 0;
    int32 Left = INDEX_NONE, Right = INDEX_NONE;
};

// Positions are the actual F32 LOD0 vertices in mesh bind space. Moving a ray into
// each rigid bone's bind space avoids reskinning the mesh or rebuilding the trees.
struct FClosest
{
    double Fraction = 1.;
    const FTriangle* Triangle = nullptr;
};

bool EnterBounds(const FBox3f& Bounds, const FVector& Start, const FVector& Delta,
    double Last, double& Entry)
{
    Entry = 0.;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        const double Near = double(Bounds.Min[Axis]) - 1.e-6;
        const double Far = double(Bounds.Max[Axis]) + 1.e-6;
        if (Delta[Axis] == 0.)
        {
            if (Start[Axis] < Near || Start[Axis] > Far) return false;
            continue;
        }
        double A = (Near - Start[Axis]) / Delta[Axis];
        double B = (Far - Start[Axis]) / Delta[Axis];
        if (A > B) Swap(A, B);
        Entry = FMath::Max(Entry, A);
        Last = FMath::Min(Last, B);
        if (Entry > Last) return false;
    }
    return true;
}

void TestTriangle(const FTriangle& Triangle, const FVector& Start, const FVector& Delta,
    FClosest& Closest)
{
    const FVector A(Triangle.A), AB = FVector(Triangle.B) - A, AC = FVector(Triangle.C) - A;
    const FVector P = FVector::CrossProduct(Delta, AC);
    const double Det = FVector::DotProduct(AB, P);
    if (FMath::Abs(Det) <= 1.e-14) return;
    const FVector FromA = Start - A;
    const double U = FVector::DotProduct(FromA, P) / Det;
    constexpr double EdgeTolerance = 1.e-10;
    if (U < -EdgeTolerance || U > 1. + EdgeTolerance) return;
    const FVector Q = FVector::CrossProduct(FromA, AB);
    const double V = FVector::DotProduct(Delta, Q) / Det;
    if (V < -EdgeTolerance || U + V > 1. + EdgeTolerance) return;
    const double RawT = FVector::DotProduct(AC, Q) / Det;
    // A segment ending exactly on a sloped plate can divide to 1 + a few ULPs.
    constexpr double EndpointTolerance = 1.e-12;
    if (RawT < -EndpointTolerance || RawT > 1. + EndpointTolerance) return;
    const double T = FMath::Clamp(RawT, 0., 1.);
    if (T > Closest.Fraction) return;
    if (T == Closest.Fraction && Closest.Triangle && Triangle.Index >= Closest.Triangle->Index) return;
    Closest.Fraction = T;
    Closest.Triangle = &Triangle;
}

struct FBoneSurface
{
    int32 BoneIndex = INDEX_NONE;
    FName Name;
    FTransform InverseBind;
    double PivotRadius = 0.;
    TArray<FTriangle> Triangles;
    TArray<FNode> Nodes;

    int32 BuildNode(int32 First, int32 Count)
    {
        const int32 Index = Nodes.AddDefaulted();
        FBox3f Bounds(ForceInit);
        for (int32 I = First; I < First + Count; ++I)
        {
            Bounds += Triangles[I].A;
            Bounds += Triangles[I].B;
            Bounds += Triangles[I].C;
        }
        Nodes[Index].Bounds = Bounds;
        if (Index == 0)
            PivotRadius = InverseBind.TransformPosition(FVector(Bounds.GetCenter())).Size() +
                FVector(Bounds.GetExtent()).Size() * InverseBind.GetScale3D().GetAbsMax();
        Nodes[Index].First = First;
        Nodes[Index].Count = Count;
        if (Count <= 8) return Index;

        const FVector3f Size = Bounds.GetSize();
        int32 Axis = Size.X >= Size.Y ? 0 : 1;
        if (Size.Z > Size[Axis]) Axis = 2;
        const int32 LeftCount = Count / 2;
        FTriangle* Begin = Triangles.GetData() + First;
        std::nth_element(Begin, Begin + LeftCount, Begin + Count,
            [Axis](const FTriangle& L, const FTriangle& R)
            {
                const float LC = L.A[Axis] + L.B[Axis] + L.C[Axis];
                const float RC = R.A[Axis] + R.B[Axis] + R.C[Axis];
                return LC == RC ? L.Index < R.Index : LC < RC;
            });
        const int32 Left = BuildNode(First, LeftCount);
        const int32 Right = BuildNode(First + LeftCount, Count - LeftCount);
        Nodes[Index].Left = Left;
        Nodes[Index].Right = Right;
        return Index;
    }

    void TraceNode(int32 Index, const FVector& Start, const FVector& Delta, FClosest& Closest) const
    {
        const FNode& Node = Nodes[Index];
        if (Node.Left == INDEX_NONE)
        {
            for (int32 I = Node.First; I < Node.First + Node.Count; ++I)
                TestTriangle(Triangles[I], Start, Delta, Closest);
            return;
        }
        int32 First = Node.Left, Second = Node.Right;
        double EntryA = 0., EntryB = 0.;
        bool bHitA = EnterBounds(Nodes[First].Bounds, Start, Delta, Closest.Fraction, EntryA);
        bool bHitB = EnterBounds(Nodes[Second].Bounds, Start, Delta, Closest.Fraction, EntryB);
        if (bHitB && (!bHitA || EntryB < EntryA))
        {
            Swap(First, Second);
            Swap(bHitA, bHitB);
            Swap(EntryA, EntryB);
        }
        if (bHitA) TraceNode(First, Start, Delta, Closest);
        if (bHitB && EntryB <= Closest.Fraction) TraceNode(Second, Start, Delta, Closest);
    }

    void DrawNode(int32 Index, UWorld* World, const FTransform& ToComponent,
        const FTransform& ComponentToWorld) const
    {
        const FNode& Node = Nodes[Index];
        if (Node.Count > 384)
        {
            DrawNode(Node.Left, World, ToComponent, ComponentToWorld);
            DrawNode(Node.Right, World, ToComponent, ComponentToWorld);
            return;
        }
        const FVector Center = ComponentToWorld.TransformPosition(
            ToComponent.TransformPosition(FVector(Node.Bounds.GetCenter())));
        const FVector Extent = FVector(Node.Bounds.GetExtent()) *
            ToComponent.GetScale3D().GetAbs() * ComponentToWorld.GetScale3D().GetAbs();
        const FQuat Rotation = ComponentToWorld.GetRotation() * ToComponent.GetRotation();
        const FColor Color = ARangeWalker::GetInspectionColor(Triangles[Node.First].Region);
        DrawDebugBox(World, Center, Extent, Rotation, Color, false, -1.f, 0, .75f);
    }
};
}

class FTimberWolfCollision
{
public:
    const FSkeletalMeshRenderData* Source = nullptr;
    TArray<TimberWolfCollisionPrivate::FBoneSurface> Bones;

    TArray<TimberWolfCollisionPrivate::FBoneSurface> NativeHitBones;

    bool LoadPhysicalModel(const USkinnedAsset& Asset, const TCHAR* Path)
    {
        const auto* Model = LoadObject<URangeNativeHitModel>(nullptr, Path);
        if (!Model || Model->Parts.IsEmpty()) return false;
        uint32 Order = 0;
        for (const auto& Part : Model->Parts)
        {
            const int32 Joint = Asset.GetRefSkeleton().FindBoneIndex(Part.Bone);
            if (Joint == INDEX_NONE || Part.Region < 0 || Part.Region >= int32(MechChassis::RegionCount) ||
                Part.Indices.IsEmpty() || Part.Indices.Num() % 3 != 0) return false;
            auto& Bone = NativeHitBones.AddDefaulted_GetRef();
            Bone.Name = Part.Bone;
            Bone.BoneIndex = Joint;
            Bone.InverseBind = FTransform(Asset.GetComposedRefPoseMatrix(Joint)).Inverse();
            for (int32 I = 0; I < Part.Indices.Num(); I += 3)
            {
                const int32 A = Part.Indices[I], B = Part.Indices[I + 1], C = Part.Indices[I + 2];
                if (!Part.Points.IsValidIndex(A) || !Part.Points.IsValidIndex(B) || !Part.Points.IsValidIndex(C)) return false;
                Bone.Triangles.Add({FVector3f(Part.Points[A]), FVector3f(Part.Points[B]), FVector3f(Part.Points[C]), Order++,
                    static_cast<MechChassis::ERegion>(Part.Region),
                    Part.bRear ? MechChassis::EArmorFacing::Rear : MechChassis::EArmorFacing::Front});
            }
            Bone.BuildNode(0, Bone.Triangles.Num());
        }
        UE_LOG(LogTemp, Display, TEXT("%s physical armor: %u original triangles"), *Asset.GetName(), Order);
        return true;
    }

    bool Build(const USkinnedAsset& Asset, const FSkeletalMeshLODRenderData& LOD)
    {
        const FReferenceSkeleton& Skeleton = Asset.GetRefSkeleton();
        TArray<FTransform> Bind = Skeleton.GetRefBonePose();
        for (int32 I = 1; I < Bind.Num(); ++I)
            Bind[I] *= Bind[Skeleton.GetParentIndex(I)];
        TArray<int32> BoneToSurface;
        BoneToSurface.Init(INDEX_NONE, Bind.Num());
        const auto* Indices = LOD.MultiSizeIndexContainer.GetIndexBuffer();
        const auto& Positions = LOD.StaticVertexBuffers.PositionVertexBuffer;
        const auto& UVs = LOD.StaticVertexBuffers.StaticMeshVertexBuffer;
        const auto* Weights = LOD.GetSkinWeightVertexBuffer();
        const uint32 VertexCount = Positions.GetNumVertices();
        if (!VertexCount || UVs.GetNumTexCoords() < 2 || UVs.GetNumVertices() != VertexCount ||
            Weights->GetNumVertices() != VertexCount) return false;

        uint32 TotalTriangles = 0;
        for (const FSkelMeshRenderSection& Section : LOD.RenderSections)
        {
            if (!Section.IsValid()) continue;
            if (uint64(Section.BaseIndex) + uint64(Section.NumTriangles) * 3 > uint64(Indices->Num()))
                return false;
            for (uint32 I = 0; I < Section.NumTriangles; ++I)
            {
                uint32 Vertices[3];
                int32 BoneIndex = INDEX_NONE, Region = INDEX_NONE;
                const uint32 First = Section.BaseIndex + I * 3;
                for (uint32 Corner = 0; Corner < 3; ++Corner)
                {
                    const uint32 V = Indices->Get(First + Corner);
                    int32 LocalBone = INDEX_NONE;
                    if (V >= VertexCount || !Weights->GetRigidWeightBone(V, LocalBone) ||
                        !Section.BoneMap.IsValidIndex(LocalBone)) return false;
                    const int32 B = Section.BoneMap[LocalBone];
                    // The material also reads this per-face identifier from UV channel 1.
                    const float Label = UVs.GetVertexUV(V, 1).X * (MechChassis::RegionCount - 1);
                    if (!FMath::IsFinite(Label)) return false;
                    const int32 R = FMath::RoundToInt(Label);
                    if (!Bind.IsValidIndex(B) || R < 0 || R >= int32(MechChassis::RegionCount) ||
                        !FMath::IsNearlyEqual(Label, float(R), .01f)) return false;
                    if (Corner > 0 && (B != BoneIndex || R != Region)) return false;
                    Vertices[Corner] = V;
                    BoneIndex = B;
                    Region = R;
                }
                int32& SurfaceIndex = BoneToSurface[BoneIndex];
                if (SurfaceIndex == INDEX_NONE)
                {
                    SurfaceIndex = Bones.AddDefaulted();
                    auto& Surface = Bones[SurfaceIndex];
                    Surface.BoneIndex = BoneIndex;
                    Surface.Name = Skeleton.GetBoneName(BoneIndex);
                    Surface.InverseBind = Bind[BoneIndex].Inverse();
                }
                Bones[SurfaceIndex].Triangles.Add({Positions.VertexPosition(Vertices[0]),
                    Positions.VertexPosition(Vertices[1]), Positions.VertexPosition(Vertices[2]),
                    First, static_cast<MechChassis::ERegion>(Region)});
            }
            TotalTriangles += Section.NumTriangles;
        }
        if (Bones.IsEmpty()) return false;
        for (auto& Bone : Bones) Bone.BuildNode(0, Bone.Triangles.Num());
        UE_LOG(LogTemp, Display, TEXT("Timber Wolf surface collision: %u render triangles, %d rigid bones"),
            TotalTriangles, Bones.Num());
        const FName Package = Asset.GetOutermost()->GetFName();
        if (Package == FName(DragonSlayer::NativeTimberSkin())) return LoadPhysicalModel(Asset, DragonSlayer::NativeTimberHitModel());
        for (const auto& Port : RangeStockPort::Ports)
            if (Package == FName(Port.Skin)) return LoadPhysicalModel(Asset, Port.HitModel);
        if (const auto* Study = RangeChassisStudy::ForSkin(Package)) return LoadPhysicalModel(Asset, Study->HitModel);
        return Package != FName(DragonSlayer::Skin) || LoadPhysicalModel(Asset, DragonSlayer::HitModel);
    }
};

const FTimberWolfCollision* UTimberWolfMeshComponent::GetSurfaceCollision() const
{
    // Runtime queries and pose updates both run on the game thread. No cache entry
    // owns a UObject or render buffer; the last live walker releases the copied trees.
    check(IsInGameThread());
    const USkinnedAsset* Asset = GetSkinnedAsset();
    if (!Asset || CollisionAsset.Get() != Asset) SurfaceCollision.Reset();
    const FSkeletalMeshRenderData* Render = Asset ? Asset->GetResourceForRendering() : nullptr;
    if (!Render || Render->LODRenderData.Num() == 0) return nullptr;
    if (CollisionAsset.Get() == Asset && SurfaceCollision && SurfaceCollision->Source == Render)
        return SurfaceCollision.Get();

    static TMap<TWeakObjectPtr<const USkinnedAsset>, TWeakPtr<const FTimberWolfCollision>> Shared;
    const TWeakObjectPtr<const USkinnedAsset> Key(Asset);
    for (auto It = Shared.CreateIterator(); It; ++It)
        if (!It.Key().IsValid() || !It.Value().IsValid()) It.RemoveCurrent();
    if (const auto* Weak = Shared.Find(Key))
    {
        SurfaceCollision = Weak->Pin();
        if (SurfaceCollision && SurfaceCollision->Source == Render)
        {
            CollisionAsset = Key;
            return SurfaceCollision.Get();
        }
    }

    const FSkeletalMeshLODInfo* Info = Asset->GetLODInfo(0);
    if (!Info || !Info->bAllowCPUAccess)
    {
        if (CollisionAsset != Key)
            UE_LOG(LogTemp, Error, TEXT("%s needs LOD0 CPU access for Timber Wolf surface collision"),
                *GetNameSafe(Asset));
        CollisionAsset = Key;
        SurfaceCollision.Reset();
        return nullptr;
    }
    const auto& LOD = Render->LODRenderData[0];
    if (!LOD.MultiSizeIndexContainer.IsIndexBufferValid()) return nullptr;
    const auto* Indices = LOD.MultiSizeIndexContainer.GetIndexBuffer();
    const auto* Weights = LOD.GetSkinWeightVertexBuffer();
    if (Indices->Num() <= 0 || Indices->GetResourceDataSize() <
        int64(Indices->Num()) * LOD.MultiSizeIndexContainer.GetDataTypeSize() ||
        !LOD.StaticVertexBuffers.PositionVertexBuffer.GetVertexData() ||
        !LOD.StaticVertexBuffers.StaticMeshVertexBuffer.GetTexCoordData() ||
        !Weights || !Weights->GetDataVertexBuffer()->GetWeightData()) return nullptr;

    auto New = MakeShared<FTimberWolfCollision>();
    New->Source = Render;
    if (!New->Build(*Asset, LOD))
    {
        New->Bones.Reset();
        New->NativeHitBones.Reset();
        UE_LOG(LogTemp, Error, TEXT("Invalid rigid bone, UV region, or triangle data on %s LOD0"),
            *GetNameSafe(Asset));
    }
    SurfaceCollision = New;
    CollisionAsset = Key;
    Shared.Add(Key, SurfaceCollision);
    return SurfaceCollision.Get();
}

FBox UTimberWolfMeshComponent::GetSurfaceWorldBounds() const
{
    FBox WorldBounds(ForceInit);
    const FTimberWolfCollision* Surface = GetSurfaceCollision();
    if (!Surface) return WorldBounds;
    const auto& Pose = GetComponentSpaceTransforms();
    for (const auto& Bone : Surface->NativeHitBones.IsEmpty() ? Surface->Bones : Surface->NativeHitBones)
    {
        if (!Pose.IsValidIndex(Bone.BoneIndex) || Bone.Nodes.IsEmpty()) continue;
        const auto& Local = Bone.Nodes[0].Bounds;
        const FBox Root(FVector(Local.Min), FVector(Local.Max));
        const FMatrix BoneToWorld = Bone.InverseBind.ToMatrixWithScale() * Pose[Bone.BoneIndex].ToMatrixWithScale() * GetComponentTransform().ToMatrixWithScale();
        WorldBounds += Root.TransformBy(BoneToWorld);
    }
    return WorldBounds;
}

bool UTimberWolfMeshComponent::TraceSurface(const FVector& Start, const FVector& End,
    FTimberWolfSurfaceHit& OutHit) const
{
    return TraceMovingSurface(Start, End, {}, FVector2D(-1., -1.), OutHit);
}

bool UTimberWolfMeshComponent::TraceMovingSurface(const FVector& Start, const FVector& End,
    TConstArrayView<FTransform> PreviousJoints, FVector2D FrameRange, FTimberWolfSurfaceHit& OutHit,
    TConstArrayView<FTransform> EndWorldPose, TConstArrayView<uint8> DrawnPose) const
{
    if (Start.ContainsNaN() || End.ContainsNaN() || Start == End) return false;
    const FTimberWolfCollision* Surface = GetSurfaceCollision();
    if (!Surface) return false;
    const auto& PoseTransforms = GetComponentSpaceTransforms();
    const FTransform& ToWorld = GetComponentTransform();
    const FVector ComponentStart = ToWorld.InverseTransformPosition(Start);
    const FVector ComponentEnd = ToWorld.InverseTransformPosition(End);
    TimberWolfCollisionPrivate::FClosest Closest;
    FName HitBone;
    FMatrix HitToWorld;
    const auto WasDrawn = [&](int32 BoneIndex)
    {
        return DrawnPose.IsEmpty() ? IsBoneDrawn(BoneIndex) : DrawnPose.IsValidIndex(BoneIndex) && DrawnPose[BoneIndex] != 0;
    };
    for (const auto& Bone : Surface->NativeHitBones.IsEmpty() ? Surface->Bones : Surface->NativeHitBones)
    {
        // Physical proxies can contain neighboring plate materials on the same rigid joint.
        if (!Surface->NativeHitBones.IsEmpty() &&
            !WasDrawn(GetBoneIndex(RangeNativeHull::RegionBones[MechChassis::ToIndex(Bone.Triangles[0].Region)]))) continue;
        // Plates that have fallen off the chassis no longer stop fire.
        if (!PoseTransforms.IsValidIndex(Bone.BoneIndex) || !WasDrawn(Bone.BoneIndex)) continue;
        if (PreviousJoints.IsValidIndex(Bone.BoneIndex))
        {
            RangeSurfaceMotion::FHit MovingHit;
            const TimberWolfCollisionPrivate::FTriangle* Face = nullptr;
            const auto Trace = [&](const FVector& A, const FVector& B, double& Time)
            {
                TimberWolfCollisionPrivate::FClosest Local;
                const FVector LocalA = Bone.InverseBind.InverseTransformPosition(A);
                const FVector Delta = Bone.InverseBind.InverseTransformPosition(B) - LocalA;
                double Entry;
                if (!TimberWolfCollisionPrivate::EnterBounds(Bone.Nodes[0].Bounds, LocalA, Delta, 1., Entry)) return false;
                Bone.TraceNode(0, LocalA, Delta, Local);
                if (!Local.Triangle) return false;
                Time = Local.Fraction;
                Face = Local.Triangle;
                return true;
            };
            const FTransform EndBone = EndWorldPose.IsValidIndex(Bone.BoneIndex) ? EndWorldPose[Bone.BoneIndex] : PoseTransforms[Bone.BoneIndex] * ToWorld;
            if (RangeSurfaceMotion::Trace(Start, End, PreviousJoints[Bone.BoneIndex], EndBone,
                FrameRange, Closest.Fraction, Bone.PivotRadius, Trace, MovingHit) &&
                (MovingHit.Time < Closest.Fraction || !Closest.Triangle || Face->Index < Closest.Triangle->Index))
            {
                Closest = {MovingHit.Time, Face};
                HitBone = Bone.Name;
                HitToWorld = Bone.InverseBind.ToMatrixWithScale() * MovingHit.Frame.ToMatrixWithScale();
            }
            continue;
        }
        const auto& BonePose = PoseTransforms[Bone.BoneIndex];
        // Invert the two skinning transforms separately to preserve nonuniform arm fit.
        const FVector LocalStart = Bone.InverseBind.InverseTransformPosition(BonePose.InverseTransformPosition(ComponentStart));
        const FVector Delta = Bone.InverseBind.InverseTransformPosition(BonePose.InverseTransformPosition(ComponentEnd)) - LocalStart;
        double Entry;
        if (!TimberWolfCollisionPrivate::EnterBounds(Bone.Nodes[0].Bounds, LocalStart, Delta,
                Closest.Fraction, Entry)) continue;
        const auto* Previous = Closest.Triangle;
        Bone.TraceNode(0, LocalStart, Delta, Closest);
        if (Previous != Closest.Triangle)
        {
            HitBone = Bone.Name;
            HitToWorld = Bone.InverseBind.ToMatrixWithScale() * BonePose.ToMatrixWithScale() * ToWorld.ToMatrixWithScale();
        }
    }
    if (!Closest.Triangle) return false;
    const auto& Face = *Closest.Triangle;
    const FVector AB(HitToWorld.TransformVector(FVector(Face.B) - FVector(Face.A)));
    const FVector AC(HitToWorld.TransformVector(FVector(Face.C) - FVector(Face.A)));
    FVector Normal = FVector::CrossProduct(AB, AC).GetSafeNormal();
    if (FVector::DotProduct(Normal, End - Start) > 0.) Normal *= -1.;
    OutHit = {float(Closest.Fraction), Start + (End - Start) * Closest.Fraction, Normal, HitBone, Face.Region, nullptr, Face.Facing};
    return true;
}

void UTimberWolfMeshComponent::DrawSurfaceBounds() const
{
#if ENABLE_DRAW_DEBUG
    const auto* Surface = GetSurfaceCollision();
    if (!Surface || !GetWorld()) return;
    const auto& PoseTransforms = GetComponentSpaceTransforms();
    for (const auto& Bone : Surface->NativeHitBones.IsEmpty() ? Surface->Bones : Surface->NativeHitBones)
        if (PoseTransforms.IsValidIndex(Bone.BoneIndex) && IsBoneDrawn(Bone.BoneIndex))
            Bone.DrawNode(0, GetWorld(), Bone.InverseBind * PoseTransforms[Bone.BoneIndex], GetComponentTransform());
#endif
}

FBox UTimberWolfMeshComponent::GetPosedArmorBounds(const FTransform& FrameToWorld, FName OnlyBone) const
{
    FBox ArmorBounds(ForceInit);
    const auto* Surface = GetSurfaceCollision();
    if (!Surface) return ArmorBounds;
    const auto& Pose = GetComponentSpaceTransforms();
    const FMatrix ToFrame = GetComponentTransform().ToMatrixWithScale() * FrameToWorld.ToInverseMatrixWithScale();
    for (const auto& Bone : Surface->Bones)
    {
        if ((!OnlyBone.IsNone() && Bone.Name != OnlyBone) || !Pose.IsValidIndex(Bone.BoneIndex) || !IsBoneDrawn(Bone.BoneIndex)) continue;
        const FMatrix BoneToFrame = Bone.InverseBind.ToMatrixWithScale() * Pose[Bone.BoneIndex].ToMatrixWithScale() * ToFrame;
        for (const auto& Face : Bone.Triangles)
        {
            ArmorBounds += FVector(BoneToFrame.TransformPosition(FVector(Face.A)));
            ArmorBounds += FVector(BoneToFrame.TransformPosition(FVector(Face.B)));
            ArmorBounds += FVector(BoneToFrame.TransformPosition(FVector(Face.C)));
        }
    }
    return ArmorBounds;
}

void UTimberWolfMeshComponent::GetRestRegionBounds(TStaticArray<FBox, MechChassis::RegionCount>& Out) const
{
    for (FBox& Box : Out) Box.Init();
    if (const auto* Surface = GetSurfaceCollision())
        for (const auto& Bone : Surface->Bones)
        {
            if (HiddenFittings.IsValidIndex(Bone.BoneIndex) && HiddenFittings[Bone.BoneIndex]) continue;
            for (const auto& Face : Bone.Triangles)
            {
                auto& Box = Out[MechChassis::ToIndex(Face.Region)];
                Box += FVector(Face.A);
                Box += FVector(Face.B);
                Box += FVector(Face.C);
            }
        }
}

int32 UTimberWolfMeshComponent::GetDrawnTriangleCount() const
{
    int32 Count = 0;
    if (const auto* Surface = GetSurfaceCollision())
        for (const auto& Bone : Surface->Bones)
            if (IsBoneDrawn(Bone.BoneIndex)) Count += Bone.Triangles.Num();
    return Count;
}

void UTimberWolfMeshComponent::GetDrawnCorners(TArray<FVector>& OutCorners) const
{
    OutCorners.Reset();
    const auto* Surface = GetSurfaceCollision();
    if (!Surface) return;
    const auto& PoseTransforms = GetComponentSpaceTransforms();
    for (const auto& Bone : Surface->Bones)
    {
        if (!PoseTransforms.IsValidIndex(Bone.BoneIndex) || !IsBoneDrawn(Bone.BoneIndex)) continue;
        const FTransform ToComponent = Bone.InverseBind * PoseTransforms[Bone.BoneIndex];
        const FVector Min(Bone.Nodes[0].Bounds.Min), Max(Bone.Nodes[0].Bounds.Max);
        for (int32 Corner = 0; Corner < 8; ++Corner)
            OutCorners.Add(ToComponent.TransformPosition(FVector(Corner & 1 ? Max.X : Min.X,
                Corner & 2 ? Max.Y : Min.Y, Corner & 4 ? Max.Z : Min.Z)));
    }
}
