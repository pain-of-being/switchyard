#include "TimberWolfArsenal.h"
#include <cassert>
#include <cmath>
#include <cstdio>

namespace
{
void CheckBurn(const Armory::FLoadout& stock, const Armory::FWeaponDefinition& weapon,
               int expectedItemId, double halfDamageRange)
{
    auto fit = stock;
    for (int mount = 0; mount < Armory::SocketCount; ++mount)
    {
        if (stock.WeaponAt(mount)) assert(stock.WeaponIndex(mount) < 9);
        fit.SetWeapon(mount, nullptr);
    }
    assert(fit.SetWeapon(0, weapon.Id));
    assert(fit.WeaponAt(0)->ClientItemId == expectedItemId && fit.IsDeployable());

    TimberWolf::FArsenal arsenal;
    assert(arsenal.SetLoadout(fit));
    TimberWolf::FOnlineMounts online{};
    online.fill(true);
    arsenal.QueueGroups(1);

    double damage = 0.;
    int starts = 0;
    for (int frame = 0; frame < 180; ++frame)
    {
        const auto emissions = arsenal.Advance(1. / 120., 0, online);
        damage += emissions[0].BeamDamage;
        starts += emissions[0].Starts;
    }
    assert(starts == 1 && std::abs(damage - weapon.Damage) < 1.e-7);
    assert(std::abs(weapon.Range.At(halfDamageRange) - .5) < 1.e-10);
    std::printf("%s delivered %.3f damage; half damage at %.1f m.\n", weapon.Id, damage, halfDamageRange);
}
}

int main()
{
    using namespace Armory;
    using TimberWolf::EWeapon;
    static_assert(static_cast<int>(EWeapon::ERLarge) == 0 && static_cast<int>(EWeapon::ISMediumPulse) == 8);
    static_assert(static_cast<int>(EWeapon::LargePulseIS) == 9 && static_cast<int>(EWeapon::LargePulseClan) == 10);
    static_assert(LargePulseIS.HeatScale.ClassicVolley == EClassicVolley::Unrestricted);
    static_assert(LargePulseClan.HeatScale.ClassicVolley == EClassicVolley::Unrestricted);
    static_assert(TimberWolfStock.WeaponCount() == 9 && DragonSlayerStock.WeaponCount() == 5);
    static_assert(LargePulseIS.Tons == 7 && LargePulseIS.Slots == 2);
    static_assert(LargePulseClan.Tons == 6 && LargePulseClan.Slots == 2);

    auto timberWolf = TimberWolfStock;
    auto victor = DragonSlayerStock;
    assert(!timberWolf.SetWeapon(0, LargePulseIS.Id));
    assert(!victor.SetWeapon(0, LargePulseClan.Id));
    constexpr auto rightTorso = MechChassis::ERegion::RightTorso;
    assert(timberWolf.SetPreset(rightTorso, EPreset::EEE));
    for (int slot = 0; slot < 3; ++slot)
        assert(timberWolf.SetWeapon(MountIndex(rightTorso, slot), LargePulseClan.Id));

    CheckBurn(TimberWolfStock, LargePulseClan, 1216, 720.);
    CheckBurn(DragonSlayerStock, LargePulseIS, 1010, 547.5);
}
