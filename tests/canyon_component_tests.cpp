// Aim-component choice through the real command layer: TranslateTacticalAction's AimRegion for a scanned and an unscanned contact.
//
//   g++ -std=c++17 -O2 -ISource/MechPrototype tests/canyon_component_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_component_tests
//   /tmp/canyon_component_tests        (run from the project root: the map path is relative; a missing map falls back to the built-in one)
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../tools/mech-ai/CanyonFitTrials.h"
#include "MechNeuralPilot.h"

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

// Wear the selected section down through normal impacts.
void Wear(FCanyonMech& Mech, ERegion Region, int Hits, bool bDestroy)
{
    for (int I = 0; I < Hits && !Mech.Damage.IsDisabled(Region); ++I)
        Mech.Damage.ApplyWeaponImpact(Region, bDestroy ? 25.f : 6.f, MechChassis::EArmorFacing::Front, 0.f);
}

struct FScene
{
    FCanyonMap Map;
    FCanyonArenaSim Sim;
    int Light, Heavy;

    FScene() : Map(), Sim(&Map, 5, GetCanyonFitPool().Builds)
    {
        Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin");
        const auto& Builds = GetCanyonFitPool().Builds;
        Light = FindBuild(Builds, "LCT-1E 6xML Poker");
        Heavy = FindBuild(Builds, "AS7-S AC20 4xSRM6A 2xML");
    }

    // A fresh 1v1 with the viewer facing a direct, genuine contact 350 m ahead. `bScanned` completes the viewer's own TargetScan.
    FCanyonMech& Setup(int Enemy, bool bScanned)
    {
        const std::vector<int> Fits = {Heavy, Enemy};
        Sim.ResetMatch(1, true, &Fits);
        // These tests exercise the component choice itself; the precision gunner's cover fallback has its own tests (canyon_gunnery_tests).
        Sim.PrecisionGunnery = {false, false};
        auto& Self = Sim.GetMechsMutable()[0];
        auto& Target = Sim.GetMechsMutable()[1];
        Self.LegYaw = Self.TorsoYaw = 0.;
        // This walkable 350 m lane exposes both torsos and both legs at the chosen facing.
        Self.Position = {-80000., 55000., Map.FloorHeightCm(-80000., 55000.)};
        Target.Position = {-45000., 55000., Map.FloorHeightCm(-45000., 55000.)};
        Target.LegYaw = Target.TorsoYaw = 0.;
        for (auto R : {ERegion::Hull, ERegion::LeftTorso, ERegion::RightTorso, ERegion::LeftLeg, ERegion::RightLeg})
        {
            const auto Visible = Sim.TraceRange(Self.Eye(), Target.RegionCenter(R), 0);
            Check(Visible.Mech == 1 && Visible.Region == R, "the requested component is physically visible before the drill");
        }
        Self.EnemySeenDirect[1] = true;
        Self.SensorContact[1] = true;
        Self.DelayedEnemyPos[1] = Target.Position;
        Self.LastEnemySeenTime[1] = Sim.GetTime();
        Self.SelectedEnemyIdx = 1;
        Self.Scans[1] = {};
        if (bScanned) Self.Scans[1].Advance(10., 35000., true, RangeSensors::DirectRangeCm);
        return Self;
    }

    ERegion Aim(int AimChoice)
    {
        auto& Self = Sim.GetMechsMutable()[0];
        FTacticalAction Act{};
        Act.TargetChoice = 0;
        Act.AimChoice = AimChoice;
        Act.FireChoice = 1;
        Act.MoveForward = 0.f;
        return Sim.TranslateTacticalAction(Self, Act, FCanyonArenaSim::PhysicsDt).AimRegion;
    }
};

void TestLegs(FScene& S)
{
    for (const bool bLeftGone : {true, false})
    {
        S.Setup(S.Light, true);
        auto& Enemy = S.Sim.GetMechsMutable()[1];
        const ERegion Gone = bLeftGone ? ERegion::LeftLeg : ERegion::RightLeg;
        Wear(Enemy, Gone, 40, true);
        Check(Enemy.Damage.IsDisabled(Gone) && !Enemy.Damage.IsDisabled(bLeftGone ? ERegion::RightLeg : ERegion::LeftLeg),
              "setup: exactly one leg destroyed");
        Check(S.Aim(2) == (bLeftGone ? ERegion::RightLeg : ERegion::LeftLeg), "scanned light with one leg gone: aim the standing leg");
        // The same fit unscanned keeps the old prior, even when that leg is the destroyed one.
        S.Setup(S.Light, false);
        Wear(S.Sim.GetMechsMutable()[1], Gone, 40, true);
        Check(S.Aim(2) == ERegion::LeftLeg, "unscanned light keeps the left-leg prior");
    }
    // A destroyed leg is still visible on this chassis. An unscanned observer cannot use its internal structure as a sight cue.
    S.Setup(S.Light, false);
    Wear(S.Sim.GetMechsMutable()[1], ERegion::LeftLeg, 40, true);
    S.Sim.GetMechsMutable()[1].UpdateShedSections();
    Check(S.Aim(2) == ERegion::LeftLeg, "unscanned visible geometry cannot reveal zero leg structure");
    // Both gone: nothing to leg, the centre.
    S.Setup(S.Light, true);
    auto& Enemy = S.Sim.GetMechsMutable()[1];
    Wear(Enemy, ERegion::LeftLeg, 40, true);
    Wear(Enemy, ERegion::RightLeg, 40, true);
    Check(Enemy.Damage.IsDisabled(ERegion::LeftLeg) && Enemy.Damage.IsDisabled(ERegion::RightLeg), "setup: both legs destroyed");
    Check(S.Aim(2) == ERegion::Hull, "scanned light with both legs gone: aim the centre");
    // Both standing: the weaker leg, and the choice reverses with the damage.
    for (const bool bLeftWeaker : {true, false})
    {
        S.Setup(S.Light, true);
        Wear(S.Sim.GetMechsMutable()[1], bLeftWeaker ? ERegion::LeftLeg : ERegion::RightLeg, 2, false);
        Check(S.Aim(2) == (bLeftWeaker ? ERegion::LeftLeg : ERegion::RightLeg), "both legs standing: the weaker one is aimed");
    }
}

void TestTorsos(FScene& S)
{
    for (const bool bLeftGone : {true, false})
    {
        S.Setup(S.Heavy, true);
        auto& Enemy = S.Sim.GetMechsMutable()[1];
        const ERegion Gone = bLeftGone ? ERegion::LeftTorso : ERegion::RightTorso;
        Wear(Enemy, Gone, 60, true);
        Check(Enemy.Damage.IsDisabled(Gone) && !Enemy.Damage.IsDisabled(bLeftGone ? ERegion::RightTorso : ERegion::LeftTorso),
              "setup: exactly one side torso destroyed");
        Check(S.Aim(1) == (bLeftGone ? ERegion::RightTorso : ERegion::LeftTorso), "one side torso gone: aim the surviving one");
    }
    // Weak surviving side: the weaker live side torso, with reversal.
    for (const bool bRightWeaker : {true, false})
    {
        S.Setup(S.Heavy, true);
        Wear(S.Sim.GetMechsMutable()[1], bRightWeaker ? ERegion::RightTorso : ERegion::LeftTorso, 4, false);
        Check(S.Aim(1) == (bRightWeaker ? ERegion::RightTorso : ERegion::LeftTorso), "weak side torso is aimed, on either side");
    }
    // Both side torsos gone: centre. Unscanned: centre prior.
    S.Setup(S.Heavy, true);
    Wear(S.Sim.GetMechsMutable()[1], ERegion::LeftTorso, 60, true);
    Wear(S.Sim.GetMechsMutable()[1], ERegion::RightTorso, 60, true);
    Check(S.Aim(1) == ERegion::Hull, "both side torsos gone: aim the centre");
    S.Setup(S.Heavy, false);
    Wear(S.Sim.GetMechsMutable()[1], ERegion::RightTorso, 4, false);
    Check(S.Aim(1) == ERegion::Hull, "unscanned contact keeps the centre prior for a component request");
}

void TestExposedCentre(FScene& S)
{
    // A policy that asks for the centre gets the centre, scanned or not, however weak a side torso is: no hidden override.
    for (const bool bScanned : {true, false})
    {
        S.Setup(S.Heavy, bScanned);
        Wear(S.Sim.GetMechsMutable()[1], ERegion::LeftTorso, 60, true);
        Check(S.Aim(0) == ERegion::Hull, "an explicit centre request is honoured");
    }
}

void TestTeacher(FScene& S)
{
    auto TeacherAim = [&]() {
        const auto A = FCanyonHeuristicTeacher::Decide(S.Sim, 0, S.Sim.GetTime());
        return S.Aim(A.AimChoice);
    };
    auto Open = [](FCanyonMech& Enemy, ERegion R) {
        Enemy.Damage.ApplyWeaponImpact(R, Enemy.Damage.GetHealth(R).FrontArmor + 1.f, MechChassis::EArmorFacing::Front, 0.f);
    };
    S.Setup(S.Heavy, true);
    auto& Enemy = S.Sim.GetMechsMutable()[1];
    Open(Enemy, ERegion::RightTorso);
    Check(TeacherAim() == ERegion::RightTorso, "teacher exploits a newly opened side before heavy structural damage");
    Open(Enemy, ERegion::Hull);
    Check(TeacherAim() == ERegion::Hull, "teacher can finish an open centre even with another opened side");
    Wear(Enemy, ERegion::LeftTorso, 60, true);
    const auto& R = Enemy.Damage.GetHealth(ERegion::RightTorso);
    const auto& CT = Enemy.Damage.GetHealth(ERegion::Hull);
    const auto Finisher = R.Structure + R.FrontArmor < CT.Structure + CT.FrontArmor ? ERegion::RightTorso : ERegion::Hull;
    Check(TeacherAim() == Finisher, "teacher compares the last side torso and CT using visible remaining protection");
    S.Setup(S.Heavy, false);
    Open(S.Sim.GetMechsMutable()[1], ERegion::RightTorso);
    Check(TeacherAim() == ERegion::Hull, "an unscanned enemy's open side does not change the teacher's aim");
}
} // namespace

int main()
{
    FScene Scene;
    Check(Scene.Light >= 0 && Scene.Heavy >= 0, "roster builds found");
    TestLegs(Scene);
    TestTorsos(Scene);
    TestExposedCentre(Scene);
    TestTeacher(Scene);
    std::printf("canyon_component_tests: %d failures\n", Failures);
    return Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
