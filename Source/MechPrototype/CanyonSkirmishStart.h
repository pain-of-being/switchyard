#pragma once

#include <cstdint>

namespace CanyonAI2017
{
// Rotate smaller teams through the three authored lance drops, matching both sides.
inline constexpr int SkirmishLanceForSeat(int TeamSize, int Seat, uint64_t Seed)
{
    const int FirstLance = (TeamSize == 2 || TeamSize == 8) ? static_cast<int>(Seed % 3) : 0;
    return (FirstLance + Seat / 4) % 3;
}
}
