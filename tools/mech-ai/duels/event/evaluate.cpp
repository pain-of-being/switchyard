#include "Event.h"
#include "EventModel.h"
#include "HistoryModel.h"
#include "Runtime.h"
#include "Tactics.h"
#include <fstream>
#include <iomanip>
#include <sstream>

using namespace CanyonDuels;
using TCounts = std::array<int, BranchTactics::Count>;
struct Trace
{
    uint64_t value = 14695981039346656037ull;
    template <class T> void add(const T &x)
    {
        const auto *p = reinterpret_cast<const unsigned char *>(&x);
        for (size_t i = 0; i < sizeof(x); ++i)
        {
            value ^= p[i];
            value *= 1099511628211ull;
        }
    }
    void record(const FCanyonArenaSim &sim, const std::vector<FTacticalAction> &cmds)
    {
        for (const auto &a : cmds)
        {
            add(a.MoveForward);
            add(a.MoveStrafe);
            add(a.TorsoTwist);
            add(a.JumpJet);
            add(a.FireChoice);
            add(a.TargetChoice);
            add(a.AimChoice);
        }
        for (const auto &m : sim.GetMechs())
        {
            add(m.Position.X);
            add(m.Position.Y);
            add(m.Position.Z);
            add(m.LegYaw);
            add(m.EnemyDamageDealt);
            add(m.Arsenal.Heat);
            add(m.JetFuel);
            add(m.ShedSections);
        }
    }
};

int main(int argc, char **argv)
{
    if (argc != 10)
        return 1;
    const std::string arm = argv[1];
    const int count = std::stoi(argv[3]), threads = std::stoi(argv[4]);
    const float gate = std::stof(argv[5]);
    const uint64_t panel = std::stoull(argv[6]);
    EventModel::Model model;
    TacticalModel::Model historyModel;
    if (arm == "event" && !model.Load(argv[9]))
        return 2;
    if (arm == "history")
        historyModel.Load(argv[9]);
    if (arm != "event" && arm != "history" && arm != "baseline")
        return 2;
    const std::filesystem::path env = argv[7];
    FCanyonMap map;
    if (!map.LoadFromBinary((env / "canyon_tactical_map.bin").c_str()))
        return 3;
    map.Geometry = FCanyonGeometryDB::Load((env / "canyon_geometry.bin").c_str());
    FNeuralPolicyWeights gen;
    if (!gen.LoadBinary(argv[8]))
        return 4;
    const auto &roster = GetCurated2017Roster();
    const int fit = FitIndex(roster, "TBR 2xcLPL 4xcERML");
    if (!map.Geometry || !map.Geometry->Find(roster[fit].Loadout))
        return 5;
    std::vector<std::string> data(count * 2);
    ParallelFor(count * 2, threads, [&](int i) {
        const int f = i / 2, side = i % 2;
        const bool scripted = f % 2;
        const uint64_t seed = Mix64(panel + f);
        FCanyonArenaSim sim(&map, seed, roster);
        ResetDuel(sim, map, {fit, fit, "event"}, seed, side, 600.);
        for (auto &m : sim.GetMechs())
            if (sim.CommsOn(m.Team) || sim.Doctrine[m.Team].bTeamDoctrine || sim.Doctrine[m.Team].bSmallTeams)
                throw std::runtime_error("unexpected team commands");
        int ticks = 0, trigger = -1;
        float peak = 0;
        uint64_t prefix = 0;
        std::ostringstream anchors;
        Trace trace;
        TCounts counts{};
        std::vector<FTacticalAction> actions(2);
        std::ostringstream row;
        row << std::setprecision(15) << arm << ',' << f << ',' << seed << ',' << side << ','
            << (scripted ? "scripted" : "neural");
        for (const auto &m : sim.GetMechs())
            row << ',' << m.Position.X << ',' << m.Position.Y << ',' << m.LegYaw;
        BranchTactics::Plan plan;
        DuelEvent::Detector detector;
        BranchHistory::Buffer history;
        int triggerEvent = 0;
        while (!sim.IsDone())
        {
            if (arm == "history")
                history.Push(sim, side, ticks ? &actions[side] : nullptr);
            const int event = detector.Update(sim, side);
            if (event && arm == "baseline")
                anchors << ticks << ":" << trace.value << ";";
            for (int j = 0; j < 2; ++j)
            {
                if (j != side && scripted)
                    actions[j] = FCanyonTeacherV2::Decide(sim, j, sim.GetTime());
                else
                {
                    std::array<float, kObsDim> obs{};
                    sim.Observe(j, obs.data());
                    actions[j] = gen.Act(obs.data(), true);
                }
            }
            if (arm != "baseline")
            {
                if (trigger < 0 && event)
                {
                    std::array<BranchTactics::Plan, 5> candidates;
                    std::array<bool, 5> legal{};
                    for (int a = 0; a < 5; ++a)
                    {
                        candidates[a] = BranchTactics::Make(sim, side, a);
                        legal[a] = candidates[a].legal;
                    }
                    std::array<float, kObsDim> obs{};
                    sim.Observe(side, obs.data());
                    const auto scores =
                        arm == "history" ? historyModel.Predict(history) : model.Predict(obs.data(), event);
                    int choice = 0;
                    for (int a = 1; a < 5; ++a)
                        if (legal[a] && scores[a] > gate && scores[a] > scores[choice])
                            choice = a;
                    if (choice)
                    {
                        trigger = ticks;
                        triggerEvent = event;
                        peak = scores[choice];
                        prefix = trace.value;
                        plan = candidates[choice];
                    }
                    ++counts[choice];
                }
                BranchTactics::Apply(sim, side, plan, actions[side]);
            }
            sim.Step(actions);
            trace.record(sim, actions);
            ++ticks;
        }
        const int w = sim.WinningTeam();
        const auto &ms = sim.GetMechs();
        row << ',' << (w < 0 ? 0 : (w == side ? 1 : -1)) << ',' << (ms[0].Alive() && ms[1].Alive()) << ','
            << sim.GetTime() << ',' << ms[side].EnemyDamageDealt << ',' << ms[1 - side].EnemyDamageDealt << ','
            << ticks << ',' << trace.value;
        for (int n : counts)
            row << ',' << n;
        row << ',' << trigger << ',' << peak << ',' << prefix << ',' << triggerEvent << ',' << anchors.str();
        data[i] = row.str();
    });
    std::ofstream out(argv[2]);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out << "arm,fixture,seed,side,opponent,ax,ay,ayaw,bx,by,byaw,outcome,timeout,seconds,damage,received,ticks,"
           "trace,n0,n1,n2,n3,n4,trigger_tick,score,prefix,event,anchors\n";
    for (auto &row : data)
        out << row << '\n';
}
