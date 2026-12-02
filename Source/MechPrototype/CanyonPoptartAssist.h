#pragma once

// Opt-in, narrowly targeted shared poptart assist for Canyon Network (CanyonAI2017).
//
// Design & parity principles:
//   - Defaults OFF (Enabled = {false, false}); zero effect unless explicitly opted in per team.
//   - Applies ONLY to jump-capable precision builds (JumpJetCount > 0 and at least one online,
//     loaded, grouped PPC / ER PPC / Gauss mount). Non-poptart laser jumpers and jetless mechs
//     are never touched.
//   - Strict pilot-only information hygiene: reads ONLY own instruments, own delayed tracks
//     (Age <= MaxTrackAgeSec), own map terrain raycasts, and living teammates' positions.
//     Never reads an unseen enemy's true pose, cooldowns, or unscanned armor.
//   - Mirrors Windows RangeCanyonPilot::AdaptivePeek + RangeWeapons::UpdateWeapons ClearToFire:
//       1. Surveys eye AND ready precision muzzle clearance over terrain using pilot's known aim point.
//       2. Suppresses wasted hops: open grounded lane already available, insurmountable cliff,
//          cooling/escaping/overheated, guns deep in cooldown, out of precision range, stale/missing
//          track, or wingman blocking the elevated firing lane.
//       3. Brakes excessive forward approach speed before liftoff and zeroes horizontal thrust during
//          the vertical peek so the mech drops straight back behind cover instead of overshooting.
//       4. Cuts jump jets BEFORE clearing the crest using upward coast momentum so precision shots
//          release with !bJetsActive (zero powered-ascent reticle shake on Windows RangeJetAim).
//       5. Pre-charges Gauss behind cover during a committed peek so Gauss + PPC release together
//          as the barrels clear, while holding blocked mounts via FArsenal::Advance ClearToFire
//          so low-mounted PPC/Gauss never clip ridge crests while only the eye clears.
//
// Minimal 1-line integration in any FCanyonArenaSim runner:
//   #include "CanyonPoptartAssist.h"
//   FCanyonPoptartAssist Poptart; Poptart.Enabled = {true, false}; Sim.PoptartHook = &Poptart;

#include "CanyonTacticalGym.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace CanyonAI2017
{

struct FCanyonPoptartConfig
{
    double MinFuelToStart = 0.45;       // Require comfortable fuel reserve before committing a peek
    double MinFuelHold = 0.14;          // Abort ascent before dry-running jets
    double MinFuelReserve = 0.16;       // Fuel left at surveyed climb completion
    double MaxTrackAgeSec = 8.0;        // Own/allied track freshness limit (matches RangeCanyonPilot)
    double ReadyLeadSec = 0.42;         // Start lifting if a precision gun recycles within climb time
    double MinRangeM = 95.0;            // Respect standard IS PPC 90 m minimum arming distance
    double MinDamageFrac = 0.25;        // Do not jump for near-zero falloff edges
    double MaxJumpHeatNormal = 0.68;    // Stay behind cover and cool when reactor heat is already high
    double MaxJumpHeatAlpha = 0.74;     // Slightly higher ceiling only under explicit alpha intent
    double MaxSurveyRiseCm = 1550.0;    // Stay within Windows 2-JJ apex (~1886 cm) & avoid sky-hovering
    double SurveyStepCm = 125.0;        // Vertical height survey resolution
    double SecondMountExtraCm = 500.0;  // Extra climb budget to clear full Gauss+PPC alpha together (CTF-3D delta ~477cm)
    double RidgeLipMarginCm = 50.0;     // Vertical safety clearance above razor-thin ridge lips
    double CoastMarginCm = 150.0;       // Clear above minimum ridge height for steady zero-shake release
    double MaxLaunchForwardCmPerSec = 220.0; // Brake hard forward speed before vertical takeoff
    double MaxBrakeWaitSec = 0.30;      // Do not stall indefinitely waiting to brake on a slope
    double MaxPeekSec = 2.2;            // Hard safety ceiling on one peek attempt
    double MaxClearHoldSec = 0.45;      // Drop promptly after muzzles clear even if aim never settles
    double DualFollowupSec = 0.28;      // Brief grace after first release so low-mounted paired Gauss/PPC finishes
    double PostShotCooldownSec = 2.0;   // Allow landing + cover dwell before next peek
    double AbortCooldownSec = 1.5;      // Avoid re-bouncing immediately after an aborted climb
    double WingmanLaneRadiusCm = 520.0; // Friendly corridor clearance around elevated shot line
    double GravityCmPerSec2 = 980.0;    // Headless sim gravity (set 3630.0 for Windows vertical physics)
    double ThrustAccelCmPerSec2 = 1850.0; // Headless sim vertical thrust (Windows: 1350.0)
    double MaxClimbCmPerSec = 1450.0;   // Headless sim climb cap (Windows: 950.0)
    double JetHeatMarginPerSec = 2.5;   // Conservative heat margin (covers Windows 1.7-2.5/s jet heat)
    bool bPrechargeGauss = true;        // Wind up Gauss during committed climb behind cover
    bool bMuzzleCoverGate = true;       // Gate precision starts/releases on per-mount terrain/ally clearance
    bool bCutJetsForCoastAim = true;    // Cut thrust early so coast carries muzzles over crest shake-free
};

struct FCanyonPoptartSeatState
{
    bool bPeeking = false;
    bool bDropping = false;
    bool bBraking = false;
    double BrakeStartAt = -100.;
    int TargetIdx = -1;
    double TargetRiseCm = -1.;
    double PeekStartedAt = -100.;
    double PeekArsenalTime = 0.;
    double FirstClearAt = -1.;
    double FirstReleaseAt = -1.;
    double NextPeekAt = -100.;
    double NextSurveyAt = -100.;
    uint64_t PlannedMounts = 0;

    // Cached survey result (refreshed every ~0.08 s or on target change)
    int SurveyTarget = -1;
    bool bSurveyGroundClear = false;
    bool bSurveyReachable = false;
    double SurveyRiseCm = -1.;
    uint64_t SurveyMounts = 0;
};

class FCanyonPoptartAssist : public FCanyonPoptartHook
{
public:
    std::array<bool, 2> Enabled{false, false};
    FCanyonPoptartConfig Config{};
    std::array<FCanyonPoptartSeatState, kMaxMechs> Seats{};

    void Reset() { Seats = {}; }

    static bool IsPrecisionGun(TimberWolf::EWeapon W)
    {
        const auto& Def = TimberWolf::WeaponDefinition(W);
        return Def.IsPPC() || Def.Projectile.Charge > 0.;
    }

    static bool IsCapable(const FCanyonMech& Self)
    {
        if (!Self.HasJumpJets()) return false;
        const auto Online = Self.OnlineMounts();
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        {
            const auto W = Self.Arsenal.MountedWeapon(Mt);
            if (!W || !Online[static_cast<std::size_t>(Mt)] || !IsPrecisionGun(*W)) continue;
            if (Self.Arsenal.Groups.Members[static_cast<std::size_t>(Mt)] && Self.Arsenal.Ammo(*W) != 0)
                return true;
        }
        return false;
    }

    // Pilot-only target aim point: uses delayed track at chest height (never unseen enemy ground truth).
    static FVec KnownTargetPoint(const FCanyonArenaSim& Sim, const FCanyonMech& Self, int TargetIdx)
    {
        if (TargetIdx < 0 || TargetIdx >= static_cast<int>(Sim.GetMechs().size())) return Self.Position;
        const std::size_t T = static_cast<std::size_t>(TargetIdx);
        const double EyeHeight = Self.Eye().Z - Self.Position.Z;
        if (Self.EnemySeenDirect[T])
        {
            const auto& E = Sim.GetMechs()[T];
            if (E.Alive())
                return Self.DelayedEnemyPos[T] + (E.RegionCenter(ERegion::Hull) - E.Position);
        }
        return Self.DelayedEnemyPos[T] + FVec{0., 0., 0.75 * EyeHeight};
    }

    // Observable-only optical rangefinder trace: terrain, living teammates, and personally seen enemies.
    static FCanyonContact TraceObservableSight(const FCanyonArenaSim& Sim, const FCanyonMech& Self, FVec Start, FVec End)
    {
        FCanyonContact Closest;
        Closest.Fraction = Sim.GetMap().RaycastWorld(Start, End);
        for (const auto& Target : Sim.GetMechs())
        {
            if (Target.Index == Self.Index || !Target.Alive()) continue;
            if (Target.Team != Self.Team && !Self.EnemySeenDirect[static_cast<std::size_t>(Target.Index)]) continue;
            FCanyonGeometryHit Hit;
            if (Target.IntersectBody(Start, End, Hit) && Hit.Fraction < Closest.Fraction)
            {
                static_cast<FCanyonGeometryHit&>(Closest) = Hit;
                Closest.Mech = Target.Index;
            }
        }
        Closest.Point = Closest.HasSurface() ? Start + (End - Start) * Closest.Fraction : End;
        return Closest;
    }

    static bool WingmanBlockingSegment(const FCanyonArenaSim& Sim, const FCanyonMech& Self,
                                       FVec From, FVec To, double RadiusCm)
    {
        const FVec Delta = To - From;
        const double Span = Length(Delta);
        if (Span <= 1.) return false;
        const FVec Dir = Delta * (1. / Span);
        for (const auto& Ally : Sim.GetMechs())
        {
            if (Ally.Team != Self.Team || Ally.Index == Self.Index || !Ally.Alive()) continue;
            const FVec Center = Ally.RegionCenter(ERegion::Hull);
            const FVec Later = Center + Direction(Ally.LegYaw, 0.) * (Ally.Speed * 0.4);
            const double R = RadiusCm * Ally.ChassisScale;
            for (const FVec& P : {Center, Later})
            {
                const FVec Rel = P - From;
                const double Along = Dot(Rel, Dir);
                if (Along <= 0. || Along >= Span) continue;
                if (Length(Rel - Dir * Along) < R) return true;
            }
            if (Ally.Body.HasModel())
            {
                FCanyonGeometryHit Hit;
                if (Ally.IntersectBody(From, To, Hit) && Hit.Fraction < 1.) return true;
            }
        }
        return false;
    }

    double MaxReachableRiseCm(const FCanyonMech& Self) const
    {
        const double FuelRate = std::max(0.05f, Self.Build.Loadout.JetFuelRate());
        const double AvailFuel = std::max(0., Self.JetFuel - Config.MinFuelReserve);
        const double MaxBurn = AvailFuel / FuelRate;
        const double V0 = std::clamp(Self.VerticalVelCmPerSec, 0., Config.MaxClimbCmPerSec);
        const double Tacc = std::min(MaxBurn, (Config.MaxClimbCmPerSec - V0) / Config.ThrustAccelCmPerSec2);
        const double Tcr = std::max(0., MaxBurn - Tacc);
        const double Vend = V0 + Config.ThrustAccelCmPerSec2 * Tacc;
        const double Hburn = V0 * Tacc + 0.5 * Config.ThrustAccelCmPerSec2 * Tacc * Tacc + Config.MaxClimbCmPerSec * Tcr;
        const double Hcoast = (Vend * Vend) / (2.0 * Config.GravityCmPerSec2);
        return std::min(Config.MaxSurveyRiseCm, Hburn + Hcoast);
    }

    double BurnSecondsForRise(double RiseCm, double V0) const
    {
        if (RiseCm <= 0.) return 0.;
        // Solve Hburn(t) + Vend(t)^2 / (2g) >= RiseCm cleanly by small 0.05 s steps
        const double A = Config.ThrustAccelCmPerSec2;
        const double Vmax = Config.MaxClimbCmPerSec;
        const double G = Config.GravityCmPerSec2;
        double V = std::clamp(V0, 0., Vmax);
        double H = 0.;
        for (int Step = 0; Step < 80; ++Step)
        {
            if (H + (V * V) / (2. * G) >= RiseCm) return Step * 0.05;
            const double NextV = std::min(Vmax, V + A * 0.05);
            H += 0.5 * (V + NextV) * 0.05;
            V = NextV;
        }
        return 4.0;
    }

    struct FSurvey
    {
        bool bHasEligibleGun = false;
        bool bGroundClear = false;
        bool bReachable = false;
        double NeededRiseCm = -1.;
        uint64_t ClearedMounts = 0;
    };

    FSurvey SurveyRidge(const FCanyonArenaSim& Sim, const FCanyonMech& Self, int TargetIdx,
                        int FireChoice, FVec TargetPt) const
    {
        FSurvey Out{};
        const auto& Map = Sim.GetMap();
        const FVec Eye = Self.Eye();
        const double RangeM = Length(TargetPt - Eye) * 0.01;
        if (RangeM < Config.MinRangeM) return Out;

        const double HeatCap = std::max(1., Self.HeatSinks().Capacity);
        const double CurHeatFrac = Self.Arsenal.Heat / HeatCap;
        const double JumpHeatCap = (FireChoice == 2) ? Config.MaxJumpHeatAlpha : Config.MaxJumpHeatNormal;
        if (CurHeatFrac >= JumpHeatCap) return Out;
        const double FireCap = (FireChoice == 2) ? 0.94 : 0.80;
        const auto Online = Self.OnlineMounts();

        std::array<int, Armory::SocketCount> Eligible{};
        std::array<double, Armory::SocketCount> MountHeat{};
        int Count = 0;

        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        {
            const std::size_t U = static_cast<std::size_t>(Mt);
            const auto W = Self.Arsenal.MountedWeapon(Mt);
            if (!W || !Online[U] || !IsPrecisionGun(*W) || !Self.Arsenal.Groups.Members[U] || Self.Arsenal.Ammo(*W) == 0)
                continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            if (RangeM > Spec.MaxMeters || TimberWolf::DamageFraction(Spec, RangeM) < Config.MinDamageFrac)
                continue;
            const auto& Cyc = Self.Arsenal.Cycles[U];
            const bool ReadySoon = Self.Arsenal.CanStart(Mt, Online) ||
                (Cyc.ReadyAt - Self.Arsenal.Time <= Config.ReadyLeadSec) || (Cyc.ChargeStart >= 0.);
            if (!ReadySoon) continue;
            if ((Self.Arsenal.Heat + Spec.InstalledHeat()) / HeatCap > FireCap) continue;
            Eligible[static_cast<std::size_t>(Count)] = Mt;
            MountHeat[static_cast<std::size_t>(Count)] = Spec.InstalledHeat();
            ++Count;
        }

        if (Count == 0) return Out;
        Out.bHasEligibleGun = true;

        // 1. Check ground firing lane first (Rise == 0): if any eligible precision mount is already clear, DO NOT JUMP!
        if (Map.HasLineOfSight(Eye, TargetPt))
        {
            for (int K = 0; K < Count; ++K)
            {
                const int Mt = Eligible[static_cast<std::size_t>(K)];
                const FVec Mz = Self.MuzzleOrigin(Mt);
                if (Map.HasLineOfSight(Mz, TargetPt) &&
                    !WingmanBlockingSegment(Sim, Self, Mz, TargetPt, Config.WingmanLaneRadiusCm))
                {
                    Out.bGroundClear = true;
                    Out.NeededRiseCm = 0.;
                    Out.ClearedMounts |= uint64_t{1} << Mt;
                }
            }
            if (Out.bGroundClear) return Out;
        }

        // 2. Survey vertical rises within reachable apex & fuel/heat budget
        const double CurHeight = std::max(0., Self.Position.Z - Map.FloorHeightCm(Self.Position.X, Self.Position.Y));
        const double MaxAddRise = std::min(Config.MaxSurveyRiseCm - CurHeight, MaxReachableRiseCm(Self));
        if (MaxAddRise < Config.SurveyStepCm) return Out;

        const double FuelRate = std::max(0.05f, Self.Build.Loadout.JetFuelRate());
        const double V0 = std::max(0., Self.VerticalVelCmPerSec);
        int BestCount = 0;
        double FirstRise = -1.;

        for (double Rise = Config.SurveyStepCm; Rise <= MaxAddRise + 1.; Rise += Config.SurveyStepCm)
        {
            if (FirstRise > 0. && Rise > FirstRise + Config.SecondMountExtraCm) break;
            const double BurnSec = BurnSecondsForRise(Rise + Config.CoastMarginCm, V0);
            if (Self.JetFuel - BurnSec * FuelRate < Config.MinFuelReserve) break;

            const FVec Up{0., 0., Rise};
            if (!Map.HasLineOfSight(Eye + Up, TargetPt)) continue;

            uint64_t Mask = 0;
            int Cleared = 0;
            for (int K = 0; K < Count; ++K)
            {
                const int Mt = Eligible[static_cast<std::size_t>(K)];
                if ((Self.Arsenal.Heat + MountHeat[static_cast<std::size_t>(K)] + BurnSec * Config.JetHeatMarginPerSec) / HeatCap > FireCap)
                    continue;
                const FVec MzUp = Self.MuzzleOrigin(Mt) + Up;
                const FVec MzLip = MzUp - FVec{0., 0., Config.RidgeLipMarginCm};
                if (Map.HasLineOfSight(MzUp, TargetPt) && Map.HasLineOfSight(MzLip, TargetPt) &&
                    !WingmanBlockingSegment(Sim, Self, MzUp, TargetPt, Config.WingmanLaneRadiusCm))
                {
                    Mask |= uint64_t{1} << Mt;
                    ++Cleared;
                }
            }
            if (Cleared > BestCount)
            {
                if (FirstRise < 0.) FirstRise = Rise;
                BestCount = Cleared;
                Out.bReachable = true;
                Out.NeededRiseCm = CurHeight + Rise;
                Out.ClearedMounts = Mask;
                if (BestCount == Count) break;
            }
        }
        (void)TargetIdx;
        return Out;
    }

    int PickFreshTarget(const FCanyonArenaSim& Sim, const FCanyonMech& Self, const FTacticalAction& Act) const
    {
        const double Now = Sim.GetTime();
        auto Valid = [&](int Idx) -> bool {
            if (Idx < 0 || Idx >= static_cast<int>(Sim.GetMechs().size())) return false;
            const auto& E = Sim.GetMechs()[static_cast<std::size_t>(Idx)];
            if (E.Team == Self.Team) return false;
            const std::size_t U = static_cast<std::size_t>(Idx);
            return Self.EnemySeenDirect[U] || Self.EnemySpottedByAlly[U] ||
                   Now - Self.LastEnemySeenTime[U] <= Config.MaxTrackAgeSec;
        };
        if (Valid(Self.IntentVictim)) return Self.IntentVictim;
        const int Sel = Sim.SelectTargetForAction(Self, Act.TargetChoice, Sim.AlliedFocusTarget(Self));
        return Valid(Sel) ? Sel : -1;
    }

    bool AnyPrecisionReleasedSince(const FCanyonMech& Self, double ArsenalTime) const
    {
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        {
            const auto W = Self.Arsenal.MountedWeapon(Mt);
            if (W && IsPrecisionGun(*W) &&
                Self.Arsenal.Cycles[static_cast<std::size_t>(Mt)].LastEmission > ArsenalTime + 1.e-6)
                return true;
        }
        return false;
    }

    bool AnyPrecisionMuzzleClearNow(const FCanyonArenaSim& Sim, const FCanyonMech& Self, FVec TargetPt,
                                    uint64_t MountMask, int* OutClearCount = nullptr, int* OutPlannedCount = nullptr) const
    {
        const auto& Map = Sim.GetMap();
        const auto Online = Self.OnlineMounts();
        const FVec Eye = Self.Eye();
        if (!Map.HasLineOfSight(Eye, TargetPt))
        {
            if (OutClearCount) *OutClearCount = 0;
            if (OutPlannedCount) *OutPlannedCount = 0;
            return false;
        }
        int Cleared = 0, Planned = 0;
        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        {
            const std::size_t U = static_cast<std::size_t>(Mt);
            const auto W = Self.Arsenal.MountedWeapon(Mt);
            if (!W || !Online[U] || !IsPrecisionGun(*W) || Self.Arsenal.Ammo(*W) == 0) continue;
            const bool InPlan = MountMask == 0 || ((MountMask & (uint64_t{1} << Mt)) != 0);
            if (!InPlan) continue;
            const auto& Cyc = Self.Arsenal.Cycles[U];
            const bool ActiveOrReady = Self.Arsenal.CanStart(Mt, Online) ||
                (Cyc.ReadyAt - Self.Arsenal.Time <= 0.15) || (Cyc.ChargeStart >= 0.);
            if (!ActiveOrReady) continue;
            ++Planned;
            const FVec Mz = Self.MuzzleOrigin(Mt);
            if (Map.HasLineOfSight(Mz, TargetPt) &&
                !WingmanBlockingSegment(Sim, Self, Mz, TargetPt, Config.WingmanLaneRadiusCm))
                ++Cleared;
        }
        if (OutClearCount) *OutClearCount = Cleared;
        if (OutPlannedCount) *OutPlannedCount = Planned;
        return Cleared > 0;
    }

    // 30 Hz command-layer hook (FCanyonPoptartHook)
    void RefineCommand(const FCanyonArenaSim& Sim, FCanyonMech& Self, const FTacticalAction& Act,
                       MechBot::FCommand& Cmd, double) override
    {
        if (Self.Index < 0 || Self.Index >= kMaxMechs) return;
        if (!Enabled[static_cast<std::size_t>(Self.Team & 1)]) return;
        if (!IsCapable(Self)) return;

        auto& St = Seats[static_cast<std::size_t>(Self.Index)];
        const double Now = Sim.GetTime();

        if (!Self.ReactorOnline())
        {
            St.bPeeking = St.bDropping = St.bBraking = false;
            Cmd.bJets = false;
            return;
        }

        if (Self.bGrounded)
        {
            St.bDropping = false;
            if (St.bPeeking && Now - St.PeekStartedAt > 0.20)
            {
                St.bPeeking = false;
                St.NextPeekAt = std::max(St.NextPeekAt, Now + Config.AbortCooldownSec);
            }
        }

        // If dropping back behind cover after a peek, never re-ignite jets mid-fall
        if (St.bDropping)
        {
            Cmd.bJets = false;
            Cmd.Drive = 0.f;
            return;
        }

        const bool bFiringIntent = (Act.FireChoice != 0 && Act.FireChoice != 4);
        const int TargetIdx = PickFreshTarget(Sim, Self, Act);

        if (!bFiringIntent || TargetIdx < 0)
        {
            if (St.bPeeking)
            {
                St.bPeeking = false;
                St.bDropping = !Self.bGrounded;
                St.NextPeekAt = Now + Config.AbortCooldownSec;
            }
            St.bBraking = false;
            Cmd.bJets = false;
            return;
        }

        const FVec TargetPt = KnownTargetPoint(Sim, Self, TargetIdx);

        // Grounded: decide whether to veto bad jumps, brake before takeoff, or start a verified ridge peek
        if (Self.bGrounded && !St.bPeeking)
        {
            if (Cmd.bTwisting)
            {
                St.bBraking = false;
                Cmd.bJets = false;
                return;
            }
            if (Now >= St.NextSurveyAt || St.SurveyTarget != TargetIdx || Cmd.bJets || St.bBraking)
            {
                const auto S = SurveyRidge(Sim, Self, TargetIdx, Act.FireChoice, TargetPt);
                St.NextSurveyAt = Now + 0.08;
                St.SurveyTarget = TargetIdx;
                St.bSurveyGroundClear = S.bGroundClear;
                St.bSurveyReachable = S.bReachable;
                St.SurveyRiseCm = S.NeededRiseCm;
                St.SurveyMounts = S.ClearedMounts;
            }

            // Veto any jet request if a grounded precision lane is already open or crest is unreachable/dry/hot
            if (St.bSurveyGroundClear || !St.bSurveyReachable || St.SurveyRiseCm <= 0.)
            {
                St.bBraking = false;
                Cmd.bJets = false;
                return;
            }

            if (Self.JetFuel < Config.MinFuelToStart || Now < St.NextPeekAt)
            {
                St.bBraking = false;
                Cmd.bJets = false;
                return;
            }

            // Brake excessive forward speed toward the ridge before vertical liftoff so we drop back into cover
            const FVec ToTarget2D{TargetPt.X - Self.Position.X, TargetPt.Y - Self.Position.Y, 0.};
            const double Dist2D = std::max(1., Length2D(ToTarget2D));
            const FVec Fwd2D = Direction(Self.LegYaw, 0.);
            const double VelToward = Self.Speed * Dot(Fwd2D, ToTarget2D * (1. / Dist2D));
            if (VelToward > Config.MaxLaunchForwardCmPerSec)
            {
                if (!St.bBraking) { St.bBraking = true; St.BrakeStartAt = Now; }
                if (Now - St.BrakeStartAt < Config.MaxBrakeWaitSec)
                {
                    Cmd.Drive = 0.f;
                    Cmd.bJets = false;
                    return;
                }
            }
            St.bBraking = false;

            // Launch verified vertical ridge peek!
            St.bPeeking = true;
            St.TargetIdx = TargetIdx;
            St.TargetRiseCm = St.SurveyRiseCm;
            St.PeekStartedAt = Now;
            St.PeekArsenalTime = Self.Arsenal.Time;
            St.FirstClearAt = -1.;
            St.FirstReleaseAt = -1.;
            St.PlannedMounts = St.SurveyMounts;
            Cmd.Drive = 0.f;
            Cmd.bJets = true;
            PrechargeGaussDuringPeek(Sim, Self, TargetIdx, TargetPt, St, Cmd, false);
            return;
        }

        // Active peek (airborne climb / coast / apex release)
        if (St.bPeeking)
        {
            const auto& Map = Sim.GetMap();
            const double Height = std::max(0., Self.Position.Z - Map.FloorHeightCm(Self.Position.X, Self.Position.Y));
            const double Vz = Self.VerticalVelCmPerSec;
            const bool Released = AnyPrecisionReleasedSince(Self, St.PeekArsenalTime);
            if (Released && St.FirstReleaseAt < 0.) St.FirstReleaseAt = Now;

            // Check if a paired Gauss is still charging/releasing right after a PPC fired
            bool bGaussPending = false;
            if (Released)
            {
                const auto Online = Self.OnlineMounts();
                for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
                {
                    const auto W = Self.Arsenal.MountedWeapon(Mt);
                    if (!W || !Online[static_cast<std::size_t>(Mt)]) continue;
                    if (TimberWolf::WeaponDefinition(*W).Projectile.Charge > 0. &&
                        Self.Arsenal.Cycles[static_cast<std::size_t>(Mt)].ChargeStart >= 0. &&
                        Self.Arsenal.Cycles[static_cast<std::size_t>(Mt)].LastEmission <= St.PeekArsenalTime + 1.e-6)
                        bGaussPending = true;
                }
            }

            if (Released && (!bGaussPending || Now - St.FirstReleaseAt >= Config.DualFollowupSec))
            {
                St.bPeeking = false;
                St.bDropping = !Self.bGrounded;
                St.NextPeekAt = Now + Config.PostShotCooldownSec;
                Cmd.bJets = false;
                Cmd.Drive = 0.f;
                return;
            }

            if (Now - St.PeekStartedAt > Config.MaxPeekSec || Self.JetFuel < Config.MinFuelHold ||
                (St.FirstClearAt >= 0. && Now - St.FirstClearAt >= Config.MaxClearHoldSec))
            {
                St.bPeeking = false;
                St.bDropping = !Self.bGrounded;
                St.NextPeekAt = Now + Config.AbortCooldownSec;
                Cmd.bJets = false;
                Cmd.Drive = 0.f;
                return;
            }

            // Hold horizontal drive neutral so vertical peek drops back behind cover
            Cmd.Drive = 0.f;

            int ClearedNow = 0, PlannedNow = 0;
            const bool AnyClearNow = AnyPrecisionMuzzleClearNow(Sim, Self, TargetPt, St.PlannedMounts, &ClearedNow, &PlannedNow);
            if (AnyClearNow && St.FirstClearAt < 0.) St.FirstClearAt = Now;

            const double CoastApex = Height + (Vz > 0. ? (Vz * Vz) / (2.0 * Config.GravityCmPerSec2) : 0.);
            const bool AllPlannedClear = AnyClearNow && (ClearedNow >= std::max(1, PlannedNow));
            const bool CoastSufficient = Config.bCutJetsForCoastAim && Vz > 120. &&
                                         CoastApex >= St.TargetRiseCm + Config.CoastMarginCm;

            if (AllPlannedClear || CoastSufficient || (AnyClearNow && Now - St.FirstClearAt >= 0.10))
            {
                // Cut thrust so upward coast clears crest with !bJetsActive (zero aim shake on Windows!)
                Cmd.bJets = false;
            }
            else if (Vz < -50. && Height > 50. && !AnyClearNow)
            {
                // Already falling without clearing: drop cleanly instead of bouncing
                St.bPeeking = false;
                St.bDropping = true;
                St.NextPeekAt = Now + Config.AbortCooldownSec;
                Cmd.bJets = false;
                return;
            }
            else
            {
                Cmd.bJets = true;
            }

            PrechargeGaussDuringPeek(Sim, Self, TargetIdx, TargetPt, St, Cmd, AnyClearNow);
        }
        else if (!Self.bGrounded)
        {
            // Airborne from a non-assist jump (shouldn't happen when assist controls jets): never hover pointlessly
            Cmd.bJets = false;
        }
    }

    // Per-mount precision muzzle clearance gate right before FArsenal::Advance (matches Windows RangeWeapons.cpp:566-609).
    bool BuildClearToFire(const FCanyonArenaSim& Sim, const FCanyonMech& Self, const MechBot::FCommand& Cmd,
                          TimberWolf::FOnlineMounts& OutClear) override
    {
        if (!Config.bMuzzleCoverGate) return false;
        if (Self.Index < 0 || Self.Index >= kMaxMechs) return false;
        if (!Enabled[static_cast<std::size_t>(Self.Team & 1)]) return false;
        if (!IsCapable(Self)) return false;

        const unsigned Requested = Cmd.Trigger | Cmd.TappedGroups;
        const auto Online = Self.OnlineMounts();
        OutClear.fill(true);
        bool bGatedAny = false;

        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        {
            const std::size_t U = static_cast<std::size_t>(Mt);
            const auto W = Self.Arsenal.MountedWeapon(Mt);
            if (!W || !Online[U] || !IsPrecisionGun(*W)) continue;
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            const auto& Cyc = Self.Arsenal.Cycles[U];
            const unsigned GroupMask = Self.Arsenal.Groups.Members[U];
            const bool IsChargeGun = Def.Projectile.Charge > 0.;

            if (!(Requested & GroupMask) && Cyc.ChargeStart < 0.) continue;

            // Lifting the Gauss trigger without explicit release intent (cooling/twisting/aborted peek) must not discharge.
            if (IsChargeGun && Cyc.ChargeStart >= 0. && !(Cmd.ChargedReleaseMounts & (uint64_t{1} << Mt)))
            {
                OutClear[U] = false;
                bGatedAny = true;
                continue;
            }

            // Hold precision fire while jets are still actively thrusting upward during a planned coast-aim peek
            // if upward momentum is about to carry the barrel clear cleanly (prevents shaken release on Windows).
            const auto& St = Seats[static_cast<std::size_t>(Self.Index)];
            if (Config.bCutJetsForCoastAim && St.bPeeking && !Self.bGrounded &&
                Self.bJetsActive && Self.VerticalVelCmPerSec > 0.)
            {
                OutClear[U] = false;
                bGatedAny = true;
                continue;
            }

            const FVec ViewAxis = Self.AimAxisForMount(Mt);
            const FVec Eye = Self.Eye();
            const FVec Origin = Self.MuzzleOrigin(Mt);
            const auto Sight = TraceObservableSight(Sim, Self, Eye, Eye + ViewAxis * 600000.);
            const FVec Dir = Sight.DirectionFrom(Origin, ViewAxis);
            const double Depth = Sight.Mech >= 0
                ? (Length(Sight.Point - Origin) + 1.)
                : (Cmd.AimDistanceCm > 0. ? Cmd.AimDistanceCm - Dot(Origin - Eye, Dir) - 400. : Spec.MaxMeters * 100.);
            const double Reach = std::min(Depth, Spec.MaxMeters * 100.);
            if (Reach <= 0.) continue;

            const FVec End = Origin + Dir * Reach;
            bool TerrainBlocked = Sim.GetMap().RaycastWorld(Origin, End) < 1.0;
            if (!TerrainBlocked && Reach > 1800.)
            {
                // Enforce fine near-ridge clearance + vertical lip margin so bolts never clip a 4 m cell edge.
                const double NearSpan = std::min(Reach - 400., 18000.);
                if (NearSpan > 800.)
                {
                    const FVec LipOrigin = Origin - FVec{0., 0., Config.RidgeLipMarginCm};
                    if (!Sim.GetMap().HasLineOfSight(Origin, Origin + Dir * NearSpan) ||
                        !Sim.GetMap().HasLineOfSight(LipOrigin, LipOrigin + Dir * NearSpan))
                    {
                        TerrainBlocked = true;
                    }
                }
            }
            const bool FriendlyBlocked = WingmanBlockingSegment(Sim, Self, Origin, End, Config.WingmanLaneRadiusCm);
            if (TerrainBlocked || FriendlyBlocked)
            {
                OutClear[U] = false;
                bGatedAny = true;
            }
        }
        return bGatedAny;
    }

    // Optional 6 Hz action-layer wrapper (for ablation or callers without FCanyonPoptartHook).
    void RefineAction(const FCanyonArenaSim& Sim, int MechIdx, FTacticalAction& Act)
    {
        if (MechIdx < 0 || MechIdx >= static_cast<int>(Sim.GetMechs().size())) return;
        const auto& Self = Sim.GetMechs()[static_cast<std::size_t>(MechIdx)];
        if (!Enabled[static_cast<std::size_t>(Self.Team & 1)] || !Self.ReactorOnline() || !IsCapable(Self)) return;

        auto& St = Seats[static_cast<std::size_t>(MechIdx)];
        const double Now = Sim.GetTime();
        if (Self.bGrounded)
        {
            St.bDropping = false;
            if (St.bPeeking && Now - St.PeekStartedAt > 0.20) St.bPeeking = false;
        }
        if (St.bDropping) { Act.JumpJet = -1.f; Act.MoveForward = 0.f; Act.MoveStrafe = 0.f; return; }

        const bool bFiringIntent = (Act.FireChoice != 0 && Act.FireChoice != 4);
        const int TargetIdx = PickFreshTarget(Sim, Self, Act);
        if (!bFiringIntent || TargetIdx < 0)
        {
            St.bPeeking = false;
            St.bDropping = !Self.bGrounded;
            Act.JumpJet = -1.f;
            return;
        }
        const FVec TargetPt = KnownTargetPoint(Sim, Self, TargetIdx);
        if (Self.bGrounded && !St.bPeeking)
        {
            const auto S = SurveyRidge(Sim, Self, TargetIdx, Act.FireChoice, TargetPt);
            if (S.bGroundClear || !S.bReachable || S.NeededRiseCm <= 0. || Self.JetFuel < Config.MinFuelToStart || Now < St.NextPeekAt)
            {
                Act.JumpJet = -1.f;
                return;
            }
            St.bPeeking = true;
            St.TargetIdx = TargetIdx;
            St.TargetRiseCm = S.NeededRiseCm;
            St.PeekStartedAt = Now;
            St.PeekArsenalTime = Self.Arsenal.Time;
            St.FirstClearAt = -1.;
            St.PlannedMounts = S.ClearedMounts;
            Act.MoveForward = 0.f;
            Act.MoveStrafe = 0.f;
            Act.TorsoTwist = 0.f;
            Act.JumpJet = 0.85f;
            return;
        }
        if (St.bPeeking)
        {
            const double Height = std::max(0., Self.Position.Z - Sim.GetMap().FloorHeightCm(Self.Position.X, Self.Position.Y));
            const double Vz = Self.VerticalVelCmPerSec;
            const double CoastApex = Height + (Vz > 0. ? (Vz * Vz) / (2.0 * Config.GravityCmPerSec2) : 0.);
            const bool Released = AnyPrecisionReleasedSince(Self, St.PeekArsenalTime);
            const bool ClearNow = AnyPrecisionMuzzleClearNow(Sim, Self, TargetPt, St.PlannedMounts);
            if (ClearNow && St.FirstClearAt < 0.) St.FirstClearAt = Now;
            if (Released || Now - St.PeekStartedAt > Config.MaxPeekSec || Self.JetFuel < Config.MinFuelHold ||
                (St.FirstClearAt >= 0. && Now - St.FirstClearAt >= Config.MaxClearHoldSec))
            {
                St.bPeeking = false;
                St.bDropping = !Self.bGrounded;
                St.NextPeekAt = Now + (Released ? Config.PostShotCooldownSec : Config.AbortCooldownSec);
                Act.JumpJet = -1.f;
                Act.MoveForward = 0.f;
                Act.MoveStrafe = 0.f;
                return;
            }
            Act.MoveForward = 0.f;
            Act.MoveStrafe = 0.f;
            Act.TorsoTwist = 0.f;
            Act.JumpJet = (ClearNow || (Vz > 120. && CoastApex >= St.TargetRiseCm + Config.CoastMarginCm)) ? -1.f : 0.85f;
        }
    }

private:
    void PrechargeGaussDuringPeek(const FCanyonArenaSim& Sim, const FCanyonMech& Self, int TargetIdx, FVec TargetPt,
                                  const FCanyonPoptartSeatState& St, MechBot::FCommand& Cmd, bool AnyClearNow) const
    {
        if (!Config.bPrechargeGauss) return;
        const auto Online = Self.OnlineMounts();
        const double YawErr = std::abs(DeltaAngle(Self.LegYaw + Self.TorsoYaw, YawOf(TargetPt - Self.Eye())));
        if (YawErr > 28.) return;

        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        {
            const std::size_t U = static_cast<std::size_t>(Mt);
            const auto W = Self.Arsenal.MountedWeapon(Mt);
            if (!W || !Online[U]) continue;
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            if (Def.Projectile.Charge <= 0.) continue;
            const unsigned GroupMask = Self.Arsenal.Groups.Members[U];
            if (!GroupMask || Self.Arsenal.Ammo(*W) == 0) continue;
            if (St.PlannedMounts && !(St.PlannedMounts & (uint64_t{1} << Mt))) continue;

            const auto& Cyc = Self.Arsenal.Cycles[U];
            const bool ThisClear = AnyClearNow &&
                Sim.GetMap().HasLineOfSight(Self.MuzzleOrigin(Mt), TargetPt) &&
                !WingmanBlockingSegment(Sim, Self, Self.MuzzleOrigin(Mt), TargetPt, Config.WingmanLaneRadiusCm);

            if (Cyc.ChargeStart < 0.)
            {
                // Start winding up Gauss behind cover as we ascend so it hits full charge right at crest
                if (Self.Arsenal.CanStart(Mt, Online))
                    Cmd.Trigger |= GroupMask;
            }
            else if (!ThisClear || TargetIdx < 0 || !Self.EnemySeenDirect[static_cast<std::size_t>(TargetIdx)])
            {
                // Keep holding charge while rising behind cover so it never cancels before clearing
                Cmd.Trigger |= GroupMask;
                Cmd.ChargedReleaseMounts &= ~(uint64_t{1} << Mt);
            }
            else if (Cyc.bAtFullCharge && Self.bJetsActive && Self.VerticalVelCmPerSec > 0. && Config.bCutJetsForCoastAim)
            {
                // Wait one tick for jet cutoff so Gauss releases shake-free
                Cmd.Trigger |= GroupMask;
                Cmd.ChargedReleaseMounts &= ~(uint64_t{1} << Mt);
            }
        }
    }
};

} // namespace CanyonAI2017
