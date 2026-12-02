#pragma once

#include "CoreMinimal.h"
#include "RangeSurfaceMotion.h"
#include "RangeDuelDisplay.generated.h"

class ARangeDuelWalker;
class UNetConnection;
struct FRangeContact;
struct FRangeDuelPose;

// Only the owning pilot receives this part of a correction. Its time must match the enclosing pose.
struct FRangeDuelOwnerRoot
{
    static constexpr double PositionCellCm = .1;
    static constexpr double RotationCellDegrees = 360. / 65536.;
    float Time = -1.f;
    int16 Axes[6]{};
    uint8 Capture(const FRangeDuelPose& Pose);
    void Apply(FVector& Position, FRotator& Rotation) const;
};

// The serializer issues an opaque handle for this pawn and the receiving pilot's connection.
USTRUCT()
struct FRangeDuelSnapshot
{
    GENERATED_BODY()
    uint64 Id = 0;
    uint32 Fit = 0;
    uint8 Shed = 0;
    TWeakObjectPtr<ARangeDuelWalker> Source;
    FRangeDuelOwnerRoot OwnerRoot;
    bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& Success);
    bool operator==(const FRangeDuelSnapshot& Other) const { return Id == Other.Id; }
};

template<> struct TStructOpsTypeTraits<FRangeDuelSnapshot> : TStructOpsTypeTraitsBase2<FRangeDuelSnapshot>
{
    enum { WithNetSerializer = true, WithNetSharedSerialization = false, WithIdenticalViaEquality = true };
};

struct FRangeDuelPeerSample
{
    int32 PlayerId = INDEX_NONE;
    float Time = 0.f;
    uint64 First = 0, Last = 0;
};

// A four-seat match has at most three remote actors. The wire count is two bits.
USTRUCT()
struct FRangeDuelPeerViews
{
    GENERATED_BODY()
    static constexpr int32 MaxPeers = 3;
    FRangeDuelPeerSample Peers[MaxPeers];
    uint8 Count = 0;
    bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& Success);
    bool operator==(const FRangeDuelPeerViews& Other) const;
};

template<> struct TStructOpsTypeTraits<FRangeDuelPeerViews> : TStructOpsTypeTraitsBase2<FRangeDuelPeerViews>
{
    enum { WithNetSerializer = true, WithCopy = true, WithIdenticalViaEquality = true };
};

struct FRangeDuelDisplayFrame
{
    double Time = 0.;
    double TraceTime = 0.;
    FRangeSurfacePose Pose;
    TArray<uint8> Drawn;
};

class FRangeDuelDisplayHistory
{
public:
    void Advance(ARangeDuelWalker& Target, double Now);
    uint64 Issue(ARangeDuelWalker& Target, UNetConnection* Link, uint64 Id);
    bool Reconstruct(const ARangeDuelWalker& Target, const ARangeDuelWalker& Recipient,
        uint64 First, uint64 Last, double View, double Now, double Window, FRangeDuelDisplayFrame& Out) const;
    bool CurrentLayout(const ARangeDuelWalker& Target) const;
private:
    struct FEndpoint
    {
        uint64 Id = 0;
        double Time = 0.;
        FVector Position = FVector::ZeroVector;
        FQuat Rotation = FQuat::Identity, Tilt = FQuat::Identity;
        float TorsoYaw = 0.f;
        TArray<FTransform> Joints;
    };
    struct FDelivery { uint64 Snapshot, Token; double Time; };
    struct FRecipient
    {
        TWeakObjectPtr<ARangeDuelWalker> Pilot;
        TArray<FDelivery> Issued;
    };
    TArray<FEndpoint> Endpoints;
    TMap<TWeakObjectPtr<UNetConnection>, FRecipient> Recipients;
    TWeakObjectPtr<USkinnedAsset> Rig;
    TArray<uint8> Fit;
    uint8 Shed = 0;
    double PoseTime = -1.;
    FVector PreviousLocation = FVector::ZeroVector;
};

// Eye and muzzle queries share this frame only for the lifetime of one instant-fire mount.
class FRangeDuelShotPose
{
public:
    FRangeDuelShotPose(const ARangeDuelWalker* Shooter, bool Instant);
    ~FRangeDuelShotPose();
    FRangeDuelShotPose(const FRangeDuelShotPose&) = delete;
    FRangeDuelShotPose& operator=(const FRangeDuelShotPose&) = delete;
    void RecordContact(FRangeContact& Hit) const;
    bool IsActive() const { return !Active.IsEmpty(); }
private:
    struct FActive { ARangeDuelWalker* Target; const FRangeDuelDisplayFrame* Previous; };
    TArray<FActive, TInlineAllocator<FRangeDuelPeerViews::MaxPeers>> Active;
    const ARangeDuelWalker* Reference = nullptr;
};
