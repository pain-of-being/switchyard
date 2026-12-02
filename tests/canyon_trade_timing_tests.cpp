// Run from repository root. The two JagerMech lines below use the shipped Canyon map and fitted geometry.
#include "CanyonTeacherV2.h"
#include <cstdio>
#include <cstdlib>

using namespace CanyonAI2017;

namespace
{
void Check(bool Value, const char* Message)
{
    if (!Value) { std::fprintf(stderr, "FAIL %s\n", Message); std::exit(1); }
}

void SetLine(FCanyonArenaSim& Sim, FVec A, FVec B)
{
    auto& Mechs = Sim.GetMechsMutable();
    const FVec XY[] = {A, B};
    for (int I = 0; I < 2; ++I)
    {
        auto& M = Mechs[I];
        M.Position = XY[I];
        M.Position.Z = Sim.GetMap().FloorHeightCm(M.Position.X, M.Position.Y);
        M.LegYaw = YawOf(XY[1-I] - XY[I]);
        M.EnemySeenDirect[1-I] = true;
        M.DelayedEnemyPos[1-I] = XY[1-I];
        M.DelayedEnemyPos[1-I].Z = Sim.GetMap().FloorHeightCm(XY[1-I].X, XY[1-I].Y);
        M.LastEnemySeenTime[1-I] = Sim.GetTime();
    }
}

// A three-UAC JagerMech crests with its guns due back in 0.35 s. Measure when a real
// round leaves a mount under each motor while the opponent stays still and holds fire.
double FirstShot(FCanyonArenaSim Sim, bool Timing)
{
    auto& A = Sim.GetMechsMutable()[0];
    Sim.Doctrine[0].bTradeTiming = Timing;
    for (auto& C : A.Arsenal.Cycles) { C.ReadyAt = 0.35; C.CycleLength = 1.; }
    std::vector<FTacticalAction> Acts(2);
    Acts[0].FireChoice = 3;
    Acts[0].TorsoTwist = 0.75f;
    Acts[1].FireChoice = 0;
    for (int I = 0; I < 60; ++I)
    {
        Sim.Step(Acts);
        for (const auto& C : A.Arsenal.Cycles)
            if (C.LastEmission >= 0.) return C.LastEmission;
    }
    return 10.;
}
}

int main()
{
    FCanyonMap Map;
    Check(Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin"), "Canyon terrain");
    Map.Geometry = FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    Check(bool(Map.Geometry), "fitted geometry");
    const auto Roster = GetCurated2017Roster();
    int Jager = -1;
    for (std::size_t I = 0; I < Roster.size(); ++I)
        if (std::string(Roster[I].Name) == "JM6-DD 3xUAC5") Jager = static_cast<int>(I);
    Check(Jager >= 0, "Jager fit is present");
    const std::vector<int> Fits{Jager, Jager};
    FCanyonArenaSim Sim(&Map, 2921, Roster);
    Sim.ResetMatch(1, true, &Fits);
    Sim.TacticsV2 = {true, true};
    auto& A = Sim.GetMechsMutable()[0];
    auto& B = Sim.GetMechsMutable()[1];

    SetLine(Sim, {9612.740927,-20237.468743,0}, {-23286.081750,-32185.740547,0});
    Check(Map.HasLineOfSight(A.Eye(), B.RegionCenter(ERegion::Hull)), "the Jager cockpit sees over the ridge");
    Check(!Sim.HasTradeMuzzleLane(A, B, Length2D(B.Position-A.Position)*.01), "the loaded UAC muzzles are behind the ridge");
    FTacticalAction Poke;
    Poke.FireChoice = 3;
    Poke.MoveForward = -0.1f;
    FCanyonArenaSim::FTacticsV2Plan Plan;
    auto Act = Poke;
    Sim.PlanTacticsV2(A, Act, 1, 1./30., Plan);
    Check(A.Tactics.PeekTarget == 1, "control remembers the cockpit-only peek as a firing spot");
    A.Tactics = {};
    Sim.Doctrine[0].bTradeTiming = true;
    Act = Poke;
    Sim.PlanTacticsV2(A, Act, 1, 1./30., Plan);
    Check(A.Tactics.PeekTarget == -1 && Act.MoveForward > 0., "candidate clears the muzzles instead of marking a dry peek");

    SetLine(Sim, {47211.884914,23987.201274,0}, {14565.944505,32378.450968,0});
    Check(Sim.HasTradeMuzzleLane(A, B, Length2D(B.Position-A.Position)*.01), "second fixture has a clear firing lane");
    const double ControlShot = FirstShot(Sim, false), CandidateShot = FirstShot(Sim, true);
    std::printf("Jager poke to first UAC release: control %.3fs, candidate %.3fs\n", ControlShot, CandidateShot);
    Check(CandidateShot < ControlShot && CandidateShot < 2., "tracking through a short reload returns a shot sooner");

    // Two opponents for the crossfire case. Copy the visible pair into their normal slots.
    FCanyonArenaSim Crossfire(&Map, 2922, Roster);
    const std::vector<int> FourFits(4, Jager);
    Crossfire.ResetMatch(2, true, &FourFits);
    auto& Viewer = Crossfire.GetMechsMutable()[0];
    auto& Shooter = Crossfire.GetMechsMutable()[2];
    Viewer = A;
    Shooter = B;
    Shooter.Index = 2;
    Viewer.TradeSight = {};
    Viewer.EnemySeenDirect = {};
    Viewer.EnemySeenDirect[2] = true;
    Viewer.DelayedEnemyPos[2] = Shooter.Position;
    int Gun = 0;
    while (Gun < Armory::SocketCount && !Shooter.Arsenal.MountedWeapon(Gun)) ++Gun;
    Check(Gun < Armory::SocketCount, "visible opponent gun");
    // Give the opponent's arsenal a different epoch from the simulator, as a live walker may have.
    auto Look = [&](double T) {
        Shooter.Arsenal.Time = 50. + T;
        Crossfire.SetLiveClock(T);
        Viewer.LastEnemySeenTime[2] = T;
        auto Request = Poke;
        Crossfire.PlanTradeTiming(Viewer, Request, 2, Crossfire.DirectFireAt(Viewer, 335.));
        return Request.MoveForward;
    };
    for (int I = 0; I <= 12; ++I) Look(I * 0.1);
    Check(Look(1.3) < 0., "pilot exits initial peek when there is no volley to answer");
    Shooter.Arsenal.Cycles[Gun].LastEmission = 51.35;
    Check(Look(1.4) < 0., "active opponent fire has no quiet window");
    Check(Look(1.55) < 0. && Look(1.7) == 0., "pilot holds the lane briefly after a seen volley");
    Viewer.EnemySeenDirect[3] = true;
    Check(Look(1.8) < 0., "another visible enemy cancels the exposure");
    Viewer.EnemySeenDirect[3] = false;
    for (int I = 19; I <= 26; ++I) Look(I * 0.1);
    Check(Look(2.65) < 0., "expired volley no longer changes movement");
    Viewer.EnemySeenDirect[2] = false;
    Viewer.EnemySpottedByAlly[2] = true;
    Shooter.Arsenal.Cycles[Gun].LastEmission = 52.70;
    Look(2.75);
    Viewer.EnemySeenDirect[2] = true;
    Look(2.8);
    Check(Viewer.TradeSight.LastFlashAt < -50., "a shot during shared-only contact stays unknown on reacquisition");

    // Observable-only boundary checks: hidden lanes, delayed-track anchoring, cockpit FOV, and enemy internal weapon state.
    {
        auto& HiddenViewer = Crossfire.GetMechsMutable()[0];
        auto& HiddenShooter = Crossfire.GetMechsMutable()[2];
        HiddenViewer.EnemySeenDirect[2] = false;
        HiddenViewer.EnemySpottedByAlly[2] = true;
        Check(!Crossfire.HasTradeMuzzleLane(HiddenViewer, HiddenShooter, 335.),
              "allied-spot-only contact does not claim a direct trade muzzle lane");
        Check(!Crossfire.HasDirectFireLane(HiddenViewer, HiddenShooter),
              "allied-spot-only contact does not claim a direct fire lane");

        const FVec EstHidden = Crossfire.ObservableEnemyPoint(HiddenViewer, HiddenShooter, ERegion::Hull);
        const FVec SavedPos = HiddenShooter.Position;
        const double SavedYaw = HiddenShooter.LegYaw, SavedScale = HiddenShooter.ChassisScale;
        HiddenShooter.Position = SavedPos + FVec{9000., -6000., 500.};
        HiddenShooter.LegYaw += 135.;
        HiddenShooter.ChassisScale = 1.6;
        const FVec EstPerturbed = Crossfire.ObservableEnemyPoint(HiddenViewer, HiddenShooter, ERegion::Hull);
        Check(Length(EstHidden - EstPerturbed) < 1.e-6,
              "hidden contact aim estimate ignores live enemy position, heading, and chassis scale");
        HiddenShooter.Position = SavedPos;
        HiddenShooter.LegYaw = SavedYaw;
        HiddenShooter.ChassisScale = SavedScale;

        // Visible contact: muzzle flash uses visible torso heading and viewer cockpit FOV, not enemy arm-lock/weapon-yaw or internal weapon state.
        HiddenViewer.EnemySeenDirect[2] = true;
        HiddenViewer.EnemySpottedByAlly[2] = false;
        HiddenViewer.TradeSight = {};
        Look(4.0);
        // Perturb internal enemy weapon state (heat, cooldown, charge, ammo) without emitting a shot.
        HiddenShooter.Arsenal.Heat = 0.9 * HiddenShooter.HeatSinks().Capacity;
        HiddenShooter.Arsenal.Cycles[Gun].ReadyAt = 99.0;
        HiddenShooter.Arsenal.Cycles[Gun].ChargeStart = 53.5;
        HiddenShooter.Arsenal.Cycles[Gun].BurnLeft = 0.5;
        HiddenShooter.Arsenal.Cycles[Gun].bAtFullCharge = true;
        Look(4.1);
        Check(HiddenViewer.TradeSight.LastFlashAt < -50.,
              "enemy internal weapon heat, cooldown, and charge state do not trigger a flash cue");

        // Torso turned 65 deg away with unlocked free arms pointed at viewer must NOT trigger flash via internal arm aim axis.
        HiddenShooter.bArmLocked = false;
        HiddenShooter.TorsoYaw = 65.f;
        HiddenShooter.WeaponYaw = 0.f;
        HiddenShooter.Arsenal.Cycles[Gun].LastEmission = 54.15;
        Look(4.2);
        Check(HiddenViewer.TradeSight.LastFlashAt < -50.,
              "torso turned away ignores internal free-arm aim axis on flash cue");

        // Viewer looking 85 deg away (outside cockpit FOV) must NOT see flash even when enemy torso faces viewer.
        HiddenShooter.TorsoYaw = 0.f;
        HiddenViewer.TorsoYaw = 85.f;
        HiddenShooter.Arsenal.Cycles[Gun].LastEmission = 54.25;
        Look(4.3);
        Check(HiddenViewer.TradeSight.LastFlashAt < -50.,
              "flash outside viewer cockpit FOV does not register");

        // Restoring viewer look and enemy torso facing preserves the genuinely visible flash cue.
        HiddenViewer.TorsoYaw = 0.f;
        HiddenShooter.Arsenal.Cycles[Gun].LastEmission = 54.35;
        Look(4.4);
        Check(HiddenViewer.TradeSight.LastFlashAt > 4.30 && HiddenViewer.TradeSight.LastFlashAt <= 4.40,
              "genuinely visible muzzle flash inside cockpit FOV with enemy torso facing viewer still registers");
    }
    std::puts("Canyon trade timing checks passed");
}
