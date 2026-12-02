// Experimental HBK-4P ground movement for the Canyon game simulator.
#pragma once
#include "CanyonTeacherV2.h"

namespace CanyonAI2017::HunchbackTrade
{
class FTravelHistory
{
  public:
    void Sample(const FCanyonMech& Self, double Now)
    {
        if (!Self.bGrounded)
        {
            Count = 0;
            return;
        }
        if (Count && Length2D(Self.Position - Points[(Next + Size - 1) % Size].Position) < 110.)
            return;
        Points[Next] = {Self.Position, Now};
        Next = (Next + 1) % Size;
        Count = std::min(Size, Count + 1);
    }

    bool FindPocket(const FCanyonArenaSim& Sim, const FCanyonMech& Self, int Target, FVec& Pocket) const
    {
        // Read pose offsets only during personal sight. The target's sampled cockpit location is frozen in this call.
        if (!Self.EnemySeenDirect[Target])
            return false;
        const auto& Map = Sim.GetMap();
        const auto Report = Sim.ObservableEnemyPoint(Self, Sim.GetMechs()[Target], ERegion::Cockpit);
        const auto Head = Self.Eye() - Self.Position;
        const auto Hull = Self.RegionCenter(ERegion::Hull) - Self.Position;
        double Edge = -1.;
        bool Found = false;
        for (int I = 0; I < Count; ++I)
        {
            const auto& Point = Points[(Next + Size - 1 - I) % Size];
            if (Sim.GetTime() - Point.Time > 24.)
                break;
            const auto Delta = Self.Position - Point.Position;
            const double Depth = Length2D(Delta);
            if (Depth < 450. || Depth > 4400. || std::abs(DeltaAngle(Self.LegYaw, YawOf(Delta))) > 38.)
                continue;
            if (!Map.IsWalkLineClear(Self.Position, Point.Position, 230.) || Map.HasLineOfSight(Report, Point.Position + Head) ||
                Map.HasLineOfSight(Report, Point.Position + Hull))
                continue;
            if (Edge < 0.)
                Edge = Depth;
            Pocket = Point.Position;
            Found = true;
            if (Depth >= Edge + 280.)
                break;
        }
        return Found;
    }

  private:
    struct FPoint
    {
        FVec Position{};
        double Time = -100.;
    };
    static constexpr int Size = 48;
    std::array<FPoint, Size> Points{};
    int Next = 0, Count = 0;
};

class FTrade
{
  public:
    enum class EPhase
    {
        Off,
        FirstBurn,
        Reverse,
        Wait,
        Advance,
        SecondBurn,
        FinalReverse
    };
    EPhase Phase = EPhase::Off;
    int Target = -1, Returns = 0, Repeeks = 0;
    FVec FiringPoint{}, Pocket{};
    const char* Reason = "inactive";
    double HeatGate = .60, ReadyGate = .50;
    bool Repeated = false, GuardRelocation = false;

    bool Begin(const FCanyonArenaSim& Sim, const FCanyonMech& Self, const FTravelHistory& History)
    {
        if (Self.HasJumpJets() || std::strcmp(Self.Build.Name, "HBK-4P 8xML Partyback") != 0)
            return Refuse("fit");
        Target = Self.SelectedEnemyIdx;
        if (Target < 0 || !Self.bGrounded || !Self.ReactorOnline())
            return Refuse("unavailable");
        if (std::count(Self.EnemySeenDirect.begin(), Self.EnemySeenDirect.end(), true) != 1 || !Self.EnemySeenDirect[Target] ||
            Sim.GetTime() - Self.LastEnemySeenTime[Target] > .35 || Sim.GetTime() < Self.EarliestVisualShot[Target])
            return Refuse("personal_track");
        if (Self.LastTrackFromCallout[Target] || Self.TrackFromMap[Target])
            return Refuse("personal_sample");
        LastPersonal = Self.LastEnemySeenTime[Target];
        LastPoint = Self.DelayedEnemyPos[Target];
        MotionSampleAt = LastPersonal;
        MotionSample = LastPoint;
        if (!Sim.HasTradeMuzzleLane(Self, Sim.GetMechs()[Target], Range(Self)))
            return Refuse("muzzle_lane");
        if (!History.FindPocket(Sim, Self, Target, Pocket))
            return Refuse("no_visited_pocket");
        FiringPoint = Self.Position;
        const auto Guns = Sim.DirectFireAt(Self, Range(Self));
        if (Guns.Loaded <= 0.)
            return Refuse("no_bank");
        if (Guns.bCommitted || Guns.Ready >= .5 * Guns.Loaded)
            Enter(EPhase::FirstBurn, Sim.GetTime(), Self);
        else
            Enter(EPhase::Reverse, Sim.GetTime(), Self);
        return true;
    }

    bool Move(const FCanyonArenaSim& Sim, const FCanyonMech& Self, MechBot::FCommand& Cmd)
    {
        if (Phase == EPhase::Off)
            return false;
        const double Now = Sim.GetTime();
        if (!Self.ReactorOnline() || !Self.bGrounded || Cmd.bJets)
            return Refuse("interrupted");
        // Shared spots can refresh the normal target track behind the ridge. Only a personally sampled
        // contact may renew this short opportunity, its distance, or its estimate of target motion.
        if (Self.EnemySeenDirect[Target] && !Self.LastTrackFromCallout[Target] && !Self.TrackFromMap[Target] &&
            Self.LastEnemySeenTime[Target] > LastPersonal)
        {
            LastPersonal = Self.LastEnemySeenTime[Target];
            LastPoint = Self.DelayedEnemyPos[Target];
            const double Interval = LastPersonal - MotionSampleAt;
            if (Interval >= .35)
            {
                const bool Moving = Interval < .85 && Length2D(LastPoint - MotionSample) > 400. * Interval;
                MotionSamples = Moving ? MotionSamples + 1 : 0;
                MotionSample = LastPoint;
                MotionSampleAt = LastPersonal;
            }
        }
        const double Age = Now - LastPersonal;
        if (Age > 8.)
            return Refuse("stale_personal_track");
        if (GuardRelocation)
        {
            if (MotionSamples >= 2)
                return Refuse("seen_relocation");
            if (Phase == EPhase::Wait && Age > 3.5)
                return Refuse("stale_repeek");
            if (Self.SelectedEnemyIdx >= 0 && Self.SelectedEnemyIdx != Target && Self.EnemySeenDirect[Self.SelectedEnemyIdx])
                return Refuse("target_changed");
        }
        if (std::count(Self.EnemySeenDirect.begin(), Self.EnemySeenDirect.end(), true) > 1)
            return Refuse("second_contact");
        const auto Guns = Sim.DirectFireAt(Self, Range(Self));
        if (Guns.Loaded <= 0.)
            return Refuse("no_bank");
        const bool Released = LastEmission(Self) > InitialEmission;
        if (Phase == EPhase::FirstBurn || Phase == EPhase::SecondBurn)
        {
            if (!Guns.bCommitted && (Released || Now - Entered > 2.8))
                Enter(Phase == EPhase::FirstBurn || Repeated ? EPhase::Reverse : EPhase::FinalReverse, Now, Self);
        }
        if (Phase == EPhase::Reverse || Phase == EPhase::FinalReverse)
        {
            if (Arrived(Self, Pocket))
            {
                ++Returns;
                if (Phase == EPhase::FinalReverse)
                    return Refuse("completed");
                Enter(EPhase::Wait, Now, Self);
            }
            else if (Now - Entered > 5.)
                return Refuse("reverse_timeout");
        }
        if (Phase == EPhase::Wait)
        {
            const double Heat = Self.Arsenal.Heat / std::max(1., Self.HeatSinks().Capacity);
            if (Guns.Ready >= ReadyGate * Guns.Loaded && Heat <= HeatGate)
            {
                if (Self.EnemySeenDirect[Target])
                    return Refuse("pocket_exposed");
                ++Repeeks;
                Enter(EPhase::Advance, Now, Self);
            }
        }
        if (Phase == EPhase::Advance)
        {
            if (Arrived(Self, FiringPoint) || Released)
            {
                // Preserve the advance's emission timestamp: a beam can start before the feet have arrived.
                Phase = EPhase::SecondBurn;
                Entered = Now;
            }
            else if (Now - Entered > 5.)
                return Refuse("advance_timeout");
        }
        const bool Back = Phase == EPhase::Reverse || Phase == EPhase::FinalReverse || Phase == EPhase::Wait;
        const double Yaw = YawOf(FiringPoint - Pocket);
        const auto Axis = Direction(Yaw, 0.);
        const double Along = Dot((Back ? Pocket : FiringPoint) - Self.Position, Axis);
        Cmd.Drive = static_cast<float>(std::clamp(Along / 700., -1., 1.));
        Cmd.Steer = static_cast<float>(std::clamp(DeltaAngle(Self.LegYaw, Yaw) / 20., -1., 1.));
        return true;
    }

  private:
    double Entered = 0., InitialEmission = -100., LastPersonal = -100., MotionSampleAt = -100.;
    FVec LastPoint{}, MotionSample{};
    int MotionSamples = 0;
    bool Refuse(const char* Why)
    {
        Reason = Why;
        Phase = EPhase::Off;
        return false;
    }
    double Range(const FCanyonMech& Self) const
    {
        return Length2D(LastPoint - Self.Position) * .01;
    }
    static bool Arrived(const FCanyonMech& Self, FVec P)
    {
        return Length2D(P - Self.Position) < 160. && std::abs(Self.Speed) < 140.;
    }
    static double LastEmission(const FCanyonMech& Self)
    {
        double Latest = -100.;
        for (const auto& Cycle : Self.Arsenal.Cycles)
            Latest = std::max(Latest, Cycle.LastEmission);
        return Latest;
    }
    void Enter(EPhase Next, double Now, const FCanyonMech& Self)
    {
        Phase = Next;
        Entered = Now;
        InitialEmission = LastEmission(Self);
        Reason = "active";
    }
};
} // namespace CanyonAI2017::HunchbackTrade
