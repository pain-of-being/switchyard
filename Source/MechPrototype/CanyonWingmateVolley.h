#pragma once

#include "CanyonTacticalGym.h"

namespace CanyonWingmate
{
// The jump-capable canyon fits carry one Gauss and one or more PPCs. A lost or empty
// mount falls out of the salvo. A cycling mount stays in it so cooldowns converge.
struct FPrecisionVolley
{
    uint64_t Gauss = 0, Ppcs = 0;
    unsigned GaussGroups = 0, PpcGroups = 0;
    double Charge = 0., ReadyIn = 0., Heat = 0., ChargeLeft = 1.e9;
    bool bCharged = true, bCharging = false, bReleaseTrigger = false;

    bool Paired() const { return Gauss && Ppcs; }
    uint64_t Mask() const { return Gauss | Ppcs; }

    static FPrecisionVolley Read(const CanyonAI2017::FCanyonMech& Self, double RangeM)
    {
        FPrecisionVolley V;
        const auto Online = Self.OnlineMounts();
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const auto W = Self.Arsenal.MountedWeapon(M);
            if (!W || !Online[M] || Self.Arsenal.Readout(M, true).State == TimberWolf::EMountState::Offline ||
                Self.Arsenal.Ammo(*W) == 0) continue;
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            // A chained group cannot promise all members on the same trigger press.
            const unsigned Groups = Self.Arsenal.Groups.Members[M] & ~Self.Arsenal.Groups.Chained;
            if (!Groups || RangeM > Spec.MaxMeters || (!Def.IsPPC() && Def.Projectile.Charge <= 0.)) continue;
            const auto& Cycle = Self.Arsenal.Cycles[M];
            if (Def.IsPPC())
            {
                V.Ppcs |= uint64_t{1} << M;
                V.PpcGroups |= Groups;
            }
            else
            {
                V.Gauss |= uint64_t{1} << M;
                V.GaussGroups |= Groups;
                V.Charge = std::max(V.Charge, static_cast<double>(Def.Projectile.Charge));
                V.bCharged &= Cycle.bAtFullCharge && Cycle.ChargeStart >= 0.;
                V.bCharging |= Cycle.ChargeStart >= 0.;
                V.ChargeLeft = std::min(V.ChargeLeft, Cycle.ChargeStart < 0. ? 0. :
                    Cycle.ChargeStart + Def.Projectile.Charge + Def.Projectile.ChargeHold - Self.Arsenal.Time);
                V.bReleaseTrigger |= Cycle.bWaitForRelease && Cycle.ChargeStart < 0.;
            }
            V.Heat += Spec.InstalledHeat();
            V.ReadyIn = std::max(V.ReadyIn, Cycle.ReadyAt - Self.Arsenal.Time);
        }
        return V;
    }

    // Preserve the ordinary gunner's aim, heat, team and target checks. Winding up uses
    // a held group. The paired PPCs get a fresh press only on Gauss trigger-up.
    bool Apply(MechBot::FCommand& Cmd, const CanyonAI2017::FCanyonFireTrace& Gun, bool ChargeNow, bool ReleaseNow) const
    {
        const bool Aimed = Gun.Target >= 0 && Gun.Tolerance > 0. && !(Mask() & (Gun.BlockedByAim | Gun.BlockedByAlly)) &&
            (Cmd.ChargedReleaseMounts & Gauss) == Gauss && (Cmd.TappedGroups & PpcGroups) == PpcGroups;
        const bool Fire = ReleaseNow && Aimed && bCharged && ReadyIn <= 1.e-6;
        Cmd.PrecisionVolleyMounts = Mask();
        Cmd.Trigger &= ~(GaussGroups | PpcGroups);
        Cmd.TappedGroups &= ~(GaussGroups | PpcGroups);
        Cmd.ChargedReleaseMounts &= ~Gauss;
        if (Fire)
        {
            Cmd.ChargedReleaseMounts |= Gauss;
            Cmd.TappedGroups |= PpcGroups;
            Cmd.bReleasePrecisionVolley = true;
        }
        else if (ChargeNow && !bReleaseTrigger && ReadyIn <= Charge + .08)
            Cmd.Trigger |= GaussGroups;
        return Fire;
    }
};
}
