// Grounded, matched Hunchback continuations. See docs/experiments/hunchback-cover-trade.
#include "HunchbackTradeMotor.h"
#include "CanyonWingmate.h"
#include "CanyonWingmateIntent.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace CanyonAI2017;
namespace
{
struct Site
{
    std::string Name, Split;
    FVec Cover{}, Target{}, Pad{};
};
FVec Floor(const FCanyonMap& Map, FVec P)
{
    P.Z = Map.FloorHeightCm(P.X, P.Y);
    return P;
}
void Place(FCanyonMech& M, FVec At, double Yaw)
{
    M.Position = At;
    M.LegYaw = M.AirTravelYaw = Yaw;
    M.TorsoYaw = M.WeaponYaw = M.Pitch = M.WeaponPitch = 0.;
    M.Speed = 0.;
    M.ProgressAnchor = At;
    M.Route.clear();
    M.RouteNext = 0;
    M.LastEnemySeenTime.fill(-100.);
    M.ResetDirectSight();
    M.SensorContact.fill(false);
    M.TrackFromMap.fill(false);
    M.LastTrackFromCallout.fill(false);
    M.EnemySpottedByAlly.fill(false);
    M.DelayedEnemyPos = {};
    M.DelayedEnemyVel = {};
    M.SelectedEnemyIdx = M.IntentVictim = -1;
    M.Tactics = {};
    M.TradeSight = {};
}
bool TerrainExposed(const FCanyonMap& Map, const FCanyonMech& A, const FCanyonMech& B)
{
    return Map.HasLineOfSight(B.Eye(), A.RegionCenter(ERegion::Hull)) || Map.HasLineOfSight(B.Eye(), A.RegionCenter(ERegion::Cockpit));
}
int MountedLanes(const FCanyonArenaSim& Sim, const FCanyonMech& A, const FCanyonMech& B)
{
    int Clear = 0;
    const auto Hull = B.RegionCenter(ERegion::Hull);
    for (int M = 0; M < Armory::SocketCount; ++M)
        if (A.Arsenal.MountedWeapon(M))
        {
            const auto Origin = A.MuzzleOrigin(M);
            const auto Ray = UnitOr(Hull - Origin, {});
            if (Sim.TraceRange(Origin, Hull + Ray * (600. * B.ChassisScale), A.Index).Mech == B.Index)
                ++Clear;
        }
    return Clear;
}
bool CanSeeHull(const FCanyonArenaSim& Sim, const FCanyonMech& A, const FCanyonMech& B)
{
    const auto Hull = B.RegionCenter(ERegion::Hull);
    return Sim.TraceRange(A.Eye(), Hull + UnitOr(Hull - A.Eye(), {}) * (600. * B.ChassisScale), A.Index).Mech == B.Index;
}
bool Survey(FCanyonArenaSim& Sim, Site& S)
{
    const auto& Map = Sim.GetMap();
    auto& A = Sim.GetMechsMutable()[0];
    auto& B = Sim.GetMechsMutable()[Sim.GetTeamSize()];
    const auto Bearing = YawOf(S.Target - S.Cover);
    S.Target = Floor(Map, S.Target);
    S.Cover = Floor(Map, S.Cover);
    if (!Map.IsWalkable(S.Target.X, S.Target.Y) || !Map.IsWalkable(S.Cover.X, S.Cover.Y))
        return false;
    Place(B, S.Target, Bearing + 180.);
    Place(A, S.Cover, Bearing);
    if (TerrainExposed(Map, A, B) || TerrainExposed(Map, B, A) || CanSeeHull(Sim, A, B) || CanSeeHull(Sim, B, A))
        return false;
    // Require both actual fitted hulls to be reachable from each side's cockpit and multiple fitted muzzles.
    for (double Cm = 700.; Cm <= 4400.; Cm += 300.)
        for (double Off : {0., 12., -12., 24., -24., 36., -36.})
        {
            auto P = Floor(Map, S.Cover + Direction(Bearing + Off, 0.) * Cm);
            if (!Map.IsWalkable(P.X, P.Y) || !Map.IsWalkLineClear(S.Cover, P, 230.))
                continue;
            Place(A, P, Bearing + Off);
            Place(B, S.Target, YawOf(P - S.Target));
            if (!TerrainExposed(Map, A, B) || !TerrainExposed(Map, B, A))
                continue;
            if (!CanSeeHull(Sim, A, B) || !CanSeeHull(Sim, B, A))
                continue;
            if (MountedLanes(Sim, A, B) >= 5 && MountedLanes(Sim, B, A) >= 2)
            {
                S.Pad = P;
                return true;
            }
        }
    return false;
}
void MoveOnLine(const FCanyonMech& M, FVec Start, FVec End, bool Back, MechBot::FCommand& Cmd)
{
    const double Yaw = YawOf(End - Start);
    const auto Unit = Direction(Yaw, 0.);
    const double Along = Dot((Back ? Start : End) - M.Position, Unit);
    // Keep the cockpit watching the lip when reversing. Brake early enough for the game's drive acceleration.
    Cmd.Drive = std::clamp(Along / 700., -1., 1.);
    Cmd.Steer = std::clamp(DeltaAngle(M.LegYaw, Yaw) / 20., -1., 1.);
}
struct Outcome : FCanyonMatchObserver
{
    CanyonWingmate::FController* Wingmate = nullptr;
    double Dealt = 0., Taken = 0., Friendly = 0., Exposed = 0., Seen = 0., BeamTime = 0., PeakHeat = 0., FirstStart = -1., LastStart = -1.;
    int Starts = 0, PersonalLegal = 0, MuzzleLane = 0, GroupFrames = 0, MaxSameFrame = 0, SameFrame = 0, GroupMask = 0;
    int OpponentStarts = 0, LegalRayOnEnemy = 0;
    std::array<double, 8> FirstBank{};
    bool Air = false;
    int AllyBlocks = 0, AllyHazard = 0;
    double FriendlyHits = 0., CoveredRecycle = 0.;
    std::vector<std::pair<double, double>> IncomingDamage;
    static double Heat(const FCanyonMech& M)
    {
        return M.Arsenal.Heat / std::max(1., M.HeatSinks().Capacity);
    }
    void OnCommand(const FCanyonArenaSim&, const FCanyonMech& M, const FCanyonFireTrace& Trace, const FTacticalAction&,
                   const MechBot::FCommand&) override
    {
        if (M.Index == 0 && (Trace.BlockedByAlly || Trace.AllyAcrossArm || Trace.AllyAcrossTorso))
            ++AllyBlocks;
    }
    void AfterMovement(const FCanyonArenaSim& Sim, double) override
    {
        const auto& A = Sim.GetMechs()[0];
        const auto& B = Sim.GetMechs()[Sim.GetTeamSize()];
        if (Sim.GetTeamSize() == 2 && Sim.TraceRange(A.Eye(), B.RegionCenter(ERegion::Hull), 0).Mech == 1)
            ++AllyHazard;
        bool ExposedToEnemy = false, SeenByEnemy = false;
        if (A.Alive())
            for (const auto& Enemy : Sim.GetMechs())
            {
                if (Enemy.Team == A.Team || !Enemy.Alive())
                    continue;
                ExposedToEnemy |= TerrainExposed(Sim.GetMap(), A, Enemy);
                SeenByEnemy |= Enemy.EnemySeenDirect[A.Index];
            }
        const auto Fire = Sim.DirectFireAt(A, Length2D(A.DelayedEnemyPos[Sim.GetTeamSize()] - A.Position) * .01);
        if (A.Alive() && B.Alive() && Fire.Loaded > 0. && Fire.Ready < .5 * Fire.Loaded && !ExposedToEnemy)
            CoveredRecycle += Sim.PhysicsDt;
        if (ExposedToEnemy)
            Exposed += Sim.PhysicsDt;
        if (SeenByEnemy)
            Seen += Sim.PhysicsDt;
        bool Burning = false;
        for (const auto& C : A.Arsenal.Cycles)
            Burning |= C.BurnLeft > 0.;
        if (Burning)
            BeamTime += Sim.PhysicsDt;
        PeakHeat = std::max(PeakHeat, Heat(A));
        Air |= !A.bGrounded;
    }
    void OnEmission(const FCanyonArenaSim& Sim, const FCanyonMech& A, int M, ERegion, const char*, const TimberWolf::FEmission& E,
                    double T) override
    {
        if (!(E.Rounds || (E.Starts && E.BeamDamage > 0.)))
            return;
        if (A.Index != 0)
        {
            if (A.Team != 0)
                ++OpponentStarts;
            return;
        }
        ++Starts;
        GroupMask |= A.Arsenal.Groups.Members[M];
        for (int G = 0; G < 6; ++G)
            if ((A.Arsenal.Groups.Members[M] & (1 << G)) && FirstBank[G] == 0.)
                FirstBank[G] = T;
        if (LastStart < 0.)
            FirstStart = T;
        if (T != LastStart)
        {
            ++GroupFrames;
            SameFrame = 0;
        }
        ++SameFrame;
        MaxSameFrame = std::max(MaxSameFrame, SameFrame);
        LastStart = T;
        const int I = A.SelectedEnemyIdx;
        if (I < 0)
            return;
        if (A.EnemySeenDirect[I] && Sim.GetTime() + 1.e-8 >= A.EarliestVisualShot[I] && Sim.GetTime() - A.LastEnemySeenTime[I] < 0.35)
            ++PersonalLegal;
        const auto& B = Sim.GetMechs()[I];
        const auto Muzzle = A.MuzzleOrigin(M);
        const auto Axis = A.AimAxisForMount(M);
        const auto Sight = Sim.TraceRange(A.Eye(), A.Eye() + Axis * 600000., A.Index);
        const auto Reach = TimberWolf::Weapons[static_cast<size_t>(*A.Arsenal.MountedWeapon(M))].MaxMeters * 100.;
        const auto Off = Sight.Point - Muzzle;
        const bool Converged = Sight.HasSurface() && Dot(Off, Axis) > 0. && Dot(Off, Off) <= Reach * Reach;
        auto Hit = Sim.TraceRange(Muzzle, Converged ? Sight.Point : Muzzle + Sight.DirectionFrom(Muzzle, Axis) * Reach, A.Index);
        if (Converged && !Hit.HasSurface())
            Hit = Sight;
        if (Hit.Mech == I)
            ++LegalRayOnEnemy;
        if (Sim.GetMap().HasLineOfSight(Muzzle, B.RegionCenter(ERegion::Hull)) ||
            Sim.GetMap().HasLineOfSight(Muzzle, B.RegionCenter(ERegion::Cockpit)))
            ++MuzzleLane;
    }
    void OnImpact(const FCanyonMech& A, const FCanyonMech& B, ERegion, double D, double Now) override
    {
        if (Wingmate && A.Team != B.Team)
            Wingmate->NoteEnemyDamage(A.Index, D);
        if (A.Team == B.Team)
        {
            Friendly += D;
            if (A.Index == 0)
                FriendlyHits += D;
        }
        else
        {
            if (A.Index == 0)
                Dealt += D;
            if (B.Index == 0)
            {
                Taken += D;
                IncomingDamage.emplace_back(Now, D);
            }
        }
    }
};
enum class Arm
{
    Preparation,
    Stock,
    Stand,
    Pocket,
    Cycle,
    History,
    Single
};
enum class Phase
{
    AtPad,
    Return,
    Wait,
    Out
};
struct Pilot : FCanyonPoptartHook
{
    HunchbackTrade::FTravelHistory History;
    HunchbackTrade::FTrade Trade;
    bool Begun = false, Active = false;
    CanyonWingmate::FController* Wingmate = nullptr;
    int Samples = 0, Assigned = 0, Activated = 0;
    Site S;
    Arm Mode = Arm::Preparation;
    Phase State = Phase::AtPad;
    bool WarmFire = false, FirstDecision = true, Mobile = false, IncomingWarmFire = false;
    double BaselineStartsAt = -1., PhaseSince = 0., HeatGate = .60, ReadyGate = .50;
    Outcome* Observer = nullptr;
    int Returns = 0, Repeeks = 0;
    bool VisitedPad = false;
    FVec WingStart{}, WingEnd{};
    double StartTime = 0.;
    void RefineCommand(const FCanyonArenaSim& Sim, FCanyonMech& M, const FTacticalAction&, MechBot::FCommand& Cmd, double) override
    {
        const bool AssignedMove = Wingmate && Wingmate->Steer(M.Index, Cmd, Sim.GetTime());
        if (Wingmate && M.Index != 0)
            return;
        if (Sim.GetTeamSize() == 2 && M.Index == 1)
        {
            Cmd.bJets = false;
            Cmd.Trigger = 0;
            Cmd.TappedGroups = 0;
            if (Mode == Arm::Preparation || Sim.GetTime() < StartTime + .15)
            {
                Cmd.Drive = 0.;
                Cmd.Steer = 0.;
            }
            else
                MoveOnLine(M, WingStart, WingEnd, false, Cmd);
            return;
        }
        if (M.Index != 0)
        {
            if (Mode == Arm::Preparation || !Mobile)
            {
                Cmd.Drive = 0.f;
                Cmd.Steer = 0.f;
            }
            if (Mode == Arm::Preparation && !IncomingWarmFire)
            {
                Cmd.Trigger = 0;
                Cmd.TappedGroups = 0;
            }
            return;
        }
        History.Sample(M, Sim.GetTime());
        if (Mode == Arm::Stock)
            return;
        if (Mode == Arm::History || Mode == Arm::Single)
        {
            if (Wingmate && (AssignedMove || Wingmate->OwnsDecision(M.Index)))
            {
                ++Assigned;
                if (Active)
                {
                    Active = false;
                    Trade.Reason = "yield_to_wingmate";
                }
                return;
            }
            if (!Begun)
            {
                Begun = true;
                ++Samples;
                Active = Trade.Begin(Sim, M, History);
                if (Active && Wingmate && (std::abs(M.Speed) > 250. || Length2D(Trade.FiringPoint - Trade.Pocket) <= 1500.))
                {
                    Active = false;
                    Trade.Reason = "fit_threshold_or_speed";
                }
                Activated += Active;
                Trade.Repeated = Mode == Arm::History;
            }
            if (Active)
                Active = Trade.Move(Sim, M, Cmd);
            return;
        }
        const double T = Sim.GetTime();
        const double D = Length2D(M.Position - S.Pad);
        const double Dc = Length2D(M.Position - S.Cover);
        if (Mode == Arm::Preparation)
        {
            MoveOnLine(M, S.Cover, S.Pad, false, Cmd);
            VisitedPad |= D < 160. && std::abs(M.Speed) < 120.;
            if (!WarmFire || !VisitedPad)
            {
                Cmd.Trigger = 0;
                Cmd.TappedGroups = 0;
            }
            return;
        }
        if (Mode == Arm::Stand)
        {
            Cmd.Drive = 0.;
            Cmd.Steer = 0.;
            return;
        }
        const auto Range = Length2D(M.DelayedEnemyPos[Sim.GetTeamSize()] - M.Position) * .01;
        const auto Fire = Sim.DirectFireAt(M, Range);
        const bool Fresh = T - M.LastEnemySeenTime[Sim.GetTeamSize()] <= 8.;
        bool Released = Observer->LastStart > BaselineStartsAt;
        if (State == Phase::AtPad &&
            (Mode == Arm::Pocket || ((!Fire.bCommitted) && ((FirstDecision && Fire.Loaded > 0. && Fire.Ready < .5 * Fire.Loaded) ||
                                                            Released || T - PhaseSince > 2.8))))
        {
            State = Phase::Return;
            PhaseSince = T;
        }
        FirstDecision = false;
        if (State == Phase::Return && Dc <= 160. && std::abs(M.Speed) < 140.)
        {
            State = Phase::Wait;
            ++Returns;
        }
        if (Mode == Arm::Cycle && State == Phase::Wait && Fresh && Fire.Loaded > 0. && Fire.Ready >= ReadyGate * Fire.Loaded &&
            Outcome::Heat(M) <= HeatGate)
        {
            State = Phase::Out;
            PhaseSince = T;
            ++Repeeks;
        }
        if (State == Phase::Out && (D < 160. || Released))
        {
            State = Phase::AtPad;
            PhaseSince = T;
        }
        if (State == Phase::Return || State == Phase::Wait)
            BaselineStartsAt = Observer->LastStart;
        MoveOnLine(M, S.Cover, S.Pad, State == Phase::Return || State == Phase::Wait, Cmd);
    }
};
std::vector<FTacticalAction> Actions(FCanyonArenaSim& Sim, bool Prepare)
{
    std::vector<FTacticalAction> A;
    for (unsigned I = 0; I < Sim.GetMechs().size(); ++I)
    {
        auto Act = FCanyonTeacherV2::Decide(Sim, I, Sim.GetTime());
        if (Prepare)
        {
            Act.FireChoice = 1;
            Act.TargetChoice = 0;
            Act.MoveStrafe = Act.MoveForward = 0.;
        }
        A.push_back(Act);
    }
    return A;
}
int Fit(const std::vector<FCuratedBuild>& R, std::string Name)
{
    for (int I = 0; I < int(R.size()); ++I)
        if (R[I].Name == Name)
            return I;
    throw std::runtime_error("fit missing: " + Name);
}
void AuditPilotInputs(const FCanyonArenaSim& Base, const HunchbackTrade::FTravelHistory& Past)
{
    auto Sim = Base;
    auto& Self = Sim.GetMechsMutable()[0];
    const int Target = Self.SelectedEnemyIdx;
    if (Target < 0)
        throw std::runtime_error("self-test needs a warm visual acquisition");
    HunchbackTrade::FTrade Trial;
    if (!Trial.Begin(Sim, Self, Past))
        return; // some prescribed covered starts have no suitable visited pocket
    Trial.GuardRelocation = true;
    {
        auto MovingSim = Base;
        auto& Viewer = MovingSim.GetMechsMutable()[0];
        auto MovingTrial = Trial;
        MechBot::FCommand Cmd;
        Cmd.Trigger = 3;
        Cmd.DesiredYaw = 17.f;
        Cmd.DesiredPitch = -8.f;
        const auto Origin = Viewer.DelayedEnemyPos[Target];
        for (int Sample = 1; Sample <= 2; ++Sample)
        {
            const double Offset = .4 * Sample;
            MovingSim.SetLiveClock(Base.GetTime() + Offset);
            Viewer.LastEnemySeenTime[Target] = MovingSim.GetTime();
            Viewer.DelayedEnemyPos[Target] = Origin + FVec{600. * Offset, 0., 0.};
            MovingTrial.Move(MovingSim, Viewer, Cmd);
        }
        if (std::string(MovingTrial.Reason) != "seen_relocation" || Cmd.Trigger != 3 || Cmd.DesiredYaw != 17.f || Cmd.DesiredPitch != -8.f)
            throw std::runtime_error("sampled movement exit or preserved gunnery controls");
        if (Base.GetTeamSize() == 2)
        {
            auto Crossfire = Trial;
            Viewer.EnemySeenDirect[Target == 2 ? 3 : 2] = true;
            if (Crossfire.Move(MovingSim, Viewer, Cmd) || std::string(Crossfire.Reason) != "second_contact")
                throw std::runtime_error("second cockpit contact failed to end a solo trade");
        }
    }
    auto& Enemy = Sim.GetMechsMutable()[Target];
    Self.EnemySeenDirect[Target] = false;
    Self.EnemySpottedByAlly[Target] = true;
    Self.TrackFromMap[Target] = true;
    MechBot::FCommand First, Second;
    auto Control = Trial, Perturbed = Trial;
    const bool Expected = Control.Move(Sim, Self, First);
    Enemy.Position = Enemy.Position + FVec{11000., -17000., 4000.};
    Enemy.Arsenal.Heat = Enemy.HeatSinks().Capacity;
    for (auto& C : Enemy.Arsenal.Cycles)
    {
        C.ReadyAt += 912.;
        C.LastEmission += 37.;
    }
    Self.DelayedEnemyPos[Target] = Self.DelayedEnemyPos[Target] + FVec{80000., 60000., 20000.};
    if (Expected != Perturbed.Move(Sim, Self, Second) || First.Drive != Second.Drive || First.Steer != Second.Steer)
        throw std::runtime_error("hidden enemy or radio-only positions changed committed locomotion");
    auto Rejected = HunchbackTrade::FTrade{};
    if (Rejected.Begin(Sim, Self, Past))
        throw std::runtime_error("shared-only initiation");
    Sim.SetLiveClock(Base.GetTime() + 8.5);
    Self.LastEnemySeenTime[Target] = Sim.GetTime();
    if (Trial.Move(Sim, Self, First) || std::string(Trial.Reason) != "stale_personal_track")
        throw std::runtime_error("map refresh renewed stale personal track");
    auto NoPast = HunchbackTrade::FTrade{};
    if (NoPast.Begin(Base, Base.GetMechs()[0], {}))
        throw std::runtime_error("invented unvisited pocket");
    std::cerr << "passed personal-track, radio, hidden-arsenal, visited-pocket, relocation and command checks\n";
}
void Run(const FCanyonMap& Map, const std::vector<FCuratedBuild>& R, Site S, int Seed, int Warm, const std::string& Enemy, double HeatGate,
         double ReadyGate, double Horizon, bool Mobile, bool Wing)
{
    const bool NativeIntent = std::getenv("HUNCHBACK_WINGMATE_INTENT") != nullptr;
    if (NativeIntent && !Wing)
        throw std::runtime_error("wingmate control uses the four-seat fixture");
    FCanyonArenaSim Base(&Map, Seed, R);
    std::vector<int> Fits{Fit(R, "HBK-4P 8xML Partyback"), Fit(R, Enemy)};
    if (Wing)
        Fits = {Fits[0], Fit(R, "HBK-4P 8xML Partyback"), Fits[1], Fits[1]};
    Base.ResetMatch(Wing ? 2 : 1, true, &Fits, MechBot::FSkill::Elite());
    Base.TacticsV2 = {true, true};
    for (auto& D : Base.Doctrine)
        if (!D.Load("tools/mech-ai/doctrines/canyon-steady-fire.txt"))
            throw std::runtime_error("doctrine");
    if (NativeIntent)
    {
        Base.TacticsV2 = {false, false};
        for (auto& D : Base.Doctrine)
        {
            D = {};
            D.bMotorJink = false;
        }
        Base.TeamComms = {ECanyonComms::Callouts, ECanyonComms::Callouts};
    }
    if (!Survey(Base, S))
    {
        std::cerr << S.Name << " survey_blocked\n";
        return;
    }
    auto& A = Base.GetMechsMutable()[0];
    auto& B = Base.GetMechsMutable()[Base.GetTeamSize()];
    Place(A, S.Cover, YawOf(S.Pad - S.Cover));
    Place(B, S.Target, YawOf(S.Pad - S.Target));
    FVec WingStart{}, WingEnd{};
    if (Wing)
    {
        // The extra red slot is a pre-destroyed roster placeholder. The ally drives across the firing lane under normal physics.
        if (!NativeIntent)
            Base.GetMechsMutable()[3].Damage.ApplyInternalDamage(ERegion::Hull, 10000.f);
        else
        {
            // The second live defender starts 250 m past the first. Terrain and the normal cockpit decide whether it sees the trade.
            auto& Second = Base.GetMechsMutable()[3];
            const auto Far = Map.FindNearestWalkable(S.Target.X + Direction(YawOf(S.Target - S.Pad) + 45., 0.).X * 25000.,
                                                     S.Target.Y + Direction(YawOf(S.Target - S.Pad) + 45., 0.).Y * 25000.);
            Place(Second, Floor(Map, Far), YawOf(S.Pad - Far));
        }
        auto& Friendly = Base.GetMechsMutable()[1];
        const double SightYaw = YawOf(S.Target - S.Pad);
        bool Found = false;
        for (const double D : {2600., 4000., 5500.})
        {
            for (const double Width : {2600., 2000., 1500.})
            {
                const auto Crossing = S.Pad + Direction(SightYaw, 0.) * D;
                WingStart = Floor(Map, Crossing + Direction(SightYaw + 90., 0.) * Width);
                WingEnd = Floor(Map, Crossing - Direction(SightYaw + 90., 0.) * Width);
                if (!Map.IsWalkable(WingStart.X, WingStart.Y) || !Map.IsWalkable(WingEnd.X, WingEnd.Y) ||
                    !Map.IsWalkLineClear(WingStart, WingEnd, 230.))
                    continue;
                Place(Friendly, WingStart, YawOf(WingEnd - WingStart));
                Found = true;
                break;
            }
            if (Found)
                break;
        }
        if (!Found)
        {
            std::cerr << S.Name << " no_ally_walk\n";
            return;
        }
    }
    if (A.HasJumpJets())
        throw std::runtime_error("focal must be jetless");
    Outcome WarmObs;
    Pilot WarmPilot;
    WarmPilot.S = S;
    WarmPilot.Observer = &WarmObs;
    WarmPilot.WarmFire = Warm > 0;
    WarmPilot.IncomingWarmFire = std::getenv("HUNCHBACK_PREP_UNDER_FIRE") != nullptr;
    Base.MatchObserver = &WarmObs;
    Base.PoptartHook = &WarmPilot;
    // Every continuation begins after a real walk from its pocket and the real cockpit's delayed sampling and reaction.
    bool Admitted = false;
    int StartsGoal = Warm * 8;
    while (Base.GetTime() < 24. && !Base.IsDone())
    {
        Base.Step(Actions(Base, true));
        const bool Burning = std::any_of(A.Arsenal.Cycles.begin(), A.Arsenal.Cycles.end(), [](const auto& C) { return C.BurnLeft > 0.; });
        if (WarmObs.Starts >= StartsGoal)
            WarmPilot.WarmFire = false;
        if (WarmPilot.VisitedPad && !Burning && WarmObs.Starts >= StartsGoal && A.EnemySeenDirect[Base.GetTeamSize()] &&
            B.EnemySeenDirect[0] && Base.GetTime() >= A.EarliestVisualShot[Base.GetTeamSize()] &&
            Base.GetTime() - A.LastEnemySeenTime[Base.GetTeamSize()] < .35)
        {
            Admitted = true;
            break;
        }
    }
    if (!Admitted)
    {
        std::cerr << S.Name << " no_contact_or_burn_" << Warm << " walk=" << WarmPilot.VisitedPad << " starts=" << WarmObs.Starts << "\n";
        return;
    }
    S.Pad = A.Position;
    const double T0 = Base.GetTime();
    auto Initial = Base.DirectFireAt(A, Length2D(A.DelayedEnemyPos[Base.GetTeamSize()] - A.Position) * .01);
    Base.MatchObserver = nullptr;
    Base.PoptartHook = nullptr;
    if (std::getenv("HUNCHBACK_AUDIT_INPUTS"))
        AuditPilotInputs(Base, WarmPilot.History);
    for (Arm Mode : {Arm::Stock, Arm::Stand, Arm::Pocket, Arm::Cycle, Arm::History, Arm::Single})
    {
        auto Sim = Base;
        Outcome Out;
        Pilot P;
        P.S = S;
        P.Mode = Mode;
        P.Observer = &Out;
        P.Mobile = Mobile;
        P.History = WarmPilot.History;
        P.Trade.HeatGate = HeatGate;
        P.Trade.ReadyGate = ReadyGate;
        P.Trade.GuardRelocation = std::getenv("HUNCHBACK_RELOCATION_GUARD") != nullptr;
        P.StartTime = T0;
        P.WingStart = WingStart;
        P.WingEnd = WingEnd;
        P.PhaseSince = T0;
        P.HeatGate = HeatGate;
        P.ReadyGate = ReadyGate;
        Sim.MatchObserver = &Out;
        Sim.PoptartHook = &P;
        CanyonWingmate::FController Wingmate;
        std::array<CanyonWingmate::FEngagementIntent, kMaxMechs> Intent{};
        std::vector<FTacticalAction> Requests(Sim.GetMechs().size());
        std::vector<FTacticalAction*> Pointers;
        if (NativeIntent)
        {
            CanyonWingmate::FHeaderInfo Info;
            Info.TeamSize = 2;
            Info.Seed = Seed;
            Info.MatchSeconds = 600.;
            Info.Pilots = {"wingmate", "wingmate"};
            Wingmate.Configure(Sim, {true, true}, true, {}, {}, Info, {});
            P.Wingmate = Out.Wingmate = &Wingmate;
            for (auto& A : Requests)
                Pointers.push_back(&A);
            Sim.SetMatchSeconds(600.);
        }
        while (!Sim.IsDone() && Sim.GetTime() - T0 < Horizon - 1.e-8)
        {
            if (!NativeIntent)
            {
                Sim.Step(Actions(Sim, false));
                continue;
            }
            const double Now = Sim.GetTime();
            std::array<int, 2> Alive{};
            for (const auto& M : Sim.GetMechs())
            {
                if (!M.Alive())
                    continue;
                ++Alive[M.Team];
                Requests[M.Index] = Intent[M.Index].Decide(Sim, M.Index, Now);
                Wingmate.SetBaseIntent(M.Index, Intent[M.Index].Name, Requests[M.Index].MoveForward < 0.);
                Wingmate.Shape(M.Index, Requests[M.Index]);
            }
            Wingmate.SetMatch({600. - Now, Alive, Now});
            Sim.Step(Requests);
            Wingmate.Update(Sim.GetTime(), Pointers);
        }
        const auto& F = Sim.GetMechs()[0];
        std::cout << S.Name << ',' << S.Split << ',' << Seed << ',' << Warm << ',' << Enemy << ',' << int(Mode) << ',' << HeatGate << ','
                  << ReadyGate << ',' << Horizon << ',' << T0 << ',' << WarmObs.Starts << ',' << WarmObs.Dealt << ','
                  << Length2D(S.Pad - S.Cover) * .01 << ',' << Length2D(A.DelayedEnemyPos[Base.GetTeamSize()] - A.Position) * .01 << ','
                  << Outcome::Heat(A) << ',' << Initial.Ready / std::max(.001, Initial.Loaded) << ',' << Sim.GetTime() - T0 << ','
                  << Out.Dealt << ',' << Out.Taken << ',' << Out.Friendly << ',' << Out.Exposed << ',' << Out.Seen << ',' << Out.Starts
                  << ',' << Out.PersonalLegal << ',' << Out.MuzzleLane << ',' << Out.GroupFrames << ',' << Out.MaxSameFrame << ','
                  << Out.GroupMask << ',' << (Out.FirstStart < 0. ? -1. : Out.FirstStart - T0) << ',' << Out.BeamTime << ',' << Out.PeakHeat
                  << ',' << (P.Returns + P.Trade.Returns) << ',' << (P.Repeeks + P.Trade.Repeeks) << ',' << F.Alive() << ',' << Out.Air
                  << ',' << Length2D(F.Position - S.Cover) * .01 << ',' << Out.OpponentStarts << ',' << Out.LegalRayOnEnemy << ',' << Mobile
                  << ',' << P.Trade.Reason << ',' << Length2D(P.Trade.FiringPoint - P.Trade.Pocket) * .01 << ','
                  << (Out.FirstBank[0] > 0. && Out.FirstBank[1] > 0. ? std::abs(Out.FirstBank[0] - Out.FirstBank[1]) : -1.) << ',' << Wing
                  << ',' << Out.AllyHazard << ',' << Out.AllyBlocks << ',' << Out.FriendlyHits << ',' << Out.CoveredRecycle << ','
                  << NativeIntent << ',' << P.Assigned << ',' << P.Activated << ',' << WarmPilot.IncomingWarmFire << ',' << WarmObs.Taken
                  << ',' << (WarmObs.IncomingDamage.empty() ? -1. : T0 - WarmObs.IncomingDamage.back().first) << '\n';
    }
}
} // namespace
int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "sites.csv split seed warm [enemy [heatgate [readygate [horizon]]]]\n";
        return 2;
    }
    FCanyonMap Map;
    if (!Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin"))
        return 2;
    Map.Geometry = FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    if (!Map.Geometry)
        return 2;
    if (std::string(argv[1]) == "--survey")
    {
        const auto& R = GetCurated2017Roster();
        FCanyonArenaSim Sim(&Map, 99173, R);
        std::vector<int> Fits{Fit(R, "HBK-4P 8xML Partyback"), Fit(R, "JM6-DD 3xUAC5")};
        Sim.ResetMatch(1, true, &Fits);
        FRandom SurveyRng(argc > 2 ? std::stoull(argv[2]) : 9917303);
        std::vector<FVec> Used, Excluded;
        if (argc > 3)
        {
            std::ifstream Reserved(argv[3]);
            std::string Record;
            std::getline(Reserved, Record);
            while (std::getline(Reserved, Record))
            {
                std::replace(Record.begin(), Record.end(), ',', ' ');
                std::stringstream Cells(Record);
                std::string Name, Split;
                FVec P;
                Cells >> Name >> Split >> P.X >> P.Y;
                Excluded.push_back(P);
            }
        }
        std::cout << "site,split,sx,sy,tx,ty\n" << std::fixed << std::setprecision(4);
        for (int N = 0; N < 200000 && Used.size() < 36; ++N)
        {
            Site S;
            S.Cover = {SurveyRng.Range(-137000., 137000.), SurveyRng.Range(-137000., 137000.), 0.};
            S.Target = S.Cover + Direction(SurveyRng.Range(-180., 180.), 0.) * SurveyRng.Range(18500., 41000.);
            if (std::any_of(Used.begin(), Used.end(), [&](FVec P) { return Length2D(P - S.Cover) < 22000.; }) ||
                std::any_of(Excluded.begin(), Excluded.end(), [&](FVec P) { return Length2D(P - S.Cover) < 16500.; }))
                continue;
            if (!Survey(Sim, S))
                continue;
            Used.push_back(S.Cover);
            std::cout << (argc > 3 ? "fresh_" : "ground_") << std::setfill('0') << std::setw(2) << Used.size() << ','
                      << (Used.size() % 3 == 0 ? "test" : "train") << ',' << S.Cover.X << ',' << S.Cover.Y << ',' << S.Target.X << ','
                      << S.Target.Y << std::endl;
        }
        return Used.size() == 36 ? 0 : 1;
    }
    if (argc < 5)
        return 2;
    std::ifstream In(argv[1]);
    if (!In)
        return 2;
    std::cout
        << std::fixed << std::setprecision(4)
        << "site,split,seed,warm,enemy,arm,heatgate,readygate,horizon,start_t,warm_starts,warm_damage,step_m,range_m,heat,ready,elapsed,"
           "dealt,taken,friendly,exposed,seen,starts,personal_legal,muzzle_lane,group_frames,max_group,group_mask,first_s,beam_s,peak_heat,"
           "returns,repeeks,alive,air,end_distance_m,enemy_starts,ray_on_enemy,mobile,motor_exit,remembered_m,first_bank_gap_s,wing,ally_"
           "hazard_frames,ally_guard_frames,focal_friendly,covered_recycle_s,wingmate_intent,assigned_frames,activated,under_fire,warm_"
           "taken,last_hit_age\n";
    std::string Line;
    std::getline(In, Line);
    const auto R = GetCurated2017Roster();
    while (std::getline(In, Line))
    {
        std::replace(Line.begin(), Line.end(), ',', ' ');
        std::stringstream Row(Line);
        Site S;
        Row >> S.Name >> S.Split >> S.Cover.X >> S.Cover.Y >> S.Target.X >> S.Target.Y;
        if (S.Split == argv[2] || std::string(argv[2]) == "all")
            Run(Map, R, S, std::stoi(argv[3]), std::stoi(argv[4]), argc > 5 ? argv[5] : "JM6-DD 3xUAC5",
                argc > 6 ? std::stod(argv[6]) : .60, argc > 7 ? std::stod(argv[7]) : .50, argc > 8 ? std::stod(argv[8]) : 12.,
                argc > 9 && std::string(argv[9]) == "mobile", argc > 10 && std::string(argv[10]) == "wing");
    }
}
