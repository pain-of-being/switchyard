#pragma once

#include "CanyonTacticalGym.h"
#include <sstream>

namespace CanyonAI2017
{
struct FCanyonCommander
{
    bool Enabled = false;
    double RallyFraction = .65;
    double SupportMeters = 165.;
    int PressMargin = 1;
    int FocusVotes = 2;
    int MinimumCover = 0;
    double MinAngle = 0.;
    double PressStrength = .33;
    double GuardCap = 1.;
    static constexpr double IntervalSeconds = 3.;

    bool Parse(const std::string& Config)
    {
        *this = FCanyonCommander{};
        if (Config == "off") return true;
        std::istringstream Input(Config == "rally" ? ".85,150,12,0" : Config);
        char A = 0, B = 0, C = 0;
        if (!(Input >> RallyFraction >> A >> SupportMeters >> B >> PressMargin >> C >> FocusVotes) ||
            A != ',' || B != ',' || C != ',') return false;
        if (!(Input >> std::ws).eof())
        {
            char D = 0, E = 0, F = 0, G = 0;
            if (!(Input >> D >> MinimumCover >> E >> MinAngle >> F >> PressStrength >> G >> GuardCap) ||
                D != ',' || E != ',' || F != ',' || G != ',' || !(Input >> std::ws).eof()) return false;
        }
        Enabled = RallyFraction >= 0. && RallyFraction <= 1. &&
                  SupportMeters >= 80. && SupportMeters <= 350. &&
                  PressMargin >= -2 && PressMargin <= 12 && FocusVotes >= 0 && FocusVotes <= 12 &&
                  MinimumCover >= 0 && MinimumCover <= 3 && MinAngle >= 0. && MinAngle <= 45. &&
                  PressStrength >= 0. && PressStrength <= .65 && GuardCap >= .1 && GuardCap <= 1.;
        return Enabled;
    }

    static bool HasReadyLane(const FCanyonMap& Map, const FCanyonMech& Ally, FVec Report)
    {
        const auto Online = Ally.OnlineMounts();
        const double Meters = Length2D(Report - Ally.Position) * .01;
        // Reports track the base of the enemy. Check a torso-height point using the ally's actual muzzle.
        Report.Z += 500.;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto Type = Ally.Arsenal.MountedWeapon(Mount);
            if (!Type || !Online[Mount] || Ally.Arsenal.Readout(Mount, true).Ammo == 0) continue;
            const auto& Gun = TimberWolf::WeaponDefinition(*Type);
            const auto& Range = TimberWolf::Weapons[static_cast<std::size_t>(*Type)];
            if (Gun.Missile.bGuided || Meters < Range.MinFullDamageMeters ||
                Meters > Range.MaxMeters || Ally.Arsenal.Cycles[Mount].ReadyAt - Ally.Arsenal.Time > 1.) continue;
            if (Map.HasLineOfSight(Ally.MuzzleOrigin(Mount), Report)) return true;
        }
        return false;
    }

    using FCoverLanes = std::array<std::array<bool, kMaxMechs>, kMaxMechs>;

    void LocalEngagements(const FCanyonArenaSim& Sim, const std::array<bool, kMaxMechs>& Line, const FCoverLanes& Lanes,
                          bool bMayPress, FCanyonTeamOrder& Order) const
    {
        const auto& Mechs = Sim.GetMechs();
        const double Limit = SupportMeters * 100.;
        const double AngleCos = std::cos(MinAngle * .017453292519943295);
        for (const auto& Ally : Mechs)
        {
            if (!Line[Ally.Index] || Order.RallyWing[Ally.Index] >= 0) continue;
            const auto Seat = Ally.Index;
            int Threats = 0, NearbyCover = 0, BestCover = 0;
            double BestDistance = 1.e20;
            const double ThreatRange = std::clamp(130. * Ally.ComputeLiveEffectiveRangeMeters(), 16000., 42000.);
            for (int E = 0; E < static_cast<int>(Mechs.size()); ++E)
            {
                if (!Ally.EnemySeenDirect[E] || Sim.GetTime() - Ally.LastEnemySeenTime[E] >= 1.5) continue;
                const FVec Seen = Ally.DelayedEnemyPos[E];
                const double Distance = Length2D(Seen - Ally.Position);
                const bool InThreatRange = Distance <= ThreatRange;
                Threats += InThreatRange;
                int Support = 0, Wingman = -1;
                for (const auto& Other : Mechs)
                {
                    if (Ally.Team != Other.Team || Ally.Index == Other.Index || !Lanes[Other.Index][E]) continue;
                    if (Length2D(Other.Position - Ally.Position) > Limit) continue;
                    if (MinAngle > 0.)
                    {
                        const FVec A{Ally.Position.X - Seen.X, Ally.Position.Y - Seen.Y, 0.};
                        const FVec B{Other.Position.X - Seen.X, Other.Position.Y - Seen.Y, 0.};
                        if (Dot(A, B) > AngleCos * Length2D(A) * Length2D(B)) continue;
                    }
                    ++Support;
                    Wingman = Other.Index;
                }
                if (InThreatRange) NearbyCover = std::max(NearbyCover, Support);
                if (!bMayPress || !Lanes[Seat][E] || Support < MinimumCover ||
                    Support < BestCover || (Support == BestCover && Distance >= BestDistance)) continue;
                BestCover = Support;
                BestDistance = Distance;
                Order.PressTarget[Seat] = E;
                Order.CoverWing[Seat] = Wingman;
            }
            if (Threats > 0 && (NearbyCover == 0 || Threats > NearbyCover + 2))
            {
                Order.HoldCap[Seat] = static_cast<float>(GuardCap);
                if (GuardCap < 1.) Order.PressTarget[Seat] = -1;
            }
            Order.Press[Seat] = Order.PressTarget[Seat] >= 0;
        }
    }

    FCanyonTeamOrder Plan(const FCanyonArenaSim& Sim, int Team) const
    {
        FCanyonTeamOrder Order;
        if (!Enabled || Sim.GetTeamSize() < 4 || !Sim.CommsOn(Team)) return Order;
        const auto& Mechs = Sim.GetMechs();
        const double Now = Sim.GetTime();
        const double SupportCm = 100. * SupportMeters;
        struct FContact
        {
            FVec Position{};
            double SeenAt = -1.;
            int Reports = 0, InRange = 0;
        };
        std::array<FContact, kMaxMechs> Contacts{};
        FCoverLanes Lanes{};
        std::array<bool, kMaxMechs> Line{};
        std::array<bool, kMaxMechs> WithSupport{};
        int Ready = 0, Active = 0, LineCount = 0, Supported = 0;
        for (const auto& Ally : Mechs)
        {
            if (Ally.Team != Team || !Ally.ReactorOnline() || !Sim.HasLoadedWeapon(Ally, -1.)) continue;
            ++Active;
            const bool Cool = Ally.Arsenal.Heat < .68 * Ally.HeatSinks().Capacity;
            Ready += Cool;
            Line[Ally.Index] = Ally.Build.WeightClass != EWeightClass::Light;
            LineCount += Line[Ally.Index];
            for (int E = 0; E < static_cast<int>(Mechs.size()); ++E)
            {
                // Enemy identity, position and age come from allied reports only.
                if (!Ally.EnemySeenDirect[E] || Now - Ally.LastEnemySeenTime[E] >= 1.5) continue;
                auto& Contact = Contacts[E];
                const FVec Pos = Ally.DelayedEnemyPos[E];
                if (Ally.LastEnemySeenTime[E] > Contact.SeenAt)
                {
                    Contact.SeenAt = Ally.LastEnemySeenTime[E];
                    Contact.Position = Pos;
                }
                ++Contact.Reports;
                if (Cool && (MinimumCover > 0 ? HasReadyLane(Sim.GetMap(), Ally, Pos) :
                             Sim.HasLoadedWeapon(Ally, Length2D(Pos - Ally.Position))))
                {
                    ++Contact.InRange;
                    Lanes[Ally.Index][E] = true;
                }
            }
        }
        if (Active < 2) return Order;

        int Recent = 0, Best = -1;
        for (int E = 0; E < static_cast<int>(Mechs.size()); ++E)
        {
            const auto& C = Contacts[E];
            if (!C.Reports) continue;
            ++Recent;
            if (Best < 0 || C.InRange > Contacts[Best].InRange ||
                (C.InRange == Contacts[Best].InRange && C.Reports > Contacts[Best].Reports))
                Best = E;
        }
        if (FocusVotes > 0 && Best >= 0 && Contacts[Best].InRange >= FocusVotes) Order.Focus = Best;
        const FVec Goal = Best >= 0 ? Contacts[Best].Position : Sim.GetMap().ThetaObjective();

        for (const auto& Ally : Mechs)
        {
            if (!Line[Ally.Index]) continue;
            for (const auto& Wing : Mechs)
            {
                if (!Line[Wing.Index] || Ally.Index == Wing.Index) continue;
                if (Length2D(Wing.Position - Ally.Position) <= SupportCm)
                {
                    WithSupport[Ally.Index] = true;
                    ++Supported;
                    break;
                }
            }
        }
        const bool bRally = LineCount >= 2 && Now >= 9. && Supported < LineCount * RallyFraction;
        if (bRally)
        {
            for (const auto& Ally : Mechs)
            {
                if (!Line[Ally.Index] || WithSupport[Ally.Index]) continue;
                const FVec Ahead = Goal - Ally.Position;
                double Distance = 2.4 * SupportCm;
                for (const auto& Wing : Mechs)
                {
                    if (!Line[Wing.Index] || Ally.Index == Wing.Index) continue;
                    const FVec Offset = Wing.Position - Ally.Position;
                    const double Range = Length2D(Offset);
                    if (Range >= Distance || Dot(Offset, Ahead) >= -4500. * Length2D(Ahead)) continue;
                    Distance = Range;
                    Order.RallyWing[Ally.Index] = Wing.Index;
                }
            }
        }
        const bool bPress = !bRally && Best >= 0 && Contacts[Best].InRange >= 2 && Ready * 2 >= Active &&
                            Active - Recent >= PressMargin && PressStrength > 0.;
        Order.PressFloor = static_cast<float>(PressStrength);
        if (MinimumCover > 0) LocalEngagements(Sim, Line, Lanes, bPress, Order);
        else if (bPress)
            Order.Press = WithSupport;
        return Order;
    }
};
} // namespace CanyonAI2017
