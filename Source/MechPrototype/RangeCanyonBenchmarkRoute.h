#pragma once

#include "CoreMinimal.h"

namespace RangeCanyonBenchmarkRoute
{
struct FPass
{
    const TCHAR* Name;
    FVector EyeStartMetres;
    FVector EyeEndMetres;
    FVector LookStartMetres;
    FVector LookEndMetres;

    FTransform CameraAt(double Alpha) const
    {
        const double T = FMath::Clamp(Alpha, 0.0, 1.0);
        const FVector Eye = FMath::Lerp(EyeStartMetres, EyeEndMetres, T);
        const FVector Look = FMath::Lerp(LookStartMetres, LookEndMetres, T);
        return FTransform((Look - Eye).Rotation(), Eye * 100.0);
    }
};

// October 2017 Canyon, in Unreal world axes. Each pair of look points frames a landmark as the eye moves.
inline const FPass Passes[] = {
    {TEXT("Western Bridge"), {395, -800, 36}, {334, -777, 26}, {277, -819, 43}, {307, -773, 25}},
    {TEXT("Kappa Lake"), {42, -1122, 12}, {137, -1091, 12}, {192, -1090, 21}, {228, -1088, 25}},
    {TEXT("Riverbank"), {-1105, -259, 12}, {-1144, -215, 9}, {-1115, -199, -1}, {-1148, -184, -1}},
    {TEXT("Dry Wash"), {-606, -668, 13}, {-657, -611, 15}, {-649, -618, 5}, {-704, -581, 13}},
    {TEXT("Oil Pit"), {971, 375, 44}, {1047, 422, 46}, {1027, 406, 21}, {1068, 435, 23}},
    {TEXT("Theta Overlook"), {-640, -900, 295}, {-425, -575, 200}, {73, -283, 51}, {105, -252, 62}}
};
}
