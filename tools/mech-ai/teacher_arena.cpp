// Controller-versus-controller Canyon arena: one scripted or trained team pilot against another on identical fixtures.
//
//   teacher_arena MAP GEOMETRY SIZES FIXTURES BASE_SEED THREADS SPEC_A SPEC_B [--csv=PATH] [--seat-csv=PATH] [--precision-csv=PATH] [--quiet] [--seconds=N] [--behavior]
//
// --record-dir=NEW_DIR writes per-match JSONL. --record-count=N limits recording to the first N fixtures per size.
// --starts=mixed restores the close/multi-mode drop schedule for team drills and older comparisons.
// --fixture-start=K starts the schedule at original fixture K, including its refit choice and any mixed starts.
// --behavior adds observation-only combat, movement, and fixture checks to the per-game CSV.
// --seconds=N plays every match to N seconds instead of the benchmark's 150 s (close) / 210 s (drop), e.g. 600 for fights that
// are usually settled by elimination rather than by the clock.
//
// SIZES     comma list of team sizes, e.g. 8,12 or 2,4,8,12. 8 and 12 field the balanced 2/2/2/2 and 3/3/3/3 mixes.
// FIXTURES  fixtures per size. A fixture fixes the seed, both rosters, the start (two close bowls, then one full-map drop) and the
//           spawns, and is played twice with the controllers exchanged between the two team slots, so each controller flies both
//           rosters from both ends. Every second fixture swaps one mech per side for a held-out refit.
// SPEC      PILOT[:DOCTRINE]
//             v1         the v1 scripted teacher, v1 command layer (the frozen benchmark)
//             v1m        the v1 teacher with the v2 motor tactics
//             v2         the v2 scripted pilot with the v2 motor tactics
//             v2n        the v2 scripted pilot on the v1 command layer
//             net=PATH   a trained actor, v1 command layer      netm=PATH   the same actor with the v2 motor tactics
//             netm[target+move]=PATH takes selected V2 choices. Heads: target, exposed (situational target), aim, fire (with twist), forward, strafe, move (both axes).
//           DOCTRINE is a comma list for that side, e.g. v2:-bCover,JinkFlipSec=3.5 (see CanyonDoctrine.h), or @FILE to load one.
//           Append |commander=RALLY_FRACTION,SUPPORT_METRES,PRESS_MARGIN,FOCUS_VOTES to issue optional team orders.
//           The optional suffix ,MINIMUM_COVER,MINIMUM_ANGLE,PRESS_STRENGTH,HOLD_CAP tests engagement-specific team orders.
//
// A is scored: win 1, draw 0.5. The standard error treats a fixture (its two games) as one sample.
//
//   g++ -std=c++17 -O3 -march=native -pthread -ISource/MechPrototype -Itools/mech-ai tools/mech-ai/teacher_arena.cpp
//       Source/MechPrototype/ChassisModel.cpp -o /tmp/teacher_arena
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "CanyonHybridPilot.h"
#include "CanyonPoptartAssist.h"
#include "CanyonPoptartTelemetry.h"
#include "MechNeuralPilot.h"
#include "CanyonFitTrials.h"
#include "CanyonArenaBehavior.h"
#include "CanyonMatchRecorder.h"
#include "CanyonCommander.h"

using namespace CanyonAI2017;

namespace
{
enum class EPilot { V1, V2, Net };

struct FSpec
{
    std::string Text;
    EPilot Pilot = EPilot::V1;
    bool bMotor = false;
    FCanyonPilotGuidance Guidance;
    FCanyonDoctrine Doctrine;
    FNeuralPolicyWeights Policy;
    FCanyonCommander Commander;

    static bool IsNetwork(const std::string& Name)
    {
        return Name.rfind("net=", 0) == 0 || Name.rfind("netm=", 0) == 0 ||
               Name.rfind("net[", 0) == 0 || Name.rfind("netm[", 0) == 0;
    }

    bool Parse(const std::string& In, std::string& Error)
    {
        Text = In;
        const auto Pipe = In.find('|');
        if (Pipe != std::string::npos)
        {
            constexpr std::string_view Prefix = "|commander=";
            if (In.compare(Pipe, Prefix.size(), Prefix) != 0 || !Commander.Parse(In.substr(Pipe + Prefix.size())))
            { Error = "invalid commander settings (specify four legacy or eight engagement values)"; return false; }
        }
        const auto Motor = In.substr(0, Pipe);
        const auto Colon = Motor.find(':');
        const std::string Name = Motor.substr(0, Colon);
        if (Name == "v1") { Pilot = EPilot::V1; bMotor = false; }
        else if (Name == "v1m") { Pilot = EPilot::V1; bMotor = true; }
        else if (Name == "v2") { Pilot = EPilot::V2; bMotor = true; }
        else if (Name == "v2n") { Pilot = EPilot::V2; bMotor = false; }
        else if (IsNetwork(Name))
        {
            Pilot = EPilot::Net;
            bMotor = Name[3] == 'm';
            const auto Prefix = bMotor ? 4u : 3u;
            const auto Equal = Name.find('=');
            if (Name[Prefix] == '[' && (Equal == std::string::npos || Equal < Prefix + 3 || Name[Equal - 1] != ']' ||
                !Guidance.Parse(Name.substr(Prefix + 1, Equal - Prefix - 2))))
            { Error = "invalid scripted head selection in " + Name; return false; }
            const std::string Path = Name.substr(Equal + 1);
            if (!Policy.LoadBinary(Path.c_str())) { Error = "cannot load actor " + Path; return false; }
        }
        else { Error = "unknown pilot " + Name; return false; }
        if (Colon == std::string::npos) return true;
        const std::string Rest = Motor.substr(Colon + 1);
        return Rest.rfind("@", 0) == 0 ? Doctrine.Load(Rest.c_str() + 1, &Error) : Doctrine.Apply(Rest, &Error);
    }

    const char* Name() const { return Pilot == EPilot::V2 ? "scripted_v2" : Pilot == EPilot::Net ? "neural" : "scripted_v1"; }

    FTacticalAction Decide(const FCanyonArenaSim& Sim, int Index, FCanyonMatchRecorder* Recorder) const
    {
        if (Pilot == EPilot::V1) return FCanyonHeuristicTeacher::Decide(Sim, Index, Sim.GetTime());
        if (Pilot == EPilot::V2) return FCanyonTeacherV2::Decide(Sim, Index, Sim.GetTime(), Recorder ? &Recorder->Reasons[Index] : nullptr);
        std::array<float, kObsDim> Obs{};
        auto& Inputs = Recorder ? Recorder->NeuralInputs[Index] : Obs;
        Sim.Observe(Index, Inputs.data());
        const auto Actor = Policy.Act(Inputs.data(), true);
        const auto Guided = Guidance.Apply(Sim, Index, Sim.GetTime(), Actor, Recorder ? &Recorder->Reasons[Index] : nullptr,
                                           Recorder ? &Recorder->AppliedGuidance[Index] : nullptr);
        if (Recorder && Guidance.Heads)
        {
            const auto& Mech = Sim.GetMechs()[Index];
            const int AllyFocus = Sim.AlliedFocusTarget(Mech);
            Recorder->ActorRequests[Index] = Actor;
            Recorder->ActorTargets[Index] = Sim.SelectTargetForAction(Mech, Actor.TargetChoice, AllyFocus);
            Recorder->GuidedTargets[Index] = Sim.SelectTargetForAction(Mech, Guided.TargetChoice, AllyFocus);
        }
        return Guided;
    }
};

struct FSide
{
    int Alive = 0, Lights = 0, LightsAlive = 0, Ducks = 0, Repeeks = 0;
    int RallyOrders = 0, PressOrders = 0, FocusOrders = 0;
    int HoldOrders = 0, AppliedRally = 0, AppliedPress = 0, AppliedHold = 0, AppliedFocus = 0;
    double Damage = 0., Friendly = 0., Spot = 0., Focus = 0., Duck = 0., Covered = 0., Repeek = 0., Search = 0., Blocked = 0.;
    double FriendlyBy[4] = {}, FriendlyNearTarget = 0.;
};

struct FSeatResult
{
    int Seat, Team, Fit, Kills;
    bool Alive, JumpJets, PrecisionJump;
    double Damage, Spot, Friendly;
};

// A detailed trace and a low-volume precision score can observe the same game.
struct FObserverPair final : FCanyonMatchObserver
{
    std::array<FCanyonMatchObserver*, 2> Children{};
    void OnCommand(const FCanyonArenaSim& S, const FCanyonMech& M, const FCanyonFireTrace& T,
                   const FTacticalAction& A, const MechBot::FCommand& C) override
    { for (auto* O : Children) O->OnCommand(S, M, T, A, C); }
    void AfterMovement(const FCanyonArenaSim& S, double Now) override
    { for (auto* O : Children) O->AfterMovement(S, Now); }
    void OnEmission(const FCanyonArenaSim& S, const FCanyonMech& M, int Socket, ERegion Aim,
                    const char* Weapon, const TimberWolf::FEmission& E, double Now) override
    { for (auto* O : Children) O->OnEmission(S, M, Socket, Aim, Weapon, E, Now); }
    void OnImpact(const FCanyonMech& S, const FCanyonMech& V, ERegion Region, double Damage, double Now) override
    { for (auto* O : Children) O->OnImpact(S, V, Region, Damage, Now); }
    void OnResolvedImpact(const FCanyonMech& S, const FCanyonMech& V, ERegion Region, double Damage, double Now,
                          const FCanyonShotSource& Source) override
    { for (auto* O : Children) O->OnResolvedImpact(S, V, Region, Damage, Now, Source); }
    void OnWorldImpact(const FCanyonMech& S, const FCanyonShotSource& Source, FVec Point, double Distance, double Now) override
    { for (auto* O : Children) O->OnWorldImpact(S, Source, Point, Distance, Now); }
};

struct FPrecisionRows
{
    std::array<FPoptartStats, 2> Team{};
    std::array<int, 2> Eligible{};
};

struct FGame
{
    std::unique_ptr<FPrecisionRows> Precision;
    std::vector<FSeatResult> Seats;
    int Size = 0, Fixture = 0, SlotOfA = 0, Winner = -1;
    bool bClose = true;
    const char* Start = "close";
    uint64_t Seed = 0;
    double Seconds = 0.;
    FSide Side[2]; // index 0 = controller A, 1 = controller B
    FArenaBehaviorSide Behavior[2];
    uint64_t FixtureHash = 14695981039346656037ull;
    bool bDuel = false;
    double DuelSeconds = 0.;
};

uint64_t Mix(uint64_t X)
{
    X += 0x9E3779B97F4A7C15ull;
    X = (X ^ (X >> 30)) * 0xBF58476D1CE4E5B9ull;
    X = (X ^ (X >> 27)) * 0x94D049BB133111EBull;
    return X ^ (X >> 31);
}

FGame Play(const FCanyonMap& Map, const FCanyonFitPool& Pool, const FSpec& A, const FSpec& B, int Size, int Fixture, int SlotOfA,
           uint64_t BaseSeed, double MatchSeconds, bool bBehavior, bool bSeats, bool bPrecision, bool bMixedStarts,
           const CanyonRecord::FRun* Recording)
{
    FGame Game;
    Game.Size = Size;
    Game.Fixture = Fixture;
    Game.SlotOfA = SlotOfA;
    const bool bSkirmish = !bMixedStarts && (Size == 8 || Size == 12);
    Game.bClose = !bSkirmish && Fixture % 3 != 2;
    Game.Start = bSkirmish ? "skirmish" : Game.bClose ? "close" : "drop";
    Game.Seed = Mix(BaseSeed + 1000003ull * static_cast<uint64_t>(Size) + 7919ull * static_cast<uint64_t>(Fixture)) >> 1;

    // Both rosters depend only on the fixture.
    FRandom RosterRng(Game.Seed ^ 0x5D38A4B19F2Cull);
    std::vector<int> Fits(static_cast<std::size_t>(2 * Size));
    for (int Team = 0; Team < 2; ++Team)
    {
        std::vector<int> Line;
        if (Size == 8 || Size == 12) Line = BalancedTeamParents(Pool, Size, RosterRng);
        else
            for (int I = 0; I < Size; ++I) Line.push_back(static_cast<int>(RosterRng.Next() % static_cast<uint64_t>(Pool.ParentCount)));
        if (Fixture % 2)
        {
            const int Start = static_cast<int>(RosterRng.Next() % static_cast<uint64_t>(Size));
            for (int Offset = 0; Offset < Size; ++Offset)
            {
                int& Fit = Line[static_cast<std::size_t>((Start + Offset) % Size)];
                const auto& HeldOut = Pool.HeldOutVariants[static_cast<std::size_t>(Fit)];
                if (HeldOut.empty()) continue;
                Fit = HeldOut[RosterRng.Next() % HeldOut.size()];
                break;
            }
        }
        std::copy(Line.begin(), Line.end(), Fits.begin() + Team * Size);
    }

    FCanyonArenaSim Sim(&Map, Game.Seed, Pool.Builds);
    const FSpec* Flying[2] = {SlotOfA == 0 ? &A : &B, SlotOfA == 0 ? &B : &A};
    for (int Team = 0; Team < 2; ++Team)
    {
        Sim.TacticsV2[static_cast<std::size_t>(Team)] = Flying[Team]->bMotor;
        Sim.Doctrine[static_cast<std::size_t>(Team)] = Flying[Team]->Doctrine;
    }
    if (bSkirmish)
    {
        if (!Sim.ResetSkirmishMatch(Size, Game.Seed, &Fits))
            throw std::runtime_error("Skirmish requires the surveyed Canyon landing positions");
    }
    else Sim.ResetMatch(Size, Game.bClose, &Fits);
    std::unique_ptr<FCanyonPoptartAssist> RidgeJump;
    if (Sim.Doctrine[0].bRidgeJump || Sim.Doctrine[1].bRidgeJump)
    {
        RidgeJump = std::make_unique<FCanyonPoptartAssist>();
        RidgeJump->Enabled = {Sim.Doctrine[0].bRidgeJump, Sim.Doctrine[1].bRidgeJump};
        Sim.PoptartHook = RidgeJump.get();
    }
    FArenaBehavior Telemetry;
    if (bBehavior) Telemetry.Start(Sim);
    if (bBehavior || Recording || bSeats || bPrecision)
    {
        std::array<std::array<int, 4>, 2> Classes{};
        const auto Elite = MechBot::FSkill::Elite();
        auto Hash = [&](int64_t V) { Game.FixtureHash = (Game.FixtureHash ^ static_cast<uint64_t>(V)) * 1099511628211ull; };
        for (const auto& M : Sim.GetMechs())
        {
            if (M.Skill.ReactionTime != Elite.ReactionTime || M.Skill.AimNoiseDeg != Elite.AimNoiseDeg ||
                M.Skill.LeadError != Elite.LeadError || M.Skill.bTrackSampleAge != Elite.bTrackSampleAge ||
                M.Skill.FireTolerance != Elite.FireTolerance || M.Skill.MinFireToleranceDeg != Elite.MinFireToleranceDeg)
                throw std::logic_error("Elite comparison received a different aim profile");
            ++Classes[M.Team][static_cast<std::size_t>(M.Build.WeightClass)];
            Hash(Fits[M.Index]); Hash(std::llround(M.Position.X)); Hash(std::llround(M.Position.Y));
            Hash(std::llround(M.Position.Z)); Hash(std::llround(M.LegYaw * 1000.));
        }
        if (Size == 8 || Size == 12)
            for (const auto& Team : Classes) for (int Count : Team)
                if (Count != Size / 4) throw std::logic_error("Unbalanced Canyon fixture");
    }
    if (MatchSeconds > 0.) Sim.SetMatchSeconds(MatchSeconds);
    std::unique_ptr<FCanyonMatchRecorder> Recorder;
    if (Recording)
    {
        Recorder = std::make_unique<FCanyonMatchRecorder>(*Recording, Sim, Fits, Size, Fixture, SlotOfA, Game.Seed, Game.FixtureHash,
            MatchSeconds > 0. ? MatchSeconds : Game.bClose ? 150. : 210., Game.Start, Flying[0]->Name(), Flying[1]->Name(),
            Flying[0]->Guidance.Heads, Flying[1]->Guidance.Heads);
        Sim.MatchObserver = Recorder.get();
    }
    FObserverPair Pair;
    std::unique_ptr<FCanyonPoptartObserver> Precision;
    if (bPrecision)
    {
        Precision = std::make_unique<FCanyonPoptartObserver>();
        Precision->Reset(Sim);
        Pair.Children = {Recorder.get(), Precision.get()};
        Sim.MatchObserver = Recorder ? static_cast<FCanyonMatchObserver*>(&Pair) : Precision.get();
    }
    std::vector<FTacticalAction> Acts(static_cast<std::size_t>(2 * Size));
    double NextOrders = 0.;
    while (!Sim.IsDone())
    {
        if ((A.Commander.Enabled || B.Commander.Enabled) && Sim.GetTime() + 1.e-6 >= NextOrders)
        {
            NextOrders += FCanyonCommander::IntervalSeconds;
            for (int Team = 0; Team < 2; ++Team)
            {
                const auto& Commander = Flying[Team]->Commander;
                if (!Commander.Enabled) continue;
                auto& Order = Sim.TeamOrders[Team];
                Order = Commander.Plan(Sim, Team);
                auto& Side = Game.Side[Team == SlotOfA ? 0 : 1];
                Side.RallyOrders += std::count_if(Order.RallyWing.begin(), Order.RallyWing.end(), [](int I) { return I >= 0; });
                Side.PressOrders += std::count(Order.Press.begin(), Order.Press.end(), true);
                Side.FocusOrders += Order.Focus >= 0;
                Side.HoldOrders += std::count_if(Order.HoldCap.begin(), Order.HoldCap.end(), [](float Cap) { return Cap < 1.f; });
            }
        }
        if (Recorder) Recorder->StartDecision(Sim.GetTime());
        for (const auto& M : Sim.GetMechs())
            if (M.Alive()) Acts[static_cast<std::size_t>(M.Index)] = Flying[M.Team]->Decide(Sim, M.Index, Recorder.get());
        Sim.Step(Acts);
        if (bBehavior) Telemetry.Step(Sim);
    }
    if (bBehavior)
    {
        Game.Behavior[0] = Telemetry.ByTeam[SlotOfA];
        Game.Behavior[1] = Telemetry.ByTeam[1 - SlotOfA];
        Game.bDuel = Telemetry.bReachedDuel;
        Game.DuelSeconds = Telemetry.DuelSeconds;
    }
    if (Precision)
    {
        Precision->Finalize(Sim);
        Game.Precision = std::make_unique<FPrecisionRows>();
        for (const auto& M : Sim.GetMechs())
            Game.Precision->Eligible[M.Team == SlotOfA ? 0 : 1] += Precision->SeatCapable[M.Index];
        for (int Side = 0; Side < 2; ++Side)
            Game.Precision->Team[Side] = Precision->AggregateTeam(Sim, Side == 0 ? SlotOfA : 1 - SlotOfA);
    }
    if (Recorder) Recorder->Finish(Sim);
    Game.Seconds = Sim.GetTime();
    const int W = Sim.WinningTeam();
    Game.Winner = W < 0 ? -1 : (W == SlotOfA ? 0 : 1);
    for (const auto& M : Sim.GetMechs())
    {
        if (bSeats)
            Game.Seats.push_back({M.Index, M.Team, Fits[M.Index], M.Kills, M.Alive(), M.HasJumpJets(),
                                  M.HasPrecisionJumpFit(), M.EnemyDamageDealt, M.SpotAssistDamage, M.FriendlyDamageDealt});
        FSide& S = Game.Side[M.Team == SlotOfA ? 0 : 1];
        S.Alive += M.Alive();
        S.Damage += M.EnemyDamageDealt;
        S.Friendly += M.FriendlyDamageDealt;
        for (int K = 0; K < 4; ++K) S.FriendlyBy[K] += M.FriendlyByDelivery[static_cast<std::size_t>(K)];
        S.FriendlyNearTarget += M.FriendlyNearTarget;
        S.Spot += M.SpotAssistDamage;
        S.Focus += M.FocusFireDamageDealt;
        S.Blocked += M.BlockedAllyLaneSeconds;
        S.AppliedRally += M.CommanderRallyTicks;
        S.AppliedPress += M.CommanderPressTicks;
        S.AppliedHold += M.CommanderHoldTicks;
        S.AppliedFocus += M.CommanderFocusTicks;
        S.Duck += M.Tactics.DuckSeconds;
        S.Covered += M.Tactics.CoveredSeconds;
        S.Repeek += M.Tactics.RepeekSeconds;
        S.Search += M.Tactics.SearchSeconds;
        S.Ducks += M.Tactics.Ducks;
        S.Repeeks += M.Tactics.Repeeks;
        if (M.Build.WeightClass == EWeightClass::Light)
        {
            ++S.Lights;
            S.LightsAlive += M.Alive();
        }
    }
    return Game;
}
} // namespace

int main(int argc, char** argv)
{
    std::vector<std::string> Args;
    std::string CsvPath, SeatPath, PrecisionPath;
    CanyonRecord::FRun Recording;
    int FirstFixture = 0;
    Recording.RecordCount = std::numeric_limits<int>::max();
    bool bQuiet = false, bBehavior = false, bMixedStarts = false;
    double MatchSeconds = 0.;
    for (int I = 1; I < argc; ++I)
    {
        const std::string S = argv[I];
        if (S.rfind("--csv=", 0) == 0) CsvPath = S.substr(6);
        else if (S.rfind("--precision-csv=", 0) == 0) PrecisionPath = S.substr(16);
        else if (S.rfind("--seat-csv=", 0) == 0) SeatPath = S.substr(11);
        else if (S.rfind("--record-dir=", 0) == 0) Recording.Directory = S.substr(13);
        else if (S.rfind("--record-count=", 0) == 0 || S.rfind("--fixture-start=", 0) == 0)
        {
            const std::string Tail = S.substr(S.find('=') + 1);
            char* End = nullptr;
            const long Value = std::strtol(Tail.c_str(), &End, 10);
            if (Tail.empty() || *End || Value < 0 || Value > std::numeric_limits<int>::max())
            { std::cerr << "Invalid fixture option " << S << '\n'; return 2; }
            if (S.rfind("--record-count=", 0) == 0) Recording.RecordCount = static_cast<int>(Value);
            else FirstFixture = static_cast<int>(Value);
        }
        else if (S == "--behavior") bBehavior = true;
        else if (S == "--quiet") bQuiet = true;
        else if (S == "--starts=mixed") bMixedStarts = true;
        else if (S.rfind("--seconds=", 0) == 0) MatchSeconds = std::atof(S.c_str() + 10);
        else Args.push_back(S);
    }
    if (Args.size() != 8)
    {
        std::fprintf(stderr, "usage: teacher_arena MAP GEOMETRY SIZES FIXTURES BASE_SEED THREADS SPEC_A SPEC_B [--csv=PATH] [--seat-csv=PATH] [--precision-csv=PATH] [--quiet] [--seconds=N] [--behavior] [--starts=mixed] [--record-dir=NEW_DIR] [--record-count=N] [--fixture-start=K]\n");
        return 2;
    }
    auto FingerprintInputs = [&]
    {
        std::vector<std::string> Assets;
        Assets.push_back(CanyonRecord::Asset("arena", Recording.Binary));
        Assets.push_back(CanyonRecord::Asset("map", Args[0]));
        Assets.push_back(CanyonRecord::Asset("geometry", Args[1]));
        for (int Side = 0; Side < 2; ++Side)
        {
            const std::string Value = Args[6 + Side].substr(0, Args[6 + Side].find('|'));
            const auto Colon = Value.find(':');
            const std::string Name = Value.substr(0, Colon);
            if (FSpec::IsNetwork(Name))
                Assets.push_back(CanyonRecord::Asset(Side ? "actor_b" : "actor_a", Name.substr(Name.find('=') + 1)));
            if (Colon != std::string::npos && Value.substr(Colon, 2) == ":@")
                Assets.push_back(CanyonRecord::Asset(Side ? "doctrine_b" : "doctrine_a", Value.substr(Colon + 2)));
        }
        return Assets;
    };
    if (!Recording.Directory.empty())
    {
        try
        {
            Recording.Binary = std::filesystem::exists("/proc/self/exe") ? std::filesystem::read_symlink("/proc/self/exe").string()
                                                                         : std::filesystem::absolute(argv[0]).string();
            Recording.Assets = FingerprintInputs();
        }
        catch (const std::exception& E) { std::cerr << E.what() << '\n'; return 1; }
    }
    FCanyonMap Map;
    if (!Map.LoadFromBinary(Args[0].c_str())) { std::fprintf(stderr, "cannot load map %s\n", Args[0].c_str()); return 1; }
    Map.Geometry = FCanyonGeometryDB::Load(Args[1].c_str());
    if ((bBehavior || !Recording.Directory.empty() || !SeatPath.empty() || !PrecisionPath.empty()) && !Map.Geometry) { std::fprintf(stderr, "cannot load geometry %s\n", Args[1].c_str()); return 1; }
    std::vector<int> Sizes;
    for (std::size_t Pos = 0; Pos <= Args[2].size();)
    {
        const std::size_t Comma = std::min(Args[2].find(',', Pos), Args[2].size());
        const int Size = std::atoi(Args[2].substr(Pos, Comma - Pos).c_str());
        if (Size < 1 || Size > kMaxTeamSize) { std::fprintf(stderr, "bad team size in %s\n", Args[2].c_str()); return 2; }
        Sizes.push_back(Size);
        Pos = Comma + 1;
    }
    const int Fixtures = std::atoi(Args[3].c_str());
    const uint64_t BaseSeed = std::strtoull(Args[4].c_str(), nullptr, 10);
    const int Threads = std::clamp(std::atoi(Args[5].c_str()), 1, 64);
    FSpec A, B;
    std::string Error;
    if (!A.Parse(Args[6], Error) || !B.Parse(Args[7], Error)) { std::fprintf(stderr, "%s\n", Error.c_str()); return 2; }
    if (Fixtures < 1) { std::fprintf(stderr, "FIXTURES must be positive\n"); return 2; }
    if (FirstFixture > std::numeric_limits<int>::max() - Fixtures)
    { std::cerr << "Fixture range too large\n"; return 2; }
    if (!Recording.Directory.empty())
    {
        const auto Sorted = [&] { auto Copy = Sizes; std::sort(Copy.begin(), Copy.end()); return Copy; }();
        if (std::adjacent_find(Sorted.begin(), Sorted.end()) != Sorted.end())
        { std::cerr << "Repeated team size in recording schedule\n"; return 2; }
        Recording.Map = Args[0]; Recording.Geometry = Args[1];
        Recording.SpecA = A.Text; Recording.SpecB = B.Text; Recording.BaseSeed = BaseSeed;
        Recording.MixedStarts = bMixedStarts;
        try
        {
            if (Recording.Assets != FingerprintInputs())
                throw std::runtime_error("a recorded input changed while loading this arena; rerun with stable files");
            if (!std::filesystem::create_directories(Recording.Directory))
                throw std::runtime_error("choose a new recording directory: " + Recording.Directory.string());
        }
        catch (const std::exception& E) { std::cerr << E.what() << '\n'; return 1; }
    }
    const auto& Pool = GetCanyonFitPool();

    struct FJob { int Size, Fixture, Slot; };
    std::vector<FJob> Jobs;
    for (int Size : Sizes)
        for (int F = FirstFixture; F < FirstFixture + Fixtures; ++F)
            for (int Slot = 0; Slot < 2; ++Slot) Jobs.push_back({Size, F, Slot});
    std::vector<FGame> Games(Jobs.size());
    std::atomic<std::size_t> Next{0};
    std::mutex ErrorMutex;
    std::string WorkerError;
    auto Work = [&]
    {
        for (;;)
        {
            const std::size_t I = Next.fetch_add(1);
            if (I >= Jobs.size()) return;
            const auto& J = Jobs[I];
            const bool Record = !Recording.Directory.empty() && J.Fixture - FirstFixture < Recording.RecordCount;
            try
            {
                Games[I] = Play(Map, Pool, A, B, J.Size, J.Fixture, J.Slot, BaseSeed, MatchSeconds, bBehavior,
                                !SeatPath.empty(), !PrecisionPath.empty(), bMixedStarts, Record ? &Recording : nullptr);
            }
            catch (const std::exception& E)
            {
                std::lock_guard<std::mutex> Lock(ErrorMutex);
                WorkerError = E.what();
                Next.store(Jobs.size());
                return;
            }
        }
    };
    std::vector<std::thread> Pool2;
    for (int K = 1; K < Threads; ++K) Pool2.emplace_back(Work);
    Work();
    for (auto& T : Pool2) T.join();

    if (!WorkerError.empty()) { std::cerr << WorkerError << '\n'; return 1; }
    if (bBehavior)
        for (std::size_t I = 0; I < Games.size(); I += 2)
            if (Games[I].FixtureHash != Games[I + 1].FixtureHash)
            { std::fprintf(stderr, "mirrored fixtures disagree on fits or spawns\n"); return 1; }
    if (!PrecisionPath.empty())
    {
        if (PrecisionPath == SeatPath || PrecisionPath == CsvPath)
        { std::cerr << "Precision CSV needs its own output path\n"; return 2; }
        std::ofstream Output(PrecisionPath);
        if (!Output) { std::cerr << "Cannot open precision CSV " << PrecisionPath << '\n'; return 1; }
        Output << "size,fixture,seed,slot_of_a,side,fixture_hash,seconds,eligible_seats,";
        FPoptartStats::WriteCsvHeader(Output);
        Output << '\n';
        for (const auto& G : Games) for (int Side = 0; Side < 2; ++Side)
        {
            Output << G.Size << ',' << G.Fixture << ',' << G.Seed << ',' << G.SlotOfA << ',' << Side << ','
                   << G.FixtureHash << ',' << G.Seconds << ',' << G.Precision->Eligible[Side] << ',';
            G.Precision->Team[Side].WriteCsvRow(Output);
            Output << '\n';
        }
        Output.close();
        if (!Output) { std::cerr << "Could not finish precision CSV " << PrecisionPath << '\n'; return 1; }
    }
    if (!SeatPath.empty())
    {
        if (SeatPath == CsvPath) { std::cerr << "Seat CSV needs its own output path\n"; return 2; }
        std::ofstream Seats(SeatPath);
        if (!Seats) { std::cerr << "Cannot open seat CSV " << SeatPath << '\n'; return 1; }
        Seats << "size,fixture,seed,fixture_hash,a_slot,seat,team,controller,fit_id,fit,class,jump_jets,precision_jump,team_result,alive,kills,damage,spot,friendly,seconds\n";
        const char* Classes[] = {"light", "medium", "heavy", "assault"};
        for (const auto& G : Games) for (const auto& M : G.Seats)
        {
            const int Controller = M.Team == G.SlotOfA ? 0 : 1;
            const auto& Fit = Pool.Builds[M.Fit];
            Seats << G.Size << ',' << G.Fixture << ',' << G.Seed << ',' << G.FixtureHash << ',' << G.SlotOfA << ','
                  << M.Seat << ',' << M.Team << ',' << (Controller ? 'B' : 'A') << ',' << M.Fit << ",\"";
            for (const char Ch : std::string_view(Fit.Name))
            {
                if (Ch == '"') Seats << '"';
                Seats << Ch;
            }
            Seats << "\"," << Classes[static_cast<int>(Fit.WeightClass)] << ',' << M.JumpJets << ',' << M.PrecisionJump << ','
                  << (G.Winner < 0 ? "draw" : Controller == G.Winner ? "win" : "loss") << ',' << M.Alive << ',' << M.Kills
                  << ',' << M.Damage << ',' << M.Spot << ',' << M.Friendly << ',' << G.Seconds << '\n';
        }
        Seats.close();
        if (!Seats) { std::cerr << "Could not finish seat CSV " << SeatPath << '\n'; return 1; }
    }
    if (!CsvPath.empty())
    {
        std::ofstream Csv(CsvPath);
        if (!Csv) { std::fprintf(stderr, "cannot open CSV %s\n", CsvPath.c_str()); return 1; }
        Csv << "size,fixture,seed,start,a_slot,result,seconds,a_alive,b_alive,a_damage,b_damage,a_friendly,b_friendly,a_lights,a_lights_alive,"
               "b_lights,b_lights_alive,a_spot,b_spot,a_focus,b_focus,a_duck_s,a_covered_s,a_repeek_s,a_search_s,a_ducks,a_repeeks,"
               "b_duck_s,b_covered_s,b_repeek_s,b_search_s,b_ducks,b_repeeks,a_ff_beam,a_ff_stream,a_ff_shell,a_ff_missile,a_ff_near_target,"
               "b_ff_beam,b_ff_stream,b_ff_shell,b_ff_missile,b_ff_near_target,a_blocked_s,b_blocked_s,spec_a,spec_b";
        if (bBehavior)
        {
            Csv << ",fixture_hash,time_limit_s,timeout,reached_duel,duel_s";
            FArenaBehaviorSide::Header(Csv, "a_");
            FArenaBehaviorSide::Header(Csv, "b_");
            Csv << ",a_rally_orders,a_press_orders,a_focus_orders,b_rally_orders,b_press_orders,b_focus_orders";
            for (const char Side : {'a', 'b'})
                for (const char* Name : {"hold_orders", "rally_ticks", "press_ticks", "hold_ticks", "focus_ticks"})
                    Csv << ',' << Side << '_' << Name;
        }
        Csv << '\n';
        for (const auto& G : Games)
        {
            const auto& X = G.Side[0];
            const auto& Y = G.Side[1];
            Csv << G.Size << ',' << G.Fixture << ',' << G.Seed << ',' << G.Start << ',' << G.SlotOfA << ','
                << (G.Winner == 0 ? "win" : G.Winner == 1 ? "loss" : "draw") << ',' << G.Seconds << ',' << X.Alive << ',' << Y.Alive << ','
                << X.Damage << ',' << Y.Damage << ',' << X.Friendly << ',' << Y.Friendly << ',' << X.Lights << ',' << X.LightsAlive << ','
                << Y.Lights << ',' << Y.LightsAlive << ',' << X.Spot << ',' << Y.Spot << ',' << X.Focus << ',' << Y.Focus << ','
                << X.Duck << ',' << X.Covered << ',' << X.Repeek << ',' << X.Search << ',' << X.Ducks << ',' << X.Repeeks << ','
                << Y.Duck << ',' << Y.Covered << ',' << Y.Repeek << ',' << Y.Search << ',' << Y.Ducks << ',' << Y.Repeeks << ','
                << X.FriendlyBy[0] << ',' << X.FriendlyBy[1] << ',' << X.FriendlyBy[2] << ',' << X.FriendlyBy[3] << ',' << X.FriendlyNearTarget << ','
                << Y.FriendlyBy[0] << ',' << Y.FriendlyBy[1] << ',' << Y.FriendlyBy[2] << ',' << Y.FriendlyBy[3] << ',' << Y.FriendlyNearTarget << ','
                << X.Blocked << ',' << Y.Blocked << ',' << '"' << A.Text << "\",\"" << B.Text << '"';
            if (bBehavior)
            {
                const double Limit = MatchSeconds > 0. ? MatchSeconds : (G.bClose ? 150. : 210.);
                Csv << ',' << G.FixtureHash << ',' << Limit << ',' << (X.Alive > 0 && Y.Alive > 0) << ',' << G.bDuel << ',' << G.DuelSeconds;
                G.Behavior[0].Write(Csv);
                G.Behavior[1].Write(Csv);
                Csv << ',' << X.RallyOrders << ',' << X.PressOrders << ',' << X.FocusOrders
                    << ',' << Y.RallyOrders << ',' << Y.PressOrders << ',' << Y.FocusOrders;
                for (const auto* Side : {&X, &Y})
                    Csv << ',' << Side->HoldOrders << ',' << Side->AppliedRally << ',' << Side->AppliedPress
                        << ',' << Side->AppliedHold << ',' << Side->AppliedFocus;
            }
            Csv << '\n';
        }
    }

    if (!bQuiet) std::printf("A = %s    B = %s    base seed %llu    %d fixtures x 2 games per size\n", A.Text.c_str(), B.Text.c_str(),
                             static_cast<unsigned long long>(BaseSeed), Fixtures);
    double AllMean = 0., AllVar = 0.;
    for (int Size : Sizes)
    {
        int W = 0, L = 0, Dr = 0, N = 0;
        FSide Sum[2];
        std::vector<double> PerFixture(static_cast<std::size_t>(Fixtures), 0.);
        double Seconds = 0.;
        for (const auto& G : Games)
        {
            if (G.Size != Size) continue;
            ++N;
            W += G.Winner == 0;
            L += G.Winner == 1;
            Dr += G.Winner < 0;
            PerFixture[static_cast<std::size_t>(G.Fixture - FirstFixture)] += 0.5 * (G.Winner == 0 ? 1. : G.Winner < 0 ? 0.5 : 0.);
            Seconds += G.Seconds;
            for (int S = 0; S < 2; ++S)
            {
                Sum[S].Alive += G.Side[S].Alive; Sum[S].Damage += G.Side[S].Damage; Sum[S].Friendly += G.Side[S].Friendly;
                Sum[S].Lights += G.Side[S].Lights; Sum[S].LightsAlive += G.Side[S].LightsAlive; Sum[S].Spot += G.Side[S].Spot;
                Sum[S].Duck += G.Side[S].Duck; Sum[S].Covered += G.Side[S].Covered; Sum[S].Repeek += G.Side[S].Repeek;
                Sum[S].Search += G.Side[S].Search; Sum[S].Ducks += G.Side[S].Ducks; Sum[S].Repeeks += G.Side[S].Repeeks;
            }
        }
        double Mean = 0., Var = 0.;
        for (double P : PerFixture) Mean += P;
        Mean /= Fixtures;
        for (double P : PerFixture) Var += (P - Mean) * (P - Mean);
        const double Se = Fixtures > 1 ? std::sqrt(Var / (Fixtures - 1) / Fixtures) : 0.;
        AllMean += Mean;
        AllVar += Se * Se;
        std::printf("%2dv%-2d  A score %.3f +- %.3f  (%d-%d-%d)  alive %.2f : %.2f  damage %.0f : %.0f  lights alive %.2f : %.2f  "
                    "ff %.0f : %.0f  t %.0fs\n",
                    Size, Size, Mean, Se, W, L, Dr, static_cast<double>(Sum[0].Alive) / N, static_cast<double>(Sum[1].Alive) / N,
                    Sum[0].Damage / N, Sum[1].Damage / N, static_cast<double>(Sum[0].LightsAlive) / std::max(1, Sum[0].Lights),
                    static_cast<double>(Sum[1].LightsAlive) / std::max(1, Sum[1].Lights), Sum[0].Friendly / N, Sum[1].Friendly / N, Seconds / N);
        if (!bQuiet)
            std::printf("       tactics per mech-match  A: hide %.1fs (%.1f ducks) repeek %.1fs search %.1fs   B: hide %.1fs (%.1f ducks) "
                        "repeek %.1fs search %.1fs\n",
                        (Sum[0].Duck + Sum[0].Covered) / (N * Size), static_cast<double>(Sum[0].Ducks) / (N * Size), Sum[0].Repeek / (N * Size),
                        Sum[0].Search / (N * Size), (Sum[1].Duck + Sum[1].Covered) / (N * Size), static_cast<double>(Sum[1].Ducks) / (N * Size),
                        Sum[1].Repeek / (N * Size), Sum[1].Search / (N * Size));
    }
    std::printf("ALL    A score %.3f +- %.3f\n", AllMean / Sizes.size(), std::sqrt(AllVar) / Sizes.size());
    return 0;
}
