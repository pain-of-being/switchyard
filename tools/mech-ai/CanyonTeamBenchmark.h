#pragma once

#include "CanyonFitTrials.h"
#include "CanyonTacticalGym.h"

#include <algorithm>
#include <array>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace CanyonAI2017
{

enum class EStart { Approach, Ridge, Drop };

inline const char* StartName(EStart Start)
{
    switch (Start)
    {
    case EStart::Approach: return "open";
    case EStart::Ridge: return "ridge";
    case EStart::Drop: return "drop";
    }
    return "";
}

inline int ParentIndex(const FCanyonFitPool& Pool, const char* Name)
{
    for (int I = 0; I < Pool.ParentCount; ++I)
        if (Armory::SameId(Name, Pool.Builds[I].Name)) return I;
    throw std::runtime_error(std::string("Missing benchmark parent: ") + Name);
}

// Screen close starts using the same reference height for both sides so substituting a gun or swapping
// controllers cannot move the encounter. Ridge starts have actual ground between the reference eye points.
inline uint64_t ScenarioSeed(const FCanyonMap& Map, uint64_t Seed, EStart Start, int TeamSize)
{
    if (Start == EStart::Drop) return Seed;
    for (int Attempt = 0; Attempt < 256; ++Attempt, Seed += 104729)
    {
        FRandom Rng(Seed);
        std::vector<FCanyonSpawnPoint> A, B;
        Map.SampleTeamSpawns(Rng, TeamSize, true, A, B);
        const FVec EyeOffset{0., 0., 1100.};
        const FVec From = A.front().Location + EyeOffset, To = B.front().Location + EyeOffset;
        if (Length2D(To - From) < 20000.) continue;
        if (Start == EStart::Approach && Map.HasLineOfSight(From, To)) return Seed;
        if (Start == EStart::Ridge)
            for (int Step = 1; Step < 32; ++Step)
            {
                const auto P = From + (To - From) * (Step / 32.);
                if (Map.FloorHeightCm(P.X, P.Y) > P.Z + 50.) return Seed;
            }
    }
    throw std::runtime_error("Could not find requested Canyon start");
}

struct FCase
{
    int Parent = -1, Fit = -1, Ally = -1, Opponent = -1, EnemyAlly = -1, Side = 0;
    EStart Start = EStart::Approach;
    uint64_t Seed = 0;
    int SeedIndex = 0;
    int ExplicitSize = 0;
    int FocalSlot = 0;
    std::vector<int> FullTeamBuilds{};
    std::vector<int> FullEnemyBuilds{};
    std::string TeamComp{};
    std::string EnemyComp{};

    FCase() = default;
    FCase(int InParent, int InFit, int InAlly, int InOpp, int InEnemyAlly, int InSide,
          EStart InStart, uint64_t InSeed, int InSeedIndex, int InExplicitSize = 0,
          int InFocalSlot = 0, std::vector<int> InTeamBuilds = {},
          std::vector<int> InEnemyBuilds = {}, std::string InTeamComp = "",
          std::string InEnemyComp = "")
        : Parent(InParent), Fit(InFit), Ally(InAlly), Opponent(InOpp), EnemyAlly(InEnemyAlly),
          Side(InSide), Start(InStart), Seed(InSeed), SeedIndex(InSeedIndex),
          ExplicitSize(InExplicitSize), FocalSlot(InFocalSlot),
          FullTeamBuilds(std::move(InTeamBuilds)), FullEnemyBuilds(std::move(InEnemyBuilds)),
          TeamComp(std::move(InTeamComp)), EnemyComp(std::move(InEnemyComp))
    {}

    int TeamSize() const { return ExplicitSize > 0 ? ExplicitSize : (Ally < 0 ? 1 : 2); }
};

// 4 canonical competitive meta parent builds covering the 4 Canyon weight classes in EWeightClass order:
// Light = 0, Medium = 1, Heavy = 2, Assault = 3.
inline const char* const kTeamFocalParentNames[4] = {
    "LCT-1E 6xML Poker",        // Light (20t)
    "HBK-4G AC20 Classic",       // Medium (50t)
    "MAD-3R Gauss + 2xERPPC",    // Heavy (75t)
    "AS7-S AC20 4xSRM6A 2xML"    // Assault (100t)
};

inline int TeamFocalParentIndex(const FCanyonFitPool& Pool, int Role)
{
    if (Role < 0 || Role >= 4) throw std::out_of_range("Invalid focal role index");
    return ParentIndex(Pool, kTeamFocalParentNames[Role]);
}

// Format human-readable roster composition with pool indices: e.g. "idx:name / idx:name [change] / ..."
inline std::string FormatTeamRoster(const FCanyonFitPool& Pool, const std::vector<int>& Builds)
{
    std::string Out;
    for (std::size_t I = 0; I < Builds.size(); ++I)
    {
        if (I > 0) Out += " / ";
        const int Idx = Builds[I];
        if (Idx >= 0 && Idx < static_cast<int>(Pool.Builds.size()))
        {
            Out += std::to_string(Idx) + ":" + Pool.Builds[static_cast<std::size_t>(Idx)].Name;
            if (Idx < static_cast<int>(Pool.Change.size()) &&
                !Pool.Change[static_cast<std::size_t>(Idx)].empty() &&
                Pool.Change[static_cast<std::size_t>(Idx)] != "parent")
            {
                Out += " [" + Pool.Change[static_cast<std::size_t>(Idx)] + "]";
            }
        }
        else
            Out += "Unknown";
    }
    return Out;
}

// Team-wide behavioral diagnostics summed across every evaluated living pilot.
// Sampled at ~1 Hz (every 6 decision steps at 6 Hz decision rate).
struct FTeamDiagnostics
{
    int ThreatDecisions = 0;
    int SupportedDecisions = 0;
    int UnsupportedOutnumberedDecisions = 0;
    int UnsupportedForwardDecisions = 0;
    int OpenSideDecisions = 0;
    int AimWeakSideDecisions = 0;

    void Sample(const FCanyonArenaSim& Sim, int EvaluatedTeam, const std::vector<FTacticalAction>& Actions)
    {
        const auto& Mechs = Sim.GetMechs();
        for (const auto& Pilot : Mechs)
        {
            if (Pilot.Team != EvaluatedTeam || !Pilot.Alive() || !Pilot.ReactorOnline()) continue;
            if (Pilot.Index >= static_cast<int>(Actions.size())) continue;
            const auto& Action = Actions[static_cast<std::size_t>(Pilot.Index)];

            const int Target = Sim.SelectTargetForAction(Pilot, Action.TargetChoice, Sim.AlliedFocusTarget(Pilot));

            // Weak side selection: aim at stripped/damaged side torso when paperdoll is scanned
            if (Target >= 0 && Target < static_cast<int>(Mechs.size()) &&
                Pilot.EnemySeenDirect[static_cast<std::size_t>(Target)] && Sim.HasScannedPaperdoll(Pilot, Target))
            {
                const auto& E = Mechs[static_cast<std::size_t>(Target)];
                const auto& L = E.Damage.GetHealth(ERegion::LeftTorso);
                const auto& R = E.Damage.GetHealth(ERegion::RightTorso);
                if (E.Build.Loadout.Chassis().MaxTons > 35 && E.Damage.GetHealth(ERegion::Hull).FrontArmor > 0.f &&
                    L.Structure > 0.f && R.Structure > 0.f && ((L.FrontArmor <= 0.f) != (R.FrontArmor <= 0.f)))
                {
                    ++OpenSideDecisions;
                    AimWeakSideDecisions += (Action.AimChoice == 1);
                }
            }

            // Squad support & local threat picture using Sim.SquadPicture:
            // A living friend nearby with no covering shot does NOT count as covering it.
            // Only genuine CoveringAllies counts toward support.
            const auto Pic = Sim.SquadPicture(Pilot, Target);
            if (Pic.LocalThreats > 0)
            {
                ++ThreatDecisions;
                const bool HasCoveringSupport = (Pic.CoveringAllies > 0);
                if (HasCoveringSupport) ++SupportedDecisions;

                // Unsupported locally outnumbered condition:
                // only no CoveringAllies and local known threats >= 2 and > NearbyAllies + 1.
                if (Pic.CoveringAllies == 0 && Pic.LocalThreats >= 2 && Pic.LocalThreats > (Pic.NearbyAllies + 1))
                {
                    ++UnsupportedOutnumberedDecisions;
                    if (Action.MoveForward > 0.25f && Action.FireChoice != 4)
                    {
                        ++UnsupportedForwardDecisions;
                    }
                }
            }
        }
    }
};

// Generates 96 matches per seed: 4 focal roles x 2 fits x 2 sides x 3 starts x 2 sizes.
// Roster composition is controlled: exactly 2 of each weight class at 8v8, 3 of each at 12v12.
// Optional positional role rotation: in trial 0, focal slot is Role (Lance 0 slots 0..3);
// in subsequent trials, rotates through Lance 1 and Lance 2 offsets to cover all formation slots.
inline std::vector<FCase> MakeTeamCases(const FCanyonFitPool& Pool, const FCanyonMap& Map,
                                        int SeedCount, uint64_t BaseSeed)
{
    std::vector<FCase> Cases;
    for (int Trial = 0; Trial < SeedCount; ++Trial)
    {
        for (const int Size : {8, 12})
        {
            for (const EStart Start : {EStart::Approach, EStart::Ridge, EStart::Drop})
            {
                for (int Role = 0; Role < 4; ++Role)
                {
                    const int Parent = TeamFocalParentIndex(Pool, Role);
                    const auto& HeldOut = Pool.HeldOutVariants[static_cast<std::size_t>(Parent)];
                    if (HeldOut.empty())
                        throw std::runtime_error("Focal parent has no held-out variants");

                    const int HeldOutFit = HeldOut[static_cast<std::size_t>(Trial % HeldOut.size())];
                    // Optional positional role rotation: distributes focal mechs across populated lance slots
                    const int FocalSlot = (Role + 4 * (Trial % (Size / 4))) % Size;

                    const uint64_t Seed = ScenarioSeed(
                        Map,
                        BaseSeed + 300007ull * Trial + 1009ull * Size + 101ull * static_cast<unsigned>(Start) + 17ull * Role,
                        Start, Size);

                    // Deterministic team rosters drawn from curated builds via shared BalancedTeamParents.
                    // Guarantees exactly Size/4 of each weight class (2 each at 8v8, 3 each at 12v12).
                    FRandom RosterRng(Seed ^ 0x5D38A4B19F2Cull);
                    const auto TeamBuilds = BalancedTeamParents(Pool, Size, RosterRng, Parent, FocalSlot);
                    const auto EnemyBuilds = BalancedTeamParents(Pool, Size, RosterRng);

                    if (TeamBuilds.size() != static_cast<std::size_t>(Size) ||
                        EnemyBuilds.size() != static_cast<std::size_t>(Size))
                        throw std::runtime_error("Failed to draw balanced canyon teams");

                    // Paired held-out roster: identical except replacing focal parent with same-class held-out variant
                    auto HeldOutTeamBuilds = TeamBuilds;
                    HeldOutTeamBuilds[static_cast<std::size_t>(FocalSlot)] = HeldOutFit;

                    const int AllyIdx = TeamBuilds[static_cast<std::size_t>((FocalSlot + 1) % Size)];
                    const int OpponentIdx = EnemyBuilds[static_cast<std::size_t>(FocalSlot)];
                    const int EnemyAllyIdx = EnemyBuilds[static_cast<std::size_t>((FocalSlot + 1) % Size)];

                    for (const int Fit : {Parent, HeldOutFit})
                    {
                        const auto& EvaluatedRoster = (Fit == Parent ? TeamBuilds : HeldOutTeamBuilds);
                        const std::string PolicyTeamComp = FormatTeamRoster(Pool, EvaluatedRoster);
                        const std::string OpponentTeamComp = FormatTeamRoster(Pool, EnemyBuilds);

                        // Preserve BOTH team arrays when swapping sides (EvaluatedRoster is policy team, EnemyBuilds is opponent team)
                        for (const int Side : {0, 1})
                        {
                            FCase C(Parent, Fit, AllyIdx, OpponentIdx, EnemyAllyIdx, Side,
                                    Start, Seed, Trial, Size, FocalSlot, EvaluatedRoster,
                                    EnemyBuilds, PolicyTeamComp, OpponentTeamComp);
                            Cases.push_back(std::move(C));
                        }
                    }
                }
            }
        }
    }
    return Cases;
}

} // namespace CanyonAI2017
