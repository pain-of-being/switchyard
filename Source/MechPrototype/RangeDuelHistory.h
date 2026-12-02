#pragma once
#include "RangeSurfaceMotion.h"

class ARangeWalker;
struct FTimberWolfSurfaceHit;

// Server-world seconds. Each frame is captured after all movement and before weapons.
class FRangeDuelHistory
{
public:
    static constexpr double MaxRewind = .150;
    static bool TracePoses(const ARangeWalker& Walker, const FVector& Start, const FVector& End,
        const FRangeSurfacePose& StartPose, const FRangeSurfacePose& EndPose, const TArray<uint8>& Drawn,
        FTimberWolfSurfaceHit& Hit);
    void Capture(const ARangeWalker& Walker, double Time);
    bool GetAnchor(const ARangeWalker& Walker, FName Bone, int32 Module, double Time, FTransform& Out) const;
    bool Trace(const ARangeWalker& Walker, const FVector& Start, const FVector& End,
        double From, double To, FTimberWolfSurfaceHit& Hit) const;
private:
    struct FFrame
    {
        double Time = 0.;
        FRangeSurfacePose Pose;
        TArray<uint8> Drawn;
    };
    TArray<FFrame> Frames;
    bool Bracket(double Time, int32& Low, int32& High, float& Alpha) const;
    bool Sample(double Time, FFrame& Out) const;
};
