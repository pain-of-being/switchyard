#pragma once

#include "CoreMinimal.h"

class USkinnedAsset;
class UStaticMesh;

struct FRangeSurfacePose
{
    struct FMount
    {
        TWeakObjectPtr<UStaticMesh> Mesh;
        FTransform World;
    };
    uint64 Frame = MAX_uint64;
    FQuat ArmorHeading = FQuat::Identity;
    TWeakObjectPtr<USkinnedAsset> Rig;
    TArray<FTransform> Joints;
    TArray<FMount> Mounts;
};

namespace RangeSurfaceMotion
{
struct FHit
{
    double Time = 0.;
    FTransform Frame;
};

// The ray moves linearly in world space. A rigid plate moves between two joint transforms.
// In the translating joint's own space this is an exact segment. When the joint rotates,
// bound its curved relative path first, then trace short chords through the original triangles.
template<class FTrace>
bool Trace(const FVector& Start, const FVector& End, const FTransform& From, const FTransform& To,
    FVector2D FrameRange, double Limit, double Radius, FTrace&& TraceLocal, FHit& Out)
{
    const auto FrameAt = [&](double T)
    {
        FTransform Frame;
        Frame.Blend(From, To, FMath::Lerp(FrameRange.X, FrameRange.Y, T));
        return Frame;
    };
    const FTransform Initial = FrameAt(0.), Last = FrameAt(1.);
    Radius *= FMath::Max(Initial.GetScale3D().GetAbsMax(), Last.GetScale3D().GetAbsMax());
    const FVector A = Start - Initial.GetTranslation(), Delta = (End - Last.GetTranslation()) - A;
    double First = 0., Final = FMath::Min(1., Limit);
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        if (FMath::Abs(Delta[Axis]) < UE_DOUBLE_SMALL_NUMBER)
        {
            if (FMath::Abs(A[Axis]) > Radius) return false;
            continue;
        }
        double Near = (-Radius - A[Axis]) / Delta[Axis], Far = (Radius - A[Axis]) / Delta[Axis];
        if (Far < Near) Swap(Near, Far);
        First = FMath::Max(First, Near);
        Final = FMath::Min(Final, Far);
        if (First > Final) return false;
    }
    const double Angle = Initial.GetRotation().AngularDistance(Last.GetRotation()) * (Final - First);
    const double Travel = Delta.Size() * (Final - First);
    // Keep midpoint error below roughly 0.02 cm at the maximum local radius and relative speed.
    const int32 Parts = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(Angle * (2. * Travel + Radius * Angle) / .16)));
    double T0 = First;
    FVector L0 = FrameAt(T0).InverseTransformPosition(FMath::Lerp(Start, End, T0));
    for (int32 I = 1; I <= Parts; ++I)
    {
        const double T1 = FMath::Lerp(First, Final, double(I) / Parts);
        const FVector L1 = FrameAt(T1).InverseTransformPosition(FMath::Lerp(Start, End, T1));
        double Fraction = 0.;
        if (TraceLocal(L0, L1, Fraction))
        {
            Out.Time = FMath::Lerp(T0, T1, Fraction);
            Out.Frame = FrameAt(Out.Time);
            return true;
        }
        T0 = T1;
        L0 = L1;
    }
    return false;
}
}
