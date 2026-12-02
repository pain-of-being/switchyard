#pragma once

// The centralized critic's input, shared by the native MAPPO trainer and the C ABI gym so both build it the same way.
//
// For each pilot: its own 99-float observation followed by 16 training-only globals that every pilot on its side shares for
// the same pre-action snapshot (115 floats, kCriticInputDim in MechNeuralPilot.h). The public scoreboard supplies survivor
// fractions and match time. Team radio supplies reported hull and heat. Former enemy telemetry and damage slots stay zero
// to preserve the shape and placement of inputs used by existing checkpoints.

#include "CanyonTacticalGym.h"

#include <algorithm>
#include <array>

namespace CanyonCriticInput
{
inline constexpr int kGlobalDim = 16;
inline constexpr int kInputDim = CanyonAI2017::kObsDim + kGlobalDim; // 115

using FTeamGlobals = std::array<float, kGlobalDim>;
using FCriticGlobals = std::array<FTeamGlobals, 2>;

// The 16 globals for each side (index = team) at the simulator's current state.
inline FCriticGlobals CriticGlobals(const CanyonAI2017::FCanyonArenaSim& Sim)
{
    std::array<int, 2> Alive{};
    std::array<double, 2> Hull{}, Heat{};
    for (const auto& M : Sim.GetMechs())
    {
        if (M.Alive())
        {
            ++Alive[M.Team];
            if (!Sim.CommsOn(M.Team) || !M.ReactorOnline()) continue;
            Hull[M.Team] += M.Damage.GetStructureFraction(MechChassis::ERegion::Hull);
            Heat[M.Team] += M.Arsenal.Heat / std::max(1., M.HeatSinks().Capacity);
        }
    }
    FCriticGlobals Globals{};
    const double Size = std::max(1, Sim.GetTeamSize());
    for (int Team = 0; Team < 2; ++Team)
    {
        const int Enemy = 1 - Team;
        Globals[Team] = {static_cast<float>(Alive[Team] / Size), static_cast<float>(Alive[Enemy] / Size),
                         static_cast<float>(Hull[Team] / Size), 0.f,
                         static_cast<float>(Heat[Team] / Size), 0.f,
                         0.f,
                         static_cast<float>(Sim.GetTime() / 180.0)};
    }
    return Globals;
}

// Out = own observation (kObsDim floats) followed by its side's globals.
inline void BuildCentralizedCriticInput(const FTeamGlobals& Globals, const float* OwnObs, float* Out)
{
    std::copy_n(OwnObs, CanyonAI2017::kObsDim, Out);
    std::copy(Globals.begin(), Globals.end(), Out + CanyonAI2017::kObsDim);
}
} // namespace CanyonCriticInput
