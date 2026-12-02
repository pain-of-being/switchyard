// Maneuver regressions for the 2v2 wingmate controller (CanyonWingmate.h): partner lanes and exposed trade steps, the offered-shot
// window, open cover pockets, near crossfire with a held anchor, the in-place brake gate, the late numbers-lead hold, and the trace
// clock.
//
//   g++ -std=c++20 -O2 -ISource/MechPrototype tests/canyon_wingmate_maneuver_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_wingmate_maneuver_tests
//   /tmp/canyon_wingmate_maneuver_tests [MAP GEOMETRY]   (run from the project root: the default map and geometry paths are relative)
//
// Each fixture is deterministic and engine-free. The real tactical map supplies walkability and floor heights; sight comes from a few
// synthetic walls; the seat under test moves with a simple kinematic integrator driven by FController::Steer; the arsenal clock
// follows the fixture clock. Nothing steps the gym. A failing fixture prints its trace.
//
// Layout, metres from an open walkable origin (north is +Y): the seat under test S (seat 1) at the origin facing north, its wingmate
// W (seat 0) at (30, 20), the target E (seat 2) at (0, 300) and a second enemy X (seat 3) at (-150, 50). Wall W1 just north of S
// (y = 10, x -5..3) hides E from S; X sees every point near S. "Walled in" adds two walls around W so it has no lane on E or X.
// Late-hold fixtures instead start quiet (nobody tracks anybody), X destroyed, a public scoreboard ticking down, and W at (-60, 0).
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "CanyonWingmate.h"

using namespace CanyonAI2017;
namespace WM = CanyonWingmate;

namespace
{
int Failures = 0, Checks = 0;

struct FWall
{
    double X0, Y0, X1, Y1; // cm, world
};

// Whether segment A-B crosses the wall in plan view (walls are infinitely tall).
bool Crosses(const FWall& Wall, FVec A, FVec B)
{
    const auto Cross = [](double Ax, double Ay, double Bx, double By) { return Ax * By - Ay * Bx; };
    const double Rx = B.X - A.X, Ry = B.Y - A.Y, Sx = Wall.X1 - Wall.X0, Sy = Wall.Y1 - Wall.Y0;
    const double Den = Cross(Rx, Ry, Sx, Sy);
    if (std::abs(Den) < 1.e-9) return false;
    const double Qx = Wall.X0 - A.X, Qy = Wall.Y0 - A.Y;
    const double T = Cross(Qx, Qy, Sx, Sy) / Den, U = Cross(Qx, Qy, Rx, Ry) / Den;
    return T > 0. && T < 1. && U >= 0. && U <= 1.;
}

// The trace lines one fixture produced, and simple queries over them.
struct FTrace
{
    std::vector<std::string> Lines;

    const std::string* Find(const char* A, const char* B = nullptr, const char* C = nullptr) const
    {
        for (const auto& Line : Lines)
            if (Line.find(A) != std::string::npos && (!B || Line.find(B) != std::string::npos) && (!C || Line.find(C) != std::string::npos))
                return &Line;
        return nullptr;
    }
    bool Has(const char* A, const char* B = nullptr, const char* C = nullptr) const { return Find(A, B, C) != nullptr; }
};

std::string NameIs(const char* Option) { return std::string("\"name\":\"") + Option + "\""; }

bool Contains(const std::string* Line, const char* Text) { return Line && Line->find(Text) != std::string::npos; }

// The number after "Key": in a JSON line (first occurrence), NaN when the line or key is absent.
double Field(const std::string* Line, const char* Key)
{
    if (!Line) return std::nan("");
    const std::string Pattern = std::string("\"") + Key + "\":";
    const auto At = Line->find(Pattern);
    return At == std::string::npos ? std::nan("") : std::atof(Line->c_str() + At + Pattern.size());
}

constexpr const char* kStart = "\"phase\":\"start\"";
constexpr const char* kEnd = "\"phase\":\"end\"";
constexpr const char* kTrade = "\"name\":\"trade\"";
constexpr const char* kCrossfire = "\"name\":\"crossfire\"";
constexpr const char* kSeatS = "\"seat\":1,";

using FExpect = std::function<void(bool, const char*)>;

struct FFixture
{
    const char* Name = "";
    bool bRetreatOrder = false;
    bool bHumanWingmate = false;     // seat 0 is the human: it never reports a lane
    bool bWallInWingmate = false;    // W walled in from the start
    double WallInAfter = -1.;        // ... or this long after S's first episode starts
    double KillWingmateAfter = -1.;  // W destroyed this long after S's first episode starts
    double WingmateSpeed = 0.;       // displacement of W's marker, cm/s
    double WingmateInstrument = 0.;  // private speedometer, unavailable to S
    double RelocateAfter = -1.;      // W starts relocating (1500 cm/s) this long after S's first episode starts
    bool bFireAtPoint = false;       // S releases once it stands still in a running trade
    bool bCover = false;             // hot, only X known, one cover wall; X's believed position moves so each claimed pocket opens
    bool bWallS = true;              // W1 hides E from S
    bool bSeeE = false;              // S sees E directly and shoots it (in-place trades)
    double TrackAge = 0.5;           // age of S's track on E (5 s: too old to commit a trade, fresh enough to back W's target)
    bool bKnowX = true;              // S tracks X, so X counts as an exposer
    bool bWingmateTarget = false;    // W publishes E as its R selection
    double Seconds = 8.;
    // Late-hold fixtures.
    bool bQuiet = false;             // no tracks at all for either team-0 pilot; X destroyed; W at (-60, 0); no wall
    bool bScoreboard = false;        // the adapter supplies the public clock and living counts
    double ClockLeftAtStart = 40.;   // public seconds left at fixture time 0
    std::array<int, 2> Alive{2, 1};  // public living mechs (team 0, team 1)
    double ElapsedOffset = -1.;      // >= 0: the adapter also supplies the public elapsed clock, offset from the fixture clock
    bool bRadioOff = false;          // team 0 has no radio
    double HullS = 1.;               // S's hull (centre torso structure) fraction at the start
    double WingX = 30., WingY = 20.; // W's position, metres
    bool bMoveWingmate = false;      // W, a bot, moves when the controller drives it (returner)
    double ContactAfter = -1.;       // S gets a fresh sight of E this long after the first hold starts
    double KillWingmateMidHold = -1.; // W destroyed (scoreboard 1 vs 1) this long after the first hold starts
    std::function<void(const FTrace&, const FExpect&)> Expect;
};

FFixture Quiet(const char* Name)
{
    FFixture F;
    F.Name = Name;
    F.bQuiet = true;
    F.bScoreboard = true;
    F.bWallS = false;
    F.bKnowX = false;
    F.HullS = 0.42;
    F.WingX = -60.;
    F.WingY = 0.;
    F.bMoveWingmate = true;
    F.Seconds = 8.;
    return F;
}

constexpr const char* kLateHold = "\"name\":\"late_hold\"";
constexpr const char* kSeatW = "\"seat\":0,";

FFixture Crossfire(const char* Name)
{
    FFixture F;
    F.Name = Name;
    F.TrackAge = 5.;
    F.bWingmateTarget = true;
    F.bKnowX = false;
    return F;
}

FFixture InPlace(const char* Name)
{
    FFixture F;
    F.Name = Name;
    F.bWallS = false;
    F.bSeeE = true;
    return F;
}

std::vector<FFixture> Fixtures()
{
    std::vector<FFixture> All;

    // --- Partner lanes and exposed trade steps ---------------------------------------------------------------------------------
    {
        FFixture F;
        F.Name = "trade step: exposed step on the wingmate's reported lane, then the wingmate is destroyed";
        F.KillWingmateAfter = 0.6;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(T.Has(kStart, kTrade, "\"support\":\"shares_target\""), "the exposed step starts on shares_target");
            Expect(T.Has("\"reason\":\"support_lost\""), "it ends support_lost once the wingmate is down");
        };
        All.push_back(F);
    }
    {
        FFixture F;
        F.Name = "trade step: wingmate alive but walled in, so it reports no lane";
        F.bWallInWingmate = true;
        F.Seconds = 4.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(!T.Has(kStart, kSeatS, "\"why\":\"step\""), "no trade step starts");
            Expect(T.Has(kSeatS, "\"trade\":\"support_unknown\"", "\"ally_lanes\":{\"2\":0,\"3\":-1}"),
                   "the named target has no direct lane and the unreported exposer remains unknown");
        };
        All.push_back(F);
    }
    {
        FFixture F;
        F.Name = "trade step: human wingmate, no legal lane report";
        F.bHumanWingmate = true;
        F.Seconds = 4.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(T.Has(kSeatS, "\"trade\":\"support_unknown\""), "trade eligibility reads support_unknown");
            Expect(!T.Has("\"k\":\"lane\"", "\"seat\":0,"), "the human seat never reports a lane");
        };
        All.push_back(F);
    }

    // --- Firing point and cover ------------------------------------------------------------------------------------------------
    {
        FFixture F;
        F.Name = "firing point: the step reaches its point and the offered shot is never taken";
        F.Seconds = 12.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            const std::string* End = T.Find(kEnd, "\"reason\":\"no_shot\"");
            Expect(End != nullptr, "the point is released with no_shot");
            Expect(Field(End, "window") > 0. && Field(End, "opp_t") >= 0., "the end carries the offered shot's start and window");
        };
        All.push_back(F);
    }
    {
        FFixture F;
        F.Name = "firing point: the step reaches its point and fires (positive control)";
        F.bFireAtPoint = true;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            const std::string* End = T.Find(kEnd, kTrade, "\"reason\":\"volley\"");
            Expect(End != nullptr, "the step completes on the volley");
            Expect(Field(End, "released_s") >= 0. && Field(End, "motor_s") > 0., "motor and released seconds are both reported");
        };
        All.push_back(F);
    }
    {
        FFixture F;
        F.Name = "cover: a claimed pocket comes into a known threat's sight, is replanned once, then ends cover_open";
        F.bCover = true;
        F.Seconds = 12.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(T.Has("\"phase\":\"replan\"", "\"reason\":\"cover_open\""), "the first open pocket is replanned");
            Expect(T.Has("\"result\":\"abort\",\"reason\":\"cover_open\""), "the second open pocket ends with cover_open");
        };
        All.push_back(F);
    }

    // --- Near crossfire and held anchors ---------------------------------------------------------------------------------------
    {
        FFixture F = Crossfire("crossfire: no view of the wingmate's target; the nearest reachable point opens one (unexposed)");
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            const std::string* Start = T.Find(kStart, kCrossfire);
            Expect(Start != nullptr, "a crossfire starts");
            Expect(Field(Start, "goal_m") <= 40.5, "its point is within 40 m");
            Expect(Field(Start, "sep1") + 0.5 >= Field(Start, "sep0"), "the angle off the wingmate's line does not narrow");
            Expect(Contains(Start, "\"support\":\"none_needed\""), "an unexposed point needs no anchor");
            Expect(Contains(Start, "\"rej\":{"), "candidate rejections are logged on the start");
            Expect(T.Has(kEnd, kCrossfire, "\"result\":\"complete\""), "it completes");
        };
        All.push_back(F);
    }
    {
        FFixture F = Crossfire("crossfire: stationary friendly HUD fixes with a private moving speedometer");
        F.bHumanWingmate = true;
        F.WingmateInstrument = 1500.;
        F.Seconds = 3.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(T.Has(kStart, kCrossfire), "unchanged human wingmate positions still allow an unexposed crossfire");
        };
        All.push_back(F);
    }
    {
        FFixture F = Crossfire("crossfire: the wingmate is relocating, so it waits (one mover at a time)");
        F.WingmateSpeed = 1500.;
        F.Seconds = 4.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(!T.Has(kStart, kCrossfire), "no crossfire starts");
            Expect(T.Has(kSeatS, "\"crossfire\":\"ally_moving\""), "crossfire eligibility reads ally_moving");
        };
        All.push_back(F);
    }
    {
        FFixture F = Crossfire("crossfire: an exposed point is accepted on a held anchor's reported lane");
        F.bKnowX = true;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            const std::string* Start = T.Find(kStart, kCrossfire);
            Expect(Contains(Start, "\"support\":\"shares_target\""), "it starts on shares_target");
            Expect(Contains(Start, "\"exposers\":[3]"), "with X as the exposer");
        };
        All.push_back(F);
    }
    {
        FFixture F = Crossfire("crossfire: the anchor goes quiet (walled in) after the start");
        F.bKnowX = true;
        F.WallInAfter = 0.1;
        F.Seconds = 4.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(T.Has(kEnd, kCrossfire, "\"reason\":\"anchor_quiet\""), "the crossfire ends anchor_quiet");
            Expect(T.Has("\"k\":\"lane\"", "\"seat\":0,", "\"lane\":0"), "the wingmate's lane report went to 0");
        };
        All.push_back(F);
    }
    {
        FFixture F = Crossfire("crossfire: the anchor starts relocating after the start");
        F.bKnowX = true;
        F.RelocateAfter = 0.1;
        F.Seconds = 4.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(T.Has(kEnd, kCrossfire, "\"reason\":\"anchor_moving\""), "the crossfire ends anchor_moving");
        };
        All.push_back(F);
    }
    {
        FFixture F = Crossfire("crossfire: human wingmate; exposed points need a lane report it never sends");
        F.bKnowX = true;
        F.bHumanWingmate = true;
        F.Seconds = 4.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(!T.Has(kStart, kCrossfire), "no crossfire starts");
            Expect(T.Has(kSeatS, "\"crossfire\":\"no_angle\"", "\"support_unknown\":"), "candidates are rejected support_unknown");
        };
        All.push_back(F);
    }
    {
        FFixture F = Crossfire("crossfire: human wingmate, unexposed point; the human seat is never driven");
        F.bHumanWingmate = true;
        F.Seconds = 4.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(T.Has(kStart, kCrossfire, "\"support\":\"none_needed\""), "a crossfire starts, none_needed");
            Expect(T.Has("\"k\":\"header\"", "{\"seat\":0,\"team\":0,\"ctl\":\"human\""), "seat 0 is the human");
            Expect(!T.Has("\"k\":\"decision\"", "\"seat\":0,\"team\":0,\"ctl\":\"human\""), "the human seat makes no decisions");
        };
        All.push_back(F);
    }

    // --- In-place brake gate: S shoots E from where X also sees it ---------------------------------------------------------------
    {
        FFixture F = InPlace("brake: exposed in-place trade, the anchor reports no lane, so the ordinary motor keeps moving");
        F.bWallInWingmate = true;
        F.bRetreatOrder = true;
        F.Seconds = 3.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(Contains(T.Find(kStart, kSeatS, "\"in_place\":1"), "\"brake\":0"), "an in-place trade starts with brake 0");
            Expect(T.Has("\"k\":\"tick\"", kSeatS, "\"motor\":\"ordinary\""), "S's ticks show the ordinary motor");
            Expect(!T.Has("\"k\":\"tick\"", kSeatS, "\"motor\":\"maneuver\""), "and never the maneuver motor");
        };
        All.push_back(F);
    }
    {
        FFixture F = InPlace("brake: exposed in-place trade, a held anchor reports covering lanes, so it brakes");
        F.bRetreatOrder = true;
        F.Seconds = 3.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(Contains(T.Find(kStart, kSeatS, "\"in_place\":1"), "\"brake\":1"), "an in-place trade starts with brake 1");
            Expect(T.Has("\"k\":\"tick\"", kSeatS, "\"motor\":\"maneuver\""), "S's ticks show the brake (maneuver motor)");
        };
        All.push_back(F);
    }
    {
        FFixture F = InPlace("brake: unexposed in-place trade (X unknown) brakes without an anchor");
        F.bKnowX = false;
        F.bWallInWingmate = true;
        F.Seconds = 3.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(Contains(T.Find(kStart, kSeatS, "\"in_place\":1"), "\"brake\":1"), "an in-place trade starts with brake 1");
        };
        All.push_back(F);
    }

    {
        FFixture F = InPlace("brake: an exposed pilot working a firing lane holds its chosen spot without a radio lane");
        F.bWallInWingmate = true;
        F.Seconds = 3.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(Contains(T.Find(kStart, kSeatS, "\"in_place\":1"), "\"brake\":1"), "no retreat order displaced the firing point");
        };
        All.push_back(F);
    }

    // --- Late numbers-lead hold: 2 alive vs 1, 40 s left, neither pilot has any contact ------------------------------------------
    {
        FFixture F = Quiet("late hold: two bots; the damaged one anchors and brakes, the other returns to it and brakes; no withdrawal");
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            const std::string* Anchor = T.Find(kStart, kSeatS, kLateHold);
            const std::string* Returner = T.Find(kStart, kSeatW, kLateHold);
            Expect(Contains(Anchor, "\"role\":\"anchor\"") && Contains(Anchor, "\"anchor\":1"), "S (hull 0.42) anchors");
            Expect(Contains(Returner, "\"role\":\"returner\"") && Contains(Returner, "\"anchor\":1"), "W returns to S");
            Expect(Field(Returner, "goal_m") > 20. && Field(Returner, "goal_m") < 40., "W's goal is the 30 m slot, not a roam");
            Expect(T.Has("\"k\":\"tick\"", kSeatS, "\"motor\":\"maneuver\",\"over\":[\"maneuver\"]") &&
                   T.Has("\"k\":\"tick\"", kSeatS, "\"cmd\":{\"drive\":0,"), "the anchor's ticks show the hold braking");
            const std::string* WEnd = T.Find(kEnd, kSeatW, kLateHold);
            Expect(Contains(WEnd, "\"reason\":\"match_end\"") && Field(WEnd, "goal_m1") < 7., "W reaches its slot and holds there to the end");
            Expect(!T.Has(kStart, NameIs("withdraw").c_str()), "no withdrawal starts");
        };
        All.push_back(F);
    }
    {
        FFixture F = Quiet("late hold: early in the match the pair keeps searching, and a hurt seat with no threat does not withdraw");
        F.ClockLeftAtStart = 120.;
        F.bMoveWingmate = false;
        F.WingX = -150.;
        F.Seconds = 4.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(!T.Has(kStart, kLateHold), "no late hold starts");
            Expect(T.Has(kSeatS, "\"late_hold\":\"early\""), "late_hold eligibility reads early");
            Expect(T.Has(kSeatS, "\"withdraw\":\"no_threat\""), "withdraw eligibility reads no_threat");
            Expect(!T.Has(kStart, NameIs("withdraw").c_str()), "no withdrawal starts");
        };
        All.push_back(F);
    }
    {
        FFixture F = Quiet("late hold: recovered contact ends the hold (public elapsed clock supplied)");
        F.ContactAfter = 3.;
        F.ElapsedOffset = 100.25;
        F.Seconds = 16.; // long enough for a decision's 12 s outcome to resolve on the public clock
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            const std::string* Start = T.Find(kStart, kSeatS, kLateHold);
            const std::string* End = T.Find(kEnd, kSeatS, kLateHold);
            Expect(Contains(End, "\"result\":\"complete\",\"reason\":\"contact\""), "S's hold ends complete on contact");
            Expect(T.Has(kEnd, kSeatW, "\"reason\":\"partner_contact\""), "W's hold ends on S's reported lane (partner_contact)");
            Expect(Field(Start, "t") > 100., "records are stamped with the public elapsed clock");
            Expect(std::abs(Field(End, "dur") - (Field(End, "t") - Field(Start, "t"))) < 0.011, "dur is measured on the same clock");
            const std::string* Outcome = T.Find("\"k\":\"outcome\"", "\"trunc\":0");
            Expect(Field(Outcome, "t") > 100. && Contains(Outcome, "\"h12\":{"), "a resolved outcome carries the decision's public time");
        };
        All.push_back(F);
    }
    {
        FFixture F = Quiet("late hold: no public scoreboard, so no hold");
        F.bScoreboard = false;
        F.Seconds = 3.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(!T.Has(kStart, kLateHold), "no late hold starts");
            Expect(T.Has(kSeatS, "\"late_hold\":\"no_score\""), "late_hold eligibility reads no_score");
        };
        All.push_back(F);
    }
    {
        FFixture F = Quiet("late hold: no radio, so the wingmate's contact cannot be known, so no hold");
        F.bRadioOff = true;
        F.Seconds = 3.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(!T.Has(kStart, kLateHold), "no late hold starts");
            Expect(T.Has(kSeatS, "\"late_hold\":\"no_radio\""), "late_hold eligibility reads no_radio");
        };
        All.push_back(F);
    }
    {
        FFixture F = Quiet("late hold: tied on the scoreboard, so the pair keeps searching");
        F.Alive = {2, 2};
        F.Seconds = 3.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(!T.Has(kStart, kLateHold), "no late hold starts");
            Expect(T.Has(kSeatS, "\"late_hold\":\"not_leading\""), "late_hold eligibility reads not_leading");
        };
        All.push_back(F);
    }
    {
        FFixture F = Quiet("late hold: the lead is lost mid-hold (the wingmate is destroyed)");
        F.KillWingmateMidHold = 2.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            Expect(T.Has(kEnd, kSeatS, "\"reason\":\"partner_down\""), "S's hold ends partner_down");
            Expect(T.Has(kSeatS, "\"late_hold\":\"no_ally\""), "and late_hold is no longer offered");
        };
        All.push_back(F);
    }
    {
        FFixture F = Quiet("late hold: human wingmate anchors; the bot returns to it and brakes; the human is never commanded");
        F.bHumanWingmate = true;
        F.HullS = 1.;
        F.Expect = [](const FTrace& T, const FExpect& Expect) {
            const std::string* Start = T.Find(kStart, kSeatS, kLateHold);
            Expect(Contains(Start, "\"role\":\"returner\"") && Contains(Start, "\"anchor\":0") &&
                   Contains(Start, "\"why\":\"late_lead_return_to_human\""), "S returns to the human anchor");
            const std::string* End = T.Find(kEnd, kSeatS, kLateHold);
            Expect(Contains(End, "\"reason\":\"match_end\"") && Field(End, "goal_m1") < 7., "S reaches its slot and holds to the end");
            Expect(!T.Has("\"k\":\"decision\"", "\"seat\":0,\"team\":0,\"ctl\":\"human\""), "the human seat makes no decisions");
            Expect(!T.Has(kStart, kSeatW), "the human seat starts no maneuver");
        };
        All.push_back(F);
    }
    return All;
}

// An origin with walkable, straight-line-reachable ground 60 m around it, searched outward from the Theta objective.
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

void Run(const FFixture& F, const FCanyonMap& Map, FVec Origin, int Fit)
{
    const auto At = [&](double Xm, double Ym)
    {
        FVec P = Origin + FVec{Xm * 100., Ym * 100., 0.};
        P.Z = Map.FloorHeightCm(P.X, P.Y);
        return P;
    };
    const auto Shift = [&](FWall Wall)
    {
        Wall.X0 += Origin.X; Wall.X1 += Origin.X; Wall.Y0 += Origin.Y; Wall.Y1 += Origin.Y;
        return Wall;
    };

    FCanyonArenaSim Sim(&Map, 7);
    std::vector<int> Builds(4, Fit);
    Sim.ResetMatch(2, true, &Builds);
    auto& Mechs = Sim.GetMechsMutable();
    const FVec PosE = At(0., 300.), PosX = At(-150., 50.);
    const FVec Start[4] = {At(F.WingX, F.WingY), At(0., 0.), PosE, PosX};
    for (int I = 0; I < 4; ++I)
    {
        auto& M = Mechs[static_cast<std::size_t>(I)];
        M.Position = Start[I];
        M.LegYaw = I < 2 ? 90. : -90.;
        M.TorsoYaw = 0.f;
        M.Speed = 0.;
        M.bGrounded = true;
        M.SelectedEnemyIdx = M.NavigationContact = M.SharedSelection = -1;
        M.EnemySeenDirect = {};
        M.EnemySpottedByAlly = {};
        M.LastEnemySeenTime.fill(-100.);
    }
    auto& S = Mechs[1];
    auto& Wing = Mechs[0];
    Wing.Speed = F.WingmateInstrument;
    Sim.RememberFriendlySpawns(); // these arranged points replace the gym's randomly sampled drop
    if (F.bQuiet)
        while (!Mechs[3].Damage.IsMechDestroyed()) Mechs[3].Damage.ApplyDamage(ERegion::Hull, 1.e4); // 2 alive vs 1
    while (S.Damage.GetStructureFraction(ERegion::Hull) > F.HullS + 1.e-3) S.Damage.ApplyDamage(ERegion::Hull, 2.f);
    if (F.bRadioOff) Sim.TeamComms[0] = ECanyonComms::Off;
    if (F.bCover) S.Arsenal.Heat = 0.8 * S.HeatSinks().Capacity;

    std::vector<FWall> Walls;
    if (F.bCover) Walls.push_back(Shift({1000., -1500., 1000., 1500.}));
    else if (F.bWallS) Walls.push_back(Shift({-500., 1000., 300., 1000.}));
    const auto WallInWingmate = [&]()
    {
        Walls.push_back(Shift({2500., 2500., 3500., 2500.}));
        Walls.push_back(Shift({2500., 1500., 2500., 3500.}));
    };
    if (F.bWallInWingmate) WallInWingmate();

    // What the team-0 pilots know, refreshed every frame. S tracks E (in sight only for in-place trades) and, unless told not to, X;
    // under cover it knows only X, at a believed position the fixture moves. W sees both enemies.
    double Clock = 0.;
    FVec BelievedX = PosX;
    bool bContact = false;
    const auto Perceive = [&]()
    {
        // The motion-control scenarios keep the observer's sight on W's real projected triangle.
        if (F.WingmateSpeed != 0. || F.RelocateAfter >= 0. || F.WingmateInstrument != 0.)
            S.TorsoYaw = static_cast<float>(DeltaAngle(S.LegYaw, YawOf(Wing.Position - S.Position)));
        if (F.bQuiet)
        {
            if (bContact)
            {
                S.DelayedEnemyPos[2] = PosE;
                S.LastEnemySeenTime[2] = Clock;
                S.EnemySeenDirect[2] = true;
                S.NavigationContact = S.SelectedEnemyIdx = 2;
            }
            return;
        }
        if (F.bKnowX || F.bCover)
        {
            S.DelayedEnemyPos[3] = BelievedX;
            S.LastEnemySeenTime[3] = Clock;
            S.EnemySeenDirect[3] = true;
        }
        if (!F.bCover)
        {
            S.DelayedEnemyPos[2] = PosE;
            S.LastEnemySeenTime[2] = Clock - F.TrackAge;
            S.EnemySeenDirect[2] = F.bSeeE;
            S.NavigationContact = 2;
            S.SelectedEnemyIdx = F.bSeeE ? 2 : -1;
            Wing.DelayedEnemyPos[2] = PosE;
            Wing.LastEnemySeenTime[2] = Clock;
            Wing.EnemySeenDirect[2] = true;
            Wing.SharedSelection = F.bWingmateTarget ? 2 : -1;
        }
        Wing.DelayedEnemyPos[3] = PosX;
        Wing.LastEnemySeenTime[3] = Clock;
        Wing.EnemySeenDirect[3] = true;
    };

    WM::FGeometry Geometry;
    Geometry.Clear = [&](FVec From, FVec To)
    {
        for (const auto& Wall : Walls)
            if (Crosses(Wall, From, To)) return false;
        return true;
    };
    Geometry.Muzzle = [&](int Seat, int Mount, FVec& Out)
    {
        const auto& M = Sim.GetMechs()[static_cast<std::size_t>(Seat)];
        if (!M.Arsenal.MountedWeapon(Mount)) return false;
        Out = M.Position + FVec{0., 0., 0.9 * (M.Eye().Z - M.Position.Z)};
        return true;
    };

    FTrace Trace;
    WM::FController Controller;
    std::vector<WM::FSeatLive> Live(4);
    Live[0].bBot = !F.bHumanWingmate;
    WM::FHeaderInfo Info;
    Info.Pilots = {"fixture", "fixture"};
    Perceive();
    Controller.Configure(Sim, {true, false}, true, Geometry, [&](const std::string& Line) { Trace.Lines.push_back(Line); }, Info, Live);
    Controller.SetBaseIntent(1, F.bRetreatOrder ? "give_ground_under_pressure" : "work_firing_lane", F.bRetreatOrder);

    std::vector<FTacticalAction> Acts(4);
    std::vector<FTacticalAction*> ActPointers{&Acts[0], &Acts[1], &Acts[2], &Acts[3]};
    constexpr double Dt = 1. / 30.;
    double FirstStart = -1., StillSince = -1., FirstHold = -1.;
    bool bWingKilledMidHold = false;
    std::array<int, 2> AliveNow = F.Alive;
    int ThreatMoves = 0;
    bool bKilled = false, bFired = false, bWalledIn = F.bWallInWingmate, bRelocating = false;
    FVec LastCoverPosition{};
    while (Clock < F.Seconds)
    {
        Clock += Dt;
        Sim.SetLiveClock(Clock);
        for (auto& M : Mechs) M.Arsenal.Time = Clock;
        if (F.bScoreboard)
        {
            WM::FMatchPublic Public;
            Public.SecondsLeft = std::max(0., F.ClockLeftAtStart - Clock);
            Public.Alive = AliveNow;
            Public.Elapsed = F.ElapsedOffset >= 0. ? Clock + F.ElapsedOffset : -1.;
            Controller.SetMatch(Public);
        }
        if (Controller.Active(1) == WM::EOption::LateHold && FirstHold < 0.) FirstHold = Clock;
        if (F.ContactAfter >= 0. && FirstHold >= 0. && Clock - FirstHold >= F.ContactAfter) bContact = true;
        if (F.KillWingmateMidHold >= 0. && FirstHold >= 0. && Clock - FirstHold >= F.KillWingmateMidHold && !bWingKilledMidHold)
        {
            while (!Wing.Damage.IsMechDestroyed()) Wing.Damage.ApplyDamage(ERegion::Hull, 1.e4);
            AliveNow = {1, 1}; // the public scoreboard now shows the lead gone
            bWingKilledMidHold = true;
        }
        Perceive();
        const FVec Before = S.Position;
        const WM::EOption Active = Controller.Active(1);
        if (Active != WM::EOption::None && FirstStart < 0.) FirstStart = Clock;
        const double SinceStart = FirstStart >= 0. ? Clock - FirstStart : -1.;
        if (F.KillWingmateAfter >= 0. && SinceStart >= F.KillWingmateAfter && !bKilled)
        {
            while (!Wing.Damage.IsMechDestroyed()) Wing.Damage.ApplyDamage(ERegion::Hull, 1.e4);
            bKilled = true;
        }
        if (F.WallInAfter >= 0. && SinceStart >= F.WallInAfter && !bWalledIn) { WallInWingmate(); bWalledIn = true; }
        if (F.RelocateAfter >= 0. && SinceStart >= F.RelocateAfter && !bRelocating) { bRelocating = true; }

        if (F.WingmateSpeed != 0. || bRelocating)
        {
            Wing.Position = Wing.Position + Direction(Wing.LegYaw, 0.) * ((bRelocating ? 1500. : F.WingmateSpeed) * Dt);
            Wing.Position.Z = Map.FloorHeightCm(Wing.Position.X, Wing.Position.Y);
        }

        for (int Seat = 0; Seat < 4; ++Seat)
        {
            MechBot::FCommand Command{};
            const bool bDrove = Controller.Steer(Seat, Command, Clock);
            const bool bMoves = Seat == 1 || (Seat == 0 && F.bMoveWingmate && !F.bHumanWingmate);
            if (!bMoves) continue;
            auto& M = Mechs[static_cast<std::size_t>(Seat)];
            if (bDrove)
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
        if (F.bFireAtPoint && !bFired && Active == WM::EOption::Trade && SinceStart > 0.5 && Length2D(S.Position - Before) < 0.5)
            for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
                if (S.Arsenal.MountedWeapon(Mount))
                {
                    S.Arsenal.Cycles[static_cast<std::size_t>(Mount)].LastEmission = Clock;
                    bFired = true;
                }
        // Cover: once S has stood still in a pocket for 1 s, X's believed position moves to the other side of the wall.
        if (F.bCover && Active == WM::EOption::CoolCover)
        {
            const bool bStill = Length2D(S.Position - LastCoverPosition) < 1.;
            LastCoverPosition = S.Position;
            if (!bStill) StillSince = -1.;
            else if (StillSince < 0.) StillSince = Clock;
            else if (Clock - StillSince > 1.0 && ThreatMoves < 2)
            {
                BelievedX = ThreatMoves == 0 ? At(150., -50.) : At(-150., 50.);
                ++ThreatMoves;
                StillSince = -1.;
            }
        }
        Controller.Update(Clock, ActPointers);
    }
    Controller.Finish(Clock, -2, "finish");

    const int FailuresBefore = Failures;
    std::printf("%s\n", F.Name);
    F.Expect(Trace, [&](bool bOk, const char* What) {
        ++Checks;
        if (bOk) return;
        ++Failures;
        std::printf("  FAIL: %s\n", What);
    });
    if (Failures != FailuresBefore)
        for (const auto& Line : Trace.Lines)
            if (Line.find("\"k\":\"maneuver\"") != std::string::npos || Line.find("\"k\":\"decision\"") != std::string::npos)
                std::printf("    %s\n", Line.c_str());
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
    FVec Origin{};
    if (!FindOpenOrigin(Map, Origin))
    {
        std::printf("FAIL: no open walkable origin on the map\n");
        return 1;
    }
    const auto& Roster = GetCurated2017Roster();
    int Fit = -1;
    for (int I = 0; I < static_cast<int>(Roster.size()); ++I)
        if (std::strcmp(Roster[static_cast<std::size_t>(I)].Name, "TBR Gauss + 2xcERPPC") == 0) Fit = I;
    if (Fit < 0)
    {
        std::printf("FAIL: the fixture fit TBR Gauss + 2xcERPPC is not in the roster\n");
        return 1;
    }

    const auto All = Fixtures();
    for (const auto& F : All) Run(F, Map, Origin, Fit);
    std::printf("%s: %zu fixtures, %d checks, %d failed\n", Failures ? "FAILED" : "PASSED", All.size(), Checks, Failures);
    return Failures ? 1 : 0;
}
