// Opt-in training teacher. Positions are in cm; ranges reported by the loadout are metres.
#pragma once
#include "MechNeuralPilot.h"
#include <fstream>

namespace CanyonAI2017
{
struct FMatchApproachPrior
{
    bool Enabled = false;
    double Bias = 0., Companion = 0., Established = 0.;

    bool Load(const char* Path)
    {
        std::ifstream F(Path);
        std::string Version, Extra;
        if (!(F >> Version >> Bias >> Companion >> Established) || Version != "canyon-approach-v1" ||
            !std::isfinite(Bias) || !std::isfinite(Companion) || !std::isfinite(Established) || (F >> Extra))
            return false;
        return Enabled = true;
    }

    double Probability(bool HasCompanion, bool HasLane) const
    {
        return 1. / (1. + std::exp(-(Bias + Companion * (HasCompanion ? 1. : -1.) +
                                      Established * (HasLane ? 1. : -1.))));
    }
};

struct FRoleMemory
{
    int Target = -1;
    double NextSearch = 0., CoverUntil = 0., PeekUntil = 0., CommitUntil = 0.;
    FVec Cover{}, Peek{};
    bool SeekingCover = false, ReachedCover = false, Repeeking = false;
};

struct FDoctrineStats
{
    int Stages = 0, Commits = 0, Trades = 0, CoverChoices = 0, Reached = 0, Reopened = 0;
};

inline bool FindShelter(const FCanyonArenaSim& Sim, const FCanyonMech& Self, const FVec& ThreatEye, FVec& Out)
{
    const auto& Map = Sim.GetMap();
    const double Height = Self.Eye().Z - Self.Position.Z;
    const double Away = YawOf(Self.Position - ThreatEye);
    // Pick the closest walkable pocket screened by terrain. Prefer reversing if distances tie.
    for (double Cm : {1200., 2600., 4800., 7500.})
        for (double Angle : {0., 45., -45., 90., -90., 135., -135., 180.})
        {
            FVec P = Self.Position + Direction(Away + Angle, 0.) * Cm;
            P.Z = Map.FloorHeightCm(P.X, P.Y);
            if (Map.IsWalkLineClear(Self.Position, P, 230.) &&
                !Map.HasLineOfSight(ThreatEye, P + FVec{0., 0., Height}))
            {
                Out = P;
                return true;
            }
        }
    return false;
}

inline void StepToward(FTacticalAction& A, const FVec& Here, const FVec& Point, const FVec& Target)
{
    const FVec Leg = Point - Here;
    const double Norm = Length2D(Leg);
    if (Norm < 500.) { A.MoveForward = A.MoveStrafe = 0.f; return; }
    const FVec Forward = Direction(YawOf(Target - Here), 0.);
    A.MoveForward = static_cast<float>((Leg.X * Forward.X + Leg.Y * Forward.Y) / Norm);
    A.MoveStrafe = static_cast<float>((Leg.Y * Forward.X - Leg.X * Forward.Y) / Norm);
}

inline void CoachTeamMove(const FCanyonArenaSim& Sim, int Index, const FMatchApproachPrior& Prior,
                          FRoleMemory& Mem, FTacticalAction& A, FDoctrineStats& Stats, bool CoverOnly = false)
{
    const auto& Mechs = Sim.GetMechs();
    const auto& Self = Mechs[Index];
    const int Id = Sim.SelectTargetForAction(Self, A.TargetChoice, Sim.AlliedFocusTarget(Self));
    if (!Self.ReactorOnline() || Id < 0 || !Sim.HasLoadedWeapon(Self, -1.))
    {
        Mem = {};
        return;
    }
    if (Mem.Target != Id) { Mem = {}; Mem.Target = Id; }
    const double Now = Sim.GetTime();
    const FVec Target = Self.DelayedEnemyPos[Id];
    const FVec ThreatEye = Target + FVec{0., 0., 800.}; // estimated observer height at last reported position
    const double Dist = Length2D(Target - Self.Position) * .01;
    const double OwnBand = Self.ComputeLiveEffectiveRangeMeters();
    const double Heat = Self.Arsenal.Heat / std::max(1., Self.HeatSinks().Capacity);
    const auto Online = Self.OnlineMounts();
    double Ready = 0., Loaded = 0.;
    bool Active = false;
    for (int M = 0; M < Armory::SocketCount; ++M)
    {
        const auto W = Self.Arsenal.MountedWeapon(M);
        if (!W || !Online[M] || !Self.Arsenal.Groups.Members[M]) continue;
        const auto Read = Self.Arsenal.Readout(M, true);
        if (Read.Ammo == 0) continue;
        const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
        const double Dmg = WeaponShotDamage(Spec, TimberWolf::WeaponDefinition(*W)) * TimberWolf::DamageFraction(Spec, Dist);
        Loaded += Dmg;
        if (Self.Arsenal.CanStart(M, Online)) Ready += Dmg;
        Active |= Read.State == TimberWolf::EMountState::Firing || Self.Arsenal.Cycles[M].ChargeStart >= 0.;
    }
    if (Active) return; // finish a live beam or charge before ducking

    const bool Direct = Self.EnemySeenDirect[Id];
    const bool Cold = Heat > .76 || (Loaded > 0. && Ready < .25 * Loaded);
    if (Cold && Direct && !Mem.SeekingCover && Now >= Mem.NextSearch)
    {
        Mem.NextSearch = Now + 1.;
        if (FindShelter(Sim, Self, ThreatEye, Mem.Cover))
        {
            Mem.Peek = Self.Position;
            Mem.SeekingCover = true;
            Mem.ReachedCover = false;
            Mem.Repeeking = false;
            Mem.CoverUntil = Now + 6.;
            ++Stats.CoverChoices;
        }
    }
    if (Mem.SeekingCover)
    {
        if (!Mem.ReachedCover && !Sim.GetMap().HasLineOfSight(ThreatEye, Self.Eye()))
        { Mem.ReachedCover = true; ++Stats.Reached; }
        if (Cold && Now < Mem.CoverUntil)
        {
            if (Mem.ReachedCover) A.MoveForward = A.MoveStrafe = 0.f;
            else StepToward(A, Self.Position, Mem.Cover, Target);
            A.FireChoice = 0;
            A.JumpJet = -1.f;
            return;
        }
        Mem.SeekingCover = false;
        Mem.Repeeking = Mem.ReachedCover;
        Mem.PeekUntil = Now + 5.;
        Mem.NextSearch = Now + 1.;
    }
    if (Mem.Repeeking)
    {
        if (Direct && Sim.GetMap().HasLineOfSight(ThreatEye, Self.Eye()))
        { Mem.Repeeking = false; ++Stats.Reopened; }
        else if (!Cold && Now < Mem.PeekUntil)
        { StepToward(A, Self.Position, Mem.Peek, Target); return; }
        else Mem.Repeeking = false;
    }
    if (CoverOnly || Cold || (!Direct && !Self.EnemySpottedByAlly[Id])) return;

    const auto Squad = Sim.SquadPicture(Self, Id);
    bool Paired = false, NearCompanion = false;
    double TeamBand = OwnBand;
    int Count = 1;
    if (Sim.CommsOn(Self.Team))
        for (const auto& Ally : Mechs)
        {
            if (Ally.Team != Self.Team || Ally.Index == Index || !Ally.ReactorOnline() || !Sim.HasLoadedWeapon(Ally, -1.)) continue;
            const double Band = Ally.ComputeLiveEffectiveRangeMeters();
            TeamBand += Band;
            ++Count;
            const bool Nearby = Length2D(Ally.Position - Self.Position) < 17500.;
            NearCompanion |= Nearby;
            if (Nearby && Band <= 425. &&
                (Ally.EnemySeenDirect[Id] || Ally.EnemySpottedByAlly[Id]) &&
                Ally.Arsenal.Heat < .76 * Ally.HeatSinks().Capacity) Paired = true;
        }
    TeamBand /= Count;
    // A short backup gun should not pull a ridge build into a brawl. Local support and team reach
    // influence the mixed builds while keeping a dedicated short/long fit in its own range band.
    const double Band = std::clamp(.85 * OwnBand + .15 * TeamBand, .82 * OwnBand, 1.18 * OwnBand);
    const bool CanTrade = Direct && Loaded > 0. && Dist <= 1.15 * Band;
    const double SeenApproach = Prior.Probability(NearCompanion, CanTrade);
    const bool Outnumbered = Squad.LocalThreats > Squad.NearbyAllies + 1 && !Squad.CoveringAllies;
    if (Outnumbered) Mem.CommitUntil = 0.;
    if (Band <= 400. && Dist > (1.16 - .16 * SeenApproach) * Band)
    {
        // One wingman can cover the crossing, or two cool short-range pilots can enter together.
        // Pair readiness works even before either brawler can fire a covering shot.
        const bool LastPilotDuel = Sim.CommsOn(Self.Team) && Count == 1 && Squad.LocalThreats <= 1;
        if (!Outnumbered && (Paired || Squad.CoveringAllies > 0 || LastPilotDuel))
            Mem.CommitUntil = Now + 1.5;
        if (!Outnumbered && Now < Mem.CommitUntil)
        {
            A.MoveForward = static_cast<float>(.70 + .25 * SeenApproach);
            A.MoveStrafe *= .3f;
            ++Stats.Commits;
        }
        else
        {
            A.MoveForward = Outnumbered ? -.65f : 0.f;
            A.MoveStrafe *= .35f;
            if (!Outnumbered && Sim.CommsOn(Self.Team) && Squad.Anchor >= 0 && !NearCompanion)
                StepToward(A, Self.Position, Mechs[Squad.Anchor].Position, Target);
            ++Stats.Stages;
        }
    }
    else if (OwnBand >= 420. && Direct)
    {
        // A firing lane is valuable even slightly beyond optimum; advance again if it stops paying.
        const double Desire = (Dist - Band) / std::max(75., .25 * Band);
        A.MoveForward = static_cast<float>(std::clamp(Desire, -.85, CanTrade ? .12 + .12 * SeenApproach : .75));
        if (Outnumbered) A.MoveForward = std::min(A.MoveForward, -.6f);
        ++Stats.Trades;
    }
}
}
