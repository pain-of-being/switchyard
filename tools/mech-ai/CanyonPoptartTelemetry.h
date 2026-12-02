#pragma once

// Read-only 30 Hz behavioral telemetry for Canyon Network poptart regression validation.
//
// Implements FCanyonMatchObserver (observation-only, never mutates gameplay state) across every
// seat in a match and separates each stage of the physical jump-shot funnel:
//   1. Takeoff (a powered hop) & its pre-launch validity context
//   2. Eye-only exposure vs usable precision gun (PPC / ER PPC / Gauss) muzzle exposure
//   3. Actual airborne precision release:
//        - height-opened muzzle-clear vs ridge-clip (near-world terrain impact short of target)
//        - clean zero-shake aim (!bJetsActive or Vz <= 0, matching Windows RangeJetAim cutoff)
//          vs powered-ascent shaken aim (bJetsActive && Vz > 0)
//        - PPC vs Gauss vs dual Gauss+PPC airborne release & Gauss charge cancellations
//   4. Attributable physical consequences (airborne precision enemy damage, friendly fire,
//      flight exposure seconds, damage taken during flight/landing, grounded ridge clips)
//   5. Landing outcome (completed return behind mutual cover vs exposed landing)

#include "CanyonTacticalGym.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <ostream>
#include <vector>

namespace CanyonAI2017
{

inline bool IsPrecisionPoptartWeapon(TimberWolf::EWeapon Weapon)
{
    const auto& Def = TimberWolf::WeaponDefinition(Weapon);
    return Def.IsPPC() || Def.Projectile.Charge > 0.;
}

inline bool IsPoptartCapableMech(const FCanyonMech& M)
{
    if (!M.HasJumpJets()) return false;
    for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        const auto W = M.Arsenal.MountedWeapon(Mount);
        if (W && IsPrecisionPoptartWeapon(*W)) return true;
    }
    return false;
}

struct FPoptartStats
{
    // Stage 1: Takeoffs (hops) & launch context
    int JetRequestTicks = 0;
    int Takeoffs = 0;
    int CoveredRidgeTakeoffs = 0;       // Eye hidden behind cover, valid fresh target, ready prec gun, reachable crest
    int CrestTrapTakeoffs = 0;          // Eye clear on ground, but ALL ready prec muzzles blocked by ridge crest
    int ReadyGroundLaneTakeoffs = 0;    // Negative: ready precision muzzle ALREADY had clear ground lane
    int CliffUnreachableTakeoffs = 0;   // Negative: crest too tall to expose any precision muzzle within max jump height
    int HotOrCoolingTakeoffs = 0;       // Negative: cooling (FireChoice==0), escaping (4), or insufficient heat headroom
    int DryCooldownTakeoffs = 0;        // Negative: no precision weapon ready within 0.45 s
    int OutOfRangeTakeoffs = 0;         // Negative: target beyond max range of all precision weapons
    int NoTrackTakeoffs = 0;            // Negative: no valid fresh enemy track (<= 8 s)

    // Stage 2: Exposure distinction (hop vs eye-only vs usable precision gun)
    int ExposedEyeFlights = 0;          // Height >= 100 cm opened eye LOS that was blocked at ground height
    int ExposedUsableGunFlights = 0;    // Height >= 100 cm opened ready/charging precision muzzle LOS blocked at ground

    // Stage 3: Actual airborne precision releases
    int AirAnyShotFlights = 0;          // Any unguided weapon emitted while airborne
    int AirPrecShotFlights = 0;         // Flights with >= 1 airborne precision (PPC/Gauss) release
    int AirPrecClearFlights = 0;        // Height >= 100 cm, muzzle ray clears terrain, blocked at ground height
    int AirPrecRidgeClipFlights = 0;    // Release-time muzzle ray intercepted terrain strictly short of target
    int AirPrecCleanAimFlights = 0;     // Clear airborne precision release with zero-shake aim (!bJets || Vz <= 0)
    int AirPrecShakenFlights = 0;       // Clear airborne precision release during powered ascent (shaken on Windows)
    int AirPpcBolts = 0;
    int AirGaussBolts = 0;
    int AirPrecClearBolts = 0;
    int AirPrecNearWorldBolts = 0;   // Short terrain intercepts on the release-time muzzle ray.
    int ActualAirClipBolts = 0, ActualAirClipFlights = 0; // Actual flight stopped on terrain short of the launch target.
    int DualGaussPpcAirFlights = 0;
    int AirGaussCancels = 0;

    // Stage 4: Ground precision shots & physical consequences
    int GroundPrecBolts = 0;
    int GroundPrecNearWorldBolts = 0;
    double AirPrecEnemyDamage = 0.;
    double AirPrecFriendlyDamage = 0.;
    double FlightExposureSeconds = 0.;
    double FlightDamageTaken = 0.;
    double TotalEnemyDamage = 0.;
    double TotalFriendlyDamage = 0.;
    double TotalDamageTaken = 0.;
    double PeakFlightHeightCm = 0.;

    // Stage 5: Landing & cover return
    int Landings = 0;
    int LandedBehindCover = 0;          // After clear air precision shot: dropped >= 50cm & rehid behind mutual cover >= 9 ticks
    int StrictProtectedCycles = 0;      // Same, AND started mutually protected behind cover at takeoff
    int LandedExposed = 0;              // Released clear air precision shot, did NOT re-establish cover after landing

    void Add(const FPoptartStats& O)
    {
        JetRequestTicks += O.JetRequestTicks;
        Takeoffs += O.Takeoffs;
        CoveredRidgeTakeoffs += O.CoveredRidgeTakeoffs;
        CrestTrapTakeoffs += O.CrestTrapTakeoffs;
        ReadyGroundLaneTakeoffs += O.ReadyGroundLaneTakeoffs;
        CliffUnreachableTakeoffs += O.CliffUnreachableTakeoffs;
        HotOrCoolingTakeoffs += O.HotOrCoolingTakeoffs;
        DryCooldownTakeoffs += O.DryCooldownTakeoffs;
        OutOfRangeTakeoffs += O.OutOfRangeTakeoffs;
        NoTrackTakeoffs += O.NoTrackTakeoffs;
        ExposedEyeFlights += O.ExposedEyeFlights;
        ExposedUsableGunFlights += O.ExposedUsableGunFlights;
        AirAnyShotFlights += O.AirAnyShotFlights;
        AirPrecShotFlights += O.AirPrecShotFlights;
        AirPrecClearFlights += O.AirPrecClearFlights;
        AirPrecRidgeClipFlights += O.AirPrecRidgeClipFlights;
        AirPrecCleanAimFlights += O.AirPrecCleanAimFlights;
        AirPrecShakenFlights += O.AirPrecShakenFlights;
        AirPpcBolts += O.AirPpcBolts;
        AirGaussBolts += O.AirGaussBolts;
        AirPrecClearBolts += O.AirPrecClearBolts;
        AirPrecNearWorldBolts += O.AirPrecNearWorldBolts;
        ActualAirClipBolts += O.ActualAirClipBolts;
        ActualAirClipFlights += O.ActualAirClipFlights;
        DualGaussPpcAirFlights += O.DualGaussPpcAirFlights;
        AirGaussCancels += O.AirGaussCancels;
        GroundPrecBolts += O.GroundPrecBolts;
        GroundPrecNearWorldBolts += O.GroundPrecNearWorldBolts;
        AirPrecEnemyDamage += O.AirPrecEnemyDamage;
        AirPrecFriendlyDamage += O.AirPrecFriendlyDamage;
        FlightExposureSeconds += O.FlightExposureSeconds;
        FlightDamageTaken += O.FlightDamageTaken;
        TotalEnemyDamage += O.TotalEnemyDamage;
        TotalFriendlyDamage += O.TotalFriendlyDamage;
        TotalDamageTaken += O.TotalDamageTaken;
        PeakFlightHeightCm = std::max(PeakFlightHeightCm, O.PeakFlightHeightCm);
        Landings += O.Landings;
        LandedBehindCover += O.LandedBehindCover;
        StrictProtectedCycles += O.StrictProtectedCycles;
        LandedExposed += O.LandedExposed;
    }

    static void WriteCsvHeader(std::ostream& Out)
    {
        Out << "takeoffs,covered_to,crest_trap_to,ready_gnd_to,cliff_to,hot_to,dry_to,oor_to,notrk_to,"
               "exposed_eye,exposed_gun,air_any_flights,air_prec_flights,air_prec_clear,air_prec_clip,"
               "clean_aim_flights,shaken_flights,air_ppc_bolts,air_gauss_bolts,air_clear_bolts,air_clip_bolts,"
               "dual_air_flights,air_gauss_cancels,gnd_prec_bolts,gnd_clip_bolts,"
               "air_prec_dmg,air_prec_ff,flight_exp_s,flight_dmg_taken,total_dmg,total_ff,total_taken,"
               "landings,landed_cover,strict_cycles,landed_exposed,peak_height_cm,actual_air_clip_bolts,actual_air_clip_flights";
    }

    void WriteCsvRow(std::ostream& Out) const
    {
        Out << Takeoffs << ',' << CoveredRidgeTakeoffs << ',' << CrestTrapTakeoffs << ','
            << ReadyGroundLaneTakeoffs << ',' << CliffUnreachableTakeoffs << ','
            << HotOrCoolingTakeoffs << ',' << DryCooldownTakeoffs << ','
            << OutOfRangeTakeoffs << ',' << NoTrackTakeoffs << ','
            << ExposedEyeFlights << ',' << ExposedUsableGunFlights << ','
            << AirAnyShotFlights << ',' << AirPrecShotFlights << ','
            << AirPrecClearFlights << ',' << AirPrecRidgeClipFlights << ','
            << AirPrecCleanAimFlights << ',' << AirPrecShakenFlights << ','
            << AirPpcBolts << ',' << AirGaussBolts << ','
            << AirPrecClearBolts << ',' << AirPrecNearWorldBolts << ','
            << DualGaussPpcAirFlights << ',' << AirGaussCancels << ','
            << GroundPrecBolts << ',' << GroundPrecNearWorldBolts << ','
            << AirPrecEnemyDamage << ',' << AirPrecFriendlyDamage << ','
            << FlightExposureSeconds << ',' << FlightDamageTaken << ','
            << TotalEnemyDamage << ',' << TotalFriendlyDamage << ',' << TotalDamageTaken << ','
            << Landings << ',' << LandedBehindCover << ',' << StrictProtectedCycles << ','
            << LandedExposed << ',' << PeakFlightHeightCm << ',' << ActualAirClipBolts << ',' << ActualAirClipFlights;
    }
};

class FCanyonPoptartObserver : public FCanyonMatchObserver
{
public:
    std::array<FPoptartStats, kMaxMechs> BySeat{};
    std::array<bool, kMaxMechs> SeatCapable{};
    int SeatCount = 0;

    void Reset(const FCanyonArenaSim& Sim)
    {
        BySeat = {};
        SeatCapable = {};
        Flights = {};
        PreLaunch = {};
        PendingBolts = {};
        ClippedFlights = {};
        for (auto& Row : PrevChargeStart) Row.fill(-1.);
        PrevArsenalTime.fill(0.);
        SeatCount = static_cast<int>(Sim.GetMechs().size());
        for (const auto& M : Sim.GetMechs())
            SeatCapable[static_cast<std::size_t>(M.Index)] = IsPoptartCapableMech(M);
    }

    void Finalize(const FCanyonArenaSim& Sim)
    {
        for (const auto& M : Sim.GetMechs())
        {
            const std::size_t I = static_cast<std::size_t>(M.Index);
            auto& F = Flights[I];
            if (F.Active && F.AirPrecClear && !F.Completed)
            {
                ++BySeat[I].LandedExposed;
                F.Active = false;
            }
            BySeat[I].TotalEnemyDamage = M.EnemyDamageDealt;
            BySeat[I].TotalFriendlyDamage = M.FriendlyDamageDealt;
            BySeat[I].TotalDamageTaken = M.DamageTakenHull + M.DamageTakenShield;
        }
    }

    FPoptartStats AggregateTeam(const FCanyonArenaSim& Sim, int Team, bool CapableOnly = true) const
    {
        FPoptartStats Total;
        for (const auto& M : Sim.GetMechs())
        {
            if (M.Team != Team) continue;
            const std::size_t I = static_cast<std::size_t>(M.Index);
            if (CapableOnly && !SeatCapable[I]) continue;
            Total.Add(BySeat[I]);
        }
        return Total;
    }

    void OnCommand(const FCanyonArenaSim& Sim, const FCanyonMech& M, const FCanyonFireTrace&,
                   const FTacticalAction& Act, const MechBot::FCommand& Cmd) override
    {
        if (M.Index < 0 || M.Index >= kMaxMechs || !M.ReactorOnline()) return;
        const std::size_t I = static_cast<std::size_t>(M.Index);
        if (Cmd.bJets || Act.JumpJet > 0.15f) ++BySeat[I].JetRequestTicks;
        if (!M.bGrounded || !Cmd.bJets) return;

        auto& Pre = PreLaunch[I];
        Pre = {};
        Pre.Valid = true;
        Pre.TargetIdx = M.IntentVictim;
        const auto& Mechs = Sim.GetMechs();
        const auto& Map = Sim.GetMap();
        const double Now = Sim.GetTime();

        if (Pre.TargetIdx < 0 || Pre.TargetIdx >= static_cast<int>(Mechs.size()) ||
            !Mechs[static_cast<std::size_t>(Pre.TargetIdx)].Alive() ||
            Mechs[static_cast<std::size_t>(Pre.TargetIdx)].Team == M.Team ||
            Now - M.LastEnemySeenTime[static_cast<std::size_t>(Pre.TargetIdx)] > 8.0)
        {
            Pre.NoTrack = true;
            return;
        }

        const auto& E = Mechs[static_cast<std::size_t>(Pre.TargetIdx)];
        const FVec Eye = M.Eye();
        const FVec Hull = E.RegionCenter(ERegion::Hull);
        const double RangeM = Length(Hull - Eye) * 0.01;
        const double HeatCap = std::max(1., M.HeatSinks().Capacity);
        const double FireCap = Act.FireChoice == 2 ? 0.94 : 0.80;

        bool AnyInRange = false, AnyReady = false, AnyHeatRoom = false;
        bool AnyGroundMuzzleClear = false, AnyReachableCrest = false;
        const auto Online = M.OnlineMounts();
        const double FuelRate = std::max(0.05f, M.Build.Loadout.JetFuelRate());
        const double MaxBurn = std::max(0., (M.JetFuel - 0.12) / FuelRate);
        const double Tacc = std::min(MaxBurn, 1450. / 1850.);
        const double Vend = 1850. * Tacc;
        const double MaxApex = std::min(3200., 0.5 * 1850. * Tacc * Tacc + 1450. * std::max(0., MaxBurn - Tacc) +
                                        (Vend * Vend) / (2. * 980.));

        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
        {
            const auto W = M.Arsenal.MountedWeapon(Mt);
            if (!W || !Online[static_cast<std::size_t>(Mt)] || !IsPrecisionPoptartWeapon(*W) || M.Arsenal.Ammo(*W) == 0)
                continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            if (RangeM > Spec.MaxMeters) continue;
            AnyInRange = true;
            const bool ReadySoon = M.Arsenal.CanStart(Mt, Online) ||
                M.Arsenal.Cycles[static_cast<std::size_t>(Mt)].ReadyAt - M.Arsenal.Time <= 0.45 ||
                M.Arsenal.Cycles[static_cast<std::size_t>(Mt)].ChargeStart >= 0.;
            if (ReadySoon)
            {
                AnyReady = true;
                if ((M.Arsenal.Heat + Spec.InstalledHeat()) / HeatCap <= FireCap) AnyHeatRoom = true;
                const FVec Mz = M.MuzzleOrigin(Mt);
                if (Map.HasLineOfSight(Eye, Hull) && Map.HasLineOfSight(Mz, Hull))
                    AnyGroundMuzzleClear = true;
                if (!AnyReachableCrest)
                {
                    for (double Lift = 150.; Lift <= MaxApex; Lift += 150.)
                    {
                        const FVec Up{0., 0., Lift};
                        if (Map.HasLineOfSight(Eye + Up, Hull) && Map.HasLineOfSight(Mz + Up, Hull))
                        {
                            AnyReachableCrest = true;
                            break;
                        }
                    }
                }
            }
        }

        const bool EyeClearGnd = Map.HasLineOfSight(Eye, Hull);
        Pre.StartedHidden = !EyeClearGnd;
        Pre.StartedProtected = Pre.StartedHidden && !Map.HasLineOfSight(E.Eye(), M.RegionCenter(ERegion::Hull));
        Pre.ReadyGroundLane = AnyGroundMuzzleClear;
        Pre.CrestTrap = EyeClearGnd && AnyReady && !AnyGroundMuzzleClear && AnyReachableCrest;
        Pre.HotOrCooling = Act.FireChoice == 0 || Act.FireChoice == 4 || (AnyReady && !AnyHeatRoom);
        Pre.OutOfRange = !AnyInRange;
        Pre.DryCooldown = AnyInRange && !AnyReady;
        Pre.CliffUnreachable = !EyeClearGnd && AnyReady && !AnyReachableCrest;
    }

    void AfterMovement(const FCanyonArenaSim& Sim, double Now) override
    {
        const auto& Mechs = Sim.GetMechs();
        const auto& Map = Sim.GetMap();
        for (const auto& M : Mechs)
        {
            if (M.Index < 0 || M.Index >= kMaxMechs || !M.Alive()) continue;
            const std::size_t I = static_cast<std::size_t>(M.Index);
            auto& F = Flights[I];
            auto& S = BySeat[I];

            // Detect Gauss charge cancellations during flight/active peek
            for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
            {
                const std::size_t U = static_cast<std::size_t>(Mt);
                const auto& Cyc = M.Arsenal.Cycles[U];
                if (PrevChargeStart[I][U] >= 0. && Cyc.ChargeStart < 0. &&
                    Cyc.LastEmission <= PrevArsenalTime[I] + 1.e-6 && (!M.bGrounded || F.Active))
                {
                    ++S.AirGaussCancels;
                }
                PrevChargeStart[I][U] = Cyc.ChargeStart;
            }
            PrevArsenalTime[I] = M.Arsenal.Time;

            // New powered takeoff
            if (!M.bGrounded && M.bJetsActive && (!F.Active || F.Landed >= 0.))
            {
                if (F.Active && F.AirPrecClear && !F.Completed) ++S.LandedExposed;
                F = {};
                F.Active = true;
                F.Launch = Now;
                F.ArsenalAtLaunch = M.Arsenal.Time;
                const auto& Pre = PreLaunch[I];
                F.StartedHidden = Pre.StartedHidden;
                F.StartedProtected = Pre.StartedProtected;
                F.StartedCrestTrap = Pre.CrestTrap;
                F.TargetAtLaunch = Pre.TargetIdx;
                ++S.Takeoffs;
                if (Pre.Valid)
                {
                    if (Pre.NoTrack) ++S.NoTrackTakeoffs;
                    else
                    {
                        if (Pre.OutOfRange) ++S.OutOfRangeTakeoffs;
                        if (Pre.HotOrCooling) ++S.HotOrCoolingTakeoffs;
                        if (Pre.DryCooldown) ++S.DryCooldownTakeoffs;
                        if (Pre.ReadyGroundLane) ++S.ReadyGroundLaneTakeoffs;
                        else if (Pre.CliffUnreachable) ++S.CliffUnreachableTakeoffs;
                        else if (Pre.CrestTrap) ++S.CrestTrapTakeoffs;
                        else if (Pre.StartedHidden && !Pre.OutOfRange && !Pre.DryCooldown && !Pre.HotOrCooling)
                            ++S.CoveredRidgeTakeoffs;
                    }
                }
                PreLaunch[I] = {};
            }

            if (!F.Active) continue;

            const double Height = M.Position.Z - Map.FloorHeightCm(M.Position.X, M.Position.Y);
            if (Height > S.PeakFlightHeightCm) S.PeakFlightHeightCm = Height;

            // Track flight exposure time (seconds where any living enemy has eye LOS to our hull)
            if (!M.bGrounded)
            {
                const FVec MyHull = M.RegionCenter(ERegion::Hull);
                for (const auto& E : Mechs)
                {
                    if (E.Team == M.Team || !E.Alive()) continue;
                    if (Map.HasLineOfSight(E.Eye(), MyHull))
                    {
                        S.FlightExposureSeconds += FCanyonArenaSim::PhysicsDt;
                        break;
                    }
                }
            }

            // Stage 2: Eye exposure vs Usable Precision Gun exposure at Height >= 100 cm
            if (!M.bGrounded && Height >= 100.)
            {
                const auto Online = M.OnlineMounts();
                for (const auto& E : Mechs)
                {
                    if (E.Team == M.Team || !E.Alive()) continue;
                    const FVec Hull = E.RegionCenter(ERegion::Hull);
                    if (!F.ExposedEye && Map.HasLineOfSight(M.Eye(), Hull) &&
                        !Map.HasLineOfSight(M.Eye() - FVec{0., 0., Height}, Hull))
                    {
                        F.ExposedEye = true;
                        ++S.ExposedEyeFlights;
                    }
                    if (!F.ExposedUsableGun)
                    {
                        const double RangeM = Length(Hull - M.Eye()) * 0.01;
                        for (int Mt = 0; Mt < Armory::SocketCount; ++Mt)
                        {
                            const auto W = M.Arsenal.MountedWeapon(Mt);
                            if (!W || !Online[static_cast<std::size_t>(Mt)] || !IsPrecisionPoptartWeapon(*W) ||
                                M.Arsenal.Ammo(*W) == 0) continue;
                            if (RangeM > TimberWolf::Weapons[static_cast<std::size_t>(*W)].MaxMeters) continue;
                            const auto& Cyc = M.Arsenal.Cycles[static_cast<std::size_t>(Mt)];
                            const bool Usable = M.Arsenal.CanStart(Mt, Online) ||
                                (Cyc.ReadyAt - M.Arsenal.Time <= 0.35) || Cyc.ChargeStart >= 0.;
                            if (!Usable) continue;
                            const FVec Mz = M.MuzzleOrigin(Mt);
                            if (Map.HasLineOfSight(Mz, Hull) && !Map.HasLineOfSight(Mz - FVec{0., 0., Height}, Hull))
                            {
                                F.ExposedUsableGun = true;
                                ++S.ExposedUsableGunFlights;
                                break;
                            }
                        }
                    }
                }
            }

            // Stage 5: Landing & Return to Mutual Cover
            if (M.bGrounded && F.Landed < 0.)
            {
                F.Landed = Now;
                ++S.Landings;
            }
            if (F.AirPrecClear && !F.Completed && F.ClearShotTarget >= 0 &&
                F.ClearShotTarget < static_cast<int>(Mechs.size()))
            {
                const auto& E = Mechs[static_cast<std::size_t>(F.ClearShotTarget)];
                if (E.Alive() && Now - F.ClearShotAt <= 4.5)
                {
                    const FVec Hull = E.RegionCenter(ERegion::Hull);
                    const double Drop = F.ClearShotHeight - Height;
                    const bool Rehid = (M.bGrounded || M.VerticalVelCmPerSec < 0.) && Drop >= 50. &&
                        !Map.HasLineOfSight(M.Eye(), Hull) &&
                        Map.HasLineOfSight(M.Eye() + FVec{0., 0., Drop}, Hull);
                    const bool MutualCover = Rehid && !Map.HasLineOfSight(E.Eye(), M.RegionCenter(ERegion::Hull));
                    F.RehidTicks = MutualCover ? F.RehidTicks + 1 : 0;
                    if (F.RehidTicks >= 9 && M.bGrounded)
                    {
                        F.Completed = true;
                        ++S.LandedBehindCover;
                        if (F.StartedProtected) ++S.StrictProtectedCycles;
                    }
                }
            }
            if (F.Landed >= 0. && Now - F.Landed > 1.5)
            {
                if (F.AirPrecClear && !F.Completed) ++S.LandedExposed;
                F.Active = false;
            }
        }
    }

    void OnEmission(const FCanyonArenaSim& Sim, const FCanyonMech& M, int Mount, ERegion Aim,
                    const char*, const TimberWolf::FEmission& E, double Now) override
    {
        if (M.Index < 0 || M.Index >= kMaxMechs || Mount < 0 || Mount >= Armory::SocketCount) return;
        const std::size_t I = static_cast<std::size_t>(M.Index);
        const auto W = M.Arsenal.MountedWeapon(Mount);
        if (!W) return;
        auto& F = Flights[I];
        auto& S = BySeat[I];
        const auto& Def = TimberWolf::WeaponDefinition(*W);
        const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];

        if (E.bCancel && Def.Projectile.Charge > 0. && (!M.bGrounded || F.Active))
            ++S.AirGaussCancels;

        if (!E.Rounds && !E.Missiles && !(E.Starts && E.BeamDamage > 0.)) return;
        if (!M.bGrounded && F.Active && F.Landed < 0. && !Def.Missile.bGuided &&
            M.Arsenal.Cycles[static_cast<std::size_t>(Mount)].LastStart + 1.e-7 >= F.ArsenalAtLaunch)
        {
            if (!F.AirAny) { F.AirAny = true; ++S.AirAnyShotFlights; }
        }

        if (!IsPrecisionPoptartWeapon(*W) || E.Rounds <= 0) return;

        // Exact geometric check of the emitted bolt's muzzle ray against terrain (Windows near_world analog)
        const FVec ViewAxis = M.AimAxisForMount(Mount);
        const FVec Eye = M.Eye();
        const FVec Origin = M.MuzzleOrigin(Mount);
        const auto Sight = Sim.TraceRange(Eye, Eye + ViewAxis * 600000., M.Index);
        const FVec Axis = Sight.DirectionFrom(Origin, ViewAxis);
        const double ReachCm = Spec.MaxMeters * 100.;
        const auto MuzzleHit = Sim.TraceRange(Origin, Origin + Axis * ReachCm, M.Index);

        int TargetIdx = M.SelectedEnemyIdx >= 0 ? M.SelectedEnemyIdx : M.IntentVictim;
        const auto& Mechs = Sim.GetMechs();
        double TargetRangeCm = Sight.HasSurface() ? Length(Sight.Point - Origin) : ReachCm;
        const FCanyonMech* TargetMech = nullptr;
        if (TargetIdx >= 0 && TargetIdx < static_cast<int>(Mechs.size()) &&
            Mechs[static_cast<std::size_t>(TargetIdx)].Alive() &&
            Mechs[static_cast<std::size_t>(TargetIdx)].Team != M.Team)
        {
            TargetMech = &Mechs[static_cast<std::size_t>(TargetIdx)];
            TargetRangeCm = Length(TargetMech->RegionCenter(Aim) - Origin);
        }
        const bool NearWorldClip = MuzzleHit.HasSurface() && MuzzleHit.Mech < 0 &&
            (Length(MuzzleHit.Point - Origin) + 400. < TargetRangeCm);

        const double Height = M.Position.Z - Sim.GetMap().FloorHeightCm(M.Position.X, M.Position.Y);
        const bool AirborneFlight = !M.bGrounded && F.Active && F.Landed < 0. &&
            M.Arsenal.Cycles[static_cast<std::size_t>(Mount)].LastStart + 1.e-7 >= F.ArsenalAtLaunch;

        if (!AirborneFlight)
        {
            S.GroundPrecBolts += E.Rounds;
            if (NearWorldClip) S.GroundPrecNearWorldBolts += E.Rounds;
            return;
        }

        const bool IsGauss = Def.Projectile.Charge > 0.;
        if (IsGauss) { S.AirGaussBolts += E.Rounds; F.HadGauss = true; }
        else { S.AirPpcBolts += E.Rounds; F.HadPpc = true; }
        if (!F.AirPrec) { F.AirPrec = true; ++S.AirPrecShotFlights; }
        if (F.HadGauss && F.HadPpc && !F.CountedDual)
        {
            F.CountedDual = true;
            ++S.DualGaussPpcAirFlights;
        }

        // One mount emits at most once per physics tick. Every pellet retains this identity in flight.
        auto& Pending = PendingBolts[I];
        Pending.erase(std::remove_if(Pending.begin(), Pending.end(),
            [Now](const FPendingBolt& Bolt) { return Bolt.Remaining == 0 || Bolt.Expires < Now; }), Pending.end());
        const double MaxFlight = ReachCm / std::max(1000., Def.Projectile.MetersPerSecond * 100.);
        Pending.push_back({Mount, Now, TargetRangeCm, Now + MaxFlight + 0.2, E.Rounds, S.Takeoffs});

        if (NearWorldClip)
        {
            S.AirPrecNearWorldBolts += E.Rounds;
            if (!F.AirPrecClip) { F.AirPrecClip = true; ++S.AirPrecRidgeClipFlights; }
            return;
        }

        bool HeightOpened = Height >= 100.;
        if (HeightOpened && TargetMech)
        {
            const FVec Hull = TargetMech->RegionCenter(ERegion::Hull);
            HeightOpened = !Sim.GetMap().HasLineOfSight(Origin - FVec{0., 0., Height}, Hull);
        }
        if (HeightOpened)
        {
            if (!F.ExposedUsableGun)
            {
                F.ExposedUsableGun = true;
                ++S.ExposedUsableGunFlights;
            }
            S.AirPrecClearBolts += E.Rounds;
            if (!F.AirPrecClear)
            {
                F.AirPrecClear = true;
                ++S.AirPrecClearFlights;
                F.ClearShotHeight = Height;
                F.ClearShotTarget = TargetMech ? TargetMech->Index : -1;
                F.ClearShotAt = Now;
            }
            const bool PoweredAscent = M.bJetsActive && M.VerticalVelCmPerSec > 0.;
            if (!PoweredAscent && !F.AirPrecCleanAim) { F.AirPrecCleanAim = true; ++S.AirPrecCleanAimFlights; }
            if (PoweredAscent && !F.AirPrecShaken) { F.AirPrecShaken = true; ++S.AirPrecShakenFlights; }
        }
    }

    void OnImpact(const FCanyonMech&, const FCanyonMech& Victim, ERegion, double Applied, double) override
    {
        if (Applied <= 0.) return;
        if (Victim.Index >= 0 && Victim.Index < kMaxMechs)
        {
            const std::size_t V = static_cast<std::size_t>(Victim.Index);
            if (Flights[V].Active) BySeat[V].FlightDamageTaken += Applied;
        }
    }

    void OnResolvedImpact(const FCanyonMech& Shooter, const FCanyonMech& Victim, ERegion Region, double Applied,
                          double Now, const FCanyonShotSource& Source) override
    {
        OnImpact(Shooter, Victim, Region, Applied, Now);
        if (!Source.Airborne || !IsPrecisionPoptartWeapon(Source.Weapon) || !ConsumeBolt(Shooter.Index, Source)) return;
        auto& S = BySeat[Shooter.Index];
        if (Shooter.Team == Victim.Team) S.AirPrecFriendlyDamage += Applied;
        else S.AirPrecEnemyDamage += Applied;
    }

    void OnWorldImpact(const FCanyonMech& Shooter, const FCanyonShotSource& Source, FVec, double Distance, double) override
    {
        if (!Source.Airborne || !IsPrecisionPoptartWeapon(Source.Weapon)) return;
        const auto* Bolt = ConsumeBolt(Shooter.Index, Source);
        if (!Bolt || Distance + 400. >= Bolt->TargetRange) return;
        auto& S = BySeat[Shooter.Index];
        ++S.ActualAirClipBolts;
        auto& Seen = ClippedFlights[Shooter.Index];
        if (std::find(Seen.begin(), Seen.end(), Bolt->Flight) == Seen.end())
        {
            Seen.push_back(Bolt->Flight);
            ++S.ActualAirClipFlights;
        }
    }

private:
    struct FPreLaunch
    {
        bool Valid = false;
        int TargetIdx = -1;
        bool StartedHidden = false;
        bool StartedProtected = false;
        bool ReadyGroundLane = false;
        bool CrestTrap = false;
        bool HotOrCooling = false;
        bool OutOfRange = false;
        bool DryCooldown = false;
        bool CliffUnreachable = false;
        bool NoTrack = false;
    };

    struct FFlight
    {
        bool Active = false;
        bool StartedHidden = false;
        bool StartedProtected = false;
        bool StartedCrestTrap = false;
        int TargetAtLaunch = -1;
        double Launch = -1.;
        double Landed = -1.;
        double ArsenalAtLaunch = 0.;
        bool ExposedEye = false;
        bool ExposedUsableGun = false;
        bool AirAny = false;
        bool AirPrec = false;
        bool AirPrecClear = false;
        bool AirPrecClip = false;
        bool AirPrecCleanAim = false;
        bool AirPrecShaken = false;
        bool HadGauss = false;
        bool HadPpc = false;
        bool CountedDual = false;
        double ClearShotHeight = 0.;
        int ClearShotTarget = -1;
        double ClearShotAt = -1.;
        int RehidTicks = 0;
        bool Completed = false;
    };

    struct FPendingBolt
    {
        int Mount;
        double Released, TargetRange, Expires;
        int Remaining, Flight;
    };

    const FPendingBolt* ConsumeBolt(int Seat, const FCanyonShotSource& Source)
    {
        for (auto& Bolt : PendingBolts[Seat])
        {
            if (Bolt.Mount == Source.Mount && Bolt.Remaining > 0 && std::abs(Bolt.Released - Source.Released) < 1.e-7)
            {
                --Bolt.Remaining;
                return &Bolt;
            }
        }
        return nullptr;
    }

    std::array<std::vector<int>, kMaxMechs> ClippedFlights{};
    std::array<FPreLaunch, kMaxMechs> PreLaunch{};
    std::array<FFlight, kMaxMechs> Flights{};
    std::array<std::vector<FPendingBolt>, kMaxMechs> PendingBolts{};
    std::array<std::array<double, Armory::SocketCount>, kMaxMechs> PrevChargeStart{};
    std::array<double, kMaxMechs> PrevArsenalTime{};
};

} // namespace CanyonAI2017
