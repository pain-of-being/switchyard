// Chassis fitting profiles, physical weapon stations and per-bay loadouts.
#pragma once

#include "MechEngines.h"
#include "StalkerStockStats.h"
#include "CenturionStockStats.h"
#include "CatapultStockStats.h"
#include "TrebuchetStockStats.h"
#include "LocustStockStats.h"
#include "PiranhaStockStats.h"
#include "SunderStockStats.h"
#include "WeaponDefinitions.h"

#include <algorithm>
#include <iterator>
#include <optional>

namespace Armory
{
using MechChassis::ERegion;

using FRegionSlots = std::array<int, MechChassis::RegionCount>;
inline constexpr FRegionSlots SectionCapacity{2, 1, 10, 10, 2, 2, 12, 12};
struct FCriticalFit
{
    FRegionSlots ExternalSinks{};
    int EngineMountedSinks = 0;
    FRegionSlots FreeBySection{};
    int FreeSlots = 0;
    bool bFits = true;
};

// Mount IDs are local to a chassis. 0..16 retain the original seven chassis' saved identity.
inline constexpr int LegacySocketCount = 17;
inline constexpr int SocketCount = 32;
inline constexpr int MaxSectionSockets = 5;
inline constexpr std::array<ERegion, 5> FittingSections = {
    ERegion::LeftArm, ERegion::RightArm, ERegion::LeftTorso, ERegion::RightTorso, ERegion::Hull
};
inline constexpr std::array<std::array<int, MaxSectionSockets>, FittingSections.size()> SectionSockets = {{
    {{0, 2, 14, -1, -1}}, {{1, 3, 15, -1, -1}}, {{4, 7, 9, 10, -1}},
    {{6, 8, 11, 12, 13}}, {{5, 16, -1, -1, -1}}
}};

constexpr int SectionIndex(ERegion Region)
{
    for (int I = 0; I < static_cast<int>(FittingSections.size()); ++I)
        if (FittingSections[I] == Region) return I;
    return -1;
}

// Physical positions are stable across fits, including inactive positions.
constexpr int MountIndex(ERegion Region, int Local)
{
    const int Section = SectionIndex(Region);
    return Section >= 0 && Local >= 0 && Local < MaxSectionSockets ? SectionSockets[Section][Local] : -1;
}

constexpr int MountCount(ERegion Region)
{
    const int Section = SectionIndex(Region);
    if (Section < 0) return 0;
    int Count = 0;
    for (int Mount : SectionSockets[Section]) if (Mount >= 0) ++Count;
    return Count;
}

// Local indices are stable even when a pod or a fitted weapon leaves a station empty.
struct FMountLayout
{
    std::array<std::array<std::int8_t, SocketCount>, MechChassis::RegionCount> BySection{};
    std::array<std::uint8_t, MechChassis::RegionCount> Counts{};
    std::array<ERegion, SocketCount> Regions{};
    std::array<std::int8_t, SocketCount> Locals{};

    constexpr FMountLayout()
    {
        for (auto& Local : Locals) Local = -1;
        for (auto& Section : BySection) for (auto& Mount : Section) Mount = -1;
    }
    constexpr bool Add(int Mount, ERegion Region, int Local)
    {
        const auto R = MechChassis::ToIndex(Region);
        if (Mount < 0 || Mount >= SocketCount || R >= Counts.size() || Local < 0 || Local >= SocketCount ||
            Locals[Mount] >= 0 || BySection[R][Local] >= 0) return false;
        Regions[Mount] = Region;
        Locals[Mount] = static_cast<std::int8_t>(Local);
        BySection[R][Local] = static_cast<std::int8_t>(Mount);
        Counts[R] = std::max(Counts[R], static_cast<std::uint8_t>(Local + 1));
        return true;
    }
};

inline constexpr FMountLayout LegacyMountLayout = []
{
    FMountLayout Layout;
    for (const auto Region : FittingSections)
        for (int Local = 0; Local < MountCount(Region); ++Local)
            Layout.Add(MountIndex(Region, Local), Region, Local);
    return Layout;
}();

enum class ESocketKind { None, Energy, Ballistic, Missile, AMS };
enum class EPreset { None, E, B, M, EE, EM, BM, MM, AM, EEE, BMM, EBMM, BMMM, EBBM, EBMMM, Invalid };

inline constexpr std::array<const char*, static_cast<std::size_t>(EPreset::Invalid)> PresetIds = {{
    "NONE", "E", "B", "M", "EE", "EM", "BM", "MM", "AM", "EEE", "BMM", "EBMM", "BMMM", "EBBM", "EBMMM"
}};

constexpr const char* PresetId(EPreset Preset)
{
    const auto I = static_cast<std::size_t>(Preset);
    return I < PresetIds.size() ? PresetIds[I] : "";
}

constexpr std::optional<EPreset> PresetFromId(const char* Id)
{
    if (Id)
        for (std::size_t I = 0; I < PresetIds.size(); ++I)
            if (SameId(Id, PresetIds[I])) return static_cast<EPreset>(I);
    return std::nullopt;
}

constexpr bool Accepts(ESocketKind Kind, EMount Weapon)
{
    return (Kind == ESocketKind::Energy && Weapon == EMount::Energy) ||
        (Kind == ESocketKind::Ballistic && Weapon == EMount::Ballistic) ||
        (Kind == ESocketKind::Missile && Weapon == EMount::Missile);
}

struct FPodLayout
{
    ERegion Section;
    EPreset Preset;
    const char* Sockets; // In local physical order. '-' leaves an existing station unused.
    const char* Sources;

    constexpr ESocketKind Kind(int Local) const
    {
        if (Local < 0) return ESocketKind::None;
        for (int I = 0; Sockets[I]; ++I)
        {
            if (I != Local) continue;
            switch (Sockets[I])
            {
                case 'E': return ESocketKind::Energy;
                case 'B': return ESocketKind::Ballistic;
                case 'M': return ESocketKind::Missile;
                case 'A': return ESocketKind::AMS;
                default: return ESocketKind::None;
            }
        }
        return ESocketKind::None;
    }
};

// MWO client 1.4.343.0, timberwolf-omnipods.xml and timberwolf-hardpoints.xml. Each hardpoint
// ID contributes one station per WeaponSlot in its definition. MwoLab export 386cf0e matches all 80 sections.
// Equivalent donors share one choice. A torso's original shoulder bank takes a missile whenever possible.
inline constexpr std::array<FPodLayout, 26> PodLayouts = {{
    {ERegion::LeftArm, EPreset::EE, "EE", "TBR-Prime, TBR-C, TBR-BH"},
    {ERegion::LeftArm, EPreset::E, "E", "TBR-S, TBR-D, TBR-A, TBR-BH2, TBR-N, TBR-M"},
    {ERegion::LeftArm, EPreset::B, "B", "TBR-WAR"},
    {ERegion::RightArm, EPreset::EE, "EE", "TBR-Prime, TBR-S, TBR-WAR, TBR-BH, TBR-BH2"},
    {ERegion::RightArm, EPreset::B, "B", "TBR-C, TBR-M"},
    {ERegion::RightArm, EPreset::E, "E", "TBR-D, TBR-A, TBR-N"},
    {ERegion::LeftTorso, EPreset::EM, "EM", "TBR-Prime, TBR-WAR"},
    {ERegion::LeftTorso, EPreset::AM, "AM", "TBR-C"},
    {ERegion::LeftTorso, EPreset::BMM, "BMM", "TBR-S"},
    {ERegion::LeftTorso, EPreset::MM, "MM", "TBR-D"},
    {ERegion::LeftTorso, EPreset::EEE, "EEE", "TBR-A, TBR-M"},
    {ERegion::LeftTorso, EPreset::E, "E", "TBR-BH"},
    {ERegion::LeftTorso, EPreset::BMMM, "BMMM", "TBR-BH2"},
    {ERegion::LeftTorso, EPreset::EBBM, "EMBB", "TBR-N"},
    {ERegion::RightTorso, EPreset::BM, "BM", "TBR-Prime"},
    {ERegion::RightTorso, EPreset::M, "-M", "TBR-C, TBR-A"},
    {ERegion::RightTorso, EPreset::EBMM, "BMEM", "TBR-S"},
    {ERegion::RightTorso, EPreset::MM, "MM", "TBR-D"},
    {ERegion::RightTorso, EPreset::EM, "EM", "TBR-WAR"},
    {ERegion::RightTorso, EPreset::E, "E", "TBR-BH"},
    {ERegion::RightTorso, EPreset::EBMMM, "BMEMM", "TBR-BH2"},
    {ERegion::RightTorso, EPreset::EBBM, "BMBE", "TBR-N"},
    {ERegion::RightTorso, EPreset::EEE, "EEE", "TBR-M"},
    {ERegion::Hull, EPreset::B, "B", "TBR-Prime"},
    {ERegion::Hull, EPreset::E, "E", "TBR-C, TBR-D, TBR-A, TBR-BH"},
    {ERegion::Hull, EPreset::None, "", "TBR-S, TBR-WAR, TBR-BH2, TBR-N, TBR-M"},
}};

inline constexpr FPodLayout MissingLayout{ERegion::Hull, EPreset::Invalid, "", ""};

constexpr const FPodLayout& LayoutFor(ERegion Section, EPreset Preset)
{
    for (const auto& Pod : PodLayouts)
        if (Pod.Section == Section && Pod.Preset == Preset) return Pod;
    return MissingLayout;
}

constexpr const char* PresetSources(ERegion Section, EPreset Preset)
{
    return LayoutFor(Section, Preset).Sources;
}

constexpr int PresetCount(ERegion Region)
{
    int Count = 0;
    for (const auto& Pod : PodLayouts) if (Pod.Section == Region) ++Count;
    return Count;
}

constexpr EPreset PresetAt(ERegion Region, int Index)
{
    for (const auto& Pod : PodLayouts)
        if (Pod.Section == Region && Index-- == 0) return Pod.Preset;
    return EPreset::Invalid;
}

// Only definitions with implemented manual firing paths are selectable. Saves carry catalogue IDs.
inline constexpr std::array<const FWeaponDefinition*, 5> FittableWeapons = {{
    Find(ERLargeLaser.Id), Find(ERMediumLaser.Id), Find(MediumPulseLaser.Id), Find(MachineGun.Id), Find(LRM20.Id)
}};

// Stable firing indices shared by the range. The warehouse exposes only playable weapons of the chassis technology.
inline constexpr std::array<const FWeaponDefinition*, 92> LiveWeapons = {{
    FittableWeapons[0], FittableWeapons[1], FittableWeapons[2], FittableWeapons[3], FittableWeapons[4],
    Find(PPC.Id), Find(ISGaussRifle.Id), Find(ISSRM6.Id), Find(ISMediumPulseLaser.Id), Find(LargePulseIS.Id), Find(LargePulseClan.Id), Find(GaussRifle.Id),
    Find(AutoCannon5.Id), Find(ISMediumLaser.Id), Find(ISLargeLaser.Id), Find(ISLRM10.Id), Find(AutoCannon10.Id), Find(ISLRM15.Id), Find(ISSmallLaser.Id),
    Find(ERSmallLaser.Id), Find(AutoCannon20.Id), Find(ISSRM4.Id), Find(ISMachineGun.Id), Find(ISERMediumLaser.Id), Find(ISERLargeLaser.Id), Find(ISERPPC.Id), Find(ISLB10X.Id), Find(ISUltraAC5.Id),
    Find(ISSmallPulse.Id),
    Find(ISERSmallLaser.Id),
    Find(ClanSmallPulse.Id),
    Find(ClanERMicro.Id),
    Find(ClanHeavySmall.Id),
    Find(HeavyMediumLaser.Id),
    Find(ClanHeavyLarge.Id),
    Find(ISLRM20.Id),
    Find(ISLRM5.Id),
    Find(ISSRM2.Id),
    Find(ClanLRM5.Id),
    Find(ClanLRM10.Id),
    Find(ClanLRM15.Id),
    Find(ClanSRM2.Id),
    Find(ClanSRM4.Id),
    Find(ClanSRM6.Id),
    Find(ERPPC.Id), Find(LightPPC.Id), Find(HeavyPPC.Id), Find(SnubPPC.Id), Find(AutoCannon2.Id),
    Find(StreakSRM2.Id), Find(StreakSRM4.Id), Find(StreakSRM6.Id), Find(ClanStreakSRM2.Id), Find(ClanStreakSRM4.Id), Find(ClanStreakSRM6.Id),
    Find(ISUltraAC2.Id), Find(ISUltraAC10.Id), Find(ISUltraAC20.Id), Find(ClanUltraAC2.Id), Find(ClanUltraAC5.Id), Find(UltraAutoCannon10.Id), Find(ClanUltraAC20.Id),
    Find(NarcBeacon.Id), Find(TAG.Id), Find(SRM4Artemis.Id), Find(SRM6Artemis.Id),
    Find(LRM5Artemis.Id), Find(LRM10Artemis.Id), Find(LRM15Artemis.Id), Find(LRM20Artemis.Id),
    Find(LBXAutoCannon2.Id), Find(RotaryAutoCannon2.Id), Find(RotaryAutoCannon5.Id), Find(HeavyMachineGun.Id),
    Find(MRM40.Id), Find(ClanLBXAutoCannon2.Id), Find(ClanLBXAutoCannon5.Id), Find(ClanLBXAutoCannon10.Id),
    Find(ClanLBXAutoCannon20.Id), Find(ClanLRM5Artemis.Id), Find(ClanLRM10Artemis.Id), Find(ClanLRM15Artemis.Id),
    Find(ClanLRM20Artemis.Id), Find(ClanSRM4Artemis.Id), Find(ClanSRM6Artemis.Id), Find(ClanNarcBeacon.Id),
    Find(ClanTAG.Id), Find(ClanLightMachineGun.Id), Find(ClanHeavyMachineGun.Id), Find(ClanATM6.Id),
    Find(ClanATM9.Id), Find(ClanATM12.Id)
}};

enum class EAmmo : std::uint8_t { MachineGun, LRM, AMS, Gauss, SRM, ClanGauss, AC5, AC10, AC20, MachineGunHalf, LB10X, UltraAC5, AC2, StreakSRM, ClanStreakSRM, UltraAC2, UltraAC10, UltraAC20, ClanUltraAC2, ClanUltraAC5, ClanUltraAC10, ClanUltraAC20, ClanUltraAC10Half, ClanUltraAC5Half,
    NARC, NARCHalf, SRMArtemis, SRMArtemisHalf, LRMArtemis, LRMArtemisHalf, LB2X,
    LB2XHalf, RotaryAC2, RotaryAC2Half, RotaryAC5, RotaryAC5Half, HeavyMachineGun, HeavyMachineGunHalf,
    MRM, MRMHalf, ClanLB2X, ClanLB2XHalf, ClanLB5X, ClanLB5XHalf, ClanLB10X,
    ClanLB10XHalf, ClanLB20X, ClanLB20XHalf, ClanLRMArtemis, ClanLRMArtemisHalf, ClanSRMArtemis, ClanSRMArtemisHalf,
    ClanNARC, ClanNARCHalf, ClanLightMachineGun, ClanLightMachineGunHalf, ClanHeavyMachineGun, ClanHeavyMachineGunHalf, ClanATM,
    ClanATMHalf };
inline constexpr std::array<EAmmo, 60> AmmoTypes = {EAmmo::MachineGun, EAmmo::LRM, EAmmo::AMS, EAmmo::Gauss, EAmmo::SRM, EAmmo::ClanGauss, EAmmo::AC5,
    EAmmo::AC10, EAmmo::AC20, EAmmo::MachineGunHalf, EAmmo::LB10X, EAmmo::UltraAC5, EAmmo::AC2, EAmmo::StreakSRM, EAmmo::ClanStreakSRM,
    EAmmo::UltraAC2, EAmmo::UltraAC10, EAmmo::UltraAC20, EAmmo::ClanUltraAC2, EAmmo::ClanUltraAC5, EAmmo::ClanUltraAC10, EAmmo::ClanUltraAC20, EAmmo::ClanUltraAC10Half, EAmmo::ClanUltraAC5Half,
    EAmmo::NARC, EAmmo::NARCHalf, EAmmo::SRMArtemis, EAmmo::SRMArtemisHalf,
    EAmmo::LRMArtemis, EAmmo::LRMArtemisHalf, EAmmo::LB2X, EAmmo::LB2XHalf,
    EAmmo::RotaryAC2, EAmmo::RotaryAC2Half, EAmmo::RotaryAC5, EAmmo::RotaryAC5Half,
    EAmmo::HeavyMachineGun, EAmmo::HeavyMachineGunHalf, EAmmo::MRM, EAmmo::MRMHalf,
    EAmmo::ClanLB2X, EAmmo::ClanLB2XHalf, EAmmo::ClanLB5X, EAmmo::ClanLB5XHalf,
    EAmmo::ClanLB10X, EAmmo::ClanLB10XHalf, EAmmo::ClanLB20X, EAmmo::ClanLB20XHalf,
    EAmmo::ClanLRMArtemis, EAmmo::ClanLRMArtemisHalf, EAmmo::ClanSRMArtemis, EAmmo::ClanSRMArtemisHalf,
    EAmmo::ClanNARC, EAmmo::ClanNARCHalf, EAmmo::ClanLightMachineGun, EAmmo::ClanLightMachineGunHalf,
    EAmmo::ClanHeavyMachineGun, EAmmo::ClanHeavyMachineGunHalf, EAmmo::ClanATM, EAmmo::ClanATMHalf};
#include "OctoberStockAmmo.inl"
inline constexpr std::array<EAmmo, 7> AdditionalUltraFeeds = {
    EAmmo::UltraAC2, EAmmo::UltraAC10, EAmmo::UltraAC20, EAmmo::ClanUltraAC2, EAmmo::ClanUltraAC5, EAmmo::ClanUltraAC10, EAmmo::ClanUltraAC20};
inline constexpr int DefaultAmmoBinsPerSection = 4;
using FAmmoBins = std::array<std::uint8_t, MechChassis::RegionCount>;

constexpr bool CanFitAmmo(ERegion Region, EAmmo Kind)
{
    return MechChassis::ToIndex(Region) < MechChassis::RegionCount &&
        static_cast<std::size_t>(Kind) < AmmoTypes.size();
}

constexpr int RoundsPerBin(EAmmo Kind)
{
    if (const auto* Bin = OctoberBin(Kind)) return Bin->Rounds;
    switch (Kind)
    {
        default: break;
        case EAmmo::MachineGunHalf: return 1100;
        case EAmmo::ClanUltraAC10Half: return 33;
        case EAmmo::ClanUltraAC5Half: return 40;
        case EAmmo::MachineGun: return 2200;
        case EAmmo::LRM: return 240;
        case EAmmo::AMS: return 48;
        case EAmmo::Gauss: return 12;
        case EAmmo::ClanGauss: return 10; // October 2017 ClanGaussAmmo, full-ton module 2212.
        case EAmmo::AC5: return 30; // October 2017 AC5Ammo, full-ton module 2006.
        case EAmmo::LB10X: return 23;
        case EAmmo::UltraAC2: return 100;
        case EAmmo::UltraAC10: return 46;
        case EAmmo::UltraAC20: return 30;
        case EAmmo::ClanUltraAC2: return 100;
        case EAmmo::ClanUltraAC5: return 80;
        case EAmmo::ClanUltraAC10: return 69;
        case EAmmo::ClanUltraAC20: return 40;
        case EAmmo::UltraAC5: return 40;
        case EAmmo::AC2: return 100;
        case EAmmo::StreakSRM: return 120;
        case EAmmo::ClanStreakSRM: return 140;
        case EAmmo::AC20: return 10; // Full AC20Ammo module 2000, client 1.4.343.0.
        case EAmmo::AC10: return Client2017::Imported<1020>().RoundsPerTon; // October 2017 AC10Ammo, full-ton module 2007.
        case EAmmo::SRM: return 150;
    }
    return 0;
}

struct FPodChoices
{
    const FPodLayout* First = nullptr;
    std::size_t Count = 0;
    constexpr const FPodLayout* begin() const { return First; }
    constexpr const FPodLayout* end() const { return Count ? First + Count : First; }
};

struct FStockStation
{
    int Mount, ClientItem;
    ESocketKind Kind;
    int StockGroup; // Zero for a factory-empty station with an optional donor piece.
    std::array<int, 3> StandardBeams{}; // Original small, medium or large lasers using this same fitting.
    ERegion Region = ERegion::Hull;
    int Local = -1; // Pre-layout profiles retain the legacy ID mapping.
    constexpr bool UsesGun(int Item) const
    {
        if (Item == ClientItem) return true;
        for (int Beam : StandardBeams) if (Beam && Beam == Item) return true;
        return false;
    }
};
enum class EArmorMaterial : std::uint8_t { Standard, LightFerro, Ferro };
struct FArmorMaterial
{
    EArmorMaterial Type;
    const char* Name;
    double PointsPerTon;
    int Slots;
};
// October 2017 UpgradeTypes.xml, IDs 2810, 2812, and 2811.
inline constexpr FArmorMaterial InnerSphereArmor[] = {
    {EArmorMaterial::Standard, "Standard", 32., 0},
    {EArmorMaterial::LightFerro, "Light Ferro", 33.92, 7},
    {EArmorMaterial::Ferro, "Ferro-Fibrous", 35.84, 14}
};
inline constexpr FArmorMaterial ClanFerroArmor{EArmorMaterial::Ferro, "Clan Ferro-Fibrous", 38.4, 7};
inline constexpr int InnerSphereEndoSlots = 14;
inline constexpr int MaxInnerSphereSinks = 67; // 51 usable chassis slots plus 16 sinks in a rating 400 engine.

struct FFixedComponent { ERegion Section; const char* Name; int Slots = 0; int JumpJets = 0; };
constexpr FFixedComponent StockJets(ERegion Section, int Count) { return {Section, "Jump jet", Count, Count}; }
inline constexpr std::array<ERegion, 5> JetSections = {ERegion::Hull, ERegion::LeftTorso, ERegion::RightTorso, ERegion::LeftLeg, ERegion::RightLeg};
struct FAmmoFeed { EAmmo Kind; ERegion Section; int Bins; double UnitTons = 1.; int UnitRounds = 0; };

// Static catalog data. A fixed chassis declares physical kinds independently of their occupants.
// OmniMechs supply their own donor layouts. Both use the same fitting, validation, and save paths.
struct FFitProfile
{
    const char* Id;
    const char* StockLabel;
    EFaction Technology;
    FPodChoices Pods;
    std::array<EPreset, FittingSections.size()> FactoryPresets;
    std::array<ESocketKind, SocketCount> FixedStations;
    std::array<int, LiveWeapons.size()> WeaponGroups;
    const FAmmoFeed* Feeds;
    std::size_t FeedCount;
    const MechChassis::FChassisDefinition* Armor;
    const FFixedComponent* Equipment;
    std::size_t EquipmentCount;
    FEngine FactoryEngine;
    bool FixedEngine;
    int MinEngineRating, MaxEngineRating, MaxTons;
    double ArmorPerTon, FixedTons; // Structure plus installed external/engine-slot sinks and jump jets.
    const StockChassis::FStats* StockData = nullptr;
    const FStockStation* Stations = nullptr;
    std::size_t StationCount = 0;
    bool FactoryEndo = false;
    FMountLayout Mounts = LegacyMountLayout;
    bool ValidStations = true;
    EArmorMaterial FactoryArmorMaterial = EArmorMaterial::Standard;
    bool TrainingOnly = false;
    FAmmoBins DonorAmmoCapacity{};
    constexpr const FStockStation* Station(int Mount) const
    {
        for (std::size_t I = 0; I < StationCount; ++I) if (Stations[I].Mount == Mount) return Stations + I;
        return nullptr;
    }

};

constexpr FRegionSlots FactoryJetLayout(const FFitProfile& Profile)
{
    FRegionSlots Jets{};
    for (std::size_t I = 0; I < Profile.EquipmentCount; ++I)
    {
        const auto& Item = Profile.Equipment[I];
        Jets[MechChassis::ToIndex(Item.Section)] += Item.JumpJets;
    }
    return Jets;
}

constexpr int JetTotal(const FRegionSlots& Layout)
{
    int Count = 0;
    for (int Jets : Layout) Count += Jets;
    return Count;
}

constexpr int FactorySinkCount(const FFitProfile& Profile)
{
    int Count = Profile.FactoryEngine.IntegralSinks() + Profile.Armor->EngineMountedSinks;
    for (const int Sinks : Profile.Armor->ExternalSinks) Count += Sinks;
    return Count;
}

inline constexpr FAmmoFeed TimberWolfFeeds[] = {
    {EAmmo::MachineGun,ERegion::RightTorso,1}, {EAmmo::LRM,ERegion::RightTorso,1},
    {EAmmo::LRM,ERegion::LeftTorso,1}, {EAmmo::AMS,ERegion::LeftTorso,1}, {EAmmo::ClanGauss,ERegion::RightTorso,1}
};
inline constexpr FAmmoFeed VictorFeeds[] = {
    {EAmmo::Gauss,ERegion::RightTorso,2}, {EAmmo::SRM,ERegion::LeftTorso,2}, {EAmmo::AMS,ERegion::RightTorso,1},
    {EAmmo::AC5,ERegion::RightTorso,1}, {EAmmo::LRM,ERegion::LeftTorso,1}, {EAmmo::AC10,ERegion::RightTorso,1}
};
inline constexpr FFixedComponent TimberWolfEquipment[] = {
    StockJets(ERegion::LeftLeg, 1), StockJets(ERegion::RightLeg, 1),
    {ERegion::LeftArm,"Lower arm actuator"},
    {ERegion::RightArm,"Lower arm actuator"},
    {ERegion::Cockpit,"Cockpit"}
};
inline constexpr FFixedComponent VictorEquipment[] = {
    StockJets(ERegion::Hull, 2), StockJets(ERegion::LeftLeg, 1), StockJets(ERegion::RightLeg, 1), {ERegion::Cockpit,"Cockpit"}
};
inline constexpr auto VictorArmor = []
{
    // VTR-DS loadout and component definitions, in ERegion order.
    constexpr float Front[] = {70,18,52,52,68,68,48,48}, Rear[] = {30,0,0,0,0,0,20,20}, Internal[] = {50,15,26,26,34,34,34,34};
    auto Armor = MechChassis::DefaultChassis;
    for (std::size_t I = 0; I < Armor.Regions.size(); ++I)
    {
        Armor.Regions[I].MaxArmor = Front[I] + Rear[I];
        Armor.Regions[I].RearArmor = Rear[I];
        Armor.Regions[I].MaxStructure = Internal[I];
    }
    Armor.bClanSinkTechnology = false;
    Armor.EngineMountedSinks = 3;
    Armor.ExternalSinks = {};
    Armor.ExternalSinks[MechChassis::ToIndex(ERegion::LeftTorso)] = 1;
    return Armor;
}();

inline constexpr FFitProfile TimberWolfProfile{
    "TimberWolf", "TBR-PRIME", EFaction::Clan, {PodLayouts.data(), PodLayouts.size()},
    {EPreset::EE,EPreset::EE,EPreset::EM,EPreset::BM,EPreset::B}, {}, {1,2,3,4,5,0,0,0,0,0,1,4},
    TimberWolfFeeds, std::size(TimberWolfFeeds), &MechChassis::DefaultChassis, TimberWolfEquipment, std::size(TimberWolfEquipment),
    {EEngineType::ClanXL, 375}, true, 375, 375, 75, 38.4, 4. + 7.
};
inline constexpr FFitProfile VictorProfile{
    "VTR-DS", "VTR-DS", EFaction::InnerSphere, {}, {},
    {ESocketKind::Energy, ESocketKind::Ballistic, ESocketKind::None, ESocketKind::Ballistic, ESocketKind::Missile,
     ESocketKind::None, ESocketKind::Energy, ESocketKind::Missile, ESocketKind::Energy, ESocketKind::None,
     ESocketKind::None, ESocketKind::AMS}, {0,0,0,0,0,1,2,3,4,1,0,0,2,1,1,3},
    VictorFeeds, std::size(VictorFeeds), &VictorArmor, VictorEquipment, std::size(VictorEquipment),
    {EEngineType::XLR, 330}, false, 160, 400, 80, 32., 4. + 4. + 4., nullptr, nullptr, 0, true
};

constexpr auto PortArmor(const StockChassis::FStats& Data, EFaction Technology, bool Doubles, int Mounted, const FRegionSlots& External)
{
    auto Armor = MechChassis::DefaultChassis;
    Armor.bClanSinkTechnology = Technology == EFaction::Clan;
    Armor.EngineMountedSinks = Mounted;
    Armor.ExternalSinks = External;
    Armor.bSingleHeatSinks = !Doubles;
    for (std::size_t I = 0; I < Armor.Regions.size(); ++I)
    {
        Armor.Regions[I].MaxArmor = static_cast<float>(Data.Front[I] + Data.Rear[I]);
        Armor.Regions[I].RearArmor = static_cast<float>(Data.Rear[I]);
        Armor.Regions[I].MaxStructure = static_cast<float>(Data.Structure[I]);
    }
    return Armor;
}
constexpr auto PortArmor(const StockChassis::FStats& Data)
{
    return PortArmor(Data, EFaction::InnerSphere, false, 0, Data.SingleSinks);
}

// Numeric archive IDs bind the extracted geometry, each station's factory gun and its firing group.
template<typename TStations, typename TFeeds, std::size_t E>
constexpr FFitProfile MakeStockProfile(const StockChassis::FStats& Data, const TStations& Stations,
    const TFeeds& Feeds, const FFixedComponent (&Equipment)[E], const MechChassis::FChassisDefinition& Armor, double FixedTons,
    EFaction Technology = EFaction::InnerSphere, bool FixedEngine = false, bool Endo = false,
    double PointsPerTon = 32., EArmorMaterial Material = EArmorMaterial::Standard, bool TrainingOnly = false, FAmmoBins DonorAmmoCapacity = {})
{
    FFitProfile Fit{Data.Variant, Data.Variant, Technology, {}, {}, {},
        {0,0,0,0,0,4,0,3,1,4,0,0,0,1,4,5}, std::data(Feeds), std::size(Feeds), &Armor, Equipment, E,
        {Data.EngineType, Data.EngineRating}, FixedEngine, Data.MinEngine, Data.MaxEngine, Data.Tons, PointsPerTon, FixedTons,
        &Data, std::data(Stations), std::size(Stations), Endo};
    Fit.FactoryArmorMaterial = Material;
    Fit.TrainingOnly = TrainingOnly;
    Fit.DonorAmmoCapacity = DonorAmmoCapacity;
    const bool HasLayout = std::size(Stations) == 0 || Stations[0].Local >= 0;
    if (HasLayout) Fit.Mounts = FMountLayout{};
    for (const auto& Station : Stations)
    {
        if (Station.StockGroup && Station.Kind != ESocketKind::AMS)
        {
            bool Supported = false;
            for (const auto* W : LiveWeapons)
                if (W->ClientItemId == Station.ClientItem && Accepts(Station.Kind, W->Mount) &&
                    (W->Faction == Technology || W->Faction == EFaction::Any)) Supported = true;
            if (!Supported) Fit.ValidStations = false;
        }
        const int Mount = Station.Mount;
        if (Mount < 0 || Mount >= SocketCount || Fit.FixedStations[Mount] != ESocketKind::None ||
            Station.Kind == ESocketKind::None)
        {
            Fit.ValidStations = false;
            continue;
        }
        if (HasLayout ? !Fit.Mounts.Add(Mount, Station.Region, Station.Local) : (Station.Local >= 0 || Mount >= LegacySocketCount))
            Fit.ValidStations = false;
        Fit.FixedStations[Mount] = Station.Kind;
        for (std::size_t I = 0; I < LiveWeapons.size(); ++I)
            if (LiveWeapons[I]->ClientItemId == Station.ClientItem && Station.StockGroup && !Fit.WeaponGroups[I])
                Fit.WeaponGroups[I] = Station.StockGroup;
    }
    return Fit;
}
#include "StockPortFits.inl"
#include "PiranhaStockFit.inl"
#include "SunderStockFit.inl"


class FLoadout
{
public:
    constexpr FLoadout() : FLoadout(TimberWolfProfile) {}
    explicit constexpr FLoadout(const FFitProfile& Definition)
        : Profile(&Definition), Engine(Definition.FactoryEngine), bEndo(Definition.FactoryEndo),
          bDoubleSinks(!Definition.Armor->bSingleHeatSinks), SinkCount(FactorySinkCount(Definition)),
          ArmorMaterial(Definition.FactoryArmorMaterial), Jets(FactoryJetLayout(Definition)), SectionPresets(Definition.FactoryPresets)
    {
        for (const auto Region : MechChassis::AllRegions)
        {
            const auto I = MechChassis::ToIndex(Region);
            const auto& Stock = Definition.Armor->Regions[I];
            Plates[I] = {static_cast<int>(Stock.MaxFrontArmor()), static_cast<int>(Stock.MaxRearArmor())};
        }
    }
    constexpr int MountCount(ERegion Region) const
    {
        const auto R = MechChassis::ToIndex(Region);
        return R < MechChassis::RegionCount ? Profile->Mounts.Counts[R] : 0;
    }
    constexpr int MountIndex(ERegion Region, int Local) const
    {
        return Local >= 0 && Local < MountCount(Region) ? Profile->Mounts.BySection[MechChassis::ToIndex(Region)][Local] : -1;
    }
    constexpr ERegion RegionForMount(int Mount) const
    {
        return Mount >= 0 && Mount < SocketCount ? Profile->Mounts.Regions[Mount] : ERegion::Hull;
    }
    constexpr FEngine GetEngine() const { return Engine; }
    // Universal XLR saves used XL mass even on variable-engine Clan chassis.
    constexpr EEngineType LegacyXlrEngineType() const
    {
        return Profile->Technology == EFaction::Clan && !Profile->FixedEngine
            ? EEngineType::ClanXL : Profile->FactoryEngine.Type;
    }
    constexpr bool CanInstallEngine(FEngine Choice) const
    {
        if (!IsCatalogEngine(Choice) || Choice.Rating < Profile->MinEngineRating || Choice.Rating > Profile->MaxEngineRating) return false;
        if (Profile->FixedEngine) return Choice == Profile->FactoryEngine;
        return Profile->Technology == EFaction::Clan ? Choice.Type != EEngineType::XLR : Choice.Type == EEngineType::XLR;
    }
    constexpr bool SetEngine(FEngine Choice)
    {
        if (!CanInstallEngine(Choice)) return false;
        const int PreviousBay = bManualSinks ? BaySinkCount() : 0;
        Engine = Choice;
        if (bManualSinks) SinkCount = Engine.IntegralSinks() + JetTotal(ManualExternal) + std::min(PreviousBay, EngineSinkBays());
        return true;
    }
    constexpr bool HasChassisUpgrades() const { return !Profile->FixedEngine; }
    constexpr bool UsesEndo() const { return bEndo; }
    constexpr bool UsesDoubleSinks() const { return bDoubleSinks; }
    constexpr int GetSinkCount() const { return SinkCount; }
    constexpr EArmorMaterial GetArmorMaterial() const { return ArmorMaterial; }
    constexpr int EndoSlots() const { return Profile->Technology == EFaction::Clan ? 7 : InnerSphereEndoSlots; }
    constexpr const FArmorMaterial& ArmorUpgrade() const
    {
        if (Profile->Technology == EFaction::Clan && ArmorMaterial == EArmorMaterial::Ferro) return ClanFerroArmor;
        return InnerSphereArmor[static_cast<std::size_t>(ArmorMaterial)];
    }
    constexpr bool SetArmorMaterial(EArmorMaterial Material)
    {
        if (!HasChassisUpgrades() || static_cast<std::size_t>(Material) >= std::size(InnerSphereArmor) ||
            (Profile->Technology == EFaction::Clan && Material == EArmorMaterial::LightFerro)) return false;
        ArmorMaterial = Material;
        return true;
    }
    constexpr bool SetEndo(bool Enable)
    {
        if (!HasChassisUpgrades()) return false;
        bEndo = Enable;
        return true;
    }
    constexpr bool SetDoubleSinks(bool Enable)
    {
        if (!HasChassisUpgrades()) return false;
        bDoubleSinks = Enable;
        return true;
    }
    constexpr bool SetSinkCount(int Count)
    {
        if (!HasChassisUpgrades() || Count < 10 || Count > MaxInnerSphereSinks) return false;
        bManualSinks = false;
        SinkCount = Count;
        return true;
    }
    constexpr bool HasManualSinks() const { return bManualSinks; }
    constexpr int EngineSinkBays() const
    {
        return std::max(Engine.Rating / 25 - 10, Profile->FixedEngine ? Profile->Armor->EngineMountedSinks : 0);
    }
    constexpr bool SetSinkLayout(const FRegionSlots& External, int InEngine)
    {
        if (InEngine < 0 || InEngine > EngineSinkBays()) return false;
        int Count = InEngine + Engine.IntegralSinks();
        for (std::size_t I = 0; I < External.size(); ++I)
        {
            if (External[I] < 0 || External[I] > SectionCapacity[I]) return false;
            Count += External[I];
        }
        if (Count > MaxInnerSphereSinks) return false;
        ManualExternal = External;
        bManualSinks = true;
        SinkCount = Count;
        return true;
    }
    constexpr int ExternalSinkCount(ERegion Region) const
    {
        const auto I = MechChassis::ToIndex(Region);
        return bManualSinks ? ManualExternal[I] : CriticalFit().ExternalSinks[I];
    }
    constexpr int BaySinkCount() const
    {
        return bManualSinks ? SinkCount - Engine.IntegralSinks() - JetTotal(ManualExternal) : CriticalFit().EngineMountedSinks;
    }
    constexpr void KeepSinkLocations()
    {
        if (!bManualSinks)
        {
            const auto Layout = CriticalFit();
            if (JetTotal(Layout.ExternalSinks) + Engine.IntegralSinks() + Layout.EngineMountedSinks == SinkCount)
                SetSinkLayout(Layout.ExternalSinks, Layout.EngineMountedSinks);
        }
    }
    constexpr const FRegionSlots& JumpJetLayout() const { return Jets; }
    constexpr int JumpJetCount() const { return JetTotal(Jets); }
    constexpr int MaxJumpJets() const
    {
        // Some OmniPods carry jets even when the base MDF lists a zero chassis limit.
        const int Factory = JetTotal(FactoryJetLayout(*Profile));
        return Profile->StockData ? std::max(Profile->StockData->MaxJets, Factory) : Factory;
    }
    constexpr double JumpJetTons() const { return Profile->MaxTons >= 90 ? 2. : Profile->MaxTons >= 60 ? 1. : .5; }
    constexpr bool SetJumpJetLayout(const FRegionSlots& Layout)
    {
        int Total = 0;
        for (const auto Region : MechChassis::AllRegions)
        {
            const int Limit = Region == ERegion::LeftTorso || Region == ERegion::RightTorso ? 12 :
                Region == ERegion::Hull || Region == ERegion::LeftLeg || Region == ERegion::RightLeg ? 2 : 0;
            const int Count = Layout[MechChassis::ToIndex(Region)];
            if (Count < 0 || Count > Limit) return false;
            Total += Count;
        }
        if (Total > MaxJumpJets()) return false;
        Jets = Layout;
        return true;
    }
    constexpr float JetFuelRate() const
    {
        const int Count = JumpJetCount();
        if (!Count) return 0.f;
        // Keep the stock burn time; each additional jet buys endurance with diminishing returns.
        const int Reference = std::max(1, JetTotal(FactoryJetLayout(*Profile)));
        const float StockRate = IsDragonSlayer() ? 1.f / (4.4f * 1.15f) : .34f;
        return StockRate * (4.f + Reference) / (4.f + Count);
    }
    constexpr double FixedTons() const
    {
        const int EndoChange = static_cast<int>(Profile->FactoryEndo) - static_cast<int>(bEndo);
        return Profile->FixedTons + (JumpJetCount() - JetTotal(FactoryJetLayout(*Profile))) * JumpJetTons() + EndoChange * .05 * Profile->MaxTons + SinkCount - FactorySinkCount(*Profile);
    }
    constexpr FCriticalFit CriticalFit() const
    {
        FCriticalFit Fit;

        // Usable slots after the engine core, gyro, cockpit equipment and basic actuators.
        auto Slots = SectionCapacity;
        // The Clan Awesome cockpit can hold both its factory laser and a single sink.
        if (IsClanAwesome8QS()) ++Slots[MechChassis::ToIndex(ERegion::Cockpit)];
        Slots[MechChassis::ToIndex(ERegion::LeftTorso)] -= EngineSideSlots(Engine.Type);
        Slots[MechChassis::ToIndex(ERegion::RightTorso)] -= EngineSideSlots(Engine.Type);
        for (std::size_t I = 0; I < Profile->EquipmentCount; ++I)
        {
            const auto& Component = Profile->Equipment[I];
            Slots[MechChassis::ToIndex(Component.Section)] -= Component.Slots - Component.JumpJets;
        }
        for (const auto Region : MechChassis::AllRegions)
        {
            auto& Available = Slots[MechChassis::ToIndex(Region)];
            Available -= Jets[MechChassis::ToIndex(Region)];
            for (int Local = 0; Local < MountCount(Region); ++Local)
            {
                const int Mount = MountIndex(Region, Local);
                if (const auto* Weapon = WeaponAt(Mount)) Available -= Weapon->Slots;
                else if (Mount >= 0 && WeaponSlots[Mount] == AMSSlot) --Available;
            }
            for (const auto Ammo : AmmoTypes) Available -= AmmoBins(Region, Ammo);
            if (Available < 0) Fit.bFits = false;
        }

        const auto& Preferred = Profile->Armor->ExternalSinks;
        int Remaining = SinkCount - Engine.IntegralSinks();
        const int SinkSlots = bDoubleSinks ? 2 : 1;
        if (bManualSinks || Profile->FixedEngine)
        {
            const auto& External = bManualSinks ? ManualExternal : Preferred;
            Fit.EngineMountedSinks = bManualSinks ? Remaining - JetTotal(External) : Profile->Armor->EngineMountedSinks;
            if (Fit.EngineMountedSinks < 0 || Fit.EngineMountedSinks > EngineSinkBays()) Fit.bFits = false;
            Remaining -= Fit.EngineMountedSinks;
            Fit.ExternalSinks = External;
            for (std::size_t I = 0; I < Slots.size(); ++I)
            {
                Slots[I] -= External[I] * SinkSlots;
                Remaining -= External[I];
                if (Slots[I] < 0) Fit.bFits = false;
            }
        }
        else
        {
            Fit.EngineMountedSinks = std::min(std::max(0, Engine.Rating / 25 - 10), Remaining);
            Remaining -= Fit.EngineMountedSinks;
            const auto PlaceSinks = [&](std::size_t I, int Requested)
            {
                const int Count = std::min({Remaining, Requested, std::max(0, Slots[I]) / SinkSlots});
                Fit.ExternalSinks[I] += Count;
                Slots[I] -= Count * SinkSlots;
                Remaining -= Count;
            };
            for (std::size_t I = 0; I < Slots.size(); ++I) PlaceSinks(I, Preferred[I]);
            for (std::size_t I = 0; I < Slots.size(); ++I) PlaceSinks(I, Remaining);
        }
        Fit.FreeBySection = Slots;
        for (const int Available : Slots) Fit.FreeSlots += std::max(0, Available);
        Fit.FreeSlots -= ArmorUpgrade().Slots + (bEndo ? EndoSlots() : 0);
        Fit.bFits = Fit.bFits && !Remaining && Fit.FreeSlots >= 0 && SinkCount >= 10;
        return Fit;
    }
    constexpr int ArmorCap(ERegion Region) const
    {
        const auto I = MechChassis::ToIndex(Region);
        if (I >= MechChassis::RegionCount) return 0;
        if (Profile->TrainingOnly) return static_cast<int>(Profile->Armor->Regions[I].MaxArmor);
        return Region == ERegion::Cockpit ? 18 : 2 * static_cast<int>(Profile->Armor->Regions[I].MaxStructure);
    }
    constexpr int Armor(ERegion Region, bool Rear = false) const
    {
        const auto I = MechChassis::ToIndex(Region);
        return I < Plates.size() ? Plates[I][Rear ? 1 : 0] : 0;
    }
    constexpr bool SetArmor(ERegion Region, int Front, int Rear)
    {
        const auto I = MechChassis::ToIndex(Region);
        if (Profile->TrainingOnly) return I < Plates.size() && Front == Plates[I][0] && Rear == Plates[I][1];
        if (I >= Plates.size() || Front < 0 || Front > ArmorCap(Region) || Rear < 0 || Rear > ArmorCap(Region) - Front ||
            (Rear && !MechChassis::HasSeparateRearArmor(Region))) return false;
        Plates[I] = {Front, Rear};
        return true;
    }
    constexpr MechChassis::FChassisDefinition FittedProtection() const
    {
        auto Definition = *Profile->Armor;
        Definition.Engine = Engine.Type;
        Definition.IntegralSinks = Engine.IntegralSinks();
        if (HasChassisUpgrades() || bManualSinks)
        {
            const auto Layout = CriticalFit();
            Definition.bSingleHeatSinks = !bDoubleSinks;
            Definition.EngineMountedSinks = Layout.EngineMountedSinks;
            Definition.ExternalSinks = Layout.ExternalSinks;
        }
        for (std::size_t I = 0; I < Plates.size(); ++I)
        {
            Definition.Regions[I].MaxArmor = static_cast<float>(Plates[I][0] + Plates[I][1]);
            Definition.Regions[I].RearArmor = static_cast<float>(Plates[I][1]);
        }
        return Definition;
    }
    constexpr double ArmorTons() const
    {
        int Points = 0;
        for (const auto& Plate : Plates) Points += Plate[0] + Plate[1];
        return Points / (HasChassisUpgrades() ? ArmorUpgrade().PointsPerTon : Profile->ArmorPerTon);
    }
    constexpr double WeaponTons() const
    {
        double Tons = 0.;
        for (int I = 0; I < SocketCount; ++I)
        {
            if (const auto* Weapon = WeaponAt(I)) Tons += Weapon->Tons;
            else if (WeaponSlots[I] == AMSSlot) Tons += .5;
        }
        return Tons;
    }
    constexpr double AmmoTons() const
    {
        double Tons = 0.;
        for (const auto Kind : AmmoTypes)
            for (const auto Region : MechChassis::AllRegions)
                Tons += AmmoBins(Region, Kind) * BinTons(Kind);
        return Tons;
    }
    constexpr double TotalTons() const { return FixedTons() + EngineAssemblyTons(Engine) + ArmorTons() + WeaponTons() + AmmoTons(); }
    constexpr bool FitsChassisTonnage() const;
    constexpr bool IsDeployable() const { return IsValid() && (Profile->TrainingOnly || (FitsChassisTonnage() && CriticalFit().bFits)); }
    constexpr double EngineSpeedScale() const { return static_cast<double>(Engine.Rating) / Profile->FactoryEngine.Rating; }

    constexpr const FFitProfile& Chassis() const { return *Profile; }
    constexpr bool SameChassis(const FLoadout& Other) const { return SameId(Profile->Id, Other.Profile->Id); }
    constexpr bool IsDragonSlayer() const { return SameId(Profile->Id, VictorProfile.Id); }
    constexpr bool UsesStockPorts() const { return Profile->StockData != nullptr; }
    constexpr bool IsStalker() const { return SameId(Profile->Id, StalkerProfile.Id); }
    constexpr double BinTons(EAmmo Kind) const
    {
        for (std::size_t I = 0; I < Profile->FeedCount; ++I)
            if (Profile->Feeds[I].Kind == Kind) return Profile->Feeds[I].UnitTons;
        if (const auto* Bin = OctoberBin(Kind)) return Bin->Tons;
        return Kind == EAmmo::MachineGunHalf || Kind == EAmmo::ClanUltraAC10Half || Kind == EAmmo::ClanUltraAC5Half ? .5 : 1.;
    }
    constexpr int BinCapacity(EAmmo Kind) const
    {
        for (std::size_t I = 0; I < Profile->FeedCount; ++I)
            if (Profile->Feeds[I].Kind == Kind && Profile->Feeds[I].UnitRounds) return Profile->Feeds[I].UnitRounds;
        if (const auto* Bin = OctoberBin(Kind)) return Bin->Rounds;
        if (Kind == EAmmo::MachineGunHalf || Kind == EAmmo::ClanUltraAC10Half || Kind == EAmmo::ClanUltraAC5Half) return RoundsPerBin(Kind);
        if (Kind == EAmmo::LRM && Profile->Technology == EFaction::InnerSphere) return 180;
        if (Kind == EAmmo::MachineGun && Profile->Technology == EFaction::InnerSphere) return 2300; // MachineGunAmmo 2011, client 1.4.343.0.
        if (Kind == EAmmo::SRM && UsesStockPorts() && Profile->Technology == EFaction::InnerSphere) return 100;
        return static_cast<int>(RoundsPerBin(Kind) * BinTons(Kind));
    }
    constexpr bool Offers(const FWeaponDefinition& Weapon) const { return Weapon.Faction == Profile->Technology || Weapon.Faction == EFaction::Any; }
    constexpr bool OffersAmmo(EAmmo Kind) const
    {
        for (std::size_t I = 0; I < Profile->FeedCount; ++I) if (Profile->Feeds[I].Kind == Kind) return true;
        if (const auto* Bin = OctoberBin(Kind)) return Bin->Clan == (Profile->Technology == EFaction::Clan);
        // Full bins are available for compatible refits even when the factory fit carried another caliber.
        if (Kind >= EAmmo::UltraAC2 && Kind <= EAmmo::ClanUltraAC20)
            return (Kind >= EAmmo::ClanUltraAC2) == (Profile->Technology == EFaction::Clan);
        // So are full bins for any mounted weapon. Half-ton MG bins stay with the factory feeds.
        return Kind < EAmmo::UltraAC2 && Kind != EAmmo::MachineGunHalf && HasAmmoConsumer(Kind);
    }
    constexpr bool UsesOctoberFeed() const
    {
        for (std::size_t I = 0; I < Profile->FeedCount; ++I) if (OctoberBin(Profile->Feeds[I].Kind)) return true;
        for (const auto& Bin : OctoberBins) if (!AmmoIsAutomatic(Bin.Kind)) return true;
        for (int Mount = 0; Mount < SocketCount; ++Mount)
            if (const auto* W = WeaponAt(Mount); W && (OctoberPool(W->Ammo) >= 0 || W->IsTAG())) return true;
        return false;
    }
    constexpr bool UsesAdditionalUltraFeed() const
    {
        for (std::size_t I = 0; I < Profile->FeedCount; ++I)
            if (Profile->Feeds[I].Kind >= EAmmo::UltraAC2) return true;
        for (auto Kind : AdditionalUltraFeeds)
            if (!AmmoIsAutomatic(Kind)) return true;
        for (int Mount = 0; Mount < SocketCount; ++Mount)
            if (const auto* Gun = WeaponAt(Mount); Gun && Gun->Projectile.ExtraShots && Gun->ClientItemId != ISUltraAC5.ClientItemId)
                return true;
        return false;
    }
    constexpr ERegion AmmoHome(EAmmo Kind) const
    {
        for (std::size_t I = 0; I < Profile->FeedCount; ++I)
            if (Profile->Feeds[I].Kind == Kind) return Profile->Feeds[I].Section;
        return ERegion::Hull;
    }
    constexpr const FPodLayout& PodFor(ERegion Region, EPreset Preset) const
    {
        for (const auto& Pod : Profile->Pods) if (Pod.Section == Region && Pod.Preset == Preset) return Pod;
        return MissingLayout;
    }
    constexpr int FactoryOmniPodId(ERegion Region) const
    {
        return Profile->StockData ? Profile->StockData->EquippedOmniPods[MechChassis::ToIndex(Region)] : 0;
    }
    constexpr const char* FactoryOmniPodSet(ERegion Region) const
    {
        return Profile->StockData ? Profile->StockData->EquippedOmniPodSets[MechChassis::ToIndex(Region)] : nullptr;
    }
    constexpr bool HasPods(ERegion Region) const
    {
        for (const auto& Pod : Profile->Pods) if (Pod.Section == Region) return true;
        return false;
    }
    constexpr int DefaultGroup(int Mount) const
    {
        const int Weapon = WeaponIndex(Mount);
        if (const auto* Port = Profile->Station(Mount); Port && Port->StockGroup && Weapon >= 0 &&
            LiveWeapons[Weapon]->ClientItemId == Port->ClientItem) return Port->StockGroup;
        return Weapon < 0 ? 0 : Profile->WeaponGroups[Weapon];
    }
    constexpr EPreset GetPreset(ERegion Region) const
    {
        return HasPods(Region) ? SectionPresets[SectionIndex(Region)] : EPreset::Invalid;
    }

    constexpr int ActiveCount(ERegion Region) const
    {
        int Count = 0;
        for (int I = 0; I < MountCount(Region); ++I) if (IsActive(MountIndex(Region, I))) ++Count;
        return Count;
    }

    constexpr int ActiveMountIndex(ERegion Region, int Ordinal) const
    {
        for (int I = 0; I < MountCount(Region); ++I)
            if (IsActive(MountIndex(Region, I)) && Ordinal-- == 0) return MountIndex(Region, I);
        return -1;
    }

    constexpr ESocketKind MountKind(int Mount) const
    {
        if (Mount < 0 || Mount >= SocketCount) return ESocketKind::None;
        if (Profile->FixedStations[Mount] != ESocketKind::None || !Profile->Pods.Count) return Profile->FixedStations[Mount];
        if (Profile->Mounts.Locals[Mount] < 0) return ESocketKind::None;
        const ERegion Region = RegionForMount(Mount);
        return PodFor(Region, GetPreset(Region)).Kind(Profile->Mounts.Locals[Mount]);
    }

    constexpr bool IsActive(int Mount) const { return MountKind(Mount) != ESocketKind::None; }

    // Manual firing index in LiveWeapons, or -1 for an empty, inactive, or automatic station.
    constexpr int WeaponIndex(int Mount) const
    {
        if (Mount < 0 || Mount >= SocketCount || WeaponSlots[Mount] == AMSSlot) return -1;
        return static_cast<int>(WeaponSlots[Mount]) - 1;
    }

    constexpr const FWeaponDefinition* WeaponAt(int Mount) const
    {
        const int I = WeaponIndex(Mount);
        return I >= 0 && I < static_cast<int>(LiveWeapons.size()) ? LiveWeapons[I] : nullptr;
    }

    constexpr const char* ItemIdAt(int Mount) const
    {
        if (Mount >= 0 && Mount < SocketCount && WeaponSlots[Mount] == AMSSlot) return "AMS";
        const auto* Weapon = WeaponAt(Mount);
        return Weapon ? Weapon->Id : "";
    }

    constexpr int AMSMount() const
    {
        for (int Mount = 0; Mount < SocketCount; ++Mount) if (WeaponSlots[Mount] == AMSSlot) return Mount;
        return -1;
    }
    constexpr bool HasAMS() const { return AMSMount() >= 0; }

    constexpr bool HasAmmoConsumer(EAmmo Kind) const
    {
        if (Kind == EAmmo::AMS) return HasAMS();
        const char* const Ids[] = {MachineGun.Ammo, LRM20.Ammo, "", ISGaussRifle.Ammo, ISSRM6.Ammo, GaussRifle.Ammo, AutoCannon5.Ammo,
            AutoCannon10.Ammo, AutoCannon20.Ammo, MachineGun.Ammo, ISLB10X.Ammo, ISUltraAC5.Ammo, AutoCannon2.Ammo, StreakSRM2.Ammo, ClanStreakSRM2.Ammo,
            ISUltraAC2.Ammo, ISUltraAC10.Ammo, ISUltraAC20.Ammo, ClanUltraAC2.Ammo, ClanUltraAC5.Ammo, UltraAutoCannon10.Ammo, ClanUltraAC20.Ammo, UltraAutoCannon10.Ammo, ClanUltraAC5.Ammo};
        static_assert(std::size(Ids) + OctoberBins.size() == AmmoTypes.size());
        if (const auto* Bin = OctoberBin(Kind))
        {
            for (int I = 0; I < SocketCount; ++I)
                if (const auto* W = WeaponAt(I); W && SameId(W->Ammo, Bin->Consumer)) return true;
            return false;
        }
        const auto Index = static_cast<std::size_t>(Kind);
        if (Index >= std::size(Ids)) return false;
        for (int Mount = 0; Mount < SocketCount; ++Mount)
            if (const auto* Weapon = WeaponAt(Mount); Weapon && SameId(Weapon->Ammo, Ids[Index])) return true;
        return false;
    }

    constexpr bool AmmoIsAutomatic(EAmmo Kind) const
    {
        const auto I = static_cast<std::size_t>(Kind);
        return I < AmmoTypes.size() && !CustomAmmo[I];
    }

    constexpr int AmmoBinLimit(ERegion Region) const
    {
        const auto RegionIndex = MechChassis::ToIndex(Region);
        if (RegionIndex >= MechChassis::RegionCount) return 0;
        // Retain legacy bin rows on read. Deployment also checks real section space.
        return std::max({SectionCapacity[RegionIndex], int(Profile->DonorAmmoCapacity[RegionIndex]),
            Region == ERegion::Cockpit ? 1 : DefaultAmmoBinsPerSection});
    }

    constexpr int AmmoBins(ERegion Region, EAmmo Kind) const
    {
        if (!CanFitAmmo(Region, Kind) || !OffersAmmo(Kind)) return 0;
        const auto I = static_cast<std::size_t>(Kind), R = MechChassis::ToIndex(Region);
        if (CustomAmmo[I]) return Bins[I][R];
        const int Wanted = StarterBins(Region, Kind);
        if (!Wanted) return 0;
        // Explicitly installed bins take precedence if later weapon changes would fill this section.
        int Used = 0;
        for (std::size_t J = 0; J < AmmoTypes.size(); ++J)
        {
            if (CustomAmmo[J]) Used += Bins[J][R];
            else if (J < I) Used += StarterBins(Region, AmmoTypes[J]);
        }
        return std::min(Wanted, std::max(0, AmmoBinLimit(Region) - Used));
    }

    constexpr bool SetAmmoBins(ERegion Region, EAmmo Kind, int Count)
    {
        if (!OffersAmmo(Kind) || !CanFitAmmo(Region, Kind) || Count < 0 || Count > AmmoBinLimit(Region)) return false;
        int Used = Count;
        for (const auto Other : AmmoTypes) if (Other != Kind) Used += AmmoBins(Region, Other);
        if (Used > AmmoBinLimit(Region)) return false;
        FAmmoBins NewBins{};
        for (const auto Place : MechChassis::AllRegions)
            NewBins[MechChassis::ToIndex(Place)] = static_cast<std::uint8_t>(AmmoBins(Place, Kind));
        NewBins[MechChassis::ToIndex(Region)] = static_cast<std::uint8_t>(Count);
        return SetAmmoLayout(Kind, NewBins);
    }

    // Install a complete explicit family in one operation when loading a saved fit.
    constexpr bool SetAmmoLayout(EAmmo Kind, const FAmmoBins& NewBins)
    {
        const auto I = static_cast<std::size_t>(Kind);
        if (!OffersAmmo(Kind) || I >= AmmoTypes.size()) return false;
        for (std::size_t R = 0; R < NewBins.size(); ++R)
        {
            int Used = NewBins[R];
            for (std::size_t J = 0; J < AmmoTypes.size(); ++J)
                if (I != J && CustomAmmo[J]) Used += Bins[J][R];
            if (Used > AmmoBinLimit(static_cast<ERegion>(R))) return false;
        }
        Bins[I] = NewBins;
        CustomAmmo[I] = true;
        return true;
    }

    constexpr bool RestoreAmmoPolicy(EAmmo Kind, const FLoadout& Source)
    {
        const auto I = static_cast<std::size_t>(Kind);
        if (I >= AmmoTypes.size() || !SameChassis(Source) || !OffersAmmo(Kind)) return false;
        if (Source.CustomAmmo[I]) return SetAmmoLayout(Kind, Source.Bins[I]);
        CustomAmmo[I] = false;
        return true;
    }

    constexpr bool RestoreSection(ERegion Region, const FLoadout& Installed)
    {
        if (!SameChassis(Installed) || MechChassis::ToIndex(Region) >= MechChassis::RegionCount) return false;
        FLoadout Result = *this;
        const bool RestoreSinkLayout = HasManualSinks() || Installed.HasManualSinks();
        FCriticalFit CurrentSinks{}, InstalledSinks{};
        if (RestoreSinkLayout)
        {
            CurrentSinks = CriticalFit();
            InstalledSinks = Installed.CriticalFit();
        }
        auto RestoredJets = Result.Jets;
        RestoredJets[MechChassis::ToIndex(Region)] = Installed.Jets[MechChassis::ToIndex(Region)];
        if (!Result.SetJumpJetLayout(RestoredJets)) return false;
        Result.Plates[MechChassis::ToIndex(Region)] = Installed.Plates[MechChassis::ToIndex(Region)];
        if (Region == ERegion::Hull)
        {
            Result.Engine = Installed.Engine;
            Result.ArmorMaterial = Installed.ArmorMaterial;
            Result.bEndo = Installed.bEndo;
            Result.bDoubleSinks = Installed.bDoubleSinks;
            Result.SinkCount = Installed.SinkCount;
        }
        if (RestoreSinkLayout)
        {
            const auto I = MechChassis::ToIndex(Region);
            CurrentSinks.ExternalSinks[I] = InstalledSinks.ExternalSinks[I];
            if (!Result.SetSinkLayout(CurrentSinks.ExternalSinks, Region == ERegion::Hull ?
                InstalledSinks.EngineMountedSinks : CurrentSinks.EngineMountedSinks)) return false;
        }
        const int Section = SectionIndex(Region);
        if (Section >= 0)
            Result.SectionPresets[Section] = Installed.SectionPresets[Section];
        for (int Local = 0; Local < MountCount(Region); ++Local)
        {
            const int Mount = MountIndex(Region, Local);
            if (Mount >= 0) Result.WeaponSlots[Mount] = Installed.WeaponSlots[Mount];
        }

        // Replace the section as a unit. Adding one restored bin before clearing the old ones could hit the section cap.
        std::array<FAmmoBins, AmmoTypes.size()> Desired{};
        for (const auto Kind : AmmoTypes)
            for (const auto Place : MechChassis::AllRegions)
                Desired[static_cast<std::size_t>(Kind)][MechChassis::ToIndex(Place)] = static_cast<std::uint8_t>(
                    Place == Region ? Installed.AmmoBins(Place, Kind) : Result.AmmoBins(Place, Kind));
        Result.Bins = Desired;
        for (auto& Custom : Result.CustomAmmo) Custom = true;
        for (const auto Kind : AmmoTypes)
        {
            const auto I = static_cast<std::size_t>(Kind);
            bool MatchesInstalled = true;
            for (const auto Place : MechChassis::AllRegions)
                if (Desired[I][MechChassis::ToIndex(Place)] != Installed.AmmoBins(Place, Kind)) MatchesInstalled = false;
            const bool PreferAuto = MatchesInstalled ? Installed.AmmoIsAutomatic(Kind) : AmmoIsAutomatic(Kind);
            if (!PreferAuto) continue;
            Result.CustomAmmo[I] = false;
            for (const auto Place : MechChassis::AllRegions)
                if (Result.AmmoBins(Place, Kind) != Desired[I][MechChassis::ToIndex(Place)])
                {
                    Result.CustomAmmo[I] = true;
                    break;
                }
        }
        *this = Result;
        return true;
    }

    constexpr bool SetWeapon(int Mount, const char* Id)
    {
        if (Mount < 0 || Mount >= SocketCount) return false;
        if (!Id || !*Id)
        {
            WeaponSlots[Mount] = 0;
            return true;
        }
        const auto Kind = MountKind(Mount);
        if (SameId(Id, "AMS"))
        {
            if (Kind != ESocketKind::AMS) return false;
            WeaponSlots[Mount] = AMSSlot;
            return true;
        }
        for (std::size_t I = 0; I < LiveWeapons.size(); ++I)
        {
            const auto& Weapon = *LiveWeapons[I];
            if (!SameId(Id, Weapon.Id)) continue;
            if (!Offers(Weapon) || !Accepts(Kind, Weapon.Mount)) return false;
            WeaponSlots[Mount] = static_cast<std::uint8_t>(I + 1);
            return true;
        }
        return false;
    }

    constexpr bool SetPreset(ERegion Region, EPreset Preset)
    {
        const auto& Pod = PodFor(Region, Preset);
        if (Pod.Preset == EPreset::Invalid) return false;
        const int Section = SectionIndex(Region);
        if (SectionPresets[Section] == Preset) return true;
        SectionPresets[Section] = Preset;
        const auto& Sockets = Profile->Mounts.BySection[MechChassis::ToIndex(Region)];
        const int Count = MountCount(Region);
        std::array<std::uint8_t, SocketCount> Displaced{};
        for (int Local = 0; Local < Count; ++Local)
        {
            const int Mount = Sockets[Local];
            if (Mount >= 0 && WeaponSlots[Mount] && !SlotFits(WeaponSlots[Mount], MountKind(Mount)))
            {
                Displaced[Local] = WeaponSlots[Mount];
                WeaponSlots[Mount] = 0;
            }
        }
        // Compatible occupants keep their physical muzzle. Rehome displaced items in this section.
        for (auto Slot : Displaced)
        {
            if (!Slot) continue;
            for (int Local = 0; Local < Count; ++Local)
                if (Sockets[Local] >= 0 && !WeaponSlots[Sockets[Local]] && SlotFits(Slot, MountKind(Sockets[Local])))
                {
                    WeaponSlots[Sockets[Local]] = Slot;
                    break;
                }
        }
        return true;
    }

    constexpr void StripEquipment()
    {
        WeaponSlots = {};
        Bins = {};
        CustomAmmo = {};
    }

    constexpr int WeaponCount() const
    {
        int Count = 0;
        for (auto Slot : WeaponSlots) if (Slot && Slot != AMSSlot) ++Count;
        return Count;
    }

    constexpr bool IsValid() const
    {
        if (!Profile->ValidStations) return false;
        for (const auto Region : FittingSections)
            if (HasPods(Region) && PodFor(Region, GetPreset(Region)).Preset == EPreset::Invalid) return false;
        for (int Mount = 0; Mount < SocketCount; ++Mount)
            if (WeaponSlots[Mount] && !SlotFits(WeaponSlots[Mount], MountKind(Mount))) return false;
        return true;
    }

private:
    constexpr bool IsClanAwesome8QS() const
    {
        return Profile->Technology == EFaction::Clan && (SameId(Profile->Id, "AWS-8QS") || SameId(Profile->Id, "AWS-8QSS"));
    }

    constexpr int StarterBins(ERegion Region, EAmmo Kind) const
    {
        int Count = 0;
        for (std::size_t I = 0; I < Profile->FeedCount; ++I)
            if (Profile->Feeds[I].Section == Region && Profile->Feeds[I].Kind == Kind) Count = Profile->Feeds[I].Bins;
        return Count && HasAmmoConsumer(Kind) ? Count : 0;
    }

    const FFitProfile* Profile;
    FEngine Engine;
    bool bEndo;
    bool bDoubleSinks;
    int SinkCount;
    EArmorMaterial ArmorMaterial = EArmorMaterial::Standard;
    FRegionSlots Jets{};
    FRegionSlots ManualExternal{};
    bool bManualSinks = false;
    std::array<std::array<int, 2>, MechChassis::RegionCount> Plates{};
    std::array<bool, AmmoTypes.size()> CustomAmmo{};
    std::array<FAmmoBins, AmmoTypes.size()> Bins{};
    // Zero is empty. Manual weapons use one-based catalogue positions; AMS is automatic equipment.
    static constexpr std::uint8_t AMSSlot = 255;
    constexpr bool SlotFits(std::uint8_t Slot, ESocketKind Kind) const
    {
        if (Slot == AMSSlot) return Kind == ESocketKind::AMS;
        return Slot > 0 && Slot <= LiveWeapons.size() && Offers(*LiveWeapons[Slot - 1]) && Accepts(Kind, LiveWeapons[Slot - 1]->Mount);
    }
    std::array<EPreset, FittingSections.size()> SectionPresets;
    std::array<std::uint8_t, SocketCount> WeaponSlots{};
};

// Whether a draft's section differs from the installed fit, as the Mech Lab marks and reverts it.
constexpr bool SectionDiffers(const FLoadout& Draft, const FLoadout& Installed, ERegion Region)
{
    if (!Draft.SameChassis(Installed) || Draft.GetPreset(Region) != Installed.GetPreset(Region)) return true;
    if (Draft.HasManualSinks() || Installed.HasManualSinks())
    {
        if (Draft.ExternalSinkCount(Region) != Installed.ExternalSinkCount(Region) ||
            (Region == ERegion::Hull && Draft.BaySinkCount() != Installed.BaySinkCount())) return true;
    }
    if (Draft.JumpJetLayout()[MechChassis::ToIndex(Region)] != Installed.JumpJetLayout()[MechChassis::ToIndex(Region)]) return true;
    if (Draft.Armor(Region) != Installed.Armor(Region) || Draft.Armor(Region, true) != Installed.Armor(Region, true) ||
        (Region == ERegion::Hull && (Draft.GetEngine() != Installed.GetEngine() ||
            Draft.GetArmorMaterial() != Installed.GetArmorMaterial() || Draft.UsesEndo() != Installed.UsesEndo() ||
            Draft.UsesDoubleSinks() != Installed.UsesDoubleSinks() || (!Draft.HasManualSinks() && !Installed.HasManualSinks() && Draft.GetSinkCount() != Installed.GetSinkCount())))) return true;
    for (int Local = 0; Local < Draft.MountCount(Region); ++Local)
        if (!SameId(Draft.ItemIdAt(Draft.MountIndex(Region, Local)), Installed.ItemIdAt(Installed.MountIndex(Region, Local)))) return true;
    for (const auto Kind : AmmoTypes)
    {
        if (!Draft.OffersAmmo(Kind)) continue;
        const bool bAuto = Draft.AmmoIsAutomatic(Kind), bWasAuto = Installed.AmmoIsAutomatic(Kind);
        if (bAuto && bWasAuto) continue;
        if (Draft.AmmoBins(Region, Kind) != Installed.AmmoBins(Region, Kind)) return true;
        // Equal visible counts can still represent an intentional change of refill policy. It belongs to the home
        // section only when the draft could take the installed policy without moving a bin. Otherwise the weapons
        // that explain the difference were changed in another section, which is marked there.
        const ERegion Home = Draft.AmmoHome(Kind);
        if (bAuto == bWasAuto || Region != Home) continue;
        auto Restored = Draft;
        if (!Restored.RestoreAmmoPolicy(Kind, Installed)) continue;
        bool bOnlyPolicy = true;
        for (const auto Place : MechChassis::AllRegions)
            if (Draft.AmmoBins(Place, Kind) != Installed.AmmoBins(Place, Kind) ||
                Restored.AmmoBins(Place, Kind) != Draft.AmmoBins(Place, Kind)) bOnlyPolicy = false;
        if (bOnlyPolicy) return true;
    }
    return false;
}

inline constexpr FLoadout TimberWolfStock = []
{
    FLoadout Fit;
    Fit.SetWeapon(0, ERLargeLaser.Id);
    Fit.SetWeapon(1, ERLargeLaser.Id);
    Fit.SetWeapon(2, ERMediumLaser.Id);
    Fit.SetWeapon(3, ERMediumLaser.Id);
    Fit.SetWeapon(4, MediumPulseLaser.Id);
    Fit.SetWeapon(5, MachineGun.Id);
    Fit.SetWeapon(6, MachineGun.Id);
    Fit.SetWeapon(7, LRM20.Id);
    Fit.SetWeapon(8, LRM20.Id);
    return Fit;
}();
inline constexpr auto DragonSlayerStock = []
{
    FLoadout Fit(VictorProfile);
    Fit.SetWeapon(0, PPC.Id);
    Fit.SetWeapon(1, ISGaussRifle.Id);
    Fit.SetWeapon(4, ISSRM6.Id);
    Fit.SetWeapon(6, ISMediumPulseLaser.Id);
    Fit.SetWeapon(8, ISMediumPulseLaser.Id);
    return Fit;
}();
constexpr FLoadout StockPortFit(const FFitProfile& Profile)
{
    FLoadout Fit(Profile);
    if (Profile.Technology == EFaction::Clan)
        Fit.SetSinkLayout(Profile.Armor->ExternalSinks, Profile.Armor->EngineMountedSinks);
    for (std::size_t I = 0; I < Profile.StationCount; ++I)
    {
        const auto& Station = Profile.Stations[I];
        if (!Station.StockGroup) continue;
        if (Station.Kind == ESocketKind::AMS)
        {
            Fit.SetWeapon(Station.Mount, "AMS");
            continue;
        }
        for (const auto* Weapon : LiveWeapons)
            if (Weapon->ClientItemId == Station.ClientItem) Fit.SetWeapon(Station.Mount, Weapon->Id);
    }
    return Fit;
}
constexpr bool FLoadout::FitsChassisTonnage() const
{
    if (TotalTons() <= Profile->MaxTons + 1.e-8) return true;
    // The donor client ships both Clan Awesome 8QS loadouts at 81 of 80 tons.
    if (!IsClanAwesome8QS()) return false;
    const auto Stock = StockPortFit(*Profile);
    for (const auto Region : MechChassis::AllRegions)
        if (SectionDiffers(*this, Stock, Region)) return false;
    return true;
}
inline constexpr auto StalkerStock = StockPortFit(StalkerProfile);
inline constexpr auto CenturionStock = StockPortFit(CenturionProfile);
inline constexpr auto CatapultStock = StockPortFit(CatapultProfile);
inline constexpr auto TrebuchetStock = StockPortFit(TrebuchetProfile);
inline constexpr auto LocustStock = StockPortFit(LocustProfile);
inline constexpr auto PiranhaStock = StockPortFit(PiranhaProfile);
inline constexpr auto SunderStock = StockPortFit(SunderProfile);

// UE builds compile the bulk donor definitions once. Portable consumers can use this header alone.
#if !defined(UE_BUILD_DEVELOPMENT) && !defined(UE_BUILD_SHIPPING) && !defined(UE_BUILD_DEBUG) && !defined(UE_BUILD_TEST)
#define SWITCHYARD_STANDALONE_ROSTER
#define ROSTER_STORAGE inline constexpr
#include "RosterFactoryData.inl"
#undef ROSTER_STORAGE
#else
#define ROSTER_FIT(Asset, Variant, Label, UpperLabel, Class) extern const FLoadout Asset##Stock;
#include "RosterFactoryCatalog.inl"
#undef ROSTER_FIT
#endif

// Append entries only: the index is persisted on the duel wire.
inline constexpr auto FactoryFits = std::array{
    &TimberWolfStock, &DragonSlayerStock, &StalkerStock, &CenturionStock, &CatapultStock, &TrebuchetStock, &LocustStock, &PiranhaStock, &SunderStock,
#define ROSTER_FIT(Asset, Variant, Label, UpperLabel, Class) &Asset##Stock,
#include "RosterFactoryCatalog.inl"
#undef ROSTER_FIT
};
constexpr int FactoryIndex(const FLoadout& Fit)
{
    for (int I = 0; I < static_cast<int>(FactoryFits.size()); ++I)
        if (Fit.SameChassis(*FactoryFits[I])) return I;
    return -1;
}
static_assert(StalkerStock.IsDeployable() && StalkerStock.WeaponCount() == 10);
static_assert(PiranhaStock.IsDeployable() && PiranhaStock.WeaponCount() == 15);
static_assert(SunderStock.IsDeployable() && SunderStock.WeaponCount() == 8);
static_assert(CenturionStock.IsDeployable() && CenturionStock.WeaponCount() == 4);
static_assert(CatapultStock.IsDeployable() && CatapultStock.WeaponCount() == 6);
static_assert(LocustStock.IsDeployable() && LocustStock.WeaponCount() == 4);
static_assert(TrebuchetStock.IsDeployable() && TrebuchetStock.WeaponCount() == 5);


constexpr const FLoadout& FactoryFit(const FLoadout& Fit)
{
    const int Index = FactoryIndex(Fit);
    return Index >= 0 ? *FactoryFits[Index] : Fit;
}
constexpr FLoadout DefaultBayFit(const FLoadout& Stock)
{
    auto Fit = Stock;
    if (Fit.SetArmorMaterial(EArmorMaterial::LightFerro) && Fit.IsDeployable()) return Fit;
    return Stock;
}
constexpr FLoadout MechLabStarterFit(const FFitProfile& Profile)
{
    FLoadout Fit(Profile);
    for (const auto Region : MechChassis::AllRegions)
        if (MechChassis::HasSeparateRearArmor(Region))
            Fit.SetArmor(Region, Fit.ArmorCap(Region) - 1, 1);
    return Fit;
}

static_assert(MechLabStarterFit(TimberWolfProfile).IsDeployable());
static_assert(MechLabStarterFit(VictorProfile).IsDeployable());
static_assert(DragonSlayerStock.WeaponCount() == 5 && DragonSlayerStock.DefaultGroup(8) == 4);
static_assert(TimberWolfStock.IsValid() && TimberWolfStock.WeaponCount() == 9);
static_assert(TimberWolfStock.IsDeployable() && DragonSlayerStock.IsDeployable());
}
