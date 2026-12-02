// Reproducible headless poptart regression validation & behavioral diagnosis harness.
//
// Exercises real gameplay normal entry points (FCanyonArenaSim::ResetMatch + FCanyonArenaSim::Step)
// on surveyed Canyon Network terrain (Content/CanyonAI/canyon_tactical_map.bin) and fitted chassis
// collision/muzzle geometry (Content/CanyonAI/canyon_geometry.bin) with Elite aim on every seat.
//
// Build (from the repository root):
//   g++ -std=c++17 -O3 -march=native -pthread -Wall -Wextra -Werror -pedantic
//       -ISource/MechPrototype -Itools/mech-ai
//       tests/canyon_poptart_regression.cpp Source/MechPrototype/ChassisModel.cpp
//       -o Saved/match-study/jump-checks/bin/canyon_poptart_regression
//
// Run any candidate:
//   ./canyon_poptart_regression --candidate=v2 --suite=all --csv=out.csv
//   ./canyon_poptart_regression --candidate='v2:+bTradeTiming,+bTeamTempo,+bTeamRoutes,LaneRadiusCm=500' --suite=all
//   ./canyon_poptart_regression --candidate='net=Content/CanyonAI/pilot.bin' --suite=all
//   ./canyon_poptart_regression --candidate=v2 --ab --check-gates --csv=ab.csv

#include "CanyonFitTrials.h"
#include "CanyonPoptartTelemetry.h"
#include "CanyonTacticalGym.h"
#include "CanyonTeacherV2.h"
#include "CanyonTeamBenchmark.h"
#include "MechNeuralPilot.h"

#if __has_include("CanyonPoptartAssist.h")
#include "CanyonPoptartAssist.h"
#define CANYON_HAS_POPTART_ASSIST 1
#else
#define CANYON_HAS_POPTART_ASSIST 0
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace CanyonAI2017;

namespace
{

enum class EPilotKind { V1, V2, Net };

struct FPilotSpec
{
    std::string Text = "v2";
    EPilotKind Kind = EPilotKind::V2;
    bool bMotor = true;
    FCanyonDoctrine Doctrine{};
    FNeuralPolicyWeights Policy{};

    bool Parse(const std::string& In, std::string& Error)
    {
        Text = In;
        Doctrine = {};
        const auto Colon = In.find(':');
        const std::string Name = In.substr(0, Colon);
        if (Name == "v1") { Kind = EPilotKind::V1; bMotor = false; }
        else if (Name == "v1m") { Kind = EPilotKind::V1; bMotor = true; }
        else if (Name == "v2") { Kind = EPilotKind::V2; bMotor = true; }
        else if (Name == "v2n") { Kind = EPilotKind::V2; bMotor = false; }
        else if (Name.rfind("net=", 0) == 0 || Name.rfind("netm=", 0) == 0)
        {
            Kind = EPilotKind::Net;
            bMotor = (Name[3] == 'm');
            if (bMotor) Doctrine.bMotorJink = false; // matches live game default for network + v2 motor
            const std::string Path = Name.substr(Name.find('=') + 1);
            if (!Policy.LoadBinary(Path.c_str()))
            {
                Error = "cannot load neural policy: " + Path;
                return false;
            }
        }
        else
        {
            Error = "unknown pilot spec: " + Name;
            return false;
        }
        if (Colon == std::string::npos) return true;
        const std::string Rest = In.substr(Colon + 1);
        return (!Rest.empty() && Rest[0] == '@') ? Doctrine.Load(Rest.c_str() + 1, &Error)
                                                 : Doctrine.Apply(Rest, &Error);
    }

    FTacticalAction Decide(const FCanyonArenaSim& Sim, int MechIdx) const
    {
        if (Kind == EPilotKind::V1) return FCanyonHeuristicTeacher::Decide(Sim, MechIdx, Sim.GetTime());
        if (Kind == EPilotKind::V2) return FCanyonTeacherV2::Decide(Sim, MechIdx, Sim.GetTime());
        std::array<float, kObsDim> Obs{};
        Sim.Observe(MechIdx, Obs.data());
        return Policy.Act(Obs.data(), true);
    }
};

enum class EAssistMode { Off, Full, ActionOnly };

const char* AssistModeName(EAssistMode M)
{
    switch (M)
    {
        case EAssistMode::Off: return "off";
        case EAssistMode::Full: return "full";
        case EAssistMode::ActionOnly: return "action_only";
    }
    return "off";
}

void VerifyEliteAim(const FCanyonArenaSim& Sim)
{
    const auto Elite = MechBot::FSkill::Elite();
    for (const auto& M : Sim.GetMechs())
    {
        if (M.Skill.ReactionTime != Elite.ReactionTime ||
            M.Skill.AimNoiseDeg != Elite.AimNoiseDeg ||
            M.Skill.LeadError != Elite.LeadError ||
            M.Skill.bTrackSampleAge != Elite.bTrackSampleAge ||
            M.Skill.FireTolerance != Elite.FireTolerance ||
            M.Skill.MinFireToleranceDeg != Elite.MinFireToleranceDeg)
        {
            std::fprintf(stderr, "FATAL: seat %d does not have Elite aim\n", M.Index);
            std::exit(2);
        }
    }
}

void PlaceMech(const FCanyonMap& Map, FCanyonMech& M, FVec XY, double YawDeg)
{
    M.Position = {XY.X, XY.Y, Map.FloorHeightCm(XY.X, XY.Y)};
    M.VerticalVelCmPerSec = 0.;
    M.bGrounded = true;
    M.bJetsActive = false;
    M.LegYaw = M.AirTravelYaw = YawDeg;
    M.Speed = 0.;
    M.TorsoYaw = M.WeaponYaw = M.Pitch = M.WeaponPitch = 0.f;
    M.Route.clear();
    M.RouteNext = 0;
    M.ProgressAnchor = M.Position;
    M.ProgressSince = 0.;
    M.Tactics = {};
    M.TradeSight = {};
}

void ClearSensors(FCanyonArenaSim& Sim)
{
    for (auto& M : Sim.GetMechsMutable())
    {
        M.SelectedEnemyIdx = -1;
        M.SharedSelection = -1;
        M.EnemySeenDirect.fill(false);
        M.EnemySpottedByAlly.fill(false);
        M.SensorContact.fill(false);
        M.LastTrackFromCallout.fill(false);
        M.LastEnemySeenTime.fill(-100.);
        M.DelayedEnemyPos = {};
        M.DelayedEnemyVel = {};
        M.Scans = {};
        M.LockedEnemyIdx = -1;
        M.MissileLockFraction = 0.;
        M.IntentVictim = -1;
        M.SteadyLineSeconds = 0.;
    }
}

void GiveFreshTrack(FCanyonMech& Viewer, const FCanyonMech& Enemy, double SeenAt)
{
    const std::size_t E = static_cast<std::size_t>(Enemy.Index);
    Viewer.DelayedEnemyPos[E] = Enemy.Position;
    Viewer.DelayedEnemyVel[E] = {};
    Viewer.LastEnemySeenTime[E] = SeenAt;
    Viewer.LastTrackFromCallout[E] = false;
}

// Verified surveyed Canyon Network coordinates (Content/CanyonAI/canyon_tactical_map.bin + canyon_geometry.bin)
struct FSite
{
    const char* Name;
    FVec Shooter;
    FVec Target;
    bool HasSpotter;
    FVec Spotter;
};

const FSite kSiteRidge3 = {
    "COVERED_RIDGE_3",
    {496.9, 18744.5, 5607.9},
    {-17349.5, -15538.9, 2414.4},
    true,
    {4488.5, 16666.7, 5574.5}
};

const FSite kSiteRidge2 = {
    "COVERED_RIDGE_2",
    {18173.2, 25225.9, 4775.3},
    {50364.9, 49684.2, 686.2},
    true,
    {15450.8, 28809.0, 4812.7}
};

const FSite kSiteCrestTrap5 = {
    "CREST_TRAP_5",
    {-2101.1, 17033.4, 4572.9},
    {-35679.8, 23109.2, 253.1},
    false,
    {}
};

const FSite kSiteCrestTrap3 = {
    "CREST_TRAP_3",
    {14133.1, -60228.4, 225.6},
    {-4468.3, -98051.3, 4941.4},
    false,
    {}
};

const FSite kSiteOpenLane1 = {
    "OPEN_LANE_1",
    {32501.9, 89.1, 4784.0},
    {-7151.3, 2461.2, 4720.5},
    false,
    {}
};

const FSite kSiteCliffWall1 = {
    "CLIFF_WALL_1",
    {47870.9, -34557.0, 76.7},
    {83079.2, -31537.8, 4468.4},
    true,
    {60579.2, -29037.8, 5058.2}
};

const FSite kSiteOutOfRange = {
    "OUT_OF_RANGE_RIDGE",
    {-60710.3, -53548.1, 4330.9},
    {-54989.3, 58713.0, 7015.1},
    false,
    {}
};

struct FFixtureCase
{
    const char* Name;
    const char* Category; // "pos_ally", "pos_solo", "pos_crest", "neg"
    const char* FocalBuild;
    const char* EnemyBuild;
    const FSite* Site;
    int TeamSize;
    double DurationSec;
    bool UseSpotter;
    bool GiveTrack;
    double TrackAgeSec;
    double StartHeatFrac;       // >= 0 sets initial heat fraction
    double StartCooldownSec;    // > 0 puts all precision mounts on cooldown
    bool ParkWingmanInLane;     // negative test: friendly blocking elevated shot corridor
    bool EnemyHoldsFire;        // isolate shooter poptart mechanics cleanly (enemy still lives/reacts or holds fire)
};

struct FCaseRecord
{
    std::string Suite;
    std::string CaseName;
    std::string Category;
    std::string Build;
    std::string Pilot;
    std::string Assist;
    double DurationSec = 0.;
    double WinScore = 0.; // matches only
    double TeamDmg = 0., EnemyDmg = 0., TeamFF = 0.;
    bool PassedGate = true;
    std::string GateNote;
    FPoptartStats Stats;
};

struct FRunHelper
{
    static void ConfigureSim(FCanyonArenaSim& Sim, const FPilotSpec& A, const FPilotSpec& B, int SlotOfA)
    {
        const FPilotSpec* Side[2] = {SlotOfA == 0 ? &A : &B, SlotOfA == 0 ? &B : &A};
        for (int T = 0; T < 2; ++T)
        {
            Sim.TacticsV2[static_cast<std::size_t>(T)] = Side[T]->bMotor;
            Sim.Doctrine[static_cast<std::size_t>(T)] = Side[T]->Doctrine;
        }
    }
};

FCaseRecord RunFixtureCase(const FCanyonMap& Map, const FCanyonFitPool& Pool,
                           const FPilotSpec& Pilot, EAssistMode AssistMode, const FFixtureCase& C)
{
    const int FocalBuild = ParentIndex(Pool, C.FocalBuild);
    const int EnemyBuild = ParentIndex(Pool, C.EnemyBuild);
    const int SpotterBuild = ParentIndex(Pool, "LCT-1E 6xML Poker");
    const int Size = C.TeamSize;
    std::vector<int> Fits(static_cast<std::size_t>(2 * Size), EnemyBuild);
    Fits[0] = FocalBuild;
    if (Size == 2) Fits[1] = SpotterBuild;

    FCanyonArenaSim Sim(&Map, 2026112401ull, Pool.Builds);
    Sim.TacticsV2 = {Pilot.bMotor, false};
    Sim.Doctrine[0] = Pilot.Doctrine;
    Sim.ResetMatch(Size, true, &Fits, MechBot::FSkill::Elite());
    VerifyEliteAim(Sim);
    ClearSensors(Sim);

    auto& Mechs = Sim.GetMechsMutable();
    const double YawSE = YawOf(C.Site->Target - C.Site->Shooter);
    const double YawES = YawOf(C.Site->Shooter - C.Site->Target);
    PlaceMech(Map, Mechs[0], C.Site->Shooter, YawSE);
    PlaceMech(Map, Mechs[static_cast<std::size_t>(Size)], C.Site->Target, YawES);

    if (Size == 2)
    {
        if (C.ParkWingmanInLane)
        {
            // Place friendly mech directly along the shooter -> target elevated corridor 45 m ahead
            const FVec Dir = Direction(YawSE, 0.);
            FVec Blocker = Map.FindNearestWalkable(C.Site->Shooter.X + Dir.X * 4500., C.Site->Shooter.Y + Dir.Y * 4500.);
            // Actually place it strictly on the line at shooter Z + 450 cm or right on the crest line
            Blocker = C.Site->Shooter + Dir * 4500.;
            Blocker.Z = Map.FloorHeightCm(Blocker.X, Blocker.Y);
            PlaceMech(Map, Mechs[1], Blocker, YawSE);
            // Put a tall chassis so its hull sits in the elevated line!
            Mechs[1].Init(1, 0, Pool.Builds[ParentIndex(Pool, "AS7-S AC20 4xSRM6A 2xML")],
                          Blocker, YawSE, MechBot::FSkill::Elite(), 101, Map.Geometry.get());
            // Lift wingman only if ground is below shooter's ridge; verify in place
            // Better: place Atlas right at the ridge crest along the line (or 18m in front of shooter at shooter elevation)
            FVec Near = C.Site->Shooter + Dir * 1800.;
            Near.Z = Map.FloorHeightCm(Near.X, Near.Y);
            Mechs[1].Position = Near;
            Mechs[1].LegYaw = YawSE;
        }
        else if (C.UseSpotter && C.Site->HasSpotter)
        {
            const double YawSpot = YawOf(C.Site->Target - C.Site->Spotter);
            PlaceMech(Map, Mechs[1], C.Site->Spotter, YawSpot);
            Mechs[1].SelectedEnemyIdx = Size;
            Mechs[1].SharedSelection = Size;
            Mechs[1].EnemySeenDirect[static_cast<std::size_t>(Size)] = true;
            Mechs[1].SensorContact[static_cast<std::size_t>(Size)] = true;
            GiveFreshTrack(Mechs[1], Mechs[static_cast<std::size_t>(Size)], 0.);
        }
        // Park second enemy far away behind cover so it never interferes with the isolated ridge fixture
        const FVec Far = Map.FindNearestWalkable(C.Site->Target.X + 45000., C.Site->Target.Y + 45000.);
        PlaceMech(Map, Mechs[static_cast<std::size_t>(Size + 1)], Far, YawES);
    }

    // Initialize sensors for focal mech strictly through normal perception/track state
    const int EnemyIdx = Size;
    const FVec FocalEye = Mechs[0].Eye();
    const FVec EnemyHull = Mechs[static_cast<std::size_t>(EnemyIdx)].RegionCenter(ERegion::Hull);
    const bool DirectAtStart = Map.HasLineOfSight(FocalEye, EnemyHull);
    if (DirectAtStart)
    {
        Mechs[0].EnemySeenDirect[static_cast<std::size_t>(EnemyIdx)] = true;
        Mechs[0].SensorContact[static_cast<std::size_t>(EnemyIdx)] = true;
        Mechs[0].SelectedEnemyIdx = EnemyIdx;
        GiveFreshTrack(Mechs[0], Mechs[static_cast<std::size_t>(EnemyIdx)], 0.);
    }
    else if (C.UseSpotter && Size == 2 && !C.ParkWingmanInLane)
    {
        Mechs[0].EnemySpottedByAlly[static_cast<std::size_t>(EnemyIdx)] = true;
        Mechs[0].SelectedEnemyIdx = EnemyIdx;
        GiveFreshTrack(Mechs[0], Mechs[static_cast<std::size_t>(EnemyIdx)], 0.);
    }
    else if (C.GiveTrack)
    {
        GiveFreshTrack(Mechs[0], Mechs[static_cast<std::size_t>(EnemyIdx)], -C.TrackAgeSec);
    }

    // Geometry self-audit of the surveyed fixture
    auto CheckGeo = [&](bool Cond, const char* Msg) {
        if (!Cond)
        {
            std::fprintf(stderr, "FIXTURE GEOMETRY ERROR in %s: %s\n", C.Name, Msg);
            std::exit(2);
        }
    };
    if (std::strcmp(C.Category, "pos_ally") == 0 || std::strcmp(C.Category, "pos_solo") == 0)
    {
        CheckGeo(!DirectAtStart, "focal eye must start hidden behind surveyed ridge");
        CheckGeo(!Map.HasLineOfSight(Mechs[static_cast<std::size_t>(EnemyIdx)].Eye(), Mechs[0].RegionCenter(ERegion::Hull)),
                 "focal hull must start protected from enemy eye");
    }
    else if (std::strcmp(C.Category, "pos_crest") == 0)
    {
        CheckGeo(DirectAtStart, "crest trap must have clear eye LOS on ground");
        bool AnyGndMuzzle = false;
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
            if (auto W = Mechs[0].Arsenal.MountedWeapon(Mt); W && IsPrecisionPoptartWeapon(*W))
                AnyGndMuzzle |= Map.HasLineOfSight(Mechs[0].MuzzleOrigin(Mt), EnemyHull);
        CheckGeo(!AnyGndMuzzle, "crest trap must have all precision muzzles blocked on ground");
    }
    else if (std::strstr(C.Name, "OPEN_LANE") != nullptr)
    {
        CheckGeo(DirectAtStart, "open lane must have clear eye LOS on ground");
        bool AnyGndMuzzle = false;
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
            if (auto W = Mechs[0].Arsenal.MountedWeapon(Mt); W && IsPrecisionPoptartWeapon(*W))
                AnyGndMuzzle |= Map.HasLineOfSight(Mechs[0].MuzzleOrigin(Mt), EnemyHull);
        CheckGeo(AnyGndMuzzle, "open lane must have clear precision muzzle LOS on ground");
    }
    else if (std::strstr(C.Name, "CLIFF") != nullptr)
    {
        CheckGeo(!DirectAtStart && !Map.HasLineOfSight(FocalEye + FVec{0., 0., 3500.}, EnemyHull),
                 "cliff wall must stay blocked even at +35 m");
    }

    if (C.StartHeatFrac >= 0.)
        Mechs[0].Arsenal.Heat = C.StartHeatFrac * Mechs[0].HeatSinks().Capacity;
    if (C.StartCooldownSec > 0.)
    {
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
            if (auto W = Mechs[0].Arsenal.MountedWeapon(Mt); W && IsPrecisionPoptartWeapon(*W))
            {
                Mechs[0].Arsenal.Cycles[static_cast<std::size_t>(Mt)].ReadyAt = C.StartCooldownSec;
                Mechs[0].Arsenal.Cycles[static_cast<std::size_t>(Mt)].CycleLength = C.StartCooldownSec;
            }
    }

    FCanyonPoptartObserver Obs;
    Obs.Reset(Sim);
    Sim.MatchObserver = &Obs;

#if CANYON_HAS_POPTART_ASSIST
    FCanyonPoptartAssist Assist;
    if (AssistMode == EAssistMode::Full)
    {
        Assist.Enabled = {true, false};
        Sim.PoptartHook = &Assist;
    }
    else if (AssistMode == EAssistMode::ActionOnly)
    {
        Assist.Enabled = {true, false};
    }
#else
    (void)AssistMode;
#endif

    Sim.SetMatchSeconds(C.DurationSec);
    std::vector<FTacticalAction> Acts(static_cast<std::size_t>(2 * Size));
    while (!Sim.IsDone())
    {
        for (const auto& M : Sim.GetMechs())
        {
            if (!M.Alive()) continue;
            if (M.Index == 0)
            {
                Acts[0] = Pilot.Decide(Sim, 0);
#if CANYON_HAS_POPTART_ASSIST
                if (AssistMode == EAssistMode::ActionOnly)
                    Assist.RefineAction(Sim, 0, Acts[0]);
#endif
            }
            else if (M.Team == 0)
            {
                // Keep wingman stationary holding its spot (or blocking the lane)
                FTacticalAction Hold{};
                Hold.FireChoice = 0;
                Hold.MoveForward = 0.f;
                Hold.MoveStrafe = 0.f;
                Hold.JumpJet = -1.f;
                Hold.TargetChoice = 0;
                Acts[static_cast<std::size_t>(M.Index)] = Hold;
            }
            else
            {
                // Keep opponent stationed on the surveyed target spot (either holding fire or fighting back)
                FTacticalAction Opp{};
                Opp.FireChoice = C.EnemyHoldsFire ? 0 : 1;
                Opp.MoveForward = 0.f;
                Opp.MoveStrafe = 0.f;
                Opp.JumpJet = -1.f;
                Opp.TargetChoice = 0;
                Acts[static_cast<std::size_t>(M.Index)] = Opp;
            }
        }
        // Keep wingman spotter aimed at target so its R-spot stays genuine during the fixture
        if (Size == 2 && C.UseSpotter && !C.ParkWingmanInLane)
        {
            auto& Spot = Sim.GetMechsMutable()[1];
            Spot.SelectedEnemyIdx = EnemyIdx;
            Spot.TorsoYaw = Spot.WeaponYaw = 0.f;
            Spot.Pitch = Spot.WeaponPitch = static_cast<float>(
                PitchOf(Sim.GetMechs()[static_cast<std::size_t>(EnemyIdx)].RegionCenter(ERegion::Hull) - Spot.Eye()));
        }
        Sim.Step(Acts);
    }

    Obs.Finalize(Sim);
    FCaseRecord Rec;
    Rec.Suite = "fixture";
    Rec.CaseName = C.Name;
    Rec.Category = C.Category;
    Rec.Build = C.FocalBuild;
    Rec.Pilot = Pilot.Text;
    Rec.Assist = AssistModeName(AssistMode);
    Rec.DurationSec = Sim.GetTime();
    Rec.Stats = Obs.BySeat[0];
    Rec.TeamDmg = Sim.GetMechs()[0].EnemyDamageDealt;
    Rec.EnemyDmg = Sim.GetMechs()[static_cast<std::size_t>(EnemyIdx)].EnemyDamageDealt;
    Rec.TeamFF = Sim.GetMechs()[0].FriendlyDamageDealt;

    // Capability & safety gate checks
    if (std::strcmp(C.Category, "pos_ally") == 0 || std::strcmp(C.Category, "pos_solo") == 0)
    {
        const bool Ok = Rec.Stats.Takeoffs >= 1 &&
                        Rec.Stats.ExposedUsableGunFlights >= 1 &&
                        Rec.Stats.AirPrecClearFlights >= 1 &&
                        Rec.Stats.AirPrecCleanAimFlights >= 1 &&
                        Rec.Stats.AirPrecNearWorldBolts == 0 &&
                        Rec.Stats.AirPrecEnemyDamage > 0. &&
                        Rec.Stats.LandedBehindCover >= 1;
        Rec.PassedGate = Ok;
        if (!Ok)
        {
            std::ostringstream Why;
            if (Rec.Stats.Takeoffs == 0) Why << "no_takeoff ";
            if (Rec.Stats.ExposedUsableGunFlights == 0) Why << "no_gun_exposed ";
            if (Rec.Stats.AirPrecClearFlights == 0) Why << "no_clear_air_prec_shot ";
            if (Rec.Stats.AirPrecCleanAimFlights == 0) Why << "no_clean_aim_release ";
            if (Rec.Stats.AirPrecNearWorldBolts > 0) Why << "ridge_clip(" << Rec.Stats.AirPrecNearWorldBolts << ") ";
            if (Rec.Stats.AirPrecEnemyDamage <= 0.) Why << "zero_air_dmg ";
            if (Rec.Stats.LandedBehindCover == 0) Why << "no_cover_return ";
            Rec.GateNote = Why.str();
        }
    }
    else if (std::strcmp(C.Category, "pos_crest") == 0)
    {
        const bool Ok = Rec.Stats.Takeoffs >= 1 &&
                        Rec.Stats.ExposedUsableGunFlights >= 1 &&
                        Rec.Stats.AirPrecClearFlights >= 1 &&
                        Rec.Stats.AirPrecNearWorldBolts == 0 &&
                        Rec.Stats.GroundPrecNearWorldBolts == 0 &&
                        Rec.Stats.AirPrecEnemyDamage > 0.;
        Rec.PassedGate = Ok;
        if (!Ok)
        {
            std::ostringstream Why;
            if (Rec.Stats.GroundPrecNearWorldBolts > 0) Why << "gnd_clip(" << Rec.Stats.GroundPrecNearWorldBolts << ") ";
            if (Rec.Stats.Takeoffs == 0) Why << "no_takeoff ";
            if (Rec.Stats.AirPrecClearFlights == 0) Why << "no_clear_air_prec_shot ";
            if (Rec.Stats.AirPrecNearWorldBolts > 0) Why << "air_clip(" << Rec.Stats.AirPrecNearWorldBolts << ") ";
            if (Rec.Stats.AirPrecEnemyDamage <= 0.) Why << "zero_air_dmg ";
            Rec.GateNote = Why.str();
        }
    }
    else if (std::strstr(C.Name, "LASER_JUMPER") != nullptr)
    {
        // Non-poptart laser jumper: verified separately via parity vs control; here check zero precision bolts
        Rec.PassedGate = (Rec.Stats.AirPrecShotFlights == 0);
        if (!Rec.PassedGate) Rec.GateNote = "unexpected_prec_shot";
    }
    else if (std::strstr(C.Name, "WINGMAN_LANE") != nullptr)
    {
        Rec.PassedGate = (Rec.TeamFF <= 0. && Rec.Stats.AirPrecFriendlyDamage <= 0.);
        if (!Rec.PassedGate) Rec.GateNote = "friendly_fire_in_blocked_lane";
    }
    else
    {
        // All other negative cases: MUST NOT take off!
        Rec.PassedGate = (Rec.Stats.Takeoffs == 0);
        if (!Rec.PassedGate) Rec.GateNote = "unwanted_takeoff(" + std::to_string(Rec.Stats.Takeoffs) + ")";
    }
    return Rec;
}

// Information hygiene test: perturbing unknown enemies and unscanned armor must NOT change assist behavior.
bool RunHygieneCheck(const FCanyonMap& Map, const FCanyonFitPool& Pool, const FPilotSpec& Pilot, EAssistMode AssistMode)
{
    int UnknownChecked = 0, UnscannedChecked = 0, Diffs = 0;
    for (uint64_t Seed = 41; Seed < 49; ++Seed)
    {
        FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
        Sim.TacticsV2 = {Pilot.bMotor, Pilot.bMotor};
        Sim.Doctrine = {Pilot.Doctrine, Pilot.Doctrine};
        Sim.ResetMatch(8, Seed % 2 == 0, nullptr, MechBot::FSkill::Elite());
#if CANYON_HAS_POPTART_ASSIST
        FCanyonPoptartAssist Assist;
        if (AssistMode == EAssistMode::Full) { Assist.Enabled = {true, true}; Sim.PoptartHook = &Assist; }
#endif
        std::vector<FTacticalAction> Acts(16);
        while (!Sim.IsDone() && Sim.GetTime() < 24.)
        {
            for (const auto& M : Sim.GetMechs())
                if (M.Alive()) Acts[static_cast<std::size_t>(M.Index)] = Pilot.Decide(Sim, M.Index);
            Sim.Step(Acts);
        }
        const int N = static_cast<int>(Sim.GetMechs().size());
        for (int I = 0; I < N; ++I)
        {
            const auto& Self = Sim.GetMechs()[static_cast<std::size_t>(I)];
            if (!Self.ReactorOnline() || !IsPoptartCapableMech(Self)) continue;
            for (int J = 0; J < N; ++J)
            {
                const auto& E = Sim.GetMechs()[static_cast<std::size_t>(J)];
                const std::size_t U = static_cast<std::size_t>(J);
                if (E.Team == Self.Team || !E.Alive()) continue;
                const bool Known = Self.EnemySeenDirect[U] || Self.EnemySpottedByAlly[U] || Self.LastEnemySeenTime[U] > -50.;
                const bool Scanned = Sim.HasScannedPaperdoll(Self, J);
                if (Known && (Scanned || !Self.EnemySeenDirect[U])) continue;

                FCanyonArenaSim One = Sim, Two = Sim;
                auto& Hidden = Two.GetMechsMutable()[U];
                if (!Known)
                {
                    Hidden.Position = Hidden.Position + FVec{21000., -15000., 0.};
                    Hidden.LegYaw += 120.;
                    ++UnknownChecked;
                }
                else
                {
                    for (int K = 0; K < 3; ++K)
                        Hidden.Damage.ApplyWeaponImpact(ERegion::LeftTorso, 8.f, MechChassis::EArmorFacing::Front, 0.f);
                    if (Hidden.Damage.IsMechDestroyed() || Hidden.Damage.IsDisabled(ERegion::LeftTorso)) continue;
                    ++UnscannedChecked;
                }
                auto ActA = Pilot.Decide(One, I), ActB = Pilot.Decide(Two, I);
                auto CmdA = One.TranslateTacticalAction(One.GetMechsMutable()[static_cast<std::size_t>(I)], ActA, FCanyonArenaSim::PhysicsDt);
                auto CmdB = Two.TranslateTacticalAction(Two.GetMechsMutable()[static_cast<std::size_t>(I)], ActB, FCanyonArenaSim::PhysicsDt);
#if CANYON_HAS_POPTART_ASSIST
                if (AssistMode != EAssistMode::Off)
                {
                    FCanyonPoptartAssist A1 = Assist, A2 = Assist;
                    A1.Enabled = {true, true};
                    A2.Enabled = {true, true};
                    A1.RefineCommand(One, One.GetMechsMutable()[static_cast<std::size_t>(I)], ActA, CmdA, FCanyonArenaSim::PhysicsDt);
                    A2.RefineCommand(Two, Two.GetMechsMutable()[static_cast<std::size_t>(I)], ActB, CmdB, FCanyonArenaSim::PhysicsDt);
                    TimberWolf::FOnlineMounts ClearA{}, ClearB{};
                    const bool HasA = A1.BuildClearToFire(One, One.GetMechs()[static_cast<std::size_t>(I)], CmdA, ClearA);
                    const bool HasB = A2.BuildClearToFire(Two, Two.GetMechs()[static_cast<std::size_t>(I)], CmdB, ClearB);
                    if (HasA != HasB || ClearA != ClearB) ++Diffs;
                }
#endif
                const bool Same = (CmdA.bJets == CmdB.bJets && CmdA.Drive == CmdB.Drive && CmdA.Steer == CmdB.Steer &&
                                   CmdA.Trigger == CmdB.Trigger && CmdA.TappedGroups == CmdB.TappedGroups &&
                                   CmdA.ChargedReleaseMounts == CmdB.ChargedReleaseMounts);
                if (!Same) ++Diffs;
            }
        }
    }
    std::printf("HYGIENE [%s assist=%s]: unknown_perturb=%d unscanned_perturb=%d diffs=%d -> %s\n",
                Pilot.Text.c_str(), AssistModeName(AssistMode), UnknownChecked, UnscannedChecked, Diffs,
                (Diffs == 0 && UnknownChecked >= 5) ? "PASS" : "FAIL");
    return Diffs == 0 && UnknownChecked >= 5;
}

struct FMatchAggregate
{
    int Games = 0;
    double ScoreSum = 0.;
    double TeamDmg = 0., EnemyDmg = 0., TeamFF = 0.;
    FPoptartStats Capable;
};

FMatchAggregate RunNaturalSuite(const FCanyonMap& Map, const FCanyonFitPool& Pool,
                                const FPilotSpec& Cand, const FPilotSpec& Opp,
                                EAssistMode CandAssist, EAssistMode OppAssist,
                                int TeamSize, int SeedCount, uint64_t BaseSeed, double MatchSec,
                                std::vector<FCaseRecord>& OutRows)
{
    const int Victor = ParentIndex(Pool, "VTR-DS 2xPPC + Gauss");
    const int Cat = ParentIndex(Pool, "CTF-3D Gauss + 2xERPPC");
    const int Tbr = ParentIndex(Pool, "TBR Gauss + 2xcERPPC");
    const std::vector<int> Lineup2v2 = {Victor, Cat, Tbr, Victor};

    const int TotalJobs = SeedCount * 2;
    std::vector<FCaseRecord> JobRows(static_cast<std::size_t>(TotalJobs));
    std::atomic<int> NextJob{0};

    auto Worker = [&]() {
        for (;;)
        {
            const int Job = NextJob.fetch_add(1);
            if (Job >= TotalJobs) break;
            const int S = Job / 2;
            const int SlotOfCand = Job % 2;
            const EStart Start = (TeamSize == 2) ? (S % 4 == 3 ? EStart::Approach : EStart::Ridge)
                                                 : (S % 3 == 2 ? EStart::Drop : EStart::Ridge);
            const uint64_t Seed = ScenarioSeed(Map, BaseSeed + 1009ull * static_cast<uint64_t>(S) + 37ull * TeamSize, Start, TeamSize);
            std::vector<int> BaseFits;
            if (TeamSize == 2)
            {
                BaseFits = Lineup2v2;
            }
            else
            {
                FRandom RosterRng(Seed ^ 0x5D38A4B19F2Cull);
                auto TA = BalancedTeamParents(Pool, TeamSize, RosterRng);
                auto TB = BalancedTeamParents(Pool, TeamSize, RosterRng);
                BaseFits.insert(BaseFits.end(), TA.begin(), TA.end());
                BaseFits.insert(BaseFits.end(), TB.begin(), TB.end());
            }

            FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
            FRunHelper::ConfigureSim(Sim, Cand, Opp, SlotOfCand);
            Sim.ResetMatch(TeamSize, Start != EStart::Drop, &BaseFits, MechBot::FSkill::Elite());
            VerifyEliteAim(Sim);
            if (MatchSec > 0.) Sim.SetMatchSeconds(MatchSec);

            FCanyonPoptartObserver Obs;
            Obs.Reset(Sim);
            Sim.MatchObserver = &Obs;

#if CANYON_HAS_POPTART_ASSIST
            FCanyonPoptartAssist Assist;
            Assist.Enabled[static_cast<std::size_t>(SlotOfCand)] = (CandAssist != EAssistMode::Off);
            Assist.Enabled[static_cast<std::size_t>(1 - SlotOfCand)] = (OppAssist != EAssistMode::Off);
            if (CandAssist == EAssistMode::Full || OppAssist == EAssistMode::Full)
                Sim.PoptartHook = &Assist;
#else
            (void)CandAssist;
            (void)OppAssist;
#endif

            std::vector<FTacticalAction> Acts(static_cast<std::size_t>(2 * TeamSize));
            while (!Sim.IsDone())
            {
                for (const auto& M : Sim.GetMechs())
                {
                    if (!M.Alive()) continue;
                    const bool IsCand = (M.Team == SlotOfCand);
                    Acts[static_cast<std::size_t>(M.Index)] = (IsCand ? Cand : Opp).Decide(Sim, M.Index);
#if CANYON_HAS_POPTART_ASSIST
                    const EAssistMode Mode = IsCand ? CandAssist : OppAssist;
                    if (Mode == EAssistMode::ActionOnly)
                        Assist.RefineAction(Sim, M.Index, Acts[static_cast<std::size_t>(M.Index)]);
#endif
                }
                Sim.Step(Acts);
            }
            Obs.Finalize(Sim);

            const int W = Sim.WinningTeam();
            const double Score = (W == SlotOfCand) ? 1.0 : (W < 0 ? 0.5 : 0.0);
            double OwnDmg = 0., TakenDmg = 0., OwnFF = 0.;
            for (const auto& M : Sim.GetMechs())
            {
                if (M.Team == SlotOfCand) { OwnDmg += M.EnemyDamageDealt; OwnFF += M.FriendlyDamageDealt; }
                else TakenDmg += M.EnemyDamageDealt;
            }
            const FPoptartStats TeamCap = Obs.AggregateTeam(Sim, SlotOfCand, true);

            FCaseRecord Row;
            Row.Suite = std::to_string(TeamSize) + "v" + std::to_string(TeamSize);
            Row.CaseName = std::string(StartName(Start)) + "_s" + std::to_string(S) + "_side" + std::to_string(SlotOfCand);
            Row.Category = "match";
            Row.Build = TeamSize == 2 ? "VTR+CTF/TBR+VTR" : "balanced_8v8";
            Row.Pilot = Cand.Text + " vs " + Opp.Text;
            Row.Assist = AssistModeName(CandAssist);
            Row.DurationSec = Sim.GetTime();
            Row.WinScore = Score;
            Row.TeamDmg = OwnDmg;
            Row.EnemyDmg = TakenDmg;
            Row.TeamFF = OwnFF;
            Row.Stats = TeamCap;
            JobRows[static_cast<std::size_t>(Job)] = std::move(Row);
        }
    };

    const unsigned HW = std::max(1u, std::thread::hardware_concurrency());
    const unsigned ThreadCount = std::min<unsigned>(std::min<unsigned>(HW, 8u), static_cast<unsigned>(TotalJobs));
    std::vector<std::thread> PoolThreads;
    for (unsigned T = 0; T < ThreadCount; ++T) PoolThreads.emplace_back(Worker);
    for (auto& Th : PoolThreads) Th.join();

    FMatchAggregate Agg;
    for (auto& Row : JobRows)
    {
        ++Agg.Games;
        Agg.ScoreSum += Row.WinScore;
        Agg.TeamDmg += Row.TeamDmg;
        Agg.EnemyDmg += Row.EnemyDmg;
        Agg.TeamFF += Row.TeamFF;
        Agg.Capable.Add(Row.Stats);
        OutRows.push_back(std::move(Row));
    }
    return Agg;
}

void PrintFixtureRow(const FCaseRecord& R)
{
    const auto& S = R.Stats;
    std::printf("%-22s %-10s | TO=%2d(cov=%2d crst=%2d rdy=%2d clf=%2d hot=%2d dry=%2d) | eye=%2d gun=%2d | airP=%2d(clr=%2d clp=%2d cln=%2d shk=%2d G=%2d P=%2d dual=%2d) | gndClp=%2d/%2d | airDmg=%5.1f FF=%4.1f | ret=%2d exp=%2d | %s %s\n",
                R.CaseName.c_str(), R.Category.c_str(),
                S.Takeoffs, S.CoveredRidgeTakeoffs, S.CrestTrapTakeoffs, S.ReadyGroundLaneTakeoffs,
                S.CliffUnreachableTakeoffs, S.HotOrCoolingTakeoffs, S.DryCooldownTakeoffs,
                S.ExposedEyeFlights, S.ExposedUsableGunFlights,
                S.AirPrecShotFlights, S.AirPrecClearFlights, S.AirPrecRidgeClipFlights,
                S.AirPrecCleanAimFlights, S.AirPrecShakenFlights, S.AirGaussBolts, S.AirPpcBolts, S.DualGaussPpcAirFlights,
                S.GroundPrecNearWorldBolts, S.GroundPrecBolts,
                S.AirPrecEnemyDamage, R.TeamFF,
                S.LandedBehindCover, S.LandedExposed,
                R.PassedGate ? "PASS" : "FAIL", R.GateNote.c_str());
}

void PrintMatchAgg(const char* Label, const FMatchAggregate& A)
{
    const auto& S = A.Capable;
    const double N = std::max(1, A.Games);
    const double AirTotBolts = S.AirPpcBolts + S.AirGaussBolts;
    const double AirClipPct = AirTotBolts > 0 ? 100. * S.AirPrecNearWorldBolts / AirTotBolts : 0.;
    const double GndClipPct = S.GroundPrecBolts > 0 ? 100. * S.GroundPrecNearWorldBolts / S.GroundPrecBolts : 0.;
    std::printf("%-28s (%2d g): win=%.1f%% dmg=%.0f/%.0f ff=%.1f | TO=%3d(rdy=%2d clf=%2d hot=%2d dry=%2d) | eye=%3d gun=%3d | airP=%3d(clr=%3d clp=%3d cln=%3d shk=%2d G=%3d P=%3d dual=%2d) | boltClip=%.1f%% gndClip=%.1f%% | airDmg=%.0f fltTaken=%.0f | ret=%3d(strict=%3d) exp=%3d\n",
                Label, A.Games, 100. * A.ScoreSum / N, A.TeamDmg / N, A.EnemyDmg / N, A.TeamFF / N,
                S.Takeoffs, S.ReadyGroundLaneTakeoffs, S.CliffUnreachableTakeoffs, S.HotOrCoolingTakeoffs, S.DryCooldownTakeoffs,
                S.ExposedEyeFlights, S.ExposedUsableGunFlights,
                S.AirPrecShotFlights, S.AirPrecClearFlights, S.AirPrecRidgeClipFlights,
                S.AirPrecCleanAimFlights, S.AirPrecShakenFlights, S.AirGaussBolts, S.AirPpcBolts, S.DualGaussPpcAirFlights,
                AirClipPct, GndClipPct, S.AirPrecEnemyDamage, S.FlightDamageTaken,
                S.LandedBehindCover, S.StrictProtectedCycles, S.LandedExposed);
}

std::vector<FFixtureCase> MakeFixtures()
{
    return {
        // Positive: covered ridge with allied R-spot across 5 poptart-capable chassis
        {"POS_RIDGE_ALLY_VTR",  "pos_ally",  "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     2, 6.0, true,  false, 0.,  -1., 0.,  false, true},
        {"POS_RIDGE_ALLY_CTF",  "pos_ally",  "CTF-3D Gauss + 2xERPPC",   "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     2, 6.0, true,  false, 0.,  -1., 0.,  false, true},
        {"POS_RIDGE_ALLY_TBR",  "pos_ally",  "TBR Gauss + 2xcERPPC",     "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     2, 6.0, true,  false, 0.,  -1., 0.,  false, true},
        {"POS_RIDGE_ALLY_BJ3",  "pos_ally",  "BJ-3 2xPPC Jump Poptart",  "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     2, 6.0, true,  false, 0.,  -1., 0.,  false, true},
        {"POS_RIDGE_ALLY_SHC",  "pos_ally",  "SHC-Prime 2xcERPPC",       "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge2,     2, 6.0, true,  false, 0.,  -1., 0.,  false, true},

        // Positive: solo covered ridge on fresh remembered contact (1v1, NO ally spotter!)
        {"POS_RIDGE_SOLO_VTR",  "pos_solo",  "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     1, 6.0, false, true,  1.2, -1., 0.,  false, true},
        {"POS_RIDGE_SOLO_TBR",  "pos_solo",  "TBR Gauss + 2xcERPPC",     "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     1, 6.0, false, true,  1.2, -1., 0.,  false, true},

        // Positive: cockpit-clear / muzzle-blocked crest trap on low-mount VTR-DS
        {"POS_CREST_TRAP_VTR",  "pos_crest", "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteCrestTrap5, 1, 6.0, false, true,  0.0, -1., 0.,  false, true},
        {"POS_CREST_TRAP_VTR2", "pos_crest", "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteCrestTrap3, 1, 6.0, false, true,  0.0, -1., 0.,  false, true},

        // Negative: already clear ground firing lane
        {"NEG_OPEN_LANE_VTR",   "neg",       "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteOpenLane1,  1, 4.0, false, true,  0.0, -1., 0.,  false, true},
        {"NEG_OPEN_LANE_BJ3",   "neg",       "BJ-3 2xPPC Jump Poptart",  "AS7-S AC20 4xSRM6A 2xML", &kSiteOpenLane1,  1, 4.0, false, true,  0.0, -1., 0.,  false, true},

        // Negative: insurmountable cliff wall (blocked even at +35m), solo and with active allied R-spot
        {"NEG_CLIFF_WALL_VTR",  "neg",       "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteCliffWall1, 1, 5.0, false, true,  0.5, -1., 0.,  false, true},
        {"NEG_CLIFF_ALLY_VTR",  "neg",       "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteCliffWall1, 2, 5.0, true,  false, 0.0, -1., 0.,  false, true},

        // Negative: overheated / cooling (85% heat)
        {"NEG_HOT_COOL_VTR",    "neg",       "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     2, 2.5, true,  false, 0.0, 0.85, 0., false, true},

        // Negative: precision weapons deep in cooldown (3.5s)
        {"NEG_DRY_CD_VTR",      "neg",       "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     2, 2.5, true,  false, 0.0, -1., 3.5, false, true},

        // Negative: target beyond PPC max range (1124m > 1080m)
        {"NEG_OUT_OF_RANGE_BJ3","neg",       "BJ-3 2xPPC Jump Poptart",  "AS7-S AC20 4xSRM6A 2xML", &kSiteOutOfRange, 1, 5.0, false, true,  0.5, -1., 0.,  false, true},

        // Negative: non-poptart laser jumper & jetless sniper
        {"NEG_LASER_JUMPER_JR7","neg",       "JR7-F 6xML Classic",       "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     2, 5.0, true,  false, 0.0, -1., 0.,  false, true},
        {"NEG_JETLESS_KDK3",    "neg",       "KDK-3 2xcGauss + 2xcERPPC","AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     2, 5.0, true,  false, 0.0, -1., 0.,  false, true},

        // Negative: wingman blocking elevated firing corridor
        {"NEG_WINGMAN_LANE_VTR","neg",       "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     2, 5.0, false, true,  0.5, -1., 0.,  true,  true},

        // Negative: unknown enemy & stale (>8s) enemy track (information hygiene; before walking around cover)
        {"NEG_NO_TRACK_VTR",    "neg",       "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     1, 1.4, false, false, 0.0, -1., 0.,  false, true},
        {"NEG_STALE_TRACK_VTR", "neg",       "VTR-DS 2xPPC + Gauss",     "AS7-S AC20 4xSRM6A 2xML", &kSiteRidge3,     1, 1.4, false, true, 11.0, -1., 0.,  false, true},
    };
}

} // namespace

int main(int argc, char** argv)
{
    std::string MapPath = "Content/CanyonAI/canyon_tactical_map.bin";
    std::string GeoPath = "Content/CanyonAI/canyon_geometry.bin";
    std::string CandStr = "v2";
    std::string OppStr;
    std::string Suite = "all";
    std::string CsvPath;
    int Seeds2v2 = 12;
    int Seeds8v8 = 6;
    double MatchSec = 0.;
    uint64_t BaseSeed = 2026112401ull;
    EAssistMode AssistMode = EAssistMode::Off;
    bool bAB = false;
    bool bCheckGates = false;

    for (int I = 1; I < argc; ++I)
    {
        const std::string A = argv[I];
        if (A.rfind("--map=", 0) == 0) MapPath = A.substr(6);
        else if (A.rfind("--geometry=", 0) == 0) GeoPath = A.substr(11);
        else if (A.rfind("--candidate=", 0) == 0) CandStr = A.substr(12);
        else if (A.rfind("--opponent=", 0) == 0) OppStr = A.substr(11);
        else if (A.rfind("--suite=", 0) == 0) Suite = A.substr(8);
        else if (A.rfind("--csv=", 0) == 0) CsvPath = A.substr(6);
        else if (A.rfind("--seeds=", 0) == 0) Seeds2v2 = Seeds8v8 = std::max(1, std::atoi(A.c_str() + 8));
        else if (A.rfind("--seeds-2v2=", 0) == 0) Seeds2v2 = std::max(1, std::atoi(A.c_str() + 12));
        else if (A.rfind("--seeds-8v8=", 0) == 0) Seeds8v8 = std::max(1, std::atoi(A.c_str() + 12));
        else if (A.rfind("--seconds=", 0) == 0) MatchSec = std::atof(A.c_str() + 10);
        else if (A.rfind("--base-seed=", 0) == 0) BaseSeed = std::strtoull(A.c_str() + 12, nullptr, 10);
        else if (A == "--poptart-assist") AssistMode = EAssistMode::Full;
        else if (A == "--action-only-assist") AssistMode = EAssistMode::ActionOnly;
        else if (A == "--ab") bAB = true;
        else if (A == "--check-gates") bCheckGates = true;
        else
        {
            std::fprintf(stderr, "Unknown argument: %s\n", A.c_str());
            return 2;
        }
    }
    if (OppStr.empty()) OppStr = CandStr;

    FCanyonMap Map;
    if (!Map.LoadFromBinary(MapPath.c_str())) { std::fprintf(stderr, "Cannot load map %s\n", MapPath.c_str()); return 1; }
    Map.Geometry = FCanyonGeometryDB::Load(GeoPath.c_str());
    if (!Map.Geometry) { std::fprintf(stderr, "Cannot load geometry %s\n", GeoPath.c_str()); return 1; }

    FPilotSpec Cand, Opp;
    std::string Err;
    if (!Cand.Parse(CandStr, Err) || !Opp.Parse(OppStr, Err))
    {
        std::fprintf(stderr, "Spec error: %s\n", Err.c_str());
        return 2;
    }

    const auto& Pool = GetCanyonFitPool();
    const auto Fixtures = MakeFixtures();
    std::vector<FCaseRecord> AllRows;
    int GateFailures = 0;

    auto RunPass = [&](EAssistMode Mode, bool CountGates) {
        std::printf("\n================================================================================\n");
        std::printf("POPTART VALIDATION | candidate=%s | opponent=%s | assist=%s | suite=%s\n",
                    Cand.Text.c_str(), Opp.Text.c_str(), AssistModeName(Mode), Suite.c_str());
        std::printf("================================================================================\n");
        if (Suite == "all" || Suite == "fixtures")
        {
            int PosPass = 0, PosTot = 0, NegPass = 0, NegTot = 0;
            for (const auto& F : Fixtures)
            {
                const auto Rec = RunFixtureCase(Map, Pool, Cand, Mode, F);
                PrintFixtureRow(Rec);
                const bool IsNeg = (std::strcmp(F.Category, "neg") == 0);
                if (IsNeg) { ++NegTot; NegPass += Rec.PassedGate; }
                else { ++PosTot; PosPass += Rec.PassedGate; }
                if (CountGates && !Rec.PassedGate) ++GateFailures;
                AllRows.push_back(Rec);
            }
            const bool Hyg = RunHygieneCheck(Map, Pool, Cand, Mode);
            if (CountGates && !Hyg) ++GateFailures;
            std::printf("FIXTURE SUMMARY [assist=%s]: positive=%d/%d  negative=%d/%d  hygiene=%s\n",
                        AssistModeName(Mode), PosPass, PosTot, NegPass, NegTot, Hyg ? "PASS" : "FAIL");
        }
        if (Suite == "all" || Suite == "2v2")
        {
            const auto Agg2 = RunNaturalSuite(Map, Pool, Cand, Opp, Mode, EAssistMode::Off, 2, Seeds2v2, BaseSeed, MatchSec, AllRows);
            PrintMatchAgg("2v2_natural_vs_control", Agg2);
        }
        if (Suite == "all" || Suite == "8v8")
        {
            const auto Agg8 = RunNaturalSuite(Map, Pool, Cand, Opp, Mode, EAssistMode::Off, 8, Seeds8v8, BaseSeed + 50000ull, MatchSec, AllRows);
            PrintMatchAgg("8v8_natural_vs_control", Agg8);
        }
    };

    if (bAB)
    {
        RunPass(EAssistMode::Off, false);
        RunPass(AssistMode == EAssistMode::Off ? EAssistMode::Full : AssistMode, bCheckGates);

        // Verify non-poptart laser jumper is bit-for-bit unchanged between Off and Assist,
        // and verify Default-OFF hook parity (PoptartHook == nullptr vs Enabled = {false, false}).
        if (Suite == "all" || Suite == "fixtures")
        {
            for (const auto& F : Fixtures)
            {
                if (std::strstr(F.Name, "LASER_JUMPER") == nullptr) continue;
                const auto R0 = RunFixtureCase(Map, Pool, Cand, EAssistMode::Off, F);
                const auto R1 = RunFixtureCase(Map, Pool, Cand, AssistMode == EAssistMode::Off ? EAssistMode::Full : AssistMode, F);
                const bool SameLaser = (R0.Stats.Takeoffs == R1.Stats.Takeoffs &&
                                        std::abs(R0.TeamDmg - R1.TeamDmg) < 1e-6);
                std::printf("NON-POPTART PARITY [JR7-F 6xML]: off(TO=%d,dmg=%.1f) vs assist(TO=%d,dmg=%.1f) -> %s\n",
                            R0.Stats.Takeoffs, R0.TeamDmg, R1.Stats.Takeoffs, R1.TeamDmg, SameLaser ? "PASS" : "FAIL");
                if (bCheckGates && !SameLaser) ++GateFailures;
                break;
            }
#if CANYON_HAS_POPTART_ASSIST
            {
                const int Victor = ParentIndex(Pool, "VTR-DS 2xPPC + Gauss");
                const int Cat = ParentIndex(Pool, "CTF-3D Gauss + 2xERPPC");
                const int Tbr = ParentIndex(Pool, "TBR Gauss + 2xcERPPC");
                const std::vector<int> Fits = {Victor, Cat, Tbr, Victor};
                const uint64_t Seed = ScenarioSeed(Map, BaseSeed + 777ull, EStart::Ridge, 2);
                auto RunDefault = [&](bool AttachDisabledHook) {
                    FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
                    Sim.TacticsV2 = {Cand.bMotor, Cand.bMotor};
                    Sim.Doctrine = {Cand.Doctrine, Cand.Doctrine};
                    Sim.ResetMatch(2, true, &Fits, MechBot::FSkill::Elite());
                    FCanyonPoptartAssist Disabled;
                    if (AttachDisabledHook) Sim.PoptartHook = &Disabled; // Enabled defaults {false, false}
                    std::vector<FTacticalAction> Acts(4);
                    while (!Sim.IsDone())
                    {
                        for (const auto& M : Sim.GetMechs())
                            if (M.Alive()) Acts[static_cast<std::size_t>(M.Index)] = Cand.Decide(Sim, M.Index);
                        Sim.Step(Acts);
                    }
                    double Sum = 0.;
                    for (const auto& M : Sim.GetMechs()) Sum += M.EnemyDamageDealt * (M.Index + 1) + M.Position.X + M.Position.Y;
                    return Sum;
                };
                const double D0 = RunDefault(false), D1 = RunDefault(true);
                const bool Exact = (D0 == D1);
                std::printf("DEFAULT-OFF HOOK PARITY [nullptr vs Enabled={false,false}]: %.6f vs %.6f -> %s\n",
                            D0, D1, Exact ? "PASS" : "FAIL");
                if (bCheckGates && !Exact) ++GateFailures;
            }
#endif
        }
    }
    else
    {
        RunPass(AssistMode, bCheckGates);
    }

    if (!CsvPath.empty())
    {
        std::ofstream Out(CsvPath);
        if (!Out) { std::fprintf(stderr, "Cannot open CSV %s\n", CsvPath.c_str()); return 1; }
        Out << "suite,case,category,build,pilot,assist,seconds,win_score,team_dmg,enemy_dmg,team_ff,passed_gate,gate_note,";
        FPoptartStats::WriteCsvHeader(Out);
        Out << '\n';
        Out << std::fixed << std::setprecision(4);
        for (const auto& R : AllRows)
        {
            Out << R.Suite << ',' << R.CaseName << ',' << R.Category << ','
                << '"' << R.Build << "\"," << '"' << R.Pilot << "\"," << R.Assist << ','
                << R.DurationSec << ',' << R.WinScore << ',' << R.TeamDmg << ',' << R.EnemyDmg << ','
                << R.TeamFF << ',' << (R.PassedGate ? 1 : 0) << ',' << '"' << R.GateNote << "\",";
            R.Stats.WriteCsvRow(Out);
            Out << '\n';
        }
        std::printf("Wrote CSV: %s (%zu rows)\n", CsvPath.c_str(), AllRows.size());
    }

    return (bCheckGates && GateFailures > 0) ? 1 : 0;
}
