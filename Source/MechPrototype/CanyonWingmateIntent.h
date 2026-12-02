#pragma once

#include "CanyonTacticalGym.h"

// The default decision for one experimental bot, between committed maneuvers.
// Target-choice indices are resolved against the same cockpit contacts as the motor.
// Retain a visible, actionable target long enough to aim, even if the nearest contact changes.
namespace CanyonWingmate
{
struct FEngagementIntent
{
    int TrackedSeat = -1;
    double ChosenAt = 0.;
    const char* Name = "search";

    CanyonAI2017::FTacticalAction Decide(const CanyonAI2017::FCanyonArenaSim& Sim, int Seat, double Clock)
    {
        using namespace CanyonAI2017;
        const auto& Self = Sim.GetMechs()[static_cast<std::size_t>(Seat)];
        FTacticalAction Act;
        const int Focus = Sim.AlliedFocusTarget(Self);
        const int Preferred = Focus >= 0 ? 1 : 0;
        Act.TargetChoice = Preferred;
        if (TrackedSeat >= 0 && Self.EnemySeenDirect[TrackedSeat] && Clock - ChosenAt < 2.5)
        {
            for (int Choice = 0; Choice < kTargetChoices; ++Choice)
            {
                if (Sim.SelectTargetForAction(Self, Choice, Focus) != TrackedSeat) continue;
                Act.TargetChoice = Choice;
                break;
            }
        }
        const int Target = Sim.SelectTargetForAction(Self, Act.TargetChoice, Focus);
        if (Target != TrackedSeat)
        {
            TrackedSeat = Target;
            ChosenAt = Clock;
        }
        if (Target < 0 || !Self.EnemySeenDirect[Target])
        {
            Name = Target < 0 ? "search_with_wing" : "seek_reported_lane";
            Act.MoveForward = Target < 0 ? .65f : .45f;
            return Act;
        }
        Act.AimChoice = Sim.HasScannedPaperdoll(Self, Target) ? 1 : 0;
        const double Range = Length2D(Self.DelayedEnemyPos[Target] - Self.Position) * .01;
        const double WorkingRange = std::max(1., Self.ComputeLiveEffectiveRangeMeters());
        const double Heat = Self.Arsenal.Heat / std::max(1., Self.HeatSinks().Capacity);
        const auto Picture = Sim.SquadPicture(Self, Target);
        if (Heat > .78)
        {
            Name = "recover_heat";
            Act.FireChoice = 0;
            Act.TorsoTwist = static_cast<float>(-Self.EffectiveShieldSide(-1));
        }
        else if (Range > 1.18 * WorkingRange)
        {
            Name = Picture.CoveringAllies > 0 ? "close_with_support" : "approach_working_range";
            Act.MoveForward = Picture.CoveringAllies > 0 ? .65f : .35f;
        }
        else if (Range < .55 * WorkingRange && Picture.LocalThreats > Picture.CoveringAllies + 1)
        {
            Name = "give_ground_under_pressure";
            Act.MoveForward = -.35f;
        }
        else Name = "work_firing_lane";
        return Act;
    }
};
}
