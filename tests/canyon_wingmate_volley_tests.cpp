// g++ -std=c++20 -ISource/MechPrototype tests/canyon_wingmate_volley_tests.cpp -o /tmp/canyon-volley && /tmp/canyon-volley
#include "CanyonWingmateVolley.h"

#include <cassert>

int main()
{
    CanyonWingmate::FPrecisionVolley salvo;
    salvo.Gauss = 1u << 4;
    salvo.Ppcs = (1u << 3) | (1u << 5);
    salvo.GaussGroups = 4;
    salvo.PpcGroups = 32;
    salvo.Charge = .75;
    CanyonAI2017::FCanyonFireTrace gun;
    gun.Target = 2;
    gun.Tolerance = .2;
    MechBot::FCommand ready;
    ready.TappedGroups = salvo.PpcGroups;
    ready.ChargedReleaseMounts = salvo.Gauss;

    // The gunner has an aligned PPC tap, while the Gauss needs a charge.
    auto cmd = ready;
    salvo.bCharged = false;
    assert(!salvo.Apply(cmd, gun, true, true));
    assert(cmd.Trigger == salvo.GaussGroups && cmd.TappedGroups == 0 && !cmd.ChargedReleaseMounts);

    // It can wind up with no direct target. A confirmed charged weapon stays held behind the ridge.
    cmd = {};
    salvo.bCharged = true;
    assert(!salvo.Apply(cmd, {}, true, false));
    assert(cmd.Trigger == salvo.GaussGroups && !cmd.bReleasePrecisionVolley);
    // Precharge is timed to the slowest gun, even with plenty of fuel.
    cmd = ready;
    salvo.ReadyIn = 2.;
    assert(!salvo.Apply(cmd, gun, true, true) && !cmd.Trigger && !cmd.TappedGroups);
    salvo.ReadyIn = 0.;

    // Either PPC pointing off target or a wingmate blocking a barrel vetoes all three.
    cmd = ready;
    gun.BlockedByAim = 1u << 3;
    assert(!salvo.Apply(cmd, gun, true, true) && !cmd.TappedGroups);
    gun.BlockedByAim = 0;
    gun.BlockedByAlly = 1u << 5;
    cmd = ready;
    assert(!salvo.Apply(cmd, gun, true, true) && !cmd.ChargedReleaseMounts);
    gun.BlockedByAlly = 0;

    // The gain in exposure comes from trigger-up and both PPCs on this one frame.
    cmd = ready;
    assert(salvo.Apply(cmd, gun, true, true));
    assert(!cmd.Trigger && cmd.bReleasePrecisionVolley && cmd.TappedGroups == salvo.PpcGroups);
    assert(cmd.ChargedReleaseMounts == salvo.Gauss && cmd.PrecisionVolleyMounts == salvo.Mask());
    // Heat budget veto from the existing gunner.
    cmd = ready;
    cmd.TappedGroups = 0;
    assert(!salvo.Apply(cmd, gun, true, true) && !cmd.ChargedReleaseMounts);
}
