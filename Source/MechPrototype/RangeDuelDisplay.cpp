#include "RangeDuelDisplay.h"
#include "RangeDuelWalker.h"
#include "RangeGameMode.h"
#include "TimberWolfMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/NetConnection.h"
#include "Engine/PackageMapClient.h"
#include "Engine/SkinnedAsset.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"

namespace
{
FVector WirePosition(const FVector& P)
{
    return FVector(FMath::RoundToDouble(P.X * 10.) / 10., FMath::RoundToDouble(P.Y * 10.) / 10.,
        FMath::RoundToDouble(P.Z * 10.) / 10.);
}
FQuat WireRotation(const FRotator& R)
{
    const auto Axis = [](double V) { return FRotator::DecompressAxisFromShort(FRotator::CompressAxisToShort(V)); };
    return FRotator(Axis(R.Pitch), Axis(R.Yaw), Axis(R.Roll)).Quaternion();
}
uint64 NewToken()
{
    const FGuid Unique = FGuid::NewGuid();
    const uint64 Bits = (uint64(Unique.A) << 32) | Unique.D;
    return Bits ? Bits : 1;
}
}

namespace
{
// Signed 16-bit residuals span half of one existing position/rotation quantization cell.
constexpr double PositionUnit = FRangeDuelOwnerRoot::PositionCellCm / (2. * 32767.);
constexpr double RotationUnit = FRangeDuelOwnerRoot::RotationCellDegrees / (2. * 32767.);
}

uint8 FRangeDuelOwnerRoot::Capture(const FRangeDuelPose& Pose)
{
    Time = Pose.Time;
    const FVector Delta = Pose.Position - WirePosition(Pose.Position);
    const auto Angle = [](double V)
    {
        const double Wire = FRotator::DecompressAxisFromShort(FRotator::CompressAxisToShort(V));
        return FMath::FindDeltaAngleDegrees(Wire, V) / RotationUnit;
    };
    const double Values[] = {Delta.X / PositionUnit, Delta.Y / PositionUnit, Delta.Z / PositionUnit,
        Angle(Pose.Rotation.Pitch), Angle(Pose.Rotation.Yaw), Angle(Pose.Rotation.Roll)};
    uint8 Mask = 0;
    for (int32 I = 0; I < UE_ARRAY_COUNT(Axes); ++I)
    {
        Axes[I] = int16(FMath::Clamp(FMath::RoundToInt(Values[I]), -32767, 32767));
        if (Axes[I]) Mask |= uint8(1u << I);
    }
    return Mask;
}

void FRangeDuelOwnerRoot::Apply(FVector& Position, FRotator& Rotation) const
{
    Position += FVector(Axes[0], Axes[1], Axes[2]) * PositionUnit;
    Rotation += FRotator(Axes[3] * RotationUnit, Axes[4] * RotationUnit, Axes[5] * RotationUnit);
}

bool FRangeDuelSnapshot::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& Success)
{
    uint64 PeerId = 0;
    uint8 AxisMask = 0;
    FRangeDuelOwnerRoot Residual;
    if (Ar.IsSaving())
    {
        auto* ClientMap = Cast<UPackageMapClient>(Map);
        auto* Link = ClientMap ? ClientMap->GetConnection() : nullptr;
        auto* Target = Source.Get();
        if (Id && Target && Link && Target->NetPose.Snapshot.Id == Id)
        {
            if (Link->OwningActor == Target->GetController() && Target->GetNetConnection() == Link)
                AxisMask = Residual.Capture(Target->NetPose);
            else
                PeerId = Target->DisplayHistory.Issue(*Target, Link, Id);
        }
    }
    bool Present = PeerId != 0 || AxisMask != 0;
    Ar.SerializeBits(&Present, 1);
    if (Present)
    {
        Ar << PeerId;
        if (PeerId) Ar << Fit << Shed;
        else
        {
            // Zero is reserved for an owner correction. Peer references keep their original wire layout.
            Ar << Residual.Time;
            Ar.SerializeBits(&AxisMask, 6);
            for (int32 I = 0; I < UE_ARRAY_COUNT(Residual.Axes); ++I)
                if (AxisMask & (1u << I)) Ar << Residual.Axes[I];
        }
    }
    if (Ar.IsLoading())
    {
        Id = PeerId;
        if (!PeerId) { Fit = 0; Shed = 0; }
        OwnerRoot = Residual;
    }
    Success = !Ar.IsError();
    return true;
}

bool FRangeDuelPeerViews::NetSerialize(FArchive& Ar, UPackageMap*, bool& Success)
{
    if (Ar.IsLoading()) Count = 0;
    else if (Count > MaxPeers) { Ar.SetError(); Success = false; return false; }
    Ar.SerializeBits(&Count, 2);
    for (int32 I = 0; I < Count; ++I)
    {
        auto& P = Peers[I];
        Ar << P.PlayerId << P.Time << P.First << P.Last;
    }
    Success = !Ar.IsError();
    return true;
}

bool FRangeDuelPeerViews::operator==(const FRangeDuelPeerViews& Other) const
{
    if (Count != Other.Count) return false;
    for (int32 I = 0; I < Count; ++I)
    {
        const auto& A = Peers[I];
        const auto& B = Other.Peers[I];
        if (A.PlayerId != B.PlayerId || A.Time != B.Time || A.First != B.First || A.Last != B.Last) return false;
    }
    return true;
}

bool FRangeDuelDisplayHistory::CurrentLayout(const ARangeDuelWalker& Target) const
{
    return Rig.IsValid() && Target.ReadyForCombat() && !Target.GetDamageModel().IsMechDestroyed() &&
        Rig.Get() == Target.GetChassisMesh()->GetSkinnedAsset() && Target.InstalledFit == Fit && Target.DisplayShed() == Shed;
}

void FRangeDuelDisplayHistory::Advance(ARangeDuelWalker& Target, double Now)
{
    if (!Target.ReadyForCombat() || !Target.GetChassisMesh()->GetSkinnedAsset() || Target.GetDamageModel().IsMechDestroyed())
    {
        Endpoints.Reset();
        Recipients.Reset();
        Target.NetPose.Snapshot = {};
        PoseTime = -1.;
        return;
    }
    const FVector Position = Target.GetActorLocation();
    if (!CurrentLayout(Target) || Now <= PoseTime || FVector::DistSquared(Position, PreviousLocation) > FMath::Square(2000.))
    {
        Endpoints.Reset();
        Recipients.Reset();
        Fit = Target.InstalledFit;
        Shed = Target.DisplayShed();
        Rig = Target.GetChassisMesh()->GetSkinnedAsset();
    }
    PoseTime = Now;
    PreviousLocation = Position;
    for (auto It = Recipients.CreateIterator(); It; ++It)
        if (!It.Key().IsValid() || !It.Value().Pilot.IsValid() || It.Value().Pilot->GetNetConnection() != It.Key().Get())
            It.RemoveCurrent();
    auto& Stamp = Target.NetPose.Snapshot;
    Stamp.Id = NewToken();
    Stamp.Source = &Target;
    Stamp.Fit = Target.DisplayFitKey;
    Stamp.Shed = Shed;
}

uint64 FRangeDuelDisplayHistory::Issue(ARangeDuelWalker& Target, UNetConnection* Link, uint64 Id)
{
    if (!Link || Target.NetPose.Snapshot.Id != Id || !CurrentLayout(Target)) return 0;
    const auto* Controller = Cast<APlayerController>(Link->OwningActor);
    auto* Recipient = Controller ? Cast<ARangeDuelWalker>(Controller->GetPawn()) : nullptr;
    if (!Recipient || Recipient == &Target || Recipient->GetNetConnection() != Link) return 0;
    auto& Ring = Recipients.FindOrAdd(Link);
    if (Ring.Pilot.Get() != Recipient)
    {
        Ring.Issued.Reset();
        Ring.Pilot = Recipient;
    }
    auto& Issued = Ring.Issued;
    if (!Issued.IsEmpty() && Issued.Last().Snapshot == Id) return Issued.Last().Token;
    const auto Prune = [this](auto& Entries)
    {
        while (!Entries.IsEmpty() && (Entries[0].Time < PoseTime - FRangeDuelHistory::MaxRewind || Entries.Num() >= 16))
            Entries.RemoveAt(0, 1, EAllowShrinking::No);
    };
    if (Endpoints.IsEmpty() || Endpoints.Last().Id != Id)
    {
        const auto& P = Target.NetPose;
        const auto* Mesh = Target.GetChassisMesh();
        if (P.Joints.IsEmpty() || P.Joints.Num() != Mesh->BoneSpaceTransforms.Num()) return 0;
        Prune(Endpoints);
        auto& E = Endpoints.AddDefaulted_GetRef();
        E.Id = Id;
        E.Time = PoseTime;
        E.Position = WirePosition(P.Position);
        E.Rotation = WireRotation(P.Rotation);
        E.Tilt = WireRotation(P.FootTilt);
        E.TorsoYaw = P.TorsoYaw;
        E.Joints.Reserve(P.Joints.Num());
        for (int32 J = 0; J < P.Joints.Num(); ++J)
            E.Joints.Emplace(WireRotation(P.Joints[J].Rotation), WirePosition(P.Joints[J].Position),
                Mesh->BoneSpaceTransforms[J].GetScale3D());
    }
    Prune(Issued);
    const uint64 Token = NewToken();
    Issued.Add({Id, Token, PoseTime});
    return Token;
}

bool FRangeDuelDisplayHistory::Reconstruct(const ARangeDuelWalker& Target, const ARangeDuelWalker& Recipient,
    uint64 First, uint64 Last, double View, double Now, double Window, FRangeDuelDisplayFrame& Out) const
{
    const auto* Ring = Recipients.Find(Recipient.GetNetConnection());
    if (!First || !Last || !Ring || Ring->Pilot.Get() != &Recipient || !CurrentLayout(Target)) return false;
    const auto& Issued = Ring->Issued;
    const int32 Index = Issued.IndexOfByPredicate([First](const auto& E) { return E.Token == First; });
    // Adjacent sends on this connection only. Loss of an intermediate snapshot falls back.
    if (Index == INDEX_NONE || !Issued.IsValidIndex(Index + 1) || Issued[Index + 1].Token != Last) return false;
    const auto FindEndpoint = [this](uint64 Id) { return Endpoints.FindByPredicate([Id](const auto& E){return E.Id == Id;}); };
    const auto* FirstEndpoint = FindEndpoint(Issued[Index].Snapshot);
    const auto* LastEndpoint = FindEndpoint(Issued[Index + 1].Snapshot);
    if (!FirstEndpoint || !LastEndpoint) return false;
    const auto& A = *FirstEndpoint;
    const auto& B = *LastEndpoint;
    constexpr double MaxSpan = .075; // Two 30 Hz updates and scheduling slack.
    const double Budget = FMath::Min(Window, FRangeDuelHistory::MaxRewind);
    const float Start = float(A.Time), End = float(B.Time), At = float(View);
    if (A.Time < Now - Budget || B.Time > Now || B.Time - A.Time > MaxSpan ||
        End <= Start || At < Start || At > End || View < Now - Budget || View > Now) return false;
    const auto* Mesh = Target.GetChassisMesh();
    const auto& Skeleton = Rig->GetRefSkeleton();
    if (A.Joints.Num() != B.Joints.Num() || A.Joints.Num() != Skeleton.GetNum() ||
        !A.Joints.IsValidIndex(Mesh->GetBoneIndex(Target.ReplayReferenceJoint()))) return false;
    const float T = (At - Start) / (End - Start);
    const FTransform Actor(FQuat::Slerp(A.Rotation, B.Rotation, T).Rotator(), FMath::Lerp(A.Position, B.Position, T));
    const FTransform Feet(FQuat::Slerp(A.Tilt, B.Tilt, T).Rotator(), Mesh->GetAttachParent()->GetRelativeLocation());
    const FTransform FeetWorld = Feet * Actor;
    const FTransform MeshWorld = Mesh->GetRelativeTransform() * FeetWorld;
    Out.Time = View;
    Out.Pose.Rig = Rig;
    Out.Pose.ArmorHeading = FeetWorld.GetRotation() * FRotator(0., FMath::Lerp(A.TorsoYaw, B.TorsoYaw, T), 0.).Quaternion();
    auto& Joints = Out.Pose.Joints;
    Joints.SetNum(A.Joints.Num());
    Out.Drawn.SetNumUninitialized(Joints.Num());
    for (int32 J = 0; J < Joints.Num(); ++J)
    {
        const auto& FirstJoint = A.Joints[J];
        const auto& LastJoint = B.Joints[J];
        Joints[J] = FTransform(FQuat::Slerp(FirstJoint.GetRotation(), LastJoint.GetRotation(), T),
            FMath::Lerp(FirstJoint.GetTranslation(), LastJoint.GetTranslation(), T), FirstJoint.GetScale3D());
        const int32 Parent = Skeleton.GetParentIndex(J);
        if (Parent != INDEX_NONE) Joints[J] *= Joints[Parent];
        Out.Drawn[J] = Mesh->IsBoneDrawn(J);
    }
    for (auto& J : Joints) J *= MeshWorld;
    Out.Pose.Mounts.Reset();
    for (int32 I = 0; I < int32(TimberWolf::Hardpoints.size()); ++I)
    {
        auto& Mount = Out.Pose.Mounts.AddDefaulted_GetRef();
        auto* Model = Target.GetFittedModel(I);
        if (!Model || Target.IsSectionShed(Target.GetArsenal().GetLoadout().RegionForMount(I))) continue;
        const FName Bone = Mesh->GetMountPoseBone(Model->GetAttachSocketName());
        const int32 J = Mesh->GetBoneIndex(Bone);
        if (!Joints.IsValidIndex(J)) return false;
        Mount.Mesh = Model->GetStaticMesh();
        const auto Local = Model->GetComponentTransform().GetRelativeTransform(Mesh->GetSocketTransform(Bone));
        Mount.World = Local * Joints[J];
    }
    return true;
}

FRangeDuelShotPose::FRangeDuelShotPose(const ARangeDuelWalker* Shooter, bool Instant)
{
    if (!Instant || !Shooter || !Shooter->FreshShotView) return;
    if (!Shooter->TriedShotView)
    {
        Shooter->TriedShotView = true;
        const auto& Input = Shooter->LastInput;
        for (TActorIterator<ARangeDuelWalker> It(Shooter->GetWorld()); It; ++It)
        {
            auto* Other = *It;
            const auto* State = Other->GetPlayerState();
            if (Other == Shooter || !State) continue;
            for (int32 I = 0; I < Input.Views.Count; ++I)
            {
                const auto& Sample = Input.Views.Peers[I];
                if (!Sample.First || Sample.PlayerId != State->GetPlayerId()) continue;
                if (Sample.Time == Input.ViewTime && double(Sample.Time) != Shooter->LastView) continue;
                auto& Shot = Shooter->ShotViews[I];
                if (Other->DisplayHistory.Reconstruct(*Other, *Shooter, Sample.First, Sample.Last, Sample.Time,
                    Shooter->LastInputTime, Shooter->ShotWindow, Shot.Frame))
                {
                    Shot.Target = Other;
                    Shot.Frame.TraceTime = Shooter->LastView;
                }
            }
        }
    }
    Reference = Shooter->Opponent();
    for (const auto& Shot : Shooter->ShotViews)
        if (auto* Other = Shot.Target.Get(); Other && Other->DisplayHistory.CurrentLayout(*Other))
        {
            Active.Add({Other, Other->ActiveShotView});
            Other->ActiveShotView = &Shot.Frame;
        }
}
FName ARangeDuelWalker::ReplayReferenceJoint() const
{
    return MuzzleSockets.IsEmpty() ? NAME_None : ChassisMesh->GetMountPoseBone(MuzzleSockets[0]);
}
void FRangeDuelShotPose::RecordContact(FRangeContact& Hit) const
{
    const auto* Target = Hit.Walker ? Cast<ARangeDuelWalker>(Hit.Walker) : Reference;
    if (!Target || !Active.ContainsByPredicate([Target](const auto& E){ return E.Target == Target; })) return;
    const auto* Mesh = Target->GetChassisMesh();
    const auto& Pose = Target->ActiveShotView->Pose;
    const int32 ReferenceIndex = Mesh->GetBoneIndex(Target->ReplayReferenceJoint());
    if (!Pose.Joints.IsValidIndex(ReferenceIndex)) return;
    auto& Record = Hit.Displayed.Emplace();
    Record.ReferenceJoint = Pose.Joints[ReferenceIndex].GetLocation();
    if (Hit.Walker != Target) return;
    Hit.DuelTime = Target->ActiveShotView->Time;
    const int32 Bone = Mesh->GetBoneIndex(Hit.Bone);
    const FTransform* Anchor = Pose.Joints.IsValidIndex(Bone) ? &Pose.Joints[Bone] : nullptr;
    for (int32 I = 0; Hit.Surface && I < Pose.Mounts.Num(); ++I)
        if (Target->GetFittedModel(I) == Hit.Surface && Pose.Mounts[I].Mesh.IsValid())
        {
            Record.Module = int8(I);
            Anchor = &Pose.Mounts[I].World;
            break;
        }
    if (!Anchor) return;
    Record.HasAnchor = true;
    Record.LocalPoint = Anchor->InverseTransformPosition(Hit.Point);
    Record.LocalNormal = Anchor->InverseTransformVectorNoScale(Hit.Normal);
}
FRangeDuelShotPose::~FRangeDuelShotPose()
{
    for (const auto& Entry : Active) Entry.Target->ActiveShotView = Entry.Previous;
}
