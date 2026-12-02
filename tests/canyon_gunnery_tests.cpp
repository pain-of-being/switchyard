// Precision gunnery in the headless Canyon gym: retained target and section through a beam burn or Gauss charge, a charged-Gauss/PPC
// release, per-team switch, physical-damage measurement (direct / on-section, beam / volley), the pinpoint reward term, covering-ally
// lanes and radio-off health knowledge.
//
//   g++ -std=c++20 -O2 -ISource/MechPrototype tests/canyon_gunnery_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_gunnery_tests
//   /tmp/canyon_gunnery_tests        (from the project root: the map path is relative)
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#define private public
#include "MechNeuralPilot.h"
#undef private

using namespace CanyonAI2017;

namespace
{
int Failures = 0;

void Check(bool Condition, const char* What)
{
    if (!Condition)
    {
        ++Failures;
        std::printf("FAIL: %s\n", What);
    }
}

int FindBuild(const std::vector<FCuratedBuild>& Roster, const char* Name)
{
    for (std::size_t I = 0; I < Roster.size(); ++I)
        if (std::strcmp(Roster[I].Name, Name) == 0) return static_cast<int>(I);
    throw std::runtime_error(std::string("Missing combat fixture: ") + Name);
}

struct FWorld
{
    FCanyonMap Map;
    FWorld() { Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin"); }
};

int MountOf(const FCanyonMech& M, bool (*Pick)(const Armory::FWeaponDefinition&))
{
    for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        if (const auto W = M.Arsenal.MountedWeapon(Mount))
            if (Pick(TimberWolf::WeaponDefinition(*W))) return Mount;
    return -1;
}

int BeamMount(const FCanyonMech& M)
{
    const int Index = MountOf(M, [](const Armory::FWeaponDefinition& W) { return W.Delivery == Armory::EDelivery::Beam; });
    if (Index < 0) throw std::runtime_error(std::string("Missing beam on combat fixture: ") + M.Build.Name);
    return Index;
}

// A 1v1 (or 2v2) set-up with a clear, direct, aligned contact 300 m ahead. Pilot 0 faces +X; enemies are straight ahead.
struct FDuel
{
    FWorld& World;
    FCanyonArenaSim Sim;
    FDuel(FWorld& W, uint64_t Seed) : World(W), Sim(&W.Map, Seed) {}

    FCanyonMech& Setup(int Shooter, const std::vector<int>& Others, int TeamSize = 1)
    {
        std::vector<int> Fits = {Shooter};
        for (int Fit : Others) Fits.push_back(Fit);
        Sim.ResetMatch(TeamSize, true, &Fits);
        auto& M = Sim.GetMechsMutable();
        for (auto& Mech : M)
        {
            Mech.SelectedEnemyIdx = -1;
            Mech.ResetDirectSight();
            Mech.EnemySpottedByAlly.fill(false);
            Mech.SensorContact.fill(false);
            Mech.LastEnemySeenTime.fill(-100.);
        }
        auto& Self = M[0];
        Self.LegYaw = Self.TorsoYaw = Self.WeaponYaw = 0.;
        for (int I = TeamSize; I < 2 * TeamSize; ++I) Place(I, 30000., 1500. * (I - TeamSize));
        return Self;
    }

    void Place(int Enemy, double X, double Y)
    {
        auto& M = Sim.GetMechsMutable();
        auto& Self = M[0];
        auto& E = M[static_cast<std::size_t>(Enemy)];
        E.Position = Self.Position + FVec{X, Y, 0.};
        See(Enemy);
    }

    void See(int Enemy)
    {
        auto& M = Sim.GetMechsMutable();
        auto& Self = M[0];
        auto& E = M[static_cast<std::size_t>(Enemy)];
        Self.EnemySeenDirect[static_cast<std::size_t>(Enemy)] = true;
        Self.SensorContact[static_cast<std::size_t>(Enemy)] = true;
        Self.DelayedEnemyPos[static_cast<std::size_t>(Enemy)] = E.Position;
        Self.LastEnemySeenTime[static_cast<std::size_t>(Enemy)] = Sim.GetTime();
        Self.Scans[static_cast<std::size_t>(Enemy)] = {};
        Self.Scans[static_cast<std::size_t>(Enemy)].Advance(10., 30000., true, RangeSensors::DirectRangeCm);
    }

    MechBot::FCommand Command(int AimChoice, int FireChoice = 1)
    {
        FTacticalAction Act{};
        Act.TargetChoice = 0;
        Act.AimChoice = AimChoice;
        Act.FireChoice = FireChoice;
        return Sim.TranslateTacticalAction(Sim.GetMechsMutable()[0], Act, FCanyonArenaSim::PhysicsDt);
    }
};

// A seed whose placement gives the shooter a clear terrain line of sight to the 300 m target, so trace-based checks mean something.
uint64_t ClearSeed(FWorld& W, int Shooter, int Target)
{
    for (uint64_t Seed = 1; Seed < 400; ++Seed)
    {
        FDuel D(W, Seed);
        auto& Self = D.Setup(Shooter, {Target});
        const auto& E = D.Sim.GetMechs()[1];
        if (W.Map.HasLineOfSight(Self.Eye(), E.RegionCenter(ERegion::Hull)) && W.Map.IsWalkable(E.Position.X, E.Position.Y)) return Seed;
    }
    return 1;
}

void Aim(FDuel& D, int EnemyIdx)
{
    auto& Self = D.Sim.GetMechsMutable()[0];
    const auto& E = D.Sim.GetMechs()[static_cast<std::size_t>(EnemyIdx)];
    const FVec To = E.RegionCenter(ERegion::Hull) - Self.Eye();
    Self.Pitch = Self.WeaponPitch = static_cast<float>(PitchOf(To));
}

void TestFitArmLock(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Opponent = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, ClearSeed(W, Opponent, Opponent));
    auto& Self = D.Setup(Opponent, {Opponent});
    auto Fit = Self.Build;
    Fit.Loadout = Armory::TimberWolfStock;
    const auto Reset = [&]
    {
        Self.Init(0, 0, Fit, Self.Position, 0., MechBot::FSkill::Elite(), 1);
        Self.WeaponYaw = 15.f;
        D.See(1);
    };
    Reset();
    Check(Self.bArmLocked && D.Command(0).bArmLocked && !Self.IsFreeArmMount(0),
        "a mixed-fit pilot uses one aim axis from spawn through its firing command");
    for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        const auto Region = Fit.Loadout.RegionForMount(Mount);
        if (Fit.Loadout.WeaponAt(Mount) && Region != ERegion::LeftArm && Region != ERegion::RightArm)
            Check(Fit.Loadout.SetWeapon(Mount, ""), "fixture can remove the fitted non-arm weapon");
    }
    Reset();
    Check(!Self.bArmLocked && !D.Command(0).bArmLocked && Self.IsFreeArmMount(0),
        "an arm-only Canyon fit keeps independent aim from spawn through its firing command");
}

void TestUltraDoubleTap(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    const int Jager = FindBuild(Roster, "JM6-DD 3xUAC5");
    const int DireWolf = FindBuild(Roster, "DWF-W 5xcUAC5");
    for (const auto& [Fit, FireChoice] : {std::pair{Jager, 1}, std::pair{DireWolf, 3}})
    {
        FDuel D(W, ClearSeed(W, Fit, Atlas));
        auto& Self = D.Setup(Fit, {Atlas});
        D.Sim.bPrecisionGunnery = false;
        Aim(D, 1);
        const int Mount = MountOf(Self, [](const auto& Def) { return Def.Projectile.ExtraShots > 0; });
        Check(Mount >= 0, "fixture has an Ultra autocannon");
        if (Mount < 0) continue;
        auto& Rack = Self.Arsenal;
        auto& Cycle = Rack.Cycles[Mount];
        const auto Weapon = *Rack.MountedWeapon(Mount);
        const auto& Gun = TimberWolf::WeaponDefinition(Weapon).Projectile;
        const unsigned Group = Rack.Groups.Members[Mount];
        const auto Online = Self.OnlineMounts();
        const auto Sinks = Self.HeatSinks();
        auto Press = [&] {
            const auto Cmd = D.Command(0, FireChoice);
            Rack.QueueGroups(Cmd.TappedGroups);
            return Rack.Advance(1. / 120., Cmd.Trigger, Online, true, false, Sinks)[Mount];
        };

        Cycle.JamProgress = 0.95;
        Check(Press().Starts == 1, "the Ultra starts its first burst on a regular or poke command");
        const auto Early = D.Command(0, FireChoice);
        Check(!(Early.TappedGroups & Group) && !Early.bTwisting,
            "the pilot tracks the target during the first burst and waits until it can tap again");
        Rack.Advance(Gun.Shells * Gun.ShellDelay + .025, 0, Online, true, false, Sinks);
        Check(!(D.Command(0, 0).TappedGroups & Group), "cooling suppresses an available Ultra follow-up");
        const double Heat = Rack.Heat;
        Rack.Heat = Sinks.Capacity * 0.8 - 0.1;
        Check(!(D.Command(0, FireChoice).TappedGroups & Group), "the second burst must fit the normal heat budget");
        Rack.Heat = Heat;
        Self.EnemySeenDirect[1] = false;
        Check(!(D.Command(0, FireChoice).TappedGroups & Group), "an Ultra cannot double-tap without personal sight");
        D.See(1);
        Check(Press().Starts == 1 && Cycle.bUsedExtraShot, "the next aimed tap starts an actual second Ultra burst");
        Check(std::abs(Cycle.CycleLength - Gun.JamSeconds) < 1.e-9, "the normal jam still occurs after the extra burst");
        Rack.Advance(Gun.Shells * Gun.ShellDelay + .025, 0, Online, true, false, Sinks);
        Check(Press().Starts == 0, "a third pull cannot bypass the jammed recycle");
    }
}

void TestAvailableShot(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Raven = FindBuild(Roster, "RVN-3L 2xERLL Sniper");
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, ClearSeed(W, Raven, Atlas));
    auto& Self = D.Setup(Raven, {Atlas, Atlas, Atlas}, 2);
    auto& Mechs = D.Sim.GetMechsMutable();
    D.Place(2, 25000., -8000.);
    D.Place(3, 30000., 0.);
    Aim(D, 3);
    D.Sim.bPrecisionGunnery = false;
    Mechs[1].SharedSelection = 2;
    Mechs[1].Position = Self.Position + FVec{0., -6000., 0.};
    Self.EnemySeenDirect[2] = false;
    Self.EnemySpottedByAlly[2] = true;
    Self.SensorContact[3] = false;
    Self.bGrounded = true;
    bool Clear = true;
    D.Sim.LiveDirectFireLane = [&Clear](int Shooter, int, int Target)
    {
        return Clear && Shooter == 0 && Target == 3;
    };
    FTacticalAction Act{};
    Act.TargetChoice = 1;
    Act.FireChoice = 1;
    auto Translate = [&] { return D.Sim.TranslateTacticalAction(Self, Act, D.Sim.PhysicsDt); };
    Check(D.Sim.SelectTargetForAction(Self, Act.TargetChoice, D.Sim.AlliedFocusTarget(Self)) == 2,
        "the test actor asks for an ally's hidden target");
    const auto Shot = Translate();
    Check(Self.IntentVictim == 3, "a clear ready muzzle selects the personally visible alternative, even outside sensor lock");
    Check(Self.LockedEnemyIdx < 0 && Shot.TappedGroups != 0,
        "a directly seen alternative outside sensor lock can receive a direct-fire command");
    Clear = false;
    Translate();
    Check(Self.IntentVictim == 3, "an obstructed muzzle cannot make the hidden enemy the target again");
    Clear = true;
    Self.EnemySeenDirect[2] = true;
    Translate();
    Check(Self.IntentVictim == 2, "a visible requested target retains priority");
    Self.EnemySeenDirect[2] = false;
    Act.FireChoice = 0;
    const auto Held = Translate();
    Check(Self.IntentVictim == 3 && !Held.Trigger && !Held.TappedGroups,
        "a deliberate hold selects by sight and respects the order to hold fire");
    Act.FireChoice = 1;
    for (auto& Cycle : Self.Arsenal.Cycles) Cycle.ReadyAt = Self.Arsenal.Time + 30.;
    Translate();
    Check(Self.IntentVictim == 3, "sight remains the first priority while weapons cool");
    Self.EnemySeenDirect[3] = false;
    Self.LockedEnemyIdx = 2;
    Self.MissileLockFraction = 1.;
    const auto Blind = Translate();
    Check(Self.SelectedEnemyIdx == -1 && Self.IntentVictim == -1 && !Blind.Trigger && !Blind.TappedGroups,
        "an allied spot and an existing lock cannot select or fire at a hidden enemy");
}

void TestTurnsForShot(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, ClearSeed(W, Atlas, Atlas));
    auto& Self = D.Setup(Atlas, {Atlas});
    Self.bGrounded = true;
    bool Clear = true;
    D.Sim.LiveDirectFireLane = [&Clear](int, int, int) { return Clear; };
    Self.LegYaw = 155.;
    Check(D.Command(0).Steer < -0.1f, "a stationary Atlas turns its legs toward a clear shot outside torso traverse");
    Clear = false;
    Check(D.Command(0).Steer == 0.f, "the Atlas does not pivot for a shot that its muzzles cannot clear");
    Clear = true;
    Self.bGrounded = false;
    Check(D.Command(0).Steer == 0.f, "the grounded traverse assist does not steer a falling Atlas");
    Self.bGrounded = true;
    Check(D.Command(0, 0).Steer == 0.f, "the grounded traverse assist respects a hold and shield twist");
    Self.LegYaw = 0.;
    Check(D.Command(0).Steer == 0.f, "a shot already inside traverse does not need a stationary hull turn");
}

void TestShieldSwitch(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, ClearSeed(W, Atlas, Atlas));
    for (const int Preference : {-1, 0, 1})
        for (const int FireChoice : {0, 3})
        {
            auto& Self = D.Setup(Atlas, {Atlas});
            Aim(D, 1);
            Self.Build.ShieldSide = Preference;
            for (auto& Cycle : Self.Arsenal.Cycles) Cycle.ReadyAt = Self.Arsenal.Time + 10.;
            const bool ShieldRight = Preference > 0;
            const int InitialYaw = ShieldRight ? -1 : 1;
            const auto First = D.Command(0, FireChoice);
            Check(First.bTwisting && First.DesiredYaw * InitialYaw > 40.f, "a pilot shields with its preferred intact torso");

            const auto Lose = [&](ERegion Side)
            {
                const auto Health = Self.Damage.GetHealth(Side);
                Self.Damage.ApplyWeaponImpact(Side, Health.FrontArmor + Health.Structure,
                    MechChassis::EArmorFacing::Front, 0.f);
                Self.UpdateShedSections();
                Check(Self.Damage.IsDisabled(Side), "shield-switch fixture detaches the side torso");
            };
            Lose(ShieldRight ? ERegion::RightTorso : ERegion::LeftTorso);
            Check(Self.ReactorOnline() && Self.EffectiveShieldSide() == InitialYaw, "the opposite torso becomes the effective shield");
            const auto Second = D.Command(0, FireChoice);
            Check(Second.bTwisting && Second.DesiredYaw * InitialYaw < -40.f, "the next defensive command twists the opposite way");
            Lose(ShieldRight ? ERegion::LeftTorso : ERegion::RightTorso);
            Check(Self.EffectiveShieldSide() == 0 && !D.Command(0, FireChoice).bTwisting,
                  "a pilot stops shield twisting when both side torsos are gone");
        }
}

void TestHeightAwareSearch(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Raven = FindBuild(Roster, "RVN-3L 2xERLL Sniper");
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, ClearSeed(W, Raven, Atlas));
    auto& Self = D.Setup(Raven, {Atlas});
    FCanyonMap Flat;
    std::fill(Flat.FloorZ.begin(), Flat.FloorZ.end(), 0.f);
    std::fill(Flat.CoverZ.begin(), Flat.CoverZ.end(), 0.f);
    std::fill(Flat.Flags.begin(), Flat.Flags.end(), 0);
    D.Sim.Map = &Flat;
    Self.Position = {};
    const FVec Report{30000., 0., 0.};
    const double EyeHeight = Self.Eye().Z;
    const double GunHeight = Self.MuzzleOrigin(BeamMount(Self)).Z;
    Check(GunHeight < EyeHeight, "sightline fixture has low weapon stations");
    D.Sim.LiveTerrainSight = [&](FVec Start, FVec End)
    {
        // A ledge blocks gun height on the direct approach. From the side both rays clear it.
        return End.X == Report.X && (Start.Z > (EyeHeight + GunHeight) * 0.5 || std::abs(Start.Y) > 3000.);
    };
    const FVec Goal = D.Sim.SearchApproach(Self, Report);
    Check(std::abs(Goal.Y) > 3000. && Flat.IsWalkLineClear(Self.Position, Goal),
        "a blind pilot plans a walkable approach with a weapon-height sightline, past the eye-only ledge");
}

// ---------------------------------------------------------------------------------------------------------------------------------
void TestBuildPositioning(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Raven = FindBuild(Roster, "RVN-3L 2xERLL Sniper");
    const int Firestarter = FindBuild(Roster, "FS9-S 5xMPL");
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    const uint64_t Seed = ClearSeed(W, Raven, Atlas);
    FDuel D(W, Seed);
    for (int Fit : {Raven, Firestarter})
    {
        auto& Self = D.Setup(Fit, {Atlas, Atlas, Atlas}, 2);
        auto& Buddy = D.Sim.GetMechsMutable()[1];
        Self.bGrounded = true;
        Buddy.Position = Self.Position + FVec{0., 6000., 0.};
        D.Place(2, 40000., 0.);
        FTacticalAction Actor{};
        Actor.FireChoice = 1;
        Actor.MoveForward = -0.9f;
        auto Refined = Actor;
        Check(D.Sim.PositionForBuild(Self, 2, Refined) == -1, "a nearby ally permits an independent firing lane");
        if (Fit == Raven)
            Check(Refined.MoveForward < 0. && std::abs(Refined.MoveStrafe) < 0.3,
                  "ER laser Raven can give ground at 400 m");
        else
            Check(Refined.MoveForward > 0.5 && std::abs(Refined.MoveStrafe) > 0.5,
                  "medium pulse Firestarter closes and moves laterally at the same range");
        Buddy.Position = Self.Position + FVec{0., 30000., 0.};
        D.Sim.TeamComms[Self.Team] = ECanyonComms::Callouts;
        Buddy.NextCalloutTime = Buddy.NextPositionCall = D.Sim.GetTime();
        D.Sim.BroadcastCallouts(uint32_t{1} << Buddy.Index);
        Check(D.Sim.PositionForBuild(Self, 2, Refined) == Buddy.Index,
              "a separated shooter can route toward the location reported by its wingmate");
        Refined = Actor;
        Refined.FireChoice = 4;
        Check(D.Sim.PositionForBuild(Self, 2, Refined) == -1 && Refined.MoveForward == Actor.MoveForward &&
              Refined.MoveStrafe == 0., "an escape sprint retains its chosen movement");
        D.Sim.BuildPositioning[Self.Team] = false;
        Refined = Actor;
        Check(D.Sim.PositionForBuild(Self, 2, Refined) == -1 && Refined.MoveForward == Actor.MoveForward &&
              Refined.MoveStrafe == 0., "control team retains the original pilot commands");
        D.Sim.BuildPositioning[Self.Team] = true;
    }

    auto BuddyCommand = [&](float RavenThrottle)
    {
        FDuel Match(W, Seed);
        auto& Scout = Match.Setup(Raven, {Firestarter, Atlas, Atlas}, 2);
        auto& Wing = Match.Sim.GetMechsMutable()[1];
        Wing.Position = Scout.Position + FVec{0., 6000., 0.};
        Wing.EnemySeenDirect = Scout.EnemySeenDirect;
        Wing.LastEnemySeenTime = Scout.LastEnemySeenTime;
        Wing.DelayedEnemyPos = Scout.DelayedEnemyPos;
        FTacticalAction ScoutAction{};
        ScoutAction.FireChoice = 1;
        ScoutAction.MoveForward = RavenThrottle;
        Match.Sim.TranslateTacticalAction(Scout, ScoutAction, FCanyonArenaSim::PhysicsDt);
        FTacticalAction WingAction{};
        WingAction.FireChoice = 1;
        return Match.Sim.TranslateTacticalAction(Wing, WingAction, FCanyonArenaSim::PhysicsDt);
    };
    const auto Advance = BuddyCommand(1.f), Withdraw = BuddyCommand(-1.f);
    Check(Advance.Drive == Withdraw.Drive && Advance.Steer == Withdraw.Steer,
          "a Raven reversing its throttle leaves its wingmate's movement command unchanged");
}

void TestEliteTracking(FWorld& W)
{
    const auto Elite = MechBot::FSkill::Elite(), Recruit = MechBot::FSkill::Recruit();
    FCanyonArenaSim Match(&W.Map, 318);
    for (int TeamSize : {1, 2, 8, 12})
    {
        Match.ResetMatch(TeamSize, true, nullptr, Recruit);
        for (const auto& Seat : Match.GetMechs())
        {
            const auto& S = Seat.Skill;
            Check(S.bTrackSampleAge && S.ReactionTime == Elite.ReactionTime && S.AimNoiseDeg == Elite.AimNoiseDeg &&
                  S.LeadError == Elite.LeadError && S.MinFireToleranceDeg == Elite.MinFireToleranceDeg &&
                  S.FireTolerance == Elite.FireTolerance && S.BeamHold == Elite.BeamHold && S.ComponentIQ == Elite.ComponentIQ,
                  "both teams have Elite gunnery even when a scenario supplies its old skill tier");
            Check(S.HeatCeiling == Recruit.HeatCeiling && S.TwistDiscipline == Recruit.TwistDiscipline,
                  "the selected tactical tier keeps its heat and shield-twist preferences");
        }
    }
    const auto& Roster = GetCurated2017Roster();
    const int Raven = FindBuild(Roster, "RVN-3L 2xERLL Sniper");
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel Duel(W, ClearSeed(W, Raven, Atlas));
    auto& Self = Duel.Setup(Raven, {Atlas});
    Check(Self.Skill.bTrackSampleAge, "the Canyon gym defaults to Elite tracking");
    Self.AimNoiseDeg = {};
    Aim(Duel, 1);
    const double Stationary = Duel.Command(1).DesiredYaw;
    Self.DelayedEnemyVel[1] = {0., 1500., 0.};
    Check(std::abs(Duel.Command(1).DesiredYaw - Stationary) < 1.e-5,
          "a fresh observation puts a hitscan beam on the observed component");
    Duel.Sim.SetLiveClock(Duel.Sim.GetTime() + 0.1);
    const double Aged = Duel.Command(1).DesiredYaw;
    Check(Aged > Stationary + 0.2 && Aged < Stationary + 0.4,
          "100 ms after observation the beam leads a 15 m/s crossing target by about 1.4 m at 300 m");
    Self.Skill = MechBot::FSkill::Regular();
    Check(Duel.Command(1).DesiredYaw > Aged + 0.15, "Regular preserves its original fixed reaction lead");
    Self.Skill = MechBot::FSkill::Elite();
    const auto Pos = Self.DelayedEnemyPos[1];
    Self.SampleEnemyTrack(1, Pos + FVec{0., 1500., 0.}, Duel.Sim.GetTime() + 1., 0.1);
    Check(Length(Self.DelayedEnemyVel[1]) == 0., "reacquisition after a lost track starts a new velocity estimate");
}

void TestCockpitKnowledge()
{
    FWorld W;
    std::fill(W.Map.FloorZ.begin(), W.Map.FloorZ.end(), 0.f);
    std::fill(W.Map.CoverZ.begin(), W.Map.CoverZ.end(), 0.f);
    W.Map.Geometry = FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    const auto& Roster = GetCurated2017Roster();
    const int Raven = FindBuild(Roster, "RVN-3L 2xERLL Sniper");
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, 51);
    auto& Pilot = D.Setup(Raven, {Atlas});
    auto& Enemy = D.Sim.GetMechsMutable()[1];
    Pilot.Position = {};
    Pilot.Pitch = Pilot.WeaponPitch = 0.;
    Pilot.TorsoYaw = Pilot.LegYaw = Pilot.WeaponYaw = 0.;
    Pilot.bArmLocked = true;
    Pilot.LastEnemySeenTime[1] = -100.;
    Pilot.ResetDirectSight();
    D.Sim.TeamComms.fill(ECanyonComms::Off);
    auto Sense = [&](double T)
    {
        D.Sim.SetLiveClock(T);
        D.Sim.UpdateSensorsAndPerception(.1);
    };
    Enemy.Position = {-30000., 0., 0.};
    Sense(1.);
    Check(!Pilot.EnemySeenDirect[1] && !Pilot.SensorContact[1] && Pilot.LastEnemySeenTime[1] < 0.,
          "a rear enemy in open terrain supplies no contact");
    std::array<float, kObsDim> Before{}, After{};
    D.Sim.Observe(0, Before.data());
    Enemy.Position.Y += 3000.;
    Sense(1.2);
    D.Sim.Observe(0, After.data());
    Check(Before == After && D.Command(0).Trigger == 0, "unseen enemy motion cannot change actor inputs or trigger fire");

    Enemy.Position = Direction(54., 0.) * 30000.;
    Enemy.Position.Z = 1000.;
    Sense(2.);
    const auto Marker = Pilot.DelayedEnemyPos[1];
    Check(!Pilot.EnemySeenDirect[1] && Pilot.SensorContact[1] && Pilot.TrackFromMap[1],
          "a sensor icon outside the cockpit is a map track");
    Check(Marker.Z != Enemy.Position.Z && D.Sim.SelectTargetForAction(Pilot, 0, -1, true) < 0 &&
          Pilot.EarliestVisualShot[1] < 0., "radar alone reveals no altitude and cannot start a visual reaction");
    Pilot.LegYaw = 54.;
    Sense(2.2);
    Check(Pilot.EnemySeenDirect[1] && Pilot.LastEnemySeenTime[1] == 2.2 &&
          Pilot.EarliestVisualShot[1] > 2.38 && !Pilot.TrackFromMap[1] && Length(Pilot.DelayedEnemyVel[1]) == 0.,
          "turning toward the radar cue starts fresh visual acquisition");

    const FVec Last = Pilot.DelayedEnemyPos[1];
    Pilot.LegYaw = -110.;
    Enemy.Position.X += 4500.;
    Sense(2.6);
    Check(!Pilot.EnemySeenDirect[1] && !Pilot.SensorContact[1] && Pilot.LastEnemySeenTime[1] == 2.2 &&
          Length(Pilot.DelayedEnemyPos[1] - Last) == 0., "lost contacts retain only their old sample");
    // The cockpit can face the enemy while a nearer body still blocks both sight samples.
    FDuel Screen(W, 52);
    auto& Viewer = Screen.Setup(Raven, {Atlas, Atlas, Atlas}, 2);
    auto& Units = Screen.Sim.GetMechsMutable();
    Viewer.Position = {};
    Viewer.Pitch = Viewer.WeaponPitch = 0.;
    Units[1].Position = {7000., 0., 0.};
    Units[2].Position = {30000., 0., 0.};
    Units[3].Position = {-35000., 0., 0.};
    Screen.Sim.TeamComms.fill(ECanyonComms::Off);
    Screen.Sim.UpdateSensorsAndPerception(.1);
    Check(!Viewer.EnemySeenDirect[2], "a nearer Atlas screens a target from personal sight");
    Units[1].Position.Y += 5000.;
    Screen.Sim.UpdateSensorsAndPerception(.1);
    Check(Viewer.EnemySeenDirect[2], "the same target is acquired when the screen moves aside");

    for (bool ScreenReturns : {false, true})
    {
        FCanyonArenaSim Death = Screen.Sim;
        auto& Group = Death.GetMechsMutable();
        const auto& Observer = Group[0];
        if (ScreenReturns) Group[1].Position.Y = 0.;
        Group[2].Damage.ApplyWeaponImpact(ERegion::Hull, 10000.f, MechChassis::EArmorFacing::Front, 0.f);
        Death.UpdateSensorsAndPerception(.1);
        Check(!Group[2].Alive() && Observer.WitnessedDestruction[2] == !ScreenReturns,
              "a recently visible contact must still be in view at destruction to identify the loss");
    }
    const FCanyonCockpitView View(35., 12.);
    Check(View.Contains(Direction(35., 40.) * 10000.) && !View.Contains(Direction(35., 45.) * 10000.) &&
          !View.Contains(Direction(-145., -12.) * 10000.), "vertical and rear cockpit bounds follow the pilot head");
}

void TestPeekReaction()
{
    FWorld W;
    std::fill(W.Map.FloorZ.begin(), W.Map.FloorZ.end(), 0.f);
    std::fill(W.Map.CoverZ.begin(), W.Map.CoverZ.end(), 0.f);
    std::fill(W.Map.Flags.begin(), W.Map.Flags.end(), 0);
    W.Map.Geometry = FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    Check(bool(W.Map.Geometry), "peek test uses the game's baked armor and muzzle geometry");
    const auto& Roster = GetCurated2017Roster();
    const int Raven = FindBuild(Roster, "RVN-3L 2xERLL Sniper");
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    const double Dt = FCanyonArenaSim::PhysicsDt;
    auto Cover = [&](bool bHidden)
    {
        for (int X = 0; X < W.Map.GridN; ++X)
        {
            const double Cm = W.Map.MinXYCm + X * W.Map.CellCm;
            if (Cm < 4800. || Cm >= 7200.) continue;
            for (int Y = 0; Y < W.Map.GridN; ++Y) W.Map.CoverZ[Y * W.Map.GridN + X] = bHidden ? 4500.f : 0.f;
        }
    };
    auto Exposure = [&](bool bOld, int Frames)
    {
        Cover(true);
        FDuel D(W, 51);
        auto& Self = D.Setup(Raven, {Atlas});
        Self.Position = {};
        D.Place(1, 30000., 0.);
        Self.ResetDirectSight();
        Self.Skill = MechBot::FSkill::Elite();
        if (bOld)
        {
            // The old pilot tracked the current sightline, then could trigger on the same update.
            Self.Skill.ReactionTime = 0.;
            Self.Skill.AimNoiseDeg = 0.05;
            Self.Skill.LeadError = 0.;
        }
        Aim(D, 1);
        D.Sim.UpdateSensorsAndPerception(0.);
        Check(!Self.EnemySeenDirect[1], "the covered target has no personal sightline");
        Cover(false);
        D.Sim.UpdateSensorsAndPerception(0.);
        Check(Self.EnemySeenDirect[1], "the peek opens a genuine sightline");
        auto Act = std::vector<FTacticalAction>(2);
        Act[0].FireChoice = 1;
        double FirstDamage = -1.;
        for (int I = 0; I < Frames; ++I)
        {
            D.Sim.StepSinglePhysicsTick(Act, Dt);
            if (FirstDamage < 0. && Self.EnemyDamageDealt > 0.) FirstDamage = D.Sim.GetTime();
        }
        Cover(true);
        D.Sim.UpdateSensorsAndPerception(0.);
        Check(!Self.EnemySeenDirect[1], "ducking closes the sightline again");
        return std::pair{FirstDamage, Self.EnemyDamageDealt};
    };

    const auto QuickOld = Exposure(true, 4), QuickNew = Exposure(false, 4);
    const auto LongOld = Exposure(true, 15), LongNew = Exposure(false, 15);
    std::printf("peek comparison at 300 m: 133 ms damage %.3f -> %.3f, 500 ms damage %.3f -> %.3f, first damage %.3f s -> %.3f s\n",
        QuickOld.second, QuickNew.second, LongOld.second, LongNew.second, LongOld.first, LongNew.first);
    Check(QuickOld.second > 0. && QuickNew.second == 0., "a 133 ms exposure no longer takes a fresh pre-aimed laser start");
    Check(LongNew.first >= 0.19 && LongNew.first <= 0.30 && LongNew.second > 0.,
          "an exposed target still takes damage promptly after the Elite reaction window");

    FCanyonMech Sight;
    Sight.ResetDirectSight();
    Sight.RecordDirectSight(1, true, 1.);
    const double First = Sight.EarliestVisualShot[1];
    Sight.RecordDirectSight(1, true, 1.5);
    Sight.RecordDirectSight(1, false, 1.55);
    Sight.RecordDirectSight(1, true, 1.60);
    Check(First == Sight.EarliestVisualShot[1], "short sight flicker keeps an already watched angle acquired");
    Sight.RecordDirectSight(1, false, 1.65);
    Sight.RecordDirectSight(1, true, 1.9);
    Check(Sight.EarliestVisualShot[1] == 1.9 + Sight.Skill.ReactionTime, "a longer return to cover forces reacquisition");
}

void TestSamePaperdoll(FWorld& World)
{
    const int Atlas = FindBuild(GetCurated2017Roster(), "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(World, ClearSeed(World, Atlas, Atlas));
    D.Setup(Atlas, {Atlas});
    const auto Read = [&](bool LeftHeavy, float LeftWear, float RightWear)
    {
        auto Sim = D.Sim;
        auto& Pilot = Sim.GetMechsMutable()[0];
        auto& Enemy = Sim.GetMechsMutable()[1];
        auto Fit = Enemy.Damage.Definition();
        for (ERegion Side : {ERegion::LeftTorso, ERegion::RightTorso})
        {
            auto& Plate = Fit.Regions[MechChassis::ToIndex(Side)];
            Plate.MaxArmor = Plate.RearArmor + ((Side == ERegion::LeftTorso) == LeftHeavy ? 72.f : 24.f);
        }
        Enemy.Damage.RefitProtection(Fit);
        for (ERegion Side : {ERegion::LeftTorso, ERegion::RightTorso})
        {
            const auto& Plate = Fit.Regions[MechChassis::ToIndex(Side)];
            const float Lost = Plate.MaxFrontArmor() * (Side == ERegion::LeftTorso ? LeftWear : RightWear);
            Enemy.Damage.ApplyWeaponImpact(Side, Lost, MechChassis::EArmorFacing::Front, 0.f);
        }
        Pilot.SelectedEnemyIdx = 1;
        Pilot.HudSelection = 1;
        std::array<float, kObsDim> Obs{};
        Sim.Observe(0, Obs.data());
        return std::make_pair(Sim.ChooseAimRegion(Pilot, Enemy, 1, 1), Obs);
    };
    Check(Read(true, .25f, .25f) == Read(false, .25f, .25f),
          "identical target-panel colours give identical aim and actor inputs across private armour allocations");
    Check(Read(true, .75f, .25f).first == ERegion::LeftTorso && Read(false, .25f, .75f).first == ERegion::RightTorso,
          "visible damage on either side of the scanned target still changes the aim");
}

std::vector<double> TraceOpticalTurn(FWorld& World, bool Reverses)
{
    FDuel D(World, 1240);
    int Fit = FindBuild(GetCurated2017Roster(), "AS7-S AC20 4xSRM6A 2xML");
    auto& M = D.Setup(Fit, {Fit});
    auto& E = D.Sim.GetMechsMutable()[1];
    M.Skill = MechBot::FSkill::Elite();
    M.ResetDirectSight();
    M.LastEnemySeenTime.fill(-100.);
    // Keep a fixed hull aim point so the two trajectories differ only in lateral motion.
    D.Sim.bPrecisionGunnery = false;
    std::vector<double> Y;
    for (int Step = 0; Step <= 17; ++Step)
    {
        const double Time = .1 * Step;
        D.Sim.SetLiveClock(Time);
        const double Dist = 1800. * (std::min(Time, 1.) + (Reverses ? -1. : 1.) * std::max(0., Time - 1.));
        E.Position = M.Position + FVec{30000., Dist, 0.};
        M.RecordDirectSight(1, true, Time);
        M.SampleEnemyTrack(1, E.Position, Time, .1);
        D.Command(0, 0);
        if (!M.LastShotAimPoint) throw std::runtime_error("missing optical solution");
        Y.push_back(M.LastShotAimPoint->Y - M.Position.Y);
    }
    const auto& History = M.OpticalHistory[1];
    const auto Before = History.ForAim(100.)->Time;
    M.RecordDirectSight(1, false, 1.8);
    M.SampleEnemyTrack(1, E.Position + FVec{10000., 10000., 0.}, 2., .1, true);
    Check(History.ForAim(100.)->Time == Before, "radio report cannot add an optical observation");
    M.RecordDirectSight(1, true, 2.2);
    Check(History.Count == 0, "previous visual track expires across substantial cover");
    M.SampleEnemyTrack(1, E.Position, 2.2, .1);
    Check(History.Count == 1 && History.ForAim(0.)->Time == 2.2, "newly acquired optical picture contains no hidden trajectory");
    Check(M.EarliestVisualShot[1] > 2.38, "fresh optical acquisition still pays ordinary firing reaction");
    return Y;
}
void TestObservedTurn(FWorld& World)
{
    const auto Straight = TraceOpticalTurn(World, false);
    const auto Reverse = TraceOpticalTurn(World, true);
    Check(std::abs(Straight[11] - Reverse[11]) < .01 && std::abs(Straight[12] - Reverse[12]) < .01,
        "first two samples after an opponent reverses preserve the expected gun line during the pilot reaction");
    Check(std::abs(Straight[14] - Reverse[14]) > 100.,
        "visible motion changes update the predicted gun line after the pilot reaction");
}

void TestCrowdedGunTrack(FWorld& World)
{
    const int Fit = FindBuild(GetCurated2017Roster(), "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(World, 3421);
    auto& Self = D.Setup(Fit, std::vector<int>(15, Fit), 8);
    auto& Sim = D.Sim;
    Sim.bPrecisionGunnery = false;
    Sim.TeamComms[0] = ECanyonComms::Callouts;
    Self.ResetDirectSight();
    Self.LastEnemySeenTime.fill(-100.);
    D.Place(8, 28000., 0.);
    D.Place(9, 30000., 0.);
    FCanyonFireTrace Trace;
    FTacticalAction Act{};
    Act.TargetChoice = 0;
    Act.FireChoice = 0;
    const auto GunAt = [&](double Time)
    {
        Sim.SetLiveClock(Time);
        Trace = {};
        Sim.TranslateTacticalAction(Self, Act, FCanyonArenaSim::PhysicsDt, &Trace);
        return Trace.Target;
    };
    Check(GunAt(0.) == 8, "crowded gunner acquires the first visible opponent immediately");
    D.Place(9, 25500., 0.);
    Check(GunAt(.05) == 8 && Trace.DeferredGunTarget == 9,
        "a one-frame change of preferred opponent does not tear the gun off a visible target");
    D.Place(9, 31000., 0.);
    Check(GunAt(.10) == 8 && Trace.DeferredGunTarget < 0, "a fleeting alternative expires");
    D.Place(9, 25500., 0.);
    Check(GunAt(.15) == 8 && GunAt(.35) == 9 && Self.SwitchReadyAt >= .53,
        "a sustained new preference switches target and pays the usual trigger reaction");
    Self.EnemySeenDirect[9] = false;
    Check(GunAt(.36) == 8, "losing sight of the tracked mech frees the gun immediately");
    D.See(9);
    Sim.GetMechsMutable()[1].SharedSelection = 9;
    Act.TargetChoice = 1;
    Check(GunAt(.38) == 9 && Trace.DeferredGunTarget < 0,
        "a personally visible teammate designation bypasses the preference wait");
}

void TestAttentionSwitch(FWorld& World)
{
    const auto& Roster = GetCurated2017Roster();
    const int Gun = FindBuild(Roster, "JM6-DD 3xUAC5");
    const int Opponent = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(World, ClearSeed(World, Gun, Opponent));
    auto& Self = D.Setup(Gun, {Gun, Opponent, Opponent}, 2);
    auto& Team = D.Sim.GetMechsMutable();
    Team[1].Position = Self.Position - FVec{6000., 0., 0.};
    Self.Skill = MechBot::FSkill::Elite();
    D.Place(2, 30000., -2200.);
    D.Place(3, 30000., 2200.);
    FTacticalAction Act;
    Act.TargetChoice = 1;
    FCanyonFireTrace Trace;
    const auto ObserveAt = [&](double Now, int Target)
    {
        D.Sim.SetLiveClock(Now);
        D.See(2);
        D.See(3);
        Team[1].SharedSelection = Target;
        // An already aligned reticle isolates the choice to squeeze the trigger from servo travel.
        auto Preview = Self;
        const auto Aim = D.Sim.TranslateTacticalAction(Preview, Act, 1./60.);
        Self.WeaponYaw = Self.TorsoYaw = Aim.DesiredYaw;
        Self.Pitch = Self.WeaponPitch = Aim.DesiredPitch;
        Trace = {};
        return D.Sim.TranslateTacticalAction(Self, Act, 1./60., &Trace);
    };
    const auto First = ObserveAt(5., 2);
    Check(Trace.Target == 2 && First.TappedGroups != 0, "an acquired target is actionable while the other opponent is also visible");
    const auto Switched = ObserveAt(5.05, 3);
    Check(Trace.Target == 3 && !Switched.TappedGroups && !Switched.Trigger && !Switched.ChargedReleaseMounts &&
          std::string(Trace.Gate) == "switch_reaction", "an aligned but newly chosen opponent still needs a trigger reaction");
    const auto Early = ObserveAt(5.05 + Self.Skill.ReactionTime - .01, 3);
    Check(!Early.TappedGroups && std::string(Trace.Gate) == "switch_reaction", "the reaction interval lasts for the Elite skill duration");
    const auto Settled = ObserveAt(5.05 + Self.Skill.ReactionTime + .001, 3);
    Check(Settled.TappedGroups && Trace.Target == 3, "a target switch permits firing once the reaction has elapsed");
    const auto Same = ObserveAt(5.26, 3);
    Check(Same.TappedGroups && Trace.Target == 3, "continuing on the same opponent does not restart attention");
}

void TestPrecisionPeekFuel(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int TimberWolf = FindBuild(Roster, "TBR Gauss + 2xcERPPC");
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, ClearSeed(W, TimberWolf, Atlas));
    auto& Self = D.Setup(TimberWolf, {Atlas});
    Check(Self.HasPrecisionJumpFit(), "the fuel-recovery drill uses the Gauss and PPC Timber Wolf");
    Self.JetFuel = 0.17;
    Self.bGrounded = true;
    std::vector<FTacticalAction> Actions(2);
    Actions[0].FireChoice = 3;
    Actions[0].JumpJet = 1.f; // the policy repeats the same request on every tick
    const auto Dt = FCanyonArenaSim::PhysicsDt;
    double LaunchFuel = 0.;
    for (int Tick = 0; Tick < 120 && !Self.bJetsActive; ++Tick)
    {
        LaunchFuel = Self.JetFuel;
        D.Sim.StepSinglePhysicsTick(Actions, Dt);
    }
    std::printf("low-fuel Timber Wolf waited %.2f s, launched at %.1f%% fuel\n", D.Sim.GetTime(), 100. * LaunchFuel);
    Check(Self.bJetsActive && LaunchFuel >= 0.45 && D.Sim.GetTime() > 1.7,
          "repeated precision-peek requests wait on the ground until there is fuel for a real climb");

    Self.JetFuel = 0.20;
    Check(D.Sim.TranslateTacticalAction(Self, Actions[0], Dt).bJets, "a committed climb can finish below the new start threshold");
    Self.bJetsActive = false;
    Check(!D.Sim.TranslateTacticalAction(Self, Actions[0], Dt).bJets, "a low-fuel precision pilot does not rekindle a stopped burn");
    Actions[0].FireChoice = 4;
    Check(D.Sim.TranslateTacticalAction(Self, Actions[0], Dt).bJets, "an escape can still use the remaining thrust");
}

void TestVolleyBudget(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    for (const auto& Build : Roster)
    {
        unsigned Gauss = 0, Other = 0;
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const auto* Gun = Build.Loadout.WeaponAt(M);
            if (!Gun) continue;
            (Gun->Projectile.Charge > 0. ? Gauss : Other) |= Build.Groups.Members[M];
        }
        Check(!(Gauss & Other), "a Gauss trigger cannot start or hold a beam, PPC or rack");
    }
    const int Enemy = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    for (const char* Name : {"WHK-Prime 4xcERPPC", "BLR-1G 5xERLL Ridge"})
    {
        const int Id = FindBuild(Roster, Name);
        Check(Id >= 0 && Enemy >= 0, "the hot volley fixtures exist");
        if (Id < 0 || Enemy < 0) continue;
        FDuel D(W, 3);
        auto& Self = D.Setup(Id, {Enemy});
        Aim(D, 1);
        Self.AimNoiseDeg = {};
        // Exercise the actual group priced by the command layer even if someone supplies a
        // hand-edited bank. Any one barrel looks affordable while the entire group can ghost.
        const auto Banks = Self.Arsenal.Groups;
        if (Id == FindBuild(Roster, "WHK-Prime 4xcERPPC"))
        {
            for (int M = 0; M < Armory::SocketCount; ++M)
                if (Self.Arsenal.MountedWeapon(M)) Self.Arsenal.Groups.Members[M] = 1u;
            MechBot::FCommand Grouped;
            Grouped.TappedGroups = 1u;
            FCanyonArenaSim::BudgetPilotVolley(Self, Grouped, Self.OnlineMounts(), Self.HeatSinks().Capacity, 1./30.);
            Check(!Grouped.TappedGroups, "an indivisible four-PPC group is priced as four actual starts");
        }
        else
        {
            int First = -1, Second = -1;
            Self.Arsenal.Groups.Members.fill(0);
            for (int M = 0; M < Armory::SocketCount; ++M)
                if (const auto* Gun = Self.Build.Loadout.WeaponAt(M); Gun && Gun->Delivery == Armory::EDelivery::Beam)
                {
                    if (First < 0) First = M;
                    else { Second = M; break; }
                }
            if (First >= 0 && Second >= 0)
            {
                Self.Arsenal.Groups.Members[Second] = 1u;
                const auto& FirstSpec = TimberWolf::Weapons[static_cast<std::size_t>(*Self.Arsenal.MountedWeapon(First))];
                const auto& SecondSpec = TimberWolf::Weapons[static_cast<std::size_t>(*Self.Arsenal.MountedWeapon(Second))];
                Self.Arsenal.Cycles[First].BurnLeft = .7 * FirstSpec.Burn;
                const double Limit = .8 * Self.HeatSinks().Capacity;
                Self.Arsenal.Heat = Limit - SecondSpec.InstalledHeat() - .25;
                MechBot::FCommand Burning;
                Burning.TappedGroups = 1u;
                FCanyonArenaSim::BudgetPilotVolley(Self, Burning, Self.OnlineMounts(), Limit, 1./30.);
                Check(!Burning.TappedGroups, "a previous beam's unfinished burn uses heat headroom on this frame");
                Self.Arsenal.Cycles[First].BurnLeft = 0.;
                Burning.TappedGroups = 1u;
                FCanyonArenaSim::BudgetPilotVolley(Self, Burning, Self.OnlineMounts(), Limit, 1./30.);
                Check(Burning.TappedGroups == 1u, "the same shot is admitted without the owed heat");
                Self.Arsenal.Heat = 0.;
            }
        }
        Self.Arsenal.Groups = Banks;
        std::array<bool, Armory::SocketCount> Fired{};
        std::vector<std::pair<double,int>> History;
        bool Safe = true, StayedOnline = true;
        for (int Tick = 0; Tick < 180; ++Tick)
        {
            auto Cmd = D.Command(0, 2);
            Self.WeaponPitch = Self.Pitch = Cmd.DesiredPitch;
            Self.WeaponYaw = Self.TorsoYaw = Cmd.DesiredYaw;
            Self.Arsenal.QueueGroups(Cmd.TappedGroups);
            const auto Out = Self.Arsenal.Advance(1./30., Cmd.Trigger, Self.OnlineMounts(), true, false, Self.HeatSinks());
            for (int M = 0; M < Armory::SocketCount; ++M)
                if (Out[M].Starts)
                {
                    Fired[M] = true;
                    History.emplace_back(Self.Arsenal.Cycles[M].LastStart, M);
                }
            StayedOnline &= !Self.Arsenal.Shutdown;
        }
        for (const auto& [Stamp, Mount] : History)
        {
            TimberWolf::FClassicVolleyHeat Volley;
            for (const auto& [OtherStamp, OtherMount] : History)
                if (OtherStamp <= Stamp && Stamp + 1.e-9 < OtherStamp + TimberWolf::VolleyHeatWindow)
                    Volley.Count(*Self.Build.Loadout.WeaponAt(OtherMount), OtherStamp == Stamp);
            Safe &= Volley.ExtraHeat() == 0.;
        }
        Check(Safe && StayedOnline, "an aggressive pilot staggers banks beyond ghost heat and stays online from cold");
        int Heavy = 0, Used = 0;
        for (int M = 0; M < Armory::SocketCount; ++M)
            if (const auto* Gun = Self.Build.Loadout.WeaponAt(M); Gun && (Gun->IsPPC() || Gun->Delivery == Armory::EDelivery::Beam))
            {
                ++Heavy;
                Used += Fired[M];
            }
        Check(Heavy >= 4 && Used == Heavy, "every heavy barrel takes a turn on the sustained firing line");
    }
}

void TestRetention(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Laser = FindBuild(Roster, "RVN-3L 2xERLL Sniper"), Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, 4);
    auto Burn = [&](FCanyonMech& Self) { Self.Arsenal.Cycles[BeamMount(Self)].BurnLeft = 0.6; };
    auto Prepare = [&]()
    {
        auto& Self = D.Setup(Laser, {Atlas});
        Aim(D, 1);
        Self.IntentVictim = 1;
        Self.IntentRegion = ERegion::LeftTorso;
        Self.BeamContactMech = -1;
        Self.BeamContactTime = -100.;
        Burn(Self);
        return &Self;
    };
    // Positive: the same victim and the same live section are held through the burn although the policy now asks for the centre.
    Prepare();
    Check(D.Command(0).AimRegion == ERegion::LeftTorso, "precision gunner keeps the section through an active beam");
    // An active burn holds its section independently of general precision gunnery settings.
    D.Sim.PrecisionGunnery = {true, false};
    Prepare();
    Check(D.Command(0).AimRegion == ERegion::LeftTorso, "the opponent's switch does not touch this team");
    D.Sim.PrecisionGunnery = {false, true};
    Prepare();
    Check(D.Command(0).AimRegion == ERegion::LeftTorso, "a burn holds its section with precision gunnery off for that team");
    D.Sim.PrecisionGunnery = {true, true};
    D.Sim.bPrecisionGunnery = false;
    Prepare();
    Check(D.Command(0).AimRegion == ERegion::LeftTorso, "a burn holds its section with precision gunnery off globally");
    D.Sim.bPrecisionGunnery = true;

    // Free damage is not passed up: the held aim still fires.
    {
        FDuel Clear(W, ClearSeed(W, Laser, Atlas));
        auto& Gunner = Clear.Setup(Laser, {Atlas});
        Gunner.IntentVictim = 1;
        Gunner.IntentRegion = ERegion::LeftTorso;
        Burn(Gunner);
        const FVec Target = Clear.Sim.GetMechs()[1].RegionCenter(Gunner.IntentRegion);
        const FVec Offset = Target - Gunner.Eye();
        const FVec Axis = Offset * (1. / Length(Offset));
        Gunner.TorsoYaw = Gunner.WeaponYaw = YawOf(Axis);
        Gunner.Pitch = Gunner.WeaponPitch = PitchOf(Axis);
        Check(Clear.Sim.TraceRange(Gunner.Eye(), Target + Axis * 1000., Gunner.Index).Mech == 1,
              "the held-section fixture offers a clear shot at the enemy");
        const auto Held = Clear.Command(0);
        Check((Held.Trigger | Held.TappedGroups) != 0, "the held section is still fired on");
    }

    // Releases.
    auto* Self = Prepare();
    Self->Arsenal.Cycles[BeamMount(*Self)].BurnLeft = 0.;
    Check(D.Command(0).AimRegion == ERegion::Hull, "no beam burning and no charge: nothing is held");
    Self = Prepare();
    Self->EnemySeenDirect[1] = false;
    Check(D.Command(0).AimRegion != ERegion::LeftTorso, "a target that is no longer in direct sight is released at once");
    Self = Prepare();
    for (int I = 0; I < 80 && !D.Sim.GetMechs()[1].Damage.IsDisabled(ERegion::LeftTorso); ++I)
        D.Sim.GetMechsMutable()[1].Damage.ApplyWeaponImpact(ERegion::LeftTorso, 30.f, MechChassis::EArmorFacing::Front, 0.f);
    D.Sim.GetMechsMutable()[1].UpdateShedSections();
    Check(D.Sim.GetMechs()[1].Damage.IsDisabled(ERegion::LeftTorso), "setup: the held section is destroyed");
    Check(D.Command(0).AimRegion != ERegion::LeftTorso, "a destroyed section is released");
    Self = Prepare();
    D.Sim.GetMechsMutable()[1].Damage = MechChassis::FChassisDamageModel(D.Sim.GetMechs()[1].Build.Loadout.FittedProtection());
    Self->BeamContactMech = -1;
    Self->BeamContactTime = D.Sim.GetTime();
    Check(D.Command(0).AimRegion == ERegion::LeftTorso, "a beam tick that struck cover does not pull aim off the target");
    // Lifting the burn past a wingman must not cause the clearance check to lower the next aim request.
    {
        auto& S2 = D.Setup(Laser, {Atlas, Atlas, Atlas}, 2);
        auto& M = D.Sim.GetMechsMutable();
        D.Place(2, 30000., 0.);
        D.Place(3, 30000., 2500.);
        M[1].Position = S2.Position + FVec{12000., 0., 0.};
        Aim(D, 2);
        S2.IntentVictim = 2;
        S2.IntentRegion = ERegion::LeftTorso;
        S2.BeamContactMech = -1;
        S2.BeamContactTime = -100.;
        Burn(S2);
        const auto Lift = D.Command(0);
        S2.Pitch = S2.WeaponPitch = Lift.DesiredPitch;
        const auto Next = D.Command(0);
        Check(Lift.AimRegion == ERegion::LeftTorso && Lift.DesiredPitch > 10.f && Next.DesiredPitch == Lift.DesiredPitch,
            "a wingman in the intended burn ray produces a sustained lift instead of pitching up and down");
    }
    // Loss of sight clears the selection immediately and freezes the aim point until this burn ends.
    {
        auto& S2 = D.Setup(Laser, {Atlas, Atlas, Atlas}, 2);
        D.Place(2, 30000., 0.);
        D.Place(3, 30000., 2500.);
        Aim(D, 2);
        S2.IntentVictim = 2;
        S2.IntentRegion = ERegion::LeftTorso;
        Burn(S2);
        FTacticalAction Act{};
        Act.TargetChoice = 0;
        Act.AimChoice = 0;
        Act.FireChoice = 1;
        auto Translate = [&] { return D.Sim.TranslateTacticalAction(S2, Act, FCanyonArenaSim::PhysicsDt); };
        const auto Original = Translate();
        S2.AimNoiseDeg = {};
        D.Place(3, 24000., 7500.);
        S2.BeamContactMech = 3;
        S2.BeamContactTime = D.Sim.GetTime();
        const auto Crossover = Translate();
        Check(S2.SelectedEnemyIdx == 2 && Crossover.DesiredYaw == Original.DesiredYaw,
            "a nearer visible enemy and a stray beam hit cannot pull aim off the original victim");
        S2.EnemySeenDirect[2] = false;
        S2.EnemySpottedByAlly[2] = true;
        S2.DelayedEnemyPos[2].Y += 5000.;
        const auto Obscured = Translate();
        Check(S2.SelectedEnemyIdx == -1 && S2.IntentVictim == 2 && Obscured.DesiredYaw == Original.DesiredYaw &&
              !Obscured.Trigger && !Obscured.TappedGroups,
            "a burn finishes along its last visible aim line with a clear selection when the target goes behind cover");
        S2.Arsenal.Cycles[BeamMount(S2)].BurnLeft = 0.;
        const auto NewShot = Translate();
        Check(S2.SelectedEnemyIdx == 3 && S2.IntentVictim == 3 && NewShot.DesiredYaw != Original.DesiredYaw,
            "when the burn ends the gunner moves on to the other visible enemy");
    }
}

// The real arsenal, geometry queries and per-side Step path. The artificial test ridge is 24 m thick
// so both the long optic sweep and short muzzle sweep sample its physical surface on the Canyon grid.
void TestNativePrecisionGate()
{
    FWorld W;
    std::fill(W.Map.FloorZ.begin(), W.Map.FloorZ.end(), 0.f);
    std::fill(W.Map.CoverZ.begin(), W.Map.CoverZ.end(), 0.f);
    std::fill(W.Map.Flags.begin(), W.Map.Flags.end(), 0);
    W.Map.Geometry = FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    Check(bool(W.Map.Geometry), "surveyed muzzle geometry loads");
    const auto& Roster = GetCurated2017Roster();
    const int Victor = FindBuild(Roster, "VTR-DS 2xPPC + Gauss"), Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, 8707);
    auto& M = D.Setup(Victor, {Atlas, Atlas, Atlas}, 2);
    auto& Seats = D.Sim.GetMechsMutable();
    M.Position = {0., 0., 0.};
    M.Pitch = M.WeaponPitch = 0.;
    Seats[1].Position = {10000., -3000., 0.};
    Seats[2].Position = {30000., 0., 0.};
    Seats[3].Position = {30000., 8000., 0.};
    Aim(D, 2);
    const int Ppc = MountOf(M, [](const Armory::FWeaponDefinition& W) { return W.IsPPC(); });
    const int Gauss = MountOf(M, [](const Armory::FWeaponDefinition& W) { return W.Projectile.Charge > 0.; });
    Check(Ppc >= 0 && Gauss >= 0, "Victor fitted with real precision mounts");
    if (Ppc < 0 || Gauss < 0) return;
    const auto Online = M.OnlineMounts();
    const auto Dt = FCanyonArenaSim::PhysicsDt;
    auto Wall = [&](bool Raised)
    {
        for (int X = 0; X < W.Map.GridN; ++X)
        {
            const double Cm = W.Map.MinXYCm + X * W.Map.CellCm;
            if (Cm < 4800. || Cm >= 7200.) continue;
            for (int Y = 0; Y < W.Map.GridN; ++Y) W.Map.CoverZ[Y * W.Map.GridN + X] = Raised ? 4500.f : 0.f;
        }
    };
    MechBot::FCommand Cmd;
    Cmd.Trigger = M.Arsenal.Groups.Members[Ppc];
    Cmd.AimDistanceCm = 30000.;
    auto Mask = [&]()
    {
        FCanyonArenaSim::FOpticCache Sights;
        TimberWolf::FOnlineMounts Clear;
        D.Sim.BuildNativePrecisionGate(M, Cmd, Dt, Online, Sights, Clear);
        return Clear;
    };
    Check(Mask()[Ppc], "enemy in open lane permits PPC");
    Wall(true);
    Check(!Mask()[Ppc], "ridge ahead of commanded shot rejects PPC");
    {
        auto& Brawler = Seats[1];
        const FVec OldPosition = Brawler.Position;
        Brawler.Position = {0., -3000., 0.};
        Brawler.LegYaw = Brawler.TorsoYaw = Brawler.WeaponYaw = Brawler.Pitch = Brawler.WeaponPitch = 0.;
        MechBot::FCommand Alpha;
        Alpha.Trigger = TimberWolf::AlphaBit;
        Alpha.AimDistanceCm = 30000.;
        FCanyonArenaSim::FOpticCache Sights;
        TimberWolf::FOnlineMounts Clear;
        Check(!D.Sim.BuildNativePrecisionGate(Brawler, Alpha, Dt, Brawler.OnlineMounts(), Sights, Clear) &&
              std::all_of(Clear.begin(), Clear.end(), [](bool Value) { return Value; }),
              "the same ridge leaves conventional autocannons, lasers and missiles on the Atlas untouched");
        Brawler.Position = OldPosition;
    }
    Cmd.Trigger = 0;
    Check(Mask()[Ppc], "inactive PPC is untouched");
    Cmd.Trigger = TimberWolf::AlphaBit;
    Check(!Mask()[Ppc], "alpha strike checks each equipped precision gun");
    Cmd.Trigger = 0;
    M.Arsenal.QueueGroups(M.Arsenal.Groups.Members[Ppc]);
    Check(!Mask()[Ppc], "queued tap without held trigger still sees the ridge");
    const auto Queued = M.Arsenal;
    auto Blocked = Mask();
    auto Shot = M.Arsenal.Advance(Dt, 0, Online, true, false, M.HeatSinks(), true, -1., &Blocked);
    Check(Shot[Ppc].Rounds == 0, "blocked queued PPC produced zero bolts");
    M.Arsenal = Queued;
    Cmd.AimDistanceCm = 0.;
    Check(Mask()[Ppc], "missing commanded aim range leaves an uncharged mount alone");
    Cmd.AimDistanceCm = 30000.;
    M.Arsenal.Cycles[Ppc].ReadyAt = M.Arsenal.Time + 2.;
    Check(Mask()[Ppc], "PPC far from cycling remains untouched");
    M.Arsenal.Cycles[Ppc].ReadyAt = M.Arsenal.Time + Dt + .005;
    Check(!Mask()[Ppc], "PPC within a physics tick plus native ready margin is checked");
    M.Arsenal.Cycles[Ppc].ReadyAt = M.Arsenal.Time;
    // Put the target outside the sight. Locate the first sampled ridge depth on this same barrel axis.
    Seats[2].Position.Y = 8000.;
    const FVec Eye = M.Eye(), Axis = M.AimAxisForMount(Ppc), Origin = M.MuzzleOrigin(Ppc);
    const auto Optic = D.Sim.TraceRange(Eye, Eye + Axis * 600000., M.Index);
    const FVec Dir = Optic.DirectionFrom(Origin, Axis);
    int Lip = 0;
    for (int Reach = 2500; Reach < 8000; Reach += 5)
        if (D.Sim.TraceRange(Origin, Origin + Dir * Reach, M.Index).HasSurface()) { Lip = Reach; break; }
    Check(Optic.Mech < 0 && Lip > 2500, "optic sees terrain with measured muzzle depth");
    Cmd.AimDistanceCm = Lip + Dot(Origin - Eye, Dir) + 200.;
    Check(Mask()[Ppc], "terrain within 2 m of predicted target depth is a permitted backdrop");
    Cmd.AimDistanceCm += 400.;
    Check(!Mask()[Ppc], "terrain more than 4 m short of predicted target depth blocks");
    Cmd.AimDistanceCm = 30000.;
    Wall(false);
    Seats[2].Position.Y = 0.;
    Seats[1].Position = {10000., 0., 0.};
    const auto FriendlySight = D.Sim.TraceRange(Eye, Eye + Axis * 600000., M.Index);
    Check(FriendlySight.Mech == 1, "real sight intersects allied silhouette");
    Cmd.AimDistanceCm = 50.;
    Check(!Mask()[Ppc], "exact visible ally surface takes precedence over short commanded range");
    Seats[1].Position = {35000., 0., 0.};
    Cmd.AimDistanceCm = 50000.;
    Check(Mask()[Ppc], "visible enemy surface ahead of ally permits actual firing lane");
    M.Arsenal = Queued;
    auto Clear = Mask();
    Shot = M.Arsenal.Advance(Dt, 0, Online, true, false, M.HeatSinks(), true, -1., &Clear);
    Check(Shot[Ppc].Rounds > 0, "clear queued PPC physically emits");
    M.Arsenal.Time = 5.;
    M.Arsenal.Cycles[Gauss].ChargeStart = 4.;
    M.Arsenal.Cycles[Gauss].bAtFullCharge = true;
    Cmd.Trigger = Cmd.TappedGroups = 0;
    Cmd.ChargedReleaseMounts = 0;
    const int Ammo = M.Arsenal.Ammo(*M.Arsenal.MountedWeapon(Gauss));
    auto Advance = [&]()
    {
        auto Gate = Mask();
        return M.Arsenal.Advance(Dt, 0, Online, true, false, M.HeatSinks(), true, -1., &Gate)[Gauss];
    };
    Check(!Mask()[Gauss] && Advance().Rounds == 0 && M.Arsenal.Cycles[Gauss].ChargeStart >= 0.,
          "lifting without explicit release holds the charged Gauss even in a clear lane");
    Cmd.ChargedReleaseMounts = uint64_t{1} << Gauss;
    Wall(true);
    Check(!Mask()[Gauss] && Advance().Rounds == 0 && M.Arsenal.Ammo(*M.Arsenal.MountedWeapon(Gauss)) == Ammo,
          "explicit release through a ridge holds the charge and consumes no round");
    Wall(false);
    Check(Mask()[Gauss] && Advance().Rounds == 1 && M.Arsenal.Ammo(*M.Arsenal.MountedWeapon(Gauss)) == Ammo - 1,
          "the held charge emits exactly one Gauss round when its commanded lane clears");

    struct FForceCommand : FCanyonPoptartHook
    {
        int Refined[2]{}, LegacyMask[2]{};
        MechBot::FCommand Forced{};
        void RefineCommand(const FCanyonArenaSim&, FCanyonMech& Pilot, const FTacticalAction&, MechBot::FCommand& Out, double) override
        { ++Refined[Pilot.Team]; Out = Pilot.Index == 0 ? Forced : MechBot::FCommand{}; }
        bool BuildClearToFire(const FCanyonArenaSim&, const FCanyonMech& Pilot, const MechBot::FCommand&, TimberWolf::FOnlineMounts&) override
        { ++LegacyMask[Pilot.Team]; return false; }
    } Hook;
    Wall(true);
    Hook.Forced.Trigger = M.Arsenal.Groups.Members[Ppc];
    Hook.Forced.AimDistanceCm = 30000.;
    D.Sim.PoptartHook = &Hook;
    M.Arsenal = Queued;
    const auto Before = M.Arsenal.Cycles[Ppc].LastStart;
    Check(!D.Sim.Doctrine[0].bNativePrecisionGate && !D.Sim.Doctrine[1].bNativePrecisionGate, "native gate defaults off");
    D.Sim.Doctrine[0].bNativePrecisionGate = true;
    D.Sim.StepSinglePhysicsTick(std::vector<FTacticalAction>(4), Dt);
    Check(Hook.Refined[0] == 2 && Hook.Refined[1] == 2 && Hook.LegacyMask[0] == 0 && Hook.LegacyMask[1] == 2,
          "normal step preserves command refinement, replaces ridge mask only on configured side");
    Check(M.Arsenal.Cycles[Ppc].LastStart == Before, "normal step blocks the physical PPC start at a ridge");
    Wall(false);
    D.Sim.StepSinglePhysicsTick(std::vector<FTacticalAction>(4), Dt);
    Check(M.Arsenal.Cycles[Ppc].LastStart > Before, "normal step emits after the ridge clears");
    D.Sim.Doctrine[0].bNativePrecisionGate = false;
    Hook.Forced = {};
    M.Arsenal.Time = 5.;
    M.Arsenal.Cycles[Gauss].ChargeStart = 4.;
    M.Arsenal.Cycles[Gauss].bAtFullCharge = true;
    const auto Rifle = *M.Arsenal.MountedWeapon(Gauss);
    const int BeforeHold = M.Arsenal.Ammo(Rifle);
    D.Sim.StepSinglePhysicsTick(std::vector<FTacticalAction>(4), Dt);
    Check(M.Arsenal.Ammo(Rifle) == BeforeHold && M.Arsenal.Cycles[Gauss].ChargeStart >= 0.,
          "headless trigger-up without a firing decision keeps the charge");
    Hook.Forced.ChargedReleaseMounts = uint64_t{1} << Gauss;
    D.Sim.StepSinglePhysicsTick(std::vector<FTacticalAction>(4), Dt);
    Check(M.Arsenal.Ammo(Rifle) == BeforeHold - 1, "an explicit release fires the held headless charge");

    auto& Friend = Seats[1];
    D.Sim.Doctrine[0].bLaneCheck = true;
    D.Sim.Doctrine[0].bBodyLane = false;
    D.Sim.Doctrine[0].LaneLeadSec = .6;
    D.Sim.Doctrine[0].LaneRadiusCm = 300.;
    M.Arsenal.Cycles[Gauss].ChargeStart = M.Arsenal.Time - 1.;
    M.DelayedEnemyPos[2] = Seats[2].Position;
    Friend.LegYaw = 90.;
    Friend.Speed = 2000.;
    const auto Crossing = M.MuzzleOrigin(Gauss) + M.AimAxisForMount(Gauss) * 9000.;
    const auto Travel = Direction(Friend.LegYaw, 0.) * (Friend.Speed * D.Sim.Doctrine[0].LaneLeadSec);
    Friend.Position = Friend.Position + Crossing - Friend.RegionCenter(ERegion::Hull) - Travel;
    MechBot::FCommand CrossingCommand{};
    CrossingCommand.ChargedReleaseMounts = uint64_t{1} << Gauss;
    D.Sim.FireEtiquetteV2(M, CrossingCommand, 2, Dt);
    Check(!CrossingCommand.ChargedReleaseMounts && (CrossingCommand.Trigger & M.Arsenal.Groups.Members[Gauss]),
          "predicted wingmate crossing revokes Gauss release authorization before volley coordination");
}

void TestGaussPpcRelease(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int GaussPpc = FindBuild(Roster, "CTF-3D Gauss + 2xERPPC"), Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, 6);
    auto Ready = [&](double PpcWait, double Steady, double ChargeAge) -> std::pair<bool, FCanyonMech*>
    {
        auto& Self = D.Setup(GaussPpc, {Atlas});
        Aim(D, 1);
        const int Gauss = MountOf(Self, [](const Armory::FWeaponDefinition& Def) { return Def.Projectile.Charge > 0.; });
        const int Ppc = MountOf(Self, [](const Armory::FWeaponDefinition& Def) { return Def.IsPPC(); });
        if (Gauss < 0 || Ppc < 0) return {false, &Self};
        const auto GaussDef = TimberWolf::WeaponDefinition(*Self.Arsenal.MountedWeapon(Gauss));
        auto& Cyc = Self.Arsenal.Cycles[static_cast<std::size_t>(Gauss)];
        Cyc.ChargeStart = Self.Arsenal.Time - ChargeAge;
        Cyc.bAtFullCharge = true;
        Self.Arsenal.Cycles[static_cast<std::size_t>(Ppc)].ReadyAt = Self.Arsenal.Time + PpcWait;
        Self.SteadyLineSeconds = Steady;
        Self.SteadyTarget = 1;
        Self.SteadyRegion = ERegion::Hull;
        (void)GaussDef;
        return {true, &Self};
    };
    auto GaussHeld = [&](FCanyonMech& Self, const MechBot::FCommand& Cmd)
    {
        const int Gauss = MountOf(Self, [](const Armory::FWeaponDefinition& Def) { return Def.Projectile.Charge > 0.; });
        return (Cmd.Trigger & Self.Arsenal.Groups.Members[static_cast<std::size_t>(Gauss)]) != 0;
    };
    const double Charge = TimberWolf::WeaponDefinition(TimberWolf::EWeapon::ISGauss).Projectile.Charge;   // a full charge and a little more: well inside the hold window
    {
        auto [Ok, Self] = Ready(0.20, 1.0, Charge + 0.05);
        Check(Ok, "Gauss and PPC mounts found");
        if (Ok) Check(GaussHeld(*Self, D.Command(0)), "a charged Gauss waits briefly for a PPC about to be ready on a steady open line");
    }
    {
        auto [Ok, Self] = Ready(0.0, 1.0, Charge + 0.05);
        if (Ok)
        {
            const auto Cmd = D.Command(0);
            const int Gauss = MountOf(*Self, [](const Armory::FWeaponDefinition& Def) { return Def.Projectile.Charge > 0.; });
            Check(!GaussHeld(*Self, Cmd) && (Cmd.ChargedReleaseMounts & (uint64_t{1} << Gauss)),
                "with the PPC ready the pilot explicitly releases its charged Gauss");
            const auto Cool = D.Command(0, 0);
            Check(!Cool.ChargedReleaseMounts, "lifting the trigger to cool provides no Gauss release intent");
        }
    }
    {
        auto [Ok, Self] = Ready(1.2, 1.0, Charge + 0.05);
        if (Ok) Check(!GaussHeld(*Self, D.Command(0)), "a PPC that is not truly close is never waited for");
    }
    {
        auto [Ok, Self] = Ready(0.20, 0.0, Charge + 0.05);
        if (Ok) Check(!GaussHeld(*Self, D.Command(0)), "an unsteady line (a fleeting peek) never holds the slug");
    }
    {
        const auto& GaussDef = TimberWolf::WeaponDefinition(TimberWolf::EWeapon::ISGauss);
        auto [Ok, Self] = Ready(0.20, 1.0, GaussDef.Projectile.Charge + GaussDef.Projectile.ChargeHold - 0.1);
        if (Ok) Check(!GaussHeld(*Self, D.Command(0)), "a charge about to expire is released, not waited out");
    }
    {
        D.Sim.PrecisionGunnery = {false, true};
        auto [Ok, Self] = Ready(0.20, 1.0, Charge + 0.05);
        if (Ok) Check(!GaussHeld(*Self, D.Command(0)), "the original gunner never holds");
        D.Sim.PrecisionGunnery = {true, true};
    }
    {
        auto [Ok, Self] = Ready(0.20, 1.0, Charge + 0.05);
        if (Ok)
        {
            Self->EnemySeenDirect[1] = false;
            Check(!GaussHeld(*Self, D.Command(0)), "a lost line releases the Gauss immediately");
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------------------
void TestSteadyLineAndWaitingPpc(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int GaussPpc = FindBuild(Roster, "CTF-3D Gauss + 2xERPPC"), Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, 14);
    auto Steady = [&](int Fit, const std::vector<int>& Others, int TeamSize) -> FCanyonMech&
    {
        auto& Self = D.Setup(Fit, Others, TeamSize);
        Aim(D, TeamSize);
        Self.SteadyLineSeconds = 1.0;
        Self.SteadyTarget = TeamSize;
        Self.SteadyRegion = ERegion::Hull;
        return Self;
    };
    {
        auto& Self = Steady(GaussPpc, {Atlas}, 1);
        D.Command(0);
        Check(Self.SteadyLineSeconds > 1.0, "an unbroken aligned line keeps building its steadiness");
    }
    {
        auto& Self = Steady(GaussPpc, {Atlas}, 1);
        Self.SteadyTarget = 7;
        D.Command(0);
        Check(Self.SteadyLineSeconds < 0.1, "a different target starts the steady line over");
    }
    {
        auto& Self = Steady(GaussPpc, {Atlas}, 1);
        Self.SteadyRegion = ERegion::LeftTorso;
        D.Command(0);
        Check(Self.SteadyLineSeconds < 0.1, "a different section starts the steady line over");
    }
    for (const int Hold : {0, 4})
    {
        auto& Self = Steady(GaussPpc, {Atlas}, 1);
        D.Command(0, Hold);
        Check(Self.SteadyLineSeconds == 0., "a hold-fire or escape request breaks the steady line");
    }
    {
        auto& Self = Steady(GaussPpc, {Atlas}, 1);
        Self.Arsenal.Heat = Self.HeatSinks().Capacity * 0.99;
        D.Command(0);
        Check(Self.SteadyLineSeconds == 0., "a heat-limited pause breaks the steady line");
    }
    {
        auto& Self = Steady(GaussPpc, {Atlas}, 1);
        Self.Arsenal.Shutdown = true;
        D.Command(0);
        Check(Self.SteadyLineSeconds == 0., "an offline reactor breaks the steady line");
    }
    {
        auto& Self = Steady(GaussPpc, {Atlas}, 1);
        Self.BeamContactMech = -1;
        Self.BeamContactTime = D.Sim.GetTime();
        D.Command(0);
        Check(Self.SteadyLineSeconds == 0., "a beam that struck cover or another mech breaks the steady line");
    }
    {
        auto& Self = Steady(GaussPpc, {Atlas}, 1);
        Self.EnemySeenDirect[1] = false;
        D.Command(0);
        Check(Self.SteadyLineSeconds == 0., "losing direct sight breaks the steady line");
    }
    {
        auto& Self = Steady(GaussPpc, {Atlas, Atlas, Atlas}, 2);
        D.Sim.GetMechsMutable()[1].Position = Self.Position + FVec{12000., 0., 0.};
        D.Command(0);
        Check(Self.SteadyLineSeconds == 0., "a wingman in the line breaks the steady line");
    }
    {
        auto& Self = Steady(GaussPpc, {Atlas}, 1);
        Self.WeaponYaw = 25.f;
        D.Command(0);
        Check(Self.bArmLocked && Self.SteadyLineSeconds > 1., "a mixed fit measures a steady line along the torso axis");
    }

    // The waiting PPC itself must be able to shoot.
    const double Charge = TimberWolf::WeaponDefinition(TimberWolf::EWeapon::ISGauss).Projectile.Charge;
    auto Wait = [&](auto&& Spoil) -> bool
    {
        auto& Self = Steady(GaussPpc, {Atlas}, 1);
        const int Gauss = MountOf(Self, [](const Armory::FWeaponDefinition& Def) { return Def.Projectile.Charge > 0.; });
        std::vector<int> Ppcs;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
            if (const auto W2 = Self.Arsenal.MountedWeapon(Mount))
                if (TimberWolf::WeaponDefinition(*W2).IsPPC()) Ppcs.push_back(Mount);
        auto& Cyc = Self.Arsenal.Cycles[static_cast<std::size_t>(Gauss)];
        Cyc.ChargeStart = Self.Arsenal.Time - (Charge + 0.05);
        Cyc.bAtFullCharge = true;
        for (int P : Ppcs) Self.Arsenal.Cycles[static_cast<std::size_t>(P)].ReadyAt = Self.Arsenal.Time + 0.2;
        Spoil(Self, Ppcs);
        const auto Cmd = D.Command(0);
        return (Cmd.Trigger & Self.Arsenal.Groups.Members[static_cast<std::size_t>(Gauss)]) != 0;
    };
    Check(Wait([](FCanyonMech&, const std::vector<int>&) {}), "baseline: a PPC about to be ready is waited for");
    Check(!Wait([&](FCanyonMech& S, const std::vector<int>&) { D.Place(1, 400000., 0.); Aim(D, 1); S.SteadyLineSeconds = 1.0; }), "a PPC out of range is not waited for");
    Check(!Wait([](FCanyonMech& S, const std::vector<int>& P) { for (int M : P) S.Arsenal.Groups.Members[static_cast<std::size_t>(M)] = 0; }), "a PPC in no firing group is not waited for");
    Check(!Wait([](FCanyonMech& S, const std::vector<int>&) { S.Arsenal.Heat = S.HeatSinks().Capacity * 0.79; }), "a PPC whose shot would overheat the pilot is not waited for");
    Check(!Wait([](FCanyonMech& S, const std::vector<int>& P) { for (int M : P) S.Arsenal.LostMounts[static_cast<std::size_t>(M)] = true; }), "a PPC that is offline is not waited for");
    Check(!Wait([](FCanyonMech& S, const std::vector<int>& P) { for (int M : P) S.Arsenal.Cycles[static_cast<std::size_t>(M)].ReadyAt = S.Arsenal.Time + 0.9; }), "a PPC with a long wait is not waited for");
}

// ---------------------------------------------------------------------------------------------------------------------------------
void TestHitscanLeadAndOcclusion(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Mixed = FindBuild(Roster, "EBJ-A Gauss + 6xcERML"), Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    const uint64_t MixedSeed = ClearSeed(W, Mixed, Atlas);
    FDuel D(W, MixedSeed);
    // A mixed Gauss + laser build against a target crossing at 8 m/s: a burning laser leads by the reaction delay only, the slug by its flight
    // time as well. Without a beam burning the precision gunner leads exactly like the original one.
    auto Yaw = [&](bool bPrecision, bool bBurn)
    {
        FDuel Fresh(W, MixedSeed);   // the same seed, so every variant starts from the identical placement
        auto& D = Fresh;
        D.Sim.PrecisionGunnery = {bPrecision, true};
        auto& Self = D.Setup(Mixed, {Atlas});
        Aim(D, 1);
        Self.AimNoiseDeg = {};
        Self.DelayedEnemyVel[1] = FVec{0., 800., 0.};
        const int Laser = MountOf(Self, [](const Armory::FWeaponDefinition& Def) { return Def.Mount == Armory::EMount::Energy && !Def.IsPPC(); });
        if (bBurn && Laser >= 0) Self.Arsenal.Cycles[static_cast<std::size_t>(Laser)].BurnLeft = 0.5;
        return static_cast<double>(D.Command(1).DesiredYaw);
    };
    const double Burning = Yaw(true, true), Original = Yaw(false, true), Idle = Yaw(true, false), IdleOriginal = Yaw(false, false);
    std::printf("  yaw lead: burning %.4f original %.4f idle %.4f idleOriginal %.4f\n", Burning, Original, Idle, IdleOriginal);
    Check(Original > Burning + 0.05, "during a laser burn the precision gunner leads less than the projectile gunner (no flight time)");
    Check(std::abs(Idle - IdleOriginal) < 1.e-9 && std::abs(Idle - Original) < 1.e-9, "with no beam burning the shell lead is unchanged");
    D.Sim.PrecisionGunnery = {true, true};

    // Section retention yields only when the aimed section is really covered. At every orientation of the victim the aimed left torso is
    // either exposed to the shooter's eye or met by another part first; with the beam landing on another section the pilot must keep the
    // pinpoint exactly when the aimed section is exposed.
    const int Raven = FindBuild(Roster, "RVN-3L 2xERLL Sniper");
    const uint64_t RavenSeed = ClearSeed(W, Raven, Atlas);
    int NumExposed = 0, NumCovered = 0, Wrong = 0;
    for (double Angle = 0.; Angle < 360.; Angle += 10.)
    {
        FDuel Fresh(W, RavenSeed);
        auto& S = Fresh.Setup(Raven, {Atlas});
        auto& V = Fresh.Sim.GetMechsMutable()[1];
        V.LegYaw = V.TorsoYaw = static_cast<float>(Angle);
        Aim(Fresh, 1);
        const auto Probe = Fresh.Sim.TraceRange(S.Eye(), V.RegionCenter(ERegion::LeftTorso), 0);
        const bool bExposed = Probe.Mech == 1 && Probe.Region == ERegion::LeftTorso;
        S.IntentVictim = 1;
        S.IntentRegion = ERegion::LeftTorso;
        S.Arsenal.Cycles[BeamMount(S)].BurnLeft = 0.6;
        S.BeamContactMech = 1;                 // the beam is landing on the victim ...
        S.BeamContactRegion = ERegion::Hull;   // ... but on another section
        S.BeamContactTime = Fresh.Sim.GetTime();
        (bExposed ? NumExposed : NumCovered)++;
        Wrong += Fresh.Sim.HoldsPrecisionIntent(S) != bExposed;
    }
    if (NumExposed > 0 && NumCovered > 0)
        Check(Wrong == 0, "retention yields to the exposed section exactly when the aimed one is covered (beam on another section)");
    else
        std::printf("  (%d exposed / %d covered orientations: occlusion release test skipped)\n", NumExposed, NumCovered);
    // The same policy request, before and after the aimed section becomes covered, through the real command layer: the identical AimChoice
    // (the weaker side torso) is honoured while exposed; once covered, a fresh beam contact on another live section of the same victim is
    // aimed instead and recorded as the new intent, and with no such contact a section a trace can reach is aimed.
    int Pairs = 0;
    for (const bool bContact : {true, false})
    {
        int Open = 0, Blocked = 0;
        for (double Angle = 0.; Angle < 360.; Angle += 10.)
        {
            FDuel Fresh(W, RavenSeed);
            auto& S = Fresh.Setup(Raven, {Atlas});
            auto& V = Fresh.Sim.GetMechsMutable()[1];
            V.LegYaw = V.TorsoYaw = static_cast<float>(Angle);
            for (int I = 0; I < 8; ++I) V.Damage.ApplyWeaponImpact(ERegion::LeftTorso, 6.f, MechChassis::EArmorFacing::Front, 0.f);   // weakest side
            Aim(Fresh, 1);
            Fresh.Sim.SampleContact(S, V, Fresh.Sim.GetTime(), .1);
            Fresh.Sim.SetLiveClock(Fresh.Sim.GetTime() + S.Skill.ReactionTime);
            const auto Probe = Fresh.Sim.TraceRange(S.Eye(), V.RegionCenter(ERegion::LeftTorso), 0);
            const bool bExposed = Probe.Mech == 1 && Probe.Region == ERegion::LeftTorso;
            S.Arsenal.Cycles[BeamMount(S)].BurnLeft = 0.6;
            if (bContact)
            {
                S.BeamContactMech = 1;
                S.BeamContactRegion = ERegion::Hull;
                S.BeamContactTime = Fresh.Sim.GetTime();
            }
            const ERegion Aimed = Fresh.Command(1).AimRegion;     // AimChoice 1: the weaker live side torso
            if (bExposed)
            {
                ++Open;
                Check(Aimed == ERegion::LeftTorso && S.IntentRegion == ERegion::LeftTorso, "exposed: the requested section is aimed");
            }
            else
            {
                ++Blocked;
                if (bContact) Check(Aimed == ERegion::Hull && S.IntentRegion == ERegion::Hull, "covered with a fresh contact elsewhere: the exposed contact is aimed and recorded");
                else
                {
                    const auto Alt = Fresh.Sim.TraceRange(S.Eye(), V.RegionCenter(Aimed), 0);
                    Check(Aimed != ERegion::LeftTorso && S.IntentRegion == Aimed && Alt.Mech == 1 && Alt.Region == Aimed,
                          "covered with no contact: a visible alternate section is aimed and recorded");
                }
            }
            // Precision off still selects the requested section before the next burn begins.
            S.Arsenal.Cycles[BeamMount(S)].BurnLeft = 0.;
            Fresh.Sim.PrecisionGunnery = {false, true};
            Check(Fresh.Command(1).AimRegion == ERegion::LeftTorso, "precision off keeps the policy section between burns");
        }
        if (Open > 0 && Blocked > 0) ++Pairs;
    }
    Check(Pairs == 2, "found exposed and covered orientations for both fallback cases");
    (void)Roster;
}

// ---------------------------------------------------------------------------------------------------------------------------------
void TestMeasurement(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int GaussPpc = FindBuild(Roster, "CTF-3D Gauss + 2xERPPC"), Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    FDuel D(W, 8);
    // A PPC can hit the arm, then splash the side torso and cause the entire arm to detach.
    {
        D.Setup(GaussPpc, {Atlas});
        auto& M = D.Sim.GetMechsMutable();
        auto& Victim = M[1];
        const auto Side = Victim.Damage.GetHealth(ERegion::LeftTorso);
        Victim.Damage.ApplyWeaponImpact(ERegion::LeftTorso, Side.FrontArmor + Side.Structure - 1.f,
                                        MechChassis::EArmorFacing::Front, 0.f);
        const FPrecisionTag Tag{1, ERegion::LeftArm, false};
        D.Sim.ApplyDamageToMech(M[0], Victim, ERegion::LeftArm, {-1., 0., 0.}, 10., 0.25,
                                MechChassis::EArmorFacing::Front, &Tag);
        Check(Victim.Damage.IsDisabled(ERegion::LeftTorso) && Victim.Damage.IsDisabled(ERegion::LeftArm) &&
              M[0].EnemyDamageDealt > 10. && M[0].PrecisionVolleyDirectDamage == 10. && M[0].PrecisionVolleyOnSectionDamage == 10.,
              "splash-detached arm HP is excluded from the primary pinpoint damage");
    }
    // Splash and friendly fire are excluded, the total is kept.
    {
        D.Setup(GaussPpc, {Atlas, GaussPpc}, 1);
        auto& M = D.Sim.GetMechsMutable();
        auto& Shooter = M[0];
        const FPrecisionTag Tag{1, ERegion::Hull, false};
        auto Probe = M[1].Damage;
        const auto Own = Probe.ApplyWeaponImpact(ERegion::Hull, 20.f, MechChassis::EArmorFacing::Front, 0.f);
        D.Sim.ApplyDamageToMech(Shooter, M[1], ERegion::Hull, FVec{-1., 0., 0.}, 20., 0.25, MechChassis::EArmorFacing::Front, &Tag);
        const double Direct = Shooter.PrecisionDirectDamage;
        Check(Direct > 0. && std::abs(Direct - (Own.ArmorDamage + Own.StructureDamage)) < 1.e-4 && Shooter.EnemyDamageDealt > Direct + 1.e-6,
              "splash is excluded from precision credit while total damage keeps it");
        Check(std::abs(Shooter.PrecisionOnSectionDamage - Direct) < 1.e-4 && Shooter.PrecisionVolleyDirectDamage == Direct && Shooter.PrecisionBeamDirectDamage == 0.,
              "a volley hit on the intended section is credited to the volley; the section lost exactly the splash-free HP");
        const double Before = Shooter.PrecisionDirectDamage;
        const FPrecisionTag Elsewhere{1, ERegion::LeftTorso, true};
        D.Sim.ApplyDamageToMech(Shooter, M[1], ERegion::Hull, FVec{-1., 0., 0.}, 10., 0., MechChassis::EArmorFacing::Front, &Elsewhere);
        Check(Shooter.PrecisionDirectDamage > Before && std::abs(Shooter.PrecisionOnSectionDamage - Direct) < 1.e-4 && Shooter.PrecisionBeamDirectDamage > 0. &&
                  Shooter.PrecisionBeamOnSectionDamage == 0.,
              "a beam hit on the intended victim but another section is direct, not on-section");
        // A hit on the wrong enemy is still direct damage but never on-section.
        auto& M2 = D.Sim.GetMechsMutable();
        (void)M2;
    }
    // Wrong enemy, inward transfer and adjacent splash.
    {
        D.Setup(GaussPpc, {Atlas, Atlas}, 2);
        D.Sim.GetMechsMutable();
        auto& M = D.Sim.GetMechsMutable();
        auto& Shooter = M[0];
        const FPrecisionTag Intended{2, ERegion::LeftTorso, true};
        const double D0 = Shooter.PrecisionDirectDamage, S0 = Shooter.PrecisionOnSectionDamage;
        D.Sim.ApplyDamageToMech(Shooter, M[3], ERegion::LeftTorso, FVec{-1., 0., 0.}, 12., 0., MechChassis::EArmorFacing::Front, &Intended);
        Check(Shooter.PrecisionDirectDamage > D0 && Shooter.PrecisionOnSectionDamage == S0, "a hit on the wrong enemy counts as direct but off-section");
        // Adjacent splash: intended Hull, hit on the left torso with splash into the hull: the hull's splash HP is not on-section.
        const FPrecisionTag HullIntent{2, ERegion::Hull, false};
        const double S1 = Shooter.PrecisionOnSectionDamage;
        const double HullBefore = M[2].Damage.GetHealth(ERegion::Hull).Armor + M[2].Damage.GetHealth(ERegion::Hull).Structure;
        D.Sim.ApplyDamageToMech(Shooter, M[2], ERegion::LeftTorso, FVec{-1., 0., 0.}, 20., 0.25, MechChassis::EArmorFacing::Front, &HullIntent);
        const double HullAfter = M[2].Damage.GetHealth(ERegion::Hull).Armor + M[2].Damage.GetHealth(ERegion::Hull).Structure;
        Check(HullAfter < HullBefore && Shooter.PrecisionOnSectionDamage == S1, "splash into the intended section is not on-section (the hit landed elsewhere)");
        // Inward transfer: the left arm is destroyed; more damage addressed to it spills inward, which is direct but not on the arm.
        auto& Arm = M[2];
        for (int I = 0; I < 80 && !Arm.Damage.IsDisabled(ERegion::LeftArm); ++I)
            Arm.Damage.ApplyWeaponImpact(ERegion::LeftArm, 30.f, MechChassis::EArmorFacing::Front, 0.f);
        const FPrecisionTag ArmIntent{2, ERegion::LeftArm, true};
        const double D2 = Shooter.PrecisionDirectDamage, S2 = Shooter.PrecisionOnSectionDamage;
        D.Sim.ApplyDamageToMech(Shooter, Arm, ERegion::LeftArm, FVec{-1., 0., 0.}, 25., 0., MechChassis::EArmorFacing::Front, &ArmIntent);
        Check(Arm.Damage.IsDisabled(ERegion::LeftArm) && Shooter.PrecisionDirectDamage > D2 && Shooter.PrecisionOnSectionDamage == S2,
              "transfer past a destroyed section is direct damage but never on-section");
    }
    // Friendly fire: a teammate is never credited.
    {
        D.Setup(GaussPpc, {GaussPpc, Atlas, Atlas}, 2);
        auto& M = D.Sim.GetMechsMutable();
        const FPrecisionTag Tag{1, ERegion::Hull, true};
        const double Before = M[0].PrecisionDirectDamage;
        D.Sim.ApplyDamageToMech(M[0], M[1], ERegion::Hull, FVec{-1., 0., 0.}, 10., 0., MechChassis::EArmorFacing::Front, &Tag);
        Check(M[0].PrecisionDirectDamage == Before && M[0].FriendlyDamageDealt > 0., "friendly hits are never precision damage");
    }
    // A real exchange: both gunners measure, and the split adds up.
    for (const bool bOn : {true, false})
    {
        FCanyonMech* Shooter = nullptr;
        for (uint64_t Seed = 1; Seed <= 40; ++Seed)
        {
            FCanyonArenaSim Sim(&W.Map, Seed * 17);
            const std::vector<int> Fits = {FindBuild(Roster, "EBJ-A Gauss + 6xcERML"), Atlas};
            Sim.ResetMatch(1, true, &Fits);
            auto& M = Sim.GetMechsMutable();
            if (!W.Map.HasLineOfSight(M[0].Eye(), M[1].RegionCenter(ERegion::Hull)) || Length2D(M[1].Position - M[0].Position) > 60000.) continue;
            Sim.PrecisionGunnery = {bOn, true};
            std::vector<FTacticalAction> Acts(2);
            for (int Step = 0; Step < 400 && !Sim.IsDone(); ++Step)
            {
                for (int I = 0; I < 2; ++I)
                    if (Sim.GetMechs()[static_cast<std::size_t>(I)].Alive()) Acts[static_cast<std::size_t>(I)] = FCanyonHeuristicTeacher::Decide(Sim, I, Sim.GetTime());
                Acts[0].AimChoice = (Step / 2) % 2;   // a restless policy: centre, then side torso, every other decision
                Sim.Step(Acts);
            }
            const auto& S = Sim.GetMechs()[0];
            if (S.EnemyDamageDealt < 20.) continue;
            const bool bSums = std::abs(S.PrecisionBeamDirectDamage + S.PrecisionVolleyDirectDamage - S.PrecisionDirectDamage) < 1.e-6 &&
                               std::abs(S.PrecisionBeamOnSectionDamage + S.PrecisionVolleyOnSectionDamage - S.PrecisionOnSectionDamage) < 1.e-6;
            Check(bSums && S.PrecisionOnSectionDamage <= S.PrecisionDirectDamage + 1.e-9 && S.PrecisionDirectDamage <= S.EnemyDamageDealt + 1.e-9,
                  "measurement is consistent: on-section <= direct <= total, parts add up");
            Check(S.PrecisionDirectDamage > 0., "a real exchange produces measured direct damage");
            std::printf("  gunner %s: total %.0f direct %.0f on-section %.0f (beam %.0f / volley %.0f), dual releases %d\n", bOn ? "precision" : "original",
                        S.EnemyDamageDealt, S.PrecisionDirectDamage, S.PrecisionOnSectionDamage, S.PrecisionBeamDirectDamage, S.PrecisionVolleyDirectDamage,
                        S.PrecisionDualReleases);
            Shooter = &Sim.GetMechsMutable()[0];
            break;
        }
        Check(Shooter != nullptr, "found an open 1v1 set-up with real damage");
    }
}

void TestRewardTerm(FWorld& W)
{
    for (const int Size : {2, 8})
    {
        FCanyonArenaSim Sim(&W.Map, 91);
        Sim.ResetMatch(Size, true);
        std::vector<FTacticalAction> Acts(static_cast<std::size_t>(2 * Size));
        bool bMatch = true, bSawTerm = false;
        for (int Step = 0; Step < 300 && !Sim.IsDone(); ++Step)
        {
            std::vector<double> OnSection0, Dealt0, Focus0, Spot0, Shield0, Friendly0, Block0;
            std::vector<int> Kills0, Shut0;
            for (const auto& M : Sim.GetMechs())
            {
                OnSection0.push_back(M.PrecisionOnSectionDamage); Dealt0.push_back(M.EnemyDamageDealt); Focus0.push_back(M.FocusFireDamageDealt);
                Spot0.push_back(M.SpotAssistDamage); Shield0.push_back(M.DamageTakenShield); Friendly0.push_back(M.FriendlyDamageDealt);
                Block0.push_back(M.BlockedAllyLaneSeconds); Kills0.push_back(M.Kills); Shut0.push_back(M.Shutdowns);
            }
            for (int I = 0; I < 2 * Size; ++I)
                if (Sim.GetMechs()[static_cast<std::size_t>(I)].Alive()) Acts[static_cast<std::size_t>(I)] = FCanyonHeuristicTeacher::Decide(Sim, I, Sim.GetTime());
            const auto Rew = Sim.Step(Acts);
            if (Sim.IsDone()) break;
            for (const auto& M : Sim.GetMechs())
            {
                const std::size_t I = static_cast<std::size_t>(M.Index);
                const double OnSection = (Size == 8 ? M.PrecisionOnSectionDamage - OnSection0[I] : 0.);
                const double Expect = 0.0006 * OnSection + 0.012 * (M.EnemyDamageDealt - Dealt0[I]) + 0.010 * (M.FocusFireDamageDealt - Focus0[I]) +
                                      0.008 * (M.SpotAssistDamage - Spot0[I]) + 0.004 * (M.DamageTakenShield - Shield0[I]) + 0.75 * (M.Kills - Kills0[I]) -
                                      0.085 * (M.FriendlyDamageDealt - Friendly0[I]) - 0.35 * (M.BlockedAllyLaneSeconds - Block0[I]) - 0.45 * (M.Shutdowns - Shut0[I]);
                bMatch = bMatch && std::abs(Rew.Individual[I] - static_cast<float>(Expect)) < 2.e-3f;
                bSawTerm = bSawTerm || OnSection > 0.;
            }
        }
        Check(bMatch, Size == 8 ? "8v8 individual reward = old terms + 0.0006 * this step's on-section damage" : "2v2 individual reward is unchanged (no pinpoint term)");
        if (Size == 8) Check(bSawTerm, "the 8v8 run produced on-section damage to reward");
    }
}

// ---------------------------------------------------------------------------------------------------------------------------------
void TestCoveringAndHealth(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    int Cat = -1;
    for (int I = 0; I < static_cast<int>(Roster.size()); ++I)
        if (Armory::SameId(Roster[I].Loadout.Chassis().Id, "CPLT-C1") &&
            (Roster[I].Loadout.HasAmmoConsumer(Armory::EAmmo::LRM) || Roster[I].Loadout.HasAmmoConsumer(Armory::EAmmo::LRMArtemis)))
        {
            Cat = I;
            break;
        }
    if (Cat < 0) throw std::runtime_error("Missing Catapult LRM support parent");
    FDuel D(W, 12);
    // An LRM carrier with a completed lock covers a target it cannot directly see; a target beyond the rack's window is not covered.
    D.Setup(Atlas, {Cat, Atlas, Atlas}, 2);
    auto& M = D.Sim.GetMechsMutable();
    auto& Carrier = M[1];
    Carrier.Position = M[0].Position + FVec{0., -20000., 0.};
    D.Place(2, 40000., 0.);
    Carrier.EnemySeenDirect.fill(false);
    Carrier.SensorContact.fill(false);
    Carrier.SensorContact[2] = true;
    Carrier.DelayedEnemyPos[2] = M[2].Position;
    Carrier.LockedEnemyIdx = 2;
    Carrier.MissileLockFraction = 1.;
    const int Rack = MountOf(Carrier, [](const Armory::FWeaponDefinition& Gun) { return Gun.Missile.bGuided; });
    const bool bArc = W.Map.ClearParabolicArc(Carrier.MuzzleOrigin(Rack), M[2].Position + FVec{0., 0., 600.}, 3200.);
    if (bArc)
    {
        Check(D.Sim.IsCoveringAlly(Carrier, 2), "a locked guided rack covers a target it holds genuine contact on without direct sight");
        Carrier.SelectedEnemyIdx = 2;
        const FVec Previous = M[0].DelayedEnemyPos[2];
        D.Sim.BroadcastCallouts(uint32_t{1} << 1);
        Check(D.Sim.HasReportedCover(M[0], Carrier, 2), "a carrier can report support on a genuine lock without personal sight");
        Check(Length(M[0].DelayedEnemyPos[2] - Previous) == 0., "a support-only report carries no target location");
        M[2].Position = Carrier.Position + FVec{200000., 0., 0.};
        Carrier.DelayedEnemyPos[2] = M[2].Position;
        Check(!D.Sim.IsCoveringAlly(Carrier, 2), "a target beyond the rack's range window is not covered");
        M[2].Position = Carrier.Position + FVec{40000., 0., 0.};
        Carrier.DelayedEnemyPos[2] = M[2].Position;
        Carrier.MissileLockFraction = 0.5;
        Check(!D.Sim.IsCoveringAlly(Carrier, 2), "an unfinished lock covers nothing");
    }
    else
        std::printf("  (indirect-lane arc blocked on this terrain; lane test skipped)\n");

    // Radio-off health: exact figures only with the radio or with line of sight; otherwise the unknown prior.
    FDuel H(W, 3);
    H.Setup(Atlas, {Atlas, Atlas, Atlas}, 2);
    auto& A = H.Sim.GetMechsMutable();
    A[1].Damage.ApplyWeaponImpact(ERegion::Hull, 40.f, MechChassis::EArmorFacing::Front, 0.f);
    const double Actual = .01 * std::nearbyint(A[1].Damage.GetIntegrityPercent());
    bool bFoundBlocked = false;
    FRandom Rng(5);
    for (int Try = 0; Try < 4000 && !bFoundBlocked; ++Try)
    {
        const FVec Base = A[0].Position;
        const FVec P{Base.X + Rng.Range(-30000., 30000.), Base.Y + Rng.Range(-30000., 30000.), 0.};
        const FVec Q = W.Map.FindNearestWalkable(P.X, P.Y);
        A[1].Position = Q;
        if (!W.Map.HasLineOfSight(A[0].Eye(), A[1].RegionCenter(ERegion::Hull))) bFoundBlocked = true;
    }
    if (bFoundBlocked)
    {
        H.Sim.TeamComms[0] = ECanyonComms::Off;
        Check(std::abs(H.Sim.KnownAllyHealth(A[0], A[1]) - 0.75) < 1.e-9, "radio off, behind rock: the wingman's health is the unknown prior");
        H.Sim.TeamComms[0] = ECanyonComms::Callouts;
        Check(std::abs(H.Sim.KnownAllyHealth(A[0], A[1]) - Actual) < 1.e-9, "the lance row shows rounded whole-mech integrity");
        H.Sim.TeamComms[0] = ECanyonComms::Off;
        std::array<float, kObsDim> Obs{};
        H.Sim.Observe(0, Obs.data());
        bool bSlot = false;
        for (int S = 0; S < 3; ++S) bSlot |= std::abs(Obs[static_cast<std::size_t>(46 + 7 * S + 3)] - Actual) < 1.e-6 && Obs[static_cast<std::size_t>(46 + 7 * S)] == 1.f;
        Check(!bSlot, "the observation does not carry a hidden wingman's exact health");
    }
    else
        std::printf("  (no rock-blocked pair found; radio-off health test skipped)\n");
    // Line of sight returns the exact figure even with the radio off.
    A[0].LegYaw = A[0].TorsoYaw = A[0].Pitch = 0.;
    A[1].Position = A[0].Position + FVec{4000., 0., 0.};
    if (W.Map.HasLineOfSight(A[0].Eye(), A[1].RegionCenter(ERegion::Hull)))
    {
        H.Sim.TeamComms[0] = ECanyonComms::Off;
        Check(std::abs(H.Sim.KnownAllyHealth(A[0], A[1]) - Actual) < 1.e-9, "radio off but in plain sight: the lance integrity is visible");
    }
}
} // namespace

int main()
{
    FWorld World;
    TestFitArmLock(World);
    TestUltraDoubleTap(World);
    TestAvailableShot(World);
    TestTurnsForShot(World);
    TestShieldSwitch(World);
    TestHeightAwareSearch(World);
    TestBuildPositioning(World);
    TestEliteTracking(World);
    TestCockpitKnowledge();
    TestPeekReaction();
    TestSamePaperdoll(World);
    TestAttentionSwitch(World);
    TestCrowdedGunTrack(World);
    TestObservedTurn(World);
    TestPrecisionPeekFuel(World);
    TestVolleyBudget(World);
    TestRetention(World);
    TestNativePrecisionGate();
    TestGaussPpcRelease(World);
    TestSteadyLineAndWaitingPpc(World);
    TestHitscanLeadAndOcclusion(World);
    TestMeasurement(World);
    TestRewardTerm(World);
    TestCoveringAndHealth(World);
    std::printf(Failures == 0 ? "canyon_gunnery_tests PASSED\n" : "canyon_gunnery_tests FAILED (%d)\n", Failures);
    return Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
