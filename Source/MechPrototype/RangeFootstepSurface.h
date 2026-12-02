#pragma once

#include "CoreMinimal.h"

class ARangeWalker;

namespace RangeFootsteps
{
    // The order is also the bank order in LoadFootfallSounds.
    enum class ESurface : uint8 { Dirt, Water, Sand, Rock };
    const TCHAR* Voice(ESurface Surface);
    ESurface AtSole(const ARangeWalker& Walker, const FVector& Sole, FName& Material);
}
