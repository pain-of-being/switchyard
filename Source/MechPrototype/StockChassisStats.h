#pragma once
#include <array>
#include "MechEngineType.h"

namespace StockChassis
{
// Body arrays follow MechChassis::AllRegions. Deceleration's mid and high rates are per ton in the MDF.
struct FStats
{
    const char* Variant;
    int Tons, EngineRating, MinEngine, MaxEngine, MaxJets;
    double SpeedFactor, ReverseFraction;
    std::array<double, 3> Acceleration, Braking, Turning;
    std::array<double, 4> Yaw, Pitch;
    std::array<int, 8> Front, Rear, Structure, SingleSinks;
    std::array<int, 8> EquippedOmniPods{}; // Client item IDs for the imported pod set, in body-region order.
    MechChassis::EEngineType EngineType = MechChassis::EEngineType::XLR;
    std::array<const char*, 8> EquippedOmniPodSets{};
};
}
