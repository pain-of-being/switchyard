#pragma once

#include "MechLoadout.h"
#include "ClassicMechEfficiencies.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace TimberWolf
{
enum class EWeapon { ERLarge, ERMedium, MediumPulse, MachineGun, LRM20, PPC, ISGauss, SRM6, ISMediumPulse, LargePulseIS, LargePulseClan, ClanGauss, AC5, ISMedium, ISLarge, ISLRM10,
    AC10, ISLRM15, ISSmall, ClanERSmall, AC20, SRM4, ISMachineGun, ISERMedium, ISERLarge, ISERPPC, ISLB10X, ISUltraAC5,
    ISSmallPulse, ISERSmallLaser, ClanSmallPulse, ClanERMicro, ClanHeavySmall, HeavyMediumLaser, ClanHeavyLarge, ISLRM20, ISLRM5, ISSRM2, ClanLRM5, ClanLRM10, ClanLRM15, ClanSRM2, ClanSRM4, ClanSRM6, ERPPC, LightPPC, HeavyPPC, SnubPPC, AC2, StreakSRM2, StreakSRM4, StreakSRM6, ClanStreakSRM2, ClanStreakSRM4, ClanStreakSRM6, ISUltraAC2, ISUltraAC10, ISUltraAC20, ClanUltraAC2, ClanUltraAC5, UltraAutoCannon10, ClanUltraAC20,
    NarcBeacon, TAG, SRM4Artemis, SRM6Artemis, LRM5Artemis, LRM10Artemis,
    LRM15Artemis, LRM20Artemis, LBXAutoCannon2, RotaryAutoCannon2, RotaryAutoCannon5, HeavyMachineGun,
    MRM40, ClanLBXAutoCannon2, ClanLBXAutoCannon5, ClanLBXAutoCannon10, ClanLBXAutoCannon20, ClanLRM5Artemis,
    ClanLRM10Artemis, ClanLRM15Artemis, ClanLRM20Artemis, ClanSRM4Artemis, ClanSRM6Artemis, ClanNarcBeacon,
    ClanTAG, ClanLightMachineGun, ClanHeavyMachineGun, ClanATM6, ClanATM9, ClanATM12 };
using EHardpointType = Armory::EMount;

constexpr const Armory::FWeaponDefinition& WeaponDefinition(EWeapon Weapon)
{
    return *Armory::LiveWeapons[static_cast<std::size_t>(Weapon)];
}

// Either machine gun: a held stream of hitscan rounds from the shared feed.
constexpr bool IsMachineGun(EWeapon Weapon)
{
    return WeaponDefinition(Weapon).Delivery == Armory::EDelivery::Stream;
}

constexpr bool UsesSRMAmmo(std::optional<EWeapon> Weapon)
{
    return Weapon && Armory::SameId(WeaponDefinition(*Weapon).Ammo, Armory::ISSRM6.Ammo);
}

constexpr bool IsGuidedRack(std::optional<EWeapon> Weapon)
{
    return Weapon && WeaponDefinition(*Weapon).Missile.bGuided;
}

// Streak seekers choose a body location, but the physical contact decides which plate takes damage.
inline constexpr std::array<MechChassis::ERegion, 7> StreakRegions = {
    MechChassis::ERegion::Hull, MechChassis::ERegion::LeftTorso, MechChassis::ERegion::RightTorso,
    MechChassis::ERegion::LeftArm, MechChassis::ERegion::RightArm, MechChassis::ERegion::LeftLeg, MechChassis::ERegion::RightLeg};

struct FWeaponSpec
{
    EWeapon Type;
    EHardpointType Category;
    const char* Name;
    const char* Mounts;    // Socket locations of the stock fit.
    double Damage;         // Full burn, one bullet, or one missile.
    double Heat;           // Unmodified heat for a complete firing cycle.
    double Cooldown;       // Installed recycle after the burn or final volley; for MGs, the interval between rounds.
    double Burn;
    double OptimalMeters;
    double MaxMeters;
    double MinFullDamageMeters = 0.;

    constexpr double InstalledHeat() const { return Heat; }
};

constexpr FWeaponSpec InstalledSpec(EWeapon Type, const char* StockLocations)
{
    const auto& Def = WeaponDefinition(Type);
    const double Recycle = Def.Delivery == Armory::EDelivery::Stream ?
        Def.CycleSeconds() : Def.Cooldown * (1. - ClassicEfficiency::FastFire);
    const double FullFrom = Def.Range.Count > 1 && Def.Range.Points[0].Scale < 1. ? Def.Range.Points[1].Meters : 0.;
    return {Type, Def.Mount, Def.Name, StockLocations, Def.Damage, Def.Heat, Recycle, Def.Beam.Burn,
        Def.Range.Optimal(), Def.Range.Max(), FullFrom};
}

inline constexpr std::array<FWeaponSpec, Armory::LiveWeapons.size()> Weapons = {{
    InstalledSpec(EWeapon::ERLarge, "LA RA"), InstalledSpec(EWeapon::ERMedium, "LA RA"),
    InstalledSpec(EWeapon::MediumPulse, "LT"), InstalledSpec(EWeapon::MachineGun, "CT RT"),
    InstalledSpec(EWeapon::LRM20, "LT RT"), InstalledSpec(EWeapon::PPC, "LA"),
    InstalledSpec(EWeapon::ISGauss, "RA"), InstalledSpec(EWeapon::SRM6, "LT"), InstalledSpec(EWeapon::ISMediumPulse, "RT RT"),
    InstalledSpec(EWeapon::LargePulseIS, "ENERGY"), InstalledSpec(EWeapon::LargePulseClan, "ENERGY"), InstalledSpec(EWeapon::ClanGauss, "BALLISTIC"),
    InstalledSpec(EWeapon::AC5, "RA"), InstalledSpec(EWeapon::ISMedium, "LA RA"),
    InstalledSpec(EWeapon::ISLarge, "LT RT"), InstalledSpec(EWeapon::ISLRM10, "LA RA"),
    InstalledSpec(EWeapon::AC10, "RA"), InstalledSpec(EWeapon::ISLRM15, "LA RA"), InstalledSpec(EWeapon::ISSmall, "LA RA"),
    InstalledSpec(EWeapon::ClanERSmall, "CT"), InstalledSpec(EWeapon::AC20, "LA"), InstalledSpec(EWeapon::SRM4, "CT H"),
    InstalledSpec(EWeapon::ISMachineGun, "BALLISTIC"), InstalledSpec(EWeapon::ISERMedium, "ENERGY"), InstalledSpec(EWeapon::ISERLarge, "ENERGY"),
    InstalledSpec(EWeapon::ISERPPC, "ENERGY"), InstalledSpec(EWeapon::ISLB10X, "BALLISTIC"), InstalledSpec(EWeapon::ISUltraAC5, "BALLISTIC"),
    InstalledSpec(EWeapon::ISSmallPulse, "ENERGY"),
    InstalledSpec(EWeapon::ISERSmallLaser, "ENERGY"),
    InstalledSpec(EWeapon::ClanSmallPulse, "ENERGY"),
    InstalledSpec(EWeapon::ClanERMicro, "ENERGY"),
    InstalledSpec(EWeapon::ClanHeavySmall, "ENERGY"),
    InstalledSpec(EWeapon::HeavyMediumLaser, "ENERGY"),
    InstalledSpec(EWeapon::ClanHeavyLarge, "ENERGY"),
    InstalledSpec(EWeapon::ISLRM20, "MISSILE"),
    InstalledSpec(EWeapon::ISLRM5, "MISSILE"),
    InstalledSpec(EWeapon::ISSRM2, "MISSILE"),
    InstalledSpec(EWeapon::ClanLRM5, "MISSILE"),
    InstalledSpec(EWeapon::ClanLRM10, "MISSILE"),
    InstalledSpec(EWeapon::ClanLRM15, "MISSILE"),
    InstalledSpec(EWeapon::ClanSRM2, "MISSILE"),
    InstalledSpec(EWeapon::ClanSRM4, "MISSILE"),
    InstalledSpec(EWeapon::ClanSRM6, "MISSILE"),
    InstalledSpec(EWeapon::ERPPC, "ENERGY"),
    InstalledSpec(EWeapon::LightPPC, "ENERGY"),
    InstalledSpec(EWeapon::HeavyPPC, "ENERGY"),
    InstalledSpec(EWeapon::SnubPPC, "ENERGY"),
    InstalledSpec(EWeapon::AC2, "BALLISTIC"),
    InstalledSpec(EWeapon::StreakSRM2, "MISSILE"),
    InstalledSpec(EWeapon::StreakSRM4, "MISSILE"),
    InstalledSpec(EWeapon::StreakSRM6, "MISSILE"),
    InstalledSpec(EWeapon::ClanStreakSRM2, "MISSILE"),
    InstalledSpec(EWeapon::ClanStreakSRM4, "MISSILE"),
    InstalledSpec(EWeapon::ClanStreakSRM6, "MISSILE"),
    InstalledSpec(EWeapon::ISUltraAC2, "BALLISTIC"),
    InstalledSpec(EWeapon::ISUltraAC10, "BALLISTIC"),
    InstalledSpec(EWeapon::ISUltraAC20, "BALLISTIC"),
    InstalledSpec(EWeapon::ClanUltraAC2, "BALLISTIC"),
    InstalledSpec(EWeapon::ClanUltraAC5, "BALLISTIC"),
    InstalledSpec(EWeapon::UltraAutoCannon10, "BALLISTIC"),
    InstalledSpec(EWeapon::ClanUltraAC20, "BALLISTIC"),
    InstalledSpec(EWeapon::NarcBeacon, "MISSILE"), InstalledSpec(EWeapon::TAG, "ENERGY"),
    InstalledSpec(EWeapon::SRM4Artemis, "MISSILE"), InstalledSpec(EWeapon::SRM6Artemis, "MISSILE"),
    InstalledSpec(EWeapon::LRM5Artemis, "MISSILE"), InstalledSpec(EWeapon::LRM10Artemis, "MISSILE"),
    InstalledSpec(EWeapon::LRM15Artemis, "MISSILE"), InstalledSpec(EWeapon::LRM20Artemis, "MISSILE"),
    InstalledSpec(EWeapon::LBXAutoCannon2, "BALLISTIC"), InstalledSpec(EWeapon::RotaryAutoCannon2, "BALLISTIC"),
    InstalledSpec(EWeapon::RotaryAutoCannon5, "BALLISTIC"), InstalledSpec(EWeapon::HeavyMachineGun, "BALLISTIC"),
    InstalledSpec(EWeapon::MRM40, "MISSILE"), InstalledSpec(EWeapon::ClanLBXAutoCannon2, "BALLISTIC"),
    InstalledSpec(EWeapon::ClanLBXAutoCannon5, "BALLISTIC"), InstalledSpec(EWeapon::ClanLBXAutoCannon10, "BALLISTIC"),
    InstalledSpec(EWeapon::ClanLBXAutoCannon20, "BALLISTIC"), InstalledSpec(EWeapon::ClanLRM5Artemis, "MISSILE"),
    InstalledSpec(EWeapon::ClanLRM10Artemis, "MISSILE"), InstalledSpec(EWeapon::ClanLRM15Artemis, "MISSILE"),
    InstalledSpec(EWeapon::ClanLRM20Artemis, "MISSILE"), InstalledSpec(EWeapon::ClanSRM4Artemis, "MISSILE"),
    InstalledSpec(EWeapon::ClanSRM6Artemis, "MISSILE"), InstalledSpec(EWeapon::ClanNarcBeacon, "MISSILE"),
    InstalledSpec(EWeapon::ClanTAG, "ENERGY"), InstalledSpec(EWeapon::ClanLightMachineGun, "BALLISTIC"),
    InstalledSpec(EWeapon::ClanHeavyMachineGun, "BALLISTIC"), InstalledSpec(EWeapon::ClanATM6, "MISSILE"),
    InstalledSpec(EWeapon::ClanATM9, "MISSILE"), InstalledSpec(EWeapon::ClanATM12, "MISSILE")
}};

struct FHardpoint
{
    std::optional<EWeapon> StockWeapon;
    MechChassis::ERegion Region;
    const char* Socket;
    constexpr int Group() const { return StockWeapon ? static_cast<int>(*StockWeapon) + 1 : 0; }
};

using MechChassis::ERegion;
inline constexpr std::array<FHardpoint, Armory::SocketCount> Hardpoints = {{
    {EWeapon::ERLarge,     ERegion::LeftArm,    "Muzzle_LA_ERLarge"},
    {EWeapon::ERLarge,     ERegion::RightArm,   "Muzzle_RA_ERLarge"},
    {EWeapon::ERMedium,    ERegion::LeftArm,    "Muzzle_LA_ERMedium"},
    {EWeapon::ERMedium,    ERegion::RightArm,   "Muzzle_RA_ERMedium"},
    {EWeapon::MediumPulse, ERegion::LeftTorso,  "Muzzle_LT_Pulse"},
    {EWeapon::MachineGun,  ERegion::Hull,       "Muzzle_CT_MG"},
    {EWeapon::MachineGun,  ERegion::RightTorso, "Muzzle_RT_MG"},
    {EWeapon::LRM20,       ERegion::LeftTorso,  "Muzzle_LT_LRM20"},
    {EWeapon::LRM20,       ERegion::RightTorso, "Muzzle_RT_LRM20"},
    {std::nullopt,         ERegion::LeftTorso,  "Muzzle_LT_3"},
    {std::nullopt,         ERegion::LeftTorso,  "Muzzle_LT_4"},
    {std::nullopt,         ERegion::RightTorso, "Muzzle_RT_3"},
    {std::nullopt,         ERegion::RightTorso, "Muzzle_RT_4"},
    {std::nullopt,         ERegion::RightTorso, "Muzzle_RT_5"},
    {std::nullopt,         ERegion::LeftArm,    "Muzzle_LA_3"},
    {std::nullopt,         ERegion::RightArm,   "Muzzle_RA_3"},
    {std::nullopt,         ERegion::Hull,       "Muzzle_CT_2"},
    // Additional component names remain stable across chassis swaps. The fit supplies their body regions.
    {std::nullopt, ERegion::Hull, "Port_17"},
    {std::nullopt, ERegion::Hull, "Port_18"},
    {std::nullopt, ERegion::Hull, "Port_19"},
    {std::nullopt, ERegion::Hull, "Port_20"},
    {std::nullopt, ERegion::Hull, "Port_21"},
    {std::nullopt, ERegion::Hull, "Port_22"},
    {std::nullopt, ERegion::Hull, "Port_23"},
    {std::nullopt, ERegion::Hull, "Port_24"},
    {std::nullopt, ERegion::Hull, "Port_25"},
    {std::nullopt, ERegion::Hull, "Port_26"},
    {std::nullopt, ERegion::Hull, "Port_27"},
    {std::nullopt, ERegion::Hull, "Port_28"},
    {std::nullopt, ERegion::Hull, "Port_29"},
    {std::nullopt, ERegion::Hull, "Port_30"},
    {std::nullopt, ERegion::Hull, "Port_31"}
}};

// Selectable family/count layouts and geometry must agree about the identity of every physical position.
constexpr bool StockWeaponsFit()
{
    for (int I = 0; I < static_cast<int>(Hardpoints.size()); ++I)
    {
        const auto& Mount = Hardpoints[I];
        const int Stock = Armory::TimberWolfStock.WeaponIndex(I);
        if (Stock != (Mount.StockWeapon ? static_cast<int>(*Mount.StockWeapon) : -1)) return false;
        if (Mount.StockWeapon && !Armory::Accepts(Armory::TimberWolfStock.MountKind(I), WeaponDefinition(*Mount.StockWeapon).Mount))
            return false;
        if (I >= Armory::LegacySocketCount) continue;
        bool Found = false;
        for (int Local = 0; Local < Armory::MountCount(Mount.Region); ++Local)
            if (Armory::MountIndex(Mount.Region, Local) == I) Found = true;
        if (!Found) return false;
    }
    return true;
}
static_assert(StockWeaponsFit(), "Stock fit and physical socket indices must agree");

inline constexpr int StockMGAmmo = Armory::RoundsPerBin(Armory::EAmmo::MachineGun);
inline constexpr int StockLRMPerBin = Armory::RoundsPerBin(Armory::EAmmo::LRM);
inline constexpr int StockLRMAmmo = 2 * StockLRMPerBin;
// Legacy Heat Containment applies to the chassis' base 30 heat units.
inline constexpr double ChassisHeatCapacity = 30. * (1. + ClassicEfficiency::HeatContainment);
struct FHeatSinkPerformance
{
    int Count;
    double Capacity;
    double CoolingPerSecond;
};

constexpr FHeatSinkPerformance SinkPerformance(const MechChassis::FChassisDefinition& Fit, int External, bool EngineSideLost)
{
    // Losing a side halves engine cooling and the capacity supplied by integral sinks.
    // Surviving external sinks keep their own performance.
    const double EngineEfficiency = EngineSideLost ? .5 : 1.;
    const int InEngine = Fit.IntegralSinks + Fit.EngineMountedSinks;
    const bool ClanDouble = Fit.bClanSinkTechnology && !Fit.bSingleHeatSinks;
    const double IntegralCapacity = Fit.bSingleHeatSinks ? 1.2 : ClanDouble ? 2. : 1.5;
    const double OtherCapacity = ClanDouble ? .5 : IntegralCapacity;
    const double EngineCooling = Fit.bSingleHeatSinks ? .12 : .20;
    const double ExternalCooling = Fit.bSingleHeatSinks ? .12 : ClanDouble ? .20 : .15;
    const double Capacity = ChassisHeatCapacity + Fit.IntegralSinks * IntegralCapacity * EngineEfficiency +
        (Fit.EngineMountedSinks + External) * OtherCapacity;
    const double Cooling = InEngine * EngineCooling * EngineEfficiency + External * ExternalCooling;
    return {InEngine + External, Capacity, Cooling * (1. + ClassicEfficiency::CoolRun)};
}

constexpr FHeatSinkPerformance StockHeatSinks(bool LeftArmAttached = true, bool RightArmAttached = true, bool EngineSideLost = false)
{
    const int External = static_cast<int>(LeftArmAttached) + static_cast<int>(RightArmAttached);
    return SinkPerformance(MechChassis::DefaultChassis, External, EngineSideLost);
}

inline FHeatSinkPerformance HeatSinksFor(const MechChassis::FChassisDamageModel& Damage)
{
    const bool LeftLost = Damage.IsDisabled(ERegion::LeftTorso);
    const bool RightLost = Damage.IsDisabled(ERegion::RightTorso);
    const auto& Fit = Damage.Definition();
    const bool SideMounted = MechChassis::HasSideMountedEngine(Fit.Engine);
    if (Damage.IsDisabled(ERegion::Hull) || (SideMounted && LeftLost && RightLost)) return {0, ChassisHeatCapacity, 0.};
    int External = 0;
    for (const auto Part : MechChassis::AllRegions)
        if (!Damage.IsDisabled(Part)) External += Fit.ExternalSinks[MechChassis::ToIndex(Part)];
    return SinkPerformance(Fit, External, SideMounted && (LeftLost || RightLost));
}

inline constexpr double HeatCapacity = StockHeatSinks().Capacity;
inline constexpr double CoolingPerSecond = StockHeatSinks().CoolingPerSecond;
inline constexpr double MachineGunSpread = WeaponDefinition(EWeapon::MachineGun).Stream.SpreadDegrees;
inline constexpr auto LRMRack = WeaponDefinition(EWeapon::LRM20).Missile;
inline constexpr double DirectLRMSpread = LRMRack.DirectSpreadDegrees;
inline constexpr double IndirectLRMSpread = LRMRack.SpreadDegrees;
inline constexpr double IndirectLRMMetersPerSecond = LRMRack.MetersPerSecond;
inline constexpr double DirectLRMMetersPerSecond = IndirectLRMMetersPerSecond * LRMRack.DirectSpeedScale;
inline constexpr double VolleyDelay = LRMRack.VolleyDelay;
inline constexpr int MissilesPerVolley = LRMRack.VolleySize;
inline constexpr int RackSize = LRMRack.Salvo;

// Each mount walks its own Halton sequence. Both coordinates cover [0,1) without a random roll.
// A shot from another mount cannot change where the next round or missile goes.
struct FMountDispersion
{
    struct FSample { double U, V; };
    std::array<std::uint32_t, Hardpoints.size()> Shots{};

    FSample Next(std::size_t Mount)
    {
        const auto Index = 1u + static_cast<std::uint32_t>(31 * Mount) + Shots[Mount]++;
        return {RadicalInverse(Index, 2), RadicalInverse(Index, 3)};
    }

private:
    static double RadicalInverse(std::uint32_t Index, std::uint32_t Base)
    {
        double Value = 0., Place = 1. / Base;
        while (Index > 0)
        {
            Value += (Index % Base) * Place;
            Index /= Base;
            Place /= Base;
        }
        return Value;
    }
};

constexpr double DamageFraction(const FWeaponSpec& Spec, double Meters)
{
    return WeaponDefinition(Spec.Type).Range.At(Meters);
}

// Preserve the original right-then-left torso feed order. Other bins are tapped only after those.
inline constexpr std::array<ERegion, 8> AmmoFeedOrder = {ERegion::RightTorso, ERegion::LeftTorso, ERegion::Hull,
    ERegion::RightArm, ERegion::LeftArm, ERegion::RightLeg, ERegion::LeftLeg, ERegion::Cockpit};

struct FSectionRounds
{
    std::array<int, MechChassis::RegionCount> BySection{};
    int& operator[](ERegion Section) { return BySection[MechChassis::ToIndex(Section)]; }
    int operator[](ERegion Section) const { return BySection[MechChassis::ToIndex(Section)]; }

    int Total() const
    {
        int Count = 0;
        for (int Rounds : BySection) Count += Rounds;
        return Count;
    }

    int Take(int Requested, FSectionRounds* Reservation = nullptr)
    {
        if (Requested <= 0) return 0;
        int Left = Requested;
        for (const auto Section : AmmoFeedOrder)
        {
            if (!Left) break;
            int& Available = (*this)[Section];
            const int Taken = std::min(Available, Left);
            Available -= Taken;
            Left -= Taken;
            if (Reservation) (*Reservation)[Section] += Taken;
        }
        return Requested - Left;
    }
};

struct FCycle
{
    double LastStart = -1.;
    double ReadyAt = 0.;
    double CycleLength = 0.;
    double BurnLeft = 0.;
    double NextVolley = 0.;
    double LastEmission = -100.;
    int MissilesLeft = 0;
    double ChargeStart = -1.;
    bool bAtFullCharge = false;
    bool bWaitForRelease = false;
    bool bUsedExtraShot = false;
    double JamProgress = 0.;
    double RotarySpin = 0.;
    double RotaryHeat = 0.;
    int ShellsLeft = 0;
    double NextShell = 0.;
    bool bLastShotEmptiedFeed = false;
    FSectionRounds ReservedMissiles;
};

struct FEmission
{
    int Starts = 0;
    bool bCharge = false, bHold = false, bCancel = false;
    int Rounds = 0;
    int Missiles = 0;
    // A long render frame can contain several 120 Hz releases from the same barrel.
    std::vector<double> BurstReleaseTimes;
    double RoundTime(int Round, double LastEmission) const
    {
        return BurstReleaseTimes.empty() ? LastEmission : BurstReleaseTimes[Round];
    }
    double BeamDamage = 0.;
    bool bSpentLastRound = false; // This mount consumed the final round in its shared autocannon feed.
};

using FEmissions = std::array<FEmission, Hardpoints.size()>;
using FOnlineMounts = std::array<bool, Hardpoints.size()>;

// Six editable weapon groups. Held and queued trigger masks use bit (Group - 1) for each group
// and AlphaBit for alpha strike.
inline constexpr int GroupCount = 6;
inline constexpr unsigned AlphaBit = 1u << GroupCount;
// While a chain-fire group is held, it starts its next ready member at most this often.
inline constexpr double ChainDelay = 0.5;

inline constexpr double VolleyHeatWindow = .5;
inline constexpr int GaussChargeLimit = 2;
static_assert([]
{
    for (const auto& Spec : Weapons)
        if (WeaponDefinition(Spec.Type).HeatScale.ClassicVolley != Armory::EClassicVolley::Unrestricted &&
            Spec.Burn + Spec.Cooldown < VolleyHeatWindow) return false;
    return true;
}(), "A volley-limited mount must finish the heat window before it can fire again");

constexpr int ClassicVolleyLimit(Armory::EClassicVolley Family)
{
    using FamilyType = Armory::EClassicVolley;
    switch (Family)
    {
        case FamilyType::ClanERLarge:
        case FamilyType::PPC: return 2;
        case FamilyType::ISLarge: return 3;
        case FamilyType::Medium: return 6;
        default: return 0;
    }
}

// Collect all starts at this instant before pricing them so moving a weapon to a different
// hardpoint cannot change the heat. Earlier starts still in the window have already been charged.
struct FClassicVolleyHeat
{
    struct FFamily
    {
        int Earlier = 0, New = 0;
        double HighestHeat = 0., HighestMultiplier = 0.;
    };
    std::array<FFamily, static_cast<std::size_t>(Armory::EClassicVolley::Count)> Families{};

    void Count(const Armory::FWeaponDefinition& Weapon, bool NewStart)
    {
        if (Weapon.HeatScale.ClassicVolley == Armory::EClassicVolley::Unrestricted) return;
        auto& Family = Families[static_cast<std::size_t>(Weapon.HeatScale.ClassicVolley)];
        if (NewStart) ++Family.New;
        else ++Family.Earlier;
        Family.HighestHeat = std::max(Family.HighestHeat, Weapon.HeatScale.ReferenceHeat);
        Family.HighestMultiplier = std::max(Family.HighestMultiplier, Weapon.HeatScale.Penalty);
    }

    double ExtraHeat() const
    {
        constexpr std::array<double, 13> Weight = {0., 0., .08, .18, .30, .45, .60, .80, 1.10, 1.50, 2., 3., 5.};
        double Extra = 0.;
        for (std::size_t I = 0; I < Families.size(); ++I)
        {
            const auto& Family = Families[I];
            const int Limit = ClassicVolleyLimit(static_cast<Armory::EClassicVolley>(I));
            for (int N = std::max(Limit, Family.Earlier) + 1; N <= Family.Earlier + Family.New; ++N)
                Extra += Weight[std::min(static_cast<std::size_t>(N), Weight.size()-1)] * Family.HighestHeat * Family.HighestMultiplier;
        }
        return Extra;
    }
};

inline const char* MountLocation(ERegion Region)
{
    switch (Region)
    {
        case ERegion::Hull: return "CT";
        case ERegion::Cockpit: return "HD";
        case ERegion::LeftLeg: return "LL";
        case ERegion::RightLeg: return "RL";
        case ERegion::LeftTorso: return "LT";
        case ERegion::RightTorso: return "RT";
        case ERegion::LeftArm: return "LA";
        case ERegion::RightArm: return "RA";
        default: return "--";
    }
}

struct FGroupSetup
{
    // Bit (Group - 1) is set for every group the mount belongs to. A mount may be in several.
    std::array<std::uint8_t, Hardpoints.size()> Members{};
    unsigned Chained = 0;

    static FGroupSetup ForLoadout(const Armory::FLoadout& Fit)
    {
        FGroupSetup Setup;
        for (int Mount = 0; Mount < static_cast<int>(Hardpoints.size()); ++Mount)
        {
            const int Weapon = Fit.WeaponIndex(Mount);
            if (Weapon < 0) Setup.Occupied &= ~(1u << Mount);
            else if (const int Group = Fit.DefaultGroup(Mount); ValidGroup(Group))
                Setup.Members[Mount] = static_cast<std::uint8_t>(1u << (Group - 1));
        }
        return Setup;
    }

    static FGroupSetup Factory() { return ForLoadout(Armory::TimberWolfStock); }

    static bool ValidGroup(int Group) { return Group >= 1 && Group <= GroupCount; }
    static bool ValidMount(int Mount) { return Mount >= 0 && Mount < static_cast<int>(Hardpoints.size()); }

    bool Has(int Mount, int Group) const
    {
        return CanAssign(Mount) && ValidGroup(Group) && (Members[Mount] >> (Group - 1) & 1u);
    }

    void Toggle(int Mount, int Group)
    {
        if (CanAssign(Mount) && ValidGroup(Group)) Members[Mount] ^= static_cast<std::uint8_t>(1u << (Group - 1));
    }

    bool IsChained(int Group) const { return ValidGroup(Group) && (Chained >> (Group - 1) & 1u); }

    int Size(int Group) const
    {
        int Count = 0;
        for (int Mount = 0; Mount < static_cast<int>(Hardpoints.size()); ++Mount) Count += Has(Mount, Group);
        return Count;
    }

private:
    static_assert(Armory::SocketCount <= 32);
    std::uint32_t Occupied = UINT32_MAX;
    bool CanAssign(int Mount) const { return ValidMount(Mount) && (Occupied & (1u << Mount)); }
};

enum class EMountState { Offline, Empty, Shutdown, Firing, Recycling, Ready };

struct FMountReadout
{
    EMountState State = EMountState::Ready;
    double Cooldown = 0.;  // Remaining fraction of the current cycle, 1 at its start.
    int Ammo = -1;         // Shared bin for ammunition weapons, -1 for energy.
};

class FArsenal
{
public:
    FArsenal() { Rearm(); }
    std::array<FCycle, Hardpoints.size()> Cycles{};
    double Time = 0.;
    double Heat = 0.;
    FSectionRounds MGRounds, LRMRounds, AMSRounds, GaussRounds, SRMRounds, ClanGaussRounds, AC5Rounds, AC10Rounds, AC20Rounds, LB10XRounds, UltraAC5Rounds, AC2Rounds, StreakRounds, ClanStreakRounds;
    std::array<FSectionRounds, Armory::AdditionalUltraFeeds.size()> AdditionalUltraRounds{};
    std::array<FSectionRounds, Armory::OctoberPoolCount> OctoberRounds{};
    bool Shutdown = false;
    FGroupSetup Groups = FGroupSetup::Factory();
    std::array<int, GroupCount> ChainNext{};
    std::array<double, GroupCount> ChainReadyAt{};

    void QueueGroups(unsigned Mask) { Queued |= Mask & ((1u << GroupCount) - 1u); }

    void QueueGroup(int Group)
    {
        if (FGroupSetup::ValidGroup(Group)) QueueGroups(1u << (Group - 1));
    }

    void QueueAlpha() { Queued |= AlphaBit; }
    unsigned QueuedGroups() const { return Queued; }

    const Armory::FLoadout& GetLoadout() const { return Loadout; }

    std::optional<EWeapon> MountedWeapon(int Mount) const
    {
        const int Weapon = Loadout.WeaponIndex(Mount);
        if (Weapon < 0) return std::nullopt;
        return static_cast<EWeapon>(Weapon);
    }

    bool SetLoadout(const Armory::FLoadout& Fit)
    {
        if (!Fit.IsValid()) return false;
        auto Updated = FGroupSetup::ForLoadout(Fit);
        if (Fit.SameChassis(Loadout))
        {
            Updated.Chained = Groups.Chained;
            for (int Mount = 0; Mount < static_cast<int>(Hardpoints.size()); ++Mount)
            {
                const int Weapon = Fit.WeaponIndex(Mount);
                if (Weapon >= 0 && Weapon == Loadout.WeaponIndex(Mount))
                    Updated.Members[Mount] = Groups.Members[Mount];
            }
        }
        Loadout = Fit;
        Groups = Updated;
        Rearm();
        return true;
    }

    void ResetGroups()
    {
        Groups = FGroupSetup::ForLoadout(Loadout);
        ChainNext = {};
        ChainReadyAt = {};
    }

    // A repair retains the pilot's fit and group assignments and refills its installed bins.
    void Rearm()
    {
        StreakLockRange = -1.;
        for (const auto Section : MechChassis::AllRegions)
        {
            MGRounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::MachineGun) * Loadout.BinCapacity(Armory::EAmmo::MachineGun) +
                Loadout.AmmoBins(Section, Armory::EAmmo::MachineGunHalf) * Loadout.BinCapacity(Armory::EAmmo::MachineGunHalf);
            LRMRounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::LRM) * Loadout.BinCapacity(Armory::EAmmo::LRM);
            AMSRounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::AMS) * Loadout.BinCapacity(Armory::EAmmo::AMS);
            GaussRounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::Gauss) * Loadout.BinCapacity(Armory::EAmmo::Gauss);
            ClanGaussRounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::ClanGauss) * Loadout.BinCapacity(Armory::EAmmo::ClanGauss);
            AC5Rounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::AC5) * Loadout.BinCapacity(Armory::EAmmo::AC5);
            AC10Rounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::AC10) * Loadout.BinCapacity(Armory::EAmmo::AC10);
            StreakRounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::StreakSRM) * Loadout.BinCapacity(Armory::EAmmo::StreakSRM);
            ClanStreakRounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::ClanStreakSRM) * Loadout.BinCapacity(Armory::EAmmo::ClanStreakSRM);
            for (auto& Pool : OctoberRounds) Pool[Section] = 0;
            for (const auto& Bin : Armory::OctoberBins)
                OctoberRounds[Bin.Pool][Section] += Loadout.AmmoBins(Section, Bin.Kind) * Loadout.BinCapacity(Bin.Kind);
            for (std::size_t I = 0; I < AdditionalUltraRounds.size(); ++I)
            {
                const auto Feed = Armory::AdditionalUltraFeeds[I];
                AdditionalUltraRounds[I][Section] = Loadout.AmmoBins(Section, Feed) * Loadout.BinCapacity(Feed);
                if (Feed == Armory::EAmmo::ClanUltraAC5)
                    AdditionalUltraRounds[I][Section] += Loadout.AmmoBins(Section, Armory::EAmmo::ClanUltraAC5Half) * Loadout.BinCapacity(Armory::EAmmo::ClanUltraAC5Half);
                if (Feed == Armory::EAmmo::ClanUltraAC10)
                    AdditionalUltraRounds[I][Section] += Loadout.AmmoBins(Section, Armory::EAmmo::ClanUltraAC10Half) * Loadout.BinCapacity(Armory::EAmmo::ClanUltraAC10Half);
            }
            AC2Rounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::AC2) * Loadout.BinCapacity(Armory::EAmmo::AC2);
            LB10XRounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::LB10X) * Loadout.BinCapacity(Armory::EAmmo::LB10X);
            UltraAC5Rounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::UltraAC5) * Loadout.BinCapacity(Armory::EAmmo::UltraAC5);
            AC20Rounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::AC20) * Loadout.BinCapacity(Armory::EAmmo::AC20);
            SRMRounds[Section] = Loadout.AmmoBins(Section, Armory::EAmmo::SRM) * Loadout.BinCapacity(Armory::EAmmo::SRM);
        }

        Time = Heat = Remainder = 0.;
        Shutdown = false;
        Queued = 0;
        Cycles = {};
        LostMounts = {};
        ChainNext = {};
        ChainReadyAt = {};
    }

    // Unlaunched rounds stay with their source bins. Disabling a launcher returns only surviving reservations.
    void LoseSection(ERegion Section)
    {
        if (MechChassis::ToIndex(Section) >= MechChassis::RegionCount) return;
        const ERegion Arm = Section == ERegion::RightTorso ? ERegion::RightArm :
            Section == ERegion::LeftTorso ? ERegion::LeftArm : Section;
        MGRounds[Section] = LRMRounds[Section] = AMSRounds[Section] = 0;
        MGRounds[Arm] = LRMRounds[Arm] = AMSRounds[Arm] = 0;
        GaussRounds[Arm] = GaussRounds[Section] = SRMRounds[Arm] = SRMRounds[Section] = 0;
        ClanGaussRounds[Arm] = ClanGaussRounds[Section] = 0;
        AC5Rounds[Arm] = AC5Rounds[Section] = 0;
        AC10Rounds[Arm] = AC10Rounds[Section] = 0;
        AC20Rounds[Arm] = AC20Rounds[Section] = 0;
        StreakRounds[Arm] = StreakRounds[Section] = ClanStreakRounds[Arm] = ClanStreakRounds[Section] = 0;
        for (auto& Bin : OctoberRounds) Bin[Arm] = Bin[Section] = 0;
        for (auto& Bin : AdditionalUltraRounds) Bin[Arm] = Bin[Section] = 0;
        AC2Rounds[Arm] = AC2Rounds[Section] = 0;
        LB10XRounds[Arm] = LB10XRounds[Section] = UltraAC5Rounds[Arm] = UltraAC5Rounds[Section] = 0;
        for (std::size_t I = 0; I < Hardpoints.size(); ++I)
        {
            auto& Cycle = Cycles[I];
            Cycle.MissilesLeft -= Cycle.ReservedMissiles[Section];
            Cycle.ReservedMissiles[Section] = 0;
            Cycle.MissilesLeft -= Cycle.ReservedMissiles[Arm];
            Cycle.ReservedMissiles[Arm] = 0;
            if (Loadout.RegionForMount(static_cast<int>(I)) == Section || Loadout.RegionForMount(static_cast<int>(I)) == Arm)
            {
                LostMounts[I] = true;
                Cycle.ShellsLeft = 0;
                Cycle.BurnLeft = 0.;
                ReturnReservedMissiles(Cycle, MountedWeapon(static_cast<int>(I)));
            }
        }
    }

    void ToggleChain(int Group)
    {
        if (!FGroupSetup::ValidGroup(Group)) return;
        Groups.Chained ^= 1u << (Group - 1);
        ChainNext[Group - 1] = 0;
        ChainReadyAt[Group - 1] = 0.;
    }

    // The next ready chain member. A fresh press can include a recycling Ultra.
    int NextInChain(int Group, const FOnlineMounts& Online, unsigned FreshPress = 0) const
    {
        if (!Groups.IsChained(Group)) return -1;
        constexpr int Count = static_cast<int>(Hardpoints.size());
        for (int Step = 0; Step < Count; ++Step)
        {
            const int Mount = (ChainNext[Group - 1] + Step) % Count;
            if (Groups.Has(Mount, Group) && CanStart(Mount, Online, FreshPress)) return Mount;
        }
        return -1;
    }

    bool CanStart(int Mount, const FOnlineMounts& Online, unsigned FreshPress = 0) const
    {
        const auto Weapon = MountedWeapon(Mount);
        if (!Weapon || !Online[Mount] || LostMounts[Mount]) return false;
        if (WeaponDefinition(*Weapon).Missile.bNeedsLock &&
            !(StreakLockRange >= 0. && StreakLockRange <= Weapons[static_cast<int>(*Weapon)].MaxMeters)) return false;
        const auto& Cycle = Cycles[Mount];
        if (Cycle.ShellsLeft) return false;
        if (Time + 1.e-9 < Cycle.ReadyAt)
        {
            const auto& Gun = WeaponDefinition(*Weapon).Projectile;
            if (!Gun.ExtraShots || Cycle.LastStart < 0. ||
                !(FreshPress & (Groups.Members[Mount] | AlphaBit)) || Cycle.bUsedExtraShot ||
                Time + 1.e-9 < Cycle.LastEmission + Gun.ShellDelay) return false;
        }
        return Ammo(*Weapon) != 0;
    }

    int RemainingAmmo(Armory::EAmmo Kind) const
    {
        if (const auto* Bin = Armory::OctoberBin(Kind)) return OctoberRounds[Bin->Pool].Total();
        switch (Kind)
        {
            default: break;
            case Armory::EAmmo::MachineGunHalf:
            case Armory::EAmmo::MachineGun: return MGRounds.Total();
            case Armory::EAmmo::LRM: return LRMRounds.Total();
            case Armory::EAmmo::AMS: return AMSRounds.Total();
            case Armory::EAmmo::Gauss: return GaussRounds.Total();
            case Armory::EAmmo::ClanGauss: return ClanGaussRounds.Total();
            case Armory::EAmmo::AC5: return AC5Rounds.Total();
            case Armory::EAmmo::AC10: return AC10Rounds.Total();
            case Armory::EAmmo::StreakSRM: return StreakRounds.Total();
            case Armory::EAmmo::ClanStreakSRM: return ClanStreakRounds.Total();
            case Armory::EAmmo::AC2: return AC2Rounds.Total();
            case Armory::EAmmo::LB10X: return LB10XRounds.Total();
            case Armory::EAmmo::ClanUltraAC5Half: return Ammo(EWeapon::ClanUltraAC5);
            case Armory::EAmmo::ClanUltraAC10Half: return Ammo(EWeapon::UltraAutoCannon10);
            case Armory::EAmmo::UltraAC2:
            case Armory::EAmmo::UltraAC10:
            case Armory::EAmmo::UltraAC20:
            case Armory::EAmmo::ClanUltraAC2:
            case Armory::EAmmo::ClanUltraAC5:
            case Armory::EAmmo::ClanUltraAC10:
            case Armory::EAmmo::ClanUltraAC20:
                return AdditionalUltraRounds[std::size_t(Kind) - std::size_t(Armory::AdditionalUltraFeeds.front())].Total();
            case Armory::EAmmo::UltraAC5: return UltraAC5Rounds.Total();
            case Armory::EAmmo::AC20: return AC20Rounds.Total();
            case Armory::EAmmo::SRM: return SRMRounds.Total();
        }
        return 0;
    }

    int Ammo(EWeapon Weapon) const
    {
        if (const int I = Armory::OctoberPool(WeaponDefinition(Weapon).Ammo); I >= 0) return OctoberRounds[I].Total();
        if (const int I = AdditionalUltraIndex(Weapon); I >= 0) return AdditionalUltraRounds[I].Total();
        if (IsMachineGun(Weapon)) return MGRounds.Total();
        if (Armory::SameId(WeaponDefinition(Weapon).Ammo, Armory::LRM20.Ammo)) return LRMRounds.Total();
        if (Armory::SameId(WeaponDefinition(Weapon).Ammo, Armory::StreakSRM2.Ammo)) return StreakRounds.Total();
        if (Armory::SameId(WeaponDefinition(Weapon).Ammo, Armory::ClanStreakSRM2.Ammo)) return ClanStreakRounds.Total();
        if (UsesSRMAmmo(Weapon)) return SRMRounds.Total();
        if (Weapon == EWeapon::ISGauss) return GaussRounds.Total();
        if (Weapon == EWeapon::ClanGauss) return ClanGaussRounds.Total();
        if (Weapon == EWeapon::AC5) return AC5Rounds.Total();
        if (Weapon == EWeapon::AC10) return AC10Rounds.Total();
        if (Weapon == EWeapon::AC2) return AC2Rounds.Total();
        if (Weapon == EWeapon::ISLB10X) return LB10XRounds.Total();
        if (Weapon == EWeapon::ISUltraAC5) return UltraAC5Rounds.Total();
        if (Weapon == EWeapon::AC20) return AC20Rounds.Total();
        return -1;
    }

    FMountReadout Readout(int Mount, bool Online) const
    {
        const auto Weapon = MountedWeapon(Mount);
        if (!Weapon) return {EMountState::Offline, 0., -1};
        const auto& Cycle = Cycles[Mount];
        FMountReadout Out;
        Out.Ammo = Ammo(*Weapon);
        if (Cycle.CycleLength > 0. && Cycle.ReadyAt > Time) Out.Cooldown = (Cycle.ReadyAt - Time) / Cycle.CycleLength;
        if (!Online || LostMounts[Mount]) Out.State = EMountState::Offline;
        else if (Cycle.BurnLeft > 0. || Cycle.MissilesLeft > 0 || Time - Cycle.LastEmission < 0.075) Out.State = EMountState::Firing;
        else if (Out.Ammo == 0) Out.State = EMountState::Empty;
        else if (Shutdown) Out.State = EMountState::Shutdown;
        else if (Out.Cooldown > 0.) Out.State = EMountState::Recycling;
        return Out;
    }

    // Held carries group bits and AlphaBit. With triggers disabled nothing new starts, but cooling,
    // beams, volleys and recycle timers keep running. An override stops heat from latching shutdown.
    FEmissions Advance(double Seconds, unsigned Held, const FOnlineMounts& Online,
        bool bTriggerEnabled = true, bool bOverrideShutdown = false, FHeatSinkPerformance Sinks = StockHeatSinks(),
        bool AllowNewCycles = true, double LockedRangeMeters = -1., const FOnlineMounts* ClearToFire = nullptr)
    {
        StreakLockRange = LockedRangeMeters;
        // Terrain can prevent a new shot without disabling the mount or interrupting a committed burst.
        // A held Gauss may still wind up behind cover.
        FOnlineMounts Eligible{};
        if (ClearToFire)
            for (std::size_t I = 0; I < Online.size(); ++I)
            {
                const auto Weapon = MountedWeapon(static_cast<int>(I));
                const bool Precharging = Weapon && WeaponDefinition(*Weapon).Projectile.Charge > 0. &&
                    (Held & (Groups.Members[I] | AlphaBit));
                Eligible[I] = Online[I] && ((*ClearToFire)[I] || Precharging);
            }
        FEmissions Emissions{};
        Remainder += Seconds;
        constexpr double Step = 1. / 120.;
        while (Remainder + 1.e-9 >= Step)
        {
            // A destroyed section can lower the threshold beneath the heat already in the reactor.
            if (!bOverrideShutdown && Heat >= Sinks.Capacity) Shutdown = true;
            Heat = std::max(0., Heat - Sinks.CoolingPerSecond * Step);
            if (Shutdown && Heat <= Sinks.Capacity * 0.8) Shutdown = false;
            const auto Fire = SelectStarts(bTriggerEnabled && !Shutdown && AllowNewCycles ? Held | Queued : 0u, ClearToFire ? Eligible : Online);
            bool StartedLimitedWeapon = false;
            for (std::size_t Index = 0; Index < Hardpoints.size(); ++Index)
            {
                const auto Weapon = MountedWeapon(static_cast<int>(Index));
                if (!Weapon) continue;
                auto& Cycle = Cycles[Index];
                if (!Online[Index] || LostMounts[Index])
                {
                    Cycle.RotarySpin = Cycle.RotaryHeat = 0.;
                    Cycle.ShellsLeft = 0;
                    Cycle.BurnLeft = 0.;
                    ReturnReservedMissiles(Cycle, Weapon);
                    if (Cycle.ChargeStart >= 0.) Emissions[Index].bCancel = true;
                    Cycle.ChargeStart = -1.;
                    continue;
                }
                const auto& Spec = Weapons[static_cast<std::size_t>(*Weapon)];
                auto& Out = Emissions[Index];
                if (const auto& Rotary = WeaponDefinition(*Weapon).Projectile; Rotary.SpinUp > 0.)
                {
                    const bool Pressed = bTriggerEnabled && !Shutdown && AllowNewCycles &&
                        (Held & (Groups.Members[Index] | AlphaBit));
                    Cycle.RotarySpin = std::clamp(Cycle.RotarySpin + (Pressed ? Step / Rotary.SpinUp : -Step / Rotary.SpinDown), 0., 1.);
                    if (Fire[Index] && Cycle.RotarySpin >= 1. - 1.e-9)
                    {
                        Start(Spec, Cycle, Out);
                        if (Cycle.LastEmission == Time && Cycle.RotaryHeat >= 1.)
                        {
                            Cycle.JamProgress += Rotary.JamChance;
                            if (Cycle.JamProgress >= 1.)
                            {
                                Cycle.ReadyAt = Time + Rotary.JamSeconds;
                                Cycle.JamProgress -= 1.;
                                Cycle.RotarySpin = Cycle.RotaryHeat = 0.;
                            }
                        }
                    }
                    const bool Firing = Pressed && (!ClearToFire || (*ClearToFire)[Index]) && Cycle.RotarySpin >= 1. - 1.e-9 && Ammo(*Weapon) > 0;
                    Cycle.RotaryHeat = std::clamp(Cycle.RotaryHeat + (Firing ? Step / Rotary.JamRamp : -Step / Rotary.JamCool), 0., 1.);
                }
                else if (WeaponDefinition(*Weapon).Projectile.Charge > 0.)
                {
                    const bool Pressed = (Held & (Groups.Members[Index] | AlphaBit)) != 0;
                    // Delay a mature release until the barrel clears. Normal charge expiry and power loss still cancel.
                    const bool WaitingForClear = ClearToFire && !(*ClearToFire)[Index] && Cycle.ChargeStart >= 0. &&
                        Time - Cycle.ChargeStart + 1.e-9 >= WeaponDefinition(*Weapon).Projectile.Charge;
                    AdvanceCharge(Spec, Cycle, Out, Fire[Index], Pressed, bTriggerEnabled && !Shutdown, WaitingForClear);
                }
                else if (Fire[Index])
                {
                    Start(Spec, Cycle, Out);
                    StartedLimitedWeapon |= Cycle.LastStart == Time &&
                        WeaponDefinition(*Weapon).HeatScale.ClassicVolley != Armory::EClassicVolley::Unrestricted;
                }
                if (Cycle.ShellsLeft && Time + 1.e-9 >= Cycle.NextShell)
                {
                    if (EmitCannonShell(Spec, Cycle, Out))
                    {
                        --Cycle.ShellsLeft;
                        Cycle.NextShell += WeaponDefinition(*Weapon).Projectile.ShellDelay;
                    }
                    else Cycle.ShellsLeft = 0;
                }
                if (Cycle.BurnLeft > 0.)
                {
                    const double Slice = std::min(Step, Cycle.BurnLeft);
                    const double Fraction = Slice / Spec.Burn;
                    Out.BeamDamage += Spec.Damage * Fraction;
                    Heat += Spec.InstalledHeat() * Fraction;
                    Cycle.BurnLeft -= Slice;
                    Cycle.LastEmission = Time;
                }
                if (Cycle.MissilesLeft && Time + 1.e-9 >= Cycle.NextVolley)
                {
                    const auto& Rack = WeaponDefinition(*Weapon).Missile;
                    const int Count = std::min(Rack.VolleySize, Cycle.MissilesLeft);
                    Out.Missiles += Count;
                    Heat += Spec.InstalledHeat() * Count / Rack.Salvo;
                    Cycle.ReservedMissiles.Take(Count);
                    Cycle.MissilesLeft -= Count;
                    Cycle.NextVolley += Rack.VolleyDelay;
                    Cycle.LastEmission = Time;
                }
            }
            if (StartedLimitedWeapon) Heat += VolleyHeatAtStart();
            if (!bOverrideShutdown && Heat >= Sinks.Capacity) Shutdown = true;
            Queued = 0;
            Time += Step;
            Remainder -= Step;
        }
        return Emissions;
    }

private:
    Armory::FLoadout Loadout = Armory::TimberWolfStock;
    unsigned Queued = 0;
    double Remainder = 0.;
    double StreakLockRange = -1.;
    FOnlineMounts LostMounts{};

    double VolleyHeatAtStart() const
    {
        FClassicVolleyHeat Volley;
        // All limited weapons recycle more slowly than this window, so each mount has at most one start in it.
        for (std::size_t I = 0; I < Cycles.size(); ++I)
        {
            const double Started = Cycles[I].LastStart;
            if (Time + 1.e-9 >= Started + VolleyHeatWindow) continue;
            const auto Weapon = MountedWeapon(static_cast<int>(I));
            if (Weapon) Volley.Count(WeaponDefinition(*Weapon), Started == Time);
        }
        return Volley.ExtraHeat();
    }

    static int AdditionalUltraIndex(EWeapon Weapon)
    {
        const int I = int(Weapon) - int(EWeapon::ISUltraAC2);
        return I >= 0 && I < int(Armory::AdditionalUltraFeeds.size()) ? I : -1;
    }

    FSectionRounds& MissileRounds(EWeapon Weapon)
    {
        if (const int I = Armory::OctoberPool(WeaponDefinition(Weapon).Ammo); I >= 0) return OctoberRounds[I];
        const auto& Def = WeaponDefinition(Weapon);
        if (Armory::SameId(Def.Ammo, Armory::StreakSRM2.Ammo)) return StreakRounds;
        if (Armory::SameId(Def.Ammo, Armory::ClanStreakSRM2.Ammo)) return ClanStreakRounds;
        return UsesSRMAmmo(Weapon) ? SRMRounds : LRMRounds;
    }

    void ReturnReservedMissiles(FCycle& Cycle, std::optional<EWeapon> Weapon)
    {
        if (!Cycle.MissilesLeft || !Weapon) return;
        auto& Rounds = MissileRounds(*Weapon);
        for (const auto Region : AmmoFeedOrder) Rounds[Region] += Cycle.ReservedMissiles[Region];
        Cycle.ReservedMissiles = {};
        Cycle.MissilesLeft = 0;
    }

    // Each mount starts at most once per step however many held groups, chains or alpha name it.
    std::array<bool, Hardpoints.size()> SelectStarts(unsigned Active, const FOnlineMounts& Online)
    {
        std::array<bool, Hardpoints.size()> Fire{};
        if (!Active) return Fire;
        const unsigned Direct = Active & ~Groups.Chained & ((1u << GroupCount) - 1);
        for (int Mount = 0; Mount < static_cast<int>(Hardpoints.size()); ++Mount)
            Fire[Mount] = CanStart(Mount, Online, Queued & (Direct | AlphaBit)) && ((Active & AlphaBit) || (Groups.Members[Mount] & Direct));
        for (int Group = 1; Group <= GroupCount; ++Group)
        {
            if (!(Active >> (Group - 1) & 1u) || !Groups.IsChained(Group) || Time + 1.e-9 < ChainReadyAt[Group - 1]) continue;
            constexpr int Count = static_cast<int>(Hardpoints.size());
            for (int Offset = 0; Offset < Count; ++Offset)
            {
                const int Mount = (ChainNext[Group - 1] + Offset) % Count;
                if (!Groups.Has(Mount, Group) || Fire[Mount] || !CanStart(Mount, Online, Queued & (1u << (Group - 1)))) continue;
                Fire[Mount] = true;
                ChainNext[Group - 1] = (Mount + 1) % Count;
                ChainReadyAt[Group - 1] = Time + ChainDelay;
                break;
            }
        }
        return Fire;
    }

    void AdvanceCharge(const FWeaponSpec& Spec, FCycle& Cycle, FEmission& Out, bool StartRequested, bool Pressed, bool Powered, bool WaitingForClear)
    {
        if (!Pressed) Cycle.bWaitForRelease = false;
        if (Cycle.ChargeStart < 0.)
        {
            if (!StartRequested || Cycle.bWaitForRelease || !Powered) return;
            // All Gauss groups on this mech share two charge slots, including alpha and held charges.
            if (std::count_if(Cycles.begin(), Cycles.end(), [](const FCycle& Mount)
                { return Mount.ChargeStart >= 0.; }) >= GaussChargeLimit) return;
            Cycle.ChargeStart = Time;
            Cycle.bAtFullCharge = false;
            Out.bCharge = true;
            return;
        }
        const auto& Rifle = WeaponDefinition(Spec.Type).Projectile;
        const double Age = Time - Cycle.ChargeStart;
        if (Powered && (Pressed || WaitingForClear) && Age < Rifle.Charge + Rifle.ChargeHold)
        {
            if (!Cycle.bAtFullCharge && Age + 1.e-9 >= Rifle.Charge)
                Out.bHold = Cycle.bAtFullCharge = true;
            return;
        }
        auto& Rounds = Spec.Type == EWeapon::ClanGauss ? ClanGaussRounds : GaussRounds;
        if (Powered && !Pressed && !WaitingForClear && Age + 1.e-9 >= Rifle.Charge && Age <= Rifle.Charge + Rifle.ChargeHold && Rounds.Take(1))
        {
            Start(Spec, Cycle, Out);
        }
        else Out.bCancel = true;
        Cycle.ChargeStart = -1.;
        Cycle.bWaitForRelease = Pressed;
    }

    FSectionRounds* CannonFeed(EWeapon Weapon)
    {
        if (const int I = Armory::OctoberPool(WeaponDefinition(Weapon).Ammo); I >= 0) return &OctoberRounds[I];
        if (const int I = AdditionalUltraIndex(Weapon); I >= 0) return &AdditionalUltraRounds[I];
        switch (Weapon)
        {
        case EWeapon::AC2: return &AC2Rounds;
        case EWeapon::AC5: return &AC5Rounds;
        case EWeapon::AC10: return &AC10Rounds;
        case EWeapon::AC20: return &AC20Rounds;
        case EWeapon::ISLB10X: return &LB10XRounds;
        case EWeapon::ISUltraAC5: return &UltraAC5Rounds;
        default: return nullptr;
        }
    }

    bool EmitCannonShell(const FWeaponSpec& Spec, FCycle& Cycle, FEmission& Out)
    {
        if (auto* Feed = CannonFeed(Spec.Type))
        {
            if (!Feed->Take(1)) return false;
            Out.bSpentLastRound = Feed->Total() == 0;
            Cycle.bLastShotEmptiedFeed = Out.bSpentLastRound;
        }
        const int Shells = WeaponDefinition(Spec.Type).Projectile.Shells;
        if (Shells > 1) Out.BurstReleaseTimes.push_back(Time);
        ++Out.Rounds;
        Heat += Spec.InstalledHeat() / Shells;
        Cycle.LastEmission = Time;
        return true;
    }

    void Start(const FWeaponSpec& Spec, FCycle& Cycle, FEmission& Out)
    {
        double FiringTime = Spec.Burn;
        if (IsMachineGun(Spec.Type))
        {
            auto* Feed = CannonFeed(Spec.Type);
            if (!(Feed ? *Feed : MGRounds).Take(1)) return;
            ++Out.Rounds;
            Cycle.LastEmission = Time;
        }
        else if (WeaponDefinition(Spec.Type).Delivery == Armory::EDelivery::Projectile)
        {
            const auto& Shell = WeaponDefinition(Spec.Type).Projectile;
            if (!EmitCannonShell(Spec, Cycle, Out)) return;
            Cycle.ShellsLeft = Shell.Shells - 1;
            Cycle.NextShell = Time + Shell.ShellDelay;
            FiringTime = Cycle.ShellsLeft * Shell.ShellDelay;
        }
        else if (WeaponDefinition(Spec.Type).Delivery == Armory::EDelivery::Missile)
        {
            const auto& Rack = WeaponDefinition(Spec.Type).Missile;
            auto& Rounds = MissileRounds(Spec.Type);
            Cycle.MissilesLeft = Rounds.Take(Rack.Salvo, &Cycle.ReservedMissiles);
            if (!Cycle.MissilesLeft) return;
            FiringTime = ((Cycle.MissilesLeft - 1) / Rack.VolleySize) * Rack.VolleyDelay;
            Cycle.NextVolley = Time;
        }
        Cycle.BurnLeft = Spec.Burn;
        const auto& Gun = WeaponDefinition(Spec.Type).Projectile;
        Cycle.bUsedExtraShot = Gun.ExtraShots && Time + 1.e-9 < Cycle.ReadyAt;
        Cycle.CycleLength = FiringTime + Spec.Cooldown;
        if (Cycle.bUsedExtraShot)
        {
            // A deterministic jam budget keeps double-taps reproducible for local and network pilots.
            Cycle.JamProgress += Gun.JamChance;
            if (Cycle.JamProgress >= 1.)
            {
                Cycle.JamProgress -= 1.;
                Cycle.CycleLength = Gun.JamSeconds;
            }
        }
        Cycle.LastStart = Time;
        Cycle.ReadyAt = Time + Cycle.CycleLength;
        ++Out.Starts;
    }
};
}
