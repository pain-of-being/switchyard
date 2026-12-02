#pragma once

// Curated Historical MWO Competitive Roster (Pre-Clan 2013-2014 IS Classics +
// MetaMechs competitive lists and period chassis guides),
// adapted to Switchyard's XLR engine / DHS / critical-slot rules, with
// weapon-group builder, analytical scorer, and legal evolutionary MechLab mutator.
//
// Plain C++17 with zero Unreal Engine dependencies so it compiles cleanly in both
// MechPrototype (UE 5.8) and standalone Linux/Windows training & test binaries.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "MechLoadout.h"
#include "TimberWolfArsenal.h"
#include "TimberWolfDrive.h"

namespace CanyonAI2017
{
using MechChassis::ERegion;

enum class EWeightClass : uint8_t
{
    Light = 0,
    Medium = 1,
    Heavy = 2,
    Assault = 3
};

enum class ETacticalRole : uint8_t
{
    LightHarasser = 0,     // Fast flanker / rear-armor hunter / cap & spotter
    MediumBrawler = 1,     // Dead-side shield brawler / escort
    MediumSkirmisher = 2,  // Mobile mid/short skirmisher or mobile fire support
    HeavyLaserVomit = 3,   // High-alpha mid-range laser burn + cool behind cover
    HeavyGaussVomit = 4,   // Pinpoint Gauss/PPC/AC + laser burn trader
    HeavyJumpSupport = 5,  // Jump-jet LRM/SRM Canyon ridge support
    AssaultJumpSniper = 6, // Poptart PPC + Gauss ridge/jump sniper
    AssaultRidgePoker = 7, // High-mount energy crest poker (Stalker / BattleMaster / Supernova)
    AssaultBrawler = 8     // High-armor front-line push / dakka / splat
};

inline const char* RoleName(ETacticalRole Role)
{
    switch (Role)
    {
        case ETacticalRole::LightHarasser: return "LightHarasser";
        case ETacticalRole::MediumBrawler: return "MediumBrawler";
        case ETacticalRole::MediumSkirmisher: return "MediumSkirmisher";
        case ETacticalRole::HeavyLaserVomit: return "HeavyLaserVomit";
        case ETacticalRole::HeavyGaussVomit: return "HeavyGaussVomit";
        case ETacticalRole::HeavyJumpSupport: return "HeavyJumpSupport";
        case ETacticalRole::AssaultJumpSniper: return "AssaultJumpSniper";
        case ETacticalRole::AssaultRidgePoker: return "AssaultRidgePoker";
        case ETacticalRole::AssaultBrawler: return "AssaultBrawler";
    }
    return "Unknown";
}

// Single-trigger shot damage accounting for missile salvos, LB-X pellets, and burst shells.
inline double WeaponShotDamage(const TimberWolf::FWeaponSpec& Spec, const Armory::FWeaponDefinition& Def)
{
    if (Def.Delivery == Armory::EDelivery::Missile)
        return Spec.Damage * std::max(1, Def.Missile.Salvo);
    if (Def.Delivery == Armory::EDelivery::Projectile)
        return Spec.Damage * std::max(1, Def.Projectile.Pellets) * std::max(1, Def.Projectile.Shells);
    return Spec.Damage;
}

// Explicit filter excluding post-Oct-2017 releases (Piranha Jan 2018, Flea, Vulcan,
// Hellspawn, Corsair, Marauder II, Dervish, Hatchetman, Crusader, Bull Shark, Sunder,
// Stone Rhino, Fire Moth, Incubus, Champion, Fafnir, Annihilator, Nightstar, Osiris,
// Black Hawk-KU, Gauntlet, Behemoth, Hatamoto-Chi), custom studies (AtlasReaper),
// meme Charger 1A1, and modern Legend (-LGD) skin duplicates.
inline bool IsExcludedNon2017OrFiller(const char* Id)
{
    if (!Id || !*Id) return true;
    static constexpr const char* ExcludedPrefixes[] = {
        "PIR-", "SD1-", "BSK-", "SR-", "CRD-", "HCT-", "COR-", "MAD-4",
        "DV-", "VL-", "VT-", "FLE-", "FNR-", "HSN-", "INC-", "FMT-",
        "BHKU-", "GTL-", "BHN-", "OSR-", "CHP-", "HTM-", "ANH-", "NSR-",
        "WLF-C", "AtlasReaper", "CGR-1A1"
    };
    for (const char* Prefix : ExcludedPrefixes)
        if (std::strncmp(Id, Prefix, std::strlen(Prefix)) == 0) return true;

    const std::size_t Len = std::strlen(Id);
    if (Len >= 3 && std::strcmp(Id + Len - 3, "LGD") == 0) return true;
    if (Len >= 6 && std::strcmp(Id + Len - 6, "ESCORT") == 0) return true;
    return false;
}

// Curated 2013-2017 MWO competitive chassis families spanning Pre-Clan IS Classics & 2017 MetaMechs.
inline bool IsWhitelisted2017Chassis(const Armory::FFitProfile& Profile)
{
    if (Profile.TrainingOnly || IsExcludedNon2017OrFiller(Profile.Id)) return false;
    static constexpr const char* AllowedPrefixes[] = {
        // Lights
        "LCT-", "COM-", "ACH-", "SDR-", "UM-", "JR7-", "FS9-", "RVN-", "WLF-", "PNT-", "KFX-", "ADR-",
        // Mediums
        "CDA-", "VPR-", "IFR-", "SHC-", "BJ-", "HBK-", "NVA-", "CN9-", "ENF-", "TBT-",
        "SCR-", "SHD-", "GRF-", "BSW-", "CRB-", "WVR-", "KTO-", "PXH-",
        // Heavies
        "TimberWolf", "MDD-", "RFL-", "JM6-", "CPLT-", "TDR-", "HBR-", "EBJ-", "LBK-", "CTF-", "WHM-",
        "GHR-", "BL-", "MAD-", "ON1-", "TBR-", "QKD-", "RGH-", "DRG-", "ARC-", "NCT-",
        "NTG-", "SMN-", "HMN-",
        // Assaults
        "VTR-", "AWS-", "STK-", "BLR-", "WHK-", "HGN-", "MAL-", "SNV-", "MCII-",
        "DWF-", "BNC-", "EXE-", "KDK-", "AS7-", "KGC-", "CP-", "ZEU-", "GAR-"
    };
    for (const char* Prefix : AllowedPrefixes)
        if (std::strncmp(Profile.Id, Prefix, std::strlen(Prefix)) == 0) return true;
    return false;
}

inline EWeightClass WeightClassForTons(int Tons)
{
    if (Tons <= 35) return EWeightClass::Light;
    if (Tons <= 55) return EWeightClass::Medium;
    if (Tons <= 75) return EWeightClass::Heavy;
    return EWeightClass::Assault;
}

// Movement preferences for this fit, independent of the chassis' nominal weight class.
enum class EPositionStyle { Line, Skirmish, CloseSupport, Overwatch };

struct FCanyonPositioning
{
    double GiveGroundBelow; // fraction of the fitted, operational weapons' preferred range
    double SupportMeters;   // room to work away from the nearest wingman
    double LateralSpeed;    // fraction of full movement in a visible engagement
};

inline FCanyonPositioning PositioningFor(EPositionStyle Style)
{
    switch (Style)
    {
        case EPositionStyle::Skirmish:     return {0.42, 200., 0.55};
        case EPositionStyle::CloseSupport: return {0.32, 150., 0.70};
        case EPositionStyle::Overwatch:    return {0.72, 240., 0.16};
        default:                           return {0.45, 160., 0.22};
    }
}

struct FCuratedBuild
{
    const char* Name = "";
    const char* Archetype = "";
    const char* Era = "2017 Meta";
    EWeightClass WeightClass = EWeightClass::Heavy;
    ETacticalRole Role = ETacticalRole::HeavyLaserVomit;
    Armory::FLoadout Loadout;
    TimberWolf::FGroupSetup Groups;
    bool bHighMounts = false; // Cockpit/shoulder ridge-poking hardpoints
    int ShieldSide = 0;       // -1 = twist left arm/torso to tank, +1 = right, 0 = symmetric
    EPositionStyle PositionStyle = EPositionStyle::Line;
    int RecipeId = -1; // Append-only parent ID, independent of the active vector index.
};

// Sample without replacement within each weight class, then shuffle the drop slots. A paired
// benchmark can reserve one parent and replace it with a held-out edit after drawing the teams.
template<typename TRng>
inline std::vector<int> DrawBalancedCanyonTeam(const std::vector<FCuratedBuild>& Builds, int ParentCount, int TeamSize,
                                               TRng& Rng, int ForcedParent = -1, int ForcedSlot = 0)
{
    if (ParentCount < 0 || static_cast<std::size_t>(ParentCount) > Builds.size() || (TeamSize != 8 && TeamSize != 12) ||
        ForcedParent < -1 || ForcedParent >= ParentCount || ForcedSlot < 0 || ForcedSlot >= TeamSize)
        return {};
    std::array<std::vector<int>, 4> ByClass;
    for (int I = 0; I < ParentCount; ++I)
        if (I != ForcedParent) ByClass[static_cast<std::size_t>(Builds[I].WeightClass)].push_back(I);

    std::vector<int> Fits;
    if (ForcedParent >= 0) Fits.push_back(ForcedParent);
    for (std::size_t C = 0; C < ByClass.size(); ++C)
    {
        auto& Choices = ByClass[C];
        int Needed = TeamSize / 4;
        if (ForcedParent >= 0 && static_cast<std::size_t>(Builds[ForcedParent].WeightClass) == C) --Needed;
        if (static_cast<int>(Choices.size()) < Needed) return {};
        for (int I = 0; I < Needed; ++I)
        {
            const auto J = Rng.Next() % Choices.size();
            Fits.push_back(Choices[J]);
            Choices[J] = Choices.back();
            Choices.pop_back();
        }
    }
    for (std::size_t N = Fits.size(); N > 1; --N)
        std::swap(Fits[N - 1], Fits[Rng.Next() % N]);
    if (ForcedParent >= 0) std::iter_swap(Fits.begin() + ForcedSlot, std::find(Fits.begin(), Fits.end(), ForcedParent));
    return Fits;
}

// Held triggers, charge-and-release triggers and one-shot banks need independent controls.
inline TimberWolf::FGroupSetup BuildTacticalGroups(const Armory::FLoadout& Fit)
{
    TimberWolf::FGroupSetup Setup = TimberWolf::FGroupSetup::ForLoadout(Fit);
    Setup.Members = {};
    Setup.Chained = 0;
    std::array<bool, TimberWolf::GroupCount> Reserved{};
    for (int M = 0; M < Armory::SocketCount; ++M)
    {
        const auto* W = Fit.WeaponAt(M);
        if (!W || W->Projectile.Charge > 0.) continue;
        int Group = 0;
        if (W->Delivery == Armory::EDelivery::Stream || W->Projectile.SpinUp > 0.) Group = 5;
        else if (W->Missile.bGuided) Group = 4;
        else if (W->Delivery == Armory::EDelivery::Missile) Group = 3;
        if (Group)
        {
            Setup.Members[M] = static_cast<uint8_t>(1u << (Group - 1));
            Reserved[Group - 1] = true;
        }
    }

    // Separate any further charge rifles from the first pair so the pilot can release the pair first.
    int GaussGroup = 6, GaussInGroup = 0;
    for (int M = 0; M < Armory::SocketCount; ++M)
    {
        const auto* W = Fit.WeaponAt(M);
        if (!W || W->Projectile.Charge <= 0.) continue;
        if (GaussInGroup >= TimberWolf::GaussChargeLimit)
            for (int Lower = GaussGroup - 1; Lower > 0; --Lower)
                if (!Reserved[Lower - 1])
                {
                    GaussGroup = Lower;
                    GaussInGroup = 0;
                    break;
                }
        Setup.Members[M] = static_cast<uint8_t>(1u << (GaussGroup - 1));
        Reserved[GaussGroup - 1] = true;
        ++GaussInGroup;
    }

    std::array<const Armory::FWeaponDefinition*, TimberWolf::GroupCount> First{};
    std::array<int, TimberWolf::GroupCount> Count{};
    std::array<double, TimberWolf::GroupCount> BankHeat{};
    const MechChassis::FChassisDamageModel Fresh(Fit.FittedProtection());
    const double BankHeatLimit = .50 * TimberWolf::HeatSinksFor(Fresh).Capacity;
    for (int M = 0; M < Armory::SocketCount; ++M)
    {
        const auto* W = Fit.WeaponAt(M);
        if (!W || Setup.Members[M]) continue;
        const int Limit = TimberWolf::ClassicVolleyLimit(W->HeatScale.ClassicVolley);
        int Best = -1;
        double BestScore = -1.e9;
        for (int G = 0; G < TimberWolf::GroupCount; ++G)
        {
            if (Reserved[G]) continue;
            // Prefer a homogeneous bank, then an empty bank. A fit with more weapon types
            // than controls shares the nearest direct-fire range; a full family gets a new bank.
            double Score = 10000.;
            if (First[G])
            {
                Score = (First[G] == W ? 20000. : 0.) - std::abs(First[G]->Range.Optimal() - W->Range.Optimal()) - Count[G];
                if ((Limit && Count[G] >= Limit) || BankHeat[G] + W->Heat > BankHeatLimit) Score -= 30000.;
            }
            if (Score > BestScore) { BestScore = Score; Best = G; }
        }
        if (Best < 0) continue;
        if (!First[Best]) First[Best] = W;
        Setup.Members[M] = static_cast<uint8_t>(1u << Best);
        ++Count[Best];
        BankHeat[Best] += W->Heat;
        // Pathological mixed fits can run out of controls. Rotate this crowded bank one
        // barrel per window rather than giving it an indivisible, over-limit trigger.
        if (Limit && Count[Best] > Limit) Setup.Chained |= 1u << Best;
    }
    return Setup;
}

namespace Detail
{
inline void ClearExplicitAmmo(Armory::FLoadout& Fit)
{
    for (const auto Kind : Armory::AmmoTypes)
        if (Fit.OffersAmmo(Kind))
            Fit.SetAmmoLayout(Kind, Armory::FAmmoBins{});
}

inline void SetJumpJetsSmart(Armory::FLoadout& Fit, int DesiredJets)
{
    if (DesiredJets < 0) return;
    const int Target = std::clamp(DesiredJets, 0, Fit.MaxJumpJets());
    Armory::FRegionSlots Layout{};
    if (Target == 0)
    {
        Fit.SetJumpJetLayout(Layout);
        return;
    }
    static constexpr ERegion JetRegions[] = {
        ERegion::LeftTorso, ERegion::RightTorso, ERegion::Hull, ERegion::LeftLeg, ERegion::RightLeg
    };
    int Placed = 0;
    for (int Pass = 0; Pass < 6 && Placed < Target; ++Pass)
    {
        for (const ERegion R : JetRegions)
        {
            if (Placed >= Target) break;
            auto TrialLayout = Layout;
            ++TrialLayout[MechChassis::ToIndex(R)];
            Armory::FLoadout Trial = Fit;
            if (Trial.SetJumpJetLayout(TrialLayout) && Trial.CriticalFit().bFits)
            {
                Fit = Trial;
                Layout = TrialLayout;
                ++Placed;
            }
        }
    }
}

inline int AddAmmoTons(Armory::FLoadout& Fit, Armory::EAmmo Kind, int TotalBins)
{
    if (!Fit.OffersAmmo(Kind) || TotalBins <= 0) return 0;
    static constexpr ERegion Order[] = {
        ERegion::RightTorso, ERegion::LeftTorso, ERegion::LeftLeg, ERegion::RightLeg,
        ERegion::RightArm, ERegion::LeftArm, ERegion::Hull
    };
    Fit.SetAmmoLayout(Kind, Armory::FAmmoBins{});
    int Placed = 0;
    for (const ERegion R : Order)
    {
        const int Cap = (R == ERegion::LeftLeg || R == ERegion::RightLeg || R == ERegion::Hull) ? 1 : 3;
        for (int B = 0; B < Cap && Placed < TotalBins; ++B)
        {
            const int Cur = Fit.AmmoBins(R, Kind);
            Armory::FLoadout Trial = Fit;
            if (Trial.SetAmmoBins(R, Kind, Cur + 1) && Trial.CriticalFit().bFits)
            {
                Fit = Trial;
                ++Placed;
            }
            else break;
        }
    }
    return Placed;
}

inline bool AddCoolingSink(Armory::FLoadout& Fit)
{
    if (Fit.HasChassisUpgrades()) return Fit.SetSinkCount(Fit.GetSinkCount() + 1);
    auto Layout = Fit.CriticalFit();
    if (Layout.EngineMountedSinks < Fit.EngineSinkBays())
        return Fit.SetSinkLayout(Layout.ExternalSinks, Layout.EngineMountedSinks + 1);
    const auto Slot = std::max_element(Layout.FreeBySection.begin(), Layout.FreeBySection.end());
    if (*Slot < (Fit.UsesDoubleSinks() ? 2 : 1)) return false;
    ++Layout.ExternalSinks[static_cast<size_t>(Slot - Layout.FreeBySection.begin())];
    return Fit.SetSinkLayout(Layout.ExternalSinks, Layout.EngineMountedSinks);
}

inline void ResetCooling(Armory::FLoadout& Fit)
{
    if (Fit.HasChassisUpgrades()) Fit.SetSinkCount(10);
    else
    {
        Fit.SetSinkLayout({}, 0);
        while (Fit.GetSinkCount() < 10 && AddCoolingSink(Fit)) {}
    }
}

// Armor is shared by live play and training. Protect the cockpit and every torso,
// then weapon-bearing limbs. Only limbs may donate armor to fit the published kit.
inline void Optimize2017CompArmorAndSinks(Armory::FLoadout& Fit, int ShieldSide = 0, int RequestedSinks = -1)
{
    using namespace Armory;
    ResetCooling(Fit);
    for (const ERegion R : MechChassis::AllRegions)
    {
        const int Rear = MechChassis::HasSeparateRearArmor(R) ? 1 : 0;
        Fit.SetArmor(R, Fit.ArmorCap(R) - Rear, Rear);
    }

    auto Best = Fit;
    int BestArmor = -1;
    int BestSinks = -1;
    auto Evaluate = [&](FLoadout Candidate)
    {
        while (Candidate.GetSinkCount() < RequestedSinks)
            if (!AddCoolingSink(Candidate)) return;
        if (!Candidate.CriticalFit().bFits) return;
        const double PointsPerTon = Candidate.HasChassisUpgrades() ? Candidate.ArmorUpgrade().PointsPerTon : Candidate.Chassis().ArmorPerTon;
        int PointsToTrim = static_cast<int>(std::ceil((Candidate.TotalTons() - Candidate.Chassis().MaxTons - 1.e-8) * PointsPerTon));
        const ERegion Limbs[] = {ERegion::LeftArm, ERegion::RightArm, ERegion::LeftLeg, ERegion::RightLeg};
        std::array<bool, MechChassis::RegionCount> Armed{};
        for (int Mount = 0; Mount < SocketCount; ++Mount)
            if (Candidate.WeaponAt(Mount)) Armed[MechChassis::ToIndex(Candidate.RegionForMount(Mount))] = true;
        for (int Priority = 0; Priority < 2; ++Priority)
        {
            bool Changed = true;
            while (Changed && PointsToTrim > 0)
            {
                Changed = false;
                for (auto R : Limbs)
                {
                    const bool CanStripArm = (R == ERegion::RightArm && ShieldSide <= 0) || (R == ERegion::LeftArm && ShieldSide >= 0);
                    const bool EmptyArm = CanStripArm && !Armed[MechChassis::ToIndex(R)];
                    if (EmptyArm != (Priority == 0)) continue;
                    const int Armor = Candidate.Armor(R);
                    const int Min = EmptyArm ? 1 : (Candidate.ArmorCap(R) * 3 + 3) / 4;
                    if (Armor <= Min) continue;
                    Candidate.SetArmor(R, Armor - 1, 0);
                    Changed = true;
                    if (--PointsToTrim == 0) break;
                }
            }
        }
        if (!Candidate.IsDeployable()) return;
        int Armor = 0;
        for (auto R : Limbs) Armor += Candidate.Armor(R);
        while (RequestedSinks < 0 && Candidate.Chassis().MaxTons - Candidate.TotalTons() >= 1. - 1.e-8)
        {
            auto Cooler = Candidate;
            if (!AddCoolingSink(Cooler) || !Cooler.IsDeployable()) break;
            Candidate = Cooler;
        }
        if (Armor > BestArmor || (Armor == BestArmor && Candidate.GetSinkCount() > BestSinks))
        {
            Best = Candidate;
            BestArmor = Armor;
            BestSinks = Candidate.GetSinkCount();
        }
    };
    if (Fit.HasChassisUpgrades())
    {
        for (bool Endo : {true, false})
            for (auto Material : {EArmorMaterial::Standard, EArmorMaterial::LightFerro, EArmorMaterial::Ferro})
            {
                auto Trial = Fit;
                Trial.SetEndo(Endo);
                if (Trial.SetArmorMaterial(Material)) Evaluate(Trial);
            }
    }
    else Evaluate(Fit);
    Fit = Best;
}

inline void RecipeError(const Armory::FLoadout& Fit, const char* Detail)
{
    throw std::logic_error(std::string("Canyon recipe ") + Fit.Chassis().Id + ": " + Detail);
}

inline Armory::FLoadout MakeMetaBuild(
    const Armory::FLoadout& DonorStock,
    int TargetEngineRating,
    int DesiredJets,
    std::initializer_list<const Armory::FWeaponDefinition*> RequestedWeapons,
    std::initializer_list<std::pair<Armory::EAmmo, int>> AmmoBins = {},
    int ShieldSide = 0,
    int RequestedSinks = -1,
    std::initializer_list<int> RequiredMounts = {})
{
    using namespace Armory;
    FLoadout Fit(DonorStock.Chassis());
    Fit.StripEquipment();
    ClearExplicitAmmo(Fit);

    if (Fit.HasChassisUpgrades())
    {
        Fit.SetDoubleSinks(true);
        Fit.SetEndo(false);
        Fit.SetArmorMaterial(EArmorMaterial::Standard);
        const auto Type = Fit.Chassis().Technology == EFaction::Clan ? EEngineType::ClanXL : EEngineType::XLR;
        if (!Fit.SetEngine({Type, TargetEngineRating}))
            RecipeError(Fit, "unsupported engine rating");
    }

    if (Fit.GetEngine().Rating != TargetEngineRating) RecipeError(Fit, "fixed engine rating");
    ResetCooling(Fit);
    if (DesiredJets >= 0) Fit.SetJumpJetLayout({});

    // Order mounts: high/protected torsos first (respecting ShieldSide), then arms, and 1-slot Cockpit last for heavy guns.
    auto RegionPriority = [&](ERegion R) -> int
    {
        if (R == ERegion::Cockpit) return 5;
        if (ShieldSide < 0) // Shield left -> pack weapons into RightTorso / Hull / RightArm first!
        {
            switch (R)
            {
                case ERegion::RightTorso: return 0;
                case ERegion::Hull: return 1;
                case ERegion::RightArm: return 2;
                case ERegion::LeftTorso: return 3;
                case ERegion::LeftArm: return 4;
                default: return 6;
            }
        }
        if (ShieldSide > 0) // Shield right -> pack weapons into LeftTorso / Hull / LeftArm first!
        {
            switch (R)
            {
                case ERegion::LeftTorso: return 0;
                case ERegion::Hull: return 1;
                case ERegion::LeftArm: return 2;
                case ERegion::RightTorso: return 3;
                case ERegion::RightArm: return 4;
                default: return 6;
            }
        }
        switch (R)
        {
            case ERegion::RightTorso: return 0;
            case ERegion::LeftTorso: return 1;
            case ERegion::Hull: return 2;
            case ERegion::RightArm: return 3;
            case ERegion::LeftArm: return 4;
            default: return 6;
        }
    };

    std::array<int, SocketCount> OrderedMounts{};
    int NumMounts = 0;
    for (int M = 0; M < SocketCount; ++M)
    {
        if (Fit.MountKind(M) != ESocketKind::None && Fit.MountKind(M) != ESocketKind::AMS)
            OrderedMounts[NumMounts++] = M;
    }
    std::stable_sort(OrderedMounts.begin(), OrderedMounts.begin() + NumMounts, [&](int A, int B)
    {
        return RegionPriority(Fit.RegionForMount(A)) < RegionPriority(Fit.RegionForMount(B));
    });

    // A recovered station layout takes precedence over the general mounting order.
    if (RequiredMounts.size() && RequiredMounts.size() != RequestedWeapons.size()) RecipeError(Fit, "station count");
    struct FRequestedGun { const FWeaponDefinition* Weapon; int Mount; };
    std::vector<FRequestedGun> OrderedWeapons;
    for (const auto* Weapon : RequestedWeapons)
    {
        int Mount = -1;
        if (RequiredMounts.size())
        {
            Mount = RequiredMounts.begin()[OrderedWeapons.size()];
            if (Mount < 0 || Mount >= SocketCount) RecipeError(Fit, "station index");
        }
        OrderedWeapons.push_back({Weapon, Mount});
    }
    std::stable_sort(OrderedWeapons.begin(), OrderedWeapons.end(), [](const auto& A, const auto& B)
    {
        return A.Weapon->Slots > B.Weapon->Slots;
    });
    for (const auto& Gun : OrderedWeapons)
    {
        const auto* W = Gun.Weapon;
        bool Mounted = false;
        for (int I = 0; I < NumMounts && !Mounted; ++I)
        {
            const int M = OrderedMounts[I];
            if (Gun.Mount >= 0 && M != Gun.Mount) continue;
            if (Fit.WeaponAt(M) || !Accepts(Fit.MountKind(M), W->Mount)) continue;
            auto Trial = Fit;
            if (Trial.SetWeapon(M, W->Id) && Trial.CriticalFit().bFits)
            {
                Fit = Trial;
                Mounted = true;
            }
        }
        if (!Mounted) RecipeError(Fit, W->Id);
    }
    for (const auto& [Kind, Bins] : AmmoBins)
        if (AddAmmoTons(Fit, Kind, Bins) != Bins) RecipeError(Fit, "ammunition bins");
    SetJumpJetsSmart(Fit, DesiredJets);
    if (DesiredJets >= 0 && Fit.JumpJetCount() != DesiredJets) RecipeError(Fit, "jump jets");
    Optimize2017CompArmorAndSinks(Fit, ShieldSide, RequestedSinks);
    if (RequestedSinks >= 0 && RequestedSinks != Fit.GetSinkCount()) RecipeError(Fit, "heat sinks");
    return Fit;
}
} // namespace Detail

// Ranged backups count, including weapons firing in falloff. TAG and NARC alone cannot deal damage.
inline bool CanDamageAtCanyonRange(const Armory::FLoadout& Fit)
{
    constexpr double ScreeningRangeMeters = 400.;
    for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        const auto* Weapon = Fit.WeaponAt(Mount);
        if (Weapon && !Weapon->IsTAG() && !Weapon->IsNARC() && Weapon->Damage > 0. &&
            Weapon->Range.At(ScreeningRangeMeters) > 0.) return true;
    }
    return false;
}

// Registered recipes must be independently deployable in the simulator and the game.
inline std::vector<FCuratedBuild> BuildCurated2017Roster()
{
    using namespace Armory;
    std::vector<FCuratedBuild> Roster;
    int NextRecipeId = 0;

    auto Register = [&](const char* Name, const char* Archetype, const char* Era,
                        ETacticalRole Role, const FLoadout& Fit,
                        bool bHighMounts = false, int ShieldSide = 0, EPositionStyle PositionStyle = EPositionStyle::Line)
    {
        if (!IsWhitelisted2017Chassis(Fit.Chassis()) || !Fit.IsDeployable() || Fit.WeaponCount() == 0)
            Detail::RecipeError(Fit, Name);
        TimberWolf::FArsenal Arsenal;
        if (!Arsenal.SetLoadout(Fit)) Detail::RecipeError(Fit, Name);
        for (int Mount = 0; Mount < SocketCount; ++Mount)
        {
            if (!Fit.WeaponAt(Mount)) continue;
            const auto Weapon = Arsenal.MountedWeapon(Mount);
            if (!Weapon || Arsenal.Ammo(*Weapon) == 0) Detail::RecipeError(Fit, Fit.WeaponAt(Mount)->Id);
        }
        // Keep historical IDs when a recipe is benched. New recipes append to CanyonMetaRecipes.inl.
        const int RecipeId = NextRecipeId++;
        if (!CanDamageAtCanyonRange(Fit)) return;
        Roster.push_back(FCuratedBuild{
            Name,
            Archetype,
            Era,
            WeightClassForTons(Fit.Chassis().MaxTons),
            Role,
            Fit,
            BuildTacticalGroups(Fit),
            bHighMounts,
            ShieldSide,
            PositionStyle,
            RecipeId
        });
    };

#include "CanyonMetaRecipes.inl"
    return Roster;
}

inline const std::vector<FCuratedBuild>& GetCurated2017Roster()
{
    static const std::vector<FCuratedBuild> CachedRoster = BuildCurated2017Roster();
    return CachedRoster;
}

// Analytical + combat fitness score used to filter/seed evolutionary MechLab search:
// rewards tonnage utilization, front-loaded armor, DHS cooling ratio, range coherence,
// and sustained/alpha output across beams, cannons, pellets, and missile racks.
struct FBuildMetrics
{
    double TonnageFraction = 0.;
    double AlphaDamage = 0.;
    double SustainedDps = 0.;
    double HeatNeutralRatio = 0.;
    double RangeCoherence = 0.;
    double FrontArmorShare = 0.;
    double CompositeScore = 0.;
    bool bDeployable = false;
};

inline FBuildMetrics Evaluate2017Build(const Armory::FLoadout& Fit)
{
    FBuildMetrics M;
    M.bDeployable = Fit.IsDeployable() && IsWhitelisted2017Chassis(Fit.Chassis());
    if (!M.bDeployable) return M;

    M.TonnageFraction = Fit.TotalTons() / std::max(1, Fit.Chassis().MaxTons);

    double TotalFront = 0., TotalRear = 0.;
    for (const ERegion R : MechChassis::AllRegions)
    {
        TotalFront += Fit.Armor(R, false);
        TotalRear += Fit.Armor(R, true);
    }
    M.FrontArmorShare = TotalFront / std::max(1., TotalFront + TotalRear);

    MechChassis::FChassisDamageModel Fresh(Fit.FittedProtection());
    const auto Sinks = TimberWolf::HeatSinksFor(Fresh);

    double RawHeatPerSec = 0.;
    double WeightedRange = 0., WeightSum = 0.;
    for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        const int WIdx = Fit.WeaponIndex(Mount);
        if (WIdx < 0) continue;
        const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(WIdx)];
        const auto& Def = TimberWolf::WeaponDefinition(Spec.Type);
        const double ShotDmg = WeaponShotDamage(Spec, Def);
        const double Cycle = std::max(0.1, Spec.Burn + Spec.Cooldown);
        M.AlphaDamage += ShotDmg;
        M.SustainedDps += ShotDmg / Cycle;
        RawHeatPerSec += Spec.InstalledHeat() / Cycle;
        WeightedRange += ShotDmg * Spec.OptimalMeters;
        WeightSum += ShotDmg;
    }
    M.HeatNeutralRatio = RawHeatPerSec > 0. ? std::min(1.5, Sinks.CoolingPerSecond / RawHeatPerSec) : 1.0;

    if (WeightSum > 0.)
    {
        const double MeanRange = WeightedRange / WeightSum;
        double Variance = 0.;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const int WIdx = Fit.WeaponIndex(Mount);
            if (WIdx < 0) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(WIdx)];
            const auto& Def = TimberWolf::WeaponDefinition(Spec.Type);
            const double ShotDmg = WeaponShotDamage(Spec, Def);
            const double Diff = Spec.OptimalMeters - MeanRange;
            Variance += ShotDmg * (Diff * Diff);
        }
        const double StdRange = std::sqrt(Variance / WeightSum);
        M.RangeCoherence = std::clamp(1.0 - StdRange / 450.0, 0.0, 1.0);
    }

    M.CompositeScore =
        30.0 * std::min(1.0, M.TonnageFraction) +
        0.55 * M.AlphaDamage +
        2.40 * M.SustainedDps * std::min(1.0, 0.45 + 0.65 * M.HeatNeutralRatio) +
        14.0 * M.RangeCoherence +
        10.0 * std::clamp((M.FrontArmorShare - 0.75) / 0.18, 0.0, 1.0);
    return M;
}

// Legal 2017 MechLab evolutionary mutator: swaps compatible weapons, adjusts heat sinks
// or engine rating by +/-5..15, and re-optimizes competitive armor + ammo while enforcing IsDeployable().
template<typename TRng>
inline Armory::FLoadout Mutate2017Build(const Armory::FLoadout& Base, TRng& Rng)
{
    Armory::FLoadout Candidate = Base;
    if (Candidate.HasChassisUpgrades())
    {
        Candidate.SetDoubleSinks(true);
        Candidate.SetEndo(true);
    }

    const int Op = static_cast<int>(Rng.Next() % 3);
    if (Op == 0 && Candidate.HasChassisUpgrades())
    {
        const auto Cur = Candidate.GetEngine();
        const int Delta = (static_cast<int>(Rng.Next() % 7) - 3) * 5;
        Candidate.SetEngine({Cur.Type, Cur.Rating + Delta});
    }
    else
    {
        std::array<int, Armory::SocketCount> Active{};
        int Count = 0;
        for (int M = 0; M < Armory::SocketCount; ++M)
            if (Candidate.WeaponAt(M) != nullptr && Candidate.MountKind(M) != Armory::ESocketKind::AMS)
                Active[Count++] = M;
        if (Count > 0)
        {
            const int TargetMount = Active[Rng.Next() % static_cast<std::size_t>(Count)];
            const auto Kind = Candidate.MountKind(TargetMount);
            std::array<const Armory::FWeaponDefinition*, Armory::LiveWeapons.size()> Choices{};
            int NumChoices = 0;
            for (const auto* W : Armory::LiveWeapons)
                if (Candidate.Offers(*W) && Armory::Accepts(Kind, W->Mount))
                    Choices[NumChoices++] = W;
            if (NumChoices > 0)
            {
                const auto* Pick = Choices[Rng.Next() % static_cast<std::size_t>(NumChoices)];
                Candidate.SetWeapon(TargetMount, Pick->Id);
            }
        }
    }

    for (const auto Kind : Armory::AmmoTypes)
    {
        if (!Candidate.OffersAmmo(Kind)) continue;
        int CurrentBins = 0;
        for (const ERegion R : MechChassis::AllRegions) CurrentBins += Candidate.AmmoBins(R, Kind);
        if (Candidate.HasAmmoConsumer(Kind) && CurrentBins < 2)
            Detail::AddAmmoTons(Candidate, Kind, 2);
        else if (!Candidate.HasAmmoConsumer(Kind) && CurrentBins > 0)
            Candidate.SetAmmoLayout(Kind, Armory::FAmmoBins{});
    }

    Detail::Optimize2017CompArmorAndSinks(Candidate);
    return Candidate.IsDeployable() && CanDamageAtCanyonRange(Candidate) ? Candidate : Base;
}
} // namespace CanyonAI2017
