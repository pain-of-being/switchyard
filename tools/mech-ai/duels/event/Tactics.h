#pragma once
#include "CanyonTacticalGym.h"
#include <array>
#include <stdexcept>

namespace BranchTactics
{
using namespace CanyonAI2017;
constexpr int Count = 5;
inline const char *Name(int id)
{
    static constexpr const char *names[Count] = {"continue", "peek_trade", "hold_cool", "break_contact",
                                                 "shift_angle"};
    if (id < 0 || id >= Count)
        throw std::out_of_range("tactic");
    return names[id];
}
struct Plan
{
    int id = 0;
    bool legal = true;
    double until = 0.;
    double initialStart = -1.;
    float lateral = 0.f;
};
inline double LastStart(const FCanyonMech &self)
{
    double start = -1.;
    for (const auto &cycle : self.Arsenal.Cycles)
        start = std::max(start, cycle.LastStart);
    return start;
}
inline bool Burning(const FCanyonMech &self)
{
    for (const auto &cycle : self.Arsenal.Cycles)
        if (cycle.BurnLeft > .02)
            return true;
    return false;
}
inline Plan Make(const FCanyonArenaSim &sim, int seat, int id)
{
    Name(id);
    Plan p;
    p.id = id;
    p.until = sim.GetTime() + 6.;
    const auto &self = sim.GetMechs().at(seat);
    const int foe = 1 - seat;
    p.initialStart = LastStart(self);
    if (id == 0)
        return p;
    p.legal = self.ReactorOnline();
    if (id < 3 || !p.legal)
        return p;
    const bool tracked = self.EnemySeenDirect[foe] || sim.GetTime() - self.LastEnemySeenTime[foe] <= 8.;
    if (!tracked)
    {
        p.legal = false;
        return p;
    }
    const FVec focus = self.DelayedEnemyPos[foe];
    const FVec forward = Direction(YawOf(focus - self.Position), 0.);
    const FVec right{-forward.Y, forward.X, 0.};
    const auto &map = sim.GetMap();
    // For a break, check a walkable initial retreat lane. EscapeSprint always requests reverse.
    if (id == 3)
    {
        p.legal = map.IsWalkLineClear(self.Position, self.Position - forward * 1400., 240.);
        return p;
    }
    // Choose the traversable shoulder offering the best sight line to the *remembered* position.
    // Game motor jinks start at |strafe|=.5. Requests below it preserve the chosen sign.
    double best = -1.;
    for (int sign : {-1, 1})
        for (double distance : {1400., 2800., 4200.})
        {
            FVec candidate = self.Position + right * (sign * distance);
            if (!map.IsWalkLineClear(self.Position, candidate, 240.))
                continue;
            const double height = self.Eye().Z - self.Position.Z;
            candidate.Z = map.FloorHeightCm(candidate.X, candidate.Y) + height;
            const double score =
                distance + (map.HasLineOfSight(candidate, focus + FVec{0., 0., height}) ? 5000. : 0.);
            if (score > best)
            {
                best = score;
                p.lateral = .48f * sign;
            }
        }
    p.legal = best >= 0.;
    return p;
}
inline void Apply(const FCanyonArenaSim &sim, int seat, const Plan &p, FTacticalAction &a)
{
    if (p.id == 0 || !p.legal || sim.GetTime() + 1.e-7 >= p.until)
        return;
    const auto &self = sim.GetMechs()[seat];
    const bool burning = Burning(self);
    // Let an existing burn finish under the normal aiming controller before changing the trade.
    if (burning)
    {
        a.FireChoice = 0; // Inhibit new triggers. The existing beam keeps its burn and tracked aim.
        a.TorsoTwist = 0.f;
        return;
    }
    switch (p.id)
    {
    case 1:
        if (LastStart(self) > p.initialStart + 1.e-7)
            return;
        a.MoveForward = .75f;
        a.MoveStrafe = 0.f;
        a.FireChoice = 2;
        a.TorsoTwist = 0.f;
        break;
    case 2:
        a.MoveForward = 0.f;
        a.MoveStrafe = 0.f;
        a.FireChoice = 0;
        a.JumpJet = -1.f;
        break;
    case 3:
        a.MoveForward = -1.f;
        a.MoveStrafe = 0.f;
        a.FireChoice = 4;
        a.JumpJet = -1.f;
        break;
    case 4:
        a.MoveForward = 0.f;
        a.MoveStrafe = p.lateral;
        a.FireChoice = 1;
        a.TorsoTwist = 0.f;
        break;
    }
}
} // namespace BranchTactics
