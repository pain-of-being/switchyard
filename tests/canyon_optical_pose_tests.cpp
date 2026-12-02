// Checks Elite optical tracking against pairs of otherwise identical cockpit histories.
//   1. Delayed component pose: live Enemy.RegionCenter(AimReg) must not leak inside Skill.ReactionTime.
//   2. Center aim preference: before a personally observed optical pose exists, prefer center (Hull) aim
//      with pose-independent vertical center offset rather than live component pose.
//   3. Initial radar pre-aim leak: radar-derived horizontal velocity must not leak into firing AimPoint /
//      DesiredYaw during the 0-95 ms window between RecordDirectSight(true) and the first optical sample.
//   4. Controls: legal unseen radar navigation stays intact, and visible pose/motion updates take effect
//      after Skill.ReactionTime.
#include "CanyonTacticalGym.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace CA = CanyonAI2017;
using MechChassis::ERegion;

namespace
{
int Failures = 0, Checks = 0;

void Check(bool bOk, const char* What)
{
    ++Checks;
    if (bOk)
    {
        std::printf("  PASS: %s\n", What);
        return;
    }
    ++Failures;
    std::printf("  FAIL: %s\n", What);
}

int FindBuild(const std::vector<CA::FCuratedBuild>& Roster, const char* Name)
{
    for (int I = 0; I < static_cast<int>(Roster.size()); ++I)
        if (std::strcmp(Roster[static_cast<std::size_t>(I)].Name, Name) == 0) return I;
    return -1;
}
} // namespace

int main(int argc, char** argv)
{
    const char* MapPath = argc > 1 ? argv[1] : "Content/CanyonAI/canyon_tactical_map.bin";
    const char* GeomPath = argc > 2 ? argv[2] : "Content/CanyonAI/canyon_geometry.bin";

    CA::FCanyonMap Map;
    if (!Map.LoadFromBinary(MapPath)) { std::fprintf(stderr, "Missing map %s\n", MapPath); return 2; }
    Map.Geometry = CA::FCanyonGeometryDB::Load(GeomPath);
    if (!Map.Geometry) { std::fprintf(stderr, "Missing geometry %s\n", GeomPath); return 2; }
    const auto Roster = CA::GetCurated2017Roster();
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    if (Atlas < 0) { std::fprintf(stderr, "Missing Atlas fit\n"); return 2; }

    // -------------------------------------------------------------------------
    // Case 1: Delayed component pose (invariance inside ReactionTime, update after)
    // -------------------------------------------------------------------------
    {
        auto EvalPose = [&](double TwistDeg, double EvalTime)
        {
            CA::FCanyonArenaSim Sim(&Map, 101, Roster);
            Sim.LiveTerrainSight = [](CA::FVec, CA::FVec) { return true; };
            Sim.bPrecisionGunnery = false;
            std::vector<int> Fits{Atlas, Atlas};
            Sim.ResetMatch(1, true, &Fits, MechBot::FSkill::Elite());
            auto& Ms = Sim.GetMechsMutable();
            auto& Self = Ms[0];
            auto& Enemy = Ms[1];
            Self.Position = {0., 0., 0.}; Self.LegYaw = 0.; Self.TorsoYaw = 0.; Self.AimNoiseDeg = {};
            Self.ResetDirectSight(); Self.LastEnemySeenTime.fill(-100.);
            Enemy.Position = {30000., 0., 0.}; Enemy.LegYaw = 180.; Enemy.TorsoYaw = 0.f;
            Self.SensorContact[1] = true;
            Self.Scans[1].ContactLevel = 4; Self.Scans[1].Fraction = 1.f;
            for (int S = 0; S <= 10; ++S)
            {
                const double T = 0.1 * S;
                Sim.SetLiveClock(T);
                Self.RecordDirectSight(1, true, T);
                Sim.SampleContact(Self, Enemy, T, 0.1);
            }
            // Enemy twists legs+torso at t=1.01 (inside 0.19 s Elite reaction window)
            Enemy.LegYaw = 180. + TwistDeg;
            Enemy.TorsoYaw = static_cast<float>(TwistDeg);
            if (EvalTime > 1.05)
            {
                // Keep sampling optically at 10 Hz through EvalTime so delayed pose catches up after ReactionTime
                for (double T = 1.1; T <= EvalTime + 1.e-6; T += 0.1)
                {
                    Sim.SetLiveClock(T);
                    Self.RecordDirectSight(1, true, T);
                    Sim.SampleContact(Self, Enemy, T, 0.1);
                }
            }
            Sim.SetLiveClock(EvalTime);
            CA::FTacticalAction Act; Act.AimChoice = 1; Act.FireChoice = 1;
            CA::FCanyonFireTrace Tr;
            const auto Cmd = Sim.TranslateTacticalAction(Self, Act, 1. / 30., &Tr);
            return std::make_tuple(Self.LastShotAimPoint.value_or(CA::FVec{}), Cmd.DesiredYaw, Cmd.AimRegion, Tr.OpticalSampleAge);
        };
        auto [P0, Y0, R0, Age0] = EvalPose(0., 1.01);
        auto [P1, Y1, R1, Age1] = EvalPose(85., 1.01);
        const double DeltaInside = CA::Length(P1 - P0);
        std::printf("[Case 1a: Delayed pose inside ReactionTime (t=1.01s, age=%.3fs)] delta=%.1f cm  yaw=%.3f->%.3f deg  reg=%d/%d\n",
                    Age0, DeltaInside, Y0, Y1, static_cast<int>(R0), static_cast<int>(R1));
        Check(DeltaInside < 0.1 && std::abs(Y1 - Y0) < 1.e-4,
              "live opponent torso/leg twist inside ReactionTime does not shift AimPoint or DesiredYaw");

        auto [PA0, YA0, RA0, _a] = EvalPose(0., 1.35);
        auto [PA1, YA1, RA1, _b] = EvalPose(85., 1.35);
        const double DeltaAfter = CA::Length(PA1 - PA0);
        std::printf("[Case 1b: Delayed pose after ReactionTime (t=1.35s)] delta=%.1f cm  yaw=%.3f->%.3f deg  reg=%d/%d\n",
                    DeltaAfter, YA0, YA1, static_cast<int>(RA0), static_cast<int>(RA1));
        Check(DeltaAfter > 100.0 && RA0 == ERegion::RightTorso && RA1 == ERegion::RightTorso,
              "observed opponent pose change updates component AimPoint cleanly after ReactionTime");
    }

    // -------------------------------------------------------------------------
    // Case 2: Center aim preferred until personally observed pose available
    // -------------------------------------------------------------------------
    {
        auto EvalPrePose = [&](double TwistDeg)
        {
            CA::FCanyonArenaSim Sim(&Map, 102, Roster);
            Sim.LiveTerrainSight = [](CA::FVec, CA::FVec) { return true; };
            Sim.bPrecisionGunnery = true;
            std::vector<int> Fits{Atlas, Atlas};
            Sim.ResetMatch(1, true, &Fits, MechBot::FSkill::Elite());
            auto& Ms = Sim.GetMechsMutable();
            auto& Self = Ms[0]; auto& Enemy = Ms[1];
            Self.Position = {0., 0., 0.}; Self.LegYaw = 0.; Self.TorsoYaw = 0.; Self.AimNoiseDeg = {};
            Self.ResetDirectSight(); Self.LastEnemySeenTime.fill(-100.);
            // Radar contact scanned, then fresh visual sight BEFORE first optical sample (OpticalHistory.Count == 0)
            Enemy.Position = {30000., 0., 0.}; Enemy.LegYaw = 180. + TwistDeg; Enemy.TorsoYaw = static_cast<float>(TwistDeg);
            Self.SensorContact[1] = true;
            Self.Scans[1].ContactLevel = 4; Self.Scans[1].Fraction = 1.f;
            Sim.SampleContact(Self, Enemy, 1.90, 0.1);
            Sim.SetLiveClock(1.93);
            Self.RecordDirectSight(1, true, 1.93);
            CA::FTacticalAction Act; Act.AimChoice = 1; Act.FireChoice = 1;
            CA::FCanyonFireTrace Tr;
            const auto Cmd = Sim.TranslateTacticalAction(Self, Act, 1. / 30., &Tr);
            return std::make_tuple(Self.LastShotAimPoint.value_or(CA::FVec{}), Cmd.DesiredYaw, Cmd.AimRegion, Self.OpticalHistory[1].Count);
        };
        auto [P0, Y0, R0, C0] = EvalPrePose(0.);
        auto [P1, Y1, R1, C1] = EvalPrePose(85.);
        const double Delta = CA::Length(P1 - P0);
        std::printf("[Case 2: Pre-optical-sample center aim preference (OpticalCount=%zu/%zu)] reg=%d/%d  delta=%.1f cm  yaw=%.3f->%.3f\n",
                    C0, C1, static_cast<int>(R0), static_cast<int>(R1), Delta, Y0, Y1);
        Check(R0 == ERegion::Hull && R1 == ERegion::Hull && Delta < 0.1 && std::abs(Y1 - Y0) < 1.e-4,
              "prefers center (Hull) aim with zero live-pose leakage until personally observed pose exists");
    }

    // -------------------------------------------------------------------------
    // Case 3: Initial radar pre-aim velocity leak in 0-95 ms gap
    // -------------------------------------------------------------------------
    {
        auto EvalRadarPreAim = [&](double DirSign)
        {
            CA::FCanyonArenaSim Sim(&Map, 103, Roster);
            Sim.LiveTerrainSight = [](CA::FVec, CA::FVec) { return true; };
            Sim.bPrecisionGunnery = false;
            std::vector<int> Fits{Atlas, Atlas};
            Sim.ResetMatch(1, true, &Fits, MechBot::FSkill::Elite());
            auto& Ms = Sim.GetMechsMutable();
            auto& Self = Ms[0]; auto& Enemy = Ms[1];
            Self.Position = {0., 0., 0.}; Self.LegYaw = 0.; Self.TorsoYaw = 0.; Self.AimNoiseDeg = {};
            Self.ResetDirectSight(); Self.LastEnemySeenTime.fill(-100.);
            Self.SensorContact[1] = true;
            // Radar-only pings moving +-1800 cm/s, arriving at identical (30000, 0, 0) at t=1.90
            Self.SampleEnemyTrack(1, {30000., -DirSign * 180., 0.}, 1.80, 0.10, true);
            Self.SampleEnemyTrack(1, {30000., 0., 0.}, 1.90, 0.10, true);
            Enemy.Position = {30000., 0., 0.}; Enemy.LegYaw = 180.; Enemy.TorsoYaw = 0.f;
            Sim.SetLiveClock(1.93);
            Self.RecordDirectSight(1, true, 1.93);
            CA::FTacticalAction Act; Act.AimChoice = 0; Act.FireChoice = 1;
            CA::FCanyonFireTrace Tr;
            const auto Cmd = Sim.TranslateTacticalAction(Self, Act, 1. / 30., &Tr);
            return std::make_tuple(Self.LastShotAimPoint.value_or(CA::FVec{}), Cmd.DesiredYaw,
                                   Self.DelayedEnemyVel[1].Y, std::string(Tr.Gate), Cmd.Trigger | Cmd.TappedGroups);
        };
        auto [PA, YA, VA, GA, FA] = EvalRadarPreAim(+1.0);
        auto [PB, YB, VB, GB, FB] = EvalRadarPreAim(-1.0);
        const double DeltaY = std::abs(PA.Y - PB.Y);
        std::printf("[Case 3: Initial radar pre-aim leak (t=1.93s)] DelayedVel.Y=%+.1f/%+.1f  AimPoint.Y=%+.1f/%+.1f (diff=%.1f cm)  Yaw=%+.3f/%+.3f  Gate=%s\n",
                    VA, VB, PA.Y, PB.Y, DeltaY, YA, YB, GA.c_str());
        Check(DeltaY < 0.1 && std::abs(YA - YB) < 1.e-4 && std::abs(VA) < 1.e-6 && std::abs(VB) < 1.e-6 &&
              GA == "visual_reaction" && FA == 0 && FB == 0,
              "radar-only horizontal velocity does not leak into initial pre-aim reticle before 1st optical sample");
    }

    // -------------------------------------------------------------------------
    // Case 4: Control - unseen radar marker still drives legal navigation without firing
    // -------------------------------------------------------------------------
    {
        auto EvalNav = [&](double HiddenZ, double HiddenYaw)
        {
            CA::FCanyonArenaSim Sim(&Map, 104, Roster);
            Sim.LiveTerrainSight = [](CA::FVec, CA::FVec) { return true; };
            std::vector<int> Fits{Atlas, Atlas};
            Sim.ResetMatch(1, true, &Fits, MechBot::FSkill::Elite());
            auto& Ms = Sim.GetMechsMutable();
            auto& Self = Ms[0]; auto& Enemy = Ms[1];
            Self.Position = {0., 0., 0.}; Self.LegYaw = 0.; Self.TorsoYaw = 0.; Self.AimNoiseDeg = {};
            Self.ResetDirectSight(); Self.LastEnemySeenTime.fill(-100.);
            Enemy.Position = {30000., 5000., HiddenZ}; Enemy.LegYaw = HiddenYaw; Enemy.TorsoYaw = 70.f;
            Self.SensorContact[1] = true;
            Sim.SampleContact(Self, Enemy, 2.0, 0.1);
            Sim.SetLiveClock(2.05);
            CA::FTacticalAction Act; Act.FireChoice = 1;
            CA::FCanyonFireTrace Tr;
            const auto Cmd = Sim.TranslateTacticalAction(Self, Act, 1. / 30., &Tr);
            return std::make_tuple(Tr.Target, Cmd.DesiredYaw, Cmd.DesiredPitch,
                                   Cmd.Trigger | Cmd.TappedGroups | static_cast<unsigned>(Cmd.ChargedReleaseMounts));
        };
        auto [T0, Y0, P0, F0] = EvalNav(0., 0.);
        auto [T1, Y1, P1, F1] = EvalNav(2500., 140.);
        Check(T0 == -1 && T1 == -1 && F0 == 0 && F1 == 0 && std::abs(Y0 - Y1) < 1.e-5 && std::abs(P0 - P1) < 1.e-5,
              "unseen radar marker remains legal navigation cue only with zero firing solution or hidden Z/pose leak");
    }

    std::printf("SUMMARY: %d checks, %d failed\n", Checks, Failures);
    return Failures ? 1 : 0;
}
