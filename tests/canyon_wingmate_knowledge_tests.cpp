// Human-knowledge contract for the 2v2 wingmate controller (CanyonWingmate.h, CanyonWingmateRidge.h): a pilot decides only from what a
// human in its seat could know.
//
//   1. Hidden enemy truth. Each scenario runs twice with the same team-0 knowledge (tracks, sight, radio) but different truth: an
//      enemy no team-0 pilot sees stands elsewhere with another pose and motion, and every enemy has other heat, weapon cycles, jet
//      fuel, damage and awareness (what it sees, tracks, selects, locks). Team 0's trace must be identical, no terrain or floor query
//      may touch an unseen enemy's real position, and the live per-muzzle lane is asked only for a target in sight.
//   2. Hidden deaths. An enemy seen until just before it dies out of sight leaves the trace identical to one that lives (the public
//      count alone does not name it). Controls: a witnessed destruction, the bot wingmate's radio call, and the scoreboard leaving no
//      doubt each make the pilot drop it; without the radio the wingmate's call is not heard.
//   3. The wingmate's plan and position. Without the radio a pilot never hears its wingmate's running maneuver, and a wingmate
//      outside its cockpit view has no known position.
//
//   g++ -std=c++20 -O2 -Wall -Wextra -ISource/MechPrototype tests/canyon_wingmate_knowledge_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_wingmate_knowledge_tests
//   /tmp/canyon_wingmate_knowledge_tests [MAP GEOMETRY]   (run from the project root: the default map and geometry paths are relative)
//
// Engine-free and deterministic, on the maneuver tests' layout (metres from an open walkable origin, north +Y): wingmate W (seat 0)
// at (30, 20), the pilot under test S (seat 1) at the origin facing north, target E (seat 2) at (0, 300), second enemy X (seat 3) at
// (-150, 50). Sight comes from synthetic walls; S moves with a kinematic integrator under FController::Steer. The enemy seats are
// human seats so only team 0 decides and queries.
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <regex>
#include <string>
#include <vector>

#include "CanyonWingmate.h"
#include "CanyonWingmateRidge.h"

using namespace CanyonAI2017;
namespace WM = CanyonWingmate;

namespace
{
int Failures = 0, Checks = 0;

void Check(bool bOk, const char* What)
{
    ++Checks;
    if (bOk) return;
    ++Failures;
    std::printf("  FAIL: %s\n", What);
}

struct FWall
{
    double X0, Y0, X1, Y1; // metres from the origin
};

bool Crosses(const FWall& W, FVec Origin, FVec A, FVec B)
{
    const auto Cross = [](double Ax, double Ay, double Bx, double By) { return Ax * By - Ay * Bx; };
    const double X0 = Origin.X + W.X0 * 100., Y0 = Origin.Y + W.Y0 * 100., X1 = Origin.X + W.X1 * 100., Y1 = Origin.Y + W.Y1 * 100.;
    const double Rx = B.X - A.X, Ry = B.Y - A.Y, Sx = X1 - X0, Sy = Y1 - Y0;
    const double Den = Cross(Rx, Ry, Sx, Sy);
    if (std::abs(Den) < 1.e-9) return false;
    const double Qx = X0 - A.X, Qy = Y0 - A.Y;
    const double T = Cross(Qx, Qy, Sx, Sy) / Den, U = Cross(Qx, Qy, Rx, Ry) / Den;
    return T > 0. && T < 1. && U >= 0. && U <= 1.;
}

// What a scenario's perception can set for one frame.
struct FWorld
{
    FCanyonArenaSim& Sim;
    double Clock;
    std::array<FVec, 4> Believed; // where each seat started (and, for enemies, where team 0 believes they stand)
    FCanyonMech& Mech(int Seat) { return Sim.GetMechsMutable()[static_cast<std::size_t>(Seat)]; }
    // Pilot Viewer tracks enemy J at its believed position, last sampled at SeenAt (seconds), in sight now or not.
    void Track(int Viewer, int J, double SeenAt, bool bSees)
    {
        auto& M = Mech(Viewer);
        M.DelayedEnemyPos[static_cast<std::size_t>(J)] = Believed[static_cast<std::size_t>(J)];
        M.LastEnemySeenTime[static_cast<std::size_t>(J)] = SeenAt;
        M.EnemySeenDirect[static_cast<std::size_t>(J)] = bSees;
    }
};

struct FScenario
{
    const char* Name = "";
    std::vector<FWall> Walls;
    double Seconds = 8.;
    bool bRadioOff = false;
    bool bScoreboard = false;
    double ClockLeft = 40.;
    std::array<int, 2> Alive{2, 2};
    double HullS = 1., HullW = 1., HeatS = 0.;
    double WingX = 30., WingY = 20.;
    bool bMoveW = false;
    bool bXDown = false; // X destroyed before the start
    std::function<void(FWorld&)> Perceive;
    std::vector<const char*> MustStart; // substrings of one of S's maneuver start records
};

struct FVariant
{
    bool bHiddenTruth = false; // unseen enemies elsewhere; enemy internals and awareness changed
    double KillXAt = -1.;      // X destroyed at this time
    std::function<void(FWorld&)> After; // extra perception after the scenario's (controls)
};

struct FLeaks
{
    int Point = 0, Lane = 0;
    std::vector<std::string> OpposingCockpit;
};

struct FContextData
{
    const FCanyonMap* Map = nullptr;
    FVec Origin{};
    int Fit = -1;
};

// The hidden spots unseen enemies move to in the hidden-truth variant: far from every believed position and candidate point.
FVec HiddenSpot(const FContextData& Ctx, int J)
{
    FVec P = Ctx.Origin + (J == 2 ? FVec{12000., 15000., 0.} : FVec{-12000., 20000., 0.});
    P.Z = Ctx.Map->FloorHeightCm(P.X, P.Y);
    return P;
}

std::string Normalize(const std::string& Line)
{
    // Referee fields (true enemy losses, the end-of-match alive counts) are measurements, not knowledge.
    static const std::regex Referee("\"(enemy_hp_lost|enemy_down)\":[-0-9.]+|\"alive\":\\[[0-9]+,[0-9]+\\]");
    return std::regex_replace(Line, Referee, "#");
}

std::vector<std::string> Run(const FScenario& Sc, const FVariant& V, const FContextData& Ctx, FLeaks& Leaks)
{
    const FCanyonMap& Map = *Ctx.Map;
    const auto At = [&](double Xm, double Ym)
    {
        FVec P = Ctx.Origin + FVec{Xm * 100., Ym * 100., 0.};
        P.Z = Map.FloorHeightCm(P.X, P.Y);
        return P;
    };
    FCanyonArenaSim Sim(&Map, 7);
    std::vector<int> Builds(4, Ctx.Fit);
    Sim.ResetMatch(2, true, &Builds);
    auto& Mechs = Sim.GetMechsMutable();
    const std::array<FVec, 4> Start{At(Sc.WingX, Sc.WingY), At(0., 0.), At(0., 300.), At(-150., 50.)};
    for (int I = 0; I < 4; ++I)
    {
        auto& M = Mechs[static_cast<std::size_t>(I)];
        M.Position = Start[static_cast<std::size_t>(I)];
        M.LegYaw = I < 2 ? 90. : -90.;
        M.TorsoYaw = 0.f;
        M.Speed = 0.;
        M.bGrounded = true;
        M.SelectedEnemyIdx = M.NavigationContact = M.SharedSelection = -1;
        M.EnemySeenDirect = {};
        M.EnemySpottedByAlly = {};
        M.LastEnemySeenTime.fill(-100.);
    }
    Sim.RememberFriendlySpawns(); // the deliberately placed starting locations are public to this team
    auto& S = Mechs[1];
    auto& W = Mechs[0];
    while (S.Damage.GetStructureFraction(ERegion::Hull) > Sc.HullS + 1.e-3) S.Damage.ApplyDamage(ERegion::Hull, 2.f);
    while (W.Damage.GetStructureFraction(ERegion::Hull) > Sc.HullW + 1.e-3) W.Damage.ApplyDamage(ERegion::Hull, 2.f);
    S.Arsenal.Heat = Sc.HeatS * S.HeatSinks().Capacity;
    if (Sc.bXDown)
        while (!Mechs[3].Damage.IsMechDestroyed()) Mechs[3].Damage.ApplyDamage(ERegion::Hull, 1.e4);
    if (Sc.bRadioOff) Sim.TeamComms[0] = ECanyonComms::Off;
    if (V.bHiddenTruth)
        for (int J = 2; J < 4; ++J)
            if (Mechs[static_cast<std::size_t>(J)].Alive()) Mechs[static_cast<std::size_t>(J)].Damage.ApplyDamage(ERegion::Hull, 30.f);

    const auto ClearWalls = [&](FVec From, FVec To)
    {
        for (const auto& Wall : Sc.Walls)
            if (Crosses(Wall, Ctx.Origin, From, To)) return false;
        return true;
    };
    std::array<bool, 4> bHidden{};
    const auto Touch = [&](FVec P)
    {
        for (int J = 2; J < 4; ++J)
            if (bHidden[static_cast<std::size_t>(J)] && Length2D(P - Mechs[static_cast<std::size_t>(J)].Position) < 300.) ++Leaks.Point;
    };
    Sim.LiveTerrainSight = ClearWalls;
    Sim.LiveDirectFireLane = [&](int Shooter, int Mount, int Target)
    {
        const auto& M = Mechs[static_cast<std::size_t>(Shooter)];
        if (M.Team == 0 && !M.EnemySeenDirect[static_cast<std::size_t>(Target)]) ++Leaks.Lane;
        const FVec From = M.Position + FVec{0., 0., 0.9 * (M.Eye().Z - M.Position.Z)};
        (void)Mount;
        return ClearWalls(From, Mechs[static_cast<std::size_t>(Target)].RegionCenter(ERegion::Hull));
    };
    WM::FGeometry Geometry;
    Geometry.Clear = [&](FVec From, FVec To)
    {
        Touch(From);
        Touch(To);
        return ClearWalls(From, To);
    };
    Geometry.Floor = [&](FVec Near, FVec& Floor)
    {
        Touch(Near);
        Floor = {Near.X, Near.Y, Map.FloorHeightCm(Near.X, Near.Y)};
        return true;
    };
    Geometry.Muzzle = [&](int Seat, int Mount, FVec& Out)
    {
        const auto& M = Mechs[static_cast<std::size_t>(Seat)];
        if (!M.Arsenal.MountedWeapon(Mount)) return false;
        Out = M.Position + FVec{0., 0., 0.9 * (M.Eye().Z - M.Position.Z)};
        return true;
    };
    // As the live adapter builds it (RangeCanyonPilot.cpp): the pilot's known threats screen each floor, then the ridge chooser.
    Geometry.FindRidge = [&, Clear = Geometry.Clear, Floor = Geometry.Floor, Muzzle = Geometry.Muzzle](int Seat, int Target, WM::FRidgeSite& Site)
    {
        CanyonWingmateRidge::FRidgeGeometry Live;
        Live.Clear = Clear;
        const auto& Pilot = Mechs[static_cast<std::size_t>(Seat)];
        const auto Threats = Sim.KnownThreats(Pilot);
        const double EyeHeight = Pilot.Eye().Z - Pilot.Position.Z;
        Live.Floor = [&](FVec Near, FVec& Ground)
        {
            if (!Floor(Near, Ground)) return false;
            for (int K = 0; K < Threats.Count; ++K)
                if (Clear(Threats.Eye[static_cast<std::size_t>(K)], Ground + FVec{0., 0., EyeHeight})) return false;
            return true;
        };
        Live.Muzzle = [&](int Mount, FVec& Position) { return Muzzle(Seat, Mount, Position); };
        const auto Ridge = CanyonWingmateRidge::ChooseRidgeSpot(Sim, Seat, Target, CanyonWingmateRidge::FRidgeConfig::Windows(), Live);
        if (!Ridge.bFound) return false;
        Site.Floor = Ridge.Best.Ground;
        Site.Rise = Ridge.Best.RiseCm;
        return true;
    };

    std::vector<std::string> Trace;
    WM::FController Controller;
    std::vector<WM::FSeatLive> Live(4);
    Live[2].bBot = Live[3].bBot = false;
    WM::FHeaderInfo Info;
    Info.Pilots = {"fixture", "fixture"};
    double Clock = 0.;
    const auto Perceive = [&]()
    {
        for (int I = 0; I < 2; ++I)
        {
            auto& M = Mechs[static_cast<std::size_t>(I)];
            M.EnemySeenDirect = {};
            M.EnemySpottedByAlly = {};
            M.SensorContact = {};
            M.LastEnemySeenTime.fill(-100.);
            M.SelectedEnemyIdx = M.NavigationContact = M.SharedSelection = -1;
        }
        FWorld World{Sim, Clock, Start};
        if (Sc.Perceive) Sc.Perceive(World);
        if (V.After) V.After(World);
        // Truth for this frame. An enemy team 0 sees stands where it is seen; an unseen one may stand elsewhere.
        for (int J = 2; J < 4; ++J)
        {
            auto& E = Mechs[static_cast<std::size_t>(J)];
            const std::size_t U = static_cast<std::size_t>(J);
            const bool bSeen = S.EnemySeenDirect[U] || W.EnemySeenDirect[U] || S.EnemySpottedByAlly[U] || W.EnemySpottedByAlly[U];
            bHidden[U] = V.bHiddenTruth && !bSeen && E.Alive();
            E.Position = bHidden[U] ? HiddenSpot(Ctx, J) : Start[U];
            if (!V.bHiddenTruth) continue;
            E.Arsenal.Heat = 0.91 * E.HeatSinks().Capacity;
            for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
                E.Arsenal.Cycles[static_cast<std::size_t>(Mount)].ReadyAt = Clock + 3.3;
            E.JetFuel = 0.07;
            for (int Seat = 0; Seat < 2; ++Seat)
            {
                E.EnemySeenDirect[static_cast<std::size_t>(Seat)] = true;
                E.SensorContact[static_cast<std::size_t>(Seat)] = true;
                E.LastEnemySeenTime[static_cast<std::size_t>(Seat)] = Clock;
                E.DelayedEnemyPos[static_cast<std::size_t>(Seat)] = Mechs[static_cast<std::size_t>(Seat)].Position;
            }
            E.SelectedEnemyIdx = E.NavigationContact = E.SharedSelection = E.LockedEnemyIdx = 1;
            E.MissileLockFraction = 1.;
            if (bHidden[U])
            {
                E.LegYaw = 17.;
                E.TorsoYaw = 55.f;
                E.Pitch = -9.;
                E.Speed = 1650.;
                E.bGrounded = false;
            }
        }
    };
    Perceive();
    Controller.Configure(Sim, {true, false}, true, Geometry, [&](const std::string& Line) {
        // The two opposing human seats now have their own recorder stream. Verify
        // that it changes in the counterfactual, while keeping every team-0 record.
        if (Line.find(R"("k":"human_view")") != std::string::npos &&
            (Line.find(R"("seat":2,)") != std::string::npos || Line.find(R"("seat":3,)") != std::string::npos))
            Leaks.OpposingCockpit.push_back(Line);
        else Trace.push_back(Normalize(Line));
    }, Info, Live);
    Controller.SetBaseIntent(1, "work_firing_lane");
    Controller.SetBaseIntent(0, "work_firing_lane");

    std::vector<FTacticalAction> Acts(4);
    std::vector<FTacticalAction*> ActPointers{&Acts[0], &Acts[1], nullptr, nullptr};
    constexpr double Dt = 1. / 30.;
    bool bKilled = false;
    while (Clock < Sc.Seconds)
    {
        Clock += Dt;
        Sim.SetLiveClock(Clock);
        for (auto& M : Mechs) M.Arsenal.Time = Clock;
        if (V.KillXAt >= 0. && Clock >= V.KillXAt && !bKilled)
        {
            while (!Mechs[3].Damage.IsMechDestroyed()) Mechs[3].Damage.ApplyDamage(ERegion::Hull, 1.e4);
            bKilled = true;
        }
        if (Sc.bScoreboard)
        {
            WM::FMatchPublic Public;
            Public.SecondsLeft = std::max(0., Sc.ClockLeft - Clock);
            Public.Alive = Sc.Alive;
            if (bKilled) --Public.Alive[1];
            Controller.SetMatch(Public);
        }
        Perceive();
        for (int Seat = 0; Seat < 2; ++Seat)
        {
            MechBot::FCommand Command{};
            const bool bDrove = Controller.Steer(Seat, Command, Clock);
            auto& M = Mechs[static_cast<std::size_t>(Seat)];
            if (bDrove && (Seat == 1 || Sc.bMoveW))
            {
                M.LegYaw += std::clamp(static_cast<double>(Command.Steer), -1., 1.) * 90. * Dt;
                M.Position = M.Position + Direction(M.LegYaw, 0.) * (static_cast<double>(Command.Drive) * 1200. * Dt);
                M.Position.Z = Map.FloorHeightCm(M.Position.X, M.Position.Y);
            }
            if (Controller.TickDue(Seat, Clock))
            {
                WM::FMotorFrame Frame;
                Frame.Final = Command;
                Frame.bManeuver = bDrove;
                Frame.Position = M.Position;
                Frame.LegYaw = M.LegYaw;
                Controller.NoteMotor(Seat, Frame, Clock);
            }
        }
        Controller.Update(Clock, ActPointers);
    }
    Controller.Finish(Clock, -2, "finish");
    return Trace;
}

bool HasLine(const std::vector<std::string>& Trace, const std::vector<const char*>& Parts)
{
    for (const auto& Line : Trace)
    {
        bool bAll = true;
        for (const char* Part : Parts) bAll &= Line.find(Part) != std::string::npos;
        if (bAll) return true;
    }
    return false;
}

std::vector<std::string> SeatLines(const std::vector<std::string>& Trace, int Seat)
{
    const std::string Key = "\"seat\":" + std::to_string(Seat) + ",";
    std::vector<std::string> Out;
    for (const auto& Line : Trace)
        if (Line.find("\"k\":\"header\"") == std::string::npos && Line.find(Key) != std::string::npos) Out.push_back(Line);
    return Out;
}

// S's last decision record.
std::string LastDecision(const std::vector<std::string>& Trace)
{
    std::string Last;
    for (const auto& Line : Trace)
        if (Line.find("\"k\":\"decision\"") != std::string::npos && Line.find("\"seat\":1,") != std::string::npos) Last = Line;
    return Last;
}

// Whether S's decision still counts enemy seat J (its ally_lanes object lists every enemy the pilot counts).
bool CountsEnemy(const std::string& Decision, int J)
{
    const auto At = Decision.find("\"ally_lanes\":{");
    if (At == std::string::npos) return false;
    const auto End = Decision.find('}', At);
    return Decision.substr(At, End - At).find("\"" + std::to_string(J) + "\":") != std::string::npos;
}

bool Same(const char* What, const std::vector<std::string>& A, const std::vector<std::string>& B)
{
    if (A == B) return true;
    std::printf("  %s: traces differ (%zu vs %zu lines)\n", What, A.size(), B.size());
    for (std::size_t I = 0; I < std::max(A.size(), B.size()); ++I)
    {
        const std::string Ai = I < A.size() ? A[I] : "<none>", Bi = I < B.size() ? B[I] : "<none>";
        if (Ai == Bi) continue;
        std::printf("    first difference at line %zu:\n    A %s\n    B %s\n", I, Ai.c_str(), Bi.c_str());
        break;
    }
    return false;
}

bool FindOpenOrigin(const FCanyonMap& Map, FVec& Origin)
{
    const auto Open = [&](FVec O)
    {
        if (!Map.IsWalkable(O.X, O.Y)) return false;
        for (int K = 0; K < 24; ++K)
            for (const double R : {800., 1200., 1500., 2000., 2500., 3000., 4000., 6000.})
            {
                const FVec P = O + Direction(K * 15., 0.) * R;
                if (!Map.IsWalkable(P.X, P.Y) || !Map.IsWalkLineClear(O, P, 230.)) return false;
            }
        return true;
    };
    const FVec Theta = Map.ThetaObjective();
    for (int Ring = 0; Ring < 120; ++Ring)
    {
        const int Steps = 8 * std::max(1, Ring);
        for (int K = 0; K < Steps; ++K)
        {
            const FVec P = Theta + Direction(360. * K / Steps, 0.) * (2000. * Ring);
            if (Open(P)) { Origin = P; return true; }
        }
    }
    return false;
}

const FWall kWallS{-5., 10., 3., 10.};       // hides E from S
const FWall kCoverWall{10., -15., 10., 15.}; // cover east of S from X

std::vector<FScenario> HiddenTruthScenarios()
{
    std::vector<FScenario> All;
    {
        FScenario F;
        F.Name = "step trade on a target nobody on the team sees";
        F.Walls = {kWallS};
        F.Perceive = [](FWorld& Wd) {
            Wd.Track(1, 2, Wd.Clock - 0.5, false);
            Wd.Mech(1).NavigationContact = 2;
            Wd.Track(1, 3, Wd.Clock, true);
            Wd.Track(0, 2, Wd.Clock - 0.5, false);
            Wd.Track(0, 3, Wd.Clock, true);
        };
        F.MustStart = {"\"name\":\"trade\""};
        All.push_back(F);
    }
    {
        FScenario F;
        F.Name = "in-place trade on a visible target with an unseen second enemy";
        F.Perceive = [](FWorld& Wd) {
            Wd.Track(1, 2, Wd.Clock, true);
            Wd.Mech(1).NavigationContact = Wd.Mech(1).SelectedEnemyIdx = 2;
            Wd.Track(1, 3, Wd.Clock - 1., false);
            Wd.Track(0, 2, Wd.Clock, true);
            Wd.Track(0, 3, Wd.Clock - 1., false);
        };
        F.MustStart = {"\"name\":\"trade\"", "\"in_place\":1"};
        All.push_back(F);
    }
    {
        FScenario F;
        F.Name = "cool cover from a remembered threat, both enemies unseen";
        F.Walls = {kCoverWall};
        F.HeatS = 0.8;
        F.Seconds = 10.;
        F.Perceive = [](FWorld& Wd) {
            Wd.Track(1, 3, Wd.Clock - 0.3, false);
            Wd.Track(0, 2, Wd.Clock - 0.5, false);
            Wd.Track(0, 3, Wd.Clock - 0.3, false);
        };
        F.MustStart = {"\"name\":\"cool_cover\""};
        All.push_back(F);
    }
    {
        FScenario F;
        F.Name = "crossfire on the wingmate's published target, second enemy unseen";
        F.Walls = {kWallS};
        F.Perceive = [](FWorld& Wd) {
            Wd.Track(1, 2, Wd.Clock - 5., false);
            Wd.Mech(1).NavigationContact = 2;
            Wd.Track(0, 2, Wd.Clock, true);
            Wd.Mech(0).SharedSelection = Wd.Mech(0).SelectedEnemyIdx = 2;
            Wd.Track(0, 3, Wd.Clock - 2., false);
        };
        F.MustStart = {"\"name\":\"crossfire\""};
        All.push_back(F);
    }
    {
        FScenario F;
        F.Name = "late numbers-lead hold with no contact at all";
        F.bScoreboard = true;
        F.Alive = {2, 1};
        F.bXDown = true;
        F.HullS = 0.42;
        F.WingX = -60.;
        F.WingY = 0.;
        F.bMoveW = true;
        F.MustStart = {"\"name\":\"late_hold\""};
        All.push_back(F);
    }
    return All;
}

void TestHiddenTruth(const FContextData& Ctx)
{
    for (const auto& Sc : HiddenTruthScenarios())
    {
        std::printf("hidden truth: %s\n", Sc.Name);
        FLeaks LeaksA, LeaksB;
        const auto A = Run(Sc, FVariant{}, Ctx, LeaksA);
        FVariant Hidden;
        Hidden.bHiddenTruth = true;
        const auto B = Run(Sc, Hidden, Ctx, LeaksB);
        std::vector<const char*> Start{"\"phase\":\"start\"", "\"seat\":1,"};
        Start.insert(Start.end(), Sc.MustStart.begin(), Sc.MustStart.end());
        Check(HasLine(A, Start), "the scenario's maneuver starts (the fixture is not vacuous)");
        Check(!LeaksA.OpposingCockpit.empty() && LeaksA.OpposingCockpit != LeaksB.OpposingCockpit,
              "the opposing cockpits record their own changed observations");
        Check(Same("hidden truth", A, B), "team 0's trace is identical under different hidden enemy truth");
        Check(LeaksB.Point == 0, "no terrain or floor query touches an unseen enemy's real position");
        Check(LeaksA.Lane == 0 && LeaksB.Lane == 0, "the live muzzle lane is asked only for a target in sight");
        if (LeaksB.Point || LeaksA.Lane || LeaksB.Lane)
            std::printf("    leaks: %d hidden-position queries, %d unseen lane queries\n", LeaksB.Point, LeaksA.Lane + LeaksB.Lane);
    }
}

// X is seen by both pilots until 1.9 s, then neither sees it; it dies (or not) at 2.0 s. E was seen once at 0.2 s and only remembered.
FScenario DeathScenario(bool bRadioOff = false)
{
    FScenario F;
    F.Name = "death";
    F.Seconds = 7.;
    F.bRadioOff = bRadioOff;
    F.Perceive = [](FWorld& Wd) {
        const bool bSight = Wd.Clock < 1.9;
        for (int Viewer = 0; Viewer < 2; ++Viewer)
        {
            Wd.Track(Viewer, 3, bSight ? Wd.Clock : 1.9, bSight);
            if (Wd.Clock >= 0.2) Wd.Track(Viewer, 2, 0.2, false);
        }
    };
    return F;
}

void TestHiddenDeaths(const FContextData& Ctx)
{
    FLeaks Leaks;
    std::printf("hidden death: an enemy seen until 0.1 s before it dies out of sight\n");
    {
        FVariant Dies;
        Dies.KillXAt = 2.0;
        const auto Alive = Run(DeathScenario(), FVariant{}, Ctx, Leaks);
        const auto Dead = Run(DeathScenario(), Dies, Ctx, Leaks);
        Check(Same("hidden death", Alive, Dead), "the trace is identical whether the unseen enemy died or lives");
        Check(CountsEnemy(LastDecision(Dead), 3), "the pilot still counts the enemy it did not see die");
    }
    std::printf("hidden death controls: witnessed, radio call, scoreboard\n");
    {
        FVariant Witnessed;
        Witnessed.KillXAt = 2.0;
        Witnessed.After = [](FWorld& Wd) { if (Wd.Clock >= 2.0) Wd.Mech(1).WitnessedDestruction[3] = true; };
        const auto T = Run(DeathScenario(), Witnessed, Ctx, Leaks);
        Check(!CountsEnemy(LastDecision(T), 3) && CountsEnemy(LastDecision(T), 2), "a witnessed destruction drops that enemy only");
    }
    for (const bool bRadioOff : {false, true})
    {
        FVariant Called;
        Called.KillXAt = 2.0;
        Called.After = [](FWorld& Wd) { if (Wd.Clock >= 2.0) Wd.Mech(0).WitnessedDestruction[3] = true; };
        const auto T = Run(DeathScenario(bRadioOff), Called, Ctx, Leaks);
        Check(CountsEnemy(LastDecision(T), 3) == bRadioOff,
              bRadioOff ? "without the radio the wingmate's kill is not heard" : "the bot wingmate's kill call drops the enemy");
    }
    {
        // A fresh sight of E after the count fell accounts for the only survivor, so X must be the one down.
        FVariant Deduced;
        Deduced.KillXAt = 2.0;
        Deduced.After = [](FWorld& Wd) { if (Wd.Clock >= 3.0) Wd.Track(1, 2, Wd.Clock, true); };
        const auto T = Run(DeathScenario(), Deduced, Ctx, Leaks);
        Check(!CountsEnemy(LastDecision(T), 3) && CountsEnemy(LastDecision(T), 2), "the scoreboard leaves no doubt once E is seen alive after the drop");
        FVariant Early;
        Early.KillXAt = 2.0;
        Early.After = [](FWorld& Wd) { if (Wd.Clock >= 1.0 && Wd.Clock < 1.5) Wd.Track(1, 2, Wd.Clock, true); };
        const auto U = Run(DeathScenario(), Early, Ctx, Leaks);
        Check(CountsEnemy(LastDecision(U), 3), "a sight of E before the drop proves nothing about which enemy died");
    }
    {
        FVariant Missed;
        Missed.KillXAt = 2.0;
        Missed.After = [](FWorld& Wd) {
            Wd.Mech(1).Arsenal.Shutdown = Wd.Clock >= 1.9 && Wd.Clock < 4.;
            if (Wd.Clock >= 2.) Wd.Mech(0).WitnessedDestruction[3] = true;
        };
        const auto T = Run(DeathScenario(), Missed, Ctx, Leaks);
        Check(CountsEnemy(LastDecision(T), 3), "after restarting, S still counts the enemy whose named destruction it missed");
    }
    Check(Leaks.Lane == 0, "no unseen lane queries in the death runs");
}

// At seven survivors the scoreboard cannot distinguish which unlisted ally died behind S.
// S previously received its partner's position through the ordinary bot voice channel.
void TestHiddenFriendlyDeath(const FContextData& Ctx)
{
    constexpr int TeamSize = 8, Viewer = 7, Partner = 6, Other = 5;
    const auto RunWithdrawal = [&](int Destroyed)
    {
        FCanyonArenaSim Sim(Ctx.Map, 802);
        const std::vector<int> Fits(2 * TeamSize, Ctx.Fit);
        Sim.ResetMatch(TeamSize, true, &Fits, MechBot::FSkill::Elite());
        auto& Mechs = Sim.GetMechsMutable();
        auto& Self = Mechs[Viewer];
        Self.Position = Ctx.Map->FindNearestWalkable(47211.88, 23987.20);
        Self.LegYaw = Self.TorsoYaw = Self.Pitch = 0.;
        for (auto& M : Mechs)
        {
            M.ResetDirectSight();
            M.SensorContact.fill(false);
            M.EnemySpottedByAlly.fill(false);
            M.LastEnemySeenTime.fill(-100.);
            M.SharedSelection = M.NavigationContact = M.SelectedEnemyIdx = -1;
            if (M.Index == Viewer || M.Team != Self.Team) continue;
            M.Position = Ctx.Map->FindNearestWalkable(Self.Position.X - 25000., Self.Position.Y + 100. * (M.Index % 3));
            M.LegYaw = 180.;
            M.TorsoYaw = M.Pitch = 0.;
        }
        while (Self.Damage.GetStructureFraction(ERegion::Hull) > .25)
            Self.Damage.ApplyDamage(ERegion::Hull, 2.f);

        Sim.RememberFriendlySpawns();
        Sim.TeamComms[0] = ECanyonComms::Callouts;
        std::vector<WM::FSeatLive> Live(Mechs.size());
        for (auto& Seat : Live) Seat.bBot = false;
        Live[Viewer].bBot = Live[Partner].bBot = true;
        WM::FController Controller;
        Controller.Configure(Sim, {true, false}, true, {}, [](const std::string&) {}, {}, Live);
        std::vector<FTacticalAction> Actions(Mechs.size());
        std::vector<FTacticalAction*> ActPointers(Mechs.size());
        ActPointers[Viewer] = &Actions[Viewer];
        ActPointers[Partner] = &Actions[Partner];

        Sim.SetLiveClock(10.);
        Sim.BroadcastCallouts(1u << Partner, 1u << Viewer);
        Self.LastEnemySeenTime[TeamSize] = 10.;
        Self.DelayedEnemyPos[TeamSize] = Self.Position + FVec{30000., 0., 0.};
        Controller.SetMatch({99., {TeamSize, TeamSize}, 10.});
        Controller.Update(10., ActPointers);
        Check(Controller.Active(Viewer) == WM::EOption::Withdraw, "a hurt pilot starts its withdrawal on a genuine position report");

        while (Mechs[Destroyed].Alive()) Mechs[Destroyed].Damage.ApplyDamage(ERegion::Hull, 4000.f);
        Sim.SetLiveClock(10.6);
        Controller.SetMatch({98., {TeamSize - 1, TeamSize}, 10.6});
        Controller.Update(10.6, ActPointers);
        return Controller.Active(Viewer);
    };
    const auto PartnerDown = RunWithdrawal(Partner), OtherDown = RunWithdrawal(Other);
    Check(PartnerDown == WM::EOption::Withdraw && OtherDown == WM::EOption::Withdraw,
          "the same seven-survivor scoreboard preserves the withdrawal in both offscreen casualty worlds");
}

// W at (0, 260) in S's forward view (or out of it at (-260, 0)); W hurt to 0.2 and S to 0.3, both wanting to withdraw to the other. The
// variants differ only in what W knows (X in sight or nothing), which decides whether W runs its own withdrawal.
void TestWingmatePlan(const FContextData& Ctx)
{
    std::printf("wingmate plan and position\n");
    const auto Scenario = [](bool bRadioOff, bool bWingSeesX, double WingX, double WingY)
    {
        FScenario F;
        F.Name = "plan";
        F.Seconds = 4.;
        F.bRadioOff = bRadioOff;
        F.HullS = 0.3;
        F.HullW = 0.2;
        F.WingX = WingX;
        F.WingY = WingY;
        F.Perceive = [bWingSeesX](FWorld& Wd) {
            Wd.Track(1, 3, Wd.Clock, true);
            if (bWingSeesX) Wd.Track(0, 3, Wd.Clock, true);
        };
        return F;
    };
    FLeaks Leaks;
    const auto On = Run(Scenario(false, true, 0., 260.), FVariant{}, Ctx, Leaks);
    Check(HasLine(On, {"\"k\":\"maneuver\"", "\"phase\":\"start\"", "\"seat\":0,", "\"name\":\"withdraw\""}), "the wingmate withdraws");
    Check(HasLine(On, {"\"k\":\"decision\"", "\"seat\":1,", "\"withdraw\":\"ally_moving\""}), "on the radio S hears it and waits (control)");
    {
        // W announces its choice at its first evaluation. S restarts before its own first evaluation.
        auto Brief = Scenario(false, true, 0., 260.);
        Brief.Seconds = .8;
        FVariant Missed;
        Missed.After = [](FWorld& Wd) { Wd.Mech(1).Arsenal.Shutdown = Wd.Clock < .20; };
        const auto T = Run(Brief, Missed, Ctx, Leaks);
        Check(HasLine(T, {R"("phase":"start")", R"("seat":0,)", R"("name":"withdraw")"}), "the wingmate chooses withdrawal during S's outage");
        Check(HasLine(T, {R"("phase":"start")", R"("seat":1,)", R"("name":"withdraw")"}), "S can start its own withdrawal before hearing a new wingmate call");
    }
    const auto OffBusy = SeatLines(Run(Scenario(true, true, 0., 260.), FVariant{}, Ctx, Leaks), 1);
    const auto OffIdle = SeatLines(Run(Scenario(true, false, 0., 260.), FVariant{}, Ctx, Leaks), 1);
    Check(!HasLine(OffBusy, {":\"ally_moving\""}), "without the radio S never reads the wingmate's maneuver"); // an elig status value
    Check(Same("radio off", OffBusy, OffIdle), "without the radio S decides the same whatever the wingmate privately plans");
    const auto Unseen = Run(Scenario(true, true, -260., 0.), FVariant{}, Ctx, Leaks);
    Check(HasLine(Unseen, {"\"k\":\"decision\"", "\"seat\":1,", "\"withdraw\":\"ally_unknown\""}),
          "without the radio a wingmate outside the cockpit view has no known position");
}
} // namespace

int main(int argc, char** argv)
{
    const char* MapPath = argc > 1 ? argv[1] : "Content/CanyonAI/canyon_tactical_map.bin";
    const char* GeometryPath = argc > 2 ? argv[2] : "Content/CanyonAI/canyon_geometry.bin";
    FCanyonMap Map;
    if (!Map.LoadFromBinary(MapPath))
    {
        std::printf("FAIL: cannot load the tactical map %s (run from the project root or pass MAP GEOMETRY)\n", MapPath);
        return 1;
    }
    Map.Geometry = FCanyonGeometryDB::Load(GeometryPath);
    if (!Map.Geometry || Map.Geometry->Size() == 0)
    {
        std::printf("FAIL: cannot load the chassis geometry %s\n", GeometryPath);
        return 1;
    }
    FContextData Ctx;
    Ctx.Map = &Map;
    if (!FindOpenOrigin(Map, Ctx.Origin))
    {
        std::printf("FAIL: no open walkable origin on the map\n");
        return 1;
    }
    const auto& Roster = GetCurated2017Roster();
    for (int I = 0; I < static_cast<int>(Roster.size()); ++I)
        if (std::strcmp(Roster[static_cast<std::size_t>(I)].Name, "TBR Gauss + 2xcERPPC") == 0) Ctx.Fit = I;
    if (Ctx.Fit < 0)
    {
        std::printf("FAIL: the fixture fit TBR Gauss + 2xcERPPC is not in the roster\n");
        return 1;
    }
    TestHiddenTruth(Ctx);
    TestHiddenDeaths(Ctx);
    TestHiddenFriendlyDeath(Ctx);
    TestWingmatePlan(Ctx);
    std::printf("%s: %d checks, %d failed\n", Failures ? "FAILED" : "PASSED", Checks, Failures);
    return Failures ? 1 : 0;
}
