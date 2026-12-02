#pragma once

// Covered jump-firing ("ridge") positions near a Canyon pilot: a portable, stateless, deterministic chooser.
//
// A ridge spot is ground this pilot can walk to (or already stands on) where, standing still and facing its target, terrain hides its
// eye and every usable PPC/Gauss muzzle from where it believes the target stands; and where a jump lift it can actually make with its
// current fuel and heat raises the eye and ALL of those muzzles clear of the terrain to the target, with no wingmate in the lane.
//
//   covered geometry   at rest on the spot: target point -> eye and target point -> each required muzzle are blocked
//   airborne geometry  lifted by RiseCm: eye -> target point and each required muzzle (and 50 cm below it, the lip margin) -> target
//                      point are clear, no wingmate within the lane radius
//
// Only cockpit-known information is used: the pilot's own track of the target (delayed position, or its visible body when in sight),
// its own fit, arsenal, fuel and heat, and terrain. Candidates: the current spot first, then rings at 6, 12, 18 and 25 m around it
// (12 bearings each, sideways to the target first), reachable by a straight walk. The current spot wins whenever it is viable;
// another spot must be viable and pays a move penalty, so the pilot only navigates when it has to and only nearby.
//
// The chooser never moves anything; the caller owns pilot state and execution (walk to Best.Ground, wait for guns, lift RiseCm, fire,
// drop). EvaluateRidgeSpot re-checks one spot (for instance on arrival). Geometry defaults to the baked tactical map and the gym body
// model; a live adapter may pass terrain, floor, walk and muzzle callbacks instead.

#include "CanyonPoptartAssist.h"
#include "CanyonTacticalGym.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

namespace CanyonWingmateRidge
{
namespace CA = CanyonAI2017;
using CA::FVec;
using MechChassis::ERegion;

// Optional live queries. Clear: static-world line of sight, walkers ignored. Floor: a walkable floor point near Near. Walk: a straight
// ground walk From -> To is possible. Muzzle: a mount's world muzzle position right now (re-posed at each candidate, facing the target).
struct FRidgeGeometry
{
    std::function<bool(FVec From, FVec To)> Clear;
    std::function<bool(FVec Near, FVec& Floor)> Floor;
    std::function<bool(FVec From, FVec To)> Walk;
    std::function<bool(int Mount, FVec& World)> Muzzle;
};

struct FRidgeConfig
{
    CA::FCanyonPoptartConfig Jets{}; // jump physics, fuel reserve, heat margins, lip and coast margins, wingmate lane radius, track age
    double SearchRadiusCm = 2500.;   // farthest ring
    double WalkClearanceCm = 230.;   // baked-map straight-walk clearance
    double RiseStepCm = 50.;         // airborne survey resolution
    double MovePenaltyM = 4.;        // score added to any spot but the current one
    double RiseCostPerM = 1.5;       // score per metre of lift (less exposure, less fuel)
    int FireChoice = 1;              // the command layer's fire cap for the volley: 0.80, or 0.94 for 2 (max alpha)

    // Native (Windows) vertical physics, as the live ridge jump uses.
    static FRidgeConfig Windows()
    {
        FRidgeConfig C;
        C.Jets.GravityCmPerSec2 = 3630.;
        C.Jets.ThrustAccelCmPerSec2 = 1350.;
        C.Jets.MaxClimbCmPerSec = 950.;
        return C;
    }
};

enum class EReject : uint8_t { None, NotWalkable, Unreachable, NoFloor, TooFar, TooClose, ExposedAtRest, NoClearRise, Fuel, Heat, Count };
inline constexpr int kRejectCount = static_cast<int>(EReject::Count);

inline const char* RejectName(EReject Reason)
{
    switch (Reason)
    {
    case EReject::None: return "none";
    case EReject::NotWalkable: return "not_walkable";
    case EReject::Unreachable: return "unreachable";
    case EReject::NoFloor: return "no_floor";
    case EReject::TooFar: return "too_far";
    case EReject::TooClose: return "too_close";
    case EReject::ExposedAtRest: return "exposed_at_rest";
    case EReject::NoClearRise: return "no_clear_rise";
    case EReject::Fuel: return "fuel";
    case EReject::Heat: return "heat";
    default: return "?";
    }
}

struct FRidgeSpot
{
    FVec Ground{};           // the floor point to stand on
    double TravelCm = 0.;    // straight walk from the pilot's position (0 for the current spot)
    bool bCurrent = false;
    double FacingYaw = 0.;   // leg and torso yaw used for the pose: toward the target point
    // Covered geometry, at rest.
    bool bCovered = false;   // the eye and every required muzzle are hidden from the target point
    bool bEyeBlocked = false;
    uint64_t RestBlocked = 0; // required muzzles hidden at rest
    // Airborne geometry, lifted by RiseCm above Ground.
    double RiseCm = -1.;
    double BurnSec = 0., FuelAfter = -1., HeatAfter = -1.;
    uint64_t Cleared = 0;    // required muzzles clear at RiseCm (equals FRidgeChoice::Required when viable)
    FVec ApexEye{};
    double Score = 1.e18;
    EReject Reject = EReject::None;
    bool Viable() const { return Reject == EReject::None; }
};

struct FRidgeChoice
{
    const char* Status = "no_target"; // "ok" | "no_target" | "no_jets" | "no_precision" | "too_close" | "no_viable"
    int Target = -1;
    FVec TargetPoint{};
    uint64_t Required = 0;            // usable PPC/Gauss mounts that must all clear
    double StandingLiftCm = 0.;       // the largest lift a standing start can make with the current fuel and reserve
    bool bFound = false, bCurrentSpot = false;
    FRidgeSpot Best;
    int Evaluated = 0, Viable = 0;
    std::array<uint16_t, kRejectCount> Rejects{};
};

namespace Detail
{
inline double FuelRate(const CA::FCanyonMech& M) { return std::max(0.05, static_cast<double>(M.Build.Loadout.JetFuelRate())); }

// Highest apex a standing start (no vertical speed) reaches burning down to the reserve, as CanyonPoptartAssist models the jets.
inline double StandingLiftCm(const CA::FCanyonMech& M, const CA::FCanyonPoptartConfig& J)
{
    const double MaxBurn = std::max(0., M.JetFuel - J.MinFuelReserve) / FuelRate(M);
    const double Tacc = std::min(MaxBurn, J.MaxClimbCmPerSec / J.ThrustAccelCmPerSec2);
    const double Tcr = std::max(0., MaxBurn - Tacc);
    const double Vend = J.ThrustAccelCmPerSec2 * Tacc;
    const double Hburn = 0.5 * J.ThrustAccelCmPerSec2 * Tacc * Tacc + J.MaxClimbCmPerSec * Tcr;
    return std::min(J.MaxSurveyRiseCm, Hburn + Vend * Vend / (2. * J.GravityCmPerSec2));
}

// Seconds of thrust from a standing start whose burn plus coast reaches RiseCm (0.05 s steps, as CanyonPoptartAssist).
inline double BurnSecondsForRise(double RiseCm, const CA::FCanyonPoptartConfig& J)
{
    if (RiseCm <= 0.) return 0.;
    double V = 0., H = 0.;
    for (int Step = 0; Step < 80; ++Step)
    {
        if (H + V * V / (2. * J.GravityCmPerSec2) >= RiseCm) return Step * 0.05;
        const double Next = std::min(J.MaxClimbCmPerSec, V + J.ThrustAccelCmPerSec2 * 0.05);
        H += 0.5 * (V + Next) * 0.05;
        V = Next;
    }
    return 4.0;
}

inline FVec RotateAboutZ(FVec V, double Degrees)
{
    const double C = std::cos(CA::Rad(Degrees)), S = std::sin(CA::Rad(Degrees));
    return {V.X * C - V.Y * S, V.X * S + V.Y * C, V.Z};
}

// The usable precision mounts the volley needs: online, grouped, loaded, in reach and above the damage-fraction floor at Range.
inline uint64_t RequiredMounts(const CA::FCanyonMech& M, double RangeM, const CA::FCanyonPoptartConfig& J, double& VolleyHeat)
{
    VolleyHeat = 0.;
    uint64_t Mask = 0;
    const auto Online = M.OnlineMounts();
    for (int Mount = 0; Mount < Armory::SocketCount && Mount < 64; ++Mount)
    {
        const std::size_t U = static_cast<std::size_t>(Mount);
        const auto Weapon = M.Arsenal.MountedWeapon(Mount);
        if (!Weapon || !Online[U] || !CA::FCanyonPoptartAssist::IsPrecisionGun(*Weapon) || !M.Arsenal.Groups.Members[U] ||
            M.Arsenal.Ammo(*Weapon) == 0)
            continue;
        const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*Weapon)];
        if (RangeM > Spec.MaxMeters || TimberWolf::DamageFraction(Spec, RangeM) < J.MinDamageFrac) continue;
        Mask |= uint64_t{1} << Mount;
        VolleyHeat += Spec.InstalledHeat();
    }
    return Mask;
}

struct FContext
{
    const CA::FCanyonArenaSim* Sim = nullptr;
    const CA::FCanyonMech* Self = nullptr;
    const FRidgeConfig* Config = nullptr;
    const FRidgeGeometry* Geometry = nullptr;
    int Target = -1;
    FVec TargetPoint{};
    uint64_t Required = 0;
    double VolleyHeat = 0.;
    double LiftCm = 0.;
    // Pose offsets from the feet, measured now and re-posed per candidate: the eye and each mount's muzzle, in the frame of the current
    // aim yaw (legs + torso), so they can be rotated to face the target from anywhere.
    double AimYaw = 0.;
    FVec EyeOffset{};
    std::array<FVec, Armory::SocketCount> MuzzleOffset{};

    bool Clear(FVec From, FVec To) const
    {
        return Geometry->Clear ? Geometry->Clear(From, To) : Sim->GetMap().HasLineOfSight(From, To);
    }
    bool FloorAt(FVec Near, FVec& Out) const
    {
        const auto& Map = Sim->GetMap();
        if (!Map.IsWalkable(Near.X, Near.Y)) return false;
        if (Geometry->Floor) return Geometry->Floor(Near, Out);
        Out = {Near.X, Near.Y, Map.FloorHeightCm(Near.X, Near.Y)};
        return true;
    }
    bool WalkClear(FVec From, FVec To) const
    {
        if (Geometry->Walk) return Geometry->Walk(From, To);
        return Sim->GetMap().IsWalkLineClear(From, To, Config->WalkClearanceCm);
    }
};

inline FContext MakeContext(const CA::FCanyonArenaSim& Sim, const CA::FCanyonMech& Self, int Target, FVec TargetPoint,
                            const FRidgeConfig& Config, const FRidgeGeometry& Geometry)
{
    FContext C;
    C.Sim = &Sim;
    C.Self = &Self;
    C.Config = &Config;
    C.Geometry = &Geometry;
    C.Target = Target;
    C.TargetPoint = TargetPoint;
    C.AimYaw = Self.LegYaw + static_cast<double>(Self.TorsoYaw);
    C.EyeOffset = Self.Eye() - Self.Position;
    for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        FVec World;
        if (!(Geometry.Muzzle && Geometry.Muzzle(Mount, World))) World = Self.MuzzleOrigin(Mount);
        C.MuzzleOffset[static_cast<std::size_t>(Mount)] = World - Self.Position;
    }
    C.LiftCm = StandingLiftCm(Self, Config.Jets);
    return C;
}

inline FRidgeSpot Evaluate(const FContext& C, FVec Want, bool bCurrent)
{
    const CA::FCanyonMech& M = *C.Self;
    const auto& J = C.Config->Jets;
    FRidgeSpot Spot;
    Spot.bCurrent = bCurrent;
    Spot.Ground = Want;
    // Reachable ground: walkable, floor, a straight walk, within the search radius.
    if (!C.Sim->GetMap().IsWalkable(Want.X, Want.Y)) { Spot.Reject = EReject::NotWalkable; return Spot; }
    if (!C.FloorAt(Want, Spot.Ground)) { Spot.Reject = EReject::NoFloor; return Spot; }
    Spot.TravelCm = bCurrent ? 0. : CA::Length2D(Spot.Ground - M.Position);
    if (Spot.TravelCm > C.Config->SearchRadiusCm + 1.) { Spot.Reject = EReject::TooFar; return Spot; }
    if (!bCurrent && !C.WalkClear(M.Position, Spot.Ground)) { Spot.Reject = EReject::Unreachable; return Spot; }
    const FVec Feet = Spot.Ground;
    const double RangeM = CA::Length(C.TargetPoint - (Feet + C.EyeOffset)) * 0.01;
    if (RangeM < J.MinRangeM) { Spot.Reject = EReject::TooClose; return Spot; }

    // The pose at the spot: legs and torso toward the target point.
    Spot.FacingYaw = CA::YawOf(C.TargetPoint - Feet);
    const double Turn = Spot.FacingYaw - C.AimYaw;
    const FVec Eye = Feet + RotateAboutZ(C.EyeOffset, Turn);
    std::array<FVec, Armory::SocketCount> Muzzle{};
    for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        if (C.Required & (uint64_t{1} << Mount))
            Muzzle[static_cast<std::size_t>(Mount)] = Feet + RotateAboutZ(C.MuzzleOffset[static_cast<std::size_t>(Mount)], Turn);

    // Covered geometry: at rest the target point sees neither the eye nor any required muzzle.
    Spot.bEyeBlocked = !C.Clear(C.TargetPoint, Eye);
    bool bAllHidden = Spot.bEyeBlocked;
    for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        if (!(C.Required & (uint64_t{1} << Mount))) continue;
        if (!C.Clear(C.TargetPoint, Muzzle[static_cast<std::size_t>(Mount)])) Spot.RestBlocked |= uint64_t{1} << Mount;
        else bAllHidden = false;
    }
    Spot.bCovered = bAllHidden;
    if (!Spot.bCovered) { Spot.Reject = EReject::ExposedAtRest; return Spot; }

    // Airborne geometry: the lowest attainable lift that clears the eye and every required muzzle (with the lip margin), wingmate-free.
    const double HeatCap = std::max(1., M.HeatSinks().Capacity);
    const double FireCap = C.Config->FireChoice == 2 ? 0.94 : 0.80;
    const double Step = std::max(10., C.Config->RiseStepCm);
    bool bAnyClear = false;
    for (double Rise = Step; Rise <= C.LiftCm + 1.; Rise += Step)
    {
        const FVec Up{0., 0., Rise};
        if (!C.Clear(Eye + Up, C.TargetPoint)) continue;
        uint64_t Cleared = 0;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            if (!(C.Required & (uint64_t{1} << Mount))) continue;
            const FVec Lifted = Muzzle[static_cast<std::size_t>(Mount)] + Up;
            if (C.Clear(Lifted, C.TargetPoint) && C.Clear(Lifted - FVec{0., 0., J.RidgeLipMarginCm}, C.TargetPoint) &&
                !CA::FCanyonPoptartAssist::WingmanBlockingSegment(*C.Sim, M, Lifted, C.TargetPoint, J.WingmanLaneRadiusCm))
                Cleared |= uint64_t{1} << Mount;
        }
        Spot.Cleared = Cleared;
        if (Cleared != C.Required) continue;
        bAnyClear = true;
        Spot.RiseCm = Rise;
        Spot.ApexEye = Eye + Up;
        Spot.BurnSec = BurnSecondsForRise(Rise + J.CoastMarginCm, J);
        Spot.FuelAfter = M.JetFuel - Spot.BurnSec * FuelRate(M);
        Spot.HeatAfter = (M.Arsenal.Heat + C.VolleyHeat + Spot.BurnSec * J.JetHeatMarginPerSec) / HeatCap;
        break;
    }
    if (!bAnyClear) { Spot.Reject = EReject::NoClearRise; return Spot; }
    if (Spot.FuelAfter < J.MinFuelReserve) { Spot.Reject = EReject::Fuel; return Spot; }
    if (Spot.HeatAfter > FireCap) { Spot.Reject = EReject::Heat; return Spot; }
    Spot.Score = Spot.TravelCm * 0.01 + Spot.RiseCm * 0.01 * C.Config->RiseCostPerM + (bCurrent ? 0. : C.Config->MovePenaltyM);
    return Spot;
}

// Shared front end: validates the pilot and its own track, fills the context. Returns nullptr when usable, else the status.
inline const char* Prepare(const CA::FCanyonArenaSim& Sim, int Seat, int Target, const FRidgeConfig& Config,
                           const FRidgeGeometry& Geometry, FContext& C, FRidgeChoice& Out)
{
    const auto& Mechs = Sim.GetMechs();
    if (Seat < 0 || Seat >= static_cast<int>(Mechs.size())) return "no_target";
    const CA::FCanyonMech& M = Mechs[static_cast<std::size_t>(Seat)];
    if (!M.Alive() || !M.ReactorOnline() || !M.HasJumpJets()) return "no_jets";
    if (Target < 0 || Target >= static_cast<int>(Mechs.size())) return "no_target";
    const CA::FCanyonMech& E = Mechs[static_cast<std::size_t>(Target)];
    const std::size_t T = static_cast<std::size_t>(Target);
    if (E.Team == M.Team) return "no_target"; // whether it still lives is the caller's knowledge, not the referee's
    const bool bFresh = M.EnemySeenDirect[T] || M.EnemySpottedByAlly[T] || Sim.GetTime() - M.LastEnemySeenTime[T] <= Config.Jets.MaxTrackAgeSec;
    if (!bFresh) return "no_target";
    Out.Target = Target;
    Out.TargetPoint = CA::FCanyonPoptartAssist::KnownTargetPoint(Sim, M, Target);
    const double RangeM = CA::Length(Out.TargetPoint - M.Eye()) * 0.01;
    if (RangeM < Config.Jets.MinRangeM) return "too_close";
    C = MakeContext(Sim, M, Target, Out.TargetPoint, Config, Geometry);
    C.Required = RequiredMounts(M, RangeM, Config.Jets, C.VolleyHeat);
    Out.Required = C.Required;
    Out.StandingLiftCm = C.LiftCm;
    if (!C.Required) return "no_precision";
    return nullptr;
}
} // namespace Detail

// Re-check one ground spot for Seat against its own track of Target.
inline FRidgeSpot EvaluateRidgeSpot(const CA::FCanyonArenaSim& Sim, int Seat, int Target, FVec Ground, const FRidgeConfig& Config = {},
                                    const FRidgeGeometry& Geometry = {})
{
    Detail::FContext C;
    FRidgeChoice Scratch;
    if (Detail::Prepare(Sim, Seat, Target, Config, Geometry, C, Scratch))
    {
        FRidgeSpot Spot;
        Spot.Ground = Ground;
        Spot.Reject = EReject::NoClearRise;
        return Spot;
    }
    const CA::FCanyonMech& M = Sim.GetMechs()[static_cast<std::size_t>(Seat)];
    return Detail::Evaluate(C, Ground, CA::Length2D(Ground - M.Position) < 100.);
}

// The best covered jump-firing spot for Seat on its own track of Target: the current spot when viable, else the best nearby one.
inline FRidgeChoice ChooseRidgeSpot(const CA::FCanyonArenaSim& Sim, int Seat, int Target, const FRidgeConfig& Config = {},
                                    const FRidgeGeometry& Geometry = {})
{
    FRidgeChoice Out;
    Detail::FContext C;
    if (const char* Status = Detail::Prepare(Sim, Seat, Target, Config, Geometry, C, Out))
    {
        Out.Status = Status;
        return Out;
    }
    const CA::FCanyonMech& M = Sim.GetMechs()[static_cast<std::size_t>(Seat)];
    const auto Consider = [&](const FRidgeSpot& Spot)
    {
        ++Out.Evaluated;
        ++Out.Rejects[static_cast<std::size_t>(Spot.Reject)];
        if (!Spot.Viable()) return;
        ++Out.Viable;
        if (!Out.bFound || Spot.Score < Out.Best.Score - 1.e-9)
        {
            Out.Best = Spot;
            Out.bFound = true;
        }
    };
    const FRidgeSpot Here = Detail::Evaluate(C, M.Position, true);
    Consider(Here);
    if (!Here.Viable())
    {
        const double ToTarget = CA::YawOf(Out.TargetPoint - M.Position);
        for (const double Reach : {600., 1200., 1800., 2500.})
        {
            if (Reach > Config.SearchRadiusCm + 1.) break;
            for (const double Off : {90., -90., 60., -60., 120., -120., 30., -30., 150., -150., 0., 180.})
                Consider(Detail::Evaluate(C, M.Position + CA::Direction(ToTarget + Off, 0.) * Reach, false));
        }
    }
    Out.bCurrentSpot = Out.bFound && Out.Best.bCurrent;
    Out.Status = Out.bFound ? "ok" : "no_viable";
    return Out;
}
} // namespace CanyonWingmateRidge
