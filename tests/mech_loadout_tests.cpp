// Portable regression tests for fitting the Timber Wolf's physical muzzle sockets.
#include "MechLoadout.h"
#include "RangeHangarCamera.h"
#include "TimberWolfArsenal.h"
#include "TimberWolfBallisticFits.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

using namespace Armory;

namespace
{
int Failures = 0;
void Check(bool Passed, const char* Expression, int Line)
{
    if (!Passed)
    {
        ++Failures;
        std::printf("FAIL line %d: %s\n", Line, Expression);
    }
}
#define CHECK(Condition) Check((Condition), #Condition, __LINE__)

static_assert(TimberWolfStock.IsValid() && TimberWolfStock.WeaponCount() == 9);
static_assert(FLoadout{}.IsValid() && FLoadout{}.WeaponCount() == 0);

void HangarCameraFitsChassisBounds()
{
    using RangeHangarCamera::FPoint;
    const auto Corners = [](FPoint Half)
    {
        const FPoint Center{140., -80., 420.};
        std::array<FPoint, 8> Points{};
        for (std::size_t I = 0; I < Points.size(); ++I)
            Points[I] = {Center.X + ((I & 1) ? Half.X : -Half.X), Center.Y + ((I & 2) ? Half.Y : -Half.Y),
                Center.Z + ((I & 4) ? Half.Z : -Half.Z)};
        return Points;
    };
    const auto Short = Corners({160., 180., 200.});
    const auto Tall = Corners({160., 180., 1600.});
    const auto Wide = Corners({220., 1300., 260.});
    const auto Dot = [](FPoint A, FPoint B) { return A.X * B.X + A.Y * B.Y + A.Z * B.Z; };
    for (const double Aspect : {9. / 16., 4. / 3., 16. / 9., 21. / 9.})
        for (const bool Home : {false, true})
            for (const double Yaw : {-54., 0., 36., 54.})
            {
                const auto Near = RangeHangarCamera::Frame(Short, Home, Yaw, Aspect);
                const auto Far = RangeHangarCamera::Frame(Tall, Home, Yaw, Aspect);
                const FPoint CameraTravel{Near.Location.X - Far.Location.X, Near.Location.Y - Far.Location.Y, Near.Location.Z - Far.Location.Z};
                CHECK(Far.Distance > Near.Distance + 1. && Dot(CameraTravel, Near.Forward) > 1.);
                for (const auto* Box : {&Short, &Tall, &Wide})
                {
                    const auto Camera = RangeHangarCamera::Frame(*Box, Home, Yaw, Aspect);
                    const double HalfRadians = std::acos(-1.) / 360.;
                    const double SpanX = 2. * std::tan(Camera.HorizontalFovDegrees * HalfRadians);
                    const double SpanY = 2. * std::tan(Camera.VerticalFovDegrees * HalfRadians);
                    for (const auto& Corner : *Box)
                    {
                        const FPoint Ray{Corner.X - Camera.Location.X, Corner.Y - Camera.Location.Y, Corner.Z - Camera.Location.Z};
                        const double Depth = Dot(Ray, Camera.Forward);
                        const double U = Camera.CenterX + Dot(Ray, Camera.Right) / (Depth * SpanX);
                        const double V = Camera.CenterY - Dot(Ray, Camera.Up) / (Depth * SpanY);
                        CHECK(Depth > 0. && U >= 0. && U <= 1. && V >= 0. && V <= 1.);
                    }
                }
            }
}

void AmmoBinsFollowTheInstalledFit()
{
    constexpr auto MG = EAmmo::MachineGun, LRM = EAmmo::LRM, AMS = EAmmo::AMS;
    auto Fit = TimberWolfStock;
    CHECK(Fit.AmmoIsAutomatic(MG) && Fit.AmmoBins(ERegion::RightTorso, MG) == 1);
    CHECK(Fit.AmmoBins(ERegion::RightTorso, LRM) == 1 && Fit.AmmoBins(ERegion::LeftTorso, LRM) == 1);
    CHECK(Fit.AmmoBins(ERegion::LeftTorso, AMS) == 0);
    CHECK(Fit.SetPreset(ERegion::LeftTorso, EPreset::AM) && Fit.SetWeapon(MountIndex(ERegion::LeftTorso, 0), "AMS"));
    CHECK(Fit.AmmoBins(ERegion::LeftTorso, AMS) == 1);
    CHECK(Fit.SetAmmoBins(ERegion::Cockpit, AMS, 1));
    CHECK(!Fit.SetAmmoBins(ERegion::Cockpit, AMS, 2) && Fit.SetAmmoBins(ERegion::Cockpit, AMS, 0));
    CHECK(!Fit.SetAmmoBins(ERegion::LeftLeg, LRM, -1));

    CHECK(Fit.SetAmmoBins(ERegion::LeftTorso, AMS, 0) && Fit.SetAmmoBins(ERegion::LeftLeg, AMS, 2));
    CHECK(Fit.SetAmmoBins(ERegion::RightTorso, MG, 0) && Fit.SetAmmoBins(ERegion::RightArm, MG, 1));
    CHECK(Fit.SetAmmoBins(ERegion::LeftLeg, LRM, 2));
    CHECK(!Fit.SetAmmoBins(ERegion::LeftLeg, MG, 1) && Fit.AmmoBins(ERegion::LeftLeg, MG) == 0);
    CHECK(Fit.AmmoBins(ERegion::RightTorso, LRM) == 1 && Fit.AmmoBins(ERegion::LeftTorso, LRM) == 1);
    auto Reloaded = Fit;
    for (const auto Kind : AmmoTypes)
        if (Fit.OffersAmmo(Kind)) CHECK(Reloaded.RestoreAmmoPolicy(Kind, TimberWolfStock));
    for (const auto Kind : AmmoTypes)
    {
        if (!Fit.OffersAmmo(Kind)) continue;
        FAmmoBins Saved{};
        for (const auto Region : MechChassis::AllRegions) Saved[MechChassis::ToIndex(Region)] = static_cast<std::uint8_t>(Fit.AmmoBins(Region, Kind));
        CHECK(Reloaded.SetAmmoLayout(Kind, Saved) && !Reloaded.AmmoIsAutomatic(Kind));
    }
    CHECK(Reloaded.AmmoBins(ERegion::LeftLeg, LRM) == 2 && Reloaded.AmmoBins(ERegion::LeftLeg, AMS) == 2);
    CHECK(!Reloaded.SetAmmoLayout(AMS, FAmmoBins{0, 2})); // Two bins in a one-slot head must not replace the saved family.
    CHECK(Reloaded.AmmoBins(ERegion::LeftLeg, AMS) == 2);
    CHECK(Reloaded.RestoreAmmoPolicy(AMS, TimberWolfStock) && Reloaded.AmmoIsAutomatic(AMS));
    CHECK(Reloaded.AmmoBins(ERegion::LeftLeg, AMS) == 0 && Reloaded.AmmoBins(ERegion::LeftTorso, AMS) == 1);

    TimberWolf::FArsenal Rack;
    CHECK(Rack.SetLoadout(Fit));
    CHECK(Rack.RemainingAmmo(AMS) == 96 && Rack.RemainingAmmo(LRM) == 960 && Rack.RemainingAmmo(MG) == 2200);
    CHECK(Rack.AMSRounds.Take(1) == 1 && Rack.AMSRounds[ERegion::LeftLeg] == 95);
    Rack.LoseSection(ERegion::RightTorso);
    CHECK(!Rack.RemainingAmmo(MG) && Rack.RemainingAmmo(LRM) == 720 && Rack.RemainingAmmo(AMS) == 95);
    Rack.LoseSection(ERegion::LeftLeg);
    CHECK(Rack.RemainingAmmo(LRM) == 240 && Rack.RemainingAmmo(AMS) == 0);
    Rack.Rearm();
    CHECK(Rack.RemainingAmmo(AMS) == 96 && Rack.RemainingAmmo(LRM) == 960 && Rack.RemainingAmmo(MG) == 2200);

    // Feed one launcher from a leg. Its unlaunched missiles disappear with the bin, including across repeated damage updates.
    CHECK(Fit.SetAmmoBins(ERegion::RightTorso, LRM, 0) && Fit.SetAmmoBins(ERegion::LeftTorso, LRM, 0));
    CHECK(Rack.SetLoadout(Fit));
    TimberWolf::FOnlineMounts Online{};
    Online[8] = true;
    Rack.QueueGroup(5);
    CHECK(Rack.Advance(1. / 120., 0, Online)[8].Missiles == 2 && Rack.Cycles[8].MissilesLeft == 18);
    CHECK(Rack.LRMRounds[ERegion::LeftLeg] == 460);
    Rack.LoseSection(ERegion::LeftLeg);
    Rack.LoseSection(ERegion::LeftLeg);
    CHECK(!Rack.RemainingAmmo(LRM) && !Rack.Cycles[8].MissilesLeft && !Rack.Advance(.5, 0, Online)[8].Missiles);
    CHECK(Fit.SetAmmoBins(ERegion::LeftLeg, LRM, 0) && Rack.SetLoadout(Fit));
    CHECK(!Rack.RemainingAmmo(LRM) && !Rack.CanStart(8, Online) && !Fit.AmmoIsAutomatic(LRM));

    auto Installed = TimberWolfStock;
    CHECK(Installed.SetAmmoBins(ERegion::LeftLeg, MG, 4));
    auto Draft = Installed;
    CHECK(Draft.SetAmmoBins(ERegion::LeftLeg, MG, 0) && Draft.SetAmmoBins(ERegion::LeftLeg, LRM, 4));
    CHECK(Draft.SetAmmoBins(ERegion::RightLeg, AMS, 3));
    CHECK(Draft.SetPreset(ERegion::LeftArm, EPreset::B) && Draft.SetWeapon(0, MachineGun.Id));
    CHECK(Draft.RestoreSection(ERegion::LeftLeg, Installed) && Draft.AmmoBins(ERegion::LeftLeg, MG) == 4);
    CHECK(Draft.AmmoBins(ERegion::LeftLeg, LRM) == 0 && Draft.AmmoIsAutomatic(LRM));
    CHECK(Draft.AmmoBins(ERegion::RightLeg, AMS) == 3 && !Draft.AmmoIsAutomatic(AMS));
    CHECK(Draft.WeaponAt(0) == Find(MachineGun.Id));
    CHECK(Draft.RestoreSection(ERegion::LeftArm, Installed) && Draft.WeaponAt(0) == Installed.WeaponAt(0));
    CHECK(Draft.WeaponAt(2) == Installed.WeaponAt(2) && Draft.GetPreset(ERegion::LeftArm) == Installed.GetPreset(ERegion::LeftArm));
    CHECK(Draft.AmmoBins(ERegion::RightLeg, AMS) == 3 && !Draft.RestoreSection(static_cast<ERegion>(99), Installed));
}

// Revert section must clear its own marker and leave untouched sections unmarked. An installed starter bin can be
// explained by a gun in another section; once that gun is removed, the restored bin cannot refill automatically.
void RevertSectionClearsItsOwnMarker()
{
    constexpr auto MG = EAmmo::MachineGun, LRM = EAmmo::LRM;
    const auto Marked = [](const FLoadout& Draft, const FLoadout& Installed)
    {
        int Count = 0;
        for (const auto Region : MechChassis::AllRegions) Count += SectionDiffers(Draft, Installed, Region);
        return Count;
    };

    // The centre gun alone keeps the right torso's automatic MG bin.
    auto Installed = TimberWolfStock;
    CHECK(Installed.SetWeapon(MountIndex(ERegion::RightTorso, 0), nullptr) && Installed.AmmoBins(ERegion::RightTorso, MG) == 1);
    auto Draft = Installed;
    CHECK(Draft.SetPreset(ERegion::Hull, EPreset::None) && Draft.SetAmmoBins(ERegion::RightTorso, LRM, 2));
    CHECK(SectionDiffers(Draft, Installed, ERegion::RightTorso) && SectionDiffers(Draft, Installed, ERegion::Hull));
    CHECK(Draft.RestoreSection(ERegion::RightTorso, Installed));
    CHECK(Draft.AmmoBins(ERegion::RightTorso, MG) == 1 && Draft.AmmoBins(ERegion::RightTorso, LRM) == 1 && !Draft.AmmoIsAutomatic(MG));
    CHECK(!SectionDiffers(Draft, Installed, ERegion::RightTorso) && Marked(Draft, Installed) == 1);
    CHECK(Draft.RestoreSection(ERegion::Hull, Installed) && Draft.AmmoIsAutomatic(MG) && Marked(Draft, Installed) == 0);

    // Reverting the left torso must not mark the untouched right torso.
    Installed = TimberWolfStock;
    CHECK(Installed.SetPreset(ERegion::RightTorso, EPreset::EEE) && Installed.AmmoBins(ERegion::RightTorso, MG) == 1);
    Draft = Installed;
    CHECK(Draft.SetPreset(ERegion::Hull, EPreset::None) && Draft.SetAmmoBins(ERegion::LeftTorso, MG, 1) &&
        Draft.SetAmmoBins(ERegion::RightTorso, MG, 1));
    CHECK(SectionDiffers(Draft, Installed, ERegion::LeftTorso) && !SectionDiffers(Draft, Installed, ERegion::RightTorso));
    CHECK(Draft.RestoreSection(ERegion::LeftTorso, Installed));
    CHECK(!SectionDiffers(Draft, Installed, ERegion::LeftTorso) && !SectionDiffers(Draft, Installed, ERegion::RightTorso));
    CHECK(Draft.RestoreSection(ERegion::Hull, Installed) && Marked(Draft, Installed) == 0 && Draft.AmmoIsAutomatic(MG));

    // A pure change of refill policy is still a change, marked on its home section and reverted there.
    Installed = TimberWolfStock;
    CHECK(Installed.SetAmmoBins(ERegion::RightTorso, MG, 0) && Installed.SetAmmoBins(ERegion::RightTorso, MG, 1));
    CHECK(!Installed.AmmoIsAutomatic(MG) && Installed.AmmoBins(ERegion::RightTorso, MG) == 1);
    Draft = TimberWolfStock;
    CHECK(SectionDiffers(Draft, Installed, ERegion::RightTorso) && Marked(Draft, Installed) == 1);
    CHECK(Draft.RestoreSection(ERegion::RightTorso, Installed) && !Draft.AmmoIsAutomatic(MG) && Marked(Draft, Installed) == 0);
}

void ChassisSpecificMounts()
{
    auto Profile = VictorProfile;
    Profile.Mounts = {};
    Profile.FixedStations = {};
    CHECK(Profile.Mounts.Add(31, ERegion::Cockpit, 0));
    CHECK(Profile.Mounts.Add(0, ERegion::LeftTorso, 5));
    CHECK(!Profile.Mounts.Add(31, ERegion::RightTorso, 0));
    CHECK(!Profile.Mounts.Add(12, ERegion::Cockpit, 0));
    Profile.FixedStations[31] = Profile.FixedStations[0] = ESocketKind::Energy;
    FLoadout Fit(Profile);
    CHECK(Fit.MountCount(ERegion::Cockpit) == 1 && Fit.MountIndex(ERegion::Cockpit, 0) == 31);
    CHECK(Fit.MountCount(ERegion::LeftTorso) == 6 && Fit.MountIndex(ERegion::LeftTorso, 4) == -1);
    CHECK(Fit.RegionForMount(0) == ERegion::LeftTorso && Fit.RegionForMount(31) == ERegion::Cockpit);
    CHECK(Fit.SetWeapon(0, ISMediumLaser.Id) && Fit.SetWeapon(31, ISSmallLaser.Id));
    CHECK(Fit.IsDeployable());
    const auto Saved = Fit;
    CHECK(Fit.SetWeapon(31, nullptr) && SectionDiffers(Fit, Saved, ERegion::Cockpit));
    CHECK(Fit.RestoreSection(ERegion::Cockpit, Saved) && SameId(Fit.ItemIdAt(31), ISSmallLaser.Id));
    auto Groups = TimberWolf::FGroupSetup::ForLoadout(Fit);
    const bool Before = Groups.Has(31, 6);
    Groups.Toggle(31,6);
    CHECK(Groups.Has(31,6) != Before);
    TimberWolf::FArsenal Rack;
    CHECK(Rack.SetLoadout(Fit));
    Rack.LoseSection(ERegion::LeftArm);
    CHECK(Rack.Readout(0, true).State == TimberWolf::EMountState::Ready);
    Rack.LoseSection(ERegion::LeftTorso);
    CHECK(Rack.Readout(0, true).State == TimberWolf::EMountState::Offline);
    CHECK(Rack.Readout(31, true).State == TimberWolf::EMountState::Ready);
}

void StockMatchesPhysicalSockets()
{
    const char* Expected[] = {"ERLargeLaser", "ERLargeLaser", "ERMediumLaser", "ERMediumLaser",
        "MediumPulseLaser", "MachineGun", "MachineGun", "LRM20", "LRM20", "", "", "", "", "", "", "", ""};
    static_assert(std::size(Expected) == LegacySocketCount);
    const char* SectionIds[] = {"EE", "EE", "EM", "BM", "B"};
    std::array<int, LegacySocketCount> Seen{};
    for (std::size_t I = 0; I < FittingSections.size(); ++I)
    {
        const auto Region = FittingSections[I];
        CHECK(SameId(PresetId(TimberWolfStock.GetPreset(Region)), SectionIds[I]));
        for (int Local = 0; Local < MountCount(Region); ++Local)
        {
            const int Mount = MountIndex(Region, Local);
            if (Mount < 0 || Mount >= SocketCount)
            {
                CHECK(Mount >= 0 && Mount < SocketCount);
                continue;
            }
            ++Seen[Mount];
            const auto& Physical = TimberWolf::Hardpoints[Mount];
            CHECK(Physical.Region == Region && SameId(TimberWolfStock.ItemIdAt(Mount), Expected[Mount]));
            CHECK(TimberWolfStock.IsActive(Mount) == (Mount < 9));
            if (Physical.StockWeapon)
                CHECK(Accepts(TimberWolfStock.MountKind(Mount), TimberWolf::WeaponDefinition(*Physical.StockWeapon).Mount));
            CHECK(Physical.StockWeapon.has_value() == (Mount < 9));
            for (int Prior = 0; Prior < Mount; ++Prior)
                CHECK(!SameId(Physical.Socket, TimberWolf::Hardpoints[Prior].Socket));
        }
    }
    for (int Count : Seen) CHECK(Count == 1);
    CHECK(MountIndex(ERegion::LeftTorso, 2) == 9 && MountIndex(ERegion::LeftTorso, 3) == 10);
    CHECK(MountIndex(ERegion::RightTorso, 2) == 11 && MountIndex(ERegion::RightTorso, 3) == 12 &&
        MountIndex(ERegion::RightTorso, 4) == 13);
}

struct FDonor
{
    const char* Name;
    std::array<const char*, FittingSections.size()> Families; // LA RA LT RT CT; one character per weapon slot.
};

// MWO omnipods.json 386cf0e in client hardpoint order. Compare as multisets because muzzle ordering is local.
constexpr FDonor Donors[] = {
    {"TBR-Prime", {"EE","EE","ME","MB","B"}}, {"TBR-C",   {"EE","B", "MA","M","E"}},
    {"TBR-S",     {"E","EE","MMB","MMEB",""}}, {"TBR-D",  {"E","E","MM","MM","E"}},
    {"TBR-A",     {"E","E","EEE","M","E"}},   {"TBR-WAR", {"B","EE","ME","ME",""}},
    {"TBR-BH",    {"EE","EE","E","E","E"}},  {"TBR-BH2", {"E","EE","MMMB","MMMEB",""}},
    {"TBR-N",     {"E","E","MEBB","MBBE",""}},{"TBR-M",  {"E","B","EEE","EEE",""}},
};

bool HasDonor(const char* Aliases, const char* Name)
{
    const auto Length = std::strlen(Name);
    while (*Aliases)
    {
        if (!std::strncmp(Aliases, Name, Length) && (!Aliases[Length] || Aliases[Length] == ',')) return true;
        const char* Next = std::strchr(Aliases, ',');
        if (!Next) break;
        Aliases = Next + 2;
    }
    return false;
}

ESocketKind Family(char Code)
{
    if (Code == 'E') return ESocketKind::Energy;
    if (Code == 'B') return ESocketKind::Ballistic;
    if (Code == 'M') return ESocketKind::Missile;
    return ESocketKind::AMS;
}

void EveryDonorHasExactlyItsOwnFamilies()
{
    const int ExpectedCounts[] = {3, 3, 8, 9, 3};
    for (std::size_t S = 0; S < FittingSections.size(); ++S)
    {
        const auto Section = FittingSections[S];
        CHECK(PresetCount(Section) == ExpectedCounts[S]);
        std::array<int, 10> TimesListed{};
        for (int P = 0; P < PresetCount(Section); ++P)
        {
            FLoadout Fit;
            const auto Preset = PresetAt(Section, P);
            CHECK(Fit.SetPreset(Section, Preset) && Fit.GetPreset(Section) == Preset);
            CHECK(PresetFromId(PresetId(Preset)) == Preset && Fit.IsValid());
            std::array<int, 5> Actual{};
            for (int Ordinal = 0; Ordinal < Fit.ActiveCount(Section); ++Ordinal)
            {
                const int Mount = Fit.ActiveMountIndex(Section, Ordinal);
                CHECK(Mount >= 0 && Fit.IsActive(Mount));
                const auto Kind = Fit.MountKind(Mount);
                ++Actual[static_cast<int>(Kind)];
                for (const auto* Weapon : FittableWeapons)
                {
                    const auto* Before = Fit.WeaponAt(Mount);
                    CHECK(Fit.SetWeapon(Mount, Weapon->Id) == Accepts(Kind, Weapon->Mount));
                    CHECK(Fit.WeaponAt(Mount) == (Accepts(Kind, Weapon->Mount) ? Weapon : Before));
                }
                CHECK(Fit.SetWeapon(Mount, "AMS") == (Kind == ESocketKind::AMS));
            }
            CHECK(Fit.ActiveMountIndex(Section, Fit.ActiveCount(Section)) == -1);
            int Covered = 0;
            for (std::size_t D = 0; D < TimesListed.size(); ++D)
            {
                if (!HasDonor(PresetSources(Section, Preset), Donors[D].Name)) continue;
                ++TimesListed[D];
                ++Covered;
                std::array<int, 5> Expected{};
                for (const char* C = Donors[D].Families[S]; *C; ++C) ++Expected[static_cast<int>(Family(*C))];
                CHECK(Actual == Expected);
            }
            CHECK(Covered > 0 && Fit.IsValid());
        }
        for (int Count : TimesListed) CHECK(Count == 1);
    }
    for (auto Fixed : {ERegion::Cockpit, ERegion::LeftLeg, ERegion::RightLeg})
        CHECK(!MountCount(Fixed) && !PresetCount(Fixed) && !TimberWolfStock.ActiveCount(Fixed));
}

void CompatibleGunsSurvivePresetChanges()
{
    auto Fit = TimberWolfStock;
    CHECK(Fit.SetPreset(ERegion::RightTorso, EPreset::M));
    CHECK(!Fit.IsActive(6) && !Fit.WeaponAt(6) && Fit.WeaponAt(8) == Find("LRM20"));
    CHECK(Fit.ActiveCount(ERegion::RightTorso) == 1 && Fit.ActiveMountIndex(ERegion::RightTorso, 0) == 8);
    CHECK(!Fit.SetWeapon(6, "LRM20") && Fit.SetWeapon(6, nullptr));
    CHECK(Fit.SetPreset(ERegion::RightTorso, EPreset::EBMMM));
    CHECK(Fit.WeaponAt(8) == Find("LRM20") && Fit.SetWeapon(11, "ERMediumLaser"));
    CHECK(Fit.SetWeapon(12, "LRM20") && Fit.SetWeapon(13, "LRM20"));
    CHECK(Fit.SetPreset(ERegion::RightTorso, EPreset::EM));
    CHECK(Fit.WeaponAt(6) == Find("ERMediumLaser") && Fit.WeaponAt(8) == Find("LRM20"));
    CHECK(!Fit.WeaponAt(11) && !Fit.WeaponAt(12) && !Fit.WeaponAt(13));
    CHECK(Fit.WeaponAt(1) == Find("ERLargeLaser") && Fit.WeaponAt(3) == Find("ERMediumLaser"));
    CHECK(Fit.SetPreset(ERegion::LeftTorso, EPreset::AM));
    CHECK(Fit.WeaponAt(7) == Find("LRM20") && !Fit.WeaponAt(4) && !Fit.HasAMS());
    CHECK(Fit.SetWeapon(4, "AMS") && Fit.HasAMS() && !Fit.WeaponAt(4) && SameId(Fit.ItemIdAt(4), "AMS"));
    CHECK(!Fit.SetWeapon(4, "MachineGun") && !Fit.SetWeapon(7, "AMS") && Fit.HasAMS());
    CHECK(Fit.SetPreset(ERegion::LeftTorso, EPreset::AM) && Fit.HasAMS());
    CHECK(Fit.SetWeapon(4, "") && !Fit.HasAMS() && Fit.SetWeapon(4, "AMS"));
    CHECK(Fit.SetPreset(ERegion::LeftTorso, EPreset::MM) && !Fit.HasAMS() && Fit.WeaponAt(7) == Find("LRM20"));
}

void SaveIdsRoundTripWithEmptyAndAutomaticStations()
{
    auto Source = TimberWolfStock;
    CHECK(Source.SetPreset(ERegion::Hull, EPreset::None) && !Source.IsActive(5));
    CHECK(Source.SetPreset(ERegion::LeftTorso, EPreset::AM) && Source.SetWeapon(4, "AMS"));
    CHECK(Source.SetPreset(ERegion::RightTorso, EPreset::EBMMM));
    char IdFromDisk[] = "LRM20";
    CHECK(Source.SetWeapon(13, IdFromDisk));
    IdFromDisk[0] = '\0';
    CHECK(Source.WeaponAt(13) == Find("LRM20"));
    CHECK(Source.SetWeapon(2, "") && Source.SetWeapon(6, nullptr));
    FLoadout Restored;
    for (auto Region : FittingSections)
    {
        const auto Parsed = PresetFromId(PresetId(Source.GetPreset(Region)));
        CHECK(Parsed && Restored.SetPreset(Region, *Parsed));
    }
    for (int Mount = 0; Mount < SocketCount; ++Mount) CHECK(Restored.SetWeapon(Mount, Source.ItemIdAt(Mount)));
    CHECK(Restored.IsValid() && Restored.HasAMS() && Restored.WeaponCount() == Source.WeaponCount());
    for (int Mount = 0; Mount < SocketCount; ++Mount)
        CHECK(SameId(Restored.ItemIdAt(Mount), Source.ItemIdAt(Mount)) && Restored.MountKind(Mount) == Source.MountKind(Mount));
}

void OnlyRealHardpointsConstrainTheFit()
{
    FLoadout Fit;
    CHECK(Fit.SetPreset(ERegion::LeftTorso, EPreset::BMMM) && Fit.SetPreset(ERegion::RightTorso, EPreset::EBMMM));
    int Missiles = 0;
    for (int Mount = 0; Mount < SocketCount; ++Mount)
    {
        const auto Kind = Fit.MountKind(Mount);
        if (Mount >= 14) { CHECK(!Fit.IsActive(Mount)); continue; }
        CHECK(Fit.IsActive(Mount));
        if (Kind == ESocketKind::Missile) ++Missiles;
        CHECK(Fit.SetWeapon(Mount, Kind == ESocketKind::Energy ? "ERLargeLaser" :
            Kind == ESocketKind::Ballistic ? "MachineGun" : "LRM20"));
    }
    // Six five-ton launchers and five large lasers fit this combination, including every extra station.
    CHECK(Fit.IsValid() && Fit.WeaponCount() == 14 && Missiles == 6);
    CHECK(!Fit.SetWeapon(5, "ERLargeLaser") && Fit.WeaponAt(5) == Find("MachineGun"));
    CHECK(!Fit.SetPreset(ERegion::Hull, EPreset::M) && Fit.GetPreset(ERegion::Hull) == EPreset::B);
    CHECK(!Fit.SetPreset(ERegion::LeftArm, EPreset::MM) && Fit.GetPreset(ERegion::LeftArm) == EPreset::EE);
    CHECK(!Fit.SetPreset(ERegion::LeftTorso, EPreset::EBMMM) && !Fit.SetPreset(ERegion::RightTorso, EPreset::AM));
    CHECK(!Fit.SetPreset(ERegion::Cockpit, EPreset::E) && Fit.GetPreset(ERegion::RightLeg) == EPreset::Invalid);
    CHECK(PresetAt(ERegion::Hull, -1) == EPreset::Invalid && PresetAt(ERegion::LeftArm, 3) == EPreset::Invalid);
    CHECK(!PresetFromId(nullptr) && !PresetFromId("") && !PresetFromId("ZZ"));
    CHECK(!Fit.SetPreset(ERegion::RightArm, static_cast<EPreset>(1000)));
    CHECK(MountIndex(ERegion::Hull, 1) == 16 && MountIndex(ERegion::Hull, 2) == -1 && MountIndex(ERegion::LeftLeg, 0) == -1);
    CHECK(!Fit.SetWeapon(-1, "") && !Fit.SetWeapon(SocketCount, "LRM20") && !Fit.WeaponAt(SocketCount));
    CHECK(!Fit.SetWeapon(5, "UnknownWeapon") && !Fit.SetWeapon(5, ISUltraAC10.Id) && Fit.WeaponAt(5) == Find("MachineGun"));
    CHECK(Fit.SetWeapon(5, UltraAutoCannon10.Id) && Fit.WeaponAt(5) == Find(UltraAutoCannon10.Id));
}

// --- TimberWolfMounts.h against the installed client -------------------------------------------------------
// An independent reading of MWO 1.4.343.0, kept apart from the header's own table. Each weapon piece in
// timberwolf.pak is attached by timberwolf.cdf at its bone's rest pose and carries 'fire' helper nodes; a port is
// the centre of those helpers in metres (right, forward, up) with the ground at zero. Left then right.
using TimberWolf::EPort;

struct FReferencePort
{
    EPort Port;
    ESocketKind Kind;
    float Left[3];
    float Right[3];
    int Helpers;
};

constexpr FReferencePort ReferencePorts[] = {
    {EPort::ArmUpper,       ESocketKind::Energy,    {-4.9542f,  2.8096f,  8.8503f}, {4.9495f,  2.8096f,  8.8502f},  1}, // arm_forearm_laser_eh1
    {EPort::ArmLower,       ESocketKind::Energy,    {-4.9478f,  2.8057f,  8.1964f}, {4.9560f,  2.8057f,  8.1964f},  1}, // arm_forearm_laser_eh2
    {EPort::ArmGun,         ESocketKind::Ballistic, {-4.9514f,  3.8138f,  8.8205f}, {4.9495f,  3.8138f,  8.8205f},  1}, // arm_forearm_mg_bh1
    {EPort::ChinLaser,      ESocketKind::Energy,    { 0.1267f,  3.8931f, 10.0670f}, {0.1267f,  3.8931f, 10.0670f},  1}, // centre_torso_laser_eh1
    {EPort::ChinGun,        ESocketKind::Ballistic, { 0.1982f,  3.6827f, 10.0844f}, {0.1982f,  3.6827f, 10.0844f},  1}, // centre_torso_mg_bh1
    {EPort::CheekLaser,     ESocketKind::Energy,    {-1.1481f,  3.4779f, 10.6890f}, {1.1515f,  3.4779f, 10.6867f},  1}, // torso_laser_eh1
    {EPort::CheekGun,       ESocketKind::Ballistic, {-2.2178f,  2.0775f, 11.1933f}, {2.2184f,  2.0775f, 11.1933f},  1}, // torso_mg_bh1
    {EPort::CheekGun2,      ESocketKind::Ballistic, {-2.2178f,  2.0775f, 12.0124f}, {2.2184f,  2.0775f, 12.0124f},  1}, // torso_mg_bh2
    {EPort::ShoulderRack,   ESocketKind::Missile,   {-3.2996f, -0.5955f, 14.3947f}, {3.2990f, -0.5955f, 14.4010f}, 20}, // torso_shoulder_missile20_mh1
    {EPort::TorsoRack15,    ESocketKind::Missile,   {-1.8700f,  1.2871f, 13.0107f}, {1.8763f,  1.2871f, 13.0141f}, 15}, // left missile15_mh2, right missile15_mh1
    {EPort::TorsoRack6,     ESocketKind::Missile,   {-1.8945f,  1.1814f, 12.4356f}, {1.8945f,  1.1814f, 12.4318f},  6}, // torso_missile6_mh2
    {EPort::InnerRack6,     ESocketKind::Missile,   {-0.9486f,  0.5902f, 13.6368f}, {0.9346f,  0.6026f, 13.6376f},  6}, // torso_missile6_mh3
    {EPort::ShoulderInner,  ESocketKind::Energy,    {-2.5661f, -0.4024f, 14.1357f}, {2.5132f, -0.4024f, 14.1357f},  1}, // torso_shoulder_laser_eh1
    {EPort::ShoulderMiddle, ESocketKind::Energy,    {-3.5272f, -0.4024f, 14.1357f}, {3.5083f, -0.4024f, 14.1357f},  1}, // torso_shoulder_laser_eh2
    {EPort::ShoulderOuter,  ESocketKind::Energy,    {-4.5054f, -0.4024f, 14.1357f}, {4.4926f, -0.4024f, 14.1357f},  1}, // torso_shoulder_laser_eh3
    {EPort::AMS,            ESocketKind::AMS,       {-1.1025f, -2.5807f, 15.5921f}, {1.1039f, -2.5807f, 15.5921f},  1}, // torso_ams_ah1
};

// Measured COCKPIT_CAM plus the MDF's -8 cm fore-aft view offset, in Unreal centimetres.
constexpr MechChassis::FVec3 ReferenceEye = {277.71f, 0.f, 1229.17f};

const FReferencePort* Reference(EPort Port)
{
    for (const auto& Entry : ReferencePorts)
        if (Entry.Port == Port) return &Entry;
    return nullptr;
}

// The reference port in range centimetres: forward, right, up.
MechChassis::FVec3 ReferenceExit(EPort Port, bool Left)
{
    const auto* Entry = Reference(Port);
    if (!Entry) return {};
    const float* P = Left ? Entry->Left : Entry->Right;
    return {100.f * P[1], 100.f * P[0], 100.f * P[2]};
}

float Apart(const MechChassis::FVec3& A, const MechChassis::FVec3& B)
{
    return std::sqrt((A.X - B.X) * (A.X - B.X) + (A.Y - B.Y) * (A.Y - B.Y) + (A.Z - B.Z) * (A.Z - B.Z));
}

bool IsLeft(ERegion Section) { return Section == ERegion::LeftArm || Section == ERegion::LeftTorso; }

void HeavyBallisticFireHelpers()
{
    using MechChassis::FVec3;
    // Absolute positions from the CDF attachment and the named CGA fire helper (metres right, forward, up).
    struct FMeasured { EPort Port; bool Left; const FWeaponDefinition& Weapon; FVec3 Metres; };
    const FMeasured Measured[] = {
        {EPort::ArmGun, true, GaussRifle, {-4.95213f, 5.22849f, 8.77129f}},
        {EPort::ArmGun, false, GaussRifle, {4.94975f, 5.22849f, 8.77128f}},
        {EPort::ArmGun, true, UltraAutoCannon10, {-4.95211f, 6.40150f, 8.80614f}},
        {EPort::ArmGun, false, UltraAutoCannon10, {4.94900f, 6.40149f, 8.80614f}},
        {EPort::CheekGun, true, GaussRifle, {-2.11391f, 3.65626f, 11.10606f}},
        {EPort::CheekGun, false, GaussRifle, {2.11347f, 3.65626f, 11.10606f}},
        {EPort::CheekGun, true, UltraAutoCannon10, {-2.11132f, 4.41273f, 11.14755f}},
        {EPort::CheekGun, false, UltraAutoCannon10, {2.11302f, 4.41273f, 11.14755f}},
        {EPort::CheekGun2, true, GaussRifle, {-2.11246f, 3.03690f, 11.93399f}},
        {EPort::CheekGun2, false, GaussRifle, {2.10397f, 3.03690f, 11.93400f}},
        {EPort::CheekGun2, true, UltraAutoCannon10, {-2.11318f, 4.50686f, 11.96731f}},
        {EPort::CheekGun2, false, UltraAutoCannon10, {2.11368f, 4.50686f, 11.96731f}},
    };
    for (const auto& M : Measured)
    {
        const auto Delta = TimberWolf::WeaponTipOffset(M.Port, M.Left, M.Weapon.Id);
        CHECK(Delta.has_value());
        if (!Delta) continue;
        const auto Base = TimberWolf::PortExit(M.Port, M.Left);
        const FVec3 Actual{Base.X + Delta->X, Base.Y + Delta->Y, Base.Z + Delta->Z};
        const FVec3 Expected{100.f * M.Metres.Y, 100.f * M.Metres.X, 100.f * M.Metres.Z};
        CHECK(Apart(Actual, Expected) < .01f);
        CHECK(Apart(*TimberWolf::WeaponTipOffset(M.Port, M.Left, MachineGun.Id), {}) == 0.f);
        CHECK(Apart(*TimberWolf::WeaponTipOffset(EPort::ChinGun, M.Left, M.Weapon.Id), {}) == 0.f);
        CHECK(!TimberWolf::WeaponTipOffset(EPort::ArmUpper, M.Left, M.Weapon.Id));
        CHECK(!TimberWolf::WeaponTipOffset(EPort::ShoulderRack, M.Left, M.Weapon.Id));
        CHECK(!TimberWolf::WeaponTipOffset(EPort::None, M.Left, M.Weapon.Id));
    }
}

// The ports a donor's section opens, from its families in client hardpoint order and the attachments the
// client's hardpoint table gives them: an arm's energy slots are upper then lower; a torso's three-energy pod is
// the shoulder row and any other torso energy is the cheek; a second torso gun sits above the first; the first
// missile slot is the shoulder bank, the second of two is the fifteen-tube rack, and the second and third of
// three are the six-tube rack and the inner six-tube rack.
int DonorPorts(ERegion Section, const char* Families, std::array<EPort, MaxSectionSockets>& Out)
{
    int Energy = 0, Missiles = 0;
    for (const char* C = Families; *C; ++C)
    {
        if (*C == 'E') ++Energy;
        if (*C == 'M') ++Missiles;
    }
    const bool bArm = Section == ERegion::LeftArm || Section == ERegion::RightArm;
    int Count = 0, E = 0, B = 0, M = 0;
    for (const char* C = Families; *C; ++C)
    {
        EPort Port = EPort::AMS;
        if (*C == 'E')
        {
            Port = bArm ? (E == 0 ? EPort::ArmUpper : EPort::ArmLower) : Section == ERegion::Hull ? EPort::ChinLaser :
                Energy == 3 ? static_cast<EPort>(static_cast<int>(EPort::ShoulderInner) + E) : EPort::CheekLaser;
            ++E;
        }
        else if (*C == 'B')
        {
            Port = bArm ? EPort::ArmGun : Section == ERegion::Hull ? EPort::ChinGun : B == 0 ? EPort::CheekGun : EPort::CheekGun2;
            ++B;
        }
        else if (*C == 'M')
        {
            Port = M == 0 ? EPort::ShoulderRack : Missiles == 2 ? EPort::TorsoRack15 : M == 1 ? EPort::TorsoRack6 : EPort::InnerRack6;
            ++M;
        }
        Out[static_cast<std::size_t>(Count++)] = Port;
    }
    return Count;
}

EPreset DonorPreset(ERegion Section, const char* Donor)
{
    for (int P = 0; P < PresetCount(Section); ++P)
        if (HasDonor(PresetSources(Section, PresetAt(Section, P)), Donor)) return PresetAt(Section, P);
    return EPreset::Invalid;
}

void EveryDonorOpensTheClientsPorts()
{
    CHECK(Apart(MechChassis::CockpitEye, ReferenceEye) < .01f);
    for (const FDonor& Donor : Donors)
    {
        FLoadout Fit;
        for (const auto Section : FittingSections) CHECK(Fit.SetPreset(Section, DonorPreset(Section, Donor.Name)));
        std::array<MechChassis::FVec3, SocketCount> Open{};
        int OpenCount = 0;
        for (std::size_t S = 0; S < FittingSections.size(); ++S)
        {
            const auto Section = FittingSections[S];
            const auto& Layout = LayoutFor(Section, Fit.GetPreset(Section));
            std::array<EPort, MaxSectionSockets> Wanted{};
            const int WantedCount = DonorPorts(Section, Donor.Families[S], Wanted);
            std::array<bool, MaxSectionSockets> Taken{};
            int Active = 0;
            for (int Local = 0; Local < MaxSectionSockets; ++Local)
            {
                const auto Kind = Layout.Kind(Local);
                const EPort Port = TimberWolf::MountPort(Fit, Section, Local);
                if (Kind == ESocketKind::None)
                {
                    CHECK(Port == EPort::None);
                    continue;
                }
                ++Active;
                // The port is of the station's family and is one this donor has, counted once.
                const auto* Entry = Reference(Port);
                CHECK(Entry != nullptr && Entry->Kind == Kind);
                bool bWanted = false;
                for (int I = 0; I < WantedCount && !bWanted; ++I)
                    if (Wanted[static_cast<std::size_t>(I)] == Port && !Taken[static_cast<std::size_t>(I)])
                        bWanted = Taken[static_cast<std::size_t>(I)] = true;
                CHECK(bWanted);
                // It leaves the chassis where the client's helper is, to within two millimetres of range scale.
                const auto Exit = TimberWolf::PortExit(Port, IsLeft(Section));
                CHECK(Apart(Exit, ReferenceExit(Port, IsLeft(Section))) < .2f);
                CHECK(TimberWolf::TubeCount(Port) == (Kind == ESocketKind::Missile && Entry ? Entry->Helpers : 0));
                CHECK(TimberWolf::OnShoulder(Port) == (Entry && Entry->Left[2] > 14.f && Kind != ESocketKind::AMS));
                CHECK(TimberWolf::PortLabel(Port)[0] != '\0');
                Open[static_cast<std::size_t>(OpenCount++)] = Exit;
            }
            CHECK(Active == WantedCount && Active == Fit.ActiveCount(Section));
            for (int Local = 0; Local < MountCount(Section); ++Local)
                CHECK(TimberWolf::PortForMount(Fit, MountIndex(Section, Local)) == TimberWolf::MountPort(Fit, Section, Local));
        }
        // No two open apertures on one chassis share a place.
        for (int A = 0; A < OpenCount; ++A)
            for (int B = A + 1; B < OpenCount; ++B)
                CHECK(Apart(Open[static_cast<std::size_t>(A)], Open[static_cast<std::size_t>(B)]) > 10.f);
    }
    CHECK(TimberWolf::MountPort(TimberWolfStock, ERegion::Cockpit, 0) == EPort::None);
    CHECK(TimberWolf::MountPort(TimberWolfStock, ERegion::LeftArm, 2) == EPort::None);
}

void StockPortsKeepTheirNumbersAndPlaces()
{
    // The nine starter muzzles keep their socket numbers, and each resolves to the port the client fires it from.
    struct FStock { ERegion Section; int Local; int Mount; const char* Socket; EPort Port; const char* Weapon; };
    const FStock Stock[] = {
        {ERegion::LeftArm, 0, 0, "Muzzle_LA_ERLarge", EPort::ArmUpper, "ERLargeLaser"},
        {ERegion::RightArm, 0, 1, "Muzzle_RA_ERLarge", EPort::ArmUpper, "ERLargeLaser"},
        {ERegion::LeftArm, 1, 2, "Muzzle_LA_ERMedium", EPort::ArmLower, "ERMediumLaser"},
        {ERegion::RightArm, 1, 3, "Muzzle_RA_ERMedium", EPort::ArmLower, "ERMediumLaser"},
        {ERegion::LeftTorso, 0, 4, "Muzzle_LT_Pulse", EPort::CheekLaser, "MediumPulseLaser"},
        {ERegion::Hull, 0, 5, "Muzzle_CT_MG", EPort::ChinGun, "MachineGun"},
        {ERegion::RightTorso, 0, 6, "Muzzle_RT_MG", EPort::CheekGun, "MachineGun"},
        {ERegion::LeftTorso, 1, 7, "Muzzle_LT_LRM20", EPort::ShoulderRack, "LRM20"},
        {ERegion::RightTorso, 1, 8, "Muzzle_RT_LRM20", EPort::ShoulderRack, "LRM20"},
    };
    for (const FStock& Want : Stock)
    {
        CHECK(MountIndex(Want.Section, Want.Local) == Want.Mount);
        CHECK(TimberWolf::Hardpoints[static_cast<std::size_t>(Want.Mount)].Region == Want.Section);
        CHECK(std::strcmp(TimberWolf::Hardpoints[static_cast<std::size_t>(Want.Mount)].Socket, Want.Socket) == 0);
        CHECK(TimberWolf::MountPort(TimberWolfStock, Want.Section, Want.Local) == Want.Port);
        CHECK(SameId(TimberWolfStock.ItemIdAt(Want.Mount), Want.Weapon));
    }
    // Every physical socket has one place of its own for authoring, used or not, and a socket's number
    // resolves to the same port as its section and local slot.
    std::array<MechChassis::FVec3, SocketCount> Authored{};
    for (const auto Section : FittingSections)
        for (int Local = 0; Local < MountCount(Section); ++Local)
        {
            const int Mount = MountIndex(Section, Local);
            const EPort Place = TimberWolf::ReferencePort(Section, Local);
            if (Mount >= 14)
            {
                CHECK(Place == EPort::None && !TimberWolfStock.IsActive(Mount));
                CHECK(Mount == 16 ? CenturionStock.IsActive(Mount) : StalkerStock.IsActive(Mount));
                continue;
            }
            CHECK(Place != EPort::None && Reference(Place) != nullptr);
            CHECK(TimberWolf::PortForMount(TimberWolfStock, Mount) == TimberWolf::MountPort(TimberWolfStock, Section, Local));
            CHECK(!TimberWolfStock.IsActive(Mount) || Place == TimberWolf::PortForMount(TimberWolfStock, Mount));
            Authored[static_cast<std::size_t>(Mount)] = TimberWolf::PortExit(Place, IsLeft(Section));
        }
    for (int A = 0; A < 14; ++A)
        for (int B = A + 1; B < 14; ++B)
            CHECK(Apart(Authored[static_cast<std::size_t>(A)], Authored[static_cast<std::size_t>(B)]) > 10.f);
    CHECK(TimberWolf::PortForMount(TimberWolfStock, -1) == EPort::None && TimberWolf::PortForMount(TimberWolfStock, SocketCount) == EPort::None);

    // Local slot 1 is the shoulder bank on every pod that carries missiles, and only there.
    for (const auto& Pod : PodLayouts)
    {
        FLoadout Fit;
        CHECK(Fit.SetPreset(Pod.Section, Pod.Preset));
        bool bMissiles = false;
        for (int Local = 0; Local < MaxSectionSockets; ++Local)
        {
            bMissiles |= Pod.Kind(Local) == ESocketKind::Missile;
            CHECK((TimberWolf::MountPort(Fit, Pod.Section, Local) == EPort::ShoulderRack) ==
                (Local == 1 && Pod.Kind(Local) == ESocketKind::Missile));
        }
        CHECK(!bMissiles || Pod.Kind(1) == ESocketKind::Missile);
    }

    // The stock arm: the large laser's muzzle 65 cm above the medium's on one vertical, 4.95 m out from the
    // centreline, barely ahead of the eye and well beneath it.
    const auto Eye = ReferenceEye;
    for (const bool bLeft : {true, false})
    {
        const auto Upper = TimberWolf::PortExit(EPort::ArmUpper, bLeft), Lower = TimberWolf::PortExit(EPort::ArmLower, bLeft);
        CHECK(std::fabs((Upper.Z - Lower.Z) - 65.39f) < .1f && std::fabs(Upper.X - Lower.X) < .5f && std::fabs(Upper.Y - Lower.Y) < .8f);
        CHECK((Upper.Y < 0.f) == bLeft && std::fabs(std::fabs(Upper.Y) - 495.2f) < .4f);
        CHECK(std::fabs(Upper.X - (Eye.X + 3.25f)) < .1f && std::fabs(Upper.Z - (Eye.Z - 344.14f)) < .1f);
    }

    // Torso energy: the S and BH pods fire from the low cheek mount the Prime's pulse laser uses, ahead of and
    // below the eye. The A and M pods fire from a level row of three across the shoulder, above and behind it.
    const auto Port = [](ERegion Section, const char* Donor, ESocketKind Kind, int Ordinal)
    {
        FLoadout Fit;
        Fit.SetPreset(Section, DonorPreset(Section, Donor));
        for (int Local = 0; Local < MaxSectionSockets; ++Local)
            if (LayoutFor(Section, Fit.GetPreset(Section)).Kind(Local) == Kind && Ordinal-- == 0)
                return TimberWolf::MountPort(Fit, Section, Local);
        return EPort::None;
    };
    CHECK(Port(ERegion::RightTorso, "TBR-S", ESocketKind::Energy, 0) == EPort::CheekLaser);
    CHECK(Port(ERegion::LeftTorso, "TBR-BH", ESocketKind::Energy, 0) == EPort::CheekLaser);
    CHECK(Port(ERegion::RightTorso, "TBR-BH", ESocketKind::Energy, 0) == EPort::CheekLaser);
    CHECK(Port(ERegion::LeftTorso, "TBR-Prime", ESocketKind::Energy, 0) == EPort::CheekLaser);
    for (const bool bLeft : {true, false})
    {
        const auto Cheek = TimberWolf::PortExit(EPort::CheekLaser, bLeft);
        CHECK(Cheek.Z < Eye.Z - 150.f && Cheek.X > Eye.X + 62.5f && std::fabs(std::fabs(Cheek.Y) - 115.f) < .3f);
        const auto Inner = TimberWolf::PortExit(EPort::ShoulderInner, bLeft), Middle = TimberWolf::PortExit(EPort::ShoulderMiddle, bLeft),
            Outer = TimberWolf::PortExit(EPort::ShoulderOuter, bLeft);
        CHECK(Inner.Z == Middle.Z && Middle.Z == Outer.Z && Inner.X == Middle.X && Middle.X == Outer.X);
        CHECK(Inner.Z > Eye.Z + 175.f && Inner.X < Eye.X - 300.f && Inner.Z - Cheek.Z > 337.5f);
        CHECK(std::fabs(Inner.Y) < std::fabs(Middle.Y) && std::fabs(Middle.Y) < std::fabs(Outer.Y));
        CHECK(std::fabs(std::fabs(Middle.Y - Inner.Y) - 97.5f) < 3.f && std::fabs(std::fabs(Outer.Y - Middle.Y) - 98.f) < .6f);
    }
    for (const auto& [Section, Donor] : {std::pair<ERegion, const char*>{ERegion::LeftTorso, "TBR-A"},
        std::pair<ERegion, const char*>{ERegion::LeftTorso, "TBR-M"}, std::pair<ERegion, const char*>{ERegion::RightTorso, "TBR-M"}})
    {
        CHECK(Port(Section, Donor, ESocketKind::Energy, 0) == EPort::ShoulderInner);
        CHECK(Port(Section, Donor, ESocketKind::Energy, 1) == EPort::ShoulderMiddle);
        CHECK(Port(Section, Donor, ESocketKind::Energy, 2) == EPort::ShoulderOuter);
    }

    // Missiles: the shoulder bank is highest, farthest out and farthest back. A second rack sits lower, inboard
    // and forward of it; a third sits inboard of the second and above it.
    for (const bool bLeft : {true, false})
    {
        const auto Bank = TimberWolf::PortExit(EPort::ShoulderRack, bLeft);
        for (const EPort Second : {EPort::TorsoRack15, EPort::TorsoRack6, EPort::InnerRack6})
        {
            const auto Rack = TimberWolf::PortExit(Second, bLeft);
            CHECK(Rack.Z < Bank.Z - 25.f && std::fabs(Rack.Y) < std::fabs(Bank.Y) - 50.f && Rack.X > Bank.X + 45.f);
        }
        const auto Six = TimberWolf::PortExit(EPort::TorsoRack6, bLeft), Inner = TimberWolf::PortExit(EPort::InnerRack6, bLeft);
        CHECK(std::fabs(Inner.Y) < std::fabs(Six.Y) - 30.f && Inner.Z > Six.Z + 40.f);
    }
    CHECK(Port(ERegion::LeftTorso, "TBR-S", ESocketKind::Missile, 1) == EPort::TorsoRack15);
    CHECK(Port(ERegion::RightTorso, "TBR-D", ESocketKind::Missile, 0) == EPort::TorsoRack15);
    CHECK(Port(ERegion::RightTorso, "TBR-D", ESocketKind::Missile, 1) == EPort::ShoulderRack);
    CHECK(Port(ERegion::LeftTorso, "TBR-BH2", ESocketKind::Missile, 1) == EPort::TorsoRack6);
    CHECK(Port(ERegion::LeftTorso, "TBR-BH2", ESocketKind::Missile, 2) == EPort::InnerRack6);
    CHECK(Port(ERegion::RightTorso, "TBR-BH2", ESocketKind::Missile, 2) == EPort::InnerRack6);
    CHECK(Port(ERegion::LeftTorso, "TBR-C", ESocketKind::AMS, 0) == EPort::AMS);
}
}

static void TestVictorAC5Fit()
{
    constexpr auto Ammo = EAmmo::AC5;
    CHECK(RoundsPerBin(Ammo) == 30 && DragonSlayerStock.AmmoBins(ERegion::RightTorso, Ammo) == 0);
    for (int Mount = 0; Mount < SocketCount; ++Mount)
    {
        auto Victor = DragonSlayerStock;
        auto Timber = TimberWolfStock;
        CHECK(Victor.SetWeapon(Mount, AutoCannon5.Id) == (Mount == 1 || Mount == 3));
        CHECK(!Timber.SetWeapon(Mount, AutoCannon5.Id) && !Timber.OffersAmmo(Ammo));
    }

    auto Fit = DragonSlayerStock;
    CHECK(Fit.SetWeapon(1, AutoCannon5.Id) && Fit.SetWeapon(3, AutoCannon5.Id));
    CHECK(Fit.DefaultGroup(1) == 2 && Fit.DefaultGroup(3) == 2);
    CHECK(Fit.AmmoBins(ERegion::RightTorso, Ammo) == 1 && Fit.AmmoBins(ERegion::RightTorso, EAmmo::Gauss) == 0);
    // Two eight-ton guns plus one shared ton replace the stock 15-ton Gauss and its two bins.
    CHECK(Fit.IsDeployable() && Fit.TotalTons() == DragonSlayerStock.TotalTons());
    CHECK(Fit.SetAmmoBins(ERegion::RightTorso, Ammo, 0) && Fit.SetAmmoBins(ERegion::LeftLeg, Ammo, 1));

    // Exercise the stable IDs and optional full-section ammo row used by the version-one bay save.
    auto Reloaded = DragonSlayerStock;
    for (int Mount = 0; Mount < SocketCount; ++Mount)
        if (Fit.IsActive(Mount)) CHECK(Reloaded.SetWeapon(Mount, Fit.ItemIdAt(Mount)));
    FAmmoBins Row{};
    for (auto Region : MechChassis::AllRegions)
        Row[MechChassis::ToIndex(Region)] = static_cast<std::uint8_t>(Fit.AmmoBins(Region, Ammo));
    CHECK(Reloaded.SetAmmoLayout(Ammo, Row) && !Reloaded.AmmoIsAutomatic(Ammo));
    CHECK(Reloaded.WeaponAt(1) == Find("AutoCannon5") && Reloaded.WeaponAt(3) == Find("AutoCannon5"));
    CHECK(Reloaded.AmmoBins(ERegion::LeftLeg, Ammo) == 1 && Reloaded.AmmoBins(ERegion::RightTorso, Ammo) == 0);
    CHECK(Reloaded.TotalTons() == Fit.TotalTons());
    CHECK(DragonSlayerStock.WeaponAt(1) == Find(ISGaussRifle.Id) && !DragonSlayerStock.WeaponAt(3));
}

static void TestChassisFitting()
{
    using namespace Armory;
    auto Fit = DragonSlayerStock;
    CHECK(Fit.IsValid() && Fit.WeaponCount() == 5 && !Fit.HasPods(ERegion::RightTorso));
    CHECK(Fit.ActiveCount(ERegion::RightArm) == 2 && Fit.ActiveCount(ERegion::LeftTorso) == 2 && Fit.ActiveCount(ERegion::RightTorso) == 3);
    CHECK(!Fit.SetWeapon(0, ERMediumLaser.Id) && !Fit.SetWeapon(0, ISGaussRifle.Id));
    CHECK(!Fit.SetPreset(ERegion::LeftTorso, EPreset::AM) && !Fit.SetAmmoBins(ERegion::RightArm, EAmmo::MachineGun, 1));
    CHECK(Fit.SetWeapon(0, nullptr) && Fit.IsActive(0) && Fit.SetWeapon(0, ISMediumPulseLaser.Id));
    CHECK(Fit.SetWeapon(7, ISSRM6.Id) && Fit.SetWeapon(11, "AMS") && Fit.AMSMount() == 11);
    CHECK(Fit.AmmoBins(ERegion::RightTorso, EAmmo::Gauss) == 2 && Fit.AmmoBins(ERegion::LeftTorso, EAmmo::SRM) == 2);
    CHECK(Fit.SetAmmoBins(ERegion::RightTorso, EAmmo::Gauss, 0) && Fit.SetAmmoBins(ERegion::LeftLeg, EAmmo::Gauss, 1));
    TimberWolf::FArsenal Rack;
    CHECK(Rack.SetLoadout(Fit) && Rack.RemainingAmmo(EAmmo::Gauss) == 12 && Rack.RemainingAmmo(EAmmo::SRM) == 300);
    Rack.LoseSection(ERegion::LeftLeg);
    CHECK(Rack.RemainingAmmo(EAmmo::Gauss) == 0 && Rack.RemainingAmmo(EAmmo::SRM) == 300);
    CHECK(Fit.RestoreSection(ERegion::LeftArm, DragonSlayerStock) && SameId(Fit.ItemIdAt(0), PPC.Id));
    CHECK(!Fit.RestoreSection(ERegion::LeftArm, TimberWolfStock) && DragonSlayerStock.WeaponCount() == 5);
    // A third chassis can define different hardpoints using the same operations.
    auto Profile = VictorProfile;
    Profile.Id = "test-fixed";
    Profile.FixedStations[0] = ESocketKind::Missile;
    FLoadout Other(Profile);
    CHECK(Other.SetWeapon(0, ISSRM6.Id) && Other.IsValid() && !Other.SameChassis(Fit));
    CHECK(!Other.SetWeapon(0, PPC.Id) && !Other.RestoreSection(ERegion::LeftArm, Fit));
    auto HybridProfile = TimberWolfProfile;
    HybridProfile.Id = "test-omni";
    HybridProfile.FixedStations[0] = ESocketKind::Ballistic;
    FLoadout Hybrid(HybridProfile);
    CHECK(Hybrid.SetWeapon(0, MachineGun.Id) && Hybrid.SetPreset(ERegion::LeftArm, EPreset::E));
    CHECK(Hybrid.IsValid() && SameId(Hybrid.ItemIdAt(0), MachineGun.Id));
}

static void EnginesArmorAndTonnage()
{
    // Inner Sphere fits still use the XLR catalogue.
    const auto Available = InnerSphereEngines();
    CHECK(Available.size() == 69);
    CHECK((Available.front() == FEngine{EEngineType::XLR, 60}) && (Available.back() == FEngine{EEngineType::XLR, 400}));
    int Eligible = 0;
    for (std::size_t I = 0; I < Available.size(); ++I)
    {
        const auto Engine = Available[I];
        CHECK(Engine.Type == EEngineType::XLR && Engine.Rating == 60 + 5 * static_cast<int>(I) && IsCatalogEngine(Engine));
        CHECK(EngineAssemblyTons(Engine) == XLEngineTons[I] + (10 - Engine.IntegralSinks()));
        Eligible += DragonSlayerStock.CanInstallEngine(Engine) ? 1 : 0;
        // The Timber Wolf's engine is fixed: only its own Clan XL 375 reinstalls.
        CHECK(TimberWolfStock.CanInstallEngine(Engine) == (Engine == TimberWolfStock.GetEngine()));
    }
    CHECK((PiranhaStock.GetEngine() == FEngine{EEngineType::ClanXL, 180}));
    CHECK((SunderStock.GetEngine() == FEngine{EEngineType::XLR, 360}));
    CHECK(PiranhaStock.CanInstallEngine({EEngineType::ClanXL, 170}) && !SunderStock.CanInstallEngine({EEngineType::XLR, 350}));
    for (const auto Torso : {ERegion::LeftTorso, ERegion::RightTorso})
    {
        int Guns = 0;
        for (int Local = 0; Local < PiranhaStock.MountCount(Torso); ++Local)
            if (PiranhaStock.WeaponAt(PiranhaStock.MountIndex(Torso, Local))) ++Guns;
        CHECK(Guns == 6);
        const int Sixth = PiranhaStock.MountIndex(Torso, 5);
        CHECK(PiranhaStock.RegionForMount(Sixth) == Torso && SameId(PiranhaStock.ItemIdAt(Sixth), MachineGun.Id));
    }
    CHECK(SunderStock.ActiveCount(ERegion::Cockpit) == 1 && SunderStock.RegionForMount(20) == ERegion::Cockpit);
    const auto& Cheetah = BACHPRIMECStock;
    CHECK(Cheetah.Chassis().FixedEngine);
    CHECK((Cheetah.GetEngine() == FEngine{EEngineType::ClanXL, 240}));
    CHECK(Cheetah.FactoryOmniPodId(ERegion::Hull) == 30531);
    CHECK(Cheetah.FactoryOmniPodId(ERegion::LeftArm) == 30545);
    CHECK(SameId(Cheetah.FactoryOmniPodSet(ERegion::LeftArm), "ACH-B"));
    CHECK(PiranhaStock.FactoryOmniPodId(ERegion::LeftArm) == 0);
    CHECK(EngineSideSlots(EEngineType::ClanXL) == 2);
    CHECK((BSNVBRStock.GetEngine() == FEngine{EEngineType::Standard, 270}));
    CHECK(BSNVBRStock.LegacyXlrEngineType() == EEngineType::ClanXL &&
          BSNVBRStock.CanInstallEngine({EEngineType::ClanXL, 270}));
    CHECK(Cheetah.LegacyXlrEngineType() == Cheetah.GetEngine().Type &&
          VictorProfile.FactoryEngine.Type == EEngineType::XLR);
    CHECK(EngineAssemblyTons(BSNVBRStock.GetEngine()) == 20.5);
    CHECK(BSNVBRStock.JumpJetCount() == 3 && BSNVBRStock.GetSinkCount() == 17);
    auto Awesome = BAWS8QSStock;
    CHECK(Awesome.TotalTons() == 81. && Awesome.IsDeployable() && Awesome.ExternalSinkCount(ERegion::Cockpit) == 1);
    CHECK(Awesome.SetArmor(ERegion::Hull, 71, 16) && !Awesome.IsDeployable());
    MechChassis::FChassisDamageModel StandardEngineDamage(BSNVBRStock.FittedProtection());
    StandardEngineDamage.ApplyDamage(ERegion::LeftTorso, 1000.f);
    StandardEngineDamage.ApplyDamage(ERegion::RightTorso, 1000.f);
    CHECK(!StandardEngineDamage.IsMechDestroyed() && TimberWolf::HeatSinksFor(StandardEngineDamage).Count == 12);
    CHECK(Eligible == 49 && (TimberWolfStock.GetEngine() == FEngine{EEngineType::ClanXL, 375}));
    const std::pair<const FLoadout*, double> Factory[] = {{&TimberWolfStock, 63. + 460. / 38.4}, {&DragonSlayerStock, 79.9375},
        {&StalkerStock, 78.5}, {&CenturionStock, 46.}, {&CatapultStock, 58.5}, {&TrebuchetStock, 44.}, {&LocustStock, 17.},
        {&PiranhaStock, 20.}, {&SunderStock, 90.}};
    for (std::size_t I = 0; I < std::size(Factory); ++I) CHECK(FactoryFits[I] == Factory[I].first);
    for (std::size_t I = std::size(Factory); I < FactoryFits.size(); ++I)
    {
        CHECK(FactoryFits[I]->IsDeployable());
        CHECK(FactoryIndex(*FactoryFits[I]) == static_cast<int>(I));
    }
    for (const auto& [Stock, Tons] : Factory)
    {
        CHECK(Stock->GetEngine() == Stock->Chassis().FactoryEngine && Stock->IsDeployable());
        CHECK(std::abs(Stock->TotalTons() - Tons) < 1.e-8);
    }
    auto Victor = DragonSlayerStock;
    CHECK((Victor.GetEngine() == FEngine{EEngineType::XLR, 330}));
    CHECK(!Victor.SetEngine({EEngineType::XLR, 155}) && !Victor.SetEngine({EEngineType::XLR, 332}) && !Victor.SetEngine({EEngineType::XLR, 405}));
    // Inner Sphere fits still reject the legacy engine types at the fitting boundary.
    for (const int Retired : {0, 1, 2})
        CHECK(!Victor.SetEngine({static_cast<EEngineType>(Retired), 330}));
    CHECK(std::abs(Victor.TotalTons() - 79.9375) < 1.e-8 && Victor.WeaponTons() == 29. && Victor.AmmoTons() == 4.);
    CHECK(Victor.SetEngine({EEngineType::XLR, 400}) && !Victor.IsDeployable());
    CHECK(std::abs(Victor.TotalTons() - (79.9375 + EngineAssemblyTons({EEngineType::XLR, 400}) - EngineAssemblyTons({EEngineType::XLR, 330}))) < 1.e-8);
    CHECK(SectionDiffers(Victor, DragonSlayerStock, ERegion::Hull));
    CHECK(Victor.RestoreSection(ERegion::Hull, DragonSlayerStock) && Victor.IsDeployable());
    CHECK(Victor.SetEngine({EEngineType::XLR, 160}) && !Victor.IsDeployable());
    CHECK(Victor.SetSinkCount(11) && Victor.IsDeployable());
    CHECK(std::abs(Victor.EngineSpeedScale() - 160. / 330.) < 1.e-8);
    CHECK(Victor.SetArmor(ERegion::LeftTorso, 40, 10));
    CHECK(!Victor.SetArmor(ERegion::LeftTorso, 63, 6) && !Victor.SetArmor(ERegion::Hull, -1, 0));
    CHECK(!Victor.SetArmor(ERegion::LeftArm, 40, 1) && !Victor.SetArmor(ERegion::Cockpit, 19, 0));
    CHECK(Victor.Armor(ERegion::LeftTorso) == 40 && Victor.Armor(ERegion::LeftTorso, true) == 10);
    CHECK(SectionDiffers(Victor, DragonSlayerStock, ERegion::LeftTorso));
    CHECK(Victor.RestoreSection(ERegion::LeftTorso, DragonSlayerStock));
    CHECK(Victor.Armor(ERegion::LeftTorso) == 48 && Victor.GetEngine().Rating == 160);
    auto Prime = TimberWolfStock;
    CHECK(Prime.SetArmor(ERegion::Hull, 74, 18) && !Prime.IsDeployable());
    CHECK(Prime.SetArmor(ERegion::Hull, 73, 18) && !Prime.IsDeployable());
    CHECK(Prime.SetArmor(ERegion::Hull, 72, 18) && Prime.IsDeployable());
    CHECK(Prime.SetWeapon(0, nullptr) && std::abs(Prime.TotalTons() - (TimberWolfStock.TotalTons() - 4.)) < 1.e-8);
    CHECK(Prime.SetPreset(ERegion::LeftTorso, EPreset::AM) && Prime.SetWeapon(4, "AMS"));
    CHECK(Prime.WeaponTons() == 17. && Prime.AmmoTons() == 4.); // Launcher costs 0.5 t, its bin 1 t.

    MechChassis::FChassisDamageModel Damage(DragonSlayerStock.FittedProtection());
    Damage.ApplyDamage(ERegion::Hull, 12.f, MechChassis::EArmorFacing::Rear);
    CHECK(Victor.SetArmor(ERegion::Hull, 58, 22));
    Damage.RefitProtection(Victor.FittedProtection());
    CHECK(Damage.GetHealth(ERegion::Hull).FrontArmor == 58.f && Damage.GetHealth(ERegion::Hull).RearArmor == 10.f);
    CHECK(Victor.SetArmor(ERegion::Hull, 58, 0));
    Damage.RefitProtection(Victor.FittedProtection());
    CHECK(Victor.SetArmor(ERegion::Hull, 58, 22));
    Damage.RefitProtection(Victor.FittedProtection());
    CHECK(Damage.GetHealth(ERegion::Hull).RearArmor == 10.f);
    Damage.Reset();
    CHECK(Damage.GetHealth(ERegion::Hull).RearArmor == 22.f);
    // XLR: the first side torso costs speed and engine cooling, the second destroys the mech.
    Damage.ApplyDamage(ERegion::LeftTorso, 1000.f);
    CHECK(!Damage.IsMechDestroyed() && TimberWolf::HeatSinksFor(Damage).Count > 0);
    Damage.ApplyDamage(ERegion::RightTorso, 1000.f);
    CHECK(Damage.IsMechDestroyed() && TimberWolf::HeatSinksFor(Damage).Count == 0);
    Damage.RefitProtection(DragonSlayerStock.FittedProtection());
    CHECK(Damage.IsMechDestroyed() && Damage.GetHealth(ERegion::LeftTorso).Armor == 0.f);
}

void InnerSphereChassisUpgrades()
{
    auto Fit = CenturionStock;
    const int Free = Fit.CriticalFit().FreeSlots;
    const double StandardMass = Fit.TotalTons();
    CHECK(!Fit.UsesEndo() && !Fit.UsesDoubleSinks() && Fit.GetSinkCount() == 10);
    CHECK(Fit.SetEndo(true) && Fit.CriticalFit().FreeSlots == Free - 14);
    CHECK(std::abs(Fit.TotalTons() - (StandardMass - 2.5)) < 1.e-8);
    CHECK(Fit.SetArmorMaterial(EArmorMaterial::Ferro) && Fit.CriticalFit().FreeSlots == Free - 28);
    CHECK(std::abs(Fit.ArmorTons() - 272. / 35.84) < 1.e-8);
    CHECK(Fit.Armor(ERegion::Hull) == CenturionStock.Armor(ERegion::Hull));
    // Its two external sinks double in two slots each; singles keep one.
    CHECK(Fit.SetDoubleSinks(true) && Fit.CriticalFit().FreeSlots == Free - 30 && Fit.IsDeployable());
    CHECK(Fit.SetSinkCount(11) && Fit.IsDeployable() && !Fit.SetSinkCount(9));
    CHECK(Fit.SetSinkCount(13) && !Fit.CriticalFit().bFits);
    CHECK(Fit.SetArmorMaterial(EArmorMaterial::LightFerro) && Fit.IsDeployable());
    CHECK(Fit.RestoreSection(ERegion::Hull, CenturionStock) && !SectionDiffers(Fit, CenturionStock, ERegion::Hull));
    CHECK(DefaultBayFit(CenturionStock).GetArmorMaterial() == EArmorMaterial::LightFerro);
    for (const auto* Stock : FactoryFits)
    {
        auto LightFerro = *Stock;
        const bool CanUpgrade = LightFerro.SetArmorMaterial(EArmorMaterial::LightFerro) && LightFerro.IsDeployable();
        CHECK(DefaultBayFit(*Stock).GetArmorMaterial() == (CanUpgrade ? EArmorMaterial::LightFerro : Stock->GetArmorMaterial()));
    }
    CHECK(TimberWolfStock.GetSinkCount() == 17 && !Fit.SetArmorMaterial(static_cast<EArmorMaterial>(3)));
    auto Prime = TimberWolfStock;
    CHECK(!Prime.SetEndo(true) && !Prime.SetDoubleSinks(false) && !Prime.SetArmorMaterial(EArmorMaterial::Ferro));

    for (const auto* Stock : FactoryFits)
    {
        auto Pinned = *Stock;
        const auto Before = Pinned.CriticalFit();
        Pinned.KeepSinkLocations();
        CHECK(Pinned.HasManualSinks() && Pinned.CriticalFit().ExternalSinks == Before.ExternalSinks);
        CHECK(Pinned.CriticalFit().bFits == Before.bFits);
    }
    auto Cat = BCTF3DStock;
    Cat.KeepSinkLocations();
    Cat.StripEquipment();
    CHECK(Cat.SetJumpJetLayout({}));
    FRegionSlots OneJet{};
    OneJet[MechChassis::ToIndex(ERegion::RightLeg)] = 1;
    CHECK(Cat.SetJumpJetLayout(OneJet));
    FRegionSlots Sinks{};
    Sinks[MechChassis::ToIndex(ERegion::LeftTorso)] = 1;
    CHECK(Cat.SetSinkLayout(Sinks, 0));
    const auto BeforeMove = Cat.CriticalFit();
    Sinks[MechChassis::ToIndex(ERegion::LeftTorso)] = 0;
    Sinks[MechChassis::ToIndex(ERegion::RightTorso)] = 1;
    CHECK(Cat.SetSinkLayout(Sinks, 0));
    CHECK(Cat.CriticalFit().FreeBySection[7] == BeforeMove.FreeBySection[7] - (Cat.UsesDoubleSinks() ? 2 : 1));
    CHECK(Cat.SetAmmoBins(ERegion::LeftTorso, EAmmo::UltraAC5, 5));
    CHECK(Cat.CriticalFit().ExternalSinks == Sinks && Cat.JumpJetLayout() == OneJet);

    const auto Victor = DragonSlayerStock.FittedProtection();
    const auto Cooling = TimberWolf::HeatSinksFor(MechChassis::FChassisDamageModel(Victor));
    CHECK(Victor.IntegralSinks == 10 && Victor.EngineMountedSinks == 3);
    CHECK(Victor.ExternalSinks[MechChassis::ToIndex(ERegion::LeftTorso)] == 1);
    CHECK(Cooling.Count == 14 && std::abs(Cooling.CoolingPerSecond - 2.75 * (1. + ClassicEfficiency::CoolRun)) < 1.e-8);

    // Losing the right torso, which holds no sinks, halves the 13 engine sinks' cooling and the 10 integral sinks' capacity.
    // The left torso's external sink keeps its own. Losing the left torso too is fatal and leaves no cooling.
    MechChassis::FChassisDamageModel Engine(Victor);
    const double Capacity = Cooling.Capacity;
    Engine.ApplyDamage(ERegion::RightTorso, 1000.f);
    const auto OneSide = TimberWolf::HeatSinksFor(Engine);
    CHECK(!Engine.IsMechDestroyed() && OneSide.Count == 14);
    CHECK(std::abs(OneSide.CoolingPerSecond - (13 * .20 * .5 + .15) * (1. + ClassicEfficiency::CoolRun)) < 1.e-8);
    CHECK(std::abs(OneSide.Capacity - (Capacity - 10 * 1.5 * .5)) < 1.e-8);
    Engine.ApplyDamage(ERegion::LeftTorso, 1000.f);
    const auto BothSides = TimberWolf::HeatSinksFor(Engine);
    CHECK(Engine.IsMechDestroyed() && BothSides.Count == 0 && BothSides.CoolingPerSecond == 0.);
}

void MechLabStarterArmor()
{
    for (const auto* Stock : {&TimberWolfStock, &DragonSlayerStock})
    {
        const auto Starter = MechLabStarterFit(Stock->Chassis());
        CHECK(Starter.IsDeployable() && Starter.GetEngine() == Stock->GetEngine());
        CHECK(Starter.WeaponCount() == 0 && !Starter.HasAMS() && Starter.AmmoTons() == 0.);
        for (const auto Region : MechChassis::AllRegions)
        {
            if (MechChassis::HasSeparateRearArmor(Region))
            {
                CHECK(Starter.Armor(Region, true) == 1);
                CHECK(Starter.Armor(Region) == Starter.ArmorCap(Region) - 1);
            }
            else
            {
                CHECK(Starter.Armor(Region, true) == 0 && Starter.Armor(Region) == Stock->Armor(Region));
            }
        }
    }
}

void StripMechLabEquipment()
{
    auto Fit = DragonSlayerStock;
    CHECK(Fit.SetWeapon(11, "AMS"));
    CHECK(Fit.SetAmmoBins(ERegion::LeftLeg, EAmmo::Gauss, 1));
    CHECK(Fit.SetArmor(ERegion::Hull, 62, 3));
    CHECK(Fit.SetEngine({EEngineType::XLR, 160}));
    CHECK(Fit.WeaponCount() == 5 && Fit.HasAMS() && Fit.AmmoTons() > 0.);
    Fit.StripEquipment();
    CHECK(Fit.IsDeployable() && Fit.WeaponCount() == 0 && !Fit.HasAMS() && Fit.AmmoTons() == 0.);
    CHECK((Fit.GetEngine() == FEngine{EEngineType::XLR, 160}));
    CHECK(Fit.Armor(ERegion::Hull) == 62 && Fit.Armor(ERegion::Hull, true) == 3);
    CHECK(Fit.SetWeapon(1, ISGaussRifle.Id) && Fit.AmmoBins(ERegion::RightTorso, EAmmo::Gauss) == 2);
    CHECK(Fit.AmmoBins(ERegion::LeftLeg, EAmmo::Gauss) == 0);

    auto Omni = TimberWolfStock;
    CHECK(Omni.SetPreset(ERegion::LeftTorso, EPreset::AM));
    Omni.StripEquipment();
    CHECK(Omni.GetPreset(ERegion::LeftTorso) == EPreset::AM && Omni.WeaponCount() == 0 && Omni.AmmoTons() == 0.);
}

void AmmoChoicesFollowFittedWeapons()
{
    auto Victor = MechLabStarterFit(VictorProfile);
    CHECK(Victor.SetWeapon(0, PPC.Id));
    for (const auto Kind : AmmoTypes) CHECK(!Victor.HasAmmoConsumer(Kind));

    CHECK(Victor.SetWeapon(1, ISGaussRifle.Id));
    CHECK(Victor.SetAmmoLayout(EAmmo::Gauss, {}));
    CHECK(Victor.HasAmmoConsumer(EAmmo::Gauss) && Victor.AmmoTons() == 0.);
    CHECK(!Victor.HasAmmoConsumer(EAmmo::ClanGauss));
    CHECK(Victor.SetWeapon(3, AutoCannon5.Id) && Victor.HasAmmoConsumer(EAmmo::AC5));
    CHECK(Victor.SetWeapon(11, "AMS") && Victor.HasAmmoConsumer(EAmmo::AMS));
    CHECK(Victor.SetWeapon(11, nullptr) && !Victor.HasAmmoConsumer(EAmmo::AMS));

    auto Timber = TimberWolfStock;
    CHECK(Timber.SetAmmoBins(ERegion::LeftLeg, EAmmo::MachineGun, 1));
    CHECK(Timber.SetWeapon(5, nullptr) && Timber.HasAmmoConsumer(EAmmo::MachineGun));
    CHECK(Timber.SetWeapon(6, nullptr) && !Timber.HasAmmoConsumer(EAmmo::MachineGun));
    CHECK(Timber.AmmoBins(ERegion::LeftLeg, EAmmo::MachineGun) == 1);
    CHECK(Timber.HasAmmoConsumer(EAmmo::LRM));
}

// Each technology's warehouse offers only its own guns: the Victor takes the IS machine gun and ER lasers, the Timber
// Wolf takes neither. An IS bin with no donor feed size holds the client's 2,300 rounds; the Clan one keeps 2,200.
static void NextStockWeapons()
{
    auto Victor = DragonSlayerStock;
    CHECK(Victor.SetWeapon(1, ISMachineGun.Id) && !Victor.SetWeapon(3, MachineGun.Id));
    CHECK(Victor.WeaponIndex(1) == static_cast<int>(TimberWolf::EWeapon::ISMachineGun) && Victor.HasAmmoConsumer(EAmmo::MachineGun));
    CHECK(Victor.SetWeapon(0, ISERLargeLaser.Id) && Victor.SetWeapon(6, ISERMediumLaser.Id) && !Victor.SetWeapon(8, ERMediumLaser.Id));
    CHECK(!Victor.SetWeapon(1, ISERLargeLaser.Id) && !Victor.SetWeapon(0, ISMachineGun.Id));
    CHECK(Victor.WeaponIndex(0) == static_cast<int>(TimberWolf::EWeapon::ISERLarge) &&
        Victor.WeaponIndex(6) == static_cast<int>(TimberWolf::EWeapon::ISERMedium));
    CHECK(Victor.BinCapacity(EAmmo::MachineGun) == 2300 && TimberWolfStock.BinCapacity(EAmmo::MachineGun) == 2200);
    auto Prime = TimberWolfStock;
    CHECK(!Prime.SetWeapon(5, ISMachineGun.Id) && !Prime.SetWeapon(0, ISERLargeLaser.Id) && !Prime.SetWeapon(2, ISERMediumLaser.Id));
    CHECK(Prime.SetWeapon(5, MachineGun.Id) && Prime.WeaponIndex(5) == static_cast<int>(TimberWolf::EWeapon::MachineGun));
}

int main()
{
    NextStockWeapons();
    InnerSphereChassisUpgrades();
    AmmoChoicesFollowFittedWeapons();
    MechLabStarterArmor();
    StripMechLabEquipment();
    EnginesArmorAndTonnage();
    TestChassisFitting();
    TestVictorAC5Fit();
    HangarCameraFitsChassisBounds();
    AmmoBinsFollowTheInstalledFit();
    RevertSectionClearsItsOwnMarker();
    StockMatchesPhysicalSockets();
    ChassisSpecificMounts();
    EveryDonorHasExactlyItsOwnFamilies();
    CompatibleGunsSurvivePresetChanges();
    SaveIdsRoundTripWithEmptyAndAutomaticStations();
    OnlyRealHardpointsConstrainTheFit();
    EveryDonorOpensTheClientsPorts();
    StockPortsKeepTheirNumbersAndPlaces();
    HeavyBallisticFireHelpers();
    std::printf("%s: ten Timber Wolf donors, real OmniPod families and socket fitting, %d failures\n", Failures ? "FAIL" : "PASS", Failures);
    return Failures ? 1 : 0;
}
