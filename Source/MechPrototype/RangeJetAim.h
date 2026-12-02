#pragma once

#include "CoreMinimal.h"
#include "Math/RandomStream.h"

// The October MDFs supply chassis spread scalars. Reticle scale and timing are Switchyard tuning.
struct FRangeJetAim
{
    FVector2D Offset = FVector2D::ZeroVector;
    uint32 Ascent = 0;

    void Advance(double Time, double Seconds, bool PoweredAscent, bool Victor)
    {
        if (!PoweredAscent)
        {
            Offset = FVector2D::ZeroVector;
            EndTime = -1.;
            return;
        }

        if (EndTime < 0. || Time < StartTime)
        {
            ++Ascent;
            EndTime = Time - Seconds;
            To = PickPoint();
        }
        while (Time >= EndTime)
        {
            From = To;
            To = PickPoint();
            StartTime = EndTime;
            EndTime += Random.FRandRange(.140f, .245f);
        }
        const double Alpha = FMath::SmoothStep(0., 1., (Time - StartTime) / (EndTime - StartTime));
        constexpr double ReticleScale = .25;
        const double ChassisSpread = Victor ? 3.3125 : 2.625;
        const double MaxSlope = FMath::Tan(FMath::DegreesToRadians(ChassisSpread * ReticleScale));
        Offset = FMath::Lerp(From, To, Alpha) * MaxSlope;
    }

    static FVector Direction(const FVector& Axis, const FVector2D& Deflection)
    {
        if (Deflection.IsZero()) return Axis;
        return Axis.Rotation().Quaternion().RotateVector(FVector(1., Deflection.X, Deflection.Y).GetSafeNormal());
    }

private:
    FVector2D PickPoint()
    {
        const double Angle = Random.FRand() * UE_TWO_PI;
        const double Radius = FMath::Sqrt(static_cast<double>(Random.FRand()));
        return FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
    }

    FRandomStream Random{20171019};
    FVector2D From = FVector2D::ZeroVector, To = FVector2D::ZeroVector;
    double StartTime = 0., EndTime = -1.;
};
