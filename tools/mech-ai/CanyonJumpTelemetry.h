#pragma once

#include "CanyonTacticalGym.h"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace CanyonAI2017
{

struct FPopCounts
{
    int OnlineTicks = 0;
    int JetRequests = 0;
    int Takeoffs = 0;
    int AirborneShots = 0;
    int HeightShots = 0;
    int CoveredShots = 0;
    int LostSight = 0;
    int Completed = 0;
    int MaxRepeatsOnOneTarget = 0;
    int AnyCoverWindow = 0;
    int OpenGroundTakeoffs = 0;
    int ReadyLaneTakeoffs = 0;
    int GroundSamples = 0;
    int ReadyLaneSamples = 0;
    int MissingContactTakeoffs = 0;
    int CoveredTakeoffs = 0;
    int GroundedOpportunities = 0;
    double LargestRequest = -1.;
    double FirstLaunch = -1.;
    double FirstShot = -1.;
    double FirstHidden = -1.;
    double FirstHeight = 0.;
    int FirstTarget = -1;
    std::string FirstWeapon;
};

struct FPopTarget
{
    double At = -1.;
    double Height = 0.;
    int HiddenTicks = 0;
    std::string Weapon;
};

struct FPopFlight
{
    bool Active = false;
    bool AirShot = false;
    bool HeightShot = false;
    bool CoveredShot = false;
    bool Lost = false;
    bool Completed = false;
    unsigned StartedHidden = 0;
    unsigned StartedProtected = 0;
    double Launch = -1.;
    double Landed = -1.;
    double ArsenalAtLaunch = 0.;
    std::array<FPopTarget, kMaxMechs> Shot{};
};

struct FCanyonJumpTelemetryCollector : public FCanyonJumpTelemetry
{
    FPopCounts Counts;
    FPopFlight Flight;
    std::array<int, kMaxMechs> Repeats{};
    unsigned NextHidden = 0;
    unsigned NextProtected = 0;
    bool ReadyGroundLane = false;

    void Reset(int InFocal)
    {
        Focal = InFocal;
        Counts = FPopCounts{};
        Flight = FPopFlight{};
        Repeats.fill(0);
        NextHidden = 0;
        NextProtected = 0;
        ReadyGroundLane = false;
    }

    void BeforeMove(const FCanyonMap& Map, const FCanyonMech& M, const std::vector<FCanyonMech>& Others,
                    float JetRequest, bool Jets, double Now) override
    {
        if (!M.ReactorOnline()) return;
        ++Counts.OnlineTicks;
        Counts.JetRequests += (JetRequest > 0.15f ? 1 : 0);
        Counts.LargestRequest = std::max(Counts.LargestRequest, static_cast<double>(JetRequest));
        if (!M.bGrounded) return;

        const bool CheckOpportunity = M.JetFuel > 0.45 && static_cast<int>(Now * 30. + 0.5) % 6 == 0;  // sample at 5 Hz
        if (CheckOpportunity) ++Counts.GroundSamples;
        if (!Jets && !CheckOpportunity) return;

        NextHidden = 0;
        NextProtected = 0;
        ReadyGroundLane = false;
        bool HadOpportunity = false;

        for (const auto& E : Others)
        {
            if (E.Team == M.Team || !E.Alive()) continue;
            const FVec Center = E.RegionCenter(ERegion::Hull), Eye = M.Eye();
            if (Map.HasLineOfSight(Eye, Center))
            {
                if (E.Index != M.SelectedEnemyIdx || !M.EnemySeenDirect[E.Index]) continue;
                const auto Online = M.OnlineMounts();
                for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
                {
                    const auto Gun = M.Arsenal.MountedWeapon(Mount);
                    if (!Gun || TimberWolf::WeaponDefinition(*Gun).Missile.bGuided || !M.Arsenal.CanStart(Mount, Online)) continue;
                    const FVec Muzzle = M.MuzzleOrigin(Mount);
                    const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*Gun)];
                    if (Length(Center - Muzzle) <= 100. * Spec.MaxMeters && Map.HasLineOfSight(Muzzle, Center))
                    {
                        ReadyGroundLane = true;
                        break;
                    }
                }
            }
            else
            {
                NextHidden |= (1u << E.Index);
                if (!Map.HasLineOfSight(E.Eye(), M.RegionCenter(ERegion::Hull)))
                    NextProtected |= (1u << E.Index);
                if (CheckOpportunity && !HadOpportunity && Length(Center - Eye) < 68000. &&
                    Map.HasLineOfSight(Eye + FVec{0., 0., 600.}, Center))
                {
                    HadOpportunity = true;
                    Counts.AnyCoverWindow = 1;
                }
            }
        }
        if (HadOpportunity) ++Counts.GroundedOpportunities;
        if (CheckOpportunity && ReadyGroundLane) ++Counts.ReadyLaneSamples;
    }

    void AfterMove(const FCanyonMap& Map, const FCanyonMech& M, const std::vector<FCanyonMech>& Others, double Now) override
    {
        if (!M.bGrounded && M.bJetsActive && (!Flight.Active || Flight.Landed >= 0.))
        {
            Flight = FPopFlight{};
            Flight.Active = true;
            Flight.Launch = Now;
            Flight.ArsenalAtLaunch = M.Arsenal.Time;
            Flight.StartedHidden = NextHidden;
            Flight.StartedProtected = NextProtected;
            ++Counts.Takeoffs;
            if (ReadyGroundLane) ++Counts.ReadyLaneTakeoffs;

            const int TargetIdx = M.SelectedEnemyIdx;
            if (TargetIdx < 0 || TargetIdx >= static_cast<int>(Others.size()) ||
                !Others[static_cast<std::size_t>(TargetIdx)].Alive() ||
                Others[static_cast<std::size_t>(TargetIdx)].Team == M.Team)
            {
                ++Counts.MissingContactTakeoffs;
            }
            else if ((NextHidden & (1u << TargetIdx)) == 0)
            {
                ++Counts.OpenGroundTakeoffs;
            }
            else
            {
                ++Counts.CoveredTakeoffs;
            }
        }
        if (!Flight.Active) return;
        if (M.bGrounded && Flight.Landed < 0.) Flight.Landed = Now;
        if (Flight.Landed >= 0. && Now - Flight.Landed > 1.5) { Flight.Active = false; return; }
        if (!Flight.CoveredShot || Flight.Completed) return;

        const double Height = M.Position.Z - Map.FloorHeightCm(M.Position.X, M.Position.Y);
        for (const auto& E : Others)
        {
            if (E.Index < 0 || E.Index >= kMaxMechs) continue;
            auto& Shot = Flight.Shot[static_cast<std::size_t>(E.Index)];
            if (Shot.At < 0. || Now - Shot.At > 4. || !E.Alive() || E.Team == M.Team) continue;
            const auto Hull = E.RegionCenter(ERegion::Hull);
            const double Drop = Shot.Height - Height;
            const bool Rehid = (M.bGrounded || M.VerticalVelCmPerSec < 0.) && Drop >= 50. &&
                !Map.HasLineOfSight(M.Eye(), Hull) && Map.HasLineOfSight(M.Eye() + FVec{0., 0., Drop}, Hull);
            if (Rehid && !Flight.Lost) { Flight.Lost = true; ++Counts.LostSight; }
            const bool Protected = Rehid && (Flight.StartedProtected & (1u << E.Index)) &&
                !Map.HasLineOfSight(E.Eye(), M.RegionCenter(ERegion::Hull));
            Shot.HiddenTicks = Protected ? Shot.HiddenTicks + 1 : 0;
            if (Shot.HiddenTicks < 9) continue;
            ++Counts.Completed;
            Flight.Completed = true;
            Counts.MaxRepeatsOnOneTarget = std::max(Counts.MaxRepeatsOnOneTarget, ++Repeats[static_cast<std::size_t>(E.Index)]);
            if (Counts.FirstShot < 0.)
            {
                Counts.FirstLaunch = Flight.Launch;
                Counts.FirstShot = Shot.At;
                Counts.FirstHeight = Shot.Height;
                Counts.FirstHidden = Now;
                Counts.FirstTarget = E.Index;
                Counts.FirstWeapon = Shot.Weapon;
            }
            break;
        }
    }

    void Fired(const FCanyonMap& Map, const FCanyonMech& M, const FCanyonMech& Target, int Mount,
               ERegion Aim, const char* Weapon, double Now) override
    {
        if (M.bGrounded || !Flight.Active || Flight.Landed >= 0. || !Target.Alive() ||
            Mount < 0 || Mount >= Armory::SocketCount ||
            M.Arsenal.Cycles[static_cast<std::size_t>(Mount)].LastStart + 1.e-7 < Flight.ArsenalAtLaunch) return;
        if (!Flight.AirShot) { Flight.AirShot = true; ++Counts.AirborneShots; }
        const double Height = M.Position.Z - Map.FloorHeightCm(M.Position.X, M.Position.Y);
        const auto Muzzle = M.MuzzleOrigin(Mount), Body = Target.RegionCenter(Aim), Hull = Target.RegionCenter(ERegion::Hull);
        if (Height < 100. || !Map.HasLineOfSight(M.Eye(), Hull) || !Map.HasLineOfSight(Muzzle, Body) ||
            Map.HasLineOfSight(Muzzle - FVec{0., 0., Height}, Body)) return;
        if (!Flight.HeightShot) { Flight.HeightShot = true; ++Counts.HeightShots; }
        if (!(Flight.StartedHidden & (1u << Target.Index)) || Now - Flight.Launch > 5. || Flight.Completed) return;
        if (!Flight.CoveredShot) { Flight.CoveredShot = true; ++Counts.CoveredShots; }
        if (Target.Index >= 0 && Target.Index < kMaxMechs)
        {
            auto& S = Flight.Shot[static_cast<std::size_t>(Target.Index)];
            S.At = Now;
            S.Height = Height;
            S.Weapon = (Weapon ? Weapon : "");
        }
    }
};

} // namespace CanyonAI2017
