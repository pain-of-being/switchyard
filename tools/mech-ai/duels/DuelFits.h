#pragma once

#include "CanyonTacticalGym.h"

#include <array>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace CanyonDuels
{
using namespace CanyonAI2017;

struct FTrial
{
    int Challenger;
    int Opponent;
    std::string Change;
};

inline int FitIndex(const std::vector<FCuratedBuild>& Roster, std::string_view Name)
{
    for (size_t I = 0; I < Roster.size(); ++I)
        if (Name == Roster[I].Name) return static_cast<int>(I);
    throw std::runtime_error("Unknown roster fit: " + std::string(Name));
}

inline void ResetDuel(FCanyonArenaSim& Sim, const FCanyonMap& Map, const FTrial& Trial,
                      uint64_t Seed, int Side, double Seconds)
{
    Sim.TeamComms.fill(ECanyonComms::Off);
    Sim.TacticsV2.fill(true);
    Sim.BuildPositioning.fill(true);
    Sim.PrecisionGunnery.fill(true);
    Sim.bPrecisionGunnery = true;
    for (auto& Doctrine : Sim.Doctrine)
    {
        Doctrine.bSmallTeams = Doctrine.bTeamDoctrine = Doctrine.bPairCommit = false;
        Doctrine.bCohesion = Doctrine.bFocusFirst = false;
    }

    FRandom Random(Seed ^ 0x0B9F2D7A1057ULL);
    const bool Close = Random.Next() % 3 != 0;
    std::vector<FCanyonSpawnPoint> A, B;
    Map.SampleTeamSpawns(Random, 1, Close, A, B);
    std::array<FCanyonSpawnPoint, 2> Spawns{A.at(0), B.at(0)};
    for (auto& Spawn : Spawns)
    {
        // Preserve the historical fixture's two draws with a defined x/y order.
        // The original g++ bench evaluated the y argument first.
        if (!Close)
        {
            const double Y = Spawn.Location.Y + Random.Range(-6500., 6500.);
            const double X = Spawn.Location.X + Random.Range(-6500., 6500.);
            Spawn.Location = Map.FindNearestWalkable(X, Y);
        }
        Spawn.Yaw += Random.Range(-45., 45.);
    }
    std::vector<int> Fits(2, Trial.Opponent);
    Fits[Side] = Trial.Challenger;
    Sim.ResetMatch(1, Close, &Fits, MechBot::FSkill::Elite(), &Spawns);
    Sim.SetMatchSeconds(Seconds);
}

inline bool HasMountGeometry(const FCanyonMap& Map, const std::vector<FCuratedBuild>& Roster, int Fit)
{
    if (!Map.Geometry->Find(Roster.at(Fit).Loadout)) return false;
    FCanyonArenaSim Sim(&Map, 1, Roster);
    ResetDuel(Sim, Map, {Fit, Fit, ""}, 1, 0, 600.);
    const auto& Mech = Sim.GetMechs().front();
    for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        FVec Muzzle;
        if (Mech.Build.Loadout.WeaponAt(Mount) && !Mech.Body.MuzzleLocal(Mount, -1, 0., Muzzle)) return false;
    }
    return true;
}

inline std::vector<FTrial> TenFitTrials(std::vector<FCuratedBuild>& Roster, const FCanyonMap& Map)
{
    using namespace Armory;
    static constexpr const char* Names[] = {
        "BJ-3 2xPPC Jump Poptart", "CTF-3D Gauss + 2xERPPC", "VTR-DS 2xPPC + Gauss",
        "STK-3F 4xPPC", "AWS-8Q 3xPPC", "JM6-DD 3xUAC5", "CDA-3M UAC5 + 3xML",
        "HGN-733C 2xUAC5 + 2xPPC", "JR7-F 6xML Classic", "TDR-9SE 3xLPL Jump"};
    std::vector<FTrial> Trials;
    for (const char* Name : Names)
    {
        const int Parent = FitIndex(Roster, Name);
        const FCuratedBuild Stock = Roster.at(Parent); // Appending variations may reallocate the roster.
        if (!Stock.Loadout.IsDeployable() || !HasMountGeometry(Map, Roster, Parent))
            throw std::runtime_error("Invalid stock loadout or missing mount geometry: " + std::string(Name));
        Trials.push_back({Parent, Parent, "stock control"});
        const auto Sinks = Stock.Loadout.CriticalFit();
        auto Add = [&](FCuratedBuild Candidate, std::string Change, bool SwapAmmo = false)
        {
            auto& Fit = Candidate.Loadout;
            if (!Fit.SetSinkLayout(Sinks.ExternalSinks, Sinks.EngineMountedSinks) ||
                !Fit.IsDeployable() || !CanDamageAtCanyonRange(Fit)) return false;
            for (auto Region : MechChassis::AllRegions)
                for (auto Kind : AmmoTypes)
                {
                    int Original = Stock.Loadout.AmmoBins(Region, Kind);
                    if (SwapAmmo && Kind == EAmmo::AC5) Original = Stock.Loadout.AmmoBins(Region, EAmmo::UltraAC5);
                    if (SwapAmmo && Kind == EAmmo::UltraAC5) Original = 0;
                    if (Fit.AmmoBins(Region, Kind) != Original) return false;
                }
            const int Index = static_cast<int>(Roster.size());
            Roster.push_back(Candidate);
            if (!HasMountGeometry(Map, Roster, Index))
            {
                Roster.pop_back();
                return false;
            }
            Trials.push_back({Index, Parent, std::move(Change)});
            return true;
        };

        struct FSwap { const char* From; const char* To; const char* Label; bool SwapAmmo; };
        for (const auto& Swap : {FSwap{PPC.Id, ISERPPC.Id, "PPC to ER PPC", false},
                                FSwap{ISERPPC.Id, PPC.Id, "ER PPC to PPC", false},
                                FSwap{ISUltraAC5.Id, AutoCannon5.Id, "UAC5 to AC5", true}})
        {
            auto Candidate = Stock;
            auto& Fit = Candidate.Loadout;
            int Changed = 0;
            for (int M = 0; M < SocketCount; ++M)
                if (const auto* W = Fit.WeaponAt(M); W && SameId(W->Id, Swap.From))
                {
                    if (!Fit.SetWeapon(M, Swap.To)) { Changed = -1; break; }
                    ++Changed;
                }
            if (Changed <= 0) continue;
            if (Swap.SwapAmmo)
            {
                FAmmoBins Bins{};
                for (auto R : MechChassis::AllRegions)
                    Bins[MechChassis::ToIndex(R)] = Stock.Loadout.AmmoBins(R, EAmmo::UltraAC5);
                if (!Fit.SetAmmoLayout(EAmmo::UltraAC5, {}) || !Fit.SetAmmoLayout(EAmmo::AC5, Bins)) continue;
            }
            Add(Candidate, Swap.Label, Swap.SwapAmmo);
        }
        const int OriginalJets = Stock.Loadout.JumpJetCount();
        for (int Remove = 1; Remove <= OriginalJets; ++Remove)
        {
            if (Remove != 1 && Remove != OriginalJets) continue;
            auto Candidate = Stock;
            auto Layout = Candidate.Loadout.JumpJetLayout();
            int Left = Remove;
            for (auto& Section : Layout)
            {
                const int Take = std::min(Section, Left);
                Section -= Take;
                Left -= Take;
            }
            if (Candidate.Loadout.SetJumpJetLayout(Layout))
                Add(Candidate, std::to_string(OriginalJets - Remove) + " jets");
        }
        bool Moved = false;
        for (int From = 0; From < SocketCount && !Moved; ++From)
        {
            const auto* Weapon = Stock.Loadout.WeaponAt(From);
            if (!Weapon) continue;
            for (int To = 0; To < SocketCount && !Moved; ++To)
            {
                if (Stock.Loadout.WeaponAt(To) || Stock.Loadout.RegionForMount(To) == Stock.Loadout.RegionForMount(From)) continue;
                auto Candidate = Stock;
                if (!Candidate.Loadout.SetWeapon(From, nullptr) || !Candidate.Loadout.SetWeapon(To, Weapon->Id)) continue;
                Candidate.Groups.Members[To] = Candidate.Groups.Members[From];
                Candidate.Groups.Members[From] = 0;
                Moved = Add(Candidate, "move " + std::string(Weapon->Id) + " socket " + std::to_string(From) + " to " + std::to_string(To));
            }
        }
    }
    return Trials;
}
}
