// Public survivor totals, separated approaches and the difference between an isolated and covered Nova crossing.
#include "CanyonTeacherV2.h"
#include <cstdio>

using namespace CanyonAI2017;

int main()
{
    FCanyonMap Map;
    if (!Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin")) return 2;
    Map.Geometry = FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    if (!Map.Geometry) return 2;
    const auto& Fit = Armory::BNVAPRIMEStock;
    FCuratedBuild Nova{"Stock Nova", "Approach drill", "Stock", EWeightClass::Medium, ETacticalRole::MediumSkirmisher,
                        Fit, BuildTacticalGroups(Fit)};
    std::vector<FCuratedBuild> Roster{Nova};
    FCanyonArenaSim Sim(&Map, 2405, Roster);
    Sim.ResetMatch(2, true);
    auto& M = Sim.GetMechsMutable();
    auto& Pilot = M[0];
    auto& Wing = M[1];
    const FVec Goal = Pilot.Position + FVec{60000., 0., 0.};
    Wing.Position = Pilot.Position - FVec{18000., 0., 0.};
    Sim.RememberFriendlySpawns(); // the drill replaces the randomly sampled drop with a separated formation
    Pilot.LastEnemySeenTime[2] = Sim.GetTime();
    int Rally = -1;
    const double Alone = Sim.TeamApproachLimit(Pilot, 2, Goal, &Rally);
    if (Rally != Wing.Index) return 1;
    Wing.EnemySeenDirect.fill(false);
    Wing.EnemySeenDirect[2] = true;
    M[2].Position = Pilot.Position + FVec{8000., 0., 0.};
    Wing.DelayedEnemyPos[2] = M[2].Position;
    Wing.LegYaw = Wing.TorsoYaw = Wing.Pitch = 0.;
    Sim.BroadcastCallouts(uint32_t{1} << 1);
    const double Covered = Sim.TeamApproachLimit(Pilot, 2, Goal, &Rally);
    if (Rally != -1) return 1;
    Wing.EnemySeenDirect[2] = false;
    Wing.Position = Pilot.Position - FVec{7000., 0., 0.};
    Sim.SetLiveClock(1.2); // the old support report has expired
    const double PreviousYaw = Pilot.LegYaw;
    Pilot.LegYaw = YawOf(Wing.Position - Pilot.Position);
    Pilot.TorsoYaw = 0.;
    const double Together = Sim.TeamApproachLimit(Pilot, 2, Goal);
    Pilot.LegYaw = PreviousYaw;
    std::printf("Stock Nova forward limits: isolated %.2f, covered %.2f, grouped %.2f\n", Alone, Covered, Together);
    if (Alone < 0.2 || Alone > 0.25 || Covered != 1. || Together != 1.) return 1;

    // With a public lead, crossing toward a radio track is justified while an ally covers it.
    M[3].Damage.ApplyWeaponImpact(ERegion::Hull, 5000.f, MechChassis::EArmorFacing::Front, 0.f);
    if (M[3].Alive()) return 1;
    Sim.Doctrine[0].bTeamTempo = true;
    Pilot.EnemySpottedByAlly[2] = true;
    Pilot.LastEnemySeenTime[2] = 0.;
    Pilot.DelayedEnemyPos[2] = Wing.DelayedEnemyPos[2];
    Wing.EnemySeenDirect[2] = true;
    Sim.BroadcastCallouts(uint32_t{1} << 1); // renew the support report used by the next 2v1 scenario
    FCanyonTeacherV2::EReason Reason;
    const auto Press = FCanyonTeacherV2::Decide(Sim, 0, 0., &Reason);
    if (Reason != FCanyonTeacherV2::EReason::Commit || Press.MoveForward < 0.75f) return 1;
    // In a 1v1, a recent personal track works even after direct sight is lost.
    Wing.Damage = M[3].Damage;
    Pilot.EnemySpottedByAlly[2] = false;
    const auto Duel = FCanyonTeacherV2::Decide(Sim, 0, 0., &Reason);
    std::printf("Covered 2v1 advance %.2f; blind 1v1 advance %.2f, jet %.1f\n",
                Press.MoveForward, Duel.MoveForward, Duel.JumpJet);
    if (Reason != FCanyonTeacherV2::EReason::Commit || Duel.MoveForward < 0.75f || Duel.JumpJet >= 0.) return 1;
    Pilot.Arsenal.Heat = 0.9 * Pilot.HeatSinks().Capacity;
    const auto Hot = FCanyonTeacherV2::Decide(Sim, 0, 0., &Reason);
    return Hot.FireChoice == 0 && Reason == FCanyonTeacherV2::EReason::Cool ? 0 : 1;
}
