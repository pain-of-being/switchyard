// Build with ChassisModel.cpp, C++17, and -ISource/MechPrototype. Run from the project root.
#include "CanyonHybridPilot.h"
#include "MechNeuralPilot.h"
#include <cstdio>

using namespace CanyonAI2017;

int main()
{
    FCanyonPilotGuidance Guide;
    if (!Guide.Parse("target+move+fire+aim") || Guide.Heads != 31u) return 1;
    for (const auto* Invalid : {"", "move+", "+aim", "jump", "fire+fire", "move+strafe", "none+target", "exposed+target"})
        if (Guide.Parse(Invalid) || Guide.Heads != 31u) return 1;
    if (!Guide.Parse("none") || Guide.Heads) return 1;

    FCanyonMap Map;
    if (!Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin")) return 1;
    Map.Geometry = FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    if (!Map.Geometry) return 1;
    FNeuralPolicyWeights Policy;
    if (!Policy.LoadBinary("Content/CanyonAI/pilot.bin")) return 1;
    FCanyonArenaSim Sim(&Map, 301822);
    Sim.TacticsV2 = {true, true};
    Sim.Doctrine[0].bTeamTempo = Sim.Doctrine[1].bTeamTempo = true;
    Sim.ResetMatch(8, true);
    Sim.SetMatchSeconds(65.);
    std::vector<FTacticalAction> Actions(16);
    int Decisions = 0, RequestedJets = 0, DifferentTargets = 0, ExposedSwitches = 0;
    while (!Sim.IsDone())
    {
        for (const auto& M : Sim.GetMechs())
        {
            if (!M.Alive()) continue;
            std::array<float, kObsDim> Obs;
            Sim.Observe(M.Index, Obs.data());
            auto Actor = Policy.Act(Obs.data(), true);
            const auto Time = Sim.GetTime();
            const auto Script = FCanyonTeacherV2::Decide(Sim, M.Index, Time);
            const auto Locked = FCanyonTeacherV2::Decide(Sim, M.Index, Time, nullptr, Actor.TargetChoice);
            DifferentTargets += M.ReactorOnline() && Locked.TargetChoice != Script.TargetChoice;
            RequestedJets += M.HasJumpJets() && Actor.JumpJet > 0;
            for (auto Bits : {0u, 1u, 2u, 4u, 8u, 16u, 27u, 31u})
            {
                Guide.Heads = Bits;
                const auto Action = Guide.Apply(Sim, M.Index, Time, Actor);
                const auto& Expected = Bits & Guide.Target ? Script : Locked;
                if (Action.JumpJet != Actor.JumpJet ||
                    Action.TargetChoice != ((Bits & Guide.Target) ? Script.TargetChoice : Actor.TargetChoice) ||
                    Action.AimChoice != ((Bits & Guide.Aim) ? Expected.AimChoice : Actor.AimChoice) ||
                    Action.TorsoTwist != ((Bits & Guide.Fire) ? Expected.TorsoTwist : Actor.TorsoTwist) ||
                    Action.FireChoice != ((Bits & Guide.Fire) ? Expected.FireChoice : Actor.FireChoice) ||
                    Action.MoveForward != ((Bits & Guide.Forward) ? Expected.MoveForward : Actor.MoveForward) ||
                    Action.MoveStrafe != ((Bits & Guide.Strafe) ? Expected.MoveStrafe : Actor.MoveStrafe)) return 1;
            }
            Guide.Heads = Guide.Exposed;
            unsigned Applied = 99;
            const auto Conditional = Guide.Apply(Sim, M.Index, Time, Actor, nullptr, &Applied);
            const int Focus = Sim.AlliedFocusTarget(M);
            const int Original = Sim.SelectTargetForAction(M, Actor.TargetChoice, Focus);
            const int NewTarget = Sim.SelectTargetForAction(M, Conditional.TargetChoice, Focus);
            if (Conditional.JumpJet != Actor.JumpJet || Conditional.AimChoice != Actor.AimChoice ||
                Conditional.FireChoice != Actor.FireChoice || Conditional.TorsoTwist != Actor.TorsoTwist ||
                Conditional.MoveForward != Actor.MoveForward || Conditional.MoveStrafe != Actor.MoveStrafe) return 1;
            if (Applied)
            {
                if (Applied != Guide.Target || (Original >= 0 && M.EnemySeenDirect[Original]) ||
                    NewTarget < 0 || !M.EnemySeenDirect[NewTarget] || Conditional.TargetChoice != 3) return 1;
                ++ExposedSwitches;
            }
            else if (Conditional.TargetChoice != Actor.TargetChoice) return 1;
            ++Decisions;
            Actions[M.Index] = Actor;
        }
        Sim.Step(Actions);
    }
    std::printf("%d decisions across eight head selections; %d positive actor jump requests on jumpers; %d teacher target differences.\n",
                Decisions, RequestedJets, DifferentTargets);
    std::printf("%d visible alternatives rescued a hidden actor focus.\n", ExposedSwitches);
    return Decisions && RequestedJets && DifferentTargets && ExposedSwitches ? 0 : 1;
}
