// The covered jump-firing ("ridge") spot chooser (CanyonWingmateRidge.h): covered vs airborne geometry, all required PPC/Gauss muzzles,
// attainable lift, fuel and heat budgets, reachable nearby ground, the current spot first, wingmate lanes, and determinism.
//
//   g++ -std=c++20 -O2 -ISource/MechPrototype tests/canyon_wingmate_ridge_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_wingmate_ridge_tests
//   /tmp/canyon_wingmate_ridge_tests [MAP GEOMETRY]   (run from the project root: the default map and geometry paths are relative)
//
// Fixtures use the real tactical map for walkability and floor heights and synthetic ridge walls (vertical segments with a top height)
// for sight. The pilot P (seat 0, a jump-jet Gauss/PPC fit) stands at an open origin facing north; its target E (seat 2) is 300 m
// north, known only by P's own track. The other two seats stand far away unless a fixture moves them.
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "CanyonWingmateRidge.h"

using namespace CanyonAI2017;
namespace R = CanyonWingmateRidge;

namespace
{
int Failures = 0, Checks = 0;

void Check(bool bOk, const char* What)
{
    ++Checks;
    if (bOk) return;
    ++Failures;
    std::printf("  FAIL: %s\n", What);
}

// A ridge: a vertical wall along a plan-view segment, solid up to TopZ.
struct FRidge
{
    double X0, Y0, X1, Y1, TopZ;
};

bool Blocks(const FRidge& Ridge, FVec A, FVec B)
{
    const auto Cross = [](double Ax, double Ay, double Bx, double By) { return Ax * By - Ay * Bx; };
    const double Rx = B.X - A.X, Ry = B.Y - A.Y, Sx = Ridge.X1 - Ridge.X0, Sy = Ridge.Y1 - Ridge.Y0;
    const double Den = Cross(Rx, Ry, Sx, Sy);
    if (std::abs(Den) < 1.e-9) return false;
    const double Qx = Ridge.X0 - A.X, Qy = Ridge.Y0 - A.Y;
    const double T = Cross(Qx, Qy, Sx, Sy) / Den, U = Cross(Qx, Qy, Rx, Ry) / Den;
    if (!(T > 0. && T < 1. && U >= 0. && U <= 1.)) return false;
    return A.Z + T * (B.Z - A.Z) < Ridge.TopZ;
}

bool FindOpenOrigin(const FCanyonMap& Map, FVec& Origin)
{
    const auto Open = [&](FVec O)
    {
        if (!Map.IsWalkable(O.X, O.Y)) return false;
        for (int K = 0; K < 24; ++K)
            for (const double Reach : {600., 1200., 1800., 2500.})
            {
                const FVec P = O + Direction(K * 15., 0.) * Reach;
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

int FitIndex(const char* Name)
{
    const auto& Roster = GetCurated2017Roster();
    for (int I = 0; I < static_cast<int>(Roster.size()); ++I)
        if (std::strcmp(Roster[static_cast<std::size_t>(I)].Name, Name) == 0) return I;
    return -1;
}

int Bits(uint64_t Mask)
{
    int N = 0;
    for (; Mask; Mask &= Mask - 1) ++N;
    return N;
}

// One fixture world: the sim with P posed and tracking E, plus the ridges and optional walk blocker the geometry callbacks read.
struct FWorld
{
    const FCanyonMap* Map = nullptr;
    FVec Origin{};
    std::unique_ptr<FCanyonArenaSim> Sim;
    std::vector<FRidge> Ridges;
    std::function<bool(FVec, FVec)> WalkBlocked; // returns true to refuse a walk
    double FloorZ = 0., EyeH = 0., TopH = 0.;    // floor at P, P's eye height, highest of P's eye and precision muzzles above its feet

    FVec At(double Xm, double Ym) const
    {
        FVec P = Origin + FVec{Xm * 100., Ym * 100., 0.};
        P.Z = Map->FloorHeightCm(P.X, P.Y);
        return P;
    }
    FCanyonMech& Pilot() { return Sim->GetMechsMutable()[0]; }

    // A ridge across the pilot's line north at Y metres, spanning X0..X1 metres, its top this far above the pilot's floor.
    void AddRidge(double X0m, double X1m, double Ym, double TopAboveFloorCm)
    {
        Ridges.push_back({Origin.X + X0m * 100., Origin.Y + Ym * 100., Origin.X + X1m * 100., Origin.Y + Ym * 100., FloorZ + TopAboveFloorCm});
    }

    R::FRidgeGeometry Geometry() const
    {
        R::FRidgeGeometry G;
        G.Clear = [this](FVec From, FVec To)
        {
            for (const auto& Ridge : Ridges)
                if (Blocks(Ridge, From, To)) return false;
            return true;
        };
        G.Walk = [this](FVec From, FVec To)
        {
            if (WalkBlocked && WalkBlocked(From, To)) return false;
            return Map->IsWalkLineClear(From, To, 230.);
        };
        return G;
    }

    R::FRidgeChoice Choose(const R::FRidgeConfig& Config = R::FRidgeConfig::Windows()) const
    {
        return R::ChooseRidgeSpot(*Sim, 0, 2, Config, Geometry());
    }
};

FWorld MakeWorld(const FCanyonMap& Map, FVec Origin, int Fit)
{
    FWorld W;
    W.Map = &Map;
    W.Origin = Origin;
    W.Sim = std::make_unique<FCanyonArenaSim>(&Map, 7);
    std::vector<int> Builds(4, Fit);
    W.Sim->ResetMatch(2, true, &Builds);
    W.Sim->SetLiveClock(10.);
    auto& Mechs = W.Sim->GetMechsMutable();
    const FVec Pos[4] = {W.At(0., 0.), W.At(-900., 0.), W.At(0., 300.), W.At(900., 300.)};
    for (int I = 0; I < 4; ++I)
    {
        auto& M = Mechs[static_cast<std::size_t>(I)];
        M.Position = Pos[I];
        M.LegYaw = I < 2 ? 90. : -90.;
        M.TorsoYaw = 0.f;
        M.Speed = 0.;
        M.VerticalVelCmPerSec = 0.;
        M.bGrounded = true;
        M.JetFuel = 1.;
        M.Arsenal.Heat = 0.;
        M.EnemySeenDirect = {};
        M.EnemySpottedByAlly = {};
        M.LastEnemySeenTime.fill(-100.);
    }
    auto& P = W.Pilot();
    P.DelayedEnemyPos[2] = Pos[2];
    P.LastEnemySeenTime[2] = 9.5; // P's own track: half a second old, E not in sight now
    W.FloorZ = P.Position.Z;
    W.EyeH = P.Eye().Z - P.Position.Z;
    W.TopH = W.EyeH;
    for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        const auto Weapon = P.Arsenal.MountedWeapon(Mount);
        if (Weapon && FCanyonPoptartAssist::IsPrecisionGun(*Weapon)) W.TopH = std::max(W.TopH, P.MuzzleOrigin(Mount).Z - P.Position.Z);
    }
    return W;
}

void Report(const char* Name, const R::FRidgeChoice& C)
{
    std::printf("%s\n    status %s | evaluated %d viable %d | required %d mounts | lift %.0f cm", Name, C.Status, C.Evaluated, C.Viable,
                Bits(C.Required), C.StandingLiftCm);
    if (C.bFound)
        std::printf(" | best %s travel %.1f m rise %.0f cm fuel after %.2f heat after %.2f", C.Best.bCurrent ? "current" : "nearby",
                    C.Best.TravelCm * 0.01, C.Best.RiseCm, C.Best.FuelAfter, C.Best.HeatAfter);
    std::printf(" | rejects");
    for (int K = 1; K < R::kRejectCount; ++K)
        if (C.Rejects[static_cast<std::size_t>(K)]) std::printf(" %s:%d", R::RejectName(static_cast<R::EReject>(K)), C.Rejects[static_cast<std::size_t>(K)]);
    std::printf("\n");
}
} // namespace

int main(int argc, char** argv)
{
    const char* MapPath = argc > 1 ? argv[1] : "Content/CanyonAI/canyon_tactical_map.bin";
    const char* GeometryPath = argc > 2 ? argv[2] : "Content/CanyonAI/canyon_geometry.bin";
    FCanyonMap Map;
    if (!Map.LoadFromBinary(MapPath)) { std::printf("FAIL: cannot load the tactical map %s (run from the project root)\n", MapPath); return 1; }
    Map.Geometry = FCanyonGeometryDB::Load(GeometryPath);
    if (!Map.Geometry || Map.Geometry->Size() == 0) { std::printf("FAIL: cannot load the chassis geometry %s\n", GeometryPath); return 1; }
    FVec Origin{};
    if (!FindOpenOrigin(Map, Origin)) { std::printf("FAIL: no open walkable origin on the map\n"); return 1; }
    const int Jumper = FitIndex("TBR Gauss + 2xcERPPC"), Walker = FitIndex("DWF-S 3xcGauss + 3xcERLL");
    if (Jumper < 0 || Walker < 0) { std::printf("FAIL: the fixture fits are not in the roster\n"); return 1; }
    const R::FRidgeConfig Native = R::FRidgeConfig::Windows();

    {
        FWorld W = MakeWorld(Map, Origin, Jumper);
        W.AddRidge(-40., 40., 10., W.TopH + 100.);
        const auto C = W.Choose();
        Report("current spot covered, a reachable lift clears every precision muzzle -> stay and jump here", C);
        Check(std::strcmp(C.Status, "ok") == 0 && C.bCurrentSpot, "the current spot is chosen");
        Check(C.Evaluated == 1, "no nearby spot is even considered while the current one is viable");
        Check(C.Best.bCovered && C.Best.bEyeBlocked && C.Best.RestBlocked == C.Required, "covered at rest: eye and every required muzzle hidden");
        Check(Bits(C.Required) >= 2 && C.Best.Cleared == C.Required, "airborne: all required PPC/Gauss muzzles clear together");
        Check(C.Best.RiseCm > 0. && C.Best.RiseCm <= C.StandingLiftCm, "the lift is positive and attainable");
        Check(C.Best.FuelAfter >= Native.Jets.MinFuelReserve && C.Best.HeatAfter <= 0.80, "fuel and heat budgets hold");
        // One survey step lower does not clear everything: survey with a step that lands exactly there first.
        if (C.Best.RiseCm > Native.RiseStepCm + 10.)
        {
            R::FRidgeConfig Lower = Native;
            Lower.RiseStepCm = C.Best.RiseCm - Native.RiseStepCm;
            const auto Below = R::EvaluateRidgeSpot(*W.Sim, 0, 2, W.Pilot().Position, Lower, W.Geometry());
            Check(Below.RiseCm != Lower.RiseStepCm, "one survey step lower, some required muzzle (or the eye) is still blocked");
        }
        const auto Again = W.Choose();
        Check(Again.bFound && Again.Best.RiseCm == C.Best.RiseCm && Again.Best.Ground.X == C.Best.Ground.X &&
              Again.Best.Ground.Y == C.Best.Ground.Y, "the choice is deterministic");
    }
    {
        FWorld W = MakeWorld(Map, Origin, Jumper);
        W.AddRidge(5., 30., 10., W.TopH + 100.); // covers only ground east of the pilot
        const auto C = W.Choose();
        Report("exposed here; covered ground east -> navigate to the nearest fully covered spot", C);
        Check(std::strcmp(C.Status, "ok") == 0 && C.bFound && !C.bCurrentSpot, "a nearby spot is chosen");
        Check(C.Rejects[static_cast<std::size_t>(R::EReject::ExposedAtRest)] >= 1, "exposed spots (including the current one) are rejected");
        Check(C.Best.Ground.X > Origin.X + 500. && C.Best.TravelCm < 1300., "the nearest covered ring point, east");
        Check(C.Best.bCovered && C.Best.Cleared == C.Required, "covered at rest and clear when lifted");
        // 6 m east hides the eye behind the ridge's end but not the west muzzle beside it: not covered.
        const auto SixEast = R::EvaluateRidgeSpot(*W.Sim, 0, 2, W.At(6., 0.), Native, W.Geometry());
        Check(SixEast.bEyeBlocked && !SixEast.bCovered && SixEast.Reject == R::EReject::ExposedAtRest,
              "a spot hiding only the eye is not covered (every required muzzle must be hidden at rest)");
    }
    {
        FWorld W = MakeWorld(Map, Origin, Jumper);
        W.AddRidge(-40., 40., 10., 2600.); // taller than any lift
        const auto C = W.Choose();
        Report("a ridge taller than any attainable lift -> nothing viable", C);
        Check(std::strcmp(C.Status, "no_viable") == 0 && !C.bFound, "no spot is chosen");
        Check(C.Rejects[static_cast<std::size_t>(R::EReject::NoClearRise)] >= 1, "covered spots are rejected no_clear_rise");
    }
    {
        FWorld W = MakeWorld(Map, Origin, Jumper);
        W.AddRidge(-40., 40., 10., W.TopH + 100.);
        W.Pilot().JetFuel = 0.18; // barely above the reserve
        const auto C = W.Choose();
        Report("barely any jet fuel -> the lift is not attainable", C);
        Check(!C.bFound && C.StandingLiftCm < 200., "nothing is chosen on a near-empty tank");
    }
    {
        FWorld W = MakeWorld(Map, Origin, Jumper);
        W.AddRidge(5., 30., 10., W.TopH + 100.);
        W.WalkBlocked = [&W](FVec, FVec To) { return To.X > W.Origin.X + 100.; }; // nothing east can be walked to
        const auto C = W.Choose();
        Report("the only covered ground cannot be walked to -> nothing viable", C);
        Check(!C.bFound, "no spot is chosen");
        Check(C.Rejects[static_cast<std::size_t>(R::EReject::Unreachable)] >= 1, "unreachable spots are rejected");
    }
    {
        FWorld W = MakeWorld(Map, Origin, Jumper);
        W.AddRidge(-40., 40., 10., W.TopH + 100.);
        W.Pilot().Arsenal.Heat = 0.75 * W.Pilot().HeatSinks().Capacity;
        const auto Normal = W.Choose();
        Report("hot: the full precision volley would pass the fire cap", Normal);
        Check(!Normal.bFound && Normal.Rejects[static_cast<std::size_t>(R::EReject::Heat)] >= 1, "rejected on heat at the normal cap");
        R::FRidgeConfig Alpha = Native;
        Alpha.FireChoice = 2;
        W.Pilot().Arsenal.Heat = 0.35 * W.Pilot().HeatSinks().Capacity; // + the full volley: between the 0.80 and 0.94 caps
        const auto Warm = W.Choose();
        const auto Max = W.Choose(Alpha);
        Report("warm: over the normal cap, under the max-alpha cap", Max);
        Check(!Warm.bFound && Warm.Rejects[static_cast<std::size_t>(R::EReject::Heat)] >= 1, "rejected at the normal 0.80 cap");
        Check(Max.bFound && Max.bCurrentSpot && Max.Best.HeatAfter > 0.80 && Max.Best.HeatAfter <= 0.94, "viable under the 0.94 cap");
    }
    {
        FWorld W = MakeWorld(Map, Origin, Jumper);
        W.AddRidge(-40., 40., 10., W.TopH + 100.);
        W.Sim->GetMechsMutable()[1].Position = W.At(0., 285.); // the wingmate stands where every lifted lane comes down to the target
        const auto C = W.Choose();
        Report("the wingmate stands in every lifted lane near the target -> covered spots, but no usable lane", C);
        const auto Here = R::EvaluateRidgeSpot(*W.Sim, 0, 2, W.Pilot().Position, Native, W.Geometry());
        Check(Here.bCovered && Here.Reject == R::EReject::NoClearRise, "covered at rest, but the airborne lanes are refused");
        Check(!C.bFound && C.Rejects[static_cast<std::size_t>(R::EReject::NoClearRise)] >= 1, "nothing is chosen");
        W.Sim->GetMechsMutable()[1].Position = W.At(-900., 0.);
        Check(W.Choose().bCurrentSpot, "with the wingmate out of the lane the current spot is viable again");
    }
    {
        FWorld W = MakeWorld(Map, Origin, Jumper);
        W.AddRidge(-40., 40., 10., W.TopH + 100.);
        std::printf("track freshness and minimum range\n");
        W.Pilot().LastEnemySeenTime[2] = -20.; // a 30 s old track
        Check(std::strcmp(W.Choose().Status, "no_target") == 0, "a stale track is no target");
        W.Pilot().LastEnemySeenTime[2] = 9.5;
        W.Pilot().DelayedEnemyPos[2] = W.At(0., 50.); // believed inside the PPC minimum range
        Check(std::strcmp(W.Choose().Status, "too_close") == 0, "a track inside the minimum range is too close");
    }
    {
        FWorld W = MakeWorld(Map, Origin, Walker);
        W.AddRidge(-40., 40., 10., W.TopH + 100.);
        const auto C = W.Choose();
        Report("a fit without jump jets", C);
        Check(std::strcmp(C.Status, "no_jets") == 0, "no jets, no ridge spot");
    }
    {
        FWorld W = MakeWorld(Map, Origin, Jumper);
        W.AddRidge(-40., 40., 10., W.TopH + 100.);
        // Uses the baked map instead of the synthetic ridges: the call must still be well-formed and deterministic.
        const auto A = R::ChooseRidgeSpot(*W.Sim, 0, 2, Native);
        const auto B = R::ChooseRidgeSpot(*W.Sim, 0, 2, Native);
        Report("baked map geometry (no callbacks)", A);
        Check(A.Evaluated == B.Evaluated && A.bFound == B.bFound && (!A.bFound || A.Best.RiseCm == B.Best.RiseCm),
              "the baked-map path is deterministic");
    }

    std::printf("%s: %d checks, %d failed\n", Failures ? "FAILED" : "PASSED", Checks, Failures);
    return Failures ? 1 : 0;
}
