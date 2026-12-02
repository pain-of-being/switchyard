#pragma once

#include "CanyonTeacherV2.h"
#include <string>

namespace CanyonAI2017
{
// Selected tactical choices come from the scripted pilot. All other choices, including jump jets, stay with the actor.
struct FCanyonPilotGuidance
{
    enum EHead : unsigned { Target = 1, Aim = 2, Fire = 4, Forward = 8, Strafe = 16, Exposed = 32 };
    unsigned Heads = 0;

    bool Parse(const std::string& Text)
    {
        if (Text == "none") { Heads = 0; return true; }
        unsigned Parsed = 0;
        std::size_t Start = 0;
        while (Start <= Text.size())
        {
            const auto End = Text.find('+', Start);
            const std::string Part = Text.substr(Start, End == std::string::npos ? End : End - Start);
            unsigned Bits = 0;
            if      (Part == "target") Bits = Target;
            else if (Part == "exposed") Bits = Exposed;
            else if (Part == "aim") Bits = Aim;
            else if (Part == "fire") Bits = Fire;
            else if (Part == "forward") Bits = Forward;
            else if (Part == "strafe") Bits = Strafe;
            else if (Part == "move") Bits = Forward | Strafe;
            if (!Bits || (Bits & Parsed)) return false;
            Parsed |= Bits;
            if ((Parsed & Target) && (Parsed & Exposed)) return false;
            if (End == std::string::npos) break;
            Start = End + 1;
        }
        Heads = Parsed;
        return true;
    }

    // Allied focus can select a hidden contact even while this pilot sees a different opponent. Use only the
    // pilot's own current sight, delayed track and live loadout to decide whether it can switch to a usable shot.
    static bool HasExposedAlternative(const FCanyonArenaSim& Sim, int Index, int ActorChoice)
    {
        const auto& Self = Sim.GetMechs()[Index];
        if (!Self.ReactorOnline()) return false;
        const int AllyFocus = Sim.AlliedFocusTarget(Self);
        const int Original = Sim.SelectTargetForAction(Self, ActorChoice, AllyFocus);
        if (Original >= 0 && Self.EnemySeenDirect[Original]) return false;
        const int Other = Sim.SelectTargetForAction(Self, 3, AllyFocus);
        return Other >= 0 && Self.EnemySeenDirect[Other] && Self.LastEnemySeenTime[Other] > -50. &&
               Sim.DirectFireAt(Self, Length2D(Self.DelayedEnemyPos[Other] - Self.Position) * 0.01).Loaded > 0.;
    }

    FTacticalAction Apply(const FCanyonArenaSim& Sim, int Index, double Time, FTacticalAction Actor,
                          FCanyonTeacherV2::EReason* Reason = nullptr, unsigned* Applied = nullptr) const
    {
        unsigned Active = Heads & ~Exposed;
        int TargetOverride = (Active & Target) ? -1 : Actor.TargetChoice;
        if ((Heads & Exposed) && HasExposedAlternative(Sim, Index, Actor.TargetChoice))
        {
            Active |= Target;
            TargetOverride = 3;
        }
        if (Applied) *Applied = Active;
        if (!Active) return Actor;
        const auto Teacher = FCanyonTeacherV2::Decide(Sim, Index, Time, Reason, TargetOverride);
        if (Active & Target) Actor.TargetChoice = Teacher.TargetChoice;
        if (Active & Aim) Actor.AimChoice = Teacher.AimChoice;
        if (Active & Fire) { Actor.FireChoice = Teacher.FireChoice; Actor.TorsoTwist = Teacher.TorsoTwist; }
        if (Active & Forward) Actor.MoveForward = Teacher.MoveForward;
        if (Active & Strafe) Actor.MoveStrafe = Teacher.MoveStrafe;
        return Actor;
    }
};
}
