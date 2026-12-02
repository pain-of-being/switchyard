// October 2017 Libs/Items/Modules/Engines.xml. EngineStats weights include the cockpit/gyro and the
// credit for required heat sinks carried outside a sub-250 engine. The chassis reserves those sinks below.
#pragma once

#include "ChassisModel.h"
#include <array>
#include <algorithm>

namespace Armory
{
using MechChassis::EEngineType;
struct FEngine
{
    EEngineType Type;
    int Rating;
    constexpr int IntegralSinks() const { return std::min(10, Rating / 25); }
    constexpr bool operator==(FEngine Other) const { return Type == Other.Type && Rating == Other.Rating; }
    constexpr bool operator!=(FEngine Other) const { return !(*this == Other); }
};

// The imported UrbanMechs use the 1.4.343.0 XL entries below 100. Keep the original 100–400 masses.
inline constexpr int FirstXLRating = 60;
inline constexpr std::array<double, 69> XLEngineTons = {{
    -3, -3, -3, -2, -1.5, -1.5, -1.5, -1.5,
    0.5, 1, 1, 1, 1, 2, 2.5, 2.5, 2.5, 2.5, 4, 4,
    4, 4, 4, 5.5, 5.5, 6, 6, 6, 7.5, 8.5, 8.5, 9,
    9, 10, 10.5, 10.5, 11, 11, 12.5, 12.5, 13, 13, 13.5, 14,
    14, 14.5, 15, 15, 15.5, 17, 17.5, 18, 18.5, 19, 19.5, 20,
    20.5, 21.5, 22, 23, 23.5, 24.5, 25.5, 26.5, 27.5, 29, 30, 31.5,
    33.5
}};
inline constexpr std::array<double, 69> StandardEngineTons = {{
    -2.5, -2, -2, -1, -.5, -.5, 0, 0,
    1, 2.5, 2.5, 3, 3, 4, 4.5, 4.5, 5, 5, 6.5, 6.5,
    7, 7, 7, 9, 9, 9.5, 9.5, 10, 11.5, 12.5, 13, 13.5,
    14, 15, 15.5, 16, 16.5, 17, 18.5, 19, 19.5, 20, 20.5, 21.5,
    22, 22.5, 23.5, 24, 25, 26.5, 27.5, 28.5, 29.5, 30.5, 31.5, 32.5,
    34, 35.5, 36.5, 38.5, 40, 41.5, 43.5, 45.5, 48, 50.5, 53, 56, 59.5
}};
constexpr const char* EngineId(EEngineType Type)
{
    switch (Type)
    {
        case EEngineType::Standard: return "STD";
        case EEngineType::ClanXL: return "CXL";
        case EEngineType::XLR: return "XLR";
    }
    return "";
}

constexpr int EngineSideSlots(EEngineType Type) { return Type == EEngineType::ClanXL ? 2 : 0; }

constexpr bool IsCatalogEngine(FEngine Engine)
{
    return *EngineId(Engine.Type) && Engine.Rating >= FirstXLRating && Engine.Rating <= 400 && Engine.Rating % 5 == 0;
}

constexpr double EngineAssemblyTons(FEngine Engine)
{
    if (!IsCatalogEngine(Engine)) return 0.;
    const auto Index = (Engine.Rating - FirstXLRating) / 5;
    const double Net = Engine.Type == EEngineType::Standard ? StandardEngineTons[Index] :
        Engine.Type == EEngineType::ClanXL && Engine.Rating == 100 ? -.5 : XLEngineTons[Index];
    return Net + (10 - Engine.IntegralSinks());
}

constexpr auto EnginesOfType(EEngineType Type)
{
    std::array<FEngine, XLEngineTons.size()> Engines{};
    for (std::size_t I = 0; I < Engines.size(); ++I)
        Engines[I] = {Type, FirstXLRating + 5 * static_cast<int>(I)};
    return Engines;
}

constexpr auto InnerSphereEngines() { return EnginesOfType(EEngineType::XLR); }
}
