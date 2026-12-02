#pragma once
#include "CoreMinimal.h"

class ARangeDuelWalker;
class ARangeWalker;
struct FRangeContact;
struct FRangeMissile;

// Duel journal: each missile's launch and arrival, keyed by pilot, accepted command, mount and tube.
namespace RangeDuelTrace
{
// Also saves the target's reference joint at the launch view into Shot, so it can be reported after a long flight.
void MissileLaunch(const ARangeDuelWalker& Shooter, FRangeMissile& Shot, const ARangeWalker* AimTarget);
void MissileArrival(const ARangeDuelWalker& Shooter, const FRangeMissile& Shot, const FRangeContact& Impact);
}
