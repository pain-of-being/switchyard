// Independent, paired 8v8 evaluation. Scripted opponents; both neural pilots fly unassisted.
#include "CanyonTeamDoctrine.h"
#include "../CanyonFitTrials.h"
#include <iostream>

using namespace CanyonAI2017;
struct FCoverTrial { bool Active = false; double Start = 0., Next = 0.; FVec Observer{}; };
struct FResults
{
    int Cover = 0, Screened = 0, Stage = 0, StageForward = 0, Push = 0, PushForward = 0, Trade = 0, HoldRange = 0;
};

void Measure(const FCanyonArenaSim& Sim, const FCanyonMech& M, const FTacticalAction& A,
             FCoverTrial& Trial, FResults& R, bool Sample)
{
    if (!M.ReactorOnline()) { Trial.Active = false; return; }
    const double T = Sim.GetTime();
    if (Trial.Active)
    {
        if (!Sim.GetMap().HasLineOfSight(Trial.Observer, M.Eye()))
        { ++R.Screened; Trial.Active = false; }
        else if (T - Trial.Start >= 5.) Trial.Active = false;
    }
    if (!Sample) return;
    const int Id = Sim.SelectTargetForAction(M, A.TargetChoice, Sim.AlliedFocusTarget(M));
    if (Id < 0 || !M.EnemySeenDirect[Id]) return;
    const auto Target = M.DelayedEnemyPos[Id];
    const double Distance = .01 * Length2D(Target - M.Position);
    const double Band = M.ComputeLiveEffectiveRangeMeters();
    const auto Pic = Sim.SquadPicture(M, Id);
    if (Distance > 1.15 * Band && Band <= 400.)
    {
        if (Pic.LocalThreats >= Pic.NearbyAllies + 2 && Pic.CoveringAllies == 0)
        { ++R.Stage; R.StageForward += A.MoveForward > .25f && A.FireChoice != 4; }
        if (Pic.CoveringAllies > 0 && Pic.NearbyAllies > 0)
        { ++R.Push; R.PushForward += A.MoveForward > .25f && A.FireChoice != 4; }
    }
    if (Band >= 420. && Distance >= .85 * Band && Distance <= 1.15 * Band)
    { ++R.Trade; R.HoldRange += A.MoveForward <= .25f && A.FireChoice != 4; }

    if (Trial.Active || T < Trial.Next || M.Arsenal.Heat <= .76 * M.HeatSinks().Capacity) return;
    // Evaluate geometric protection from this last observed position, even if the enemy later turns away.
    const auto Eye = Target + FVec{0.,0.,800.};
    FVec Shelter;
    if (!Sim.GetMap().HasLineOfSight(Eye, M.Eye()) || !FindShelter(Sim, M, Eye, Shelter)) return;
    ++R.Cover;
    Trial = {true, T, T + 6., Eye};
}

int main(int argc, char** argv)
{
    if (argc != 7) { std::cerr << "usage: eval_doctrine map geometry incumbent candidate seed_count prior\n"; return 2; }
    FCanyonMap Map;
    if (!Map.LoadFromBinary(argv[1])) return 2;
    Map.Geometry = FCanyonGeometryDB::Load(argv[2]);
    FNeuralPolicyWeights Policies[2];
    if (!Policies[0].LoadBinary(argv[3]) || !Policies[1].LoadBinary(argv[4])) return 2;
    FMatchApproachPrior Prior;
    if (!Prior.Load(argv[6])) return 2;
    const int Seeds = std::stoi(argv[5]);
    if (Seeds < 1) return 2;
    const auto& Pool = GetCanyonFitPool();
    std::cout << "policy,seed,side,close,result,damage,opponent_damage,cover_opportunities,screened_5s,unsupported,advanced_unsupported,supported,advanced_supported,long_trade,held_range\n";
    for (int I = 0; I < Seeds; ++I)
        for (int Side : {0, 1}) for (int Policy : {0, 1, 2})
        {
            const uint64_t Seed = 11038601ull + I * 104729ull;
            FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
            ResetTrainingMatch(Sim, Pool, 8, I % 2 == 0, I, 0, Seed, Side != 0);
            std::array<FCoverTrial,kMaxMechs> Trials{};
            std::array<FRoleMemory,kMaxMechs> Memory{};
            FDoctrineStats Coach{};
            FResults R;
            std::vector<FTacticalAction> Acts(Sim.GetMechs().size());
            int Step = 0;
            while (!Sim.IsDone())
            {
                for (const auto& M : Sim.GetMechs())
                {
                    auto& A = Acts[M.Index];
                    if (M.Team != Side) { A = FCanyonHeuristicTeacher::Decide(Sim, M.Index, Sim.GetTime()); continue; }
                    if (M.ReactorOnline())
                    {
                        std::array<float,kObsDim> Obs{};
                        Sim.Observe(M.Index, Obs.data());
                        A = Policies[Policy == 0 ? 0 : 1].Act(Obs.data(), true);
                        if (Policy == 2) CoachTeamMove(Sim, M.Index, Prior, Memory[M.Index], A, Coach, true);
                    }
                    else A = {};
                    Measure(Sim, M, A, Trials[M.Index], R, Step % 6 == 0);
                }
                Sim.Step(Acts);
                ++Step;
            }
            double Damage[2]{};
            for (const auto& M : Sim.GetMechs()) Damage[M.Team] += M.EnemyDamageDealt;
            const int Winner = Sim.WinningTeam();
            std::cout << (Policy == 2 ? "candidate_cover_assist" : Policy == 1 ? "candidate" : "incumbent") << ',' << Seed << ',' << Side << ',' << (I%2==0)
                      << ',' << (Winner == Side ? "win" : Winner < 0 ? "draw" : "loss") << ',' << Damage[Side] << ',' << Damage[1-Side]
                      << ',' << R.Cover << ',' << R.Screened << ',' << R.Stage << ',' << R.StageForward << ',' << R.Push
                      << ',' << R.PushForward << ',' << R.Trade << ',' << R.HoldRange << std::endl;
        }
}
