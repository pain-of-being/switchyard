#include "Event.h"
#include "History.h"
#include "Runtime.h"
#include <atomic>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
using namespace CanyonDuels;

struct Duel
{
    const FCanyonMap &map;
    const std::vector<FCuratedBuild> &roster;
    const FNeuralPolicyWeights &policy;
    int seat, fit;
    bool scripted;
    double heat(const FCanyonMech &m) const
    {
        return m.Arsenal.Heat / std::max(1., m.HeatSinks().Capacity);
    }
    void actions(const FCanyonArenaSim &sim, std::vector<FTacticalAction> &result) const
    {
        for (int j = 0; j < 2; ++j)
        {
            if (j != seat && scripted)
                result[j] = FCanyonTeacherV2::Decide(sim, j, sim.GetTime());
            else
            {
                std::array<float, kObsDim> obs{};
                sim.Observe(j, obs.data());
                result[j] = policy.Act(obs.data(), true);
            }
        }
    }
};
struct Digest
{
    uint64_t h = 14695981039346656037ull;
    template <class T> void add(const T &t)
    {
        for (size_t i = 0; i < sizeof(T); ++i)
        {
            h ^= reinterpret_cast<const unsigned char *>(&t)[i];
            h *= 1099511628211ull;
        }
    }
};
uint64_t frame(const FCanyonArenaSim &sim, const std::vector<FTacticalAction> &a)
{
    Digest d;
    d.add(sim.GetTime());
    for (auto &x : a)
    {
        d.add(x.MoveForward);
        d.add(x.MoveStrafe);
        d.add(x.TorsoTwist);
        d.add(x.JumpJet);
        d.add(x.TargetChoice);
        d.add(x.FireChoice);
        d.add(x.AimChoice);
    }
    for (auto &m : sim.GetMechs())
    {
        std::array<float, kObsDim> o{};
        sim.Observe(m.Index, o.data());
        d.add(o);
        d.add(m.Position.X);
        d.add(m.Position.Y);
        d.add(m.Position.Z);
        d.add(m.LegYaw);
        d.add(m.Arsenal.Heat);
        d.add(m.EnemyDamageDealt);
        d.add(m.JetFuel);
        d.add(m.ShedSections);
        for (auto r : MechChassis::AllRegions)
        {
            auto x = m.Damage.GetHealth(r);
            d.add(x.FrontArmor);
            d.add(x.RearArmor);
            d.add(x.Structure);
        }
    }
    return d.h;
}
struct Files
{
    std::string branches, obs, positions, audit, history;
};
struct Source
{
    std::optional<FCanyonArenaSim> snap;
    std::vector<uint64_t> trace;
    BranchHistory::Buffer history;
    int chosen = -1, ticks = 0, winner = -2, event = 0, loss = 0, burn = 0;
};
Source sample(const Duel &ctx, int idx, uint64_t seed)
{
    const int seat = ctx.seat, fixture = idx / 2;
    FCanyonArenaSim original(&ctx.map, seed, ctx.roster);
    ResetDuel(original, ctx.map, {ctx.fit, ctx.fit, "event"}, seed, seat, 600.);
    if (original.JumpTelemetry || original.LiveDirectFireLane)
        throw std::runtime_error("external callbacks");
    for (auto &m : original.GetMechs())
        if (original.CommsOn(m.Team) || original.Doctrine[m.Team].bTeamDoctrine ||
            original.Doctrine[m.Team].bSmallTeams)
            throw std::runtime_error("commander");
    const int prefer = 1 + (fixture / 2) % 2;
    int group = -1;
    uint64_t low = UINT64_MAX;
    Source src;
    BranchHistory::Buffer past;
    DuelEvent::Detector events;
    std::vector<FTacticalAction> acts(2);
    while (!original.IsDone())
    {
        past.Push(original, seat, src.ticks ? &acts[seat] : nullptr);
        int event = events.Update(original, seat);
        src.loss += event == 1;
        src.burn += event == 2;
        int g = event == prefer;
        auto key = Mix64(0xea82a100000ull + uint64_t(idx) * 100000 + src.ticks);
        if (event && (g > group || (g == group && key < low)))
        {
            group = g;
            low = key;
            src.chosen = src.ticks;
            src.snap.emplace(original);
            src.history = past;
            src.event = event;
            src.trace.clear();
        }
        ctx.actions(original, acts);
        original.Step(acts);
        if (src.snap)
            src.trace.push_back(frame(original, acts));
        ++src.ticks;
    }
    src.winner = original.WinningTeam();
    return src;
}
Files branch(const Duel &ctx, int idx, uint64_t seed, const Source &src, int attempt)
{
    int seat = ctx.seat, fixture = idx / 2;
    const auto &snap = src.snap;
    const auto &trace = src.trace;
    std::vector<FTacticalAction> acts(2);
    FCanyonArenaSim replay = *snap;
    size_t f = 0;
    while (!replay.IsDone())
    {
        ctx.actions(replay, acts);
        replay.Step(acts);
        if (f >= trace.size() || trace[f++] != frame(replay, acts))
            throw std::runtime_error("exact replay divergence");
    }
    if (f != trace.size() || src.winner != replay.WinningTeam())
        throw std::runtime_error("terminal mismatch");
    const auto &me = snap->GetMechs()[seat];
    const auto &foe = snap->GetMechs()[1 - seat];
    std::array<float, kObsDim> obs{};
    snap->Observe(seat, obs.data());
    std::ostringstream ob, po, au, br;
    ob << std::setprecision(9) << idx;
    for (auto v : obs)
        ob << ',' << v;
    const char *opponent = ctx.scripted ? "scripted" : "neural";
    po << std::setprecision(12) << idx << ',' << seed << ',' << seat << ',' << opponent << ',' << snap->GetTime()
       << ',' << ctx.heat(me) << ',' << Length2D(me.Position - foe.Position) / 100. << ','
       << me.EnemySeenDirect[1 - seat] << ',' << (1 + (fixture / 2) % 2) << ',' << src.event << ','
       << (fixture % 40 < 28   ? "train"
           : fixture % 40 < 36 ? "validation"
                               : "test");
    int mask = 0;
    for (int a = 0; a < BranchTactics::Count; ++a)
        if (BranchTactics::Make(*snap, seat, a).legal)
            mask |= 1 << a;
    po << ',' << mask << ',' << src.loss << ',' << src.burn << ',' << attempt;
    au << idx << ',' << src.chosen << ',' << src.ticks << ',' << f << ',' << trace.back() << ',' << src.winner;
    br << std::setprecision(12);
    for (int a = 0; a < BranchTactics::Count; ++a)
    {
        auto templatePlan = BranchTactics::Make(*snap, seat, a);
        if (!templatePlan.legal)
            continue;
        for (int rr = 0; rr < 8; ++rr)
        {
            uint64_t future = Mix64(0xba87af130000ull + uint64_t(idx) * 8 + rr);
            FCanyonArenaSim s = *snap;
            auto plan = templatePlan;
            for (auto &m : s.GetMechsMutable())
                m.Rng = FRandom(Mix64(future + m.Index));
            double earlyD = 0, earlyR = 0, earlyLOS = 0, earlyHeat = ctx.heat(me), earlyMove = 0, peak = 0;
            while (!s.IsDone())
            {
                double dt = s.GetTime() - snap->GetTime();
                ctx.actions(s, acts);
                if (dt < 6. - 1.e-6)
                    BranchTactics::Apply(s, seat, plan, acts[seat]);
                bool visible = s.GetMechs()[seat].EnemySeenDirect[1 - seat];
                double before = s.GetTime();
                s.Step(acts);
                auto &x = s.GetMechs()[seat];
                auto &y = s.GetMechs()[1 - seat];
                peak = std::max(peak, Length2D(x.Position - me.Position) / 100.);
                if (dt < 6. - 1.e-6)
                {
                    earlyLOS += (s.GetTime() - before) * visible;
                    earlyD = x.EnemyDamageDealt - me.EnemyDamageDealt;
                    earlyR = y.EnemyDamageDealt - foe.EnemyDamageDealt;
                    earlyHeat = ctx.heat(x);
                    earlyMove = Length2D(x.Position - me.Position) / 100.;
                }
            }
            auto &x = s.GetMechs()[seat];
            auto &y = s.GetMechs()[1 - seat];
            int win = s.WinningTeam();
            bool timeout = x.Alive() && y.Alive();
            br << idx << ',' << seed << ',' << seat << ',' << opponent << ',' << (rr < 4 ? "select" : "test") << ','
               << (rr % 4) << ',' << future << ',' << a << ",1," << (win < 0 ? 0 : (win == seat ? 1 : -1)) << ','
               << timeout << ',' << (x.EnemyDamageDealt - me.EnemyDamageDealt) << ','
               << (y.EnemyDamageDealt - foe.EnemyDamageDealt) << ',' << (s.GetTime() - snap->GetTime()) << ','
               << snap->GetTime() << ',' << peak << ',' << earlyD << ',' << earlyR << ',' << earlyLOS << ','
               << earlyHeat << ',' << earlyMove << '\n';
        }
    }
    std::ostringstream hist;
    hist << std::setprecision(12);
    for (int j = 0; j < BranchHistory::Rows; ++j)
    {
        const auto h = src.history.Get(j);
        const double relative = .5 * (j - 20);
        if (h.mask && std::abs(h.s - snap->GetTime() - relative) > 1.e-7)
            throw std::runtime_error("history timestamp");
        hist << idx << ',' << j << ',' << relative << ',' << (h.mask ? h.s : -1.) << ',' << h.mask;
        for (float x : h.obs)
            hist << ',' << x;
        for (int k = 0; k < 7; ++k)
            hist << ',' << BranchHistory::Buffer::Feature(h, 2 + kObsDim + k);
        hist << ',' << h.actionMask << '\n';
    }
    return {br.str(), ob.str(), po.str(), au.str(), hist.str()};
}
int main(int argc, char **argv)
{
    if (argc != 7)
        return 1;
    int first = std::stoi(argv[1]), n = std::stoi(argv[2]), threads = std::stoi(argv[3]);
    std::filesystem::path out = argv[4];
    std::filesystem::create_directories(out);
    const std::filesystem::path env = argv[5];
    FCanyonMap map;
    if (!map.LoadFromBinary((env / "canyon_tactical_map.bin").c_str()))
        return 2;
    map.Geometry = FCanyonGeometryDB::Load((env / "canyon_geometry.bin").c_str());
    FNeuralPolicyWeights p;
    if (!p.LoadBinary(argv[6]))
        return 3;
    const auto &roster = GetCurated2017Roster();
    int fit = FitIndex(roster, "TBR 2xcLPL 4xcERML");
    if (!map.Geometry || !map.Geometry->Find(roster[fit].Loadout))
        return 4;
    std::atomic<int> done{};
    std::vector<Files> outputs(n);
    if (first % 2 || n % 2)
        throw std::runtime_error("paired fixtures required");
    ParallelFor(n / 2, threads, [&](int j) {
        int fixture = first / 2 + j;
        int attempt = 0;
        while (true)
        {
            if (attempt >= 500)
                throw std::runtime_error("no eligible fixture after 500 attempts");
            uint64_t seed = Mix64(0xdecda0010000ull + uint64_t(fixture) * 512 + attempt);
            Duel a{map, roster, p, 0, fit, fixture % 2 == 1}, b{map, roster, p, 1, fit, fixture % 2 == 1};
            auto sa = sample(a, fixture * 2, seed);
            auto sb = sample(b, fixture * 2 + 1, seed);
            if (sa.snap && sb.snap)
            {
                outputs[j * 2] = branch(a, fixture * 2, seed, sa, attempt);
                outputs[j * 2 + 1] = branch(b, fixture * 2 + 1, seed, sb, attempt);
                break;
            }
            ++attempt;
        }
        int d = ++done;
        if (d % 5 == 0)
            std::cout << d * 2 << "/" << n << std::endl;
    });
    std::ofstream b(out / "branches.csv"), o(out / "observations.csv"), s(out / "positions.csv"),
        u(out / "audit.csv"), h(out / "history.csv");
    h << "position_id,lag,relative_s,absolute_s,mask";
    for (int j = 0; j < kObsDim; ++j)
        h << ",obs" << j;
    h << ",MoveForward,MoveStrafe,TorsoTwist,JumpJet,TargetChoice,AimChoice,FireChoice,action_mask\n";
    b << "position,fixture,side,opponent,split,replicate,future,action,legal,outcome,timeout,damage,received,"
         "seconds,snapshot_s,peak_separation_m,first6_damage,first6_received,first6_direct_s,first6_end_heat,"
         "first6_move_m\n";
    o << "position_id";
    for (int j = 0; j < kObsDim; ++j)
        o << ",obs" << j;
    o << '\n';
    s << "position,fixture,side,opponent,snapshot_s,heat,range_m,direct,preferred_event,event,bank,legal_mask,"
         "source_los_breaks,source_burn_ends,pair_retries\n";
    u << "position,chosen_tick,source_ticks,replay_ticks,final_frame_hash,winner\n";
    for (auto &v : outputs)
    {
        b << v.branches;
        o << v.obs << '\n';
        s << v.positions << '\n';
        u << v.audit << '\n';
        h << v.history;
    }
    if (!b || !o || !s || !u || !h)
        throw std::runtime_error("write failed");
}
