#include "MechLoadout.h"

#ifndef SWITCHYARD_STANDALONE_ROSTER
namespace Armory
{
#define ROSTER_STORAGE constexpr
#include "RosterFactoryData.inl"
#undef ROSTER_STORAGE
}
#endif
