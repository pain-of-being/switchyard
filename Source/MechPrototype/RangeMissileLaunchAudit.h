#pragma once
#include "CoreMinimal.h"

class ARangeWalker;

namespace RangeMissileLaunchAudit
{
struct FDeparture
{
    int32 Hardpoint;
    int32 Tube;
    FVector Start;
};

// The optional roster fixture samples departures even when a missile has already hit.
inline const ARangeWalker* ObservedPilot = nullptr;
inline TArray<FDeparture> Departures;

inline void Begin(const ARangeWalker* Pilot)
{
    Departures.Reset();
    ObservedPilot = Pilot;
}
}
