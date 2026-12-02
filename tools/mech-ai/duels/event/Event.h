#pragma once
#include "Tactics.h"
namespace DuelEvent
{
using namespace CanyonAI2017;
class Detector
{
    bool started = false, lastDirect = false, lastBurn = false;
    double lastDamage = 0., lastTrade = -1e12, lastEvent = -1e12;

  public:
    int Update(double t, bool direct, bool burning, double incomingDamageCumulative)
    {
        if (burning || (started && incomingDamageCumulative > lastDamage + 1.e-6))
            lastTrade = t;
        int event = 0;
        if (started && t - lastEvent >= 6. - 1.e-7)
        {
            if (lastDirect && !direct && t - lastTrade <= 5. + 1.e-7)
                event = 1;
            else if (lastBurn && !burning && direct)
                event = 2;
        }
        if (event)
            lastEvent = t;
        lastDirect = direct;
        lastBurn = burning;
        lastDamage = incomingDamageCumulative;
        started = true;
        return event;
    }
    int Update(const FCanyonArenaSim &sim, int seat)
    {
        const auto &m = sim.GetMechs().at(seat);
        double hp = 0.;
        for (auto region : MechChassis::AllRegions)
        {
            const auto h = m.Damage.GetHealth(region);
            hp += h.FrontArmor + h.RearArmor + h.Structure;
        }
        return Update(sim.GetTime(), m.EnemySeenDirect[1 - seat], BranchTactics::Burning(m), -hp);
    }
};
} // namespace DuelEvent
