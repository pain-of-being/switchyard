// The v2 scripted Canyon pilot. Same contract as FCanyonHeuristicTeacher (MechNeuralPilot.h), which stays untouched as the v1
// benchmark: a pure function of one pilot's own picture that returns the FTacticalAction a trained actor would output, so it can
// label states for imitation, fly as an opponent, or fly live walkers. It is written for a team whose TacticsV2 switch is on: it
// asks for cover, peeks and jinks, and the motor tactics (CanyonTacticsV2.inl) carry them out.
//
// With the default doctrine (CanyonDoctrine.h) it is v1's decisions with three changes, each measured against v1 in teacher_arena:
//   bMotorJink        strafe is a constant request while engaged; the motor alternates the side. v1 chose the side from the match
//                     clock and seat index, which no cockpit observation carries, so it could not be imitated. Same play.
//   bFinisherAlways   the pilot asks for the most damaged known enemy (target option 2) instead of the team's focus target. That
//                     option prefers enemies the pilot can see and reach and ones nearly dead on its scan, and still leans to the
//                     focus; v1's option aims at the focus even when this pilot cannot see it. The one clear gain.
//   bCover            a remembered target behind cover is re-approached only with weapons ready; a hot or recycling pilot waits.
//
// The other rules below are implemented and switchable but OFF by default, because they measured neutral or worse (the notes in
// CanyonDoctrine.h give the numbers): a hand-made target value (bThreatTargets), poke-and-hide derived from the fitted guns
// (bLoadoutRoles, bPokeAll), the competitive coach's team rules ported from tools/mech-ai/competitive/CanyonTeamDoctrine.h
// (bTeamDoctrine: loadout range bands, staging until a wingman really has a firing lane, covered commits, ranged lanes, driven by
// the approach prior fitted on competitive drops), a standoff for outnumbered lights (bScoutDiscipline), self-preservation
// (bPreserve) and waiting for the team on the way in (bCohesion). They stay so a doctrine file fitted on match data can turn them
// on and be measured the same way.
//
// Two later rules live in the command layer, not here, so they serve this pilot and a trained actor alike (CanyonTacticsV2.inl,
// "Damage-first targeting"): bDamageTargets makes target option 2 the enemy this pilot's own volley does the most to right now,
// and bDamageAim aims at the most worn component a shot can reach. Both are off by default; the first measured a clear gain in
// damage dealt, the second neutral.
//
// Only pilot-level information is read: the pilot's own instruments, its tracks and scans, what its team shares by radio, and the
// terrain map. An enemy's build is read only once identified, its armour only once scanned, its facing only while in direct sight.
// tests/canyon_teacher_v2_tests.cpp perturbs what a pilot cannot know and checks that nothing it decides changes.
#pragma once

#include "CanyonTacticalGym.h"

namespace CanyonAI2017
{
struct FCanyonTeacherV2
{
    // Why the pilot moved as it did this decision, for telemetry and for comparing against annotated match footage.
    enum class EReason : uint8_t { Search, Regroup, Cool, Finish, Stage, Commit, Trade, Scout, Wait, Peek, Fight, Preserve };

    static FTacticalAction Decide(const FCanyonArenaSim& Sim, int MechIdx, double SimTime, EReason* OutReason = nullptr,
                                  int TargetChoiceOverride = -1)
    {
        FTacticalAction Act{};
        EReason Reason = EReason::Fight;
        auto Done = [&](EReason Why)
        {
            if (OutReason) *OutReason = Why;
            return Act;
        };
        const auto& Mechs = Sim.GetMechs();
        const auto& Self = Mechs[static_cast<std::size_t>(MechIdx)];
        if (!Self.ReactorOnline()) return Done(EReason::Wait);
        const FCanyonDoctrine& D = Sim.DoctrineFor(Self.Team);

        // 1. Target: one of the command layer's four options.
        const int AllyFocus = Sim.AlliedFocusTarget(Self);
        if (TargetChoiceOverride >= 0)
            Act.TargetChoice = TargetChoiceOverride;
        else
            Act.TargetChoice = D.bThreatTargets ? BestTargetChoice(Sim, Self, AllyFocus, D) :
                               D.bFinisherAlways ? 2 : (AllyFocus >= 0 ? 1 : (D.bFinisher ? 2 : 0));
        int TargetIdx = Sim.SelectTargetForAction(Self, Act.TargetChoice, AllyFocus);
        if (TargetChoiceOverride < 0 && D.bTeamTempo && TargetIdx >= 0 && !Self.EnemySeenDirect[TargetIdx] && !Sim.IsCoveringAlly(Self, TargetIdx))
        {
            // Keep a usable lock. Otherwise take an available shot before chasing an ally's track.
            const int Exposed = Sim.SelectTargetForAction(Self, 3, AllyFocus);
            if (Exposed >= 0 && Self.EnemySeenDirect[Exposed] &&
                Sim.DirectFireAt(Self, Length2D(Self.DelayedEnemyPos[Exposed] - Self.Position) * 0.01).Loaded > 0.)
            {
                Act.TargetChoice = 3;
                TargetIdx = Exposed;
            }
        }
        if (TargetIdx < 0)
        {
            Act.MoveForward = 0.85f; // the motor picks where: last known positions, then the objective
            if (D.bCohesion && Sim.GetTeamSize() >= (D.bSmallTeams ? 2 : 8) &&
                AheadOfTeam(Sim, Self, Sim.SquadPicture(Self, -1).Anchor,
                            Self.bLiveWaypoint ? Self.LiveWaypoint : Sim.GetMap().ThetaObjective(), D))
                Act.MoveForward = static_cast<float>(D.CohesionForward);
            return Done(EReason::Search);
        }
        const std::size_t T = static_cast<std::size_t>(TargetIdx);
        const auto& Enemy = Mechs[T];

        // 2. The pilot's own picture of the fight.
        const double DistM = Length2D(Self.DelayedEnemyPos[T] - Self.Position) * 0.01;
        const double Heat = Self.Arsenal.Heat / std::max(1., Self.HeatSinks().Capacity);
        const double OwnBand = std::clamp(Self.ComputeLiveEffectiveRangeMeters(), 150., 650.);
        const bool bLight = Self.Build.Loadout.Chassis().MaxTons <= 35;
        const bool bMobile = Self.Drive.Forward >= 2300. && !Self.Damage.IsDisabled(ERegion::LeftLeg) &&
                             !Self.Damage.IsDisabled(ERegion::RightLeg);
        const bool bScout = D.bFitJobs ? bMobile && Self.Build.PositionStyle != EPositionStyle::CloseSupport : bLight;
        const bool bDirect = Self.EnemySeenDirect[T];
        const bool bSeen = bDirect || Self.EnemySpottedByAlly[T];
        const bool bSquad = Sim.GetTeamSize() >= (D.bSmallTeams ? 2 : 8);
        const auto Squad = bSquad ? Sim.SquadPicture(Self, TargetIdx) : FCanyonSquadPicture{};
        const bool bOutmatched = Squad.LocalThreats >= Squad.NearbyAllies + 2;
        const bool bIsolated = !bScout && Squad.NearbyAllies == 0 && Squad.LocalThreats > 0;
        const bool bRegroup = Squad.Anchor >= 0 && Squad.CoveringAllies == 0 && (bOutmatched || bIsolated);
        const auto Fire = Sim.DirectFireAt(Self, DistM);
        const bool bReady = Fire.Loaded > 0. && Fire.Ready >= D.PeekReady * Fire.Loaded;
        const bool bPoker = D.bPokeAll || IsPoker(Self, D, OwnBand);
        const bool bAhead = D.bCohesion && bSquad && AheadOfTeam(Sim, Self, Squad.Anchor, Self.DelayedEnemyPos[T], D);
        const bool bHot = Heat > D.HoldHeat;
        bool bPress = false, bDuel = false;
        if (D.bTeamTempo)
        {
            // Both survivor totals are public on the Canyon cockpit scoreboard.
            int Own = 0, Opposing = 0;
            for (const auto& M : Mechs)
                if (M.Alive()) (M.Team == Self.Team ? Own : Opposing)++;
            bDuel = Own == 1 && Opposing == 1;
            bPress = bDuel || (Own > Opposing && Squad.CoveringAllies > 0);
        }
        // Centre structure going: staying alive is worth more to the team than this pilot's next volley.
        const bool bCritical = D.bPreserve && Self.Damage.GetStructureFraction(ERegion::Hull) < (bLight ? D.PreserveHullLight : D.PreserveHull);

        if (!bSeen)
        {
            // A remembered contact behind cover. Go back for it only with something to shoot (the motor returns to the last firing
            // spot); a hot or recycling pilot waits where it is, and one out of range closes as v1 did.
            Act.FireChoice = bHot && D.bCover ? 0 : (bPoker && D.bCover ? 3 : 1);
            const float Advance = Sim.GetTeamSize() >= 8 && !bLight ? 0.35f : 0.9f;
            if (bRegroup) { Act.MoveForward = -0.8f; Reason = EReason::Regroup; }
            else if (bCritical) { Act.MoveForward = 0.f; Act.FireChoice = 0; Reason = EReason::Preserve; }
            else if (D.bCover && bHot) { Act.MoveForward = 0.f; Reason = EReason::Cool; }
            else if (D.bCover && Fire.Loaded > 0. && !bReady) { Act.MoveForward = 0.f; Reason = EReason::Wait; }
            else { Act.MoveForward = bAhead ? std::min(Advance, static_cast<float>(D.CohesionForward)) : Advance; Reason = EReason::Peek; }
            if (bDuel && !bHot && !bCritical && Sim.HasLoadedWeapon(Self, -1.))
            {
                Act.FireChoice = 1;
                Act.MoveForward = 0.85f;
                Reason = EReason::Commit;
            }
            if (!D.bMotorJink) Act.MoveStrafe = static_cast<float>(0.35 * std::sin(SimTime * 0.6 + Self.Index * 1.7));
            return Done(Reason);
        }

        // 3. Aim: the same scan-gated component choice as v1.
        const bool bIdentified = Sim.HasIdentifiedContact(Self, TargetIdx);
        const bool bPaperdoll = Sim.HasScannedPaperdoll(Self, TargetIdx);
        const bool bTargetLight = bIdentified && Enemy.Build.Loadout.Chassis().MaxTons <= 35;
        Act.AimChoice = bPaperdoll ? Sim.ScannedAimChoice(Enemy, bTargetLight) : (bTargetLight ? 2 : 0);

        // 4. Engagement band: the pilot's own, leaning a little toward the team's when the radio is up.
        double Band = OwnBand;
        bool bNearCompanion = false, bPaired = false;
        int Living = 1;
        if (D.bTeamDoctrine && bSquad && Sim.CommsOn(Self.Team))
        {
            double TeamBand = OwnBand;
            int ReportedBands = 1;
            for (const auto& Ally : Mechs)
            {
                if (Ally.Team != Self.Team || Ally.Index == Self.Index || !Ally.Alive()) continue;
                ++Living;
                const auto Fix = Sim.FriendlyFix(Self, Ally);
                const bool bNear = Fix && Length2D(Fix->Position - Self.Position) < D.CompanionCm;
                bNearCompanion |= bNear;
                if (!Sim.HasReportedCover(Self, Ally, TargetIdx)) continue;
                const int AllyBand = Self.ReceivedCoverCalls[Ally.Index].WorkingRangeM;
                if (AllyBand <= 0) continue;
                TeamBand += AllyBand;
                ++ReportedBands;
                bPaired |= bNear && AllyBand <= D.BrawlBandM + 25.;
            }
            TeamBand /= ReportedBands;
            Band = std::clamp(0.85 * OwnBand + 0.15 * TeamBand, 0.82 * OwnBand, 1.18 * OwnBand);
        }
        if (D.bFitJobs && Self.Build.PositionStyle == EPositionStyle::Overwatch)
            Band = OwnBand * 1.12;
        if (bPress) Band *= bDuel ? 0.68 : 0.82;
        const float RangeError = static_cast<float>(std::clamp((DistM - Band) / std::max(55., Band * 0.25), -0.9, 0.95));

        // 5. Lateral movement while engaged.
        if (D.bMotorJink) Act.MoveStrafe = bLight ? 0.95f : 0.65f;
        else
        {
            const double Side = ((Self.Index % 2) == 0 ? 1. : -1.) * (std::sin(SimTime * 0.45 + Self.Index) >= 0. ? 1. : -1.);
            Act.MoveStrafe = static_cast<float>((bLight ? 0.95 : 0.65) * Side);
        }

        // 6. Fire discipline and radial movement.
        const float ShieldDirection = static_cast<float>(-Self.EffectiveShieldSide(-1));
        const float ShieldTwist = ShieldDirection * (Self.Build.ShieldSide != 0 ? 1.f : 0.8f);
        if (D.bEscapeSprint && bLight && (bHot || Self.Damage.GetStructureFraction(ERegion::Hull) < 0.60))
        {
            Act.FireChoice = 4;
            Act.MoveForward = -1.0f;
            Act.TorsoTwist = ShieldDirection * (Self.Build.ShieldSide != 0 ? 1.f : 0.6f);
            Reason = EReason::Cool;
        }
        else if (bHot)
        {
            Act.FireChoice = 0; // the motor backs into cover when there is some, straight back otherwise
            Act.MoveForward = -0.85f;
            Act.TorsoTwist = ShieldTwist;
            Reason = EReason::Cool;
        }
        else if (bCritical)
        {
            // Break contact; shoot only what is in front of the guns right now, giving ground as it does.
            const bool bShot = bDirect && bReady;
            Act.FireChoice = bShot ? 1 : 0;
            Act.MoveForward = bShot ? -0.5f : -0.85f;
            if (!bShot) Act.TorsoTwist = ShieldTwist;
            Reason = EReason::Preserve;
        }
        else
        {
            const bool bFinish = bPaperdoll && Enemy.Damage.GetStructureFraction(ERegion::Hull) < 0.45f && Heat < 0.68;
            Act.FireChoice = bFinish ? 2 : (bPoker ? 3 : 1);
            if (bPoker && !bFinish) Act.TorsoTwist = 0.75f;
            Act.MoveForward = RangeError;
            // Still closing and well ahead of the nearest wingman: let the team come up before going in.
            if (bAhead && !bFinish && RangeError > static_cast<float>(D.CohesionForward)) Act.MoveForward = static_cast<float>(D.CohesionForward);
            Reason = bFinish ? EReason::Finish : EReason::Fight;

            const bool bRecycling = Fire.Loaded > 0. && Fire.Ready < D.PokeHideReady * Fire.Loaded;
            if (D.bTeamDoctrine && bSquad && !bFinish && !bRecycling && Heat <= 0.76)
            {
                const bool bCanTrade = bDirect && Fire.Loaded > 0. && DistM <= 1.15 * Band;
                const double Close = D.ApproachProbability(bNearCompanion, bCanTrade);
                const bool bOutnumbered = Squad.LocalThreats > Squad.NearbyAllies + 1 && Squad.CoveringAllies == 0;
                if (Band <= D.BrawlBandM && DistM > (1.16 - 0.16 * Close) * Band)
                {
                    // A short-range pilot short of its band. Cross only when a wingman really has a firing lane on the target (it sees
                    // it with a loaded weapon that reaches, or holds a missile lock), or as the last pilot in a duel. A wingman that is
                    // merely close does not cover a crossing: competitive pairs that entered a bend before their team could shoot
                    // through it died there. Otherwise stage out of sight (poke mode hides a pilot with nothing in range).
                    const bool bLastDuel = Sim.CommsOn(Self.Team) && Living == 1 && Squad.LocalThreats <= 1;
                    const bool bLane = Squad.CoveringAllies >= static_cast<int>(D.CommitCover);
                    if (!bOutnumbered && (bLane || (D.bPairCommit && bPaired) || bLastDuel))
                    {
                        Act.MoveForward = static_cast<float>(0.70 + 0.25 * Close);
                        Act.MoveStrafe *= 0.3f;
                        Reason = EReason::Commit;
                    }
                    else
                    {
                        Act.MoveForward = bOutnumbered ? -0.65f : 0.f;
                        Act.MoveStrafe *= 0.35f;
                        if (D.bCover) Act.FireChoice = 3;
                        Reason = EReason::Stage;
                    }
                }
                else if (OwnBand >= D.RangedBandM && bDirect)
                {
                    // A firing lane is worth holding even a little beyond optimum; walk in again when it stops paying.
                    const double Desire = (DistM - Band) / std::max(75., 0.25 * Band);
                    Act.MoveForward = static_cast<float>(std::clamp(Desire, -0.85, bCanTrade ? 0.12 + 0.12 * Close : 0.75));
                    if (bOutnumbered) Act.MoveForward = std::min(Act.MoveForward, -0.6f);
                    Reason = EReason::Trade;
                }
            }

            // An outnumbered light with nobody covering it keeps its distance and its spot.
            if (D.bScoutDiscipline && bLight && bSquad && Squad.LocalThreats > Squad.NearbyAllies && Squad.CoveringAllies == 0 && !bFinish)
            {
                const double Standoff = std::max(Band, D.ScoutStandoffM);
                Act.MoveForward = static_cast<float>(std::clamp((DistM - Standoff) / std::max(55., Standoff * 0.25), -0.9, 0.6));
                Reason = EReason::Scout;
            }
        }

        if (D.bFitJobs && Reason == EReason::Fight && bDirect && Fire.Loaded > 0.)
        {
            const auto Style = Self.Build.PositionStyle;
            if (Style == EPositionStyle::Overwatch)
            {
                // Keep a usable sightline through the shot, including with a light sniper.
                Act.MoveStrafe *= 0.3f;
                if (bReady) Act.TorsoTwist = 0.f;
            }
            else if (bMobile && Squad.Anchor >= 0 && Squad.CoveringAllies > 0 && DistM <= 1.3 * OwnBand)
            {
                // Widen the angle away from a supporting ally until the two firing lines are distinct.
                const FVec Sight = Self.DelayedEnemyPos[T] - Self.Position;
                const FVec Away = Self.Position - Squad.AnchorPosition;
                const double Offset = (Sight.X * Away.Y - Sight.Y * Away.X) / std::max(1., DistM * 100.);
                if (std::abs(Offset) < 7500.)
                    Act.MoveStrafe = std::abs(Offset) > 200. ? std::copysign(0.45f, static_cast<float>(Offset)) :
                                     (Self.Index % 2 ? -0.45f : 0.45f);
            }
        }

        // A crippled light may still take an open shot in the final duel instead of sprinting indefinitely.
        if (bDuel && bDirect && bReady && !bHot && Act.FireChoice == 4)
        {
            Act.FireChoice = 1;
            Act.MoveForward = RangeError;
            Act.TorsoTwist = 0.f;
            Reason = EReason::Fight;
        }
        if (bPress && !bHot && !bCritical && Heat < 0.68 && Sim.HasLoadedWeapon(Self, -1.) &&
            (!bDirect || (bDuel && DistM > Band)))
        {
            Act.MoveForward = std::max(Act.MoveForward, 0.8f);
            Act.MoveStrafe *= 0.35f;
            Act.FireChoice = 1;
            Act.TorsoTwist = 0.f;
            Reason = EReason::Commit;
        }

        // Structure loss persists, so the light escape rule can otherwise suppress fire for the
        // rest of a match. Take a ready shot while still backing up when a wingman covers the lane.
        if (D.bArmedWithdrawal && bLight && Act.FireChoice == 4 && bDirect && !bHot &&
            Fire.Ready > 0. && Squad.CoveringAllies > 0 && !bOutmatched &&
            Sim.HasTradeMuzzleLane(Self, Enemy, DistM))
        {
            Act.FireChoice = 1;
            Act.TorsoTwist = 0.f;
            Act.MoveForward = -0.65f;
            Reason = EReason::Preserve;
        }
        if (D.bOpeningVolley && bDirect && (Act.FireChoice == 1 || Act.FireChoice == 3) &&
            Fire.Ready >= 0.5 * Fire.Loaded && Fire.Ready > 0. && Heat <= D.OpeningHeatFraction &&
            (Squad.CoveringAllies > 0 || bDuel) && Sim.HasTradeMuzzleLane(Self, Enemy, DistM))
        {
            Act.FireChoice = 2;
            Act.TorsoTwist = 0.f;
        }

        // 7. Give ground toward support while outmatched or alone (the command layer heads for the anchor).
        if (bRegroup && !bDuel)
        {
            Act.MoveForward = -0.85f;
            Act.MoveStrafe *= 0.35f;
            Reason = EReason::Regroup;
        }

        // 8. Jump jets: v1's ridge rule.
        Act.JumpJet = !bDuel && Self.HasJumpJets() && !bDirect && DistM < 680. && Self.JetFuel > 0.45 ? 0.8f : -1.f;
        return Done(Reason);
    }

    // Separated from the support anchor and clearly nearer the goal than it is: this pilot is out in front of its team.
    static bool AheadOfTeam(const FCanyonArenaSim& Sim, const FCanyonMech& Self, int Anchor, FVec Goal, const FCanyonDoctrine& D)
    {
        if (Anchor < 0) return false;
        const auto Fix = Sim.FriendlyFix(Self, Sim.GetMechs()[static_cast<std::size_t>(Anchor)]);
        return Fix && Length2D(Fix->Position - Self.Position) > D.CohesionCm &&
               Length2D(Fix->Position - Goal) - Length2D(Self.Position - Goal) > D.CohesionLeadCm;
    }

    // Poke-and-hide suits a loadout that does its damage in spaced volleys: mostly slow-cycling guns, or a volley that costs a
    // good share of the heat capacity, with the reach to trade from a distance.
    static bool IsPoker(const FCanyonMech& Self, const FCanyonDoctrine& D, double BandM)
    {
        if (!D.bLoadoutRoles && !D.bFitJobs)
            return Self.Build.Role == ETacticalRole::HeavyLaserVomit || Self.Build.Role == ETacticalRole::AssaultRidgePoker;
        if (BandM < D.PokeMinBandM) return false;
        double Total = 0., Slow = 0., VolleyHeat = 0.;
        const auto Online = Self.OnlineMounts();
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const std::size_t U = static_cast<std::size_t>(M);
            const auto W = Self.Arsenal.MountedWeapon(M);
            if (!W || !Online[U] || !Self.Arsenal.Groups.Members[U]) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            if (Def.Missile.bGuided || Self.Arsenal.Readout(M, true).Ammo == 0) continue;
            const double Damage = WeaponShotDamage(Spec, Def);
            Total += Damage;
            VolleyHeat += Spec.InstalledHeat();
            if (Spec.Burn + Spec.Cooldown >= D.PokeCycleSec) Slow += Damage;
        }
        if (Total <= 0.) return false;
        return Slow >= D.PokeBurstShare * Total || VolleyHeat >= D.PokeAlphaHeat * std::max(1., Self.HeatSinks().Capacity);
    }

    // The value of shooting at one known enemy now, from this pilot's own picture.
    static double TargetValue(const FCanyonArenaSim& Sim, const FCanyonMech& Self, int EnemyIdx, int AllyFocus, const FCanyonDoctrine& D)
    {
        const std::size_t E = static_cast<std::size_t>(EnemyIdx);
        const auto& Enemy = Sim.GetMechs()[E];
        const bool bDirect = Self.EnemySeenDirect[E];
        const double DistM = Length2D(Self.DelayedEnemyPos[E] - Self.Position) * 0.01;
        // How much of my best volley reaches it (0 out of range, 1 at optimum), and whether I can put it there now.
        const double Best = std::max(1.e-6, Sim.DirectFireAt(Self, std::clamp(Self.ComputeLiveEffectiveRangeMeters(), 30., 650.)).Loaded);
        const double Reach = std::clamp(Sim.DirectFireAt(Self, DistM).Loaded / Best, 0., 1.);
        double Value = (bDirect ? 1.0 : Self.EnemySpottedByAlly[E] ? 0.45 : 0.15) * (0.25 + 0.75 * Reach);
        if (Sim.HasScannedPaperdoll(Self, EnemyIdx))
            Value *= 1. + D.KillBonus * (1. - std::clamp(static_cast<double>(Enemy.Damage.GetStructureFraction(ERegion::Hull)), 0., 1.));
        if (EnemyIdx == AllyFocus) Value *= D.FocusBonus;
        if (bDirect)
        {
            // Its torso is pointed my way: it is the one shooting at me.
            const double Off = std::abs(DeltaAngle(Enemy.LegYaw + Enemy.TorsoYaw, YawOf(Self.Position - Self.DelayedEnemyPos[E])));
            if (Off < 25.) Value *= D.FacingBonus;
        }
        return Value;
    }

    static int BestTargetChoice(const FCanyonArenaSim& Sim, const FCanyonMech& Self, int AllyFocus, const FCanyonDoctrine& D)
    {
        // Concentrated fire is what kills: keep the team's focus whenever this pilot can actually shoot it.
        if (D.bFocusFirst && AllyFocus >= 0 && Self.EnemySeenDirect[static_cast<std::size_t>(AllyFocus)] &&
            Sim.DirectFireAt(Self, Length2D(Self.DelayedEnemyPos[static_cast<std::size_t>(AllyFocus)] - Self.Position) * 0.01).Loaded > 0.)
            return 1;
        // Otherwise the options in v1's order of preference, so ties keep the team's focus.
        int BestChoice = AllyFocus >= 0 ? 1 : 0;
        double BestValue = -1.;
        for (const int Choice : {1, 0, 3, 2})
        {
            if (Choice == 1 && AllyFocus < 0) continue;
            const int Enemy = Sim.SelectTargetForAction(Self, Choice, AllyFocus);
            if (Enemy < 0) continue;
            const double Value = TargetValue(Sim, Self, Enemy, AllyFocus, D);
            if (Value > BestValue + 1.e-9)
            {
                BestValue = Value;
                BestChoice = Choice;
            }
        }
        return BestChoice;
    }
};
} // namespace CanyonAI2017
