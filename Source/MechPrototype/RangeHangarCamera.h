#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

namespace RangeHangarCamera
{
struct FPoint
{
    double X = 0., Y = 0., Z = 0.;
};

struct FFrame
{
    FPoint Location, Forward, Right, Up;
    double CenterX, CenterY;
    double HorizontalFovDegrees, VerticalFovDegrees, Distance;
};

namespace Detail
{
struct FFrustumAxis
{
    double Slope;
    double MaxLower = -std::numeric_limits<double>::infinity();
    double MinUpper = std::numeric_limits<double>::infinity();

    void Include(double Coordinate, double Depth)
    {
        MaxLower = std::max(MaxLower, Coordinate - Slope * Depth);
        MinUpper = std::min(MinUpper, Coordinate + Slope * Depth);
    }

    // At camera depth D the legal lateral interval is [MaxLower + Slope*D, MinUpper - Slope*D].
    double ClosestCameraDepth() const { return (MinUpper - MaxLower) / (2. * Slope); }
    double Center() const { return (MinUpper + MaxLower) * .5; }
};
}

// Fit the perspective frustum itself against every posed hull and weapon corner. The lens
// stays fixed vertically. The frontmost admissible camera position sets the dolly distance.
template<class Points>
FFrame Frame(const Points& Corners, bool bHome, double AzimuthDegrees, double Aspect)
{
    constexpr double ToRadians = 3.14159265358979323846 / 180.;
    constexpr double VerticalFov = 43.;
    constexpr double Pitch = 2.3 * ToRadians;
    Aspect = std::max(Aspect, .001);
    const double CosYaw = std::cos(AzimuthDegrees * ToRadians), SinYaw = std::sin(AzimuthDegrees * ToRadians);
    const double CosPitch = std::cos(Pitch), SinPitch = std::sin(Pitch);
    const FPoint Forward{-CosYaw * CosPitch, -SinYaw * CosPitch, -SinPitch};
    const FPoint Right{SinYaw, -CosYaw, 0.};
    const FPoint Up{-CosYaw * SinPitch, -SinYaw * SinPitch, CosPitch};
    const double CenterX = bHome ? .5 : std::clamp(.77 + .07 * (Aspect - 16./9.), .715, .81);
    const double Top = bHome ? .16 : .075, Bottom = .905;
    const double VerticalTangent = std::tan(VerticalFov * .5 * ToRadians);
    const double HorizontalTangent = Aspect * VerticalTangent;
    const double RightMargin = bHome ? .035 : .025;
    Detail::FFrustumAxis Width{2. * (1. - RightMargin - CenterX) * HorizontalTangent};
    Detail::FFrustumAxis Height{(Bottom - Top) * VerticalTangent};
    double Near = std::numeric_limits<double>::infinity(), Far = -Near;
    auto Include = [&](double X, double Y, double Z)
    {
        const double Depth = X * Forward.X + Y * Forward.Y + Z * Forward.Z;
        Near = std::min(Near, Depth);
        Far = std::max(Far, Depth);
        Width.Include(X * Right.X + Y * Right.Y, Depth);
        Height.Include(X * Up.X + Y * Up.Y + Z * Up.Z, Depth);
    };
    for (const auto& P : Corners) Include(P.X, P.Y, P.Z);
    if (Near > Far)
    {
        Include(-150., -220., 0.);
        Include(150., 220., 820.);
    }
    // Retain near-plane clearance even for extremely deep objects or a degenerate point.
    const double CameraDepth = std::min({Width.ClosestCameraDepth(), Height.ClosestCameraDepth(), Near - 20.});
    const double Lateral = Width.Center(), Elevation = Height.Center();
    const FPoint Location{
        Forward.X * CameraDepth + Right.X * Lateral + Up.X * Elevation,
        Forward.Y * CameraDepth + Right.Y * Lateral + Up.Y * Elevation,
        Forward.Z * CameraDepth + Up.Z * Elevation
    };
    return {Location, Forward, Right, Up, CenterX, (Top + Bottom) * .5,
        2. * std::atan(HorizontalTangent) / ToRadians, VerticalFov, (Near + Far) * .5 - CameraDepth};
}
}
