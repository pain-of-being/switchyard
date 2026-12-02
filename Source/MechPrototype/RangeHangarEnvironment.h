#pragma once

#include "Math/MathFwd.h"

class AActor;

namespace RangeHangarEnvironment
{
    // The stage's origin is the service deck under the mech. All components belong to this actor.
    void Build(AActor& Stage);
    // Bounds and camera are expressed relative to the original, unscaled service deck.
    void SetClearance(AActor& Stage, const FBox& Bounds, const FVector& CameraLocation);
}
