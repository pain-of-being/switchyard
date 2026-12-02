#pragma once
#include "CoreMinimal.h"
#include "TimberWolfArsenal.h"
#include "RangeDragonSlayer.h"

// All pilots can use the catalogue. The authority reconstructs each design through
// the same hardpoint, armour, engine, ammo and tonnage rules as the Mech Lab.
// Version 13 appends the sender's Timber Wolf version: 2017 and Latest place some muzzles
// differently, so both sides of a duel must use the same one. Only Timber Wolf fits need it;
// every other fit keeps the earliest version that can describe it.
namespace RangeDuelFit
{
inline constexpr int V6AmmoFamilies = 9;
inline constexpr int V12AmmoFamilies = 24;
inline constexpr int V12Weapons = 62;
inline constexpr uint8 UnknownTimberBuild = 0xFF;
static_assert(V12AmmoFamilies <= Armory::AmmoTypes.size() && V12Weapons <= Armory::LiveWeapons.size());

// Existing compact IDs and row lengths are part of each published wire format.
constexpr int AmmoFamiliesFor(int Version)
{
    return Version < 3 ? 7 : Version <= 5 ? 8 : Version == 6 ? V6AmmoFamilies : Version <= 8 ? 10 : Version == 9 ? 12 :
        Version == 10 ? 13 : Version == 11 ? 15 : Version <= 13 ? V12AmmoFamilies : int(Armory::AmmoTypes.size());
}

inline const Armory::FLoadout* FactoryByLabel(const FString& Label)
{
    for (const auto* Fit : Armory::FactoryFits)
        if (Label.Equals(UTF8_TO_TCHAR(Fit->Chassis().StockLabel), ESearchCase::IgnoreCase)) return Fit;
    return nullptr;
}
inline TArray<uint8> Pack(const Armory::FLoadout& Fit, const TimberWolf::FGroupSetup& Groups)
{
    TArray<uint8> Data;
    const auto Engine = Fit.GetEngine();
    const int Chassis = Armory::FactoryIndex(Fit);
    if (Chassis < 0 || Fit.Chassis().TrainingOnly) return Data;
    static_assert(Armory::FactoryFits.size() <= 65536);
    const bool MixedMGBins = Fit.OffersAmmo(Armory::EAmmo::MachineGunHalf);
    const bool CustomJets = Fit.JumpJetLayout() != Armory::FactoryJetLayout(Fit.Chassis());
    const bool ExtendedAmmo = Fit.OffersAmmo(Armory::EAmmo::LB10X) || Fit.OffersAmmo(Armory::EAmmo::UltraAC5);
    const bool AC2Ammo = Fit.OffersAmmo(Armory::EAmmo::AC2);
    const bool StreakAmmo = Fit.OffersAmmo(Armory::EAmmo::StreakSRM) || Fit.OffersAmmo(Armory::EAmmo::ClanStreakSRM);
    const bool TimberFit = Fit.SameChassis(Armory::TimberWolfStock);
    // Older servers can still reconstruct an explicitly pinned layout when it matches their automatic placement.
    bool NeedsSinkPositions = false;
    if (Fit.HasManualSinks())
    {
        auto Automatic = Fit.HasChassisUpgrades() ? Fit : *Armory::FactoryFits[Chassis];
        if (Fit.HasChassisUpgrades()) Automatic.SetSinkCount(Fit.GetSinkCount());
        const auto Default = Automatic.CriticalFit();
        NeedsSinkPositions = Automatic.GetSinkCount() != Fit.GetSinkCount() || Default.EngineMountedSinks != Fit.BaySinkCount();
        for (const auto Region : MechChassis::AllRegions)
            if (Default.ExternalSinks[MechChassis::ToIndex(Region)] != Fit.ExternalSinkCount(Region)) NeedsSinkPositions = true;
    }
    const int Version = NeedsSinkPositions ? 15 : Fit.UsesOctoberFeed() ? 14 : TimberFit ? 13 : Fit.UsesAdditionalUltraFeed() ? 12 : StreakAmmo ? 11 : AC2Ammo ? 10 : ExtendedAmmo ? 9 :
        CustomJets ? 8 : MixedMGBins ? 7 : 6;
    Data.Append({uint8(Version), uint8(Chassis & 0xff), uint8(Engine.Type), uint8(Engine.Rating / 5), uint8(Chassis >> 8)});
    for (auto Section : Armory::FittingSections) Data.Add(uint8(Fit.GetPreset(Section)));
    for (auto Region : MechChassis::AllRegions)
    {
        Data.Add(uint8(Fit.Armor(Region)));
        Data.Add(uint8(Fit.Armor(Region,true)));
    }
    for (int I = 0; I < Armory::SocketCount; ++I)
    {
        const int Item = Fit.WeaponIndex(I);
        Data.Add(Armory::SameId(Fit.ItemIdAt(I),"AMS") ? 255 : uint8(Item + 1));
        Data.Add(Groups.Members[I]);
    }
    Data.Add(uint8(Groups.Chained));
    for (int I = 0; I < AmmoFamiliesFor(Version); ++I)
    {
        const auto Kind = Armory::AmmoTypes[I];
        Data.Add(uint8(!Fit.AmmoIsAutomatic(Kind)));
        for (auto Region : MechChassis::AllRegions) Data.Add(uint8(Fit.AmmoBins(Region,Kind)));
    }
    const uint8 Upgrades = uint8(Fit.GetArmorMaterial()) | (Fit.UsesEndo() ? 4u : 0u) | (Fit.UsesDoubleSinks() ? 8u : 0u);
    Data.Append({Upgrades, uint8(Fit.GetSinkCount())});
    if (Version >= 8)
        for (const auto Region : Armory::JetSections)
            Data.Add(uint8(Fit.JumpJetLayout()[MechChassis::ToIndex(Region)]));
    if (Version >= 13) Data.Add(uint8(DragonSlayer::SelectedTimberBuild()));
    if (Version >= 15)
        for (const auto Region : MechChassis::AllRegions) Data.Add(uint8(Fit.ExternalSinkCount(Region)));
    return Data;
}

// TimberBuild receives the sender's version, or UnknownTimberBuild for fits older than version 13.
inline bool Unpack(const TArray<uint8>& Bytes, Armory::FLoadout& Fit, TimberWolf::FGroupSetup& Groups,
    uint8* TimberBuild = nullptr)
{
    if (TimberBuild) *TimberBuild = UnknownTimberBuild;
    if (Bytes.Num() < 4 || Bytes[0] < 1 || Bytes[0] > 15) return false;
    const int Version = Bytes[0];
    const int Slots = Version == 1 ? 14 : Version == 2 ? 16 : Version <= 5 ? 17 : Armory::SocketCount;
    const int AmmoFamilies = AmmoFamiliesFor(Version);
    const int WeaponCount = Version == 1 ? 13 : Version == 2 ? 16 : Version <= 5 ? 19 : Version <= 11 ? 55 : Version <= 13 ? V12Weapons :
        int(Armory::LiveWeapons.size());
    const int ChassisCount = Version == 1 ? 2 : Version == 2 ? 3 : Version <= 5 ? 7 : int(Armory::FactoryFits.size());
    const int HeaderSize = Version < 6 ? 4 : 5;
    const int Size = HeaderSize + Armory::FittingSections.size() + 2 * MechChassis::RegionCount +
        2 * Slots + 1 + AmmoFamilies * (1 + MechChassis::RegionCount) + (Version >= 4 ? 2 : 0) +
        (Version >= 8 ? int(Armory::JetSections.size()) : 0) + (Version >= 13 ? 1 : 0) + (Version >= 15 ? int(MechChassis::RegionCount) : 0);
    if (Bytes.Num() != Size) return false;
    const int Chassis = Version < 6 ? Bytes[1] : int(Bytes[1]) + (int(Bytes[4]) << 8);
    if (Chassis >= ChassisCount) return false;
    if (Armory::FactoryFits[Chassis]->Chassis().TrainingOnly) return false;
    Fit = *Armory::FactoryFits[Chassis];
    if (Version < 14 && Fit.UsesOctoberFeed()) return false;
    if (Version < 12 && Fit.UsesAdditionalUltraFeed()) return false;
    if (Version < 11 && (Fit.OffersAmmo(Armory::EAmmo::StreakSRM) || Fit.OffersAmmo(Armory::EAmmo::ClanStreakSRM))) return false;
    if (Version < 10 && Fit.OffersAmmo(Armory::EAmmo::AC2)) return false;
    if (Version < 8 && (Version == 7) != Fit.OffersAmmo(Armory::EAmmo::MachineGunHalf)) return false;
    Groups = {};
    const int Rating = int(Bytes[3]) * 5;
    auto Type = static_cast<Armory::EEngineType>(Bytes[2]);
    if (Version < 5)
    {
        if (Bytes[2] > 2) return false;
        if (!Fit.CanInstallEngine({Type, Rating})) Type = Fit.LegacyXlrEngineType();
    }
    else if (Type == Armory::EEngineType::XLR) Type = Fit.LegacyXlrEngineType();
    if (!Fit.SetEngine({Type, Rating})) return false;
    int At = HeaderSize;
    for (auto Region : Armory::FittingSections)
    {
        auto Pod = static_cast<Armory::EPreset>(Bytes[At++]);
        if (Fit.HasPods(Region) && !Fit.SetPreset(Region, Pod)) return false;
    }
    for (auto Region : MechChassis::AllRegions)
    {
        if (!Fit.SetArmor(Region, Bytes[At], Bytes[At+1])) return false;
        At += 2;
    }
    for (int Mount = 0; Mount < Slots; ++Mount)
    {
        const int Slot = Bytes[At++];
        if (Slot && Slot != 255 && Slot > WeaponCount) return false;
        const char* Id = Slot == 255 ? "AMS" : Slot ? Armory::LiveWeapons[Slot-1]->Id : nullptr;
        if (!Fit.SetWeapon(Mount,Id)) return false;
        Groups.Members[Mount] = Bytes[At++];
        if (Groups.Members[Mount] >= TimberWolf::AlphaBit) return false;
    }
    Groups.Chained = Bytes[At++];
    if (Groups.Chained >= TimberWolf::AlphaBit) return false;
    for (int I = 0; I < AmmoFamilies; ++I)
    {
        const auto Kind = Armory::AmmoTypes[I];
        const bool Custom = Bytes[At++] != 0;
        Armory::FAmmoBins Bins{};
        for (auto& N : Bins) N = Bytes[At++];
        if (Custom && !Fit.SetAmmoLayout(Kind,Bins)) return false;
    }
    int Sinks = Fit.GetSinkCount();
    if (Version >= 4)
    {
        const uint8 Upgrades = Bytes[At++];
        const auto Material = static_cast<Armory::EArmorMaterial>(Upgrades & 3u);
        const bool bEndo = (Upgrades & 4u) != 0, bDoubles = (Upgrades & 8u) != 0;
        Sinks = Bytes[At++];
        if (Upgrades & ~15u) return false;
        if (Fit.HasChassisUpgrades())
        {
            if (!Fit.SetArmorMaterial(Material) || !Fit.SetEndo(bEndo) || !Fit.SetDoubleSinks(bDoubles) || (Version < 15 && !Fit.SetSinkCount(Sinks))) return false;
        }
        else if (Material != Fit.GetArmorMaterial() || bEndo != Fit.UsesEndo() ||
            bDoubles != Fit.UsesDoubleSinks() || (Version < 15 && Sinks != Fit.GetSinkCount())) return false;
    }
    if (Version >= 8)
    {
        Armory::FRegionSlots Layout{};
        for (const auto Region : Armory::JetSections)
            Layout[MechChassis::ToIndex(Region)] = Bytes[At++];
        if (!Fit.SetJumpJetLayout(Layout)) return false;
    }
    if (Version >= 13)
    {
        const uint8 Build = Bytes[At++];
        if (Build >= uint8(DragonSlayer::ETimberBuild::Count)) return false;
        if (TimberBuild) *TimberBuild = Build;
    }
    if (Version >= 15)
    {
        Armory::FRegionSlots External{};
        for (auto& Count : External) Count = Bytes[At++];
        if (!Fit.SetSinkLayout(External, Sinks - Fit.GetEngine().IntegralSinks() - Armory::JetTotal(External))) return false;
    }
    auto FittedGroups = TimberWolf::FGroupSetup::ForLoadout(Fit);
    FittedGroups.Members = Groups.Members;
    FittedGroups.Chained = Groups.Chained;
    Groups = FittedGroups;
    return Fit.IsDeployable();
}
}
