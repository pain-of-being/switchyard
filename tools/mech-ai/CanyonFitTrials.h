#pragma once

#include "CanyonTacticalGym.h"

#include <stdexcept>
#include <string>
#include <vector>

namespace CanyonAI2017
{
struct FTransferCase
{
    const char* ParentName;
    const char* OriginalWeapon;
    const char* Replacement;
};

inline constexpr FTransferCase TransferCases[] = {
    {"LCT-1E 6xML Poker", Armory::ISMediumLaser.Id, Armory::ISSmallPulse.Id},
    {"RVN-3L 2xERLL Sniper", Armory::ISERLargeLaser.Id, Armory::ISLargeLaser.Id},
    {"AS7-S AC20 4xSRM6A 2xML", Armory::SRM6Artemis.Id, Armory::SRM4Artemis.Id},
    {"WHK-Prime 4xcERPPC", Armory::ERPPC.Id, Armory::ERLargeLaser.Id}
};

// Parents occupy the first ParentCount entries. The gym borrows Builds for the life of a match.
struct FCanyonFitPool
{
    std::vector<FCuratedBuild> Builds;
    int ParentCount = 0;
    std::vector<std::string> Change;
    std::vector<std::vector<int>> TrainingVariants;
    std::vector<std::vector<int>> HeldOutVariants;
};

inline bool SameTrialFit(const Armory::FLoadout& A, const Armory::FLoadout& B)
{
    if (!A.SameChassis(B)) return false;
    for (auto R : MechChassis::AllRegions)
        if (Armory::SectionDiffers(A, B, R)) return false;
    return true;
}

inline bool IsUtilityWeapon(const Armory::FWeaponDefinition& Weapon)
{
    return Weapon.IsTAG() || Weapon.IsNARC() || Weapon.Damage <= 0.;
}

inline bool IsValidWeaponSwap(const Armory::FWeaponDefinition& Before, const Armory::FWeaponDefinition& After)
{
    if (&Before == &After || Before.Mount != After.Mount || !Armory::SameId(Before.Ammo, After.Ammo)) return false;
    if (IsUtilityWeapon(Before) || IsUtilityWeapon(After)) return false;
    if (Before.Missile.bGuided != After.Missile.bGuided || Before.Missile.bNeedsLock != After.Missile.bNeedsLock) return false;
    if (std::abs(Before.Tons - After.Tons) > 2. + 1.e-6) return false;
    // Reject severe mass downgrades (e.g. cMPL -> cERMicro, SRM6 -> SRM2) that gut a mount without rebalancing.
    if (After.Tons < 0.5 * Before.Tons - 1.e-6) return false;
    return true;
}

inline bool CheckVariantGroupsAndHeat(const Armory::FLoadout& Fit, const TimberWolf::FGroupSetup& Groups,
                                      double& OutWorstBankHeatFrac)
{
    TimberWolf::FArsenal Arsenal;
    Arsenal.SetLoadout(Fit);
    Arsenal.Groups = Groups;
    MechChassis::FChassisDamageModel Fresh(Fit.FittedProtection());
    const auto Sinks = TimberWolf::HeatSinksFor(Fresh);
    for (int M = 0; M < Armory::SocketCount; ++M)
        if (Arsenal.MountedWeapon(M) && !Groups.Members[static_cast<std::size_t>(M)]) return false;
    OutWorstBankHeatFrac = 0.;
    for (int G = 1; G <= TimberWolf::GroupCount; ++G)
    {
        bool bHasCharge = false, bHasNonCharge = false;
        TimberWolf::FClassicVolleyHeat Volley;
        double BankHeat = 0.;
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            if (!Groups.Has(M, G)) continue;
            const auto W = Arsenal.MountedWeapon(M);
            if (!W) continue;
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            if (Def.Projectile.Charge > 0.) bHasCharge = true;
            else bHasNonCharge = true;
            Volley.Count(Def, true);
            BankHeat += TimberWolf::Weapons[static_cast<std::size_t>(*W)].InstalledHeat();
        }
        if (bHasCharge && bHasNonCharge) return false;
        if (Groups.IsChained(G)) continue;
        OutWorstBankHeatFrac = std::max(OutWorstBankHeatFrac, (BankHeat + Volley.ExtraHeat()) / std::max(1., Sinks.Capacity));
    }
    return true;
}

inline bool IsCompetitiveVariant(const FCuratedBuild& Parent, const Armory::FLoadout& Fit,
                                 const TimberWolf::FGroupSetup& Groups)
{
    if (!Fit.IsDeployable() || !CanDamageAtCanyonRange(Fit)) return false;
    const auto& Base = Parent.Loadout;
    const double MaxTons = static_cast<double>(Fit.Chassis().MaxTons);
    const double LostTons = Base.TotalTons() - Fit.TotalTons();
    if (LostTons > 1.e-6)
    {
        // Cap avoidable tonnage shed by a single un-rebalanced edit, scaled by chassis size.
        const double MaxDropTons = std::min(2.0, 0.03 * MaxTons);
        if (LostTons > MaxDropTons + 1.e-6) return false;
        const double BaseFreeFrac = std::max(0., (MaxTons - Base.TotalTons()) / MaxTons);
        const double FreeFrac = std::max(0., (MaxTons - Fit.TotalTons()) / MaxTons);
        const double MaxFreeFrac = std::max(0.05, BaseFreeFrac + (Fit.Chassis().FixedEngine ? 0.025 : 0.021));
        if (FreeFrac > MaxFreeFrac + 1.e-6) return false;
    }
    double BankHeatFrac = 0., ParentBankHeatFrac = 0.;
    if (!CheckVariantGroupsAndHeat(Fit, Groups, BankHeatFrac)) return false;
    CheckVariantGroupsAndHeat(Base, Parent.Groups, ParentBankHeatFrac);
    if (BankHeatFrac > 0.85 + 1.e-6 && BankHeatFrac > ParentBankHeatFrac + 0.02) return false;
    const auto FitMetrics = Evaluate2017Build(Fit);
    const auto ParentMetrics = Evaluate2017Build(Base);
    if (FitMetrics.HeatNeutralRatio < 0.30 && FitMetrics.HeatNeutralRatio < ParentMetrics.HeatNeutralRatio - 0.02)
        return false;
    return true;
}

inline FCanyonFitPool BuildCanyonFitPool()
{
    FCanyonFitPool Pool;
    Pool.Builds = GetCurated2017Roster();
    Pool.ParentCount = static_cast<int>(Pool.Builds.size());
    Pool.Change.resize(Pool.ParentCount, "parent");
    Pool.TrainingVariants.resize(Pool.ParentCount);
    Pool.HeldOutVariants.resize(Pool.ParentCount);

    // Training parents inherit the live curated armor layout verbatim without mutating splits.
    for (const auto& Build : Pool.Builds)
        if (!Build.Loadout.IsDeployable()) throw std::logic_error(std::string("Cannot deploy parent ") + Build.Name);

    for (int I = 0; I < Pool.ParentCount; ++I)
    {
        const FCuratedBuild Parent = Pool.Builds[I]; // Appending variants can move Pool.Builds.
        const auto& Base = Parent.Loadout;
        std::vector<int> Variants;
        int TransferIndex = -1;
        auto Add = [&](const Armory::FLoadout& Fit, const std::string& Description, bool Reserve = false)
        {
            const auto Groups = BuildTacticalGroups(Fit);
            if (!IsCompetitiveVariant(Parent, Fit, Groups)) return;
            // Reserve exact fits globally, including all parents, before sampling either split.
            for (const auto& Existing : Pool.Builds)
                if (SameTrialFit(Fit, Existing.Loadout)) return;
            auto New = Parent;
            New.Loadout = Fit;
            New.Groups = Groups;
            Variants.push_back(static_cast<int>(Pool.Builds.size()));
            if (Reserve) TransferIndex = Variants.back();
            Pool.Builds.push_back(std::move(New));
            Pool.Change.push_back(Description);
        };

        // Swap a single gun. Keep its ammo family, hardpoint and the rest of the fit.
        // Equivalent copies of the same gun do not generate near-identical training and test cases.
        std::vector<int> SeenWeapons;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto* Before = Base.WeaponAt(Mount);
            const int Weapon = Base.WeaponIndex(Mount);
            if (!Before || std::find(SeenWeapons.begin(), SeenWeapons.end(), Weapon) != SeenWeapons.end()) continue;
            SeenWeapons.push_back(Weapon);
            if (IsUtilityWeapon(*Before)) continue;
            for (const auto* After : Armory::LiveWeapons)
            {
                if (!Base.Offers(*After) || !IsValidWeaponSwap(*Before, *After)) continue;
                auto Fit = Base;
                if (!Fit.SetWeapon(Mount, After->Id)) continue;
                const bool Reserve = std::any_of(std::begin(TransferCases), std::end(TransferCases), [&](const auto& Case)
                {
                    return Armory::SameId(Case.ParentName, Parent.Name) && Armory::SameId(Case.OriginalWeapon, Before->Id)
                        && Armory::SameId(Case.Replacement, After->Id);
                });
                Add(Fit, std::string(Before->Id) + " -> " + After->Id + " (socket " + std::to_string(Mount) + ")", Reserve);
            }
        }
        if (Base.HasChassisUpgrades())
        {
            for (int Delta : {-5, 5})
            {
                auto Fit = Base;
                auto Engine = Base.GetEngine();
                Engine.Rating += Delta;
                if (Fit.SetEngine(Engine)) Add(Fit, "engine " + std::to_string(Engine.Rating));
            }
            for (int Delta : {-1, 1})
            {
                auto Fit = Base;
                const int Count = Base.GetSinkCount() + Delta;
                if (Fit.SetSinkCount(Count)) Add(Fit, "heat sinks " + std::to_string(Count));
            }
        }

        // Stable split per parent. One-variant families remain available for training.
        FRandom SplitRng(209047ull + static_cast<uint64_t>(I) * 65537ull);
        for (std::size_t N = Variants.size(); N > 1; --N)
            std::swap(Variants[N - 1], Variants[SplitRng.Next() % N]);
        const bool RequiresTransfer = std::any_of(std::begin(TransferCases), std::end(TransferCases), [&](const auto& Case)
        {
            return Armory::SameId(Case.ParentName, Parent.Name);
        });
        if (RequiresTransfer && TransferIndex < 0)
            throw std::logic_error(std::string("Missing reserved transfer fit for ") + Parent.Name);
        if (TransferIndex >= 0)
            std::iter_swap(Variants.begin(), std::find(Variants.begin(), Variants.end(), TransferIndex));
        const std::size_t TestCount = Variants.size() < 2 && !RequiresTransfer ? 0 : std::max<std::size_t>(1, Variants.size() / 4);
        Pool.HeldOutVariants[I].assign(Variants.begin(), Variants.begin() + TestCount);
        Pool.TrainingVariants[I].assign(Variants.begin() + TestCount, Variants.end());
    }
    return Pool;
}

inline const FCanyonFitPool& GetCanyonFitPool()
{
    static const FCanyonFitPool Pool = BuildCanyonFitPool();
    return Pool;
}

inline std::vector<int> BalancedTeamParents(const FCanyonFitPool& Pool, int TeamSize, FRandom& Rng,
                                            int ForcedParent = -1, int ForcedSlot = 0)
{
    auto Team = DrawBalancedCanyonTeam(Pool.Builds, Pool.ParentCount, TeamSize, Rng, ForcedParent, ForcedSlot);
    if (Team.empty()) throw std::invalid_argument("cannot fill the four Canyon weight classes");
    return Team;
}

inline int ResetTrainingMatch(FCanyonArenaSim& Sim, const FCanyonFitPool& Pool, int TeamSize, bool Close,
                               int Episode, int VariantPercent, uint64_t Seed, bool SwapSides = false)
{
    FRandom Rng(Seed ^ 0xA78B24D957246A3Dull); // independent of the gym spawn RNG
    std::vector<int> Fits(static_cast<std::size_t>(2 * TeamSize));
    if (TeamSize == 8 || TeamSize == 12)
    {
        for (int Team = 0; Team < 2; ++Team)
        {
            const auto Line = BalancedTeamParents(Pool, TeamSize, Rng);
            std::copy(Line.begin(), Line.end(), Fits.begin() + Team * TeamSize);
        }
    }
    else
    {
        for (int& Fit : Fits) Fit = static_cast<int>(Rng.Next() % Pool.ParentCount);
    }
    // The permutation distributes substitutions through each 100-episode block. It is independent of the
    // trainer's every-fifth-episode full-map schedule and leaves the parent and spawn draws paired across arms.
    const int Slot = ((Episode % 100) * 37 + ((Episode / 100) % 100) * 13 + 17) % 100;
    int Substitutions = 0;
    if (Slot < VariantPercent)
    {
        for (int Team = 0; Team < 2; ++Team)
        {
            const int Start = static_cast<int>(Rng.Next() % TeamSize);
            for (int Offset = 0; Offset < TeamSize; ++Offset)
            {
                int& Fit = Fits[Team * TeamSize + (Start + Offset) % TeamSize];
                const auto& Choices = Pool.TrainingVariants[Fit];
                if (Choices.empty()) continue;
                Fit = Choices[Rng.Next() % Choices.size()];
                ++Substitutions;
                break;
            }
        }
    }
    if (SwapSides) std::rotate(Fits.begin(), Fits.begin() + TeamSize, Fits.end());
    if (!Close && (TeamSize == 8 || TeamSize == 12))
    {
        if (!Sim.ResetSkirmishMatch(TeamSize, Seed, &Fits))
            throw std::runtime_error("Skirmish requires the surveyed Canyon landing positions");
    }
    else Sim.ResetMatch(TeamSize, Close, &Fits);
    return Substitutions;
}
} // namespace CanyonAI2017
