#include "DuelFits.h"
#include "CanyonTeacherV2.h"
#include "MechNeuralPilot.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <set>
#include <sstream>

namespace
{
using namespace CanyonDuels;

uint64_t FixtureSeed(uint64_t Key)
{
    uint64_t X = Key + 0x9E3779B97F4A7C15ull;
    X = (X ^ (X >> 30)) * 0xBF58476D1CE4E5B9ull;
    X = (X ^ (X >> 27)) * 0x94D049BB133111EBull;
    return X ^ (X >> 31);
}

std::string CsvField(std::string_view Value)
{
    std::string Result = "\"";
    for (char C : Value)
    {
        if (C == '"') Result += '"';
        Result += C;
    }
    return Result + '"';
}

std::string MountLayout(const FCuratedBuild& Build)
{
    std::ostringstream S;
    for (int M = 0; M < Armory::SocketCount; ++M)
        if (const auto* Gun = Build.Loadout.WeaponAt(M))
            S << Gun->Id << '@' << int(Build.Loadout.RegionForMount(M)) << '/' << M
              << "(g" << int(Build.Groups.Members[M]) << ") ";
    return S.str();
}

std::string Play(const FCanyonMap& Map, const std::vector<FCuratedBuild>& Roster, const FTrial& Trial,
                 const FNeuralPolicyWeights& Challenger, const FNeuralPolicyWeights* Opponent,
                 int Pair, uint64_t Seed, int Side, double Seconds)
{
    FCanyonArenaSim Sim(&Map, Seed, Roster);
    ResetDuel(Sim, Map, Trial, Seed, Side, Seconds);
    std::ostringstream Row;
    Row << std::setprecision(12) << Pair << ',' << Seed << ',' << Side;
    for (const auto& Mech : Sim.GetMechs())
        Row << ',' << Mech.Position.X << ',' << Mech.Position.Y << ',' << Mech.LegYaw;
    std::vector<FTacticalAction> Actions(2);
    while (!Sim.IsDone())
    {
        for (int I = 0; I < 2; ++I)
        {
            const auto* Actor = I == Side ? &Challenger : Opponent;
            if (Actor)
            {
                std::array<float, kObsDim> Obs{};
                Sim.Observe(I, Obs.data());
                Actions[I] = Actor->Act(Obs.data(), true);
            }
            else Actions[I] = FCanyonTeacherV2::Decide(Sim, I, Sim.GetTime());
        }
        Sim.Step(Actions);
    }
    const int Winner = Sim.WinningTeam();
    const auto& Mechs = Sim.GetMechs();
    Row << ',' << (Winner < 0 ? 0 : Winner == Side ? 1 : -1)
        << ',' << Sim.GetTime() << ',' << (Mechs[0].Alive() && Mechs[1].Alive())
        << ',' << Mechs[Side].EnemyDamageDealt << ',' << Mechs[1-Side].EnemyDamageDealt;
    return Row.str();
}

int Run(int Argc, char** Args)
{
    if (Argc != 15) throw std::runtime_error("Use tools/mech-ai/duels/run.py --help");
    const std::string Mode = Args[1];
    FCanyonMap Map;
    if (!Map.LoadFromBinary(Args[2]) || !(Map.Geometry = FCanyonGeometryDB::Load(Args[3])))
        throw std::runtime_error("Failed to load Canyon map or geometry");
    FNeuralPolicyWeights Focal, Opposing;
    const bool Scripted = std::string_view(Args[5]) == "scripted";
    if (!Focal.LoadBinary(Args[4]) || (!Scripted && !Opposing.LoadBinary(Args[5])))
        throw std::runtime_error("Failed to load neural policy");
    auto Roster = GetCurated2017Roster();
    const size_t Parents = Roster.size();
    std::vector<FTrial> Trials;
    if (Mode == "fits") Trials = TenFitTrials(Roster, Map);
    else if (Mode == "duel")
    {
        const int A = FitIndex(Roster, Args[6]), B = FitIndex(Roster, Args[7]);
        if (!HasMountGeometry(Map, Roster, A) || !HasMountGeometry(Map, Roster, B))
            throw std::runtime_error("Missing chassis or muzzle geometry");
        Trials.push_back({A, B, "duel"});
    }
    else throw std::runtime_error("Unknown mode: " + Mode);

    const int Pairs = std::stoi(Args[8]), Threads = std::stoi(Args[10]);
    const uint64_t Base = std::stoull(Args[9]);
    const double Seconds = std::stod(Args[11]);
    if (Pairs <= 0 || Pairs > 1000000 || Threads <= 0 || Threads > 64 || !(Seconds > 0.))
        throw std::runtime_error("Invalid fixture count, thread count or time limit");
    std::set<int> Selected;
    std::istringstream Selection(Args[14]);
    for (std::string Id; std::getline(Selection, Id, ',');)
    {
        const int I = std::stoi(Id);
        if (I < 0 || I >= static_cast<int>(Trials.size())) throw std::runtime_error("Invalid fit ID");
        Selected.insert(I);
    }

    std::ofstream Matches(Args[12]), Fits(Args[13]);
    Matches.exceptions(std::ios::failbit | std::ios::badbit);
    Fits.exceptions(std::ios::failbit | std::ios::badbit);
    Matches << "id,pair,seed,side,ax,ay,ayaw,bx,by,byaw,outcome,seconds,timeout,dealt,taken\n";
    Fits << "id,stock,tweak,stock_tons,variant_tons,stock_jj,variant_jj,sinks,stock_mounts,variant_mounts,challenger\n";
    for (int Id = 0; Id < static_cast<int>(Trials.size()); ++Id)
    {
        const auto& T = Trials[Id];
        const auto& A = Roster[T.Challenger];
        const auto& B = Roster[T.Opponent];
        Fits << Id << ',' << CsvField(B.Name) << ',' << CsvField(T.Change) << ',' << B.Loadout.TotalTons()
             << ',' << A.Loadout.TotalTons() << ',' << B.Loadout.JumpJetCount() << ',' << A.Loadout.JumpJetCount()
             << ',' << A.Loadout.GetSinkCount() << ',' << CsvField(MountLayout(B)) << ',' << CsvField(MountLayout(A))
             << ',' << CsvField(A.Name) << '\n';
        if (!Selected.empty() && !Selected.count(Id)) continue;
        std::vector<std::string> Rows(2 * Pairs);
        std::atomic<int> Next{0};
        std::vector<std::future<void>> Workers;
        for (int Thread = 0; Thread < std::min(Threads, 2 * Pairs); ++Thread)
            Workers.push_back(std::async(std::launch::async, [&]
            {
                for (int I; (I = Next.fetch_add(1)) < 2 * Pairs;)
                    Rows[I] = Play(Map, Roster, T, Focal, Scripted ? nullptr : &Opposing,
                                   I / 2, FixtureSeed(Base + I / 2), I % 2, Seconds);
            }));
        for (auto& Worker : Workers) Worker.get();
        for (const auto& Row : Rows) Matches << Id << ',' << Row << '\n';
        Matches.flush();
    }
    std::cout << Parents << " roster parents; " << Trials.size() << " trial definitions\n";
    return 0;
}
}

int main(int Argc, char** Args)
{
    try { return Run(Argc, Args); }
    catch (const std::exception& Error) { std::cerr << Error.what() << '\n'; return 1; }
}
