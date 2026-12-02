// Matched 2v2 Victor ridge-choice trials (docs/experiments/victor-ridge-choice/README.md).
//
// A Victor (VTR-DS Gauss + 2 PPC) starts behind a surveyed ridge with a wingmate at a genuine firing position, facing a primary
// enemy and a second enemy placed on an overlapping lane. Each start is built once and copied, so its three alternatives - hold
// behind cover, one assisted ridge volley then drop, or drive forward to a ground firing point - begin from the same simulator
// state and the same seed substream and run for the same window. Every seat flies under normal FCanyonArenaSim::Step physics with
// Elite aim; enemies hold their spots and fire on their own perception. Factors crossed per site: side (the Victor on team 0 or
// 1), report (fresh spot or stale callout), wing duty (cover at its spot or withdraw), guns (ready or recycling), replicate.
//
// Build (Linux, from the repository root):
//   g++ -std=c++17 -O3 -march=native -pthread -Wall -Wextra -Werror -pedantic -ISource/MechPrototype -Itools/mech-ai
//       tools/mech-ai/victor_ridge_trials.cpp Source/MechPrototype/ChassisModel.cpp -o Saved/Training/bin/victor_ridge_trials
// Run:
//   Saved/Training/bin/victor_ridge_trials --sites=Saved/Training/victor-ridge-survey/smoke-sites.csv
//       --out=Saved/Training/victor-ridge-trials/smoke --reps=2 --window=10 --threads=16 --seed=20261126
//
// Outputs in --out: decisions.csv (one row per trial: identity, the Victor's own pre-commitment knowledge, window outcomes, score),
// ticks.csv (every 30 Hz frame of every trial), events.jsonl (emissions, hits, terrain strikes, peeks, arrivals, exposure changes),
// starts.csv (per-start audit and second-enemy placement) and summary.json. Sites marked split=test need --allow-test.

#include "CanyonPoptartAssist.h"
#include "CanyonTacticalGym.h"
#include "CanyonWingmate.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace CanyonAI2017;

namespace
{

// --- Options and inputs ---------------------------------------------------------------------------------------------------------

struct FOptions
{
    std::string Sites, Out, MapPath = "Content/CanyonAI/canyon_tactical_map.bin", GeometryPath = "Content/CanyonAI/canyon_geometry.bin";
    std::string Focal = "VTR-DS 2xPPC + Gauss", Wing = "LCT-1E 6xML Poker", Enemy = "AS7-S AC20 4xSRM6A 2xML", Enemy2;
    std::string Split = "train", SiteFilter;
    std::vector<int> Arms{0, 1, 2};
    int Reps = 2, Threads = 0;
    double Window = 10., FreshAge = 0.3, StaleAge = 6., StaleOffsetM = 20., RecycleSec = 2.5, ApexM = 11., MaxStepM = 34.;
    uint64_t Seed = 20261126ull;
    bool bCoordinated = false, bAirborneFallback = false, bPreferPrimary = false;
    bool bTicks = true, bEvents = true, bAllowTest = false, bNativeGate = true, bSelfTest = false, bKeepAuditFailures = false, bReleaseGuard = true;
};

struct FSite
{
    std::string Name, Split;
    FVec S{}, T{}, W{}, E2{};
    bool bE2 = false;
};

enum EArm { Hold = 0, Ridge = 1, Trade = 2 };
const char* ArmName(int A) { return A == Hold ? "hold" : A == Ridge ? "ridge" : "trade"; }

struct FCell
{
    int Site = 0, Side = 0, Report = 0, Duty = 0, Guns = 0, Rep = 0; // Report 0 fresh 1 stale; Duty 0 cover 1 withdraw; Guns 0 ready 1 recycling
};

uint64_t Mix(uint64_t X)
{
    X += 0x9e3779b97f4a7c15ull;
    X = (X ^ (X >> 30)) * 0xbf58476d1ce4e5b9ull;
    X = (X ^ (X >> 27)) * 0x94d049bb133111ebull;
    return X ^ (X >> 31);
}

uint64_t CellSeed(uint64_t Base, const std::string& Site, const FCell& C)
{
    uint64_t H = Mix(Base);
    for (const char Ch : Site) H = Mix(H ^ static_cast<unsigned char>(Ch));
    for (const int V : {C.Side, C.Report, C.Duty, C.Guns, C.Rep}) H = Mix(H ^ static_cast<uint64_t>(V + 1));
    return H;
}

bool ReadSites(const std::string& Path, std::vector<FSite>& Out, std::string& Error)
{
    std::ifstream In(Path);
    if (!In) { Error = "cannot open sites file " + Path; return false; }
    std::string Line;
    if (!std::getline(In, Line)) { Error = "empty sites file"; return false; }
    std::vector<std::string> Header;
    {
        std::stringstream SS(Line);
        std::string Cell;
        while (std::getline(SS, Cell, ',')) Header.push_back(Cell);
    }
    const auto Col = [&](const char* Name) {
        for (std::size_t I = 0; I < Header.size(); ++I) if (Header[I] == Name) return static_cast<int>(I);
        return -1;
    };
    const int Cs = Col("site"), Csp = Col("split"), Csx = Col("sx"), Csy = Col("sy"), Ctx = Col("tx"), Cty = Col("ty"), Cwx = Col("wx"),
              Cwy = Col("wy"), Cex = Col("ex"), Cey = Col("ey");
    if (Cs < 0 || Csp < 0 || Csx < 0 || Csy < 0 || Ctx < 0 || Cty < 0 || Cwx < 0 || Cwy < 0)
    {
        Error = "sites header must contain site,split,sx,sy,tx,ty,wx,wy (cm); optional ex,ey";
        return false;
    }
    int LineNo = 1;
    while (std::getline(In, Line))
    {
        ++LineNo;
        if (Line.empty() || Line[0] == '#') continue;
        std::vector<std::string> F;
        std::stringstream SS(Line);
        std::string Cell;
        while (std::getline(SS, Cell, ',')) F.push_back(Cell);
        const auto Num = [&](int C, double& V) {
            if (C < 0 || C >= static_cast<int>(F.size()) || F[static_cast<std::size_t>(C)].empty()) return false;
            char* End = nullptr;
            V = std::strtod(F[static_cast<std::size_t>(C)].c_str(), &End);
            return End && *End == '\0' && std::isfinite(V);
        };
        FSite S;
        if (Cs >= static_cast<int>(F.size()) || Csp >= static_cast<int>(F.size())) { Error = "short row at line " + std::to_string(LineNo); return false; }
        S.Name = F[static_cast<std::size_t>(Cs)];
        S.Split = F[static_cast<std::size_t>(Csp)];
        if (!Num(Csx, S.S.X) || !Num(Csy, S.S.Y) || !Num(Ctx, S.T.X) || !Num(Cty, S.T.Y) || !Num(Cwx, S.W.X) || !Num(Cwy, S.W.Y))
        {
            Error = "bad number at line " + std::to_string(LineNo);
            return false;
        }
        S.bE2 = Num(Cex, S.E2.X) && Num(Cey, S.E2.Y);
        Out.push_back(S);
    }
    return true;
}

// --- Small geometry and state helpers ---------------------------------------------------------------------------------------------

FVec Floor(const FCanyonMap& Map, FVec P) { return {P.X, P.Y, Map.FloorHeightCm(P.X, P.Y)}; }

double TotalHp(const FCanyonMech& M)
{
    double Sum = 0.;
    for (const auto& Region : M.Damage.GetAllHealth()) Sum += static_cast<double>(Region.Armor) + static_cast<double>(Region.Structure);
    return Sum;
}

bool IsPrecision(TimberWolf::EWeapon W)
{
    const auto& Def = TimberWolf::WeaponDefinition(W);
    return Def.IsPPC() || Def.Projectile.Charge > 0.;
}
bool IsGauss(TimberWolf::EWeapon W) { return TimberWolf::WeaponDefinition(W).Projectile.Charge > 0.; }

uint64_t PrecisionMask(const FCanyonMech& M, bool bGaussOnly = false)
{
    uint64_t Mask = 0;
    for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        if (const auto W = M.Arsenal.MountedWeapon(Mt); W && IsPrecision(*W) && (!bGaussOnly || IsGauss(*W))) Mask |= uint64_t{1} << Mt;
    return Mask;
}

void PlaceMech(const FCanyonMap& Map, FCanyonMech& M, FVec XY, double YawDeg)
{
    M.Position = Floor(Map, XY);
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
        M.SelectedEnemyIdx = M.SharedSelection = M.NavigationContact = M.LockedEnemyIdx = M.IntentVictim = -1;
        M.EnemySeenDirect.fill(false);
        M.EnemySpottedByAlly.fill(false);
        M.SensorContact.fill(false);
        M.LastTrackFromCallout.fill(false);
        M.LastEnemySeenTime.fill(-100.);
        M.DelayedEnemyPos = {};
        M.DelayedEnemyVel = {};
        M.Scans = {};
        M.MissileLockFraction = 0.;
        M.SteadyLineSeconds = 0.;
    }
}

bool SeesHullOrCockpit(const FCanyonMap& Map, FVec Eye, const FCanyonMech& Target)
{
    return Map.HasLineOfSight(Eye, Target.RegionCenter(ERegion::Hull)) || Map.HasLineOfSight(Eye, Target.RegionCenter(ERegion::Cockpit));
}

// --- Seats, start information --------------------------------------------------------------------------------------------------

struct FSeats
{
    int Focal = 0, Wing = 1, Prim = 2, Second = 3;
};
FSeats SeatsFor(int Side) { return Side == 0 ? FSeats{0, 1, 2, 3} : FSeats{2, 3, 0, 1}; }

// What the Victor knows at commitment, plus the start audit. Identical for every arm of a start.
struct FStartInfo
{
    std::string StartId;
    uint64_t Seed = 0;
    FSeats Seats;
    FVec E2{};
    bool bE2Lane = false;
    // audit (referee)
    bool bCoverOk = false, bWingLos = false, bApexLane = false;
    // the Victor's own knowledge
    double ContactAge = -1., RangeM = -1., DzM = 0., BearingDeg = 0.;
    std::string ContactSource;
    double GaussReady = 0., PpcReady = 0., GunsReady = 0., Heat = 0., Fuel = 0., Hull = 1.;
    double EstRiseM = -1., EstRiseFirstM = -1., AssistRiseM = -1.;
    int EstRiseMounts = 0, GroundLaneMounts = 0, EyeCovered = 0, AssistPeekOk = 0;
    double TradeStepM = -1.;
    int TradeStepLanes = 0;
    FVec TradeGoal{};
    bool bTradeGoal = false;
    FVec TradeFallback{};
    double WingRangeM = -1.;
    int WingSeesTarget = 0, KnownEnemies = 0, UnaccountedEnemies = 0;
    FVec WingGoal{};
    bool bWingGoal = false;
    double WingGoalM = -1.;
};

struct FBuilds
{
    int Focal = -1, Wing = -1, Enemy = -1, Enemy2 = -1;
};

int RosterIndex(const std::string& Name)
{
    const auto& Roster = GetCurated2017Roster();
    for (int I = 0; I < static_cast<int>(Roster.size()); ++I)
        if (Name == Roster[static_cast<std::size_t>(I)].Name) return I;
    return -1;
}

// Second enemy: nearest walkable spot 15-40 m from the primary that, under the gym's sight rule (cockpit view toward the Victor plus
// terrain line of sight), sees the Victor's hull at the ridge apex but neither its hull nor cockpit standing at its start.
bool PlaceSecond(const FCanyonMap& Map, FCanyonMech& E2, const FCanyonMech& Focal, FVec T, double ApexCm, FVec& Out)
{
    FCanyonMech Apex = Focal;
    Apex.Position.Z += ApexCm;
    const FVec ApexHull = Apex.RegionCenter(ERegion::Hull);
    const FVec Saved = E2.Position;
    const double SavedYaw = E2.LegYaw;
    bool bFound = false;
    for (const double R : {1500., 2000., 2500., 3000., 3500., 4000.})
    {
        for (int K = 0; K < 24 && !bFound; ++K)
        {
            FVec P = T + Direction(K * 15., 0.) * R;
            if (!Map.IsWalkable(P.X, P.Y)) continue;
            P = Floor(Map, P);
            E2.Position = P;
            E2.LegYaw = YawOf(Focal.Position - P);
            const FVec Eye = E2.Eye();
            const FCanyonCockpitView View(E2.LegYaw, 0.);
            if (!View.Contains(ApexHull - Eye) || !Map.HasLineOfSight(Eye, ApexHull)) continue;
            if (SeesHullOrCockpit(Map, Eye, Focal)) continue;
            Out = P;
            bFound = true;
        }
        if (bFound) break;
    }
    E2.Position = Saved;
    E2.LegYaw = SavedYaw;
    return bFound;
}

// Builds a start in Sim (freshly constructed with the cell seed). Returns false with a reason when the site cannot be staged.
bool BuildStart(FCanyonArenaSim& Sim, const FCanyonMap& Map, const FOptions& O, const FBuilds& B, const FSite& Site, const FCell& C,
                FStartInfo& Info, std::string& Why)
{
    Info.Seats = SeatsFor(C.Side);
    const FSeats& St = Info.Seats;
    std::vector<int> Fits(4);
    Fits[static_cast<std::size_t>(St.Focal)] = B.Focal;
    Fits[static_cast<std::size_t>(St.Wing)] = B.Wing;
    Fits[static_cast<std::size_t>(St.Prim)] = B.Enemy;
    Fits[static_cast<std::size_t>(St.Second)] = B.Enemy2;
    Sim.ResetMatch(2, true, &Fits, MechBot::FSkill::Elite());
    const auto Elite = MechBot::FSkill::Elite();
    for (const auto& M : Sim.GetMechs())
        if (M.Skill.ReactionTime != Elite.ReactionTime || M.Skill.AimNoiseDeg != Elite.AimNoiseDeg || M.Skill.LeadError != Elite.LeadError ||
            M.Skill.FireTolerance != Elite.FireTolerance)
        {
            Why = "a seat is not Elite";
            return false;
        }
    Sim.TacticsV2 = {false, false};
    for (int T = 0; T < 2; ++T) Sim.Doctrine[static_cast<std::size_t>(T)].bNativePrecisionGate = O.bNativeGate;
    ClearSensors(Sim);
    auto& Mechs = Sim.GetMechsMutable();
    auto& F = Mechs[static_cast<std::size_t>(St.Focal)];
    auto& W = Mechs[static_cast<std::size_t>(St.Wing)];
    auto& P = Mechs[static_cast<std::size_t>(St.Prim)];
    auto& E2 = Mechs[static_cast<std::size_t>(St.Second)];
    const FVec S = Floor(Map, Site.S), T = Floor(Map, Site.T), Wp = Floor(Map, Site.W);
    // The report both team pilots hold on the primary. Fresh: where it stands. Stale: 20 m to one side (it has moved since).
    FVec Reported = T;
    if (C.Report == 1)
    {
        const double Sign = (Info.Seed >> 7) & 1u ? 1. : -1.;
        const FVec Off = Direction(YawOf(S - T) + 90. * Sign, 0.) * (O.StaleOffsetM * 100.);
        Reported = Floor(Map, Map.FindNearestWalkable(T.X + Off.X, T.Y + Off.Y));
    }
    PlaceMech(Map, F, S, YawOf(Reported - S));
    PlaceMech(Map, P, T, YawOf(S - T));
    PlaceMech(Map, W, Wp, C.Report == 0 ? YawOf(Reported - Wp) : YawOf(Wp - Reported)); // stale: the wingmate looked away since
    FVec E2At = Site.bE2 ? Floor(Map, Site.E2) : FVec{};
    Info.bE2Lane = Site.bE2 ? true : PlaceSecond(Map, E2, F, T, O.ApexM * 100., E2At);
    if (!Site.bE2 && !Info.bE2Lane)
    {
        // No verified overlapping lane: stand 25 m to the primary's side, flagged e2_lane=0.
        const FVec Side = Direction(YawOf(S - T) + 90., 0.);
        E2At = Floor(Map, Map.FindNearestWalkable(T.X + Side.X * 2500., T.Y + Side.Y * 2500.));
    }
    PlaceMech(Map, E2, E2At, YawOf(S - E2At));
    Info.E2 = E2At;
    Sim.SetMatchSeconds(Sim.GetTime() + O.Window);
    const double Now = Sim.GetTime();

    // Audit (referee geometry, recorded only).
    Info.bCoverOk = !SeesHullOrCockpit(Map, P.Eye(), F) && !Map.HasLineOfSight(F.Eye(), P.RegionCenter(ERegion::Hull));
    Info.bWingLos = Map.HasLineOfSight(W.Eye(), P.RegionCenter(ERegion::Hull));
    {
        bool bLane = false;
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
            if (const auto Wp2 = F.Arsenal.MountedWeapon(Mt); Wp2 && IsPrecision(*Wp2))
                bLane |= Map.HasLineOfSight(F.MuzzleOrigin(Mt) + FVec{0., 0., O.ApexM * 100.}, P.RegionCenter(ERegion::Hull));
        Info.bApexLane = bLane;
    }
    // The wingmate's sightline is required only when it is spotting now (fresh); a stale wingmate looking away may lack it by design.
    const bool bNeedWingLos = C.Report == 0;
    if (!O.bKeepAuditFailures && (!Info.bCoverOk || (bNeedWingLos && !Info.bWingLos) || !Info.bApexLane))
    {
        Why = std::string("audit") + (Info.bCoverOk ? "" : ":cover") + (bNeedWingLos && !Info.bWingLos ? ":wing_los" : "") +
              (Info.bApexLane ? "" : ":apex_lane");
        return false;
    }

    // Reports. Fresh: the wingmate spots the primary now; the Victor's track is 0.3 s old at the true position. Stale: a 6 s old
    // callout, reported 20 m to one side of where the primary actually stands; the wingmate's own track is as old and it faces away.
    const std::size_t Pi = static_cast<std::size_t>(St.Prim);
    if (C.Report == 0)
    {
        F.DelayedEnemyPos[Pi] = P.Position;
        F.LastEnemySeenTime[Pi] = Now - O.FreshAge;
        F.LastTrackFromCallout[Pi] = false;
        F.EnemySpottedByAlly[Pi] = true;
        F.SelectedEnemyIdx = St.Prim;
        W.DelayedEnemyPos[Pi] = P.Position;
        W.LastEnemySeenTime[Pi] = Now;
        W.EnemySeenDirect[Pi] = true;
        W.SensorContact[Pi] = true;
        W.SelectedEnemyIdx = W.SharedSelection = St.Prim;
    }
    else
    {
        F.DelayedEnemyPos[Pi] = Reported;
        F.LastEnemySeenTime[Pi] = Now - O.StaleAge;
        F.LastTrackFromCallout[Pi] = true;
        W.DelayedEnemyPos[Pi] = Reported;
        W.LastEnemySeenTime[Pi] = Now - O.StaleAge;
    }

    // Guns: recycling puts the Gauss and both PPCs 2.5 s from ready.
    const uint64_t Prec = PrecisionMask(F);
    if (C.Guns == 1)
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
            if (Prec & (uint64_t{1} << Mt))
            {
                F.Arsenal.Cycles[static_cast<std::size_t>(Mt)].ReadyAt = F.Arsenal.Time + O.RecycleSec;
                F.Arsenal.Cycles[static_cast<std::size_t>(Mt)].CycleLength = O.RecycleSec;
            }

    // --- The Victor's own pre-commitment knowledge ---
    Info.ContactAge = Now - F.LastEnemySeenTime[Pi];
    Info.ContactSource = F.LastTrackFromCallout[Pi] ? "callout" : "spot";
    const FVec Rep = F.DelayedEnemyPos[Pi];
    Info.RangeM = Length(Rep - F.Eye()) * 0.01;
    Info.DzM = (Rep.Z - F.Position.Z) * 0.01;
    Info.BearingDeg = DeltaAngle(F.LegYaw, YawOf(Rep - F.Position));
    for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
    {
        const auto Wp2 = F.Arsenal.MountedWeapon(Mt);
        if (!Wp2 || !IsPrecision(*Wp2)) continue;
        const double In = std::max(0., F.Arsenal.Cycles[static_cast<std::size_t>(Mt)].ReadyAt - F.Arsenal.Time);
        (IsGauss(*Wp2) ? Info.GaussReady : Info.PpcReady) = std::max(IsGauss(*Wp2) ? Info.GaussReady : Info.PpcReady, In);
    }
    Info.GunsReady = std::max(Info.GaussReady, Info.PpcReady);
    Info.Heat = F.Arsenal.Heat / std::max(1., F.HeatSinks().Capacity);
    Info.Fuel = F.JetFuel;
    Info.Hull = F.Damage.GetStructureFraction(ERegion::Hull);
    const FVec Known = FCanyonPoptartAssist::KnownTargetPoint(Sim, F, St.Prim);
    {
        // The assist's own launch survey (also gated on gun readiness and heat), and a geometry-only estimate: the smallest rise, in
        // 25 cm steps up to the assist's 15.5 m ceiling, at which the first / every precision muzzle has a terrain lane to the report.
        FCanyonPoptartAssist Survey;
        Survey.Enabled = {true, true};
        const auto R = Survey.SurveyRidge(Sim, F, St.Prim, 1, Known);
        Info.AssistPeekOk = R.bReachable && !R.bGroundClear && R.NeededRiseCm > 0. ? 1 : 0;
        Info.AssistRiseM = Info.AssistPeekOk ? R.NeededRiseCm * 0.01 : -1.;
        const double Ceiling = Survey.Config.MaxSurveyRiseCm;
        for (double Rise = 0.; Rise <= Ceiling + 1. && Info.EstRiseM < 0.; Rise += 25.)
        {
            int Clear = 0, Total = 0;
            for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
                if (Prec & (uint64_t{1} << Mt))
                {
                    ++Total;
                    Clear += Map.HasLineOfSight(F.MuzzleOrigin(Mt) + FVec{0., 0., Rise}, Known) ? 1 : 0;
                }
            if (Clear > 0 && Info.EstRiseFirstM < 0.) Info.EstRiseFirstM = Rise * 0.01;
            Info.EstRiseMounts = std::max(Info.EstRiseMounts, Clear);
            if (Total > 0 && Clear == Total) Info.EstRiseM = Rise * 0.01;
        }
    }
    for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        if (Prec & (uint64_t{1} << Mt)) Info.GroundLaneMounts += Map.HasLineOfSight(F.MuzzleOrigin(Mt), Known) ? 1 : 0;
    const double EyeH = F.Eye().Z - F.Position.Z;
    Info.EyeCovered = Map.HasLineOfSight(Rep + FVec{0., 0., EyeH}, F.Eye()) ? 0 : 1;
    // Trade: the nearest walkable point (straight toward the report, then around the crest) within 34 m with a precision lane.
    const double Bearing = YawOf(Rep - F.Position);
    for (double D = 400.; D <= O.MaxStepM * 100. + 1. && !Info.bTradeGoal; D += 200.)
        for (const double Off : {0., 15., -15., 30., -30., 45., -45., 60., -60.})
        {
            const FVec Want = F.Position + Direction(Bearing + Off, 0.) * D;
            if (!Map.IsWalkable(Want.X, Want.Y)) continue;
            const FVec At = Floor(Map, Want);
            if (!Map.IsWalkLineClear(F.Position, At, 230.)) continue;
            int Lanes = 0;
            for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
                if (Prec & (uint64_t{1} << Mt)) Lanes += Map.HasLineOfSight(At + (F.MuzzleOrigin(Mt) - F.Position), Known) ? 1 : 0;
            if (Lanes <= 0) continue;
            Info.bTradeGoal = true;
            Info.TradeGoal = At;
            Info.TradeStepM = D * 0.01;
            Info.TradeStepLanes = Lanes;
            break;
        }
    Info.TradeFallback = Floor(Map, Map.FindNearestWalkable(F.Position.X + Direction(Bearing, 0.).X * O.MaxStepM * 100.,
                                                             F.Position.Y + Direction(Bearing, 0.).Y * O.MaxStepM * 100.));
    Info.WingRangeM = Length2D(W.Position - F.Position) * 0.01;  // allied positions travel on the radio
    Info.WingSeesTarget = W.EnemySeenDirect[Pi] ? 1 : 0;        // the wingmate's own sight, reported on the radio
    for (const auto& M : Mechs)
        if (M.Team != F.Team && Now - F.LastEnemySeenTime[static_cast<std::size_t>(M.Index)] <= 8.) ++Info.KnownEnemies;
    Info.UnaccountedEnemies = 2 - Info.KnownEnemies;
    // Withdraw goal: about 60 m from the wingmate's spot, directly away from its own report of the primary, on a straight walk.
    // Shorter (down to 15 m) or lateral walks count only when they open at least half the walk in distance from the report.
    const FVec WingReport = W.DelayedEnemyPos[Pi];
    const double Away = YawOf(Wp - WingReport);
    for (const double D : {6000., 4500., 3000., 2500., 2000., 1500.})
    {
        for (const double Off : {0., 20., -20., 40., -40., 60., -60., 80., -80.})
        {
            const FVec Want = Wp + Direction(Away + Off, 0.) * D;
            if (!Map.IsWalkable(Want.X, Want.Y)) continue;
            const FVec At = Floor(Map, Want);
            if (!Map.IsWalkLineClear(Wp, At, 230.)) continue;
            if (Length2D(At - WingReport) - Length2D(Wp - WingReport) < 0.5 * D) continue;
            Info.WingGoal = At;
            Info.bWingGoal = true;
            Info.WingGoalM = D * 0.01;
            break;
        }
        if (Info.bWingGoal) break;
    }
    if (C.Duty == 1 && !Info.bWingGoal) { Why = "no walkable withdrawal goal"; return false; }
    return true;
}

// --- Per-trial hook: executes the arm and the fixed wing duty; enemies hold ----------------------------------------------------

struct FTrialLog
{
    std::string TrialId;
    std::string Ticks, Events;
    bool bTicks = true, bEvents = true;
    void Event(double T, int Frame, const std::string& Body)
    {
        if (!bEvents) return;
        char Head[160];
        std::snprintf(Head, sizeof(Head), "{\"trial\":\"%s\",\"t\":%.4f,\"frame\":%d,", TrialId.c_str(), T, Frame);
        Events += Head;
        Events += Body;
        Events += "}\n";
    }
};

float SteerTo(const FCanyonMech& M, FVec Goal) { return static_cast<float>(std::clamp(DeltaAngle(M.LegYaw, YawOf(Goal - M.Position)) / 20., -1., 1.)); }

// Release authorization for the Victor in every arm: weapons release only at its selected target while it sees it directly and its
// reaction delay since that sight has passed. Until then a charging Gauss is held (precharge behind cover is legal) and every other
// press is withheld.
bool Authorized(const FCanyonArenaSim& Sim, const FCanyonMech& M)
{
    const int T = M.SelectedEnemyIdx;
    return T >= 0 && T < static_cast<int>(Sim.GetMechs().size()) && M.EnemySeenDirect[static_cast<std::size_t>(T)] &&
           Sim.GetTime() >= M.EarliestVisualShot[static_cast<std::size_t>(T)];
}

void GuardRelease(const FCanyonArenaSim& Sim, const FCanyonMech& M, MechBot::FCommand& Cmd)
{
    if (Authorized(Sim, M)) return;
    unsigned GaussHold = 0;
    for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
    {
        const auto W = M.Arsenal.MountedWeapon(Mt);
        if (!W || !IsGauss(*W)) continue;
        const unsigned Groups = M.Arsenal.Groups.Members[static_cast<std::size_t>(Mt)];
        if (M.Arsenal.Cycles[static_cast<std::size_t>(Mt)].ChargeStart >= 0. || (Cmd.Trigger & Groups)) GaussHold |= Groups;
        Cmd.ChargedReleaseMounts &= ~(uint64_t{1} << Mt);
    }
    Cmd.Trigger &= GaussHold;
    Cmd.TappedGroups = 0;
    Cmd.bReleasePrecisionVolley = false;
}

struct FTrialHook : public FCanyonPoptartHook
{
    int Arm = Hold, Duty = 0;
    bool bGuard = true;
    FSeats Seats;
    const FStartInfo* Info = nullptr;
    FCanyonPoptartAssist Assist;
    CanyonWingmate::FController* Coordinator = nullptr;
    bool bPreferPrimary = false;
    int PreferredAirborneTarget(int Seat) const override
    {
        return bPreferPrimary && Coordinator ? Coordinator->AirborneRidgeTarget(Seat) : -1;
    }
    bool bLiftStarted = false, bLoggedEnd = false;
    FTrialLog* Log = nullptr;
    const int* Frame = nullptr;
    bool bWasPeeking = false, bPeekDone = false;
    int Peeks = 0;
    bool bTradeArrived = false, bWingArrived = false;
    double TradeArriveT = -1.;

    bool Drive(const FCanyonMech& M, MechBot::FCommand& Cmd, FVec Goal, double Arrive)
    {
        const double D = Length2D(Goal - M.Position);
        if (D <= Arrive) { Cmd.Drive = 0.f; return true; }
        const double Err = DeltaAngle(M.LegYaw, YawOf(Goal - M.Position));
        Cmd.Steer = static_cast<float>(std::clamp(Err / 20., -1., 1.));
        Cmd.Drive = static_cast<float>(0.9 * std::clamp(D / 800., 0.3, 1.) * std::clamp((70. - std::abs(Err)) / 45., 0., 1.));
        return false;
    }

    void RefineTracedCommand(const FCanyonArenaSim& Sim, FCanyonMech& Self, const FTacticalAction& Act, MechBot::FCommand& Cmd,
                             const FCanyonFireTrace& Trace, double Dt) override
    {
        const double Now = Sim.GetTime();
        const int F = Frame ? *Frame : 0;
        const std::size_t Pi = static_cast<std::size_t>(Seats.Prim);
        Cmd.bJets = false;
        if (Self.Index == Seats.Focal)
        {
            const FVec Report = Self.DelayedEnemyPos[Pi];
            Cmd.Drive = 0.f;
            Cmd.Steer = SteerTo(Self, Report);
            if (Arm == Ridge && Coordinator)
            {
                Coordinator->CoordinateVolley(Self.Index, Cmd, Trace, Now);
                if (const char* End = Coordinator->AssignedRidgeEndReason(Self.Index); End && !bLoggedEnd)
                {
                    Log->Event(Now, F + 1, std::string("\"k\":\"ridge_end\",\"reason\":\"") + End + "\"");
                    bLoggedEnd = true;
                }
                if (Cmd.bJets && !bLiftStarted) { ++Peeks; bLiftStarted = true; }
            }
            else if (Arm == Ridge)
            {
                auto& St = Assist.Seats[static_cast<std::size_t>(Self.Index)];
                if (bPeekDone) St.NextPeekAt = 1.e9; // one attempt, then hold in cover
                Assist.RefineCommand(Sim, Self, Act, Cmd, Dt);
                if (St.bPeeking && !bWasPeeking)
                {
                    ++Peeks;
                    char B[160];
                    std::snprintf(B, sizeof(B), "\"k\":\"peek_start\",\"rise_m\":%.2f", St.TargetRiseCm * 0.01);
                    if (Log) Log->Event(Now, F, B);
                }
                if (!St.bPeeking && bWasPeeking)
                {
                    bPeekDone = true;
                    char B[160];
                    std::snprintf(B, sizeof(B), "\"k\":\"peek_end\",\"released\":%d", St.FirstReleaseAt >= 0. ? 1 : 0);
                    if (Log) Log->Event(Now, F, B);
                }
                bWasPeeking = St.bPeeking;
            }
            else if (Arm == Trade)
            {
                const FVec Goal = Info->bTradeGoal ? Info->TradeGoal : Info->TradeFallback;
                if (!bTradeArrived && Drive(Self, Cmd, Goal, 150.))
                {
                    bTradeArrived = true;
                    TradeArriveT = Now;
                    if (Log) Log->Event(Now, F, std::string("\"k\":\"arrive\",\"who\":\"focal\",\"verified\":") + (Info->bTradeGoal ? "1" : "0"));
                }
                if (bTradeArrived) { Cmd.Drive = 0.f; Cmd.Steer = SteerTo(Self, Report); }
            }
            if (bGuard) GuardRelease(Sim, Self, Cmd);
        }
        else if (Self.Index == Seats.Wing)
        {
            const FVec Report = Self.DelayedEnemyPos[Pi];
            Cmd.Drive = 0.f;
            if (Duty == 0) Cmd.Steer = SteerTo(Self, Report);
            else if (!bWingArrived && Drive(Self, Cmd, Info->WingGoal, 300.))
            {
                bWingArrived = true;
                if (Log) Log->Event(Now, F, "\"k\":\"arrive\",\"who\":\"wing\"");
            }
            else if (bWingArrived) Cmd.Steer = 0.f;
        }
        else
        {
            Cmd.Drive = 0.f; // enemies hold their spots; the command layer turns, aims and fires on their own perception
        }
    }
};

// --- Per-trial observer --------------------------------------------------------------------------------------------------------

struct FOutcome
{
    double DmgDealt = 0., DmgPrim = 0., DmgSecond = 0., DmgTaken = 0., DmgTakenFF = 0., WingTaken = 0., WingDealt = 0., FocalFF = 0.;
    int Takeoffs = 0, ShotExposed = 0, UnauthReleases = 0, SecondTargetBolts = 0, GaussCancels = 0;
    double LastReleaseT = -1.;
    double ExposedS = 0., SeenS = 0., FirstExposedT = -1.;
    int PrecBolts = 0, AirPrecBolts = 0, ClippedBolts = 0, AlphaFrames = 0;
    double FirstAlphaT = -1.;
    int EndExposed = 0, CoveredReturn = 0;
    double ReturnS = -1., CoveredPrechargeS = 0., FirstReleaseT = -1.;
    double AirS = 0., PeakRiseM = 0., MovedM = 0., EndOffsetM = 0., WingMovedM = 0., WingEndDistM = 0.;
    int FocalAlive = 1, WingAlive = 1, EnemiesAlive = 2;
};

struct FTrialObserver : public FCanyonMatchObserver
{
    FSeats Seats;
    FTrialLog* Log = nullptr;
    FOutcome Out;
    int Frame = 0;
    uint64_t AllPrec = 0, Gauss = 0, FrameMask = 0;
    int MaskFrame = -1;
    double FrameT = 0.;
    bool bWasExposed = false, bPrimed = false, bWasGrounded = true, bEverExposed = false;
    const char* LastGate = "";
    int LastTarget = -1;
    std::array<double, Armory::SocketCount> PrevCharge{}, PrevEmission{};
    double RunStart = -1.;
    FVec FocalStart{}, WingStart{}, LastFocal{}, LastWing{};
    std::array<FVec, Armory::SocketCount> ReleaseEye{};

    void Prime(const FCanyonArenaSim& Sim)
    {
        const auto& F = Sim.GetMechs()[static_cast<std::size_t>(Seats.Focal)];
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        {
            PrevCharge[static_cast<std::size_t>(Mt)] = F.Arsenal.Cycles[static_cast<std::size_t>(Mt)].ChargeStart;
            PrevEmission[static_cast<std::size_t>(Mt)] = F.Arsenal.Cycles[static_cast<std::size_t>(Mt)].LastEmission;
        }
        AllPrec = PrecisionMask(F);
        Gauss = PrecisionMask(F, true);
        FocalStart = LastFocal = F.Position;
        WingStart = LastWing = Sim.GetMechs()[static_cast<std::size_t>(Seats.Wing)].Position;
        bPrimed = true;
    }

    void CloseFrame()
    {
        if (MaskFrame < 0) return;
        if (AllPrec && (FrameMask & AllPrec) == AllPrec)
        {
            ++Out.AlphaFrames;
            if (Out.FirstAlphaT < 0.) Out.FirstAlphaT = FrameT;
            if (Log) Log->Event(FrameT, MaskFrame, "\"k\":\"alpha\"");
        }
        FrameMask = 0;
        MaskFrame = -1;
    }

    int LastVolleyInputs = -1;
    int LastVolleyTarget = -1;
    void OnCommand(const FCanyonArenaSim& Sim, const FCanyonMech& M, const FCanyonFireTrace& Trace,
                   const FTacticalAction&, const MechBot::FCommand& Cmd) override
    {
        if (M.Index != Seats.Focal) return;
        LastGate = Trace.Gate ? Trace.Gate : "";
        LastTarget = Trace.Target;
        if (!Log || !Log->bEvents) return;
        const bool Seen = LastTarget >= 0 && M.EnemySeenDirect[LastTarget];
        const bool Reacted = Seen && Sim.GetTime() >= M.EarliestVisualShot[LastTarget];
        bool Lanes = Seen, Charged = Gauss != 0, PpcsReady = true;
        const auto Online = M.OnlineMounts();
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        {
            const uint64_t Bit = uint64_t{1} << Mt;
            if (!(AllPrec & Bit)) continue;
            if (Gauss & Bit) Charged &= M.Arsenal.Cycles[Mt].bAtFullCharge;
            else PpcsReady &= Online[Mt] && M.Arsenal.CanStart(Mt, Online);
            if (Lanes)
            {
                const auto& Enemy = Sim.GetMechs()[LastTarget];
                const auto From = M.MuzzleOrigin(Mt);
                Lanes = Sim.GetMap().HasLineOfSight(From, Enemy.RegionCenter(ERegion::Hull)) ||
                        Sim.GetMap().HasLineOfSight(From, Enemy.RegionCenter(ERegion::Cockpit));
            }
        }
        const int State = Seen | (Reacted << 1) | (Lanes << 2) | (Charged << 3) | (PpcsReady << 4) |
                          (Cmd.bReleasePrecisionVolley << 5);
        if (State != LastVolleyInputs || LastTarget != LastVolleyTarget)
        {
            char Data[245];
            std::snprintf(Data, sizeof(Data),
                          "\"k\":\"volley_inputs\",\"target\":%d,\"seen\":%d,\"reacted\":%d,\"all_lanes\":%d,"
                          "\"charged\":%d,\"ppcs_ready\":%d,\"release_command\":%d",
                          LastTarget, Seen, Reacted, Lanes, Charged, PpcsReady, Cmd.bReleasePrecisionVolley);
            Log->Event(Sim.GetTime(), Frame + 1, Data);
            LastVolleyInputs = State;
            LastVolleyTarget = LastTarget;
        }
    }

    void OnPrecisionVolleyGate(const FCanyonMech& M, bool AllClear, double Time) override
    {
        if (M.Index == Seats.Focal && Log)
            Log->Event(Time, Frame, AllClear ? "\"k\":\"volley_gate\",\"pass\":1" : "\"k\":\"volley_gate\",\"pass\":0");
    }

    void AfterMovement(const FCanyonArenaSim& Sim, double Now) override
    {
        CloseFrame();
        ++Frame;
        const double Dt = FCanyonArenaSim::PhysicsDt;
        const auto& Map = Sim.GetMap();
        const auto& Mechs = Sim.GetMechs();
        const auto& F = Mechs[static_cast<std::size_t>(Seats.Focal)];
        const auto& W = Mechs[static_cast<std::size_t>(Seats.Wing)];
        bool bExposed = false, bSeen = false;
        if (F.Alive())
            for (const int E : {Seats.Prim, Seats.Second})
            {
                const auto& En = Mechs[static_cast<std::size_t>(E)];
                if (!En.Alive()) continue;
                bExposed |= SeesHullOrCockpit(Map, En.Eye(), F);
                bSeen |= En.EnemySeenDirect[static_cast<std::size_t>(Seats.Focal)];
            }
        if (bExposed)
        {
            Out.ExposedS += Dt;
            if (Out.FirstExposedT < 0.) Out.FirstExposedT = Now;
            bEverExposed = true;
        }
        if (bWasGrounded && !F.bGrounded) ++Out.Takeoffs;
        bWasGrounded = F.bGrounded;
        if (bSeen) Out.SeenS += Dt;
        if (bExposed != bWasExposed && Log) Log->Event(Now, Frame, bExposed ? "\"k\":\"exposed\"" : "\"k\":\"covered\"");
        bWasExposed = bExposed;
        const double Rise = std::max(0., F.Position.Z - Map.FloorHeightCm(F.Position.X, F.Position.Y));
        if (!F.bGrounded) Out.AirS += Dt;
        Out.PeakRiseM = std::max(Out.PeakRiseM, Rise * 0.01);
        Out.MovedM += Length2D(F.Position - LastFocal) * 0.01;
        Out.WingMovedM += Length2D(W.Position - LastWing) * 0.01;
        LastFocal = F.Position;
        LastWing = W.Position;
        bool bCharging = false;
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        {
            if (!(Gauss & (uint64_t{1} << Mt))) continue;
            const auto& Cy = F.Arsenal.Cycles[static_cast<std::size_t>(Mt)];
            if (Cy.ChargeStart >= 0.) bCharging = true;
            // A charge that ended without a release was cancelled (released early, held too long, or lost power).
            if (PrevCharge[static_cast<std::size_t>(Mt)] >= 0. && Cy.ChargeStart < 0. && Cy.LastEmission == PrevEmission[static_cast<std::size_t>(Mt)])
            {
                ++Out.GaussCancels;
                if (Log) Log->Event(Now, Frame, "\"k\":\"gauss_cancel\",\"mount\":" + std::to_string(Mt));
            }
            PrevCharge[static_cast<std::size_t>(Mt)] = Cy.ChargeStart;
            PrevEmission[static_cast<std::size_t>(Mt)] = Cy.LastEmission;
        }
        bool bSeesSecond = F.EnemySeenDirect[static_cast<std::size_t>(Seats.Second)];
        bool bSeesAny = bSeesSecond || F.EnemySeenDirect[static_cast<std::size_t>(Seats.Prim)];
        if (bCharging && !bExposed && Out.FirstReleaseT < 0.) Out.CoveredPrechargeS += Dt;
        // Covered return after the latest precision release: the Victor was actually exposed at some frame up to that release, then
        // stood grounded and unexposed for 0.25 s without a break. return_s runs from that release to the start of the covered run.
        if (Out.LastReleaseT >= 0. && F.Alive() && F.bGrounded && !bExposed)
        {
            if (RunStart < 0.) RunStart = Now;
            if (!Out.CoveredReturn && Out.ShotExposed && Now - RunStart + Dt >= 0.25 - 1.e-9)
            {
                Out.CoveredReturn = 1;
                Out.ReturnS = RunStart - Out.LastReleaseT;
                if (Log) Log->Event(Now, Frame, "\"k\":\"covered_return\"");
            }
        }
        else RunStart = -1.;
        Out.EndExposed = bExposed ? 1 : 0;
        if (Log && Log->bTicks)
        {
            char Row[512];
            std::snprintf(Row, sizeof(Row), "%s,%d,%.4f,%.1f,%.1f,%.1f,%.2f,%.1f,%.1f,%d,%d,%.3f,%.3f,%d,%d,%d,%d,%.1f,%.1f,%.1f,%.1f,%.1f,%d,%d\n",
                          Log->TrialId.c_str(), Frame, Now, F.Position.X, F.Position.Y, F.Position.Z, Rise * 0.01, F.Speed, F.VerticalVelCmPerSec,
                          F.bGrounded ? 1 : 0, F.bJetsActive ? 1 : 0, F.JetFuel, F.Arsenal.Heat / std::max(1., F.HeatSinks().Capacity),
                          bExposed ? 1 : 0, bSeen ? 1 : 0, F.EnemySeenDirect[static_cast<std::size_t>(Seats.Prim)] ? 1 : 0, bCharging ? 1 : 0,
                          TotalHp(F), W.Position.X, W.Position.Y, TotalHp(W), Out.DmgDealt, bSeesAny ? 1 : 0, bSeesSecond ? 1 : 0);
            Log->Ticks += Row;
        }
        FrameT = Now;
    }

    void OnEmission(const FCanyonArenaSim& Sim, const FCanyonMech& M, int Mount, ERegion, const char* Id, const TimberWolf::FEmission& E, double Now) override
    {
        if (M.Index != Seats.Focal || (!E.Rounds && !E.Missiles && !(E.Starts && E.BeamDamage > 0.))) return;
        const auto W = M.Arsenal.MountedWeapon(Mount);
        const bool bPrec = W && IsPrecision(*W);
        const int Target = M.SelectedEnemyIdx;
        const bool bSeesTarget = Target >= 0 && M.EnemySeenDirect[static_cast<std::size_t>(Target)];
        const bool bReacted = Target >= 0 && Sim.GetTime() >= M.EarliestVisualShot[static_cast<std::size_t>(Target)];
        if (bPrec && E.Rounds)
        {
            if (!(bSeesTarget && bReacted)) Out.UnauthReleases += E.Rounds;
            if (Target == Seats.Second) Out.SecondTargetBolts += E.Rounds;
            if (MaskFrame != Frame) { CloseFrame(); MaskFrame = Frame; }
            FrameMask |= uint64_t{1} << Mount;
            Out.PrecBolts += E.Rounds;
            if (!M.bGrounded) Out.AirPrecBolts += E.Rounds;
            if (Out.FirstReleaseT < 0.) Out.FirstReleaseT = Now;
            // A new release needs its own return; it counts only if the Victor was exposed at some frame up to this one.
            Out.LastReleaseT = Now;
            Out.ShotExposed = bEverExposed ? 1 : 0;
            Out.CoveredReturn = 0;
            Out.ReturnS = -1.;
            RunStart = -1.;
            ReleaseEye[static_cast<std::size_t>(Mount)] = M.MuzzleOrigin(Mount);
        }
        if (Log)
        {
            const auto& Map = Sim.GetMap();
            char B[512];
            std::snprintf(B, sizeof(B),
                          "\"k\":\"emission\",\"mount\":%d,\"weapon\":\"%s\",\"rounds\":%d,\"air\":%d,\"rise_m\":%.2f,\"target\":%d,"
                          "\"target_role\":\"%s\",\"sees_target\":%d,\"clears_reaction\":%d,\"gate\":\"%s\",\"cmd_target\":%d,\"hold\":%d,\"cancel\":%d",
                          Mount, Id ? Id : "", E.Rounds, M.bGrounded ? 0 : 1,
                          std::max(0., M.Position.Z - Map.FloorHeightCm(M.Position.X, M.Position.Y)) * 0.01, Target,
                          Target == Seats.Prim ? "primary" : Target == Seats.Second ? "second" : "none", bSeesTarget ? 1 : 0, bReacted ? 1 : 0,
                          LastGate, LastTarget, E.bHold ? 1 : 0, E.bCancel ? 1 : 0);
            Log->Event(Now, Frame, B);
        }
    }

    void OnImpact(const FCanyonMech&, const FCanyonMech&, ERegion, double, double) override {}

    void OnResolvedImpact(const FCanyonMech& Shooter, const FCanyonMech& Victim, ERegion Region, double Damage, double Now,
                          const FCanyonShotSource& Source) override
    {
        const bool bEnemyHit = Shooter.Team != Victim.Team;
        if (Shooter.Index == Seats.Focal)
        {
            if (bEnemyHit)
            {
                Out.DmgDealt += Damage;
                (Victim.Index == Seats.Prim ? Out.DmgPrim : Out.DmgSecond) += Damage;
            }
            else Out.FocalFF += Damage;
        }
        if (Shooter.Index == Seats.Wing && bEnemyHit) Out.WingDealt += Damage;
        if (Victim.Index == Seats.Focal)
        {
            Out.DmgTaken += Damage;
            if (!bEnemyHit) Out.DmgTakenFF += Damage;
        }
        if (Victim.Index == Seats.Wing) Out.WingTaken += Damage;
        if (Log && (Shooter.Index == Seats.Focal || Victim.Index == Seats.Focal || Victim.Index == Seats.Wing || Shooter.Index == Seats.Wing))
        {
            char B[256];
            std::snprintf(B, sizeof(B), "\"k\":\"impact\",\"shooter\":%d,\"victim\":%d,\"region\":%d,\"dmg\":%.2f,\"mount\":%d,\"air\":%d",
                          Shooter.Index, Victim.Index, static_cast<int>(Region), Damage, Source.Mount, Source.Airborne ? 1 : 0);
            Log->Event(Now, Frame, B);
        }
    }

    // A Victor precision round that struck terrain before 90% of the range to the nearest living enemy is a clipped bolt.
    const FCanyonArenaSim* Sim = nullptr;
    void OnWorldImpact(const FCanyonMech& Shooter, const FCanyonShotSource& Source, FVec Point, double DistanceCm, double Now) override
    {
        if (Shooter.Index != Seats.Focal || !IsPrecision(Source.Weapon) || !Sim) return;
        const FVec From = Source.Mount >= 0 && Source.Mount < Armory::SocketCount ? ReleaseEye[static_cast<std::size_t>(Source.Mount)] : Shooter.Eye();
        double Nearest = 1.e18;
        for (const int E : {Seats.Prim, Seats.Second})
        {
            const auto& En = Sim->GetMechs()[static_cast<std::size_t>(E)];
            if (En.Alive()) Nearest = std::min(Nearest, Length(En.RegionCenter(ERegion::Hull) - From));
        }
        const bool bClipped = Nearest < 1.e17 && Length(Point - From) < 0.9 * Nearest;
        Out.ClippedBolts += bClipped ? 1 : 0;
        if (Log)
        {
            char B[256];
            std::snprintf(B, sizeof(B), "\"k\":\"world_impact\",\"mount\":%d,\"air\":%d,\"travel_m\":%.1f,\"target_m\":%.1f,\"clipped\":%d",
                          Source.Mount, Source.Airborne ? 1 : 0, DistanceCm * 0.01, Nearest < 1.e17 ? Nearest * 0.01 : -1., bClipped ? 1 : 0);
            Log->Event(Now, Frame, B);
        }
    }

    void Finish(const FCanyonArenaSim& S)
    {
        CloseFrame();
        const auto& Mechs = S.GetMechs();
        const auto& F = Mechs[static_cast<std::size_t>(Seats.Focal)];
        const auto& W = Mechs[static_cast<std::size_t>(Seats.Wing)];
        Out.EndOffsetM = Length2D(F.Position - FocalStart) * 0.01;
        Out.WingEndDistM = Length2D(W.Position - WingStart) * 0.01;
        Out.FocalAlive = F.Alive() ? 1 : 0;
        Out.WingAlive = W.Alive() ? 1 : 0;
        Out.EnemiesAlive = (Mechs[static_cast<std::size_t>(Seats.Prim)].Alive() ? 1 : 0) + (Mechs[static_cast<std::size_t>(Seats.Second)].Alive() ? 1 : 0);
    }
};

// README score: enemy damage from the Victor up to one nominal 35 HP volley, minus own and partner damage, 3 per exposed second, 2
// per clipped precision bolt, 6 for ending exposed, plus 5 for a same-frame Gauss + both PPC release when the Victor dealt damage.
double Score(const FOutcome& O)
{
    return std::min(O.DmgDealt, 35.) - O.DmgTaken - O.WingTaken - 3. * O.ExposedS - 2. * O.ClippedBolts - 6. * O.EndExposed +
           (O.AlphaFrames > 0 && O.DmgDealt > 0. ? 5. : 0.);
}

// --- Running a start ------------------------------------------------------------------------------------------------------------

struct FTrialResult
{
    std::string Row, Ticks, Events;
};

struct FStartResult
{
    bool bOk = false, bE2Lane = false, bCoverOk = false, bWingLos = false, bApexLane = false, bStale = false;
    std::string Why, StartRow;
    std::vector<FTrialResult> Trials;
    uint64_t Digest = 0;
};

constexpr const char* kDecisionHeader =
    "trial_id,start_id,site,split,side,rep,seed,arm,report,wing_duty,guns,window_s,ex_cm,ey_cm,e2_lane,"
    "contact_age_s,contact_source,reported_range_m,reported_dz_m,reported_bearing_deg,gauss_ready_s,ppc_ready_s,guns_ready_s,"
    "heat_frac,fuel_frac,hull_frac,est_rise_m,est_rise_first_m,est_rise_mounts,assist_peek_ok,assist_rise_m,ground_lane_mounts,eye_covered,"
    "trade_step_m,trade_step_lanes,"
    "wing_range_m,wing_sees_target,known_enemies,unaccounted_enemies,"
    "dmg_dealt,dmg_dealt_primary,dmg_dealt_second,dmg_taken,dmg_taken_ff,wing_dmg_taken,wing_dmg_dealt,focal_ff,"
    "exposed_s,seen_s,first_exposed_t,prec_bolts,air_prec_bolts,clipped_prec_bolts,alpha_frames,first_alpha_t,"
    "unauth_prec_releases,second_target_bolts,gauss_cancels,"
    "end_exposed,shot_exposed,covered_return,return_s,covered_precharge_s,covered_precharge,"
    "ridge_launched,takeoffs,air_s,peak_rise_m,moved_m,end_offset_m,trade_arrived,trade_arrive_t,wing_moved_m,wing_end_dist_m,"
    "focal_alive,wing_alive,enemies_alive,score\n";
constexpr const char* kTickHeader =
    "trial_id,frame,t,x,y,z,rise_m,speed,vz,grounded,jets,fuel,heat,exposed,seen,sees_primary,gauss_charging,hp,wing_x,wing_y,wing_hp,dealt,"
    "sees_any,sees_second\n";
constexpr const char* kStartHeader =
    "start_id,site,split,side,rep,seed,report,wing_duty,guns,status,cover_ok,wing_los,apex_lane,e2_lane,ex_cm,ey_cm,trade_goal,wing_goal,"
    "wing_goal_m,clone_digest\n";

uint64_t StateDigest(const FCanyonArenaSim& Sim)
{
    uint64_t H = 1469598103934665603ull;
    const auto Add = [&](double V) { uint64_t B; std::memcpy(&B, &V, 8); H = (H ^ B) * 1099511628211ull; };
    for (const auto& M : Sim.GetMechs())
    {
        Add(M.Position.X); Add(M.Position.Y); Add(M.Position.Z); Add(M.LegYaw); Add(M.Arsenal.Heat); Add(M.JetFuel);
        for (std::size_t J = 0; J < M.LastEnemySeenTime.size(); ++J) { Add(M.LastEnemySeenTime[J]); Add(M.DelayedEnemyPos[J].X); }
        for (const auto& Cy : M.Arsenal.Cycles) Add(Cy.ReadyAt);
    }
    Add(Sim.GetTime());
    return H;
}

FStartResult RunStart(const FCanyonMap& Map, const FOptions& O, const FBuilds& B, const FSite& Site, const FCell& C)
{
    FStartResult R;
    FStartInfo Info;
    Info.Seed = CellSeed(O.Seed, Site.Name, C);
    char Id[200];
    std::snprintf(Id, sizeof(Id), "%s/s%d/%s/%s/%s/r%d", Site.Name.c_str(), C.Side, C.Report ? "stale" : "fresh", C.Duty ? "withdraw" : "cover",
                  C.Guns ? "recycling" : "ready", C.Rep);
    Info.StartId = Id;
    FCanyonArenaSim Base(&Map, Info.Seed);
    std::string Why;
    R.bOk = BuildStart(Base, Map, O, B, Site, C, Info, Why);
    R.Why = Why;
    R.bE2Lane = Info.bE2Lane;
    R.bCoverOk = Info.bCoverOk;
    R.bWingLos = Info.bWingLos;
    R.bApexLane = Info.bApexLane;
    R.bStale = C.Report == 1;
    R.Digest = StateDigest(Base);
    {
        char Row[1024];
        std::snprintf(Row, sizeof(Row), "%s,%s,%s,%d,%d,%llu,%s,%s,%s,%s,%d,%d,%d,%d,%.0f,%.0f,%d,%d,%.1f,%016llx\n", Info.StartId.c_str(), Site.Name.c_str(),
                      Site.Split.c_str(), C.Side, C.Rep, static_cast<unsigned long long>(Info.Seed), C.Report ? "stale" : "fresh",
                      C.Duty ? "withdraw" : "cover", C.Guns ? "recycling" : "ready", R.bOk ? "ok" : Why.c_str(), Info.bCoverOk ? 1 : 0,
                      Info.bWingLos ? 1 : 0, Info.bApexLane ? 1 : 0, Info.bE2Lane ? 1 : 0, Info.E2.X, Info.E2.Y, Info.bTradeGoal ? 1 : 0,
                      Info.bWingGoal ? 1 : 0, Info.WingGoalM, static_cast<unsigned long long>(R.Digest));
        R.StartRow = Row;
    }
    if (!R.bOk) return R;
    for (const int Arm : O.Arms)
    {
        FCanyonArenaSim Sim = Base; // the cloned start: same state, same seed substream
        FTrialLog Log;
        Log.TrialId = Info.StartId + "/" + ArmName(Arm);
        Log.bTicks = O.bTicks;
        Log.bEvents = O.bEvents;
        FTrialObserver Obs;
        Obs.Seats = Info.Seats;
        Obs.Log = &Log;
        Obs.Sim = &Sim;
        Obs.Prime(Sim);
        FTrialHook Hook;
        Hook.Arm = Arm;
        Hook.Duty = C.Duty;
        Hook.bGuard = O.bReleaseGuard;
        Hook.bPreferPrimary = O.bPreferPrimary;
        Hook.Seats = Info.Seats;
        Hook.Info = &Info;
        Hook.Log = &Log;
        Hook.Frame = &Obs.Frame;
        Hook.Assist.Enabled = {false, false};
        Hook.Assist.Enabled[static_cast<std::size_t>(Sim.GetMechs()[static_cast<std::size_t>(Info.Seats.Focal)].Team & 1)] = Arm == Ridge;
        CanyonWingmate::FController Coordinator;
        if (O.bCoordinated && Arm == Ridge)
        {
            Sim.LiveDirectFireLane = [&](int Shooter, int Mt, int Target) {
                const auto& Pilot = Sim.GetMechs().at(Shooter);
                if (!Pilot.EnemySeenDirect.at(Target)) return false;
                const auto& Seen = Sim.GetMechs().at(Target);
                const auto Muzzle = Pilot.MuzzleOrigin(Mt);
                return Map.HasLineOfSight(Muzzle, Seen.RegionCenter(ERegion::Hull)) ||
                       Map.HasLineOfSight(Muzzle, Seen.RegionCenter(ERegion::Cockpit));
            };
            Coordinator.bAirborneFallback = O.bAirborneFallback;
            Coordinator.Configure(Sim, {true, true}, true, {}, [&](const std::string& Stage) {
                if (Stage.find("\"k\":\"ridge\"") != std::string::npos)
                    Log.Event(Sim.GetTime(), Obs.Frame + 1, "\"k\":\"controller\",\"stage\":" + Stage);
            }, {}, {});
            Coordinator.BeginAssignedRidge(Info.Seats.Focal, Info.Seats.Prim, Info.EstRiseM * 100.);
            Hook.Coordinator = &Coordinator;
        }
        Sim.MatchObserver = &Obs;
        Sim.PoptartHook = &Hook;
        std::vector<FTacticalAction> Acts(4);
        for (auto& A : Acts)
        {
            A.FireChoice = 1;
            A.TargetChoice = 0;
            A.MoveForward = A.MoveStrafe = 0.f;
            A.JumpJet = -1.f;
        }
        while (!Sim.IsDone()) Sim.Step(Acts);
        Obs.Finish(Sim);
        Sim.MatchObserver = nullptr;
        Sim.PoptartHook = nullptr;
        const FOutcome& Ou = Obs.Out;
        char Row[4096];
        std::snprintf(Row, sizeof(Row),
                      "%s,%s,%s,%s,%d,%d,%llu,%s,%s,%s,%s,%.1f,%.0f,%.0f,%d,"
                      "%.3f,%s,%.2f,%.2f,%.2f,%.3f,%.3f,%.3f,%.4f,%.4f,%.4f,%.2f,%.2f,%d,%d,%.2f,%d,%d,%.1f,%d,"
                      "%.2f,%d,%d,%d,"
                      "%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,"
                      "%.4f,%.4f,%.4f,%d,%d,%d,%d,%.4f,"
                      "%d,%d,%d,"
                      "%d,%d,%d,%.4f,%.4f,%d,"
                      "%d,%d,%.4f,%.2f,%.2f,%.2f,%d,%.4f,%.2f,%.2f,"
                      "%d,%d,%d,%.3f\n",
                      Log.TrialId.c_str(), Info.StartId.c_str(), Site.Name.c_str(), Site.Split.c_str(), C.Side, C.Rep,
                      static_cast<unsigned long long>(Info.Seed), ArmName(Arm), C.Report ? "stale" : "fresh", C.Duty ? "withdraw" : "cover",
                      C.Guns ? "recycling" : "ready", O.Window, Info.E2.X, Info.E2.Y, Info.bE2Lane ? 1 : 0,
                      Info.ContactAge, Info.ContactSource.c_str(), Info.RangeM, Info.DzM, Info.BearingDeg, Info.GaussReady, Info.PpcReady,
                      Info.GunsReady, Info.Heat, Info.Fuel, Info.Hull, Info.EstRiseM, Info.EstRiseFirstM, Info.EstRiseMounts, Info.AssistPeekOk,
                      Info.AssistRiseM, Info.GroundLaneMounts, Info.EyeCovered,
                      Info.TradeStepM, Info.TradeStepLanes,
                      Info.WingRangeM, Info.WingSeesTarget, Info.KnownEnemies, Info.UnaccountedEnemies,
                      Ou.DmgDealt, Ou.DmgPrim, Ou.DmgSecond, Ou.DmgTaken, Ou.DmgTakenFF, Ou.WingTaken, Ou.WingDealt, Ou.FocalFF,
                      Ou.ExposedS, Ou.SeenS, Ou.FirstExposedT, Ou.PrecBolts, Ou.AirPrecBolts, Ou.ClippedBolts, Ou.AlphaFrames, Ou.FirstAlphaT,
                      Ou.UnauthReleases, Ou.SecondTargetBolts, Ou.GaussCancels,
                      Ou.EndExposed, Ou.ShotExposed, Ou.CoveredReturn, Ou.ReturnS, Ou.CoveredPrechargeS, Ou.CoveredPrechargeS > 0. ? 1 : 0,
                      Hook.Peeks, Ou.Takeoffs, Ou.AirS, Ou.PeakRiseM, Ou.MovedM, Ou.EndOffsetM, Hook.bTradeArrived ? 1 : 0, Hook.TradeArriveT, Ou.WingMovedM,
                      Ou.WingEndDistM,
                      Ou.FocalAlive, Ou.WingAlive, Ou.EnemiesAlive, Score(Ou));
        R.Trials.push_back({Row, std::move(Log.Ticks), std::move(Log.Events)});
    }
    return R;
}

bool ParseArms(const std::string& S, std::vector<int>& Out)
{
    Out.clear();
    std::stringstream SS(S);
    std::string A;
    while (std::getline(SS, A, ','))
    {
        if (A == "hold") Out.push_back(Hold);
        else if (A == "ridge") Out.push_back(Ridge);
        else if (A == "trade") Out.push_back(Trade);
        else return false;
    }
    return !Out.empty();
}

int Usage(const char* Error)
{
    if (Error) std::fprintf(stderr, "error: %s\n", Error);
    std::fprintf(stderr,
                 "usage: victor_ridge_trials --sites=CSV --out=DIR [--reps=2] [--window=10] [--seed=20261126] [--threads=N]\n"
                 "       [--split=train|test|all] [--allow-test] [--site=NAME,...] [--arms=hold,ridge,trade] [--ticks=1] [--events=1]\n"
                 "       [--focal=FIT] [--wing=FIT] [--enemy=FIT] [--enemy2=FIT] [--map=PATH] [--geometry=PATH] [--native-gate=1]\n"
                 "       [--fresh-age=0.3] [--stale-age=6] [--stale-offset-m=20] [--recycle-s=2.5] [--apex-m=11] [--max-step-m=34]\n"
                 "       [--coordinated] [--prefer-primary] [--airborne-fallback] [--release-guard=1] [--keep-audit-failures] [--selftest]   (refuses an --out that already holds decisions.csv)\n");
    return 2;
}
} // namespace

int main(int Argc, char** Argv)
{
    FOptions O;
    for (int I = 1; I < Argc; ++I)
    {
        const std::string A = Argv[I];
        const auto Val = [&](const char* Key, std::string& Out) {
            const std::string K = std::string("--") + Key + "=";
            if (A.rfind(K, 0) != 0) return false;
            Out = A.substr(K.size());
            return true;
        };
        std::string V;
        if (Val("sites", O.Sites) || Val("out", O.Out) || Val("map", O.MapPath) || Val("geometry", O.GeometryPath) || Val("focal", O.Focal) ||
            Val("wing", O.Wing) || Val("enemy", O.Enemy) || Val("enemy2", O.Enemy2) || Val("split", O.Split) || Val("site", O.SiteFilter))
            continue;
        if (Val("reps", V)) O.Reps = std::atoi(V.c_str());
        else if (Val("threads", V)) O.Threads = std::atoi(V.c_str());
        else if (Val("window", V)) O.Window = std::atof(V.c_str());
        else if (Val("seed", V)) O.Seed = std::strtoull(V.c_str(), nullptr, 10);
        else if (Val("fresh-age", V)) O.FreshAge = std::atof(V.c_str());
        else if (Val("stale-age", V)) O.StaleAge = std::atof(V.c_str());
        else if (Val("stale-offset-m", V)) O.StaleOffsetM = std::atof(V.c_str());
        else if (Val("recycle-s", V)) O.RecycleSec = std::atof(V.c_str());
        else if (Val("apex-m", V)) O.ApexM = std::atof(V.c_str());
        else if (Val("max-step-m", V)) O.MaxStepM = std::atof(V.c_str());
        else if (Val("ticks", V)) O.bTicks = V != "0";
        else if (Val("events", V)) O.bEvents = V != "0";
        else if (Val("native-gate", V)) O.bNativeGate = V != "0";
        else if (Val("release-guard", V)) O.bReleaseGuard = V != "0";
        else if (Val("arms", V)) { if (!ParseArms(V, O.Arms)) return Usage("--arms takes hold,ridge,trade"); }
        else if (A == "--prefer-primary") O.bPreferPrimary = true;
        else if (A == "--airborne-fallback") O.bAirborneFallback = true;
        else if (A == "--coordinated") O.bCoordinated = true;
        else if (A == "--allow-test") O.bAllowTest = true;
        else if (A == "--selftest") O.bSelfTest = true;
        else if (A == "--keep-audit-failures") O.bKeepAuditFailures = true;
        else if (A == "--help" || A == "-h") return Usage(nullptr);
        else return Usage(("unknown option " + A).c_str());
    }
    if (O.Sites.empty() || O.Out.empty()) return Usage("--sites and --out are required");
    if (O.Reps < 1 || O.Window <= 0.) return Usage("--reps >= 1 and --window > 0");
    if ((O.bAirborneFallback || O.bPreferPrimary) && !O.bCoordinated) return Usage("airborne targeting requires coordinated motor");
    if (O.bCoordinated && (!O.bNativeGate || !O.bReleaseGuard)) return Usage("coordinated motor requires native gate and reaction guard");
    if (O.Enemy2.empty()) O.Enemy2 = O.Enemy;
    if (O.Threads <= 0) O.Threads = std::max(1u, std::thread::hardware_concurrency());

    FCanyonMap Map;
    if (!Map.LoadFromBinary(O.MapPath.c_str()) || !Map.IsLoadedFrom2017Survey())
    {
        std::fprintf(stderr, "error: cannot load the surveyed Canyon map %s (run from the repository root)\n", O.MapPath.c_str());
        return 1;
    }
    Map.Geometry = FCanyonGeometryDB::Load(O.GeometryPath.c_str());
    if (!Map.Geometry || Map.Geometry->Size() == 0)
    {
        std::fprintf(stderr, "error: cannot load chassis geometry %s\n", O.GeometryPath.c_str());
        return 1;
    }
    FBuilds B{RosterIndex(O.Focal), RosterIndex(O.Wing), RosterIndex(O.Enemy), RosterIndex(O.Enemy2)};
    if (B.Focal < 0 || B.Wing < 0 || B.Enemy < 0 || B.Enemy2 < 0)
    {
        std::fprintf(stderr, "error: unknown fit name (focal %d wing %d enemy %d enemy2 %d)\n", B.Focal, B.Wing, B.Enemy, B.Enemy2);
        return 1;
    }
    if (!GetCurated2017Roster()[static_cast<std::size_t>(B.Focal)].Loadout.JumpJetCount())
    {
        std::fprintf(stderr, "error: the focal fit has no jump jets\n");
        return 1;
    }

    std::vector<FSite> All, Sites;
    std::string Error;
    if (!ReadSites(O.Sites, All, Error)) { std::fprintf(stderr, "error: %s\n", Error.c_str()); return 1; }
    for (const auto& S : All)
    {
        if (O.Split != "all" && S.Split != O.Split) continue;
        if (!O.SiteFilter.empty() && ("," + O.SiteFilter + ",").find("," + S.Name + ",") == std::string::npos) continue;
        if (S.Split == "test" && !O.bAllowTest)
        {
            std::fprintf(stderr, "error: site %s is in the held-out test split; pass --allow-test for the single evaluation run\n", S.Name.c_str());
            return 1;
        }
        Sites.push_back(S);
    }
    if (Sites.empty()) { std::fprintf(stderr, "error: no sites selected\n"); return 1; }

    std::vector<FCell> Cells;
    for (int Si = 0; Si < static_cast<int>(Sites.size()); ++Si)
        for (int Side = 0; Side < 2; ++Side)
            for (int Report = 0; Report < 2; ++Report)
                for (int Duty = 0; Duty < 2; ++Duty)
                    for (int Guns = 0; Guns < 2; ++Guns)
                        for (int Rep = 0; Rep < O.Reps; ++Rep) Cells.push_back({Si, Side, Report, Duty, Guns, Rep});

    if (O.bSelfTest)
    {
        // Determinism: the same start and arm twice must give byte-identical rows, ticks and events.
        const FStartResult A = RunStart(Map, O, B, Sites[static_cast<std::size_t>(Cells[0].Site)], Cells[0]);
        const FStartResult Bb = RunStart(Map, O, B, Sites[static_cast<std::size_t>(Cells[0].Site)], Cells[0]);
        bool bSame = A.bOk && Bb.bOk && A.Trials.size() == Bb.Trials.size() && A.Digest == Bb.Digest;
        for (std::size_t K = 0; bSame && K < A.Trials.size(); ++K)
            bSame = A.Trials[K].Row == Bb.Trials[K].Row && A.Trials[K].Ticks == Bb.Trials[K].Ticks && A.Trials[K].Events == Bb.Trials[K].Events;
        std::printf("selftest determinism: %s (%s)\n", bSame ? "PASS" : "FAIL", A.Why.c_str());
        if (!bSame) return 1;
    }

    std::error_code Ec;
    std::filesystem::create_directories(O.Out, Ec);
    if (Ec || !std::filesystem::is_directory(O.Out))
    {
        std::fprintf(stderr, "error: cannot create %s: %s\n", O.Out.c_str(), Ec.message().c_str());
        return 1;
    }
    if (std::filesystem::exists(std::filesystem::path(O.Out) / "decisions.csv"))
    {
        std::fprintf(stderr, "error: %s already holds decisions.csv; choose a new --out\n", O.Out.c_str());
        return 1;
    }

    std::vector<FStartResult> Results(Cells.size());
    std::atomic<std::size_t> Next{0};
    const auto T0 = std::chrono::steady_clock::now();
    std::vector<std::thread> Pool;
    for (int T = 0; T < O.Threads; ++T)
        Pool.emplace_back([&]() {
            for (std::size_t K = Next++; K < Cells.size(); K = Next++)
                Results[K] = RunStart(Map, O, B, Sites[static_cast<std::size_t>(Cells[K].Site)], Cells[K]);
        });
    for (auto& T : Pool) T.join();
    const double Seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - T0).count();

    std::ofstream Dec(O.Out + "/decisions.csv"), Starts(O.Out + "/starts.csv");
    std::ofstream Ticks, Events;
    if (O.bTicks) Ticks.open(O.Out + "/ticks.csv");
    if (O.bEvents) Events.open(O.Out + "/events.jsonl");
    if (!Dec || !Starts || (O.bTicks && !Ticks) || (O.bEvents && !Events))
    {
        std::fprintf(stderr, "error: cannot open the output files in %s\n", O.Out.c_str());
        return 1;
    }
    Dec << kDecisionHeader;
    Starts << kStartHeader;
    if (O.bTicks) Ticks << kTickHeader;
    int Ok = 0, Skipped = 0, Trials = 0, E2Fallback = 0, NoCover = 0, NoApex = 0, NoWingLosFresh = 0, NoWingLosStale = 0;
    std::map<std::string, int> Why;
    for (const auto& R : Results)
    {
        Starts << R.StartRow;
        NoCover += R.bCoverOk ? 0 : 1;
        NoApex += R.bApexLane ? 0 : 1;
        (R.bStale ? NoWingLosStale : NoWingLosFresh) += R.bWingLos ? 0 : 1;
        if (!R.bOk) { ++Skipped; ++Why[R.Why]; continue; }
        ++Ok;
        E2Fallback += R.StartRow.find(",ok,") != std::string::npos && R.bE2Lane ? 0 : 1;
        for (const auto& T : R.Trials)
        {
            ++Trials;
            Dec << T.Row;
            if (O.bTicks) Ticks << T.Ticks;
            if (O.bEvents) Events << T.Events;
        }
    }
    std::ofstream Sum(O.Out + "/summary.json");
    Sum << "{\n  \"schema\": \"victor-ridge-trials/1\",\n  \"sites_file\": \"" << O.Sites << "\",\n  \"sites\": " << Sites.size()
        << ",\n  \"split\": \"" << O.Split << "\",\n  \"reps\": " << O.Reps << ",\n  \"window_s\": " << O.Window << ",\n  \"seed\": " << O.Seed
        << ",\n  \"threads\": " << O.Threads << ",\n  \"focal\": \"" << O.Focal << "\",\n  \"wing\": \"" << O.Wing << "\",\n  \"enemy\": \"" << O.Enemy
        << "\",\n  \"enemy2\": \"" << O.Enemy2 << "\",\n  \"native_precision_gate\": " << (O.bNativeGate ? "true" : "false")
        << ",\n  \"prefer_primary\": " << (O.bPreferPrimary ? "true" : "false")
        << ",\n  \"airborne_fallback\": " << (O.bAirborneFallback ? "true" : "false")
        << ",\n  \"coordinated_ridge\": " << (O.bCoordinated ? "true" : "false")
        << ",\n  \"release_guard\": " << (O.bReleaseGuard ? "true" : "false") << ",\n  \"fresh_age_s\": " << O.FreshAge << ",\n  \"stale_age_s\": " << O.StaleAge << ",\n  \"stale_offset_m\": " << O.StaleOffsetM
        << ",\n  \"recycle_s\": " << O.RecycleSec << ",\n  \"apex_m\": " << O.ApexM << ",\n  \"max_step_m\": " << O.MaxStepM
        << ",\n  \"starts\": " << Results.size() << ",\n  \"starts_ok\": " << Ok << ",\n  \"starts_skipped\": " << Skipped
        << ",\n  \"e2_lane_fallback_starts\": " << E2Fallback << ",\n  \"audit_counts\": {\"no_cover\": " << NoCover << ", \"no_apex_lane\": "
        << NoApex << ", \"no_wing_los_fresh\": " << NoWingLosFresh << ", \"no_wing_los_stale_allowed\": " << NoWingLosStale << "}" << ",\n  \"keep_audit_failures\": " << (O.bKeepAuditFailures ? "true" : "false")
        << ",\n  \"trials\": " << Trials
        << ",\n  \"seconds\": " << Seconds << ",\n  \"skipped_reasons\": {";
    bool bFirst = true;
    for (const auto& [K, N] : Why) { Sum << (bFirst ? "" : ", ") << "\"" << K << "\": " << N; bFirst = false; }
    Sum << "}\n}\n";
    for (auto* Stream : {&Dec, &Starts, &Ticks, &Events, &Sum})
    {
        if (Stream->is_open()) Stream->flush();
        if (Stream->is_open() && !*Stream)
        {
            std::fprintf(stderr, "error: writing the outputs in %s failed\n", O.Out.c_str());
            return 1;
        }
    }
    std::printf("victor_ridge_trials: %d starts ok, %d skipped, %d trials in %.1f s -> %s\n", Ok, Skipped, Trials, Seconds, O.Out.c_str());
    return 0;
}
