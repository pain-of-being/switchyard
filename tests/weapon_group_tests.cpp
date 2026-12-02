// Weapon-group tests for Source/MechPrototype/TimberWolfArsenal.h; no engine or framework needed.
//
// GCC:  g++ -std=c++17 -Wall -Wextra -pedantic -Werror -I Source/MechPrototype
//           Tests/weapon_group_tests.cpp Source/MechPrototype/ChassisModel.cpp -o weapon_group_tests

#include "TimberWolfArsenal.h"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace TimberWolf;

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

constexpr double Step = 1. / 120.;
constexpr unsigned GroupBit(int Group) { return 1u << (Group - 1); }

FOnlineMounts AllOnline()
{
    FOnlineMounts Online;
    Online.fill(true);
    return Online;
}

// When a mount last started, read back from its cycle.
double StartedAt(const FArsenal& Rack, int Mount)
{
    return Rack.Cycles[Mount].ReadyAt - Rack.Cycles[Mount].CycleLength;
}

struct FStartLog
{
    std::array<int, Hardpoints.size()> Starts{};
    std::array<double, Hardpoints.size()> First{};
    std::array<double, Hardpoints.size()> Second{};
};

// Holds a trigger mask for a span of frames and records every start.
FStartLog Hold(FArsenal& Rack, double Seconds, int Fps, unsigned Held, const FOnlineMounts& Online)
{
    FStartLog Log;
    const int Frames = static_cast<int>(std::lround(Seconds * Fps));
    for (int Frame = 0; Frame < Frames; ++Frame)
    {
        const auto Out = Rack.Advance(1. / Fps, Held, Online);
        for (int Mount = 0; Mount < static_cast<int>(Hardpoints.size()); ++Mount)
        {
            if (!Out[Mount].Starts) continue;
            (Log.Starts[Mount] == 0 ? Log.First : Log.Second)[Mount] = StartedAt(Rack, Mount);
            Log.Starts[Mount] += Out[Mount].Starts;
        }
    }
    return Log;
}

bool Near(double Actual, double Expected)
{
    return std::abs(Actual - Expected) < 1.e-8;
}

void TestFactoryGroups()
{
    const FGroupSetup Setup = FGroupSetup::Factory();
    for (int Mount = 0; Mount < static_cast<int>(Hardpoints.size()); ++Mount)
    {
        for (int Group = 1; Group <= GroupCount; ++Group)
            CHECK(Hardpoints[Mount].Socket, Setup.Has(Mount, Group) == (Group == Hardpoints[Mount].Group()));
    }
    CHECK("stock group sizes", Setup.Size(1) == 2 && Setup.Size(2) == 2 && Setup.Size(3) == 1 && Setup.Size(4) == 2 &&
        Setup.Size(5) == 2 && Setup.Size(6) == 0);
    CHECK("no chained groups", Setup.Chained == 0 && !Setup.IsChained(5));
    CHECK("default arsenal uses factory groups", FArsenal{}.Groups.Members == Setup.Members);
}

void TestStockWeaponProfiles()
{
    // Authored weapon data with classic pilot efficiencies.
    const double Damage[] = {11., 6., 7., .1, 1.};
    const double Heat[] = {9.5, 4.8, 3.7, 0., 6.};
    const double Burn[] = {1.25, 1.05, .8, 0., 0.};
    const double Cooldown[] = {4.0375, 3.8, 2.85, .1, 4.37};
    const double Optimal[] = {740., 400., 330., 130., 900.};
    const double Max[] = {1480., 800., 561., 260., 900.};
    for (std::size_t I = 0; I < Armory::FittableWeapons.size(); ++I)
    {
        const auto& Spec = Weapons[I];
        CHECK(Spec.Name, Near(Spec.Damage, Damage[I]) && Near(Spec.InstalledHeat(), Heat[I]));
        CHECK(Spec.Name, Near(Spec.Burn, Burn[I]) && Near(Spec.Cooldown, Cooldown[I]));
        CHECK(Spec.Name, Near(Spec.OptimalMeters, Optimal[I]) && Near(Spec.MaxMeters, Max[I]));
        CHECK(Spec.Name, DamageFraction(Spec, -1.) == 0. && DamageFraction(Spec, Max[I] + .01) == 0.);
        CHECK(Spec.Name, Near(DamageFraction(Spec, Optimal[I]), 1.));
        if (I < 4)
            CHECK(Spec.Name, Near(DamageFraction(Spec, 0.), 1.) &&
                Near(DamageFraction(Spec, (Max[I] + Optimal[I]) * .5), .5) && Near(DamageFraction(Spec, Max[I]), 0.));
    }
    CHECK("Clan LRM square-law ramp below 180 m, full damage through 900 m",
        Near(DamageFraction(Weapons[4], 0.), 0.) && Near(DamageFraction(Weapons[4], 45.), .0625) &&
        Near(DamageFraction(Weapons[4], 90.), .25) && Near(DamageFraction(Weapons[4], 180.), 1.) &&
        Near(DamageFraction(Weapons[4], 900.), 1.));
    CHECK("MG, locked direct and indirect catalogue spread",
        Near(MachineGunSpread,.84) && Near(DirectLRMSpread,5.05) && Near(IndirectLRMSpread,6.95));
    CHECK("direct and indirect launcher velocity", Near(DirectLRMMetersPerSecond,245.) && Near(IndirectLRMMetersPerSecond,175.));
    const ERegion Locations[] = {ERegion::LeftArm,ERegion::RightArm,ERegion::LeftArm,ERegion::RightArm,ERegion::LeftTorso,
                                ERegion::Hull,ERegion::RightTorso,ERegion::LeftTorso,ERegion::RightTorso,ERegion::LeftTorso,
                                ERegion::LeftTorso,ERegion::RightTorso,ERegion::RightTorso,ERegion::RightTorso, ERegion::LeftArm,ERegion::RightArm,ERegion::Hull};
    static_assert(std::size(Locations) == Armory::LegacySocketCount, "Every firing station needs a reference region");
    for (std::size_t I = 0; I < std::size(Locations); ++I) CHECK(Hardpoints[I].Socket, Armory::TimberWolfStock.RegionForMount(static_cast<int>(I)) == Locations[I]);
    CHECK("standard ammo load", StockMGAmmo == 2200 && StockLRMAmmo == 480);
}

void TestHeatDuringDischarge()
{
    FOnlineMounts Online{};
    Online[0] = true;
    FArsenal Rack;
    Rack.Heat = 10.;
    Rack.QueueGroup(1);
    const auto MidBurn = Rack.Advance(.5, 0, Online);
    CHECK("large beam meters damage and heat over its 1.25 s duration", Near(MidBurn[0].BeamDamage, 4.4) &&
        Near(Rack.Heat, 10. + .4 * 9.5 - .5 * CoolingPerSecond));
    Online[0] = false;
    const double BeforeLoss = Rack.Heat;
    const auto Aborted = Rack.Advance(.5, 0, Online);
    CHECK("destroyed arm stops both beam output and further heat", Aborted[0].BeamDamage == 0. &&
        Near(Rack.Heat, BeforeLoss - .5 * CoolingPerSecond));

    Rack = FArsenal{};
    Online[7] = true;
    Rack.Heat = 10.;
    Rack.LRMRounds[ERegion::RightTorso] = 5;
    Rack.LRMRounds[ERegion::LeftTorso] = 0;
    Rack.QueueGroup(5);
    const auto First = Rack.Advance(.05, 0, Online);
    CHECK("LRM heat per emitted pair", First[7].Missiles == 2 && Near(Rack.Heat, 10. + .6 - .05 * CoolingPerSecond));
    const auto Rest = Rack.Advance(.10, 0, Online);
    CHECK("a partial rack spends its last single missile and its proportionate heat", Rest[7].Missiles == 3 && Rack.Ammo(EWeapon::LRM20) == 0 &&
        Near(Rack.Heat, 10. + 5 * (6./20.) - .15 * CoolingPerSecond));
    CHECK("partial rack recycles from its last pair", Near(Rack.Cycles[7].ReadyAt, .10 + 4.37));
}

// Remove exactly the base discharge heat observed in this interval, including unfinished beams and racks.
double ExtraHeat(FArsenal& Rack, double Seconds, unsigned Held, const FOnlineMounts& Online)
{
    const double Before = Rack.Heat;
    const auto Out = Rack.Advance(Seconds, Held, Online, true, true, {17, 59.5, 0.});
    double Base = 0.;
    for (std::size_t I = 0; I < Out.size(); ++I)
    {
        const auto Type = Rack.MountedWeapon(static_cast<int>(I));
        if (!Type) continue;
        const auto& Spec = Weapons[static_cast<std::size_t>(*Type)];
        Base += Spec.Heat * (Out[I].BeamDamage / Spec.Damage + static_cast<double>(Out[I].Missiles) / RackSize);
    }
    return Rack.Heat - Before - Base;
}

void TestClassicVolley()
{
    FArsenal Rack;
    const auto Online = AllOnline();
    CHECK("stock alpha pays only base heat", Near(ExtraHeat(Rack, 1.5, AlphaBit, Online), 0.));
    auto Fit = Armory::TimberWolfStock;
    CHECK("third Clan ER large on a real arm socket", Fit.SetWeapon(2, Armory::ERLargeLaser.Id) && Rack.SetLoadout(Fit));
    Rack.Groups.Members[2] = static_cast<std::uint8_t>(GroupBit(2));
    constexpr double ThirdLarge = 10. * 4. * .18;
    for (int Gap : {0, 59, 60, 61})
    {
        Rack.Rearm();
        if (Gap)
            CHECK("first pair is free through its burn", Near(ExtraHeat(Rack, Gap*Step, GroupBit(1), Online), 0.));
        const unsigned Mask = Gap ? GroupBit(2) : GroupBit(1) | GroupBit(2) | AlphaBit;
        CHECK("third start is charged only inside the rolling half second, overlapping groups count once",
            Near(ExtraHeat(Rack, Step, Mask, Online), Gap < 60 ? ThirdLarge : 0.));
        CHECK("burn ticks and held triggers never charge again", Near(ExtraHeat(Rack, .65, 0, Online), 0.));
    }
    Rack.Rearm();
    Rack.ToggleChain(1);
    CHECK("a chained pair and a separately fired large stay individually free at half-second spacing",
        Near(ExtraHeat(Rack, .55, GroupBit(1) | GroupBit(2), Online), 0.));
    Rack.ToggleChain(1);
    Rack.Rearm();
    auto Missing = Online;
    Missing[0] = false;
    CHECK("offline barrels do not count against the limit", Near(ExtraHeat(Rack, Step, AlphaBit, Missing), 0.));
    CHECK("refit clears every start in the old volley", Rack.SetLoadout(Fit) &&
        Near(ExtraHeat(Rack, Step, AlphaBit, Missing), 0.));

    CHECK("energy donor", Fit.SetPreset(ERegion::LeftTorso, Armory::EPreset::EEE));
    FOnlineMounts Seven{};
    const int MediumMounts[] = {0,1,2,3,4,7,9};
    for (int I = 0; I < 7; ++I)
    {
        const int Mount = MediumMounts[I];
        CHECK("seven real energy ports", Fit.SetWeapon(Mount, I%2 ? Armory::ERMediumLaser.Id : Armory::MediumPulseLaser.Id));
        Seven[Mount] = true;
    }
    CHECK("install mixed ER medium and pulse lasers", Rack.SetLoadout(Fit));
    auto Six = Seven;
    Six[9] = false;
    CHECK("six mixed mediums free", Near(ExtraHeat(Rack, Step, AlphaBit, Six), 0.));
    for (int Fps : {30,60,144})
    {
        Rack.Rearm();
        double Extra = 0.;
        for (int F = 0; F < Fps; ++F) Extra += ExtraHeat(Rack, 1./Fps, AlphaBit, Seven);
        CHECK("seventh mixed medium pays one charge across frame rates", Near(Extra, .8*6.3*1.4));
    }

    FClassicVolleyHeat Volley;
    for (const auto* W : {&Armory::ISLargeLaser,&Armory::ISERLargeLaser,&Armory::ISLargeLaser,
                          &Armory::PPC,&Armory::ERPPC,&Armory::ERLargeLaser,&Armory::ERLargeLaser})
        Volley.Count(*W,true);
    for (int I=0; I<10; ++I)
        for (const auto* W : {&Armory::LRM20,&Armory::GaussRifle,&Armory::ERSmallLaser,&Armory::UltraAutoCannon10})
            Volley.Count(*W,true);
    CHECK("three IS larges and two PPCs are free, Gauss and unrelated client heat groups are exempt", Volley.ExtraHeat()==0.);
    Volley.Count(Armory::ISLargeLaser,true);
    Volley.Count(Armory::PPC,true);
    CHECK("fourth IS large and third mixed PPC use independent limits", Near(Volley.ExtraHeat(), .30*8.*4. + .18*14.5*7.));
    FClassicVolleyHeat Mediums;
    for (const auto* W : {&Armory::ISMediumLaser,&Armory::ISERMediumLaser,&Armory::ISMediumPulseLaser,
                          &Armory::MediumPulseLaser,&Armory::ERMediumLaser,&Armory::HeavyMediumLaser})
        Mediums.Count(*W, false);
    Mediums.Count(Armory::ISMediumLaser,true);
    CHECK("standard and extended medium families share six across tech bases", Near(Mediums.ExtraHeat(), .8*8.*2.));
}

void TestMountDispersion()
{
    FMountDispersion Solo, Mixed;
    for (int I=0; I<120; ++I)
    {
        Mixed.Next(5);
        if (I%3==0) Mixed.Next(8);
        const auto A=Solo.Next(7), B=Mixed.Next(7);
        CHECK("rack pattern is independent of interleaved MG and second launcher", A.U==B.U && A.V==B.V);
        CHECK("dispersion stays in the authored envelope", A.U>=0. && A.U<1. && A.V>=0. && A.V<1.);
    }
    Solo = {};
    const auto First = Solo.Next(7), Second = Solo.Next(7), Other = Solo.Next(8), Replayed = FMountDispersion{}.Next(7);
    CHECK("successive projectiles spread, paired racks differ and rearm repeats the first shot",
        First.U!=Second.U && First.V!=Other.V && First.U==Replayed.U && First.V==Replayed.V);
}

void TestActualRefireTimes()
{
    // Complete trigger-to-trigger intervals include the unchanged burn or the last LRM volley.
    struct FCase { int Mount; double Interval; };
    for (const FCase Test : {FCase{0, 5.2875}, {2, 4.85}, {4, 3.65}, {5, .1}, {7, 4.82}})
    {
        FOnlineMounts Online{};
        Online[Test.Mount] = true;
        const auto& Mount = Hardpoints[Test.Mount];
        for (const int Fps : {30, 60, 144})
        {
            FArsenal Rack;
            const auto Log = Hold(Rack, Test.Interval + .05, Fps, GroupBit(Mount.Group()), Online);
            CHECK(Mount.Socket, Log.Starts[Test.Mount] == 2 && Near(Log.First[Test.Mount], 0.));
            CHECK(Mount.Socket, Log.Second[Test.Mount] >= Test.Interval - 1.e-9 &&
                Log.Second[Test.Mount] <= Test.Interval + Step);
        }
    }
}

void TestSectionHeatSinks()
{
    MechChassis::FChassisDamageModel Model;
    const auto Stock = HeatSinksFor(Model);
    CHECK("17 Clan doubles and classic heat skills", Stock.Count == 17 && Near(Stock.Capacity,59.5) &&
        Near(Stock.CoolingPerSecond,3.91));
    auto Destroy = [&](ERegion Part) { Model.ApplyInternalDamage(Part, Model.GetHealth(Part).Structure); };
    Destroy(ERegion::LeftArm);
    const auto Arm = HeatSinksFor(Model);
    CHECK("a lost arm costs its fitted external double", Arm.Count == 16 && Near(Arm.Capacity,59.) && Near(Arm.CoolingPerSecond,3.68));
    Destroy(ERegion::LeftTorso);
    const auto Side = HeatSinksFor(Model);
    CHECK("one Clan XL side impairs the engine and keeps the opposite arm sink", Side.Count == 16 &&
        Near(Side.Capacity,49.) && Near(Side.CoolingPerSecond,1.955));
    FArsenal Rack;
    Rack.Heat = Side.Capacity;
    Rack.QueueGroup(4);
    Rack.Advance(Step, 0, AllOnline(), true, false, Side);
    CHECK("a capacity loss trips shutdown before cooling or another shot", Rack.Shutdown && Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == StockMGAmmo &&
        Near(Rack.Heat, Side.Capacity - Step * Side.CoolingPerSecond));
    Rack.Heat = Side.Capacity * .8;
    Rack.Advance(Step, 0, AllOnline(), true, false, Side);
    CHECK("damaged mech recovers against its current capacity", !Rack.Shutdown);
    Destroy(ERegion::RightTorso);
    const auto Wreck = HeatSinksFor(Model);
    CHECK("both engine sides lost leaves the chassis heat capacity and no dissipation",
        Wreck.Count == 0 && Near(Wreck.Capacity,36.) && Wreck.CoolingPerSecond == 0.);
    Model.Reset();
    CHECK("repair restores cooling and capacity", Near(HeatSinksFor(Model).CoolingPerSecond,3.91) && Near(HeatSinksFor(Model).Capacity,59.5));
}

void TestSectionAmmoLoss()
{
    const auto Online = AllOnline();
    FArsenal Rack;
    Rack.QueueGroup(5);
    Rack.QueueGroup(4);
    Rack.Advance(.5, 0, Online);
    CHECK("both launchers draw their first rack from the right torso", Rack.LRMRounds[ERegion::RightTorso] == 200 && Rack.LRMRounds[ERegion::LeftTorso] == 240);
    Rack.LoseSection(ERegion::LeftArm);
    CHECK("the arm has no ammunition bin", Rack.Ammo(EWeapon::LRM20) == 440 && Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == 2198);
    Rack.LoseSection(ERegion::RightTorso);
    Rack.LoseSection(ERegion::RightTorso);
    CHECK("RT loss removes its unused LRMs and the only MG bin", Rack.LRMRounds[ERegion::RightTorso] == 0 && Rack.LRMRounds[ERegion::LeftTorso] == 240 && Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == 0);
    Rack.Advance(4.5, 0, Online);
    Rack.QueueGroup(5);
    Rack.QueueGroup(4);
    const auto Next = Rack.Advance(Step, 0, Online);
    CHECK("left launcher feeds from its remaining bin, center MG is dry", Next[7].Missiles == 2 && Next[8].Missiles == 0 &&
        Next[5].Rounds == 0 && Rack.LRMRounds[ERegion::LeftTorso] == 220);
    Rack.Rearm();
    Rack.QueueGroup(5);
    Rack.QueueGroup(4);
    const auto Repaired = Rack.Advance(Step, 0, Online);
    CHECK("repair restores both bins and racks", Repaired[7].Missiles == 2 && Repaired[8].Missiles == 2 &&
        Rack.LRMRounds[ERegion::LeftTorso] == 240 && Rack.LRMRounds[ERegion::RightTorso] == 200 && Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == 2198);
}

void TestReservationsOnSectionLoss()
{
    const auto Online = AllOnline();
    FArsenal Rack;
    Rack.QueueGroup(5);
    Rack.Advance(Step,0,Online);
    Rack.LoseSection(ERegion::LeftTorso);
    Rack.LoseSection(ERegion::LeftTorso);
    CHECK("destroyed left rack releases only its unlaunched right-bin missiles", Rack.LRMRounds[ERegion::RightTorso] == 218 &&
        Rack.LRMRounds[ERegion::LeftTorso] == 0 && Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == 2200 && Rack.Cycles[7].MissilesLeft == 0 && Rack.Cycles[8].MissilesLeft == 18);
    const auto Surviving = Rack.Advance(.5,0,Online);
    CHECK("right rack finishes its reserved stream", Surviving[7].Missiles == 0 && Surviving[8].Missiles == 18 &&
        Rack.Ammo(EWeapon::LRM20) == 218);

    Rack.Rearm();
    Rack.LRMRounds[ERegion::RightTorso] = 5;
    FOnlineMounts OnlyLeft{};
    OnlyLeft[7] = true;
    Rack.QueueGroup(5);
    Rack.Advance(Step,0,OnlyLeft);
    CHECK("a reservation can span both bins, right first", Rack.LRMRounds[ERegion::RightTorso] == 0 && Rack.LRMRounds[ERegion::LeftTorso] == 225 &&
        Rack.Cycles[7].MissilesLeft == 18 && Rack.Cycles[7].ReservedMissiles[ERegion::RightTorso] == 3);
    Rack.LoseSection(ERegion::RightTorso);
    CHECK("losing the source bin also removes unlaunched rounds drawn from it", Rack.Cycles[7].MissilesLeft == 15);
    Rack.LoseSection(ERegion::RightTorso);
    const auto Mixed = Rack.Advance(.5,0,OnlyLeft);
    CHECK("surviving rack emits only the fifteen reserved left-bin missiles", Mixed[7].Missiles == 15 &&
        Rack.LRMRounds[ERegion::RightTorso] == 0 && Rack.LRMRounds[ERegion::LeftTorso] == 225);

    Rack.Rearm();
    Rack.LRMRounds[ERegion::RightTorso] = 5;
    Rack.LRMRounds[ERegion::LeftTorso] = 12;
    Rack.QueueGroup(5);
    Rack.Advance(Step,0,OnlyLeft);
    FOnlineMounts None{};
    Rack.Advance(Step,0,None);
    CHECK("temporarily offline rack returns unused rounds to their original bins", Rack.LRMRounds[ERegion::RightTorso] == 3 && Rack.LRMRounds[ERegion::LeftTorso] == 12);

    Rack.Rearm();
    Rack.LRMRounds[ERegion::RightTorso] = 21;
    Rack.LRMRounds[ERegion::LeftTorso] = 10;
    Rack.QueueGroup(5);
    Rack.Advance(Step,0,Online);
    Rack.LoseSection(ERegion::RightTorso);
    Rack.Advance(.5,0,None);
    CHECK("canceling both cross-fed streams never recreates a destroyed bin", Rack.LRMRounds[ERegion::RightTorso] == 0 && Rack.LRMRounds[ERegion::LeftTorso] == 9 &&
        Rack.Cycles[7].MissilesLeft == 0 && Rack.Cycles[8].MissilesLeft == 0);
}

void TestMembershipEditing()
{
    FGroupSetup Setup = FGroupSetup::Factory();
    Setup.Toggle(0, 6);
    CHECK("mount joins a second group", Setup.Has(0, 1) && Setup.Has(0, 6) && Setup.Size(6) == 1);
    Setup.Toggle(0, 6);
    CHECK("toggle twice restores", Setup.Members == FGroupSetup::Factory().Members);
    for (const auto& Bad : {std::pair<int, int>{Armory::SocketCount, 1}, {-1, 1}, {0, 0}, {0, 7}})
    {
        Setup.Toggle(Bad.first, Bad.second);
        CHECK("out-of-range edits are ignored", !Setup.Has(Bad.first, Bad.second));
    }
    CHECK("factory unchanged by bad edits", Setup.Members == FGroupSetup::Factory().Members);

    const auto Online = AllOnline();
    FArsenal Rack;
    Rack.Groups.Toggle(0, 1);
    Rack.Groups.Toggle(5, 1);
    Rack.QueueGroup(1);
    const auto Out = Rack.Advance(Step, 0, Online);
    CHECK("removed mount stays cold", Out[0].Starts == 0 && Out[1].Starts == 1);
    CHECK("added machine gun fires with group 1", Out[5].Starts == 1 && Out[5].Rounds == 1 && Out[6].Starts == 0);
}

void TestOverlapNeverDoubleFires()
{
    const auto Online = AllOnline();
    FArsenal Rack;
    Rack.Groups.Toggle(0, 6);
    const unsigned Everything = GroupBit(1) | GroupBit(6) | AlphaBit;
    Rack.QueueGroup(1);
    Rack.QueueGroup(6);
    Rack.QueueAlpha();
    const auto Log = Hold(Rack, 1.5, 60, Everything, Online);
    double Expected = 0.;
    for (int Mount = 0; Mount < static_cast<int>(Hardpoints.size()); ++Mount)
    {
        const auto Weapon = Rack.MountedWeapon(Mount);
        if (Weapon && *Weapon != EWeapon::MachineGun)
        {
            CHECK(Hardpoints[Mount].Socket, Log.Starts[Mount] == 1);
            Expected += Weapons[static_cast<std::size_t>(*Weapon)].InstalledHeat();
        }
    }
    CHECK("mount in group 1, group 6 and alpha starts once", Log.Starts[0] == 1 && std::abs(Log.First[0]) < 1.e-9);
    CHECK("held machine guns keep their 10 Hz cycle", Log.Starts[5] == 15 && Log.Starts[6] == 15);
    CHECK("each launcher reserved one full rack", Rack.Ammo(EWeapon::LRM20) == StockLRMAmmo - 2 * RackSize);
    // Cooling runs before the first starts and clamps at zero, so the opening step sheds nothing.
    CHECK("each burn and stream generates its full heat once", Near(Rack.Heat, Expected - CoolingPerSecond * (1.5 - Step)));
}

void TestAlphaStrike()
{
    auto Online = AllOnline();
    FArsenal Rack;
    Rack.QueueAlpha();
    auto Out = Rack.Advance(Step, 0, Online);
    for (int Mount = 0; Mount < static_cast<int>(Hardpoints.size()); ++Mount)
        CHECK(Hardpoints[Mount].Socket, Out[Mount].Starts == static_cast<int>(Rack.MountedWeapon(Mount).has_value()));
    CHECK("alpha spends one round per gun and one rack per launcher", Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == StockMGAmmo - 2 &&
        Rack.Ammo(EWeapon::LRM20) == StockLRMAmmo - 2 * RackSize);
    const double FirstBeamHeat = (2 * 9.5 / 1.25 + 2 * 4.8 / 1.05 + 3.7 / .8) * Step;
    CHECK("alpha opens with a beam slice and one pair from each launcher", Near(Rack.Heat, FirstBeamHeat + 2 * .6));
    Rack.Advance(1.5 - Step, 0, Online);
    CHECK("complete alpha generates 44.3 heat before dissipation", Near(Rack.Heat + CoolingPerSecond * (1.5-Step), 44.3));

    // Alpha also fires a mount that belongs to no group, but never an offline or dry one.
    Rack = FArsenal{};
    Rack.Groups.Toggle(2, 2);
    Online[4] = false;
    Rack.MGRounds = {};
    Rack.QueueAlpha();
    Out = Rack.Advance(Step, 0, Online);
    CHECK("ungrouped mount still answers alpha", Out[2].Starts == 1);
    CHECK("offline pulse laser holds", Out[4].Starts == 0);
    CHECK("dry machine guns hold", Out[5].Starts == 0 && Out[6].Starts == 0);
}

void TestChainFire()
{
    const auto Online = AllOnline();
    for (int Fps : {30, 60, 144})
    {
        FArsenal Rack;
        Rack.ToggleChain(1);
        const auto Log = Hold(Rack, 2.0, Fps, GroupBit(1), Online);
        CHECK("chain alternates lasers", Log.Starts[0] == 1 && Log.Starts[1] == 1);
        CHECK("first link fires at once", std::abs(Log.First[0]) < 1.e-9);
        CHECK("second link waits one chain delay at any frame rate", std::abs(Log.First[1] - ChainDelay) < 1.e-6);
    }

    FArsenal Rack;
    Rack.ToggleChain(1);
    Rack.QueueGroup(1);
    auto Out = Rack.Advance(Step, 0, Online);
    CHECK("a tap fires one link", Out[0].Starts == 1 && Out[1].Starts == 0);
    Rack.Advance(0.2, 0, Online);
    Rack.QueueGroup(1);
    Out = Rack.Advance(Step, 0, Online);
    CHECK("a tap inside the chain delay is ignored", Out[1].Starts == 0);
    Rack.Advance(0.4, 0, Online);
    Rack.QueueGroup(1);
    Out = Rack.Advance(Step, 0, Online);
    CHECK("the next tap fires the next link", Out[1].Starts == 1 && Out[0].Starts == 0);

    Rack.ToggleChain(1);
    CHECK("unchained group has no next link", !Rack.Groups.IsChained(1) && Rack.NextInChain(1, Online) == -1);
}

void TestChainSkipsUnavailableMounts()
{
    auto Online = AllOnline();
    Online[0] = false;
    FArsenal Rack;
    Rack.ToggleChain(1);
    CHECK("next link skips an offline mount", Rack.NextInChain(1, Online) == 1);
    Rack.QueueGroup(1);
    auto Out = Rack.Advance(Step, 0, Online);
    CHECK("chain fires the live laser", Out[0].Starts == 0 && Out[1].Starts == 1);

    // A mount already started this step by a plain group is not the chain's link.
    Online = AllOnline();
    Rack = FArsenal{};
    Rack.ToggleChain(1);
    Rack.Groups.Toggle(0, 2);
    Out = Rack.Advance(Step, GroupBit(1) | GroupBit(2), Online);
    CHECK("chain moves past a mount fired by another group", Out[0].Starts == 1 && Out[1].Starts == 1);

    Rack = FArsenal{};
    Rack.ToggleChain(4);
    Rack.MGRounds = {};
    CHECK("dry chain has no next link", Rack.NextInChain(4, Online) == -1);
}

void TestChainWaitsForRecycle()
{
    const auto Online = AllOnline();
    FArsenal Rack;
    Rack.ToggleChain(5);
    const auto Log = Hold(Rack, 5.5, 60, GroupBit(5), Online);
    const double Cycle = (RackSize - 1) / MissilesPerVolley * VolleyDelay + Weapons[4].Cooldown;
    CHECK("each rack fired twice", Log.Starts[7] == 2 && Log.Starts[8] == 2);
    CHECK("racks alternate on the chain delay", std::abs(Log.First[7]) < 1.e-9 && std::abs(Log.First[8] - ChainDelay) < 1.e-6);
    CHECK("first rack waits for its own recycle", Log.Second[7] >= Cycle - 1.e-9 && Log.Second[7] <= Cycle + Step + 1.e-9);
    CHECK("second rack follows a chain delay later", std::abs(Log.Second[8] - (Log.Second[7] + ChainDelay)) < Step + 1.e-9);
    CHECK("four racks from the shared ammunition", Rack.Ammo(EWeapon::LRM20) == StockLRMAmmo - 4 * RackSize);
}

void TestGroupSix()
{
    const auto Online = AllOnline();
    FArsenal Rack;
    Rack.QueueGroup(6);
    Rack.QueueGroup(7);
    auto Out = Rack.Advance(Step, 0, Online);
    int Starts = 0;
    for (const auto& Event : Out) Starts += Event.Starts;
    CHECK("empty group 6 and out-of-range group 7 fire nothing", Starts == 0);
    Rack.Groups.Toggle(7, 6);
    Rack.Groups.Toggle(8, 6);
    Rack.QueueGroup(6);
    Out = Rack.Advance(Step, 0, Online);
    CHECK("group 6 fires its launchers", Out[7].Starts == 1 && Out[8].Starts == 1 && Out[0].Starts == 0);
}

void TestDamageAndReloadPreserved()
{
    const auto Online = AllOnline();
    FArsenal Rack;
    Rack.ToggleChain(1);
    Rack.QueueAlpha();
    double Beam[2] = {0., 0.};
    for (int Frame = 0; Frame < 120; ++Frame)
    {
        const auto Out = Rack.Advance(1. / 60., GroupBit(1) | AlphaBit, Online);
        Beam[0] += Out[0].BeamDamage;
        Beam[1] += Out[1].BeamDamage;
    }
    CHECK("each ER large delivers its full burn once", std::abs(Beam[0] - Weapons[0].Damage) < 1.e-9 &&
        std::abs(Beam[1] - Weapons[0].Damage) < 1.e-9);
    CHECK("held chain and alpha cannot skip the recycle", Rack.Cycles[0].ReadyAt > Rack.Time);
}

void TestTriggerGatingAndOverride()
{
    const auto Online = AllOnline();
    FArsenal Rack;
    Rack.QueueGroup(1);
    Rack.Advance(Step, 0, Online);
    double Burn = 0.;
    int Starts = 0;
    for (int Frame = 0; Frame < 120; ++Frame)
    {
        const auto Out = Rack.Advance(1. / 60., GroupBit(2) | AlphaBit, Online, false);
        Burn += Out[0].BeamDamage;
        for (const auto& Event : Out) Starts += Event.Starts;
    }
    CHECK("disabled triggers start nothing", Starts == 0);
    CHECK("a beam already burning finishes", std::abs(Burn + Weapons[0].Damage * Step / Weapons[0].Burn - Weapons[0].Damage) < 1.e-9);
    const double HeatAfterBurn = Rack.Heat;
    Rack.Advance(.5, 0, Online, false);
    CHECK("cooling continues with triggers disabled", Near(Rack.Heat, HeatAfterBurn - .5 * CoolingPerSecond));

    Rack = FArsenal{};
    Rack.Heat = HeatCapacity - 1.;
    Rack.QueueAlpha();
    Rack.Advance(Step, 0, Online, true, true);
    CHECK("override keeps heat from latching shutdown", Rack.Heat > HeatCapacity && !Rack.Shutdown);
    Rack.Advance(Step, 0, Online);
    CHECK("without override the heat latches", Rack.Shutdown);
    Rack.QueueAlpha();
    const auto Out = Rack.Advance(Step, AlphaBit, Online);
    CHECK("shutdown blocks alpha", Out[0].Starts == 0 && Out[7].Starts == 0);
}

void TestRearmKeepsEdits()
{
    const auto Online = AllOnline();
    FArsenal Rack;
    Rack.Groups.Toggle(3, 6);
    Rack.ToggleChain(5);
    Rack.QueueAlpha();
    Rack.Advance(1., AlphaBit, Online);
    const FGroupSetup Edited = Rack.Groups;
    Rack.Rearm();
    CHECK("rearm keeps memberships and chains", Rack.Groups.Members == Edited.Members && Rack.Groups.IsChained(5));
    CHECK("rearm restores ammo, heat and cycles", Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == StockMGAmmo && Rack.Ammo(EWeapon::LRM20) == StockLRMAmmo &&
        Rack.Heat == 0. && Rack.Time == 0. && Rack.Cycles[0].ReadyAt == 0.);
    CHECK("rearm restarts every chain", Rack.ChainNext[4] == 0 && Rack.ChainReadyAt[4] == 0.);
}

void TestCataphractBallistics()
{
    FArsenal Pilot;
    const auto Online = AllOnline();
    CHECK("stock 3D", Pilot.SetLoadout(Armory::BCTF3DStock));
    CHECK("separate donor bins", Pilot.Ammo(EWeapon::ISUltraAC5) == 40 && Pilot.Ammo(EWeapon::ISLB10X) == 46);
    Pilot.QueueGroup(3);
    CHECK("one shell feeds ten pellets", Pilot.Advance(Step, 0, Online)[4].Rounds == 1 &&
        Pilot.Ammo(EWeapon::ISLB10X) == 45 && Near(Armory::ISLB10X.DamagePerPull(), 10.));
    for (int Pair = 1; Pair <= 8; ++Pair)
    {
        Pilot.QueueGroup(2);
        CHECK("initial shot", Pilot.Advance(Step, 0, Online)[2].Rounds == 1);
        CHECK("holding cannot double tap", Pilot.Advance(.125, GroupBit(2), Online)[2].Rounds == 0);
        Pilot.QueueGroup(2);
        CHECK("fresh press fires once during cooldown", Pilot.Advance(Step, 0, Online)[2].Rounds == 1);
        Pilot.Advance(.125, 0, Online);
        Pilot.QueueGroup(2);
        CHECK("third tap rejected", Pilot.Advance(Step, 0, Online)[2].Rounds == 0);
        CHECK("jam extends the eighth recycle", Near(Pilot.Cycles[2].CycleLength, Pair == 8 ? 4.5 : 1.425));
        Pilot.Advance(5., 0, Online);
    }
    CHECK("only fired rounds consumed", Pilot.Ammo(EWeapon::ISUltraAC5) == 24);

    auto Jumper = Armory::BCTF3DStock;
    Armory::FRegionSlots OneJet{};
    OneJet[MechChassis::ToIndex(ERegion::LeftLeg)] = 1;
    CHECK("one-jet Cataphract can fill its right torso with four UAC/5 bins",
        Jumper.SetJumpJetLayout(OneJet) && Jumper.SetAmmoBins(ERegion::RightTorso, Armory::EAmmo::UltraAC5, 4) &&
        Jumper.AmmoBins(ERegion::RightTorso, Armory::EAmmo::UltraAC5) == 4 && Jumper.IsDeployable());

    auto Collector = Armory::BCTF3DCStock;
    constexpr auto Shells = Armory::EAmmo::AC20;
    CHECK("collector factory guns fit", Collector.WeaponCount() == 5 && Collector.CriticalFit().bFits);
    auto TorsoBin = Collector;
    CHECK("collector can use the twelfth right-torso slot for its head ammo bin",
        TorsoBin.SetAmmoBins(ERegion::Cockpit, Shells, 0) && TorsoBin.SetAmmoBins(ERegion::RightTorso, Shells, 1) &&
        TorsoBin.AmmoBins(ERegion::RightTorso, Shells) == 1 && TorsoBin.IsDeployable());
    CHECK("one head bin fits", Collector.AmmoBins(ERegion::Cockpit, Shells) == 1 &&
        !Collector.SetAmmoBins(ERegion::Cockpit, Shells, 2));
    CHECK("isolate the head bin", Collector.SetAmmoBins(ERegion::LeftLeg, Shells, 0) &&
        Collector.SetAmmoBins(ERegion::RightLeg, Shells, 0) && Pilot.SetLoadout(Collector));
    Pilot.QueueGroup(2);
    CHECK("the fitted AC/20 fires from its head bin", Pilot.Advance(Step, 0, Online)[3].Rounds == 1 &&
        Pilot.AC20Rounds[ERegion::Cockpit] == 9 && Pilot.Ammo(EWeapon::AC20) == 9);
}

void TestReadout()
{
    auto Online = AllOnline();
    FArsenal Rack;
    CHECK("ready at start", Rack.Readout(0, true).State == EMountState::Ready && Rack.Readout(0, true).Cooldown == 0.);
    CHECK("energy reports no ammo", Rack.Readout(0, true).Ammo == -1 && Rack.Readout(5, true).Ammo == StockMGAmmo);
    Rack.QueueGroup(1);
    Rack.Advance(0.5, 0, Online);
    const auto Burning = Rack.Readout(0, true);
    CHECK("firing during the burn", Burning.State == EMountState::Firing && Burning.Cooldown > 0.8 && Burning.Cooldown < 1.);
    Rack.Advance(1.5, 0, Online);
    const auto Cooling = Rack.Readout(0, true);
    CHECK("recycling after the burn", Cooling.State == EMountState::Recycling && Cooling.Cooldown < Burning.Cooldown);
    CHECK("offline overrides everything", Rack.Readout(0, false).State == EMountState::Offline);
    Rack.MGRounds = {};
    CHECK("dry gun is empty", Rack.Readout(5, true).State == EMountState::Empty && Rack.Readout(5, true).Ammo == 0);
    Rack.Shutdown = true;
    CHECK("shutdown shown on idle mounts", Rack.Readout(2, true).State == EMountState::Shutdown);
    CHECK("mount locations", !std::strcmp(MountLocation(ERegion::Hull), "CT") && !std::strcmp(MountLocation(ERegion::LeftArm), "LA") &&
        !std::strcmp(MountLocation(ERegion::RightTorso), "RT"));
}

void TestFittedGroupsAndRearmer()
{
    using Armory::EPreset;
    Armory::FLoadout Fit;
    CHECK("custom energy, ballistic and missile mounts",
        Fit.SetWeapon(0, "MediumPulseLaser") && Fit.SetPreset(ERegion::RightArm, EPreset::B) &&
        Fit.SetWeapon(1, "MachineGun") && Fit.SetPreset(ERegion::Hull, EPreset::E) &&
        Fit.SetWeapon(5, "ERLargeLaser") && Fit.SetPreset(ERegion::RightTorso, EPreset::EBMMM) &&
        Fit.SetWeapon(13, "LRM20"));
    const auto Online = AllOnline();
    FArsenal Rack;
    Rack.QueueAlpha();
    Rack.Advance(Step, 0, Online);
    Rack.ToggleChain(5);
    CHECK("apply clears previous heat and pending streams while retaining chain mode",
        Rack.SetLoadout(Fit) && Rack.Time == 0. && Rack.Heat == 0. && Rack.Cycles[7].MissilesLeft == 0 &&
        Rack.Ammo(EWeapon::LRM20) == 480 && Rack.Groups.IsChained(5));
    CHECK("dynamic factory groups match actual weapons",
        Rack.Groups.Size(1) == 1 && Rack.Groups.Has(5,1) && Rack.Groups.Size(2) == 0 &&
        Rack.Groups.Has(0,3) && Rack.Groups.Has(1,4) && Rack.Groups.Has(13,5) &&
        Rack.MountedWeapon(0) == EWeapon::MediumPulse && Rack.MountedWeapon(13) == EWeapon::LRM20);
    Rack.Groups.Toggle(2,1);
    CHECK("empty and inactive sockets cannot join groups",
        !Rack.Groups.Has(2,1) && !Rack.MountedWeapon(2) && !Rack.MountedWeapon(-1) && !Rack.MountedWeapon(14) &&
        !Rack.CanStart(-1, Online) && !Rack.CanStart(14, Online) && !Rack.CanStart(2, Online));
    CHECK("readout follows the installed ammo or energy type on each muzzle",
        Rack.Readout(0,true).Ammo == -1 && Rack.Readout(1,true).Ammo == 2200 && Rack.Readout(13,true).Ammo == 480 &&
        Rack.Readout(2,true).State == EMountState::Offline && Rack.Readout(14,true).State == EMountState::Offline);
    Rack.QueueAlpha();
    const auto Out = Rack.Advance(Step, 0, Online);
    for (int I = 0; I < Armory::SocketCount; ++I)
        CHECK("only fitted guns emit", Out[I].Starts == static_cast<int>(Rack.MountedWeapon(I).has_value()));
    CHECK("swapped types use their own damage, burn, bullets and volley on the selected sockets",
        Near(Out[0].BeamDamage, 7.*Step/.8) && Near(Out[5].BeamDamage, 11.*Step/1.25) &&
        Out[1].Rounds == 1 && Out[13].Missiles == 2 && Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == 2199 && Rack.LRMRounds[ERegion::RightTorso] == 220);
    Rack.Groups.Toggle(1,6);
    Rack.ToggleChain(6);
    Rack.LoseSection(ERegion::RightArm);
    CHECK("direct arm loss disables its refitted MG", !Rack.CanStart(1,Online) && Rack.Readout(1,true).State == EMountState::Offline);
    Rack.Rearm();
    CHECK("repair retains the pilot's custom guns and group edits and restores ammo",
        Rack.MountedWeapon(1) == EWeapon::MachineGun && Rack.CanStart(1,Online) && Rack.Groups.Has(1,6) &&
        Rack.Groups.IsChained(6) && Rack.Readout(13,true).Ammo == 480 && Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == 2200);
    Rack.ResetGroups();
    CHECK("reset groups recomputes defaults for the current fit",
        Rack.Groups.Size(6) == 0 && Rack.Groups.Chained == 0 && Rack.Groups.Has(13,5) && Rack.Groups.Has(5,1));
    CHECK("reapplying own fit is safe", Rack.SetLoadout(Rack.GetLoadout()) &&
        Rack.GetLoadout().WeaponCount() == 4 && Rack.MountedWeapon(13) == EWeapon::LRM20);
}

void TestRefitRetainsPilotGroups()
{
    using Armory::EPreset;
    FArsenal Rack;
    Rack.Groups.Toggle(0,1);
    Rack.Groups.Toggle(0,6); // Unchanged emitter uses only group six.
    Rack.Groups.Toggle(1,6); // This gun will be replaced with another energy weapon.
    Rack.Groups.Toggle(2,2); // An unassigned but fitted gun stays unassigned.
    Rack.Groups.Toggle(3,6);
    Rack.Groups.Toggle(4,6);
    Rack.Groups.Toggle(8,6);
    Rack.ToggleChain(5);
    Rack.ToggleChain(6);
    auto Fit = Rack.GetLoadout();
    CHECK("prepare a refit that leaves, replaces, removes and adds guns", Fit.SetWeapon(1, "ERMediumLaser") &&
        Fit.SetWeapon(3, nullptr) && Fit.SetPreset(ERegion::LeftTorso, EPreset::AM) && Fit.SetWeapon(4, "AMS") &&
        Fit.SetPreset(ERegion::RightTorso, EPreset::EBMMM) && Fit.SetWeapon(13, "LRM20"));
    CHECK("apply partial refit", Rack.SetLoadout(Fit));
    CHECK("same physical guns retain edited or missing assignments",
        Rack.Groups.Members[0] == GroupBit(6) && !Rack.Groups.Members[2] &&
        Rack.Groups.Members[8] == (GroupBit(5) | GroupBit(6)));
    CHECK("replacement and new gun acquire only their own default groups",
        Rack.Groups.Members[1] == GroupBit(2) && Rack.Groups.Members[13] == GroupBit(5));
    CHECK("emptied gun and automatic equipment release every membership",
        !Rack.Groups.Members[3] && !Rack.Groups.Members[4] && !Rack.MountedWeapon(4));
    CHECK("chain toggles survive a changed fit", Rack.Groups.IsChained(5) && Rack.Groups.IsChained(6));
    Rack.Groups.Toggle(13,3);
    Rack.ToggleChain(4);
    const FGroupSetup Edited = Rack.Groups;
    CHECK("applying the current fit retains every group and chain choice",
        Rack.SetLoadout(Rack.GetLoadout()) && Rack.Groups.Members == Edited.Members && Rack.Groups.Chained == Edited.Chained);
    Rack.ResetGroups();
    CHECK("explicit reset returns the fitted guns to family defaults and clears chain selections",
        !Rack.Groups.Chained && Rack.Groups.Members == FGroupSetup::ForLoadout(Fit).Members);
}

void TestEmptyAndAutomaticOnly()
{
    Armory::FLoadout Fit;
    CHECK("fitting AMS independently", Fit.SetPreset(ERegion::LeftTorso, Armory::EPreset::AM) && Fit.SetWeapon(4,"AMS"));
    FArsenal Rack;
    CHECK("automatic-only fit applies", Rack.SetLoadout(Fit) && Rack.GetLoadout().HasAMS() && Rack.GetLoadout().WeaponCount() == 0);
    auto Online = AllOnline();
    for (int Pass = 0; Pass < 2; ++Pass)
    {
        for (int Group = 1; Group <= GroupCount; ++Group)
        {
            Rack.Groups.Toggle(4,Group);
            Rack.ToggleChain(Group);
            Rack.QueueGroup(Group);
            CHECK("automatic and empty mounts stay out of all six manual groups",
                !Rack.Groups.Has(4,Group) && Rack.Groups.Size(Group) == 0 && Rack.NextInChain(Group, Online) == -1);
        }
        Rack.QueueAlpha();
        const auto Out = Rack.Advance(.5, AlphaBit, Online);
        for (const auto& Event : Out) CHECK("automatic-only or empty alpha does nothing", !Event.Starts && !Event.Rounds && !Event.Missiles && !Event.BeamDamage);
        CHECK("no manual ordnance, heat or phantom ammo", !Rack.MountedWeapon(4) && !Rack.Heat && !Rack.RemainingAmmo(Armory::EAmmo::MachineGun) &&
            !Rack.Ammo(EWeapon::LRM20) && Rack.Readout(4,true).State == EMountState::Offline);
        CHECK("clear automatic equipment", Fit.SetWeapon(4,nullptr) && Rack.SetLoadout(Fit) && !Rack.GetLoadout().HasAMS());
    }
}

void TestDragonSlayerStock()
{
    FArsenal Pilot;
    CHECK("Victor installed", Pilot.SetLoadout(Armory::DragonSlayerStock));
    CHECK("Victor native groups", Pilot.Groups.Has(0, 1) && Pilot.Groups.Has(1, 2) &&
        Pilot.Groups.Has(4, 3) && Pilot.Groups.Size(4) == 2 && !Pilot.Groups.Has(2, 1));
    CHECK("two stock bins per family", Pilot.Ammo(EWeapon::ISGauss) == 24 && Pilot.Ammo(EWeapon::SRM6) == 300);
    const auto Online = AllOnline();
    {
        auto Probe = Pilot;
        auto Clear = Online;
        Clear[0] = Clear[1] = false;
        auto Fire = Probe.Advance(Step, AlphaBit, Online, true, false, StockHeatSinks(), true, -1., &Clear);
        CHECK("covered PPC holds, covered Gauss charges, exposed lasers fire", !Fire[0].Rounds && Fire[1].bCharge && Fire[6].Starts);
        Probe.Advance(.85, GroupBit(2), Online, true, false, StockHeatSinks(), true, -1., &Clear);
        Fire = Probe.Advance(.2, 0, Online, true, false, StockHeatSinks(), true, -1., &Clear);
        CHECK("covered charged trigger release waits without spending", !Fire[1].Rounds && !Fire[1].bCancel && Probe.Ammo(EWeapon::ISGauss) == 24);
        Clear[1] = true;
        Fire = Probe.Advance(Step, 0, Online, true, false, StockHeatSinks(), true, -1., &Clear);
        CHECK("rifle releases on first clear frame", Fire[1].Rounds == 1 && Probe.Ammo(EWeapon::ISGauss) == 23);
        Probe.Rearm();
        Clear[1] = false;
        Probe.Advance(1., GroupBit(2), Online, true, false, StockHeatSinks(), true, -1., &Clear);
        Fire = Probe.Advance(3., 0, Online, true, false, StockHeatSinks(), true, -1., &Clear);
        CHECK("covered rifle expires without consuming ammunition", Fire[1].bCancel && !Fire[1].Rounds && Probe.Ammo(EWeapon::ISGauss) == 24);
        Fire = Probe.Advance(Step, GroupBit(2), Online, true, false, StockHeatSinks(), true, -1., &Clear);
        CHECK("pilot can immediately recharge after an expired deferred release", Fire[1].bCharge);
    }
    auto Out = Pilot.Advance(Step, AlphaBit, Online);
    CHECK("stock alpha starts each real delivery", Out[0].Rounds == 1 && Out[1].bCharge && Out[4].Missiles == 6 &&
        Out[6].BeamDamage > 0. && Out[8].BeamDamage > 0.);
    CHECK("one salvo spent", Pilot.Ammo(EWeapon::SRM6) == 294 && Pilot.Ammo(EWeapon::ISGauss) == 24);
    CHECK("charged hold", Pilot.Advance(.85, GroupBit(2), Online)[1].bHold);
    CHECK("Gauss fires only on release", Pilot.Advance(Step, 0, Online)[1].Rounds == 1 && Pilot.Ammo(EWeapon::ISGauss) == 23);
    Pilot.Rearm();
    Pilot.Advance(.1, GroupBit(2), Online);
    CHECK("early release cancels", Pilot.Advance(Step, 0, Online)[1].bCancel && Pilot.Ammo(EWeapon::ISGauss) == 24);
    Out = Pilot.Advance(3.1, GroupBit(2), Online);
    CHECK("expired hold cannot auto-recharge", Out[1].bCancel && Pilot.Cycles[1].ChargeStart < 0. &&
        Pilot.Advance(Step, 0, Online)[1].Rounds == 0 && Pilot.Ammo(EWeapon::ISGauss) == 24);
    Pilot.LoseSection(ERegion::RightTorso);
    CHECK("lost right torso loses actual ammunition", Pilot.Ammo(EWeapon::ISGauss) == 0 && Pilot.Ammo(EWeapon::SRM6) == 300);
    CHECK("back to original equipment", Pilot.SetLoadout(Armory::TimberWolfStock) &&
        Pilot.Ammo(EWeapon::ISGauss) == 0 && Pilot.Ammo(EWeapon::LRM20) == StockLRMAmmo);
}

void TestGaussChargeLimit()
{
    constexpr int First = 1, Second = 4, Third = 8;
    Armory::FLoadout Fit(Armory::BDWFSProfile);
    Fit.StripEquipment();
    CHECK("Dire Wolf equips all three Clan Gauss rifles",
        Fit.SetSinkLayout({}, 2) && Fit.SetWeapon(First, Armory::GaussRifle.Id) && Fit.SetWeapon(Second, Armory::GaussRifle.Id) &&
        Fit.SetWeapon(Third, Armory::GaussRifle.Id) && Fit.SetJumpJetLayout({}) &&
        Fit.SetAmmoBins(ERegion::LeftTorso, Armory::EAmmo::ClanGauss, 2) && Fit.IsDeployable());
    const auto Online = AllOnline();
    for (bool Linked : {false, true})
    {
        FArsenal Rack;
        CHECK("the shared arsenal accepts the three-rifle fit", Rack.SetLoadout(Fit));
        Rack.Groups.Members[First] = Rack.Groups.Members[Second] = GroupBit(6);
        Rack.Groups.Members[Third] = GroupBit(Linked ? 6 : 5);
        const unsigned Held = Linked ? GroupBit(6) : AlphaBit;
        const int Ammo = Rack.Ammo(EWeapon::ClanGauss);
        CHECK("test fit starts with ammunition", Ammo > 3);
        const auto Charge = Rack.Advance(.85, Held, Online);
        CHECK("linked triggers and alpha each charge at most two rifles",
            Charge[First].bCharge && Charge[Second].bCharge && !Charge[Third].bCharge &&
            Rack.Cycles[First].bAtFullCharge && Rack.Cycles[Second].bAtFullCharge &&
            Rack.Cycles[Third].ChargeStart < 0.);
        const auto Pair = Rack.Advance(Step, 0, Online);
        CHECK("the first release fires exactly two rifles and consumes two rounds",
            Pair[First].Rounds == 1 && Pair[Second].Rounds == 1 && !Pair[Third].Rounds &&
            Rack.Ammo(EWeapon::ClanGauss) == Ammo - 2);
        const auto ThirdCharge = Rack.Advance(.85, GroupBit(Linked ? 6 : 5), Online);
        CHECK("the third rifle charges after the pair releases",
            ThirdCharge[Third].bCharge && Rack.Cycles[Third].bAtFullCharge);
        const auto Single = Rack.Advance(Step, 0, Online);
        CHECK("the next release fires the third rifle alone and consumes a single round",
            !Single[First].Rounds && !Single[Second].Rounds && Single[Third].Rounds == 1 &&
            Rack.Ammo(EWeapon::ClanGauss) == Ammo - 3);
    }
}

void TestAC5SharedFeed()
{
    using namespace Armory;
    constexpr auto Weapon = EWeapon::AC5;
    constexpr auto Ammo = EAmmo::AC5;
    constexpr int First = 1, Second = 3;
    auto Fit = DragonSlayerStock;
    FArsenal Pilot;
    CHECK("both Victor right-arm stations share their ballistic group", Fit.SetWeapon(First, AutoCannon5.Id) &&
        Fit.SetWeapon(Second, AutoCannon5.Id) && Pilot.SetLoadout(Fit) && Pilot.Groups.Has(First, 2) && Pilot.Groups.Has(Second, 2));
    const auto Online = AllOnline();
    for (int FirstPull = 1; FirstPull <= 2; ++FirstPull)
    {
        Pilot.Rearm();
        auto Enabled = Online;
        Enabled[Second] = FirstPull == 2;
        for (int Left = 30; Left > 0;)
        {
            const auto Shot = Pilot.Advance(Step, GroupBit(2), Enabled);
            const int Pair = Enabled[Second] && Left > 1 ? 2 : 1;
            CHECK("AC/5 charges exactly one shared round per emitted shell", Shot[First].Starts == 1 && Shot[First].Rounds == 1 &&
                Shot[Second].Starts == Pair-1 && Shot[Second].Rounds == Pair-1 && Pilot.Ammo(Weapon) == Left-Pair);
            CHECK("only the actual last shell sets the final-round event", Shot[First].bSpentLastRound == (Left == 1) &&
                Shot[Second].bSpentLastRound == (Left == 2 && Pair == 2));
            Left -= Pair;
            CHECK("both HUD rows show the same live count", Pilot.Readout(First, true).Ammo == Left &&
                Pilot.Readout(Second, true).Ammo == Left && Pilot.RemainingAmmo(Ammo) == Left);
            Enabled = Online;
            Pilot.Advance(1.6, 0, Online);
        }
        const auto Dry = Pilot.Advance(Step, GroupBit(2), Online);
        CHECK("empty pulls never emit, start a cycle or repeat the last-round flag", !Dry[First].Starts && !Dry[Second].Starts &&
            !Dry[First].Rounds && !Dry[Second].Rounds && !Dry[First].bSpentLastRound && !Dry[Second].bSpentLastRound &&
            Pilot.Readout(First, true).State == EMountState::Empty);
    }
    Pilot.Rearm();
    const auto Batch = Pilot.Advance(24., GroupBit(2), Online);
    CHECK("combined substeps preserve the mount that spent the final round", Batch[First].Rounds == 15 && Batch[Second].Rounds == 15 &&
        !Batch[First].bSpentLastRound && Batch[Second].bSpentLastRound && Pilot.Ammo(Weapon) == 0);
    CHECK("move the shared feed to a leg", Fit.SetAmmoBins(ERegion::RightTorso, Ammo, 0) &&
        Fit.SetAmmoBins(ERegion::LeftLeg, Ammo, 1) && Pilot.SetLoadout(Fit));
    Pilot.LoseSection(ERegion::LeftLeg);
    const auto Lost = Pilot.Advance(Step, GroupBit(2), Online);
    CHECK("destroying an ammo bin is silent", !Lost[First].Rounds && !Lost[Second].Rounds &&
        !Lost[First].bSpentLastRound && !Lost[Second].bSpentLastRound && !Pilot.RemainingAmmo(Ammo));
    Pilot.Rearm();
    CHECK("repair refills the installed AC/5 bin and keeps both guns", Pilot.Ammo(Weapon) == 30 &&
        Pilot.MountedWeapon(First) == Weapon && Pilot.MountedWeapon(Second) == Weapon);
    CHECK("restore the stock Victor", Pilot.SetLoadout(DragonSlayerStock) && Pilot.Ammo(Weapon) == 0);
    Pilot.GaussRounds[ERegion::RightTorso] = 1;
    Pilot.Advance(.8, GroupBit(2), Online);
    const auto Slug = Pilot.Advance(Step, 0, Online);
    CHECK("the final Gauss round never announces an AC/5 round", Slug[First].Rounds == 1 && !Slug[First].bSpentLastRound);

    CHECK("factory Centurion carries AC/10 ammunition", Pilot.SetLoadout(CenturionStock) && Pilot.Ammo(EWeapon::AC10) > 0);
    FOnlineMounts CannonOnly{};
    CannonOnly[First] = true;
    const auto CannonGroup = GroupBit(CenturionStock.DefaultGroup(First));
    for (int Left = Pilot.Ammo(EWeapon::AC10); Left > 0; --Left)
    {
        const auto Shot = Pilot.Advance(Step,CannonGroup,CannonOnly);
        CHECK("only the shell that empties the AC/10 bin sends the last-round cue", Shot[First].Rounds == 1 &&
            Shot[First].bSpentLastRound == (Left == 1) && Pilot.Cycles[First].bLastShotEmptiedFeed == (Left == 1));
        Pilot.Advance(2.5,0,CannonOnly);
    }
    CHECK("dry-trigger AC/10 emits no sound event", !Pilot.Advance(Step,CannonGroup,CannonOnly)[First].Rounds);
}

void TestClanGaussFitAndCharge()
{
    using namespace Armory;
    constexpr auto Clan = EWeapon::ClanGauss;
    constexpr auto Bin = EAmmo::ClanGauss;
    static_assert(static_cast<int>(EWeapon::ISGauss) == 6 && static_cast<int>(EWeapon::LargePulseClan) == 10 &&
        static_cast<int>(Clan) == 11 && static_cast<int>(EAmmo::SRM) == 4 && static_cast<int>(Bin) == 5);
    auto Fit = TimberWolfStock;
    const auto Slot = MountIndex(ERegion::LeftArm, 0);
    const auto Capacity = [](const FLoadout& Layout, EAmmo Kind)
    {
        int Rounds = 0;
        for (const auto Region : MechChassis::AllRegions) Rounds += Layout.AmmoBins(Region, Kind) * RoundsPerBin(Kind);
        return Rounds;
    };
    CHECK("both stock fits preserve their original Gauss inventory", !Capacity(Fit, Bin) &&
        !Capacity(DragonSlayerStock, Bin) && Capacity(DragonSlayerStock, EAmmo::Gauss) == 24);
    CHECK("rifle needs a Clan ballistic socket", !Fit.SetWeapon(Slot, GaussRifle.Id) && !DragonSlayerStock.Offers(GaussRifle));
    CHECK("install the original left ballistic pod", Fit.SetPreset(ERegion::LeftArm, EPreset::B));
    const auto EmptyTons = Fit.TotalTons();
    CHECK("a 12-ton rifle and its automatic full-ton bin count against 75 tons", Fit.SetWeapon(Slot, GaussRifle.Id) &&
        Near(Fit.TotalTons() - EmptyTons, 13.) && !Fit.IsDeployable());
    for (int Mount = 0; Mount < SocketCount; ++Mount) if (Mount != Slot) Fit.SetWeapon(Mount, nullptr);
    CHECK("two Clan bins deliver ten appropriate rounds each", Fit.SetAmmoBins(ERegion::LeftLeg, Bin, 1) &&
        Capacity(Fit, Bin) == 20 && Fit.IsDeployable() && Fit.DefaultGroup(Slot) == 4 && !Fit.OffersAmmo(EAmmo::Gauss));
    CHECK("archived projectile, charge, range and unrestricted heat", WeaponDefinition(Clan).ClientItemId == 1208 &&
        Near(WeaponDefinition(Clan).Projectile.MetersPerSecond, 2000.) && Near(WeaponDefinition(Clan).Projectile.Charge, .75) &&
        Near(WeaponDefinition(Clan).Projectile.ChargeHold, 2.) && Near(WeaponDefinition(Clan).Range.At(990.), .5) &&
        WeaponDefinition(Clan).HeatScale.ClassicVolley == EClassicVolley::Unrestricted);
    FArsenal Pilot;
    const auto Online = AllOnline();
    CHECK("ordinary fitting installs the manual rifle", Pilot.SetLoadout(Fit) && Pilot.Ammo(Clan) == 20 && Pilot.Ammo(EWeapon::ISGauss) == 0);
    CHECK("early release costs no slug", Pilot.Advance(.25, GroupBit(4), Online)[Slot].bCharge &&
        Pilot.Advance(Step, 0, Online)[Slot].bCancel && Pilot.Ammo(Clan) == 20);
    const auto HeldTooLong = Pilot.Advance(3.1, GroupBit(4), Online)[Slot];
    CHECK("expired hold requires release before another charge", HeldTooLong.bHold && HeldTooLong.bCancel &&
        !HeldTooLong.Rounds && !Pilot.Advance(.1, GroupBit(4), Online)[Slot].bCharge &&
        !Pilot.Advance(Step, 0, Online)[Slot].Rounds && Pilot.Ammo(Clan) == 20);
    const auto Holding = Pilot.Advance(.8, GroupBit(4), Online)[Slot];
    const auto Fired = Pilot.Advance(Step, 0, Online)[Slot];
    CHECK("a fully charged release spends one slug and starts the installed recycle", Holding.bCharge && Holding.bHold &&
        !Holding.Rounds && Fired.Rounds == 1 && Fired.Starts == 1 && Pilot.Ammo(Clan) == 19 &&
        Near(Pilot.Cycles[Slot].CycleLength, 4.75) && Near(Pilot.Heat, Weapons[static_cast<int>(Clan)].InstalledHeat()));
    Pilot.Rearm();
    Pilot.LoseSection(ERegion::RightTorso);
    CHECK("only the living leg supplies the remaining rounds", Pilot.Ammo(Clan) == 10 && Pilot.Readout(Slot, true).Ammo == 10);
    Pilot.LoseSection(ERegion::LeftLeg);
    CHECK("empty Clan bins prevent charging and the cockpit reports empty", !Pilot.Advance(1., GroupBit(4), Online)[Slot].bCharge &&
        Pilot.Readout(Slot,true).State == EMountState::Empty);
    CHECK("refitting to the Victor restores its independent old stock load", Pilot.SetLoadout(DragonSlayerStock) &&
        !Pilot.Ammo(Clan) && Pilot.Ammo(EWeapon::ISGauss) == 24);
}

void TestExtraLaunchersAndBinLoss()
{
    using Armory::EPreset;
    Armory::FLoadout Fit;
    CHECK("BH2 side pod choices", Fit.SetPreset(ERegion::LeftTorso,EPreset::BMMM) &&
        Fit.SetPreset(ERegion::RightTorso,EPreset::EBMMM));
    for (int Mount : {9, 10, 12, 13}) CHECK("extra shoulder launchers", Fit.SetWeapon(Mount,"LRM20"));
    FArsenal Rack;
    CHECK("four launchers share two bins and the missile group", Rack.SetLoadout(Fit) && Rack.Groups.Size(5) == 4 &&
        Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == 0 && Rack.Ammo(EWeapon::LRM20) == 480);
    const auto Online = AllOnline();
    Rack.LRMRounds[ERegion::RightTorso] = 3;
    Rack.QueueGroup(5);
    auto Out = Rack.Advance(Step, 0, Online);
    for (int Mount : {9, 10, 12, 13}) CHECK("each extra muzzle starts its own flight", Out[Mount].Missiles == 2);
    CHECK("reservations charge bins once per rack",
        Rack.LRMRounds[ERegion::RightTorso] == 0 && Rack.LRMRounds[ERegion::LeftTorso] == 163 && Rack.Cycles[9].ReservedMissiles[ERegion::RightTorso] == 1);
    Rack.LoseSection(ERegion::RightTorso);
    Rack.LoseSection(ERegion::RightTorso);
    Out = Rack.Advance(.5, 0, Online);
    CHECK("lost right bin removes its reserved missile on the opposite pod",
        Out[9].Missiles == 17 && Out[10].Missiles == 18 && !Out[12].Missiles && !Out[13].Missiles);
    CHECK("lost launchers return remaining rounds to surviving bin once",
        Rack.LRMRounds[ERegion::RightTorso] == 0 && Rack.LRMRounds[ERegion::LeftTorso] == 199 && Rack.Readout(13,true).State == EMountState::Offline &&
        Rack.MountedWeapon(13) == EWeapon::LRM20);
    Rack.Rearm();
    CHECK("repair preserves all four new mounts", Rack.CanStart(13,Online) && Rack.Ammo(EWeapon::LRM20) == 480);
    CHECK("fit and fire all 14 stations", Fit.SetWeapon(0,"ERLargeLaser") && Fit.SetWeapon(1,"ERLargeLaser") &&
        Fit.SetWeapon(2,"ERMediumLaser") && Fit.SetWeapon(3,"ERMediumLaser") && Fit.SetWeapon(4,"MachineGun") &&
        Fit.SetWeapon(5,"MachineGun") && Fit.SetWeapon(6,"MachineGun") && Fit.SetWeapon(7,"LRM20") &&
        Fit.SetWeapon(8,"LRM20") && Fit.SetWeapon(11,"MediumPulseLaser") && Rack.SetLoadout(Fit));
    Rack.QueueAlpha();
    const auto All = Rack.Advance(Step, 0, Online);
    for (int I = 0; I < Armory::SocketCount; ++I) CHECK("full legal fit fires only occupied sockets", All[I].Starts == (Fit.WeaponAt(I) ? 1 : 0));
    CHECK("six launchers share the stock bin capacity", Rack.Ammo(EWeapon::LRM20) == 360 && Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == 2197);
}

}

// A generated Inner Sphere stock profile carries its donor's machine-gun feed, so the IS gun fires from the shared
// MG pool exactly as the Clan gun does: ten heatless rounds a second, one round from the bin each.
void TestInnerSphereMachineGun()
{
    using namespace Armory;
    static constexpr FAmmoFeed Feeds[] = {{EAmmo::MachineGun, ERegion::RightTorso, 1}};
    static constexpr FFitProfile Profile = []
    {
        auto P = VictorProfile;
        P.Feeds = Feeds;
        P.FeedCount = std::size(Feeds);
        return P;
    }();
    constexpr int Gun = 1;
    FLoadout Fit(Profile);
    CHECK("an IS profile with an MG feed mounts the IS gun on a ballistic station and fills one 2,300-round bin",
        Fit.SetWeapon(Gun, ISMachineGun.Id) && Fit.AmmoBins(ERegion::RightTorso, EAmmo::MachineGun) == 1 &&
        Fit.BinCapacity(EAmmo::MachineGun) == 2300);
    FArsenal Pilot;
    CHECK("the arsenal loads the IS gun from the shared MG pool",
        Pilot.SetLoadout(Fit) && Pilot.MountedWeapon(Gun) == EWeapon::ISMachineGun &&
        Pilot.Ammo(EWeapon::ISMachineGun) == 2300 && Pilot.RemainingAmmo(EAmmo::MachineGun) == 2300);
    Pilot.Groups.Members[Gun] = static_cast<std::uint8_t>(GroupBit(1));
    int Rounds = 0;
    for (int I = 0; I < 120; ++I) Rounds += Pilot.Advance(Step, GroupBit(1), AllOnline())[Gun].Rounds;
    CHECK("a held IS gun streams ten rounds a second, spends one round each and adds no heat",
        Rounds == 10 && Pilot.Ammo(EWeapon::ISMachineGun) == 2290 && Pilot.Heat == 0.);
    Pilot.LoseSection(ERegion::RightTorso);
    CHECK("losing the bin's section empties the IS gun as it does the Clan gun", Pilot.Ammo(EWeapon::ISMachineGun) == 0 &&
        !Pilot.Advance(Step, GroupBit(1), AllOnline())[Gun].Rounds);
}

int main()
{
    TestFactoryGroups();
    TestStockWeaponProfiles();
    TestHeatDuringDischarge();
    TestClassicVolley();
    TestMountDispersion();
    TestActualRefireTimes();
    TestSectionHeatSinks();
    TestSectionAmmoLoss();
    TestReservationsOnSectionLoss();
    TestMembershipEditing();
    TestOverlapNeverDoubleFires();
    TestAlphaStrike();
    TestChainFire();
    TestChainSkipsUnavailableMounts();
    TestChainWaitsForRecycle();
    TestGroupSix();
    TestDamageAndReloadPreserved();
    TestTriggerGatingAndOverride();
    TestRearmKeepsEdits();
    TestReadout();
    TestCataphractBallistics();
    TestFittedGroupsAndRearmer();
    TestRefitRetainsPilotGroups();
    TestEmptyAndAutomaticOnly();
    TestExtraLaunchersAndBinLoss();
    TestDragonSlayerStock();
    TestClanGaussFitAndCharge();
    TestGaussChargeLimit();
    TestAC5SharedFeed();
    TestInnerSphereMachineGun();
    std::printf("%s: weapon groups, %d failures\n", Failures == 0 ? "PASS" : "FAIL", Failures);
    return Failures == 0 ? 0 : 1;
}
