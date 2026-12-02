// Large-team Canyon gym: capacity, spawns, balanced drops, genuine focus votes, squad picture, regroup and rewards for 1..12 a side.
//
//   g++ -std=c++20 -O2 -ISource/MechPrototype tests/canyon_large_team_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_large_team_tests
//   /tmp/canyon_large_team_tests        (from the project root: the map path is relative)
//
// A few checks reach private members (published selections, damage application) through `#define private public`; every standard header
// the gym pulls in is included first so only the gym's own classes are affected.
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

// ---------------------------------------------------------------------------------------------------------------------------------
void TestCapacityAndSpawns(FWorld& W)
{
    Check(kMaxTeamSize == 12 && kMaxMechs == 24 && kLegacyObsDim == 92 && kV2ObsDim == 93 && kObsDim == 99, "constants");
    for (int Size = 1; Size <= 12; ++Size)
        for (const bool bClose : {true, false})
            for (uint64_t Seed = 1; Seed <= 4; ++Seed)
            {
                FCanyonArenaSim Sim(&W.Map, Seed * 31 + static_cast<uint64_t>(Size));
                Sim.ResetMatch(Size, bClose);
                const auto& Mechs = Sim.GetMechs();
                bool bOk = static_cast<int>(Mechs.size()) == 2 * Size && Sim.GetTeamSize() == Size;
                for (const auto& A : Mechs)
                {
                    bOk = bOk && A.Team == (A.Index < Size ? 0 : 1) && W.Map.IsWalkable(A.Position.X, A.Position.Y);
                    if (Size > 4)
                        for (const auto& B : Mechs)
                            if (B.Index > A.Index) bOk = bOk && std::hypot(A.Position.X - B.Position.X, A.Position.Y - B.Position.Y) >= 1400.;
                }
                char Msg[120];
                std::snprintf(Msg, sizeof(Msg), "%dv%d %s seed %llu: sized, walkable and unique/separated", Size, Size, bClose ? "close" : "retail",
                              static_cast<unsigned long long>(Seed));
                Check(bOk, Msg);
            }
    // The balanced mix: 2 per weight class a side at 8v8, 3 at 12v12, over many seeds; an explicit lineup is left alone.
    for (const int Size : {8, 12})
        for (uint64_t Seed = 1; Seed <= 25; ++Seed)
        {
            FCanyonArenaSim Sim(&W.Map, 900 + Seed);
            Sim.ResetMatch(Size, Seed % 2 == 0);
            std::array<int, 8> Count{};
            for (const auto& M : Sim.GetMechs())
                ++Count[static_cast<std::size_t>((M.Team * 4) + static_cast<int>(M.Build.WeightClass))];
            bool bOk = true;
            for (int C : Count) bOk = bOk && C == Size / 4;
            Check(bOk, Size == 8 ? "8v8 draws 2/2/2/2 a side" : "12v12 draws 3/3/3/3 a side");
        }
    FCanyonArenaSim Sim(&W.Map, 3);
    const std::vector<int> Same(24, 0);
    Sim.ResetMatch(12, true, &Same);
    bool bAll = true;
    for (const auto& M : Sim.GetMechs()) bAll = bAll && std::strcmp(M.Build.Name, Sim.GetRoster()[0].Name) == 0;
    Check(bAll, "an explicit lineup is honoured at 12v12");
}

void TestSkirmishSpawns(FWorld& W)
{
    for (const int Size : {8, 12})
        for (uint64_t Seed = 0; Seed < 3; ++Seed)
        {
            FCanyonArenaSim Sim(&W.Map, Seed);
            const bool Started = Sim.ResetSkirmishMatch(Size, Seed);
            Check(Started, "a Skirmish fixture has all of its recorded landing positions");
            if (!Started) continue;
            std::set<std::pair<double, double>> Positions;
            for (const auto& M : Sim.GetMechs())
            {
                const int Seat = M.Index % Size;
                const int Lance = (Seat / 4 + (Size == 8 ? Seed : 0)) % 3;
                const auto Marker = std::find_if(W.Map.Spawns.begin(), W.Map.Spawns.end(), [&](const FCanyonSpawnPoint& P)
                {
                    return P.Mode == 0 && P.Team == M.Team && P.Lance == Lance && P.Slot == Seat % 4;
                });
                Check(Marker != W.Map.Spawns.end() && M.Position.X == Marker->Location.X &&
                      M.Position.Y == Marker->Location.Y && M.LegYaw == Marker->Yaw &&
                      M.Position.Z == W.Map.FloorHeightCm(M.Position.X, M.Position.Y),
                      "Skirmish preserves each surveyed position and heading with its feet on the grid");
                Positions.emplace(M.Position.X, M.Position.Y);
            }
            Check(static_cast<int>(Positions.size()) == Size * 2, "each Skirmish seat has its own marker");
        }
    const FCanyonMap Fallback;
    FCanyonArenaSim WithoutSurvey(&Fallback, 0);
    Check(!WithoutSurvey.ResetSkirmishMatch(12, 0), "Skirmish reports missing survey data");
}

// ---------------------------------------------------------------------------------------------------------------------------------
// Reward scale and the last pilot: the shared trade equals 0.018 * (2/TeamSize) * (damage dealt - 0.85 * damage taken) for every member.
void TestRewardsAndLastPilot(FWorld& W)
{
    FCanyonArenaSim Sim(&W.Map, 77);
    Sim.ResetMatch(12, true);
    std::vector<FTacticalAction> Acts(24);
    int Checked = 0;
    float LastMax = 0.f;
    bool bShared = true, bFormula = true;
    for (int Step = 0; Step < 220 && !Sim.IsDone(); ++Step)
    {
        std::array<double, 2> Dealt0{}, Taken0{};
        for (const auto& M : Sim.GetMechs())
        {
            Dealt0[static_cast<std::size_t>(M.Team)] += M.EnemyDamageDealt;
            Taken0[static_cast<std::size_t>(M.Team)] += M.DamageTakenHull + 0.55 * M.DamageTakenShield;
        }
        for (int I = 0; I < 24; ++I)
            if (Sim.GetMechs()[static_cast<std::size_t>(I)].Alive()) Acts[static_cast<std::size_t>(I)] = FCanyonHeuristicTeacher::Decide(Sim, I, Sim.GetTime());
        const auto Rew = Sim.Step(Acts);
        std::array<double, 2> Dealt1{}, Taken1{};
        for (const auto& M : Sim.GetMechs())
        {
            Dealt1[static_cast<std::size_t>(M.Team)] += M.EnemyDamageDealt;
            Taken1[static_cast<std::size_t>(M.Team)] += M.DamageTakenHull + 0.55 * M.DamageTakenShield;
        }
        if (Sim.IsDone()) break;
        for (int Team = 0; Team < 2; ++Team)
        {
            const double Expect = 0.018 * (2.0 / 12.0) * ((Dealt1[static_cast<std::size_t>(Team)] - Dealt0[static_cast<std::size_t>(Team)]) -
                                                         0.85 * (Taken1[static_cast<std::size_t>(Team)] - Taken0[static_cast<std::size_t>(Team)]));
            for (int I = Team * 12; I < Team * 12 + 12; ++I)
            {
                bFormula = bFormula && std::abs(Rew.TeamShared[static_cast<std::size_t>(I)] - static_cast<float>(Expect)) < 1.e-4f;
                bShared = bShared && Rew.TeamShared[static_cast<std::size_t>(I)] == Rew.TeamShared[static_cast<std::size_t>(Team * 12)];
            }
        }
        LastMax = std::max(LastMax, std::abs(Rew.Total[23]));
        ++Checked;
    }
    Check(Checked > 50, "large match ran for rewards");
    Check(bShared, "every member of a 12-pilot team gets the same shared trade");
    Check(bFormula, "shared trade is scaled by 2 / TeamSize at 12v12");
    Check(LastMax > 0.f, "the 24th pilot receives non-zero rewards");
}

void TestLastPilotSharingAndDamage(FWorld& W)
{
    FCanyonArenaSim Sim(&W.Map, 5);
    Sim.ResetMatch(12, true);
    auto& Mechs = Sim.GetMechsMutable();
    // Team 1's pilot 23 (the last) and pilot 14 both hold the victim, pilot 12 shoots it. Pilot 13 watches another enemy.
    const int Victim = 3, Other = 7, Shooter = 12;
    for (int I = 12; I < 24; ++I) { Mechs[static_cast<std::size_t>(I)].SharedSelection = -1; Mechs[static_cast<std::size_t>(I)].SensorContact.fill(false); }
    Mechs[23].SharedSelection = Victim;
    Mechs[23].SensorContact[Victim] = true;
    Mechs[14].SharedSelection = Victim;
    Mechs[14].SensorContact[Victim] = true;
    Mechs[13].SharedSelection = Other;
    Mechs[13].SensorContact[Other] = true;
    const double Before = Mechs[static_cast<std::size_t>(Shooter)].FocusFireDamageDealt;
    Sim.ApplyDamageToMech(Mechs[static_cast<std::size_t>(Shooter)], Mechs[Victim], ERegion::Hull, FVec{-1., 0., 0.}, 10., 0.);
    const double Gain = Mechs[static_cast<std::size_t>(Shooter)].FocusFireDamageDealt - Before;
    const double Dealt = Mechs[static_cast<std::size_t>(Shooter)].EnemyDamageDealt;
    Check(Gain > 0. && std::abs(Gain - Dealt) < 1.e-9, "focus credit is paid once for the damage event with two wingmen sharing the target");
    Check(Mechs[23].SpotAssistDamage > 0. && Mechs[14].SpotAssistDamage > 0. && Mechs[13].SpotAssistDamage == 0., "spot credit goes to each genuine originating observer, including the last pilot");
    // Radio off: nothing is shared, so nothing is credited.
    Sim.TeamComms[1] = ECanyonComms::Off;
    const double OffBefore = Mechs[static_cast<std::size_t>(Shooter)].FocusFireDamageDealt;
    Sim.ApplyDamageToMech(Mechs[static_cast<std::size_t>(Shooter)], Mechs[Victim], ERegion::Hull, FVec{-1., 0., 0.}, 10., 0.);
    Check(Mechs[static_cast<std::size_t>(Shooter)].FocusFireDamageDealt == OffBefore, "no focus credit while the team's radio is off");
    Sim.TeamComms[1] = ECanyonComms::Callouts;

    // A real step: the last pilot's published selection reaches the first of its team as a spot.
    Sim.ResetMatch(12, true);
    auto& M2 = Sim.GetMechsMutable();
    M2[23].SelectedEnemyIdx = Victim;
    Sim.UpdateSensorsAndPerception(0.1);   // no geometry guarantees a return here, so only the consistency of the rule is asserted
    const int Published = M2[23].SharedSelection;
    Check(Published == -1 || (M2[23].SensorContact[static_cast<std::size_t>(Published)] && M2[12].EnemySpottedByAlly[static_cast<std::size_t>(Published)]),
          "a published selection is always a genuine return and always reaches its teammates");
}

// ---------------------------------------------------------------------------------------------------------------------------------
void TestFocusVotesAndSlots(FWorld& W)
{
    FCanyonArenaSim Sim(&W.Map, 9);
    Sim.ResetMatch(12, true);
    auto& M = Sim.GetMechsMutable();
    const int Viewer = 5;
    auto Know = [&](int Enemy, double X)
    {
        M[Viewer].EnemySeenDirect[static_cast<std::size_t>(Enemy)] = true;
        M[Viewer].LastEnemySeenTime[static_cast<std::size_t>(Enemy)] = Sim.GetTime();
        M[Viewer].DelayedEnemyPos[static_cast<std::size_t>(Enemy)] = M[Viewer].Position + FVec{X, 0., 0.};
    };
    auto Reset = [&]()
    {
        for (auto& Mech : M) { Mech.SharedSelection = -1; }
        M[Viewer].EnemySeenDirect.fill(false);
        M[Viewer].EnemySpottedByAlly.fill(false);
        M[Viewer].LastEnemySeenTime.fill(-100.);
    };
    // Lowest-roster ally (0) votes for 12; two nearer wingmen vote for 20: the majority wins, not the first ally.
    Reset(); Know(12, 30000.); Know(20, 60000.);
    M[0].SharedSelection = 12; M[3].SharedSelection = 20; M[4].SharedSelection = 20;
    Check(Sim.AlliedFocusTarget(M[Viewer]) == 20, "focus follows the majority of genuine votes, not the lowest roster index");
    // A one-one tie goes to the enemy nearest this pilot, whichever ally voted for it.
    Reset(); Know(12, 30000.); Know(20, 60000.);
    M[0].SharedSelection = 12; M[3].SharedSelection = 20;
    Check(Sim.AlliedFocusTarget(M[Viewer]) == 12, "a tied vote goes to the enemy nearest the pilot");
    Reset(); Know(12, 60000.); Know(20, 30000.);
    M[0].SharedSelection = 12; M[3].SharedSelection = 20;
    Check(Sim.AlliedFocusTarget(M[Viewer]) == 20, "the nearest-enemy tie-break reverses with the geometry");
    // A vote for an enemy this pilot knows nothing about cannot be acted on.
    Reset(); Know(12, 30000.);
    M[0].SharedSelection = 12; M[3].SharedSelection = 20; M[4].SharedSelection = 20;
    Check(Sim.AlliedFocusTarget(M[Viewer]) == 12, "votes for an enemy the pilot does not know are ignored");
    Sim.TeamComms[0] = ECanyonComms::Off;
    Check(Sim.AlliedFocusTarget(M[Viewer]) == -1, "no focus while the radio is off");
    Sim.TeamComms[0] = ECanyonComms::Callouts;

    // Check-ins from off-card allies provide their last reported grid coordinates.
    Reset();
    M[Viewer].Position = Sim.GroundMarker({});
    Sim.LiveFriendlyHudMarker = [](int, int) { return false; };
    for (int I = 0; I < 12; ++I) M[static_cast<std::size_t>(I)].Position = M[Viewer].Position + FVec{200000., 0., 0.} * (I == Viewer ? 0. : 1.);
    M[0].Position = M[Viewer].Position + FVec{70000., 0., 0.};   // lowest roster index but far
    M[9].Position = M[Viewer].Position + FVec{10000., 0., 0.};
    M[10].Position = M[Viewer].Position + FVec{20000., 0., 0.};
    M[11].Position = M[Viewer].Position + FVec{30000., 0., 0.};
    Sim.SetLiveClock(Sim.FriendlyMemorySec + 1.);
    Sim.BroadcastCallouts(~uint32_t{0}, uint32_t{1} << Viewer);
    std::array<float, kObsDim> Obs{};
    Sim.Observe(Viewer, Obs.data());
    const int Ally0 = 46;   // first ally slot of the block
    Check(Obs[Ally0] == 1.f && std::abs(Obs[Ally0 + 1] - 10000.f / 80000.f) < 1.e-4f && std::abs(Obs[Ally0 + 7 + 1] - 20000.f / 80000.f) < 1.e-4f &&
              std::abs(Obs[Ally0 + 14 + 1] - 30000.f / 80000.f) < 1.e-4f,
          "the three observation slots hold the nearest living allies in order");
    M[9].Damage.ApplyWeaponImpact(ERegion::Hull, 5000.f, MechChassis::EArmorFacing::Undirected, 0.f);
    M[10].Damage.ApplyWeaponImpact(ERegion::Hull, 5000.f, MechChassis::EArmorFacing::Undirected, 0.f);
    Sim.Observe(Viewer, Obs.data());
    Check(std::abs(Obs[Ally0 + 1] - 10000.f / 80000.f) < 1.e-4f,
          "losing an off-card ally leaves its last received position until it expires");
    Sim.SetLiveClock(Sim.GetTime() + Sim.FriendlyMemorySec + 1.);
    Sim.BroadcastCallouts(~uint32_t{0}, uint32_t{1} << Viewer);
    Sim.Observe(Viewer, Obs.data());
    Check(Obs[Ally0 + 1] > 0.f && std::abs(Obs[Ally0 + 1] - 30000.f / 80000.f) < 1.e-4f, "dead allies leave the slots to the next nearest");
}

// ---------------------------------------------------------------------------------------------------------------------------------
struct FPair { FCanyonArenaSim& Sim; };

void PlaceDuel(FCanyonArenaSim& Sim, int Viewer, const std::vector<int>& Allies, const std::vector<int>& Enemies, double EnemyX)
{
    auto& M = Sim.GetMechsMutable();
    for (auto& Mech : M)
    {
        Mech.SelectedEnemyIdx = -1;
        Mech.EnemySeenDirect.fill(false);
        Mech.EnemySpottedByAlly.fill(false);
        Mech.SensorContact.fill(false);
        Mech.LastEnemySeenTime.fill(-100.);
        Mech.LockedEnemyIdx = -1;
        Mech.MissileLockFraction = 0.;
    }
    const FVec Origin = M[static_cast<std::size_t>(Viewer)].Position;
    M[static_cast<std::size_t>(Viewer)].LegYaw = M[static_cast<std::size_t>(Viewer)].TorsoYaw = 0.;
    for (std::size_t I = 0; I < Enemies.size(); ++I)
    {
        auto& E = M[static_cast<std::size_t>(Enemies[I])];
        E.Position = Origin + FVec{EnemyX, 1500. * static_cast<double>(I), 0.};
        auto& V = M[static_cast<std::size_t>(Viewer)];
        V.EnemySeenDirect[static_cast<std::size_t>(Enemies[I])] = true;
        V.SensorContact[static_cast<std::size_t>(Enemies[I])] = true;
        V.DelayedEnemyPos[static_cast<std::size_t>(Enemies[I])] = E.Position;
        V.LastEnemySeenTime[static_cast<std::size_t>(Enemies[I])] = Sim.GetTime();
    }
    (void)Allies;
}

void TestAmmunitionAndNoLeak(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Jagermech = FindBuild(Roster, "JM6-DD 3xUAC5"), Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML");
    Check(Jagermech >= 0 && Atlas >= 0, "roster builds found");
    FCanyonArenaSim Sim(&W.Map, 21);
    const std::vector<int> Fits = {Atlas, Jagermech, Atlas, Atlas};
    Sim.ResetMatch(2, true, &Fits);
    Sim.SetLiveClock(Sim.FriendlyMemorySec + 1.);
    auto& M = Sim.GetMechsMutable();
    PlaceDuel(Sim, 0, {1}, {2}, 30000.);
    M[1].Position = M[0].Position + FVec{0., -20000., 0.};
    M[1].EnemySeenDirect[2] = true;
    M[1].DelayedEnemyPos[2] = M[2].Position;
    M[1].LastEnemySeenTime[2] = Sim.GetTime();
    Check(Sim.IsCoveringAlly(M[1], 2), "a loaded Jagermech that sees the target covers it");
    Sim.TeamComms[0] = ECanyonComms::ROnly;
    M[1].SharedSelection = 2;
    Check(Sim.AlliedFocusTarget(M[0]) == 2 && !Sim.SquadPicture(M[0], 2).CoveringAllies,
          "a published R designation names the target without reporting support");
    Sim.TeamComms[0] = ECanyonComms::Callouts;
    Check(!Sim.SquadPicture(M[0], 2).CoveringAllies, "a private sight has not yet been reported as cover");
    M[1].LegYaw = YawOf(M[2].Position - M[1].Position);
    M[1].TorsoYaw = M[1].Pitch = 0.;
    Sim.BroadcastCallouts(uint32_t{1} << 1);
    auto Pic = Sim.SquadPicture(M[0], 2);
    Check(Pic.CoveringAllies == 1 && Pic.NearbyAllies == 1 && Pic.Anchor == 1 && Pic.LocalThreats == 1, "picture counts the loaded Jagermech");
    M[1].Arsenal.UltraAC5Rounds = {};      // its only guns are autocannons: now empty
    Check(!Sim.HasLoadedWeapon(M[1], -1.) && !Sim.IsCoveringAlly(M[1], 2), "an out-of-ammo Jagermech no longer covers");
    const auto BeforeCall = Sim.SquadPicture(M[0], 2);
    Check(BeforeCall.CoveringAllies == Pic.CoveringAllies && BeforeCall.NearbyAllies == Pic.NearbyAllies && BeforeCall.Anchor == Pic.Anchor,
          "unreported empty magazines cannot change another pilot's squad picture");
    Sim.SetLiveClock(Sim.GetTime() + Sim.CalloutIntervalSec);
    Sim.BroadcastCallouts(uint32_t{1} << 1);
    Pic = Sim.SquadPicture(M[0], 2);
    Check(Pic.CoveringAllies == 0 && Pic.NearbyAllies == 1 && Pic.Anchor == 1, "a fresh report withdraws firing support while the nearby wingmate remains visible");
    // Radio off: no ally sensor or magazine information is used. The empty Jagermech still stands where everyone can see it.
    Sim.TeamComms[0] = ECanyonComms::Off;
    M[0].TorsoYaw = M[0].Pitch = 0.;
    M[0].LegYaw = 90.;
    Check(Sim.SquadPicture(M[0], 2).Anchor == -1, "silent wingmate behind the pilot cannot steer a regroup");
    M[0].LegYaw = -90.;
    Pic = Sim.SquadPicture(M[0], 2);
    Check(Pic.CoveringAllies == 0 && Pic.Anchor == 1, "with the radio off the picture neither sees an ally's sensors nor its ammunition");
    std::array<float, kObsDim> Obs{};
    Sim.Observe(0, Obs.data());
    Check(Obs[93] == 0.f, "no covering-ally input while the radio is off");
    Sim.TeamComms[0] = ECanyonComms::Callouts;
    M[1].Arsenal.Rearm();
    // A radio-only report makes no cover: the ally must personally see it.
    M[1].EnemySeenDirect[2] = false;
    Check(!Sim.IsCoveringAlly(M[1], 2), "an ally that does not personally see the target does not cover it");
}

void TestBlindSearch(FWorld& W)
{
    for (bool V2 : {false, true})
    {
        FCanyonArenaSim Sim(&W.Map, 91);
        Sim.ResetMatch(1, false);
        Sim.TacticsV2 = {V2,V2};
        auto& M = Sim.GetMechsMutable()[0];
        auto& Enemy = Sim.GetMechsMutable()[1];
        M.Position = W.Map.FindNearestWalkable(-14562.,44242.);
        Enemy.Position = {33000.,-43000.,900.};
        M.EnemySeenDirect.fill(false);
        M.EnemySpottedByAlly.fill(false);
        M.LastEnemySeenTime.fill(-100.);
        FTacticalAction Idle{};
        Idle.MoveForward = Idle.MoveStrafe = 0.;
        Idle.FireChoice = 1;
        Sim.SetLiveClock(1.);
        auto Parked = Sim.TranslateTacticalAction(M, Idle, 0.1);
        Check(Parked.Drive == 0., "nearby canyon walls cannot create throttle from a stationary command");
        Sim.SetLiveClock(15.);
        Sim.TranslateTacticalAction(M, Idle, 0.1);
        Check(!M.bSearching, "a new loss of contact does not immediately give the pilot a new route");

        Sim.SetLiveClock(18.);
        std::array<float,kObsDim> Before{}, After{};
        Sim.Observe(0,Before.data());
        const auto Cmd = Sim.TranslateTacticalAction(M, Idle, 0.1);
        Sim.Observe(0,After.data());
        Check(M.bSearching && M.bAreaSearch && Cmd.Drive > 0., "an idle pilot sweeps a public map waypoint when blind");
        const FVec Goal = M.SearchGoal;
        Check(Before == After && M.SelectedEnemyIdx < 0 && M.LockedEnemyIdx < 0 && M.IntentVictim < 0 &&
              Cmd.Trigger == 0 && Cmd.TappedGroups == 0 && Cmd.ChargedReleaseMounts == 0,
              "a waypoint cannot generate an observation, target, lock or shot");

        Enemy.Position = {91000., 32000.,0.};
        Sim.SetLiveClock(32.);
        Sim.TranslateTacticalAction(M, Idle, 0.1);
        Check(Length2D(M.SearchGoal - Goal) < 1., "replanning a public search ignores changes to an unknown enemy's position");

        M.EnemySpottedByAlly[1] = true;
        M.LastEnemySeenTime[1] = Sim.GetTime();
        M.DelayedEnemyPos[1] = W.Map.FindNearestWalkable(5000.,-40000.);
        Idle.MoveForward = -0.8f;
        auto Approach = Sim.TranslateTacticalAction(M,Idle,0.1);
        Check(M.bSearching && !M.bAreaSearch && Approach.Drive > 0. && M.SelectedEnemyIdx == -1,
              "a real wingman report can redirect the approach while leaving the firing selection clear");
        Idle.FireChoice = 4;
        Sim.TranslateTacticalAction(M,Idle,0.1);
        Check(!M.bSearching, "an explicit escape from a known threat takes precedence over searching");
        Idle.FireChoice = 1;
        M.EnemySeenDirect[1] = true;
        Sim.TranslateTacticalAction(M,Idle,0.1);
        Check(!M.bSearching, "seeing an enemy immediately gives movement back to the pilot");
        Sim.ResetMatch(1,false);
        Check(!Sim.GetMechs()[0].bSearching && Sim.GetMechs()[0].NavigationContact == -1,
              "the next match starts without old search information");
        Sim.TeamComms[0] = ECanyonComms::Off;
        auto& Silent = Sim.GetMechsMutable()[0];
        Sim.TranslateTacticalAction(Silent,Idle,0.1);
        Sim.SetLiveClock(30.);
        Sim.TranslateTacticalAction(Silent,Idle,0.1);
        Check(!Silent.bSearching || (Silent.bAreaSearch && Silent.NavigationContact == -1),
              "a radio-off pilot falls back to public waypoints when it has no known enemies");
    }
}

void TestJetlessRidgeApproach(FWorld& W)
{
    const FVec Start{-16000., 52330.13, W.Map.FloorHeightCm(-16000., 52330.13)};
    const FVec Ridge{-28557.37, 59580.13, W.Map.FloorHeightCm(-28557.37, 59580.13)};
    Check(Ridge.Z - Start.Z > 1000. && W.Map.IsWalkLineClear(Start, Ridge, 120.) &&
          !W.Map.IsWalkLineClear(Start, Ridge, 120., true),
          "the surveyed ridge has a clear plan-view approach with a steep climb");

    FCanyonArenaSim Sim(&W.Map, 75);
    const int Atlas = FindBuild(Sim.GetRoster(), "AS7-S AC20 4xSRM6A 2xML");
    const std::vector<int> Fits(2, Atlas);
    Sim.ResetMatch(1, true, &Fits);
    auto& Pilot = Sim.GetMechsMutable()[0];
    Pilot.Position = Start;
    Pilot.LegYaw = YawOf(Ridge - Start);
    Pilot.bLiveWaypoint = true;
    Pilot.LiveWaypoint = Ridge;
    Pilot.ResetDirectSight();
    Pilot.EnemySpottedByAlly.fill(false);
    Pilot.LastEnemySeenTime.fill(-100.);
    Sim.GetMechsMutable()[1].Position = W.Map.FindNearestWalkable(95000., -95000.);

    std::vector<FTacticalAction> Acts(2);
    Acts[0].MoveForward = 1.f;
    const auto Cmd = Sim.TranslateTacticalAction(Pilot, Acts[0], Sim.PhysicsDt);
    Check(!Pilot.HasJumpJets() && !Cmd.bJets && Pilot.Route.size() > 1, "the ordinary jetless pilot routes around the steep direct climb");
    FVec Previous = Start;
    for (const auto& Leg : Pilot.Route)
    {
        Check(W.Map.IsWalkLineClear(Previous, Leg, 120., true), "smoothing keeps this ground approach on the gentle ramp");
        Previous = Leg;
    }
    bool Reached = false;
    for (int I = 0; I < 240 && !Reached; ++I)
    {
        Sim.Step(Acts);
        Reached = Length2D(Pilot.Position - Ridge) < 1800. && Pilot.Position.Z > Start.Z + 800.;
    }
    Check(Reached, "the jetless Atlas reaches the surveyed ridge on its ground route");
}

void TestSupportedVsUnsupported(FWorld& W)
{
    const auto& Roster = GetCurated2017Roster();
    const int Atlas = FindBuild(Roster, "AS7-S AC20 4xSRM6A 2xML"), Locust = FindBuild(Roster, "LCT-1E 6xML Poker");
    FCanyonArenaSim Sim(&W.Map, 33);
    // Isolate the original contextual regroup, which also serves as the control in paired trials.
    // TestBuildPositioning in canyon_gunnery_tests exercises the default per-build controller.
    Sim.BuildPositioning = {false, false};
    // Both seats use the radio. Keep this fixture's partner off the HUD to exercise received coordinates.
    Sim.LiveFriendlyHudMarker = [](int, int) { return false; };
    auto CheckIn = [&]()
    {
        Sim.SetLiveClock(Sim.GetTime() + Sim.FriendlyCheckInSec);
        Sim.BroadcastCallouts(uint32_t{1} << 1, uint32_t{1} << 0);
    };
    auto Retreat = [&](int Viewer, bool bSprint)
    {
        FTacticalAction Act{};
        Act.TargetChoice = 0;
        Act.MoveForward = -0.8f;
        Act.FireChoice = bSprint ? 4 : 1;
        return Sim.TranslateTacticalAction(Sim.GetMechsMutable()[static_cast<std::size_t>(Viewer)], Act, FCanyonArenaSim::PhysicsDt);
    };
    for (const int Build : {Atlas, Locust})
    {
        const bool bScout = Build == Locust;
        const std::vector<int> Fits = {Build, Atlas, Atlas, Atlas};
        Sim.ResetMatch(2, true, &Fits);
        auto& M = Sim.GetMechsMutable();
        PlaceDuel(Sim, 0, {1}, {2}, 30000.);
        const FVec Home = M[0].Position;
        // Same corner for both cases: the anchor is 700 m off to the left (beyond the 600 m "nearby" radius) or 300 m.
        M[1].Position = Home + FVec{0., -70000., 0.};
        M[3].Position = Home + FVec{90000., 0., 0.};
        Sim.GetMechsMutable()[0].LegYaw = 0.;
        CheckIn();
        auto Pic = Sim.SquadPicture(M[0], 2);
        Check(Pic.NearbyAllies == 0 && Pic.Anchor == 1 && Pic.LocalThreats == 1, "unsupported pilot: an anchor 700 m away, nobody nearby");
        const auto Lone = Retreat(0, false);
        if (bScout)
            Check(Lone.Drive < 0.f, "a lone scout keeps its ordinary retreat (not dragged to the anchor)");
        else
        {
            Check(Lone.Drive > 0.f, "an isolated heavy regroups: drives toward its anchor instead of reversing");
            const double Want = DeltaAngle(M[0].LegYaw, YawOf(M[1].Position - M[0].Position));
            Check(Want < -45. && Lone.Steer < 0.f, "the regroup heading turns toward the anchor (to the left)");
        }
        // Supported: the anchor is within 600 m and combat-capable.
        M[1].Position = Home + FVec{0., -30000., 0.};
        Check(Sim.SquadPicture(M[0], 2).NearbyAllies == 0,
              "moving an unseen partner changes nothing until its next position report");
        CheckIn();
        Pic = Sim.SquadPicture(M[0], 2);
        Check(Pic.NearbyAllies == 1, "supported pilot has a nearby combat-capable ally");
        const auto Backed = Retreat(0, false);
        Check(Backed.Drive < 0.f, "a supported pilot keeps the ordinary backpedal");
        // Outmatched: two threats against one nearby ally regroup even a scout.
        PlaceDuel(Sim, 0, {1}, {2, 3}, 30000.);
        M[1].Position = Home + FVec{0., -30000., 0.};
        M[3].Position = Home + FVec{30000., 3000., 0.};
        Pic = Sim.SquadPicture(M[0], 2);
        Check(Pic.LocalThreats == 2 && Pic.NearbyAllies == 1, "two known threats against one nearby ally");
        // sprint is preserved for an unsupported pilot with no anchor at all
        M[1].Position = Home + FVec{0., -200000., 0.};
        CheckIn();
        Check(Sim.SquadPicture(M[0], 2).Anchor == -1, "the reported wingmate is outside regroup range");
        const auto NoAnchor = Retreat(0, true);
        Check(NoAnchor.Drive > 0.f && !NoAnchor.Trigger, "with no anchor an escape sprint is unchanged: it still runs, holding fire");
    }
    // The observation carries the same picture.
    const std::vector<int> Fits = {Atlas, Atlas, Atlas, Atlas};
    Sim.ResetMatch(2, true, &Fits);
    auto& M = Sim.GetMechsMutable();
    M[0].Position = Sim.GroundMarker({});
    PlaceDuel(Sim, 0, {1}, {2}, 30000.);
    M[1].Position = M[0].Position + FVec{0., -40000., 0.};
    M[1].EnemySeenDirect[2] = true;
    M[1].DelayedEnemyPos[2] = M[2].Position;
    M[1].LastEnemySeenTime[2] = Sim.GetTime();
    std::array<float, kObsDim> Obs{};
    CheckIn();
    Sim.Observe(0, Obs.data());
    Check(Obs[96] < -0.4f && Obs[96] > -0.6f && std::abs(Obs[97] - 0.5f) < 1.e-3f && Obs[98] == 1.f, "anchor bearing (-90 deg), distance (400 m) and flag in the observation");
    M[1].Position = M[0].Position + FVec{0., -200000., 0.};
    CheckIn();
    Sim.Observe(0, Obs.data());
    Check(Obs[96] == 0.f && Obs[97] == 0.f && Obs[98] == 0.f, "no anchor leaves the three anchor inputs at zero");
}

void TestPerformance(FWorld& W)
{
    FCanyonArenaSim Sim(&W.Map, 12);
    Sim.ResetMatch(12, false);
    std::vector<FTacticalAction> Acts(24);
    std::array<float, kObsDim> Obs{};
    const auto T0 = std::chrono::steady_clock::now();
    int Steps = 0;
    for (; Steps < 120 && !Sim.IsDone(); ++Steps)
    {
        for (int I = 0; I < 24; ++I)
            if (Sim.GetMechs()[static_cast<std::size_t>(I)].Alive())
            {
                Sim.Observe(I, Obs.data());
                Acts[static_cast<std::size_t>(I)] = FCanyonHeuristicTeacher::Decide(Sim, I, Sim.GetTime());
            }
        Sim.Step(Acts);
    }
    const double Ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count() / std::max(1, Steps);
    std::printf("12v12 decision step (observe + teacher + 5 physics ticks): %.2f ms over %d steps\n", Ms, Steps);
    Check(Steps > 0 && Ms < 400., "a 12v12 decision step stays within a sane budget");
}
} // namespace

int main()
{
    FWorld World;
    TestCapacityAndSpawns(World);
    TestSkirmishSpawns(World);
    TestRewardsAndLastPilot(World);
    TestLastPilotSharingAndDamage(World);
    TestFocusVotesAndSlots(World);
    TestAmmunitionAndNoLeak(World);
    TestBlindSearch(World);
    TestJetlessRidgeApproach(World);
    TestSupportedVsUnsupported(World);
    TestPerformance(World);
    std::printf(Failures == 0 ? "canyon_large_team_tests PASSED\n" : "canyon_large_team_tests FAILED (%d)\n", Failures);
    return Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
