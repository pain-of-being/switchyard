// Exercise the same approach with four different sets of pilot-visible contacts and friendly fits.
#include "CanyonTeamDoctrine.h"
#include "../CanyonTeamBenchmark.h"
#include <iostream>

using namespace CanyonAI2017;

int main(int argc, char** argv)
{
    if (argc != 3) { std::cerr << "usage: check_roles map approach.prior\n"; return 2; }
    FCanyonMap Map;
    FMatchApproachPrior Prior;
    if (!Map.LoadFromBinary(argv[1]) || !Prior.Load(argv[2])) return 2;
    const auto& Pool = GetCanyonFitPool();
    const int Short = ParentIndex(Pool, "HBK-4G AC20 Classic");
    const int Long = ParentIndex(Pool, "WHK-Prime 4xcERPPC");
    enum class ETrial { Unsupported, PairedBrawlers, CoveringTrader, RangeTrader };
    for (const auto Trial : {ETrial::Unsupported, ETrial::PairedBrawlers, ETrial::CoveringTrader, ETrial::RangeTrader})
    {
        const std::vector<int> Fits{Trial == ETrial::RangeTrader ? Long : Short,
                                    Trial == ETrial::CoveringTrader ? Long : Short, Short, Short};
        FCanyonArenaSim Sim(&Map, 7217, Pool.Builds);
        Sim.ResetMatch(2, true, &Fits);
        Sim.SetLiveClock(20.);
        auto& Mechs = Sim.GetMechsMutable();
        auto& Pilot = Mechs[0];
        auto& Wing = Mechs[1];
        const double Range = Trial == ETrial::RangeTrader ? Pilot.ComputeLiveEffectiveRangeMeters() : 530.;
        Wing.Position = Pilot.Position + FVec{0., Trial == ETrial::Unsupported ? 30000. : 9000., 0.};
        // Supply the pilot's sensor picture directly so a missed detection cannot change the exercise.
        for (auto& M : Mechs)
        {
            M.EnemySeenDirect.fill(false);
            M.EnemySpottedByAlly.fill(false);
            M.LastEnemySeenTime.fill(-1000.);
            M.DelayedEnemyPos[2] = Pilot.Position + FVec{Range * 100., 0., 0.};
        }
        Pilot.EnemySeenDirect[2] = true;
        Pilot.LastEnemySeenTime[2] = 20.;
        if (Trial == ETrial::Unsupported)
        {
            Pilot.EnemySeenDirect[3] = true;
            Pilot.DelayedEnemyPos[3] = Pilot.DelayedEnemyPos[2];
        }
        Wing.EnemySpottedByAlly[2] = Trial == ETrial::PairedBrawlers;
        Wing.EnemySeenDirect[2] = Trial == ETrial::CoveringTrader;

        auto A = FCanyonHeuristicTeacher::Decide(Sim, 0, 20.);
        FRoleMemory Memory;
        FDoctrineStats Stats;
        CoachTeamMove(Sim, 0, Prior, Memory, A, Stats);
        const int Covering = Sim.SquadPicture(Pilot, 2).CoveringAllies;
        bool Passed = false;
        switch (Trial)
        {
            case ETrial::Unsupported:    Passed = Stats.Stages == 1 && A.MoveForward <= .25f; break;
            case ETrial::PairedBrawlers: Passed = Stats.Commits == 1 && A.MoveForward > .25f && Covering == 0; break;
            case ETrial::CoveringTrader: Passed = Stats.Commits == 1 && A.MoveForward > .25f && Covering >= 1; break;
            case ETrial::RangeTrader:    Passed = Stats.Trades == 1 && A.MoveForward <= .25f; break;
        }
        std::cout << "trial=" << static_cast<int>(Trial) << " range=" << Range << " covering=" << Covering
                  << " forward=" << A.MoveForward << " " << (Passed ? "pass" : "fail") << '\n';
        if (!Passed) return 1;
    }
}
