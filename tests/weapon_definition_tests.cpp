// Tests for Source/MechPrototype/WeaponDefinitions.h; no engine or framework needed.
//
// GCC:  g++ -std=c++17 -Wall -Wextra -pedantic -Werror -I Source/MechPrototype
//           tests/weapon_definition_tests.cpp Source/MechPrototype/ChassisModel.cpp -o weapon_definition_tests
//
// The live Timber Wolf and Victor installations share the verified range/weight table and classic efficiencies.

#include "TimberWolfArsenal.h"
#include "WeaponDefinitions.h"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace Armory;

namespace
{
int Failures = 0;

void Expect(bool bPassed, const char* Expression, const char* Context, int Line)
{
    if (!bPassed)
    {
        ++Failures;
        std::printf("FAIL line %d [%s]: %s\n", Line, Context, Expression);
    }
}

#define CHECK(Context, Condition) Expect((Condition), #Condition, (Context), __LINE__)

bool Near(double A, double B, double Tolerance = 1.e-9) { return std::fabs(A - B) <= Tolerance; }

// Everything about a weapon that a pilot could feel when firing it.
std::array<double, 18> Performance(const FWeaponDefinition& W)
{
    return {static_cast<double>(W.Mount), static_cast<double>(W.Delivery), W.DamagePerPull(), W.Heat, W.CycleSeconds(),
        W.Range.At(0.), W.Range.Optimal(), W.Range.Max(), W.Beam.Burn, W.Stream.SpreadDegrees, W.Projectile.MetersPerSecond,
        W.Projectile.Splash, W.Projectile.Charge, W.Projectile.JamChance, static_cast<double>(W.Projectile.Pellets),
        W.Missile.MetersPerSecond, W.Missile.SpreadDegrees, W.Impulse};
}

// What every fitted weapon gains: the permanent classic efficiencies. No chassis adds anything of its own.
constexpr std::array<FBonus, 1> ClassicBonuses = {{{EApplies::All, EStat::Cooldown, -ClassicEfficiency::FastFire}}};
constexpr std::array<FBonus, 1> FartherMissiles = {{{EApplies::Missile, EStat::Range, .25}}};

constexpr bool Catalogued(const char* Id)
{
    for (const FWeaponDefinition& Weapon : Catalogue)
        if (SameId(Weapon.Id, Id)) return true;
    return false;
}

// The definitions are usable in constant expressions, so a loadout can be checked when it is compiled.
static_assert(ERLargeLaser.Range.At(1110.) == .5, "an ER large does half damage midway through its falloff");
static_assert(Install(LRM20, FartherMissiles).Range.Points[1].Meters == 180., "a range bonus leaves the minimum range alone");
static_assert(Catalogued("GaussRifle") && !Catalogued("NoSuchWeapon"), "weapons are found by Id");

// The live installations as a pilot meets them: the catalogue's own figures with Fast Fire's 5% off each
// cooldown and nothing from the chassis. A machine gun's interval is its rate of fire, which Fast Fire leaves alone.
struct FLiveFigures
{
    TimberWolf::EWeapon Weapon;
    const char* Name;
    double Damage, Heat, Cooldown, Burn, Optimal, Max;
};
constexpr FLiveFigures Live[] = {
    {TimberWolf::EWeapon::ERLarge,     "ER LARGE",  11., 9.5, 4.0375, 1.25, 740., 1480.},
    {TimberWolf::EWeapon::ERMedium,    "ER MED",     6., 4.8, 3.8,    1.05, 400.,  800.},
    {TimberWolf::EWeapon::MediumPulse, "MED PULSE",  7., 3.7, 2.85,    .8,  330.,  561.},
    {TimberWolf::EWeapon::MachineGun,  "MG",         .1, 0.,   .1,     0.,  130.,  260.},
    {TimberWolf::EWeapon::LRM20,       "LRM 20",     1., 6.,  4.37,    0.,  900.,  900.},
    {TimberWolf::EWeapon::PPC,         "PPC",       10., 7.,  3.8,     0.,  540., 1080.},
    {TimberWolf::EWeapon::ISGauss,     "IS GAUSS",  15., 1.,  3.8,     0.,  660., 1320.},
    {TimberWolf::EWeapon::SRM6,        "SRM 6",    2.15, 3.4, 3.5625,  0.,  270.,  270.},
    {TimberWolf::EWeapon::ISMediumPulse,"IS MED PULSE", 6., 3.4, 2.66, .6, 220., 440.},
    {TimberWolf::EWeapon::LargePulseIS,"IS LARGE PULSE",10.,7.25,2.85,.67,365.,730.},
    {TimberWolf::EWeapon::LargePulseClan,"CLAN LARGE PULSE",12.,10.,3.04,1.09,600.,840.},
    {TimberWolf::EWeapon::ClanGauss, "GAUSS", 15., 1., 4.75, 0., 660., 1320.},
    {TimberWolf::EWeapon::AC5, "AC/5", 5., 1.5, 1.577, 0., 620., 1240.},
    {TimberWolf::EWeapon::ISMedium, "IS MED", 5., 3., 2.85, .9, 270., 540.},
    {TimberWolf::EWeapon::ISLarge, "IS LARGE", 9., 5.9, 3.325, 1., 450., 900.},
    {TimberWolf::EWeapon::ISLRM10, "LRM 10", 1., 4., 3.515, 0., 900., 900.},
    {TimberWolf::EWeapon::AC10, "AC/10", 10., 2.75, 2.375, 0., 450., 900.},
    {TimberWolf::EWeapon::ISLRM15, "LRM 15", 1., 5., 3.8, 0., 900., 900.},
    {TimberWolf::EWeapon::ISSmall, "IS SMALL", 3.25, 1.5, 2.1375, .75, 150., 300.},
    {TimberWolf::EWeapon::ClanERSmall, "ER SMALL", 5., 3., 3.04, .9, 200., 400.},
    {TimberWolf::EWeapon::AC20, "AC/20", 20., 5., 3.5625, 0., 300., 600.},
    {TimberWolf::EWeapon::SRM4, "SRM 4", 2.15, 2.7, 2.85, 0., 270., 270.},
    {TimberWolf::EWeapon::ISMachineGun, "IS MG", .1, 0., .1, 0., 130., 260.},
    {TimberWolf::EWeapon::ISERMedium, "IS ER MED", 5., 3.8, 3.42, .9, 360., 720.},
    {TimberWolf::EWeapon::ISERLarge, "IS ER LARGE", 9., 7., 3.8, 1., 675., 1350.},
    {TimberWolf::EWeapon::ISLB10X, "LB 10-X", 1., 1., 1.9, 0., 540., 1620.},
    {TimberWolf::EWeapon::ISUltraAC5, "UAC/5", 5., 1.5, 1.425, 0., 600., 1200.},
    {TimberWolf::EWeapon::ISERPPC, "IS ER PPC", 10., 12., 3.8, 0., 810., 1620.},
    {TimberWolf::EWeapon::ISSmallPulse, "IS SML PULSE", 4, 1.25, 1.9, 0.5, Armory::Client2017::Item<1012>().Range.Optimal(), Armory::Client2017::Item<1012>().Range.Max()},
    {TimberWolf::EWeapon::ISERSmallLaser, "IS ER SMALL", 3.75, 1.6, 2.375, 0.75, Armory::Client2017::Item<1045>().Range.Optimal(), Armory::Client2017::Item<1045>().Range.Max()},
    {TimberWolf::EWeapon::ClanSmallPulse, "CL SML PULSE", 5, 2.2, 2.28, 0.6, Armory::Client2017::Item<1214>().Range.Optimal(), Armory::Client2017::Item<1214>().Range.Max()},
    {TimberWolf::EWeapon::ClanERMicro, "ER MICRO", 2.4, 1.15, 2.1375, 0.75, Armory::Client2017::Item<1244>().Range.Optimal(), Armory::Client2017::Item<1244>().Range.Max()},
    {TimberWolf::EWeapon::ClanHeavySmall, "HVY SMALL", 6.5, 3.75, 3.04, 0.9, Armory::Client2017::Item<1246>().Range.Optimal(), Armory::Client2017::Item<1246>().Range.Max()},
    {TimberWolf::EWeapon::HeavyMediumLaser, "HVY MED", 10, 8, 3.99, 1.25, Armory::Client2017::Item<1247>().Range.Optimal(), Armory::Client2017::Item<1247>().Range.Max()},
    {TimberWolf::EWeapon::ClanHeavyLarge, "HVY LARGE", 18, 14.5, 5.225, 1.45, Armory::Client2017::Item<1248>().Range.Optimal(), Armory::Client2017::Item<1248>().Range.Max()},
    {TimberWolf::EWeapon::ISLRM20, "LRM 20", 1, 5.4, 4.085, 0, Armory::Client2017::Item<1002>().Range.Optimal(), Armory::Client2017::Item<1002>().Range.Max()},
    {TimberWolf::EWeapon::ISLRM5, "LRM 5", 1, 2.2, 3.0875, 0, Armory::Client2017::Item<1026>().Range.Optimal(), Armory::Client2017::Item<1026>().Range.Max()},
    {TimberWolf::EWeapon::ISSRM2, "SRM 2", 2.15, 1.45, 1.9, 0, Armory::Client2017::Item<1030>().Range.Optimal(), Armory::Client2017::Item<1030>().Range.Max()},
    {TimberWolf::EWeapon::ClanLRM5, "CL LRM 5", 1, 2.1, 3.325, 0, Armory::Client2017::Item<1218>().Range.Optimal(), Armory::Client2017::Item<1218>().Range.Max()},
    {TimberWolf::EWeapon::ClanLRM10, "CL LRM 10", 1, 4, 3.8, 0, Armory::Client2017::Item<1219>().Range.Optimal(), Armory::Client2017::Item<1219>().Range.Max()},
    {TimberWolf::EWeapon::ClanLRM15, "CL LRM 15", 1, 5, 4.085, 0, Armory::Client2017::Item<1220>().Range.Optimal(), Armory::Client2017::Item<1220>().Range.Max()},
    {TimberWolf::EWeapon::ClanSRM2, "CL SRM 2", 2, 1.45, 1.9, 0, Armory::Client2017::Item<1226>().Range.Optimal(), Armory::Client2017::Item<1226>().Range.Max()},
    {TimberWolf::EWeapon::ClanSRM4, "CL SRM 4", 2, 2.7, 2.85, 0, Armory::Client2017::Item<1227>().Range.Optimal(), Armory::Client2017::Item<1227>().Range.Max()},
    {TimberWolf::EWeapon::ClanSRM6, "CL SRM 6", 2, 3.4, 3.5625, 0, Armory::Client2017::Item<1228>().Range.Optimal(), Armory::Client2017::Item<1228>().Range.Max()},
    {TimberWolf::EWeapon::ERPPC, "ER PPC", 10, 13.5, 5 * .95, 0., Armory::Client2017::Item<1217>().Range.Optimal(), Armory::Client2017::Item<1217>().Range.Max()},
    {TimberWolf::EWeapon::LightPPC, "LIGHT PPC", 5.5, 4.5, 3 * .95, 0., Armory::Client2017::Item<1047>().Range.Optimal(), Armory::Client2017::Item<1047>().Range.Max()},
    {TimberWolf::EWeapon::HeavyPPC, "HEAVY PPC", 15, 13, 5 * .95, 0., Armory::Client2017::Item<1048>().Range.Optimal(), Armory::Client2017::Item<1048>().Range.Max()},
    {TimberWolf::EWeapon::SnubPPC, "SNUB PPC", 10, 8, 4 * .95, 0., Armory::Client2017::Item<1049>().Range.Optimal(), Armory::Client2017::Item<1049>().Range.Max()},
    {TimberWolf::EWeapon::StreakSRM2, "SSRM 2", 2, 1.4, 1.75 * .95, 0., Armory::Client2017::Item<1032>().Range.Optimal(), Armory::Client2017::Item<1032>().Range.Max()},
    {TimberWolf::EWeapon::StreakSRM4, "SSRM 4", 2, 2.8, 2.85 * .95, 0., Armory::Client2017::Item<1062>().Range.Optimal(), Armory::Client2017::Item<1062>().Range.Max()},
    {TimberWolf::EWeapon::StreakSRM6, "SSRM 6", 2, 3.5, 3.75 * .95, 0., Armory::Client2017::Item<1063>().Range.Optimal(), Armory::Client2017::Item<1063>().Range.Max()},
    {TimberWolf::EWeapon::ClanStreakSRM2, "C-SSRM 2", 1.7, 1.4, 2.0 * .95, 0., Armory::Client2017::Item<1232>().Range.Optimal(), Armory::Client2017::Item<1232>().Range.Max()},
    {TimberWolf::EWeapon::ClanStreakSRM4, "C-SSRM 4", 1.7, 2.7, 2.9 * .95, 0., Armory::Client2017::Item<1233>().Range.Optimal(), Armory::Client2017::Item<1233>().Range.Max()},
    {TimberWolf::EWeapon::ClanStreakSRM6, "C-SSRM 6", 1.7, 3.5, 3.8 * .95, 0., Armory::Client2017::Item<1234>().Range.Optimal(), Armory::Client2017::Item<1234>().Range.Max()},
    {TimberWolf::EWeapon::ISUltraAC2, "UAC/2", 2, 0.7, 0.7 * .95, 0., Armory::Client2017::Item<1053>().Range.Optimal(), Armory::Client2017::Item<1053>().Range.Max()},
    {TimberWolf::EWeapon::ISUltraAC10, "UAC/10", 5, 3, 2.5 * .95, 0., Armory::Client2017::Item<1054>().Range.Optimal(), Armory::Client2017::Item<1054>().Range.Max()},
    {TimberWolf::EWeapon::ISUltraAC20, "UAC/20", 6.6666, 6.0, 4.0 * .95, 0., Armory::Client2017::Item<1055>().Range.Optimal(), Armory::Client2017::Item<1055>().Range.Max()},
    {TimberWolf::EWeapon::ClanUltraAC2, "C-UAC/2", 2, 0.7, 0.7 * .95, 0., Armory::Client2017::Item<1204>().Range.Optimal(), Armory::Client2017::Item<1204>().Range.Max()},
    {TimberWolf::EWeapon::ClanUltraAC5, "C-UAC/5", 2.5, 1.5, 1.5 * .95, 0., Armory::Client2017::Item<1205>().Range.Optimal(), Armory::Client2017::Item<1205>().Range.Max()},
    {TimberWolf::EWeapon::UltraAutoCannon10, "C-UAC/10", 3.3334, 3, 2.5 * .95, 0., Armory::Client2017::Item<1206>().Range.Optimal(), Armory::Client2017::Item<1206>().Range.Max()},
    {TimberWolf::EWeapon::ClanUltraAC20, "C-UAC/20", 5, 5, 4.0 * .95, 0., Armory::Client2017::Item<1207>().Range.Optimal(), Armory::Client2017::Item<1207>().Range.Max()},
    {TimberWolf::EWeapon::NarcBeacon, "NARC", 0.1, 0, 7.0 * .95, 0., Armory::Client2017::Item<1029>().Range.Optimal(), Armory::Client2017::Item<1029>().Range.Max()},
    {TimberWolf::EWeapon::TAG, "TAG", 0, 0.0, 0.0 * .95, .1, Armory::Client2017::Item<1037>().Range.Optimal(), Armory::Client2017::Item<1037>().Range.Max()},
    {TimberWolf::EWeapon::SRM4Artemis, "SRM4 + ART", 2.15, 2.7, 3.0 * .95, 0., Armory::Client2017::Item<1039>().Range.Optimal(), Armory::Client2017::Item<1039>().Range.Max()},
    {TimberWolf::EWeapon::SRM6Artemis, "SRM6 + ART", 2.15, 3.4, 3.75 * .95, 0., Armory::Client2017::Item<1040>().Range.Optimal(), Armory::Client2017::Item<1040>().Range.Max()},
    {TimberWolf::EWeapon::LRM5Artemis, "LRM5 + ART", 1.0, 2.2, 3.25 * .95, 0., Armory::Client2017::Item<1041>().Range.Optimal(), Armory::Client2017::Item<1041>().Range.Max()},
    {TimberWolf::EWeapon::LRM10Artemis, "LRM10 + ART", 1.0, 3.6, 3.7 * .95, 0., Armory::Client2017::Item<1042>().Range.Optimal(), Armory::Client2017::Item<1042>().Range.Max()},
    {TimberWolf::EWeapon::LRM15Artemis, "LRM15 + ART", 1.0, 4.5, 4.0 * .95, 0., Armory::Client2017::Item<1043>().Range.Optimal(), Armory::Client2017::Item<1043>().Range.Max()},
    {TimberWolf::EWeapon::LRM20Artemis, "LRM20 + ART", 1.0, 5.4, 4.3 * .95, 0., Armory::Client2017::Item<1044>().Range.Optimal(), Armory::Client2017::Item<1044>().Range.Max()},
    {TimberWolf::EWeapon::LBXAutoCannon2, "LB 2-X", 1, 0.25, 0.65 * .95, 0., Armory::Client2017::Item<1050>().Range.Optimal(), Armory::Client2017::Item<1050>().Range.Max()},
    {TimberWolf::EWeapon::RotaryAutoCannon2, "RAC/2", 0.66, 2.0 / 10., (1. / 10.) * .95, 0., Armory::Client2017::Item<1058>().Range.Optimal(), Armory::Client2017::Item<1058>().Range.Max()},
    {TimberWolf::EWeapon::RotaryAutoCannon5, "RAC/5", 1.1, 3.25 / 10., (1. / 10.) * .95, 0., Armory::Client2017::Item<1059>().Range.Optimal(), Armory::Client2017::Item<1059>().Range.Max()},
    {TimberWolf::EWeapon::HeavyMachineGun, "HEAVY MG", 0.15, 0.0, 1. / 10.0, 0., Armory::Client2017::Item<1061>().Range.Optimal(), Armory::Client2017::Item<1061>().Range.Max()},
    {TimberWolf::EWeapon::MRM40, "MRM40", 1.0, 10, 4.5 * .95, 0., Armory::Client2017::Item<1067>().Range.Optimal(), Armory::Client2017::Item<1067>().Range.Max()},
    {TimberWolf::EWeapon::ClanLBXAutoCannon2, "C-LB 2-X", 1, 0.25, 0.65 * .95, 0., Armory::Client2017::Item<1200>().Range.Optimal(), Armory::Client2017::Item<1200>().Range.Max()},
    {TimberWolf::EWeapon::ClanLBXAutoCannon5, "C-LB 5-X", 1, 0.7, 1.25 * .95, 0., Armory::Client2017::Item<1201>().Range.Optimal(), Armory::Client2017::Item<1201>().Range.Max()},
    {TimberWolf::EWeapon::ClanLBXAutoCannon10, "C-LB 10-X", 1, 1.5, 2 * .95, 0., Armory::Client2017::Item<1202>().Range.Optimal(), Armory::Client2017::Item<1202>().Range.Max()},
    {TimberWolf::EWeapon::ClanLBXAutoCannon20, "C-LB 20-X", 1, 4.0, 3.5 * .95, 0., Armory::Client2017::Item<1203>().Range.Optimal(), Armory::Client2017::Item<1203>().Range.Max()},
    {TimberWolf::EWeapon::ClanLRM5Artemis, "C-LRM5 + ART", 1.0, 2.1, 3.5 * .95, 0., Armory::Client2017::Item<1222>().Range.Optimal(), Armory::Client2017::Item<1222>().Range.Max()},
    {TimberWolf::EWeapon::ClanLRM10Artemis, "C-LRM10 + ART", 1.0, 4.0, 4.0 * .95, 0., Armory::Client2017::Item<1223>().Range.Optimal(), Armory::Client2017::Item<1223>().Range.Max()},
    {TimberWolf::EWeapon::ClanLRM15Artemis, "C-LRM15 + ART", 1.0, 5.0, 4.3 * .95, 0., Armory::Client2017::Item<1224>().Range.Optimal(), Armory::Client2017::Item<1224>().Range.Max()},
    {TimberWolf::EWeapon::ClanLRM20Artemis, "C-LRM20 + ART", 1.0, 6.0, 4.6 * .95, 0., Armory::Client2017::Item<1225>().Range.Optimal(), Armory::Client2017::Item<1225>().Range.Max()},
    {TimberWolf::EWeapon::ClanSRM4Artemis, "C-SRM4 + ART", 2.0, 2.7, 3.0 * .95, 0., Armory::Client2017::Item<1230>().Range.Optimal(), Armory::Client2017::Item<1230>().Range.Max()},
    {TimberWolf::EWeapon::ClanSRM6Artemis, "C-SRM6 + ART", 2.0, 3.4, 3.75 * .95, 0., Armory::Client2017::Item<1231>().Range.Optimal(), Armory::Client2017::Item<1231>().Range.Max()},
    {TimberWolf::EWeapon::ClanNarcBeacon, "C-NARC", 0.1, 0, 7.0 * .95, 0., Armory::Client2017::Item<1235>().Range.Optimal(), Armory::Client2017::Item<1235>().Range.Max()},
    {TimberWolf::EWeapon::ClanTAG, "C-TAG", 0, 0.0, 0.0 * .95, .1, Armory::Client2017::Item<1236>().Range.Optimal(), Armory::Client2017::Item<1236>().Range.Max()},
    {TimberWolf::EWeapon::ClanLightMachineGun, "C-LIGHT MG", 0.085, 0.0, 1. / 10.0, 0., Armory::Client2017::Item<1242>().Range.Optimal(), Armory::Client2017::Item<1242>().Range.Max()},
    {TimberWolf::EWeapon::ClanHeavyMachineGun, "C-HEAVY MG", 0.14, 0.0, 1. / 10.0, 0., Armory::Client2017::Item<1243>().Range.Optimal(), Armory::Client2017::Item<1243>().Range.Max()},
    {TimberWolf::EWeapon::ClanATM6, "C-ATM6", 2.0, 4.1, 4 * .95, 0., Armory::Client2017::Item<1250>().Range.Optimal(), Armory::Client2017::Item<1250>().Range.Max()},
    {TimberWolf::EWeapon::ClanATM9, "C-ATM9", 2.0, 5.8, 5 * .95, 0., Armory::Client2017::Item<1251>().Range.Optimal(), Armory::Client2017::Item<1251>().Range.Max()},
    {TimberWolf::EWeapon::ClanATM12, "C-ATM12", 2.0, 7.5, 5.0 * .95, 0., Armory::Client2017::Item<1252>().Range.Optimal(), Armory::Client2017::Item<1252>().Range.Max()},
    {TimberWolf::EWeapon::AC2, "AC/2", 2., .5, .7 * .95, 0., Armory::Client2017::Item<1018>().Range.Optimal(), Armory::Client2017::Item<1018>().Range.Max()},
};

void LiveArsenalAgrees()
{
    CHECK("arsenal", Armory::LiveWeapons.size() == sizeof(Live) / sizeof(Live[0]));
    for (const FLiveFigures& Want : Live)
    {
        const TimberWolf::FWeaponSpec& Spec = TimberWolf::Weapons[static_cast<std::size_t>(Want.Weapon)];
        const char* Name = Want.Name;
        CHECK(Name, Spec.Type == Want.Weapon && std::strcmp(Spec.Name, Want.Name) == 0);
        CHECK(Name, Near(Spec.Damage, Want.Damage) && Near(Spec.Heat, Want.Heat) && Near(Spec.InstalledHeat(), Want.Heat));
        CHECK(Name, Near(Spec.Cooldown, Want.Cooldown) && Near(Spec.Burn, Want.Burn));
        CHECK(Name, Near(Spec.OptimalMeters, Want.Optimal) && Near(Spec.MaxMeters, Want.Max));

        // The same figures follow from the weapon's definition and the classic bonuses, at every range.
        const FWeaponDefinition& Base = TimberWolf::WeaponDefinition(Want.Weapon);
        const FWeaponDefinition Fitted = Install(Base, ClassicBonuses);
        CHECK(Name, &Base == Find(Base.Id) && Fitted.Mount == Spec.Category);
        CHECK(Name, std::strcmp(Fitted.Name, Spec.Name) == 0 && Near(Fitted.Damage, Spec.Damage) && Near(Fitted.Heat, Spec.Heat));
        if (Fitted.Delivery == EDelivery::Stream) CHECK(Name, Near(Fitted.CycleSeconds(), Spec.Cooldown));
        else CHECK(Name, Near(Fitted.Cooldown, Spec.Cooldown));
        CHECK(Name, Near(Fitted.Beam.Burn, Spec.Burn));
        for (double Meters = -10.; Meters <= Spec.MaxMeters + 50.; Meters += 7.5)
            CHECK(Name, Near(Fitted.Range.At(Meters), TimberWolf::DamageFraction(Spec, Meters)));
    }
    CHECK("order", std::strcmp(Catalogue[static_cast<std::size_t>(TimberWolf::EWeapon::LRM20)].Id, "LRM20") == 0);

    // Nothing shortens a missile's cooldown but Fast Fire, and nothing stretches a machine gun's reach.
    const TimberWolf::FWeaponSpec& Rack = TimberWolf::Weapons[static_cast<std::size_t>(TimberWolf::EWeapon::LRM20)];
    const TimberWolf::FWeaponSpec& Gun = TimberWolf::Weapons[static_cast<std::size_t>(TimberWolf::EWeapon::MachineGun)];
    CHECK("LRM 20", Near(Rack.Cooldown, 4.6 * .95) && Near(Rack.Cooldown, 4.37) && Near(Rack.MinFullDamageMeters, 180.));
    CHECK("MG", Near(Gun.OptimalMeters, 130.) && Near(Gun.MaxMeters, 260.) && Near(TimberWolf::DamageFraction(Gun, 195.), .5));

    CHECK("MG", Near(TimberWolf::MachineGunSpread, .84) && TimberWolf::StockMGAmmo == 2200);
    CHECK("LRM 20", TimberWolf::RackSize == 20 && TimberWolf::MissilesPerVolley == 2 && Near(TimberWolf::VolleyDelay, .05));
    CHECK("LRM 20", Near(TimberWolf::IndirectLRMMetersPerSecond, 175.) && Near(TimberWolf::DirectLRMMetersPerSecond, 245.));
    CHECK("LRM 20", Near(TimberWolf::IndirectLRMSpread, 6.95) && Near(TimberWolf::DirectLRMSpread, 5.05));
    CHECK("LRM 20", TimberWolf::StockLRMAmmo == 480 && LRM20.Missile.bGuided && Near(LRM20.DamagePerPull(), 20.));
}

// The next stock roster's Inner Sphere guns: client items 1024, 1046 and 1005, appended to the stable firing order,
// on the live machine-gun feed and the existing IS burn voices.
void NextStockWeapons()
{
    using TimberWolf::EWeapon;
    const auto& Gun = Client2017::Item<1024>();
    CHECK("IS MG", ISMachineGun.ClientItemId == 1024 && std::strcmp(Gun.Name, "MachineGun") == 0 &&
        Gun.Faction == EFaction::InnerSphere && Gun.Hardpoint == Client2017::EHardpoint::Ballistic);
    CHECK("IS MG", ISMachineGun.Faction == EFaction::InnerSphere && ISMachineGun.Mount == EMount::Ballistic &&
        ISMachineGun.Tons == .5 && MachineGun.Tons == .25 && ISMachineGun.Slots == 1);
    CHECK("IS MG", ISMachineGun.Delivery == EDelivery::Stream && SameId(ISMachineGun.Ammo, MachineGun.Ammo) && ISMachineGun.AmmoPerShot == 1);
    CHECK("IS MG", Near(ISMachineGun.Stream.SpreadDegrees, .6) && Near(MachineGun.Stream.SpreadDegrees, .84) &&
        Near(ISMachineGun.Damage, MachineGun.Damage) && Near(ISMachineGun.CycleSeconds(), MachineGun.CycleSeconds()));
    CHECK("IS MG", SameId(ISMachineGun.Look.FireSound, "MGTick") && SameId(ISMachineGun.Look.Mesh, MachineGun.Look.Mesh));

    CHECK("IS ER", ISERLargeLaser.ClientItemId == 1005 && ISERMediumLaser.ClientItemId == 1046 &&
        ISERLargeLaser.Faction == EFaction::InnerSphere && ISERMediumLaser.Faction == EFaction::InnerSphere);
    CHECK("IS ER", ISERLargeLaser.Tons == 5. && ISERLargeLaser.Slots == 2 && ISERMediumLaser.Tons == 1. && ISERMediumLaser.Slots == 1);
    CHECK("IS ER", SameId(ISERLargeLaser.Look.FireSound, ISLargeLaser.Look.FireSound) &&
        SameId(ISERLargeLaser.Look.PairedFireSound, ISLargeLaser.Look.PairedFireSound) &&
        SameId(ISERMediumLaser.Look.FireSound, ISMediumLaser.Look.FireSound) &&
        SameId(ISERMediumLaser.Look.PairedFireSound, ISMediumLaser.Look.PairedFireSound));

    // Appended after SRM 4, so every earlier firing index, saved group and network slot keeps its meaning.
    CHECK("order", SameId(LiveWeapons[21]->Id, ISSRM4.Id) && SameId(LiveWeapons[22]->Id, ISMachineGun.Id) &&
        SameId(LiveWeapons[23]->Id, ISERMediumLaser.Id) && SameId(LiveWeapons[24]->Id, ISERLargeLaser.Id));
    CHECK("order", &TimberWolf::WeaponDefinition(EWeapon::ISMachineGun) == Find(ISMachineGun.Id) &&
        &TimberWolf::WeaponDefinition(EWeapon::ISERLarge) == Find(ISERLargeLaser.Id));
    int Streams = 0;
    for (std::size_t I = 0; I < LiveWeapons.size(); ++I)
    {
        // The walker refuses its art while any live weapon lacks a firing sound.
        CHECK(LiveWeapons[I]->Id, *LiveWeapons[I]->Look.FireSound != '\0' && LiveWeapons[I]->ClientItemId > 0);
        for (std::size_t J = 0; J < I; ++J) CHECK(LiveWeapons[I]->Id, LiveWeapons[J]->ClientItemId != LiveWeapons[I]->ClientItemId);
        Streams += TimberWolf::IsMachineGun(static_cast<EWeapon>(I)) ? 1 : 0;
    }
    CHECK("streams", Streams == 5 && TimberWolf::IsMachineGun(EWeapon::MachineGun) && TimberWolf::IsMachineGun(EWeapon::ISMachineGun));
}

void BonusesStack()
{
    // Two bonuses to one figure add before they multiply, and a bonus for another mount is ignored.
    const std::array<FBonus, 3> Bonuses = {{
        {EApplies::Energy, EStat::Cooldown, -.10}, {EApplies::All, EStat::Cooldown, -.05}, {EApplies::Missile, EStat::Cooldown, -.50}}};
    CHECK("stacking", Near(Install(ERLargeLaser, Bonuses).Cooldown, 4.25 * .85));
    CHECK("stacking", Near(Install(LRM20, Bonuses).Cooldown, 4.6 * .45));
    const std::array<FBonus, 2> Reaching = {{{EApplies::Energy, EStat::Range, .10}, {EApplies::Energy, EStat::Duration, -.20}}};
    const FWeaponDefinition Long = Install(ERLargeLaser, Reaching);
    CHECK("range", Near(Long.Range.Optimal(), 814.) && Near(Long.Range.Max(), 1628.) && Near(Long.Beam.Burn, 1.));
    CHECK("range", Near(Install(PPC, Reaching).Range.Points[1].Meters, 90.) && Near(Install(PPC, Reaching).Range.Optimal(), 594.));
}

void NewKindsFit()
{
    const auto& AC5 = TimberWolf::WeaponDefinition(TimberWolf::EWeapon::AC5);
    CHECK("AC/5", &AC5 == Find("AutoCannon5") && AC5.ClientItemId == 1019 && AC5.Faction == EFaction::InnerSphere);
    CHECK("AC/5", AC5.Mount == EMount::Ballistic && AC5.Delivery == EDelivery::Projectile && AC5.Tons == 8. && AC5.Slots == 4);
    CHECK("AC/5", AC5.AmmoPerShot == 1 && SameId(AC5.Ammo, "AC5Ammo") && AC5.Projectile.MetersPerSecond == 1300.);
    CHECK("AC/5", AC5.Projectile.Shells == 1 && AC5.Projectile.Pellets == 1 && AC5.Projectile.Charge == 0.);
    CHECK("AC/5", SameId(AC5.Look.FireSound, "AC5Fire") && SameId(AC5.Look.Mesh, "SM_AutoCannon"));
    CHECK("AC/5", SameId(AC5.Look.ArmorSound, "AC5Armor") && SameId(AC5.Look.TerrainSound, "AC5Terrain"));
    CHECK("AC/5", AC5.DamagePerPull() * AC5.Range.At(620.) == 5. && AC5.DamagePerPull() * AC5.Range.At(930.) == 2.5 &&
        AC5.Range.At(1240.) == 0. && AC5.Range.At(1241.) == 0.);
    // An ultra autocannon's three shells make up its ten points, and its second pull can jam it.
    CHECK("UAC/10", Near(UltraAutoCannon10.DamagePerPull(), 10., .001) && UltraAutoCannon10.Projectile.ExtraShots == 1);
    CHECK("UAC/10", Near(UltraAutoCannon10.CycleSeconds(), 2.5 + 2 * .11) && UltraAutoCannon10.Projectile.bFalls);
    CHECK("UAC/10", Near(UltraAutoCannon10.Projectile.JamChance, .17) && Near(UltraAutoCannon10.Projectile.JamSeconds, 5.));
    CHECK("LB 10-X", Near(LBXAutoCannon10.DamagePerPull(), 10.) && LBXAutoCannon10.Projectile.Pellets == 10);
    // A Gauss rifle charges before it fires and bursts if it is destroyed.
    CHECK("GAUSS", Near(GaussRifle.Projectile.Charge, .75) && Near(GaussRifle.CycleSeconds(), 5.75) && Near(GaussRifle.Projectile.MetersPerSecond, 2000.));
    CHECK("GAUSS", Near(GaussRifle.ExplodeDamage, 20.) && !GaussRifle.Projectile.bFalls);
    CHECK("ER PPC", ERPPC.Mount == EMount::Energy && ERPPC.Delivery == EDelivery::Projectile);
    CHECK("ER PPC", Near(ERPPC.Projectile.Splash, .25) && ERPPC.AmmoPerShot == 0);
    CHECK("IS ER PPC", ISERPPC.ClientItemId == 1006 && ISERPPC.IsPPC() && ISERPPC.Faction == EFaction::InnerSphere &&
        Near(ISERPPC.Range.At(30.), 1.) && Near(ISERPPC.Range.At(1215.), .5) &&
        Near(ISERPPC.Projectile.MetersPerSecond, 2400.) && ISERPPC.Projectile.Splash == 0.);
    CHECK("PPC", PPC.Range.At(0.) == 0. && PPC.Range.At(89.999) == 0. && PPC.Range.At(90.) == 1.);
    CHECK("PPC", Near(PPC.Range.At(810.), .5) && PPC.Range.At(1080.1) == 0.);
    CHECK("lasers", Near(HeavyMediumLaser.CycleSeconds(), 4.2 + 1.25) && Near(ERSmallLaser.Range.Max(), 400.));

    // The Clans' lasers and the Inner Sphere's are different weapons, and both are kept.
    CHECK("factions", ERLargeLaser.Faction == EFaction::Clan && ISERLargeLaser.Faction == EFaction::InnerSphere);
    CHECK("factions", ISERLargeLaser.Damage < ERLargeLaser.Damage && ISERLargeLaser.Heat < ERLargeLaser.Heat);
    CHECK("factions", ISERLargeLaser.CycleSeconds() < ERLargeLaser.CycleSeconds() && ISERLargeLaser.Range.Max() < ERLargeLaser.Range.Max());
    CHECK("factions", GaussRifle.Faction == EFaction::Clan && Find("ISGaussRifle")->Faction == EFaction::InnerSphere &&
        ISGaussRifle.Slots == 7 && ISGaussRifle.Cooldown == 4.);
    // No entry repeats another under a different name: two weapons differ in how they perform or what they cost.
    for (const FWeaponDefinition& A : Catalogue)
        for (const FWeaponDefinition& B : Catalogue)
            CHECK(A.Id, &A == &B || A.Faction != B.Faction || !(Performance(A) == Performance(B) && A.Tons == B.Tons && A.Slots == B.Slots));

    for (const FWeaponDefinition& Weapon : Catalogue)
    {
        CHECK(Weapon.Id, Find(Weapon.Id) == &Weapon);
        const auto* Original = Client2017::Find(Weapon.ClientItemId);
        CHECK(Weapon.Id, Original && Weapon.Tons == Original->Tons + (Original->InheritsFrom ? 1 : 0) && Weapon.Slots == Original->Slots + (Original->InheritsFrom ? 1 : 0) &&
            Weapon.Faction == Original->Faction && Weapon.HeatScale.ReferenceHeat == Original->Heat);
        CHECK(Weapon.Id, (Weapon.IsTAG() ? Weapon.Damage == 0. : Weapon.Damage > 0.) && Weapon.Tons > 0. && Weapon.Slots > 0 && Weapon.Range.Max() > 0.);
        CHECK(Weapon.Id, (Weapon.AmmoPerShot > 0) == (Weapon.Ammo[0] != '\0'));
        CHECK(Weapon.Id, Weapon.CycleSeconds() > 0.);
    }
}

void ImportedStockAlpha()
{
    TimberWolf::FOnlineMounts Online{};
    Online.fill(true);
    TimberWolf::FArsenal Arsenal;
    CHECK("Piranha deploy", Arsenal.SetLoadout(PiranhaStock));
    CHECK("Piranha half-ton bins", PiranhaStock.AmmoTons() == 1. && Arsenal.RemainingAmmo(EAmmo::MachineGun) == 2200);
    const auto PiranhaFire = Arsenal.Advance(1. / 60., TimberWolf::AlphaBit, Online);
    int Bullets = 0, Burning = 0;
    for (const auto& Shot : PiranhaFire)
    {
        Bullets += Shot.Rounds;
        Burning += Shot.BeamDamage > 0.;
    }
    CHECK("Piranha 12 machine guns plus 3 beams", Bullets == 12 && Burning == 3 &&
        Arsenal.RemainingAmmo(EAmmo::MachineGun) == 2188);

    CHECK("Sunder deploy", Arsenal.SetLoadout(SunderStock));
    CHECK("Sunder full bins", Arsenal.RemainingAmmo(EAmmo::AC20) == 20 && Arsenal.RemainingAmmo(EAmmo::SRM) == 300);
    const auto SunderFire = Arsenal.Advance(1. / 60., TimberWolf::AlphaBit, Online);
    CHECK("Sunder AC20 and head/CT SRM4", SunderFire[0].Rounds == 1 && SunderFire[5].Missiles == 4 &&
        SunderFire[16].Missiles == 4 && SunderFire[20].Missiles == 4 &&
        Arsenal.RemainingAmmo(EAmmo::AC20) == 19 && Arsenal.RemainingAmmo(EAmmo::SRM) == 288);
    Arsenal.LoseSection(MechChassis::ERegion::LeftTorso);
    CHECK("surviving ammunition by section", Arsenal.RemainingAmmo(EAmmo::AC20) == Arsenal.AC20Rounds[MechChassis::ERegion::RightTorso] &&
        Arsenal.RemainingAmmo(EAmmo::SRM) == Arsenal.SRMRounds[MechChassis::ERegion::RightTorso]);

    CHECK("Blackjack deploys its single full AC/2 bin", Arsenal.SetLoadout(BBJ1Stock) &&
        Arsenal.RemainingAmmo(EAmmo::AC2) == 100);
    Arsenal.Advance(1. / 60., TimberWolf::AlphaBit, Online);
    CHECK("Blackjack twin AC/2s spend one round each", Arsenal.RemainingAmmo(EAmmo::AC2) == 98);
    Arsenal.LoseSection(ERegion::Hull);
    CHECK("loss of CT bin empties AC/2 feed", Arsenal.RemainingAmmo(EAmmo::AC2) == 0);

    struct FStreakTrial { const FLoadout& Fit; int Mount; EAmmo Feed; };
    const FStreakTrial StreakTrials[] = {
        {BAWS9MStock, 0, EAmmo::StreakSRM}, {BNSRWPStock, 5, EAmmo::StreakSRM}, {BANHMBStock, 4, EAmmo::StreakSRM},
        {BIFRPRIMEStock, 2, EAmmo::ClanStreakSRM}, {BACWPStock, 4, EAmmo::ClanStreakSRM}, {BACHAStock, 0, EAmmo::ClanStreakSRM}};
    for (const auto& Trial : StreakTrials)
    {
        CHECK("Streak factory fit deploys", Arsenal.SetLoadout(Trial.Fit));
        const auto* Gun = Trial.Fit.WeaponAt(Trial.Mount);
        CHECK("factory hardpoint is a lock-required rack", Gun && Gun->Missile.bNeedsLock);
        if (!Gun) continue;
        const auto Feed = Trial.Feed;
        const int Initial = Arsenal.RemainingAmmo(Feed);
        const int Unguided = Arsenal.RemainingAmmo(EAmmo::SRM);
        TimberWolf::FOnlineMounts RackOnly{};
        RackOnly[Trial.Mount] = true;
        const auto Fire = [&](double LockedRange) {
            return Arsenal.Advance(1. / 60., TimberWolf::AlphaBit, RackOnly, true, false,
                TimberWolf::StockHeatSinks(), true, LockedRange)[Trial.Mount].Missiles;
        };
        CHECK("unlocked and out-of-range pulls refuse to fire", Fire(-1.) == 0 && Fire(Gun->Range.Max() + 1.) == 0);
        CHECK("a refused pull spends no ammo, heat or recycle", Arsenal.RemainingAmmo(Feed) == Initial &&
            Arsenal.Heat == 0. && Arsenal.Cycles[Trial.Mount].ReadyAt == 0.);
        CHECK("held trigger launches a single complete locked salvo at maximum range",
            Initial >= Gun->Missile.Salvo && Fire(Gun->Range.Max()) == Gun->Missile.Salvo && Fire(100.) == 0);
        CHECK("only the dedicated Streak bin supplied the salvo", Arsenal.RemainingAmmo(Feed) == Initial - Gun->Missile.Salvo &&
            Arsenal.RemainingAmmo(EAmmo::SRM) == Unguided && Arsenal.Heat > 0.);
    }

    auto Nova = BNCTBStock;
    CHECK("Nova Cat B loads five LRM bins in each donor torso", Arsenal.SetLoadout(Nova) &&
        Nova.AmmoBins(ERegion::LeftTorso, EAmmo::LRM) == 5 && Nova.AmmoBins(ERegion::RightTorso, EAmmo::LRM) == 5 &&
        Arsenal.RemainingAmmo(EAmmo::LRM) == 2400);
    CHECK("moving two LRM bins into the remaining left torso slots deploys at stock tonnage",
        Nova.SetAmmoBins(ERegion::RightTorso, EAmmo::LRM, 3) && Nova.SetAmmoBins(ERegion::LeftTorso, EAmmo::LRM, 7) &&
        Nova.TotalTons() == BNCTBStock.TotalTons() && Nova.IsDeployable());
    CHECK("moving a third bin at the same tonnage exceeds the fitted left torso space",
        Nova.SetAmmoBins(ERegion::RightTorso, EAmmo::LRM, 2) && Nova.SetAmmoBins(ERegion::LeftTorso, EAmmo::LRM, 8) &&
        Nova.TotalTons() == BNCTBStock.TotalTons() && !Nova.CriticalFit().bFits && !Nova.IsDeployable());
    CHECK("the draft rejects bin counts above the torso and arm section capacities",
        Nova.AmmoBinLimit(ERegion::LeftTorso) == 12 && !Nova.SetAmmoBins(ERegion::LeftTorso, EAmmo::LRM, 13) &&
        Nova.AmmoBinLimit(ERegion::LeftArm) == 10 && !Nova.SetAmmoBins(ERegion::LeftArm, EAmmo::LRM, 11));
}

void RotaryNeedsSpinAndMatchingAmmo()
{
    using namespace TimberWolf;
    FArsenal Rack;
    CHECK("stock Annihilator", Rack.SetLoadout(BANH1PStock));
    FOnlineMounts Online{};
    Online[0] = true;
    const int Small = Rack.RemainingAmmo(EAmmo::RotaryAC2);
    const int Large = Rack.RemainingAmmo(EAmmo::RotaryAC5);
    CHECK("two independent reserves", Small > 0 && Large > 0);
    const auto Initial = Rack.Advance(.5, AlphaBit, Online)[0];
    CHECK("short pull spends no shells", Initial.Rounds == 0 && Rack.RemainingAmmo(EAmmo::RotaryAC5) == Large);
    const auto Running = Rack.Advance(.5, AlphaBit, Online)[0];
    CHECK("spun-up RAC/5 spends only its caliber", Running.Rounds > 0 &&
        Rack.RemainingAmmo(EAmmo::RotaryAC5) == Large - Running.Rounds && Rack.RemainingAmmo(EAmmo::RotaryAC2) == Small);
    CHECK("released rotary stops", Rack.Advance(2.1, 0, Online)[0].Rounds == 0);
    CHECK("a stopped barrel must spin up again", Rack.Advance(.5, AlphaBit, Online)[0].Rounds == 0);
}

void UltraBurstCycles()
{
    using namespace TimberWolf;
    struct FTrial { const FLoadout& Fit; int Mount; EAmmo Feed; };
    auto ISRefit = BNSR9SStock;
    CHECK("IS pilot can fit, supply and deploy a UAC/10", ISRefit.SetWeapon(0, ISUltraAC10.Id) &&
        ISRefit.SetAmmoBins(ERegion::RightLeg, EAmmo::UltraAC10, 1) && ISRefit.IsDeployable());
    const FTrial Trials[] = {
        {BNSR10PStock,1,EAmmo::UltraAC2}, {ISRefit,0,EAmmo::UltraAC10}, {BNSR9SStock,0,EAmmo::UltraAC20},
        {BDWFUVStock,0,EAmmo::ClanUltraAC2}, {BADRDStock,1,EAmmo::ClanUltraAC5},
        {BCOUDStock,1,EAmmo::ClanUltraAC10}, {BDWFWStock,3,EAmmo::ClanUltraAC20}};
    for (const auto& Trial : Trials)
    {
        FArsenal Rack;
        CHECK("deploy Ultra fit", Rack.SetLoadout(Trial.Fit));
        FOnlineMounts Online{};
        Online[Trial.Mount] = true;
        const auto* Gun = Trial.Fit.WeaponAt(Trial.Mount);
        const int Count = Gun->Projectile.Shells;
        const int Before = Rack.RemainingAmmo(Trial.Feed);
        const auto First = Rack.Advance(1./120., AlphaBit, Online)[Trial.Mount];
        CHECK("one release at muzzle time", First.Starts == 1 && First.Rounds == 1 && Before > Count);
        const auto Tail = Rack.Advance(.47, 0, Online)[Trial.Mount];
        CHECK("release completes volley", Tail.Starts == 0 && Tail.Rounds == Count - 1 &&
            Rack.RemainingAmmo(Trial.Feed) == Before - Count);
        for (int I = 0; I < Tail.Rounds; ++I)
            CHECK("shell time inside its 120 Hz step", std::abs(Tail.RoundTime(I,0.) - (I+1)*.11) < .00834);
        Rack.QueueAlpha();
        CHECK("fresh tap starts a second volley before recycle", Rack.Advance(1./120., AlphaBit, Online)[Trial.Mount].Starts == 1);
        Rack.Advance(.4, 0, Online);
        CHECK("two pulls consume exactly two bursts", Rack.RemainingAmmo(Trial.Feed) == Before - 2 * Count);
        CHECK("held fire cannot manufacture another tap", Rack.Advance(1./120., AlphaBit, Online)[Trial.Mount].Starts == 0);
        Rack.Rearm();
        Rack.Advance(1./120., AlphaBit, Online);
        Rack.LoseSection(Trial.Fit.RegionForMount(Trial.Mount));
        CHECK("lost barrel stops the pending shells", Rack.Advance(.4, 0, Online)[Trial.Mount].Rounds == 0);
    }
    FArsenal Partial;
    CHECK("partial Clan Ultra/20 fit", Partial.SetLoadout(BDWFWStock));
    auto& LastBin = Partial.AdditionalUltraRounds.back();
    LastBin = {};
    LastBin[ERegion::Hull] = 2;
    FOnlineMounts Single{};
    Single[3] = true;
    const auto Last = Partial.Advance(.45, AlphaBit, Single)[3];
    CHECK("two available rounds produce only two physical shells", Last.Rounds == 2 && Last.bSpentLastRound &&
        LastBin.Total() == 0 && Partial.Cycles[3].ShellsLeft == 0 && Partial.Cycles[3].ReadyAt > Partial.Time);

    CHECK("Kodiak keeps both donor half bins", BKDK3CStock.BinCapacity(EAmmo::ClanUltraAC10Half) == 33 &&
        BKDK3CStock.BinCapacity(EAmmo::ClanUltraAC5Half) == 40 && BKDK3CStock.IsDeployable());
}

void StandardLaserRecordings()
{
    using TimberWolf::EWeapon;
    struct FExpected { EWeapon Weapon; const char* Recording; };
    constexpr FExpected Expected[] = {
        {EWeapon::ISSmall, "IS_Standard_Laser_Small"}, {EWeapon::ISMedium, "IS_Standard_Laser_Medium"},
        {EWeapon::ISLarge, "IS_Standard_Laser_Large"}, {EWeapon::ISERLarge, "IS_Standard_Laser_Large"},
        {EWeapon::ISERSmallLaser, "IS_ER_Laser_Small"}, {EWeapon::ISERMedium, "IS_ER_Laser_Medium"},
        {EWeapon::ClanERSmall, "Clan_ER_Laser_Small"}, {EWeapon::ERMedium, "Clan_ER_Laser_Medium"},
        {EWeapon::ERLarge, "Clan_ER_Laser_Large"},
    };
    for (const auto& Spec : TimberWolf::Weapons)
    {
        const char* Actual = StandardLaserFireSound(TimberWolf::WeaponDefinition(Spec.Type).ClientItemId);
        const char* Want = nullptr;
        for (const auto& Entry : Expected)
            if (Entry.Weapon == Spec.Type) Want = Entry.Recording;
        CHECK(Spec.Name, Want ? Actual && SameId(Actual, Want) : Actual == nullptr);
    }
}

void HistoricalCatalogue()
{
    int PreviousId = 0, Artemis = 0, Clan = 0;
    for (const auto& Original : Client2017::Weapons)
    {
        CHECK(Original.Name, Original.Id > PreviousId && Original.Tons > 0. && Original.Slots > 0);
        CHECK(Original.Name, Client2017::Find(Original.Id) == &Original);
        PreviousId = Original.Id;
        if (Original.Faction == EFaction::Clan) ++Clan;
        const auto& Curve = Original.Range;
        for (int I = 0; I < Curve.Count; ++I)
            CHECK(Original.Name, Near(Curve.At(Curve.Points[I].Meters), Curve.Points[I].Scale));
        CHECK(Original.Name, Curve.At(-.01) == 0. && Curve.At(Curve.Max() + .01) == 0.);
        if (const auto* Base = Client2017::Find(Original.InheritsFrom))
        {
            ++Artemis;
            CHECK(Original.Name, Original.Tons == Base->Tons && Original.Slots == Base->Slots &&
                Curve.Count == Base->Range.Count && Original.Hardpoint == Client2017::EHardpoint::Missile);
            for (double M = 0.; M <= Curve.Max(); M += 5.) CHECK(Original.Name, Curve.At(M) == Base->Range.At(M));
        }
    }
    CHECK("player catalogue", Client2017::Weapons.size() == 118 && Clan == 55 && Artemis == 14);
    CHECK("player catalogue", Client2017::Find(1998) == nullptr && Client2017::Find(1999) == nullptr);
    const auto& ATM = Client2017::Item<1252>().Range;
    CHECK("ATM 12 damage bands", ATM.Optimal() == 270. && ATM.At(119.999) == 0. && ATM.At(120.) == 1.5 &&
        ATM.At(295.) == 1.25 && ATM.At(499.) == 1. && ATM.At(525.) == .75 && ATM.At(1100.) == .5);
    const auto& ISRack = Client2017::Item<1002>().Range;
    CHECK("IS versus Clan LRM arming", ISRack.At(179.999) == 0. && ISRack.At(180.) == 1. && LRM20.Range.At(90.) == .25);
    CHECK("faction large pulses", Client2017::Item<1010>().Range.Optimal() == 365. && Client2017::Item<1010>().Tons == 7. &&
        Client2017::Item<1216>().Range.Optimal() == 600. && Client2017::Item<1216>().Tons == 6.);
    CHECK("limited classic policy", Client2017::ClassicVolley(1010) == EClassicVolley::Unrestricted &&
        Client2017::ClassicVolley(1216) == EClassicVolley::Unrestricted && Client2017::ClassicVolley(1047) == EClassicVolley::PPC);
}
}

int main()
{
    LiveArsenalAgrees();
    NextStockWeapons();
    BonusesStack();
    NewKindsFit();
    StandardLaserRecordings();
    HistoricalCatalogue();
    ImportedStockAlpha();
    UltraBurstCycles();
    RotaryNeedsSpinAndMatchingAmmo();
    if (Failures) std::printf("%d weapon definition check(s) failed\n", Failures);
    else std::printf("%zu historical weapons, %zu authored definitions and %zu live installation profiles passed.\n",
        Client2017::Weapons.size(), Catalogue.size(), LiveWeapons.size());
    return Failures ? 1 : 0;
}
