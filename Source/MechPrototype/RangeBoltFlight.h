#pragma once

#include "RangeGameMode.h"
#include "WeaponDefinitions.h"

namespace RangeBoltFlight
{
constexpr double GravityCmPerSecondSquared = 980.;

// Sample equal-area rings in the authored cone. Clients and authority reconstruct the same swarm.
inline FVector PelletAxis(const Armory::FProjectile& Round, const FVector& Axis, int32 Pellet)
{
    if (Round.Pellets <= 1) return Axis;
    const double Radius = FMath::Tan(FMath::DegreesToRadians(Round.SpreadDegrees)) *
        FMath::Sqrt((Pellet + .5) / Round.Pellets);
    const double Angle = Pellet * 2.399963229728653;
    return Axis.Rotation().Quaternion().RotateVector(
        FVector(1., Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle)).GetSafeNormal());
}

// Travel is muzzle speed times elapsed flight time, in cm. Keeping the launch axis and that clock
// lets the host, a predicting pilot and a viewer extrapolate the same path from a snapshot.
inline FVector Offset(const Armory::FProjectile& Round, const FVector& Axis, double Travel)
{
    FVector Result = Axis * Travel;
    if (Round.bFalls)
    {
        const double Time = Travel / (Round.MetersPerSecond * 100.);
        Result.Z -= .5 * GravityCmPerSecondSquared * Time * Time;
    }
    return Result;
}

inline FVector DirectionAt(const Armory::FProjectile& Round, const FVector& Axis, double Travel)
{
    if (!Round.bFalls) return Axis;
    const double Speed = Round.MetersPerSecond * 100.;
    return (Axis - FVector::UpVector * (GravityCmPerSecondSquared * Travel / (Speed * Speed))).GetSafeNormal();
}

// Sweep curved rounds in short chords, including during network catch-up. At 30 Hz each chord
// differs from the parabola by at most 0.14 cm. Straight rounds keep their original single trace.
template<typename FTrace>
FRangeContact Sweep(const Armory::FProjectile& Round, const FVector& Origin, const FVector& Axis,
    double From, double Until, double& Reached, FTrace&& Trace)
{
    const double MaxStep = Round.bFalls ? Round.MetersPerSecond * 100. / 30. : Until - From;
    FVector Start = Origin + Offset(Round, Axis, From);
    FRangeContact Hit;
    Hit.Point = Start;
    Reached = From;
    while (Reached < Until && MaxStep > 0.)
    {
        const double Next = FMath::Min(Until, Reached + MaxStep);
        const FVector End = Origin + Offset(Round, Axis, Next);
        Hit = Trace(Start, End, Reached, Next);
        if (Hit.HasSurface())
        {
            const double Length = FVector::Distance(Start, End);
            const double Fraction = Length > UE_SMALL_NUMBER ? FMath::Clamp(FVector::Distance(Start, Hit.Point) / Length, 0., 1.) : 0.;
            Reached = FMath::Lerp(Reached, Next, Fraction);
            break;
        }
        Reached = Next;
        Start = End;
    }
    return Hit;
}
}
