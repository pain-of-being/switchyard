// Evaluation-only observation. Both pilots are measured identically, independent of their doctrine.
#pragma once
#include "CanyonTacticalGym.h"
#include <cstring>
#include <ostream>

namespace CanyonAI2017
{
struct FArenaBehaviorSide
{
    int SpatialSamples = 0, HighGround = 0, SlopeSamples = 0, SlowClusters = 0;
    int Advances = 0, UnsupportedAdvances = 0;
    int GroupAdvances = 0, UnsupportedGroupAdvances = 0, LeadTrackSamples = 0, LeadAdvances = 0;
    double NonlightCombatSeconds = 0., NonlightDrySeconds = 0.;
    int JagerPeeks = 0, JagerDryPeeks = 0, ReplyWindows = 0, Replies = 0;

    static void Header(std::ostream& Out, const char* Prefix)
    {
        for (const char* Key : {"spatial_n", "high_ground_n", "slope_n", "slow_cluster_n", "advance_n", "unsupported_n",
                                "nonlight_combat_s", "nonlight_dry_s", "jager_peeks", "jager_dry_peeks", "reply_windows", "replies",
                                "group_advance_n", "unsupported_group_n", "lead_track_n", "lead_advance_n"})
            Out << ',' << Prefix << Key;
    }
    void Write(std::ostream& Out) const
    {
        Out << ',' << SpatialSamples << ',' << HighGround << ',' << SlopeSamples << ',' << SlowClusters
            << ',' << Advances << ',' << UnsupportedAdvances << ',' << NonlightCombatSeconds << ',' << NonlightDrySeconds
            << ',' << JagerPeeks << ',' << JagerDryPeeks << ',' << ReplyWindows << ',' << Replies
            << ',' << GroupAdvances << ',' << UnsupportedGroupAdvances << ',' << LeadTrackSamples << ',' << LeadAdvances;
    }
};

struct FArenaBehavior
{
    struct FSeat
    {
        double LastEmission = -100., LastActivity = -100., LastSpotCredit = 0.;
        double PeekStart = -1.;
        bool bPeekFired = false;
        int Target = -1;
        FVec Position{};
        bool bAlive = false;
    };
    struct FExchange
    {
        double LastIncoming = -100., Opened = -100.;
        bool bOpen = false;
    };
    std::array<FSeat, kMaxMechs> Seat{};
    std::array<std::array<FExchange, kMaxMechs>, kMaxMechs> Exchange{};
    FArenaBehaviorSide ByTeam[2];
    double LastTime = 0., SpatialTime = 0., FirstCombat = -1., DuelSeconds = 0.;
    bool bReachedDuel = false;

    void Start(const FCanyonArenaSim& Sim)
    {
        for (const auto& M : Sim.GetMechs())
        {
            Seat[M.Index].Position = M.Position;
            Seat[M.Index].bAlive = M.Alive();
        }
    }

    void Spatial(const FCanyonArenaSim& Sim, const FCanyonMech& M, FSeat& S, double SampleDt, int Friends, int Opponents)
    {
        const auto& Map = Sim.GetMap();
        auto& Counts = ByTeam[M.Team];
        const auto P = M.Position;
        ++Counts.SpatialSamples;
        // 50m in the map's survey frame. Use ground under the pilot so jumping does not count as occupying higher terrain.
        Counts.HighGround += Map.FloorHeightCm(P.X, P.Y) >= 5000.;
        const double Dx = Map.FloorHeightCm(P.X + 400., P.Y) - Map.FloorHeightCm(P.X - 400., P.Y);
        const double Dy = Map.FloorHeightCm(P.X, P.Y + 400.) - Map.FloorHeightCm(P.X, P.Y - 400.);
        if (M.bGrounded && std::hypot(Dx, Dy) >= 0.12 * 800.)
        {
            ++Counts.SlopeSamples;
            int Neighbors = 0;
            if (Length2D(P - S.Position) < 200. * SampleDt)
                for (const auto& Other : Sim.GetMechs())
                    if (Other.Index != M.Index && Other.Team == M.Team && Other.Alive() &&
                        Length2D(Other.Position - P) <= 1800. && std::abs(Other.Position.Z - P.Z) < 900.) ++Neighbors;
            Counts.SlowClusters += Neighbors >= 2;
        }
        // Actual displacement toward the same selected track at both endpoints, independent of the requested throttle.
        const int T = M.SelectedEnemyIdx;
        if (M.Build.WeightClass != EWeightClass::Light && T >= 0 && T == S.Target && Sim.GetTime() - M.LastEnemySeenTime[T] <= 2.)
        {
            const FVec Goal = M.DelayedEnemyPos[T];
            Counts.LeadTrackSamples += Friends > Opponents;
            if (Length2D(Goal - S.Position) - Length2D(Goal - P) > 300. * SampleDt)
            {
                ++Counts.Advances;
                Counts.LeadAdvances += Friends > Opponents;
                Counts.GroupAdvances += Friends > 1;
                bool Nearby = false;
                for (const auto& Other : Sim.GetMechs())
                    if (Other.Team == M.Team && Other.Index != M.Index && Other.ReactorOnline() &&
                        Length2D(Other.Position - P) <= 15000.) { Nearby = true; break; }
                const bool Unsupported = !Nearby && Sim.SquadPicture(M, T).CoveringAllies == 0;
                Counts.UnsupportedAdvances += Unsupported;
                Counts.UnsupportedGroupAdvances += Unsupported && Friends > 1;
            }
        }
        S.Position = P;
        S.Target = T;
    }

    void Step(const FCanyonArenaSim& Sim)
    {
        const double Now = Sim.GetTime(), Dt = Now - LastTime;
        const bool Sample = Now - SpatialTime >= 1. - 1.e-7;
        const auto& Mechs = Sim.GetMechs();
        int AliveBefore[2]{}, AliveNow[2]{};
        std::array<bool, kMaxMechs> Fired{};
        for (const auto& M : Mechs)
        {
            auto& S = Seat[M.Index];
            AliveBefore[M.Team] += S.bAlive;
            AliveNow[M.Team] += M.Alive();
            double Latest = S.LastEmission;
            for (const auto& Cycle : M.Arsenal.Cycles) Latest = std::max(Latest, Cycle.LastEmission);
            Fired[M.Index] = Latest > S.LastEmission;
            S.LastEmission = Latest;
            if (FirstCombat < 0. && M.EnemyDamageDealt > 0.) FirstCombat = Now;
        }
        if (AliveBefore[0] == 1 && AliveBefore[1] == 1) { bReachedDuel = true; DuelSeconds += Dt; }
        for (const auto& M : Mechs)
        {
            auto& S = Seat[M.Index];
            auto& C = ByTeam[M.Team];
            if (S.bAlive && FirstCombat >= 0. && LastTime >= FirstCombat && M.Build.WeightClass != EWeightClass::Light)
            {
                C.NonlightCombatSeconds += Dt;
                C.NonlightDrySeconds += std::max(0., Now - std::max(LastTime, std::max(FirstCombat, S.LastActivity) + 15.));
            }
            if (Fired[M.Index] || M.SpotAssistDamage > S.LastSpotCredit) S.LastActivity = Now;
            S.LastSpotCredit = M.SpotAssistDamage;
            S.bAlive = M.Alive();
            if (!M.Alive()) continue;
            if (Sample) Spatial(Sim, M, S, Now - SpatialTime, AliveNow[M.Team], AliveNow[1 - M.Team]);

            // A completed brief direct-visibility interval: proxy for a peek, including a target ducking away.
            if (std::strncmp(M.Build.Name, "JM6-", 4) == 0)
            {
                bool Visible = false;
                for (const auto& Enemy : Mechs)
                    if (Enemy.Team != M.Team && Enemy.Alive() && M.EnemySeenDirect[Enemy.Index]) { Visible = true; break; }
                if (Visible || S.PeekStart >= 0.) S.bPeekFired |= Fired[M.Index];
                if (Visible && S.PeekStart < 0.) S.PeekStart = Now;
                if (!Visible && S.PeekStart >= 0.)
                {
                    if (Now - S.PeekStart >= 0.3 && Now - S.PeekStart <= 12.)
                    {
                        ++C.JagerPeeks;
                        C.JagerDryPeeks += !S.bPeekFired;
                    }
                    S.PeekStart = -1.;
                    S.bPeekFired = false;
                }
            }
            // Open one reply opportunity per directed enemy burst with >=2s of earlier quiet.
            // A response needs a later decision interval, aimed back at that same opponent, within two seconds.
            for (const auto& Enemy : Mechs)
            {
                if (Enemy.Team == M.Team) continue;
                auto& Pair = Exchange[M.Index][Enemy.Index];
                if (Pair.bOpen && Now - Pair.Opened > 2. + 1.e-7) Pair.bOpen = false;
                if (Pair.bOpen && Fired[M.Index] && M.SelectedEnemyIdx == Enemy.Index && M.EnemySeenDirect[Enemy.Index])
                { ++C.Replies; Pair.bOpen = false; }
                if (Fired[Enemy.Index] && Enemy.SelectedEnemyIdx == M.Index && M.EnemySeenDirect[Enemy.Index])
                {
                    if (Now - Pair.LastIncoming > 2. + 1.e-7)
                    { ++C.ReplyWindows; Pair.bOpen = true; Pair.Opened = Now; }
                    Pair.LastIncoming = Now;
                }
            }
        }
        LastTime = Now;
        if (Sample) SpatialTime = Now;
    }
};
}
