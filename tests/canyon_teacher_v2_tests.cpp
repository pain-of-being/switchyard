// The v2 scripted pilot and the v2 motor tactics: doctrine files, information hygiene, cover pockets, jink timing, and the
// optional damage-first target and aim rules.
//
//   g++ -std=c++17 -O2 -ISource/MechPrototype tests/canyon_teacher_v2_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_teacher_v2_tests
//   /tmp/canyon_teacher_v2_tests        (run from the project root: the map and geometry paths are relative)
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "../tools/mech-ai/CanyonFitTrials.h"
#include "CanyonPoptartAssist.h"
#include "CanyonTeacherV2.h"
#include "MechNeuralPilot.h"

using namespace CanyonAI2017;

namespace
{
int Failures = 0, Checks = 0;

void Check(bool Condition, const char* What)
{
    ++Checks;
    if (!Condition)
    {
        ++Failures;
        std::printf("FAIL: %s\n", What);
    }
}

bool SameAction(const FTacticalAction& A, const FTacticalAction& B)
{
    return A.MoveForward == B.MoveForward && A.MoveStrafe == B.MoveStrafe && A.TorsoTwist == B.TorsoTwist && A.JumpJet == B.JumpJet &&
           A.TargetChoice == B.TargetChoice && A.AimChoice == B.AimChoice && A.FireChoice == B.FireChoice;
}

bool SameCommand(const MechBot::FCommand& A, const MechBot::FCommand& B)
{
    return A.Drive == B.Drive && A.Steer == B.Steer && A.DesiredYaw == B.DesiredYaw && A.DesiredPitch == B.DesiredPitch &&
           A.Trigger == B.Trigger && A.TappedGroups == B.TappedGroups && A.bJets == B.bJets && A.AimRegion == B.AimRegion &&
           A.bTwisting == B.bTwisting;
}

void TestDoctrine()
{
    FCanyonDoctrine D;
    std::string Error;
    Check(D.Apply("-bCover,JinkFlipSec=3.5,+bPairCommit", &Error) && !D.bCover && D.bPairCommit && D.JinkFlipSec == 3.5,
          "a doctrine spec sets switches and numbers");
    Check(!D.Apply("NoSuchSetting=1", &Error) && !Error.empty(), "an unknown doctrine key is refused");
    Check(!D.Apply("JinkFlipSec=abc", &Error), "a malformed doctrine value is refused");

    const char* Path = "/tmp/canyon_teacher_v2_doctrine.txt";
    {
        std::ofstream File(Path);
        File << "# a fitted doctrine\ncanyon-approach-v1 0.25 1.5 -0.75\nBrawlBandM 380\nbScoutDiscipline 0\n";
    }
    FCanyonDoctrine Loaded;
    Check(Loaded.Load(Path, &Error) && Loaded.ApproachBias == 0.25 && Loaded.ApproachCompanion == 1.5 && Loaded.ApproachEstablished == -0.75 &&
          Loaded.BrawlBandM == 380. && !Loaded.bScoutDiscipline, "a doctrine file loads, including a competitive approach prior line");
    {
        std::ofstream File(Path);
        File << "BrawlBandM 380\nNotASetting 1\n";
    }
    FCanyonDoctrine Kept;
    Kept.BrawlBandM = 123.;
    Check(!Kept.Load(Path, &Error) && Kept.BrawlBandM == 123., "a bad doctrine file changes nothing");
    FCanyonDoctrine Defaults, Damage;
    Check(!Defaults.bDamageTargets && !Defaults.bDamageAim, "the damage-first rules are off by default");
    Check(Damage.Apply("+bDamageTargets,+bDamageAim,WearBonus=2.5,ArmAimWeight=0", &Error) && Damage.bDamageTargets && Damage.bDamageAim &&
          Damage.WearBonus == 2.5 && Damage.ArmAimWeight == 0., "a doctrine spec turns the damage-first rules on and sets their numbers");
    FCanyonDoctrine Prior;
    Check(Prior.ApproachProbability(true, false) > Prior.ApproachProbability(false, false) &&
          Prior.ApproachProbability(false, true) < Prior.ApproachProbability(false, false),
          "the fitted prior closes more readily with a companion and less once a lane is established");
    std::remove(Path);
}

// Fly both sides with the v2 pilot for Seconds, returning the simulator mid-fight. Doctrine, when given, is both teams'.
void Fly(FCanyonArenaSim& Sim, int TeamSize, bool bClose, double Seconds, const FCanyonDoctrine* Doctrine = nullptr)
{
    Sim.TacticsV2 = {true, true};
    if (Doctrine) Sim.Doctrine = {*Doctrine, *Doctrine};
    Sim.ResetMatch(TeamSize, bClose);
    std::vector<FTacticalAction> Acts(static_cast<std::size_t>(2 * TeamSize));
    while (!Sim.IsDone() && Sim.GetTime() < Seconds)
    {
        for (const auto& M : Sim.GetMechs())
            if (M.Alive()) Acts[static_cast<std::size_t>(M.Index)] = FCanyonTeacherV2::Decide(Sim, M.Index, Sim.GetTime());
        Sim.Step(Acts);
    }
}

// A pilot's decision and its motor command must not depend on anything it has no way to know. With Doctrine, the same drill
// under that doctrine (the damage-first rules read component wear, which only a completed scan may reveal).
void TestHygiene(const FCanyonMap& Map, const FCanyonDoctrine* Doctrine = nullptr)
{
    const auto& Pool = GetCanyonFitPool();
    int Unknown = 0, Unscanned = 0, ActionChanged = 0, CommandChanged = 0;
    for (uint64_t Seed = 11; Seed < 23; ++Seed)
    {
        FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
        Fly(Sim, 8, Seed % 2 == 0, 20. + 9. * static_cast<double>(Seed % 5), Doctrine);
        const int N = static_cast<int>(Sim.GetMechs().size());
        for (int I = 0; I < N; ++I)
        {
            const auto& Self = Sim.GetMechs()[static_cast<std::size_t>(I)];
            if (!Self.ReactorOnline()) continue;
            for (int J = 0; J < N; ++J)
            {
                const auto& Enemy = Sim.GetMechs()[static_cast<std::size_t>(J)];
                const std::size_t E = static_cast<std::size_t>(J);
                if (Enemy.Team == Self.Team || !Enemy.Alive()) continue;
                const bool bKnown = Self.EnemySeenDirect[E] || Self.EnemySpottedByAlly[E] || Self.LastEnemySeenTime[E] > -50.;
                const bool bScanned = Sim.HasScannedPaperdoll(Self, J);
                if (bKnown && (bScanned || !Self.EnemySeenDirect[E])) continue;

                // A: an enemy this pilot has never seen or heard of stands somewhere else entirely.
                // B: an enemy it sees but has not scanned has lost armour it cannot read.
                FCanyonArenaSim Twin = Sim;
                auto& Hidden = Twin.GetMechsMutable()[E];
                if (!bKnown)
                {
                    Hidden.Position = Hidden.Position + FVec{23000., -17000., 0.};
                    Hidden.LegYaw += 140.;
                    ++Unknown;
                }
                else
                {
                    for (int Hit = 0; Hit < 3; ++Hit)
                        Hidden.Damage.ApplyWeaponImpact(ERegion::LeftTorso, 9.f, MechChassis::EArmorFacing::Front, 0.f);
                    if (Hidden.Damage.IsMechDestroyed() || Hidden.Damage.IsDisabled(ERegion::LeftTorso)) continue; // a visible change
                    ++Unscanned;
                }
                const auto A = FCanyonTeacherV2::Decide(Sim, I, Sim.GetTime());
                const auto B = FCanyonTeacherV2::Decide(Twin, I, Twin.GetTime());
                ActionChanged += !SameAction(A, B);
                FCanyonArenaSim One = Sim, Two = Twin; // the command layer writes controller memory: translate on copies
                const auto CmdA = One.TranslateTacticalAction(One.GetMechsMutable()[static_cast<std::size_t>(I)], A, FCanyonArenaSim::PhysicsDt);
                const auto CmdB = Two.TranslateTacticalAction(Two.GetMechsMutable()[static_cast<std::size_t>(I)], A, FCanyonArenaSim::PhysicsDt);
                CommandChanged += !SameCommand(CmdA, CmdB);
            }
        }
    }
    std::printf("hygiene%s: %d unknown-enemy and %d unscanned-armour perturbations\n", Doctrine ? (Doctrine->bFitJobs ? " (team doctrine)" : " (damage-first)") : "", Unknown, Unscanned);
    Check(Unknown >= 20, "the hygiene drill found pilots with enemies they know nothing about");
    Check(Unscanned >= 20, "the hygiene drill found pilots looking at unscanned enemies");
    Check(ActionChanged == 0, "the pilot decision ignores unknown enemy positions and unscanned armour");
    Check(CommandChanged == 0, "the motor command ignores unknown enemy positions and unscanned armour");
}

// Read the two colours on the target's front paperdoll with equal weight.
double WearOf(const FCanyonMech& Mech, ERegion Region)
{
    return 1. - .5 * (Mech.Damage.GetArmorFraction(Region, false) + Mech.Damage.GetStructureFraction(Region));
}

// Small front hits on one component until Share of it is gone. False when that destroyed the component or the mech.
bool WearDown(FCanyonMech& Mech, ERegion Region, double Share)
{
    for (int Hit = 0; Hit < 600 && WearOf(Mech, Region) < Share; ++Hit)
        Mech.Damage.ApplyWeaponImpact(Region, 1.5f, MechChassis::EArmorFacing::Front, 0.f);
    return !Mech.Damage.IsMechDestroyed() && !Mech.Damage.IsDisabled(Region);
}

const ERegion kComponents[] = {ERegion::Hull,    ERegion::LeftTorso, ERegion::RightTorso, ERegion::LeftLeg,
                               ERegion::RightLeg, ERegion::LeftArm,   ERegion::RightArm};

// Damage first: the aim goes to the most worn component a shot can reach and moves to the next when that one is covered; target
// option 2 goes where this pilot's own volley counts for most. Both read wear from a completed scan and nothing else.
void TestDamageFirst(const FCanyonMap& Map)
{
    const auto& Pool = GetCanyonFitPool();
    FCanyonDoctrine Damage;
    Damage.bDamageTargets = Damage.bDamageAim = true;

    int Scanned = 0, AimedMostWorn = 0, AimedNext = 0, BadAim = 0, MissedWorn = 0, KeptChoice = 0, FreshMoved = 0;
    int Unscanned = 0, UnscannedMoved = 0;
    int InReach = 0, PickedOutOfReach = 0, NoReach = 0, NoReachDiffers = 0;
    int WearCases = 0, WearIgnoredFails = 0, WearDropped = 0, WearHeld = 0, KeenCases = 0, KeenMissed = 0;
    int LaneCases = 0, LaneStillBlocked = 0, LaneBuilt = 0, LaneBuiltFails = 0, LaneBuiltMoved = 0;
    for (uint64_t Seed = 61; Seed < 85; ++Seed)
    {
        FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
        Fly(Sim, 8, Seed % 2 == 0, 22. + 7. * static_cast<double>(Seed % 5), &Damage);
        const int N = static_cast<int>(Sim.GetMechs().size());
        for (int I = 0; I < N; ++I)
        {
            const auto& Self = Sim.GetMechs()[static_cast<std::size_t>(I)];
            if (!Self.ReactorOnline()) continue;

            // Target option 2: with an enemy in its sights and in reach of a loaded gun, the pick is one of those.
            bool bAnyInReach = false;
            for (const auto& Enemy : Sim.GetMechs())
            {
                if (Enemy.Team == Self.Team || !Enemy.Alive() || !Self.EnemySeenDirect[static_cast<std::size_t>(Enemy.Index)]) continue;
                const double DistM = Length2D(Self.DelayedEnemyPos[static_cast<std::size_t>(Enemy.Index)] - Self.Position) * 0.01;
                bAnyInReach |= Sim.DirectFireAt(Self, DistM).Loaded > 0.;
            }
            const int Pick = Sim.SelectTargetForAction(Self, 2, -1);
            if (bAnyInReach)
            {
                ++InReach;
                const std::size_t P = static_cast<std::size_t>(Pick);
                const bool bGood = Pick >= 0 && Self.EnemySeenDirect[P] &&
                                   Sim.DirectFireAt(Self, Length2D(Self.DelayedEnemyPos[P] - Self.Position) * 0.01).Loaded > 0.;
                PickedOutOfReach += !bGood;
            }
            else
            {
                // Nothing to hit: whom to close on is v1's plain ordering.
                ++NoReach;
                NoReachDiffers += Pick != Sim.SelectTargetForAction(Self, 0, -1);
            }

            // A wingman in the line of fire: with the blocked share at zero, an enemy behind a wingman is never preferred to one
            // with a clear line and a real volley. Checked on the fight as it stands, and again with a wingman stood on the line
            // to the enemy this pilot had picked, which must then move the pick.
            if (bAnyInReach && Pick >= 0)
            {
                const auto LaneDrill = [&](const FCanyonArenaSim& World, int& Cases, int& Fails, int* MovedOff) {
                    const auto& Me = World.GetMechs()[static_cast<std::size_t>(I)];
                    const auto Blocked = [&](int EnemyIdx) {
                        const FVec From = Me.Eye(), To = Me.DelayedEnemyPos[static_cast<std::size_t>(EnemyIdx)] - From;
                        const double Reach = Length(To);
                        return Reach > 1. &&
                               World.AllyNearShot(Me, From, To * (1. / Reach), Reach, Damage.LaneLeadSec, Damage.LaneTargetRadiusCm);
                    };
                    bool bClearChoice = false;
                    for (const auto& Enemy : World.GetMechs())
                    {
                        const std::size_t E = static_cast<std::size_t>(Enemy.Index);
                        if (Enemy.Team == Me.Team || !Enemy.Alive() || !Me.EnemySeenDirect[E] || Blocked(Enemy.Index)) continue;
                        bClearChoice |= World.DirectFireAt(Me, Length2D(Me.DelayedEnemyPos[E] - Me.Position) * 0.01).Loaded > 10.;
                    }
                    if (!bClearChoice) return;
                    FCanyonArenaSim Polite = World;
                    Polite.Doctrine[static_cast<std::size_t>(Me.Team)].LaneBlockedShare = 0.;
                    const int PolitePick = Polite.SelectTargetForAction(Polite.GetMechs()[static_cast<std::size_t>(I)], 2, -1);
                    ++Cases;
                    Fails += PolitePick < 0 || Blocked(PolitePick);
                    if (MovedOff) *MovedOff += PolitePick != Pick;
                };
                LaneDrill(Sim, LaneCases, LaneStillBlocked, nullptr);

                FCanyonArenaSim Crowded = Sim;
                for (auto& Ally : Crowded.GetMechsMutable())
                {
                    if (Ally.Team != Self.Team || Ally.Index == I || !Ally.Alive()) continue;
                    const FVec Mid = Self.Eye() + (Self.DelayedEnemyPos[static_cast<std::size_t>(Pick)] - Self.Eye()) * 0.5;
                    Ally.Position = Mid - (Ally.RegionCenter(ERegion::Hull) - Ally.Position); // its hull centre on the line
                    LaneDrill(Crowded, LaneBuilt, LaneBuiltFails, &LaneBuiltMoved);
                    break;
                }
            }

            for (int J = 0; J < N; ++J)
            {
                const auto& Enemy = Sim.GetMechs()[static_cast<std::size_t>(J)];
                if (Enemy.Team == Self.Team || !Enemy.Alive() || !Self.EnemySeenDirect[static_cast<std::size_t>(J)]) continue;
                const ERegion Worn = kComponents[static_cast<std::size_t>((I + J + static_cast<int>(Seed)) % 5)]; // a torso section or a leg
                FCanyonArenaSim Twin = Sim;
                auto& Target = Twin.GetMechsMutable()[static_cast<std::size_t>(J)];
                const uint8_t ShedBefore = Target.ShedSections;
                if (!WearDown(Target, Worn, 0.7)) continue;
                Target.UpdateShedSections();
                if (Target.ShedSections != ShedBefore) continue; // a visible change
                const auto& Viewer = Twin.GetMechs()[static_cast<std::size_t>(I)];
                const ERegion Choice = (I + J) % 2 ? ERegion::Hull : ERegion::LeftLeg;
                const ERegion Aim = Twin.DamageAimRegionV2(Viewer, Target, Choice);

                if (!Twin.HasScannedPaperdoll(Viewer, J))
                {
                    ++Unscanned;
                    UnscannedMoved += Aim != Choice;
                    UnscannedMoved += Twin.SelectTargetForAction(Viewer, 2, -1) != Pick;
                    continue;
                }
                ++Scanned;

                // The most worn live component that a shot can reach, worked out here from the damage model and the sight lines.
                double BestWear = -1., TopWear = -1.;
                ERegion Top = ERegion::Hull;
                for (const ERegion Region : kComponents)
                {
                    if (Target.Damage.IsDisabled(Region)) continue;
                    const double Wear = WearOf(Target, Region);
                    if (Wear > TopWear) { TopWear = Wear; Top = Region; }
                    if (Wear > BestWear && Twin.ComponentOpen(Viewer, Target, Region)) BestWear = Wear;
                }
                if (BestWear >= Damage.MinAimWear)
                {
                    const bool bOpen = Twin.ComponentOpen(Viewer, Target, Aim);
                    BadAim += !bOpen || Target.Damage.IsDisabled(Aim);
                    MissedWorn += WearOf(Target, Aim) + 1.e-9 < BestWear;
                    AimedMostWorn += Aim == Top;
                    AimedNext += Aim != Top && bOpen; // the most worn component is covered: the next one that is open
                }
                else
                {
                    ++KeptChoice;
                    FreshMoved += Aim != Choice; // nothing worn is open: the pilot's own choice stands
                }

                // Known wear moves the target pick only through the doctrine's wear bonus, and only ever towards the worn enemy.
                // A pilot reads wear on the contact it holds and no other, so the bonus keeps it there; it cannot draw it elsewhere.
                const double DistM = Length2D(Viewer.DelayedEnemyPos[static_cast<std::size_t>(J)] - Viewer.Position) * 0.01;
                if (BestWear < 0.5 || Twin.DirectFireAt(Viewer, DistM).Loaded <= 0.) continue;
                ++WearCases;
                FCanyonArenaSim Plain = Twin;
                Plain.Doctrine[static_cast<std::size_t>(Self.Team)].WearBonus = 0.;
                Plain.Doctrine[static_cast<std::size_t>(Self.Team)].ShedWear = 0.;
                FCanyonArenaSim PlainBefore = Sim;
                PlainBefore.Doctrine = Plain.Doctrine;
                const int PlainPick = Plain.SelectTargetForAction(Plain.GetMechs()[static_cast<std::size_t>(I)], 2, -1);
                WearIgnoredFails += PlainPick != PlainBefore.SelectTargetForAction(PlainBefore.GetMechs()[static_cast<std::size_t>(I)], 2, -1);
                const int After = Twin.SelectTargetForAction(Viewer, 2, -1);
                WearDropped += Pick == J && After != J;
                // With a large bonus, the worn enemy this pilot holds and can hit is its target whatever the volley alone says.
                if (Twin.DirectFireAt(Viewer, DistM).Loaded >= 1.)
                {
                    FCanyonArenaSim Keen = Twin;
                    auto& KeenDoctrine = Keen.Doctrine[static_cast<std::size_t>(Self.Team)];
                    KeenDoctrine.WearBonus = 1000.;
                    KeenDoctrine.ShedWear = 0.;
                    const int KeenPick = Keen.SelectTargetForAction(Keen.GetMechs()[static_cast<std::size_t>(I)], 2, -1);
                    ++KeenCases;
                    KeenMissed += KeenPick != J;
                    WearHeld += PlainPick != J && KeenPick == J;
                }
            }
        }
    }
    std::printf("damage first: aim on %d scanned targets (%d most worn, %d next open, %d nothing worn open), %d unscanned; "
                "target with %d in reach, %d none in reach, %d wear cases (%d held by wear alone)\n",
                Scanned, AimedMostWorn, AimedNext, KeptChoice, Unscanned, InReach, NoReach, WearCases, WearHeld);
    Check(Scanned >= 20 && Unscanned >= 30, "the damage-first drill found scanned and unscanned targets in sight");
    Check(BadAim == 0, "the aim never goes to a covered or destroyed component for its wear");
    Check(MissedWorn == 0, "the aim goes to the most worn component a shot can reach");
    Check(AimedMostWorn >= 10, "an open, worn component is aimed at");
    Check(AimedNext >= 1, "with the most worn component covered, the aim moves to the next that is open");
    Check(FreshMoved == 0, "with nothing worn in reach, the pilot's own aim choice stands");
    Check(UnscannedMoved == 0, "wear on an unscanned enemy changes neither the aim nor the target");
    Check(InReach >= 30 && PickedOutOfReach == 0, "with an enemy in sight and in reach, the target is one this pilot can hit now");
    Check(NoReach >= 10 && NoReachDiffers == 0, "with nothing to hit, the target is v1's plain choice");
    Check(WearCases >= 10 && WearIgnoredFails == 0, "wear moves the target only through the doctrine's wear bonus");
    Check(WearDropped == 0, "wearing the chosen target never moves the pick off it");
    Check(KeenCases >= 8 && KeenMissed == 0, "with a large wear bonus, the worn enemy a pilot holds and can hit is its target");
    std::printf("damage first: %d pilots with a clear line to choose; %d more with a wingman stood on the line to their pick\n",
                LaneCases, LaneBuilt);
    Check(LaneCases >= 30 && LaneStillBlocked == 0, "with the blocked share at zero, a clear line is preferred to one a wingman stands in");
    Check(LaneBuilt >= 10 && LaneBuiltFails == 0 && LaneBuiltMoved == LaneBuilt,
          "a wingman stepping onto the line to the pick moves it to an enemy with a clear line");
}

void TestCoverAndJink(const FCanyonMap& Map)
{
    const auto& Pool = GetCanyonFitPool();
    int Pockets = 0, Bad = 0, Hides = 0;
    for (uint64_t Seed = 31; Seed < 37; ++Seed)
    {
        FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
        Fly(Sim, 8, true, 30.);
        for (const auto& Self : Sim.GetMechs())
        {
            if (!Self.ReactorOnline() || !Self.bGrounded) continue;
            Hides += Self.Tactics.Ducks;
            const auto Threats = Sim.KnownThreats(Self);
            FVec Pocket;
            if (!Threats.Count || !Sim.FindCoverPocket(Self, Threats, Pocket)) continue;
            ++Pockets;
            const FVec Head = Pocket + FVec{0., 0., Self.Eye().Z - Self.Position.Z};
            bool bHidden = Map.IsWalkLineClear(Self.Position, Pocket, 230.) && Length2D(Pocket - Self.Position) <= 6000. + 1.;
            for (int K = 0; K < Threats.Count; ++K) bHidden &= !Map.HasLineOfSight(Threats.Eye[static_cast<std::size_t>(K)], Head);
            Bad += !bHidden;
        }
    }
    std::printf("cover: %d pockets checked, %d hides flown\n", Pockets, Hides);
    Check(Pockets >= 10, "mid-fight pilots find cover pockets");
    Check(Bad == 0, "every pocket is reachable on foot and screened from every known threat");
    Check(Hides > 0, "the v2 pilot actually uses cover in a fight");

    // Jink: a constant strafe request while engaged comes out alternating on v1's schedule; a small strafe is left alone.
    FCanyonArenaSim Sim(&Map, 41, Pool.Builds);
    Fly(Sim, 8, true, 14.);
    int Engaged = 0, Wrong = 0, Touched = 0;
    for (const auto& Self : Sim.GetMechs())
    {
        if (!Self.ReactorOnline()) continue;
        const int Target = Sim.SelectTargetForAction(Self, 0, -1);
        if (Target < 0 || !Self.EnemySeenDirect[static_cast<std::size_t>(Target)]) continue;
        ++Engaged;
        for (const double Time : {6.2, 9.9, 14.1, 21.3})
        {
            FCanyonArenaSim Copy = Sim;
            Copy.SetLiveClock(Time);
            auto& Pilot = Copy.GetMechsMutable()[static_cast<std::size_t>(Self.Index)];
            Pilot.LastEnemySeenTime[static_cast<std::size_t>(Target)] = Time;
            FTacticalAction Act;
            Act.TargetChoice = 0;
            Act.MoveStrafe = 0.8f;
            FCanyonArenaSim::FTacticsV2Plan Plan;
            Copy.PlanTacticsV2(Pilot, Act, Target, FCanyonArenaSim::PhysicsDt, Plan);
            const double Side = ((Self.Index % 2) == 0 ? 1. : -1.) * (std::sin(Time * MechBot::Pi / 6.98 + Self.Index) >= 0. ? 1. : -1.);
            Wrong += std::abs(Act.MoveStrafe - 0.8 * Side) > 1.e-5;
            FTacticalAction Small;
            Small.TargetChoice = 0;
            Small.MoveStrafe = -0.3f;
            Copy.PlanTacticsV2(Pilot, Small, Target, FCanyonArenaSim::PhysicsDt, Plan);
            Touched += Small.MoveStrafe != -0.3f;
        }
    }
    Check(Engaged > 0, "the jink drill has an engaged pilot");
    Check(Wrong == 0, "an engaged strafe request alternates on the motor's schedule");
    Check(Touched == 0, "a small deliberate strafe is not turned into a jink");
}

// With the switch off, the command layer never touches the tactical memory and the v1 teacher flies exactly as before.
void TestSwitchedOff(const FCanyonMap& Map)
{
    const auto& Pool = GetCanyonFitPool();
    FCanyonArenaSim Sim(&Map, 51, Pool.Builds);
    Sim.ResetMatch(8, true);
    std::vector<FTacticalAction> Acts(16);
    for (int Step = 0; Step < 120 && !Sim.IsDone(); ++Step)
    {
        for (const auto& M : Sim.GetMechs())
            if (M.Alive()) Acts[static_cast<std::size_t>(M.Index)] = FCanyonHeuristicTeacher::Decide(Sim, M.Index, Sim.GetTime());
        Sim.Step(Acts);
    }
    bool bUntouched = true;
    for (const auto& M : Sim.GetMechs())
        bUntouched &= M.Tactics.Ducks == 0 && M.Tactics.PeekTime == -100. && M.Tactics.DuckSeconds == 0. && M.Tactics.SearchSeconds == 0.;
    Check(bUntouched, "with TacticsV2 off the command layer leaves the tactical memory alone");
}

// Observable-only boundaries across teacher, tactics, and poptart assist:
// hidden/post-loss/allied-spot/report-only enemy geometry, chassis offsets, facing, and internal weapon state
// must not leak, while genuinely visible heading cues and legal terrain ridge projection are preserved.
void TestObservableBoundaries(const FCanyonMap& Map)
{
    const auto& Pool = GetCanyonFitPool();
    FCanyonDoctrine Rich;
    Rich.bDamageTargets = Rich.bDamageAim = Rich.bThreatTargets = Rich.bTradeTiming = true;

    int HiddenChecks = 0, HiddenActionDiffs = 0, HiddenLaneLeaks = 0, HiddenAimLeaks = 0, HiddenPointDiffs = 0;
    int VisibleHeadingChecks = 0, VisibleHeadingBad = 0, HiddenHeadingLeaks = 0;

    for (uint64_t Seed = 101; Seed < 113; ++Seed)
    {
        FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
        Fly(Sim, 8, Seed % 2 == 0, 20. + 5. * static_cast<double>(Seed % 4), &Rich);
        const int N = static_cast<int>(Sim.GetMechs().size());
        for (int I = 0; I < N; ++I)
        {
            const auto& Self = Sim.GetMechs()[static_cast<std::size_t>(I)];
            if (!Self.ReactorOnline()) continue;
            for (int J = 0; J < N; ++J)
            {
                const auto& Enemy = Sim.GetMechs()[static_cast<std::size_t>(J)];
                const std::size_t E = static_cast<std::size_t>(J);
                if (Enemy.Team == Self.Team || !Enemy.Alive()) continue;

                // 1. Known-but-not-directly-seen contact (allied spot, post-loss memory, or radio report):
                //    perturbing live geometry, chassis scale, pose, shed sections, and internal arsenal must not leak.
                const bool bKnownNonDirect = !Self.EnemySeenDirect[E] &&
                    (Self.EnemySpottedByAlly[E] || Sim.GetTime() - Self.LastEnemySeenTime[E] < 12.0);
                if (bKnownNonDirect)
                {
                    ++HiddenChecks;
                    FCanyonArenaSim Twin = Sim;
                    auto& Hidden = Twin.GetMechsMutable()[E];
                    // Force a scanned paperdoll on a spotted target to specifically exercise DamageAimRegionV2 / ComponentOpen!
                    if (Self.EnemySpottedByAlly[E])
                    {
                        auto& ViewerMut = Twin.GetMechsMutable()[static_cast<std::size_t>(I)];
                        ViewerMut.SelectedEnemyIdx = J;
                        ViewerMut.HudSelection = J;
                        ViewerMut.Scans[E].Advance(10., 20000., true);
                        WearDown(Hidden, ERegion::LeftTorso, 0.75);
                    }
                    const auto& TwinSelf = Twin.GetMechs()[static_cast<std::size_t>(I)];
                    const auto& TwinEnemy = Twin.GetMechs()[E];
                    HiddenLaneLeaks += Twin.HasDirectFireLane(TwinSelf, TwinEnemy) ? 1 : 0;
                    HiddenLaneLeaks += Twin.HasTradeMuzzleLane(TwinSelf, TwinEnemy, 300.) ? 1 : 0;
                    HiddenLaneLeaks += Twin.ComponentOpen(TwinSelf, TwinEnemy, ERegion::Hull) ? 1 : 0;
                    HiddenAimLeaks += Twin.DamageAimRegionV2(TwinSelf, TwinEnemy, ERegion::Hull) != ERegion::Hull ? 1 : 0;

                    const FVec PtA = FCanyonPoptartAssist::KnownTargetPoint(Sim, Self, J);
                    const auto ActA = FCanyonTeacherV2::Decide(Sim, I, Sim.GetTime());
                    const double ValA = FCanyonTeacherV2::TargetValue(Sim, Self, J, -1, Rich);

                    FCanyonArenaSim Perturbed = Sim;
                    auto& Mod = Perturbed.GetMechsMutable()[E];
                    Mod.Position = Mod.Position + FVec{14000., -9000., 600.};
                    Mod.LegYaw = YawOf(Self.Position - Self.DelayedEnemyPos[E]);
                    Mod.TorsoYaw = 0.f;
                    Mod.WeaponYaw = 20.f;
                    Mod.bArmLocked = false;
                    Mod.ChassisScale = 1.75;
                    Mod.ShedSections = 0xFF;
                    Mod.Arsenal.Heat = 0.95 * Mod.HeatSinks().Capacity;
                    for (auto& C : Mod.Arsenal.Cycles)
                    {
                        C.ReadyAt = 99.;
                        C.ChargeStart = Mod.Arsenal.Time;
                        C.LastEmission = Mod.Arsenal.Time;
                    }
                    const auto& PertSelf = Perturbed.GetMechs()[static_cast<std::size_t>(I)];
                    const FVec PtB = FCanyonPoptartAssist::KnownTargetPoint(Perturbed, PertSelf, J);
                    const auto ActB = FCanyonTeacherV2::Decide(Perturbed, I, Perturbed.GetTime());
                    const double ValB = FCanyonTeacherV2::TargetValue(Perturbed, PertSelf, J, -1, Rich);

                    HiddenPointDiffs += Length(PtA - PtB) > 1.e-6 ? 1 : 0;
                    HiddenActionDiffs += !SameAction(ActA, ActB) ? 1 : 0;
                    HiddenHeadingLeaks += std::abs(ValA - ValB) > 1.e-9 ? 1 : 0;
                }

                // 2. Personally seen contact: visible heading cue uses DelayedEnemyPos (not live Position) and stays active.
                if (Self.EnemySeenDirect[E] && VisibleHeadingChecks < 40)
                {
                    ++VisibleHeadingChecks;
                    FCanyonArenaSim Facing = Sim;
                    auto& EFace = Facing.GetMechsMutable()[E];
                    const double TowardSelf = YawOf(Self.Position - Self.DelayedEnemyPos[E]);
                    EFace.LegYaw = TowardSelf;
                    EFace.TorsoYaw = 0.f;
                    const double ValFacing = FCanyonTeacherV2::TargetValue(Facing, Facing.GetMechs()[static_cast<std::size_t>(I)], J, -1, Rich);

                    // Moving live Position without changing DelayedEnemyPos must not alter TargetValue's heading check.
                    FCanyonArenaSim Shifted = Facing;
                    Shifted.GetMechsMutable()[E].Position = Shifted.GetMechs()[E].Position + FVec{25000., 25000., 0.};
                    const double ValShifted = FCanyonTeacherV2::TargetValue(Shifted, Shifted.GetMechs()[static_cast<std::size_t>(I)], J, -1, Rich);

                    FCanyonArenaSim Away = Facing;
                    Away.GetMechsMutable()[E].TorsoYaw = 90.f;
                    const double ValAway = FCanyonTeacherV2::TargetValue(Away, Away.GetMechs()[static_cast<std::size_t>(I)], J, -1, Rich);

                    VisibleHeadingBad += (std::abs(ValFacing - ValShifted) > 1.e-9 || ValFacing <= ValAway + 1.e-9) ? 1 : 0;
                }
            }
        }
    }

    // 3. Poptart assist: hidden enemy standing along a muzzle/sight ray must never mask ridge terrain in BuildClearToFire,
    //    and SurveyRidge on a hidden ridge track preserves legal terrain projection using the simple estimate.
    int JumpBuild = -1;
    for (std::size_t B = 0; B < Pool.Builds.size(); ++B)
    {
        if (Pool.Builds[B].Loadout.JumpJetCount() > 0)
        {
            FCanyonArenaSim Probe(&Map, 777, Pool.Builds);
            const std::vector<int> Pair{static_cast<int>(B), static_cast<int>(B)};
            Probe.ResetMatch(1, true, &Pair);
            if (FCanyonPoptartAssist::IsCapable(Probe.GetMechs()[0]))
            {
                JumpBuild = static_cast<int>(B);
                break;
            }
        }
    }
    Check(JumpBuild >= 0, "found a precision jump-capable build for poptart assist boundary checks");
    bool bClearMaskUnchanged = false, bSurveyUnchanged = false;
    if (JumpBuild >= 0)
    {
        const std::vector<int> Pair{JumpBuild, JumpBuild};
        FCanyonArenaSim PSim(&Map, 778, Pool.Builds);
        PSim.ResetMatch(1, true, &Pair);
        auto& Shooter = PSim.GetMechsMutable()[0];
        auto& Target = PSim.GetMechsMutable()[1];
        // Verified surveyed ridge site (COVERED_RIDGE_3): shooter behind ridge, hidden target beyond it.
        Shooter.Position = {496.9, 18744.5, Map.FloorHeightCm(496.9, 18744.5)};
        Target.Position = {-17349.5, -15538.9, Map.FloorHeightCm(-17349.5, -15538.9)};
        Shooter.LegYaw = YawOf(Target.Position - Shooter.Position);
        Shooter.TorsoYaw = Shooter.WeaponYaw = Shooter.Pitch = Shooter.WeaponPitch = 0.f;
        Shooter.EnemySeenDirect.fill(false);
        Shooter.DelayedEnemyPos[1] = Target.Position;
        Shooter.LastEnemySeenTime[1] = PSim.GetTime();

        FCanyonPoptartAssist Assist;
        Assist.Enabled = {true, false};
        const FVec Pt1 = FCanyonPoptartAssist::KnownTargetPoint(PSim, Shooter, 1);
        const auto S1 = Assist.SurveyRidge(PSim, Shooter, 1, 1, Pt1);

        // Place an unseen enemy right in front of the shooter's muzzle along the ridge ray and perturb its pose/scale.
        const float AimPitch = static_cast<float>(std::clamp(PitchOf(Pt1 - Shooter.Eye()), -32., 32.));
        Shooter.Pitch = Shooter.WeaponPitch = AimPitch;
        FCanyonArenaSim PSim2 = PSim;
        auto& Hidden2 = PSim2.GetMechsMutable()[1];
        Hidden2.Position = Shooter.Position + Direction(Shooter.LegYaw, 0.) * 2500.;
        Hidden2.Position.Z = Map.FloorHeightCm(Hidden2.Position.X, Hidden2.Position.Y);
        Hidden2.LegYaw += 110.;
        Hidden2.ChassisScale = 1.65;
        const FVec Pt2 = FCanyonPoptartAssist::KnownTargetPoint(PSim2, PSim2.GetMechs()[0], 1);
        const auto S2 = Assist.SurveyRidge(PSim2, PSim2.GetMechs()[0], 1, 1, Pt2);
        bSurveyUnchanged = S1.bHasEligibleGun && S1.bReachable &&
                           S1.bGroundClear == S2.bGroundClear && S1.bReachable == S2.bReachable &&
                           std::abs(S1.NeededRiseCm - S2.NeededRiseCm) < 1.e-6 && S1.ClearedMounts == S2.ClearedMounts;

        MechBot::FCommand Cmd{};
        Cmd.Trigger = 0x3Fu;
        Cmd.AimDistanceCm = Length(Pt1 - Shooter.Eye());
        TimberWolf::FOnlineMounts Clear1{}, Clear2{};
        const bool Gated1 = Assist.BuildClearToFire(PSim, PSim.GetMechs()[0], Cmd, Clear1);
        const bool Gated2 = Assist.BuildClearToFire(PSim2, PSim2.GetMechs()[0], Cmd, Clear2);
        bClearMaskUnchanged = Gated1 && Gated1 == Gated2 && Clear1 == Clear2;
    }

    // 4. Hidden death of an unseen remembered enemy must not exclude its last-known track in tactics or poptart assist.
    bool bHiddenDeathInvariance = false;
    if (JumpBuild >= 0)
    {
        const std::vector<int> Pair{JumpBuild, JumpBuild};
        FCanyonArenaSim AliveSim(&Map, 779, Pool.Builds);
        AliveSim.ResetMatch(1, true, &Pair);
        AliveSim.TacticsV2 = {true, true};
        AliveSim.Doctrine[0].bDamageTargets = true;
        AliveSim.Doctrine[0].bSearch = true;
        AliveSim.SetLiveClock(10.);
        auto& S = AliveSim.GetMechsMutable()[0];
        auto& E = AliveSim.GetMechsMutable()[1];
        S.Position = {496.9, 18744.5, Map.FloorHeightCm(496.9, 18744.5)};
        E.Position = {-17349.5, -15538.9, Map.FloorHeightCm(-17349.5, -15538.9)};
        S.EnemySeenDirect.fill(false);
        S.EnemySpottedByAlly.fill(false);
        S.DelayedEnemyPos[1] = E.Position;
        S.LastEnemySeenTime[1] = 6.; // 4 s old remembered track (fresh for threats, damage selector, and poptart assist)
        S.IntentVictim = 1;

        FCanyonArenaSim DeadSim = AliveSim;
        auto& DeadE = DeadSim.GetMechsMutable()[1];
        for (int Hit = 0; Hit < 40 && DeadE.Alive(); ++Hit)
            DeadE.Damage.ApplyWeaponImpact(ERegion::Hull, 500.f, MechChassis::EArmorFacing::Front, 0.f);
        Check(!DeadE.Alive(), "hidden-death fixture actually destroyed the unseen enemy");

        const auto ThreatsAlive = AliveSim.KnownThreats(AliveSim.GetMechs()[0]);
        const auto ThreatsDead = DeadSim.KnownThreats(DeadSim.GetMechs()[0]);
        const bool bThreatsSame = ThreatsAlive.Count == 1 && ThreatsDead.Count == 1 &&
                                  Length(ThreatsAlive.Eye[0] - ThreatsDead.Eye[0]) < 1.e-6;

        const int DmgPickAlive = AliveSim.SelectDamageTargetV2(AliveSim.GetMechs()[0], -1, false);
        const int DmgPickDead = DeadSim.SelectDamageTargetV2(DeadSim.GetMechs()[0], -1, false);
        const bool bDmgSame = DmgPickAlive == 1 && DmgPickDead == 1;

        FCanyonPoptartAssist Assist;
        Assist.Enabled = {true, false};
        FTacticalAction FireAct{};
        FireAct.FireChoice = 1;
        const int PopAlive = Assist.PickFreshTarget(AliveSim, AliveSim.GetMechs()[0], FireAct);
        const int PopDead = Assist.PickFreshTarget(DeadSim, DeadSim.GetMechs()[0], FireAct);
        const bool bPopSame = PopAlive == 1 && PopDead == 1;

        // Search mode (!bTrack: LastEnemySeenTime > 15 s old, < SearchMemorySec): hidden death must still search the spot.
        AliveSim.SetLiveClock(30.);
        DeadSim.SetLiveClock(30.);
        FTacticalAction SearchActA{}, SearchActB{};
        FCanyonArenaSim::FTacticsV2Plan PlanA{}, PlanB{};
        AliveSim.PlanTacticsV2(AliveSim.GetMechsMutable()[0], SearchActA, -1, FCanyonArenaSim::PhysicsDt, PlanA);
        DeadSim.PlanTacticsV2(DeadSim.GetMechsMutable()[0], SearchActB, -1, FCanyonArenaSim::PhysicsDt, PlanB);
        const bool bSearchSame = PlanA.bGoal && PlanB.bGoal && Length(PlanA.Goal - PlanB.Goal) < 1.e-6;

        bHiddenDeathInvariance = bThreatsSame && bDmgSame && bPopSame && bSearchSame;
    }

    std::printf("observable boundaries: %d hidden-contact checks, %d visible-heading checks\n",
                HiddenChecks, VisibleHeadingChecks);
    Check(HiddenChecks >= 20, "observable-boundary drill found non-direct known contacts");
    Check(HiddenLaneLeaks == 0, "hidden or allied-spotted contacts never claim direct lanes or open components");
    Check(HiddenAimLeaks == 0, "DamageAimRegionV2 does not probe hidden geometry without personal sight");
    Check(HiddenPointDiffs == 0, "poptart KnownTargetPoint ignores live pose/offset on hidden contacts");
    Check(HiddenActionDiffs == 0, "teacher decisions ignore live pose/offset/arsenal on hidden contacts");
    Check(HiddenHeadingLeaks == 0, "TargetValue ignores enemy facing when not in personal direct sight");
    Check(VisibleHeadingChecks >= 10 && VisibleHeadingBad == 0,
          "TargetValue preserves visible heading cue anchored on DelayedEnemyPos");
    Check(bSurveyUnchanged, "poptart SurveyRidge preserves legal terrain projection on hidden tracks and ignores live enemy pose");
    Check(bClearMaskUnchanged, "poptart BuildClearToFire ignores unseen enemy bodies and preserves terrain gating");
    Check(bHiddenDeathInvariance, "hidden death of an unseen enemy does not exclude its last-known track in tactics or poptart assist");
}
} // namespace

int main()
{
    FCanyonMap Map;
    Check(Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin"), "the Canyon tactical map loads");
    Map.Geometry = FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    TestDoctrine();
    TestHygiene(Map);
    {
        FCanyonDoctrine Damage;
        Damage.bDamageTargets = Damage.bDamageAim = true;
        TestHygiene(Map, &Damage);
    }
    {
        FCanyonDoctrine Team;
        Team.bFitJobs = Team.bTeamTempo = Team.bTradeTiming = Team.bTeamRoutes = true;
        TestHygiene(Map, &Team);
    }
    TestDamageFirst(Map);
    TestCoverAndJink(Map);
    TestSwitchedOff(Map);
    TestObservableBoundaries(Map);
    std::printf("canyon_teacher_v2_tests: %d checks, %d failures\n", Checks, Failures);
    return Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
