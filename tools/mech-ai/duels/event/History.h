#pragma once
#include "CanyonTacticalGym.h"
#include <array>
#include <stdexcept>
namespace BranchHistory
{
using namespace CanyonAI2017;
constexpr int Rows = 21;
constexpr int Features = 2 + kObsDim + 7;
struct Frame
{
    bool mask = false, actionMask = false;
    double s = 0.;
    std::array<float, kObsDim> obs{};
    FTacticalAction previous{0, 0, 0, 0, 0, 0, 0};
};
class Buffer
{
    static constexpr int Capacity = 61;
    std::array<Frame, Capacity> ring{};
    int total = 0;

  public:
    void Push(const FCanyonArenaSim &sim, int seat, const FTacticalAction *previous_issued)
    {
        Frame &f = ring[total % Capacity];
        f = Frame{};
        f.s = sim.GetTime();
        f.mask = true;
        if (total && std::abs(f.s - ring[(total - 1) % Capacity].s - 1. / 6.) > 1e-7)
            throw std::runtime_error("History must receive every predecision");
        sim.Observe(seat, f.obs.data());
        if (previous_issued)
        {
            f.previous = *previous_issued;
            f.actionMask = true;
        }
        ++total;
    }
    Frame Get(int j) const
    {
        if (j < 0 || j >= Rows)
            throw std::out_of_range("history index");
        const int index = total - 1 - 3 * (Rows - 1 - j);
        return index < 0 ? Frame{} : ring[index % Capacity];
    }
    static float Feature(const Frame &f, int k)
    {
        if (k == 0)
            return f.mask;
        if (k == 1)
            return f.actionMask;
        if (k >= 2 && k < 2 + kObsDim)
            return f.obs[k - 2];
        const auto &a = f.previous;
        switch (k - 2 - kObsDim)
        {
        case 0:
            return a.MoveForward;
        case 1:
            return a.MoveStrafe;
        case 2:
            return a.TorsoTwist;
        case 3:
            return a.JumpJet;
        case 4:
            return a.TargetChoice;
        case 5:
            return a.AimChoice;
        case 6:
            return a.FireChoice;
        default:
            throw std::out_of_range("history feature");
        }
    }
    float Flat(int j, int k) const
    {
        return Feature(Get(j), k);
    }
};
} // namespace BranchHistory
