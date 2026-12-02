// Canyon pilot doctrine: every switch and number the v2 scripted pilot (CanyonTeacherV2.h) and the v2 motor tactics
// (CanyonTacticsV2.inl) use, in one loadable place. The two shot-assist switches also apply to the original command layer.
//
// The numbers are meant to be fitted, not only hand-set: a text file of "key value" lines overrides any of them, and the three
// approach terms are the same logistic prior tools/mech-ai/competitive/fit_approach.py estimates from annotated competitive drops
// (its one-line "canyon-approach-v1 BIAS COMPANION ESTABLISHED" file loads here unchanged).
#pragma once

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "MechBotBrain.h"

namespace CanyonAI2017
{
inline constexpr int kDoctrineMaxMechs = 24; // == kMaxMechs (checked where the gym includes the tactics)

// Switches. The defaults are the measured v2 pilot: on = kept because it helped or was needed, off = available but not adopted. The
// notes give the 8v8 development result against the v1 teacher (teacher_arena, 400 games per variant, standard error about 0.02).
#define CANYON_DOCTRINE_SWITCHES(X) \
    X(bMotorJink, true)        /* engaged strafe alternates on the motor's own timer; the pilot only asks how hard. Same play as v1, \
                                  but nothing in the decision depends on the match clock, so it can be imitated */ \
    X(bCover, true)            /* hide behind terrain while holding fire to cool, re-peek from the last firing spot (+0.02) */ \
    X(bSearch, true)           /* with no fresh track, walk to the last known enemy positions before the objective (+0.03) */ \
    X(bLaneCheck, true)        /* hold a shot whose path from the muzzle passes a wingman, or one about to step into it; keep a \
                                  charged Gauss held rather than release it into a wingman (friendly fire -25 to -40%) */ \
    X(bVisibleShotFallback, true) /* when the requested target is hidden, look for a personally visible, usable shot */ \
    X(bTurnForShot, true)         /* use ground steering to keep a usable shot within torso traverse */ \
    X(bAimTurnCompensation, true) /* keep the aim goal on its world bearing while the legs turn */ \
    X(bFinisherAlways, true)   /* always ask for the most damaged known enemy (target option 2): visible, near and nearly dead \
                                  enemies first, the team's focus keeping its bonus inside that option (+0.065) */ \
    X(bFinisher, false)        /* the same only when the team has no focus target (+0.01) */ \
    X(bEscapeSprint, true)     /* v1's damaged-light escape sprint */ \
    X(bSmallTeams, true)       /* squad rules also below 8 a side (v1 uses them only in 8v8 and 12v12) */ \
    X(bFitJobs, false)         /* scripted role from usable guns, fitted mobility and available support */ \
    X(bBodyLane, false)        /* check a wingman's current and projected body along a converging gun line */ \
    X(bNativePrecisionGate, false) /* check the actual muzzle ray before straight PPC/Gauss cycles, as in Windows combat */ \
    X(bRidgeJump, false)       /* survey a precision mount before a covered jump and cut thrust for the shot */ \
    X(bFiringArc, false)       /* choose a travel bearing which keeps a visible target within torso traverse */ \
    X(bSettleTurn, false)      /* steady the hull briefly while lining up a clear, ready volley */ \
    X(bHoldTrack, false)       /* keep a viable direct-fire track when changing gunsights would cost the next shot */ \
    X(bArmedWithdrawal, false) /* a damaged light can return fire while falling back behind allied cover */ \
    X(bOpeningVolley, false)   /* use a cool, supported firing opportunity before the track closes */ \
    X(bTeamTempo, false)       /* pace approaches, seek a firing lane, press a public survivor advantage */ \
    X(bTeamRoutes, false)      /* consider upper approaches and yield on crowded ramps */ \
    X(bTradeTiming, false)     /* keep usable guns on a peek and exploit a recently observed volley */ \
    X(bThreatTargets, false)   /* choose among the four target options by a hand-made value (-0.035, friendly fire +45%) */ \
    X(bFocusFirst, true)       /* ... keeping the team's focus whenever this pilot can shoot it (only with bThreatTargets) */ \
    X(bTeamDoctrine, false)    /* loadout range bands, staged and covered pushes, ranged lanes: the competitive coach rules \
                                  (-0.04 in 150 s matches, -0.12 in 10 minute fights). Kept for refitting on match data */ \
    X(bPairCommit, false)      /* with bTeamDoctrine: two short-range pilots may cross together before anyone has a firing lane */ \
    X(bScoutDiscipline, false) /* an outnumbered, uncovered light keeps a standoff and holds its spot (neutral) */ \
    X(bLoadoutRoles, false)    /* poke-and-hide for burst loadouts derived from the fitted weapons (-0.05; v1: two fixed roles) */ \
    X(bPokeAll, false)         /* every build fires in poke mode (-0.03 twisting, -0.06 hiding) */ \
    X(bPreserve, false)        /* a pilot whose centre structure is going breaks contact into cover (neutral) */ \
    X(bCohesion, false)        /* a pilot well ahead of its nearest wingman on the way in slows for the team (neutral) */ \
    X(bDamageTargets, false)   /* target option 2 becomes "where my volley does the most": the volley this pilot can put on each \
                                  enemy in its sights after range falloff, worth more on wear it knows of (Elite gunnery: damage \
                                  dealt +6 to +9%, score +0.02 to +0.11, friendly damage up; docs/canyon-teacher-v2.md) */ \
    X(bDamageAim, false)       /* on a scanned target, aim at the most worn component a shot can reach; when that one is covered, \
                                  the next most worn that is open; the pilot's own aim choice when nothing is worn (neutral) */

#define CANYON_DOCTRINE_NUMBERS(X) \
    X(ArcReserveDeg, 12.)         /* room left inside the torso limit to follow a moving contact */ \
    X(PrecisionFeetMinFuel, 0.) /* keep the previous grounded approach on precision jump builds below this fuel fraction */ \
    X(SettleSeconds, 0.40)        /* maximum time to hold hull yaw for one firing opportunity */ \
    X(TrackSwitchMargin, 0.15)    /* extra expected damage to leave a usable track with clear muzzles */ \
    X(TrackTurnPenalty, 0.8)      /* discount for a ninety-degree traverse away from the current sight axis */ \
    X(OpeningHeatFraction, 0.52)  /* maximum heat to spend a high-output volley on a brief opening */ \
    X(JinkFlipSec, 6.98)          /* seconds per strafe direction (v1: pi / 0.45; 3.5 and 12 both measured about 0.06 worse) */ \
    X(JinkMinStrafe, 0.5)         /* |MoveStrafe| at or above this, while engaged, is a jink request */ \
    X(HoldHeat, 0.78)             /* heat fraction at which the pilot stops firing to cool (v1: 0.78) */ \
    X(CoolExitHeat, 0.0)          /* once hidden to cool, stay hidden down to this heat; 0 = leave as soon as the pilot asks (0.45 and 0.6 measured 0.055 worse) */ \
    X(PokeHideReady, 0.25)        /* poke mode hides while less than this share of the in-range direct fire can start */ \
    X(PeekReady, 0.5)             /* a hidden pilot re-peeks once this share of its direct fire can start */ \
    X(HideMaxForward, 0.3)        /* the motor only hides a pilot that is not pushing forward harder than this */ \
    X(MinHideSec, 2.0)            /* a poking pilot hides only when its guns need at least this long before PeekReady of them can start */ \
    X(PokeReachCm, 2400.)         /* farthest pocket worth walking to between volleys (cooling and preserving use CoverReachCm) */ \
    X(PreserveHull, 0.45)         /* centre structure fraction under which a pilot preserves itself */ \
    X(PreserveHullLight, 0.60)    /* the same for a light (v1's escape threshold) */ \
    X(CoverReachCm, 6000.)        /* farthest cover pocket considered */ \
    X(LaneRadiusCm, 300.)         /* a wingman's centre this close to the shot's path blocks it */ \
    X(LaneLeadSec, 0.6)           /* ... also where the wingman will be this many seconds from now */ \
    X(CoverSearchSec, 0.5)        /* seconds between pocket searches */ \
    X(ThreatMemorySec, 8.)        /* a track this fresh counts as a threat to hide from */ \
    X(ThreatRangeCm, 110000.)     /* threats farther than this are ignored for cover */ \
    X(PeekMemorySec, 25.)         /* how long a firing spot is worth walking back to */ \
    X(SearchMemorySec, 120.)      /* how long a last known position is worth searching */ \
    X(SearchClearCm, 12000.)      /* a last known position is cleared from this close with a clear view of it */ \
    X(SweepRadiusCm, 35000.)      /* objective sweep ring once the objective itself is found empty */ \
    X(PokeBurstShare, 0.6)        /* share of direct damage from slow-cycling guns that makes a loadout a poker */ \
    X(PokeCycleSec, 3.5)          /* a gun cycling at least this slowly counts as burst */ \
    X(PokeAlphaHeat, 0.30)        /* ... or one full volley costs at least this share of the heat capacity */ \
    X(PokeMinBandM, 300.)         /* pokers need at least this engagement band */ \
    X(BrawlBandM, 400.)           /* a loadout band at or under this must close to fight */ \
    X(RangedBandM, 420.)          /* a loadout band at or over this can hold a lane */ \
    X(CompanionCm, 17500.)        /* a wingman this close is "with me" */ \
    X(CohesionCm, 15000.)         /* farther than this from the support anchor counts as separated */ \
    X(CohesionLeadCm, 5000.)      /* ... and this much nearer the goal than the anchor counts as ahead of it */ \
    X(CohesionForward, 0.2)       /* forward command of a pilot waiting for its team */ \
    X(CommitCover, 1.)            /* wingmen that must really have a firing lane on the target before a short-range pilot commits */ \
    X(ScoutStandoffM, 450.)       /* standoff an outnumbered light keeps */ \
    X(FocusBonus, 1.35)           /* target value multiplier for the team's focus target */ \
    X(KillBonus, 1.2)             /* extra target value per unit of scanned missing centre health */ \
    X(FacingBonus, 1.2)           /* target value multiplier for a visible enemy pointing its torso at this pilot */ \
    X(WearBonus, 1.0)             /* bDamageTargets: extra value per unit of known wear on the enemy's most worn open component */ \
    X(ShedWear, 0.5)              /* ... the wear credited to an unscanned enemy with a visibly lost arm or side torso */ \
    X(FocusShare, 0.3)            /* ... extra value of the team's focus target, as a share of the volley */ \
    X(HoldShare, 0.1)             /* ... extra value of the contact this pilot already holds, as a share of the volley */ \
    X(LaneBlockedShare, 1.0)      /* ... value left of an enemy whose line of fire a wingman stands in or is about to cross (1 = \
                                     ignore; 0 measured no better for a trained actor) */ \
    X(LaneTargetRadiusCm, 500.)   /* ... how close to that line a wingman's centre counts */ \
    X(MinAimWear, 0.1)            /* bDamageAim: a component must be at least this worn to be aimed at for its wear */ \
    X(ArmAimWeight, 1.0)          /* bDamageAim: how much an arm's wear counts against a torso's or leg's (0 = never aim at arms) */ \
    X(ApproachBias, 0.10957927050055592)        /* canyon-approach-v1 logistic prior, fitted on 228 vs EON */ \
    X(ApproachCompanion, 0.9953040797721407) \
    X(ApproachEstablished, -0.894598862225196)

struct FCanyonDoctrine
{
#define X(Name, Default) bool Name = Default;
    CANYON_DOCTRINE_SWITCHES(X)
#undef X
#define X(Name, Default) double Name = Default;
    CANYON_DOCTRINE_NUMBERS(X)
#undef X

    // Chance that a competitive pilot closes, given whether a companion is in position and whether it already has a firing lane.
    double ApproachProbability(bool bCompanion, bool bLane) const
    {
        return 1. / (1. + std::exp(-(ApproachBias + ApproachCompanion * (bCompanion ? 1. : -1.) + ApproachEstablished * (bLane ? 1. : -1.))));
    }

    // "Name" for a number, "bName" for a switch (value 0 or 1). Unknown keys are refused.
    bool Set(const std::string& Key, double Value)
    {
        if (!std::isfinite(Value)) return false;
#define X(Name, Default) if (Key == #Name) { Name = Value != 0.; return true; }
        CANYON_DOCTRINE_SWITCHES(X)
#undef X
#define X(Name, Default) if (Key == #Name) { Name = Value; return true; }
        CANYON_DOCTRINE_NUMBERS(X)
#undef X
        return false;
    }

    // "key=value,key=value" (the arena's command-line form). A bare "+bName" / "-bName" sets a switch.
    bool Apply(const std::string& Spec, std::string* Error = nullptr)
    {
        std::stringstream In(Spec);
        std::string Item;
        while (std::getline(In, Item, ','))
        {
            if (Item.empty()) continue;
            bool bOk = false;
            if (Item[0] == '+' || Item[0] == '-') bOk = Set(Item.substr(1), Item[0] == '+' ? 1. : 0.);
            else
            {
                const auto Eq = Item.find('=');
                char* End = nullptr;
                const double Value = Eq == std::string::npos ? 0. : std::strtod(Item.c_str() + Eq + 1, &End);
                bOk = Eq != std::string::npos && End && *End == 0 && End != Item.c_str() + Eq + 1 && Set(Item.substr(0, Eq), Value);
            }
            if (!bOk)
            {
                if (Error) *Error = "unknown or malformed doctrine setting: " + Item;
                return false;
            }
        }
        return true;
    }

    // A doctrine file: "key value" per line, '#' comments, or the single line a competitive approach fit writes.
    bool Load(const char* Path, std::string* Error = nullptr)
    {
        std::ifstream File(Path);
        if (!File)
        {
            if (Error) *Error = std::string("cannot open doctrine file ") + Path;
            return false;
        }
        FCanyonDoctrine Staged = *this;
        std::string Line;
        int Number = 0;
        while (std::getline(File, Line))
        {
            ++Number;
            const auto Hash = Line.find('#');
            if (Hash != std::string::npos) Line.erase(Hash);
            std::stringstream In(Line);
            std::string Key;
            if (!(In >> Key)) continue;
            bool bOk = false;
            if (Key == "canyon-approach-v1")
            {
                double B = 0., C = 0., E = 0.;
                bOk = static_cast<bool>(In >> B >> C >> E) && Staged.Set("ApproachBias", B) && Staged.Set("ApproachCompanion", C) &&
                      Staged.Set("ApproachEstablished", E);
            }
            else
            {
                double Value = 0.;
                bOk = static_cast<bool>(In >> Value) && Staged.Set(Key, Value);
            }
            std::string Extra;
            if (!bOk || (In >> Extra))
            {
                if (Error) *Error = std::string(Path) + " line " + std::to_string(Number) + ": not a doctrine setting";
                return false;
            }
        }
        *this = Staged;
        return true;
    }

    std::string Describe() const
    {
        std::string Out;
        char Buffer[96];
#define X(Name, Default) std::snprintf(Buffer, sizeof(Buffer), "%s %d\n", #Name, Name ? 1 : 0); Out += Buffer;
        CANYON_DOCTRINE_SWITCHES(X)
#undef X
#define X(Name, Default) std::snprintf(Buffer, sizeof(Buffer), "%s %.9g\n", #Name, Name); Out += Buffer;
        CANYON_DOCTRINE_NUMBERS(X)
#undef X
        return Out;
    }
};

// What the v2 motor tactics remember for one pilot between ticks. All of it is the pilot's own experience: where it last had a shot,
// the pocket it is hiding in, which remembered enemy positions it has already looked at.
struct FCanyonTacticalMemory
{
    enum class EMode : uint8_t { Fight, Ducking, Covered, Repeek, Search };
    EMode Mode = EMode::Fight;
    MechBot::FVec PeekPoint{};      // where this pilot last stood with a direct line and a weapon in range
    double SettleUntil = 0., NextSettle = 0.;
    int SettleTarget = -1;
    double PeekTime = -100.;
    int PeekTarget = -1;
    MechBot::FVec CoverPoint{};
    bool bCover = false;
    double NextCoverSearch = 0.;
    bool bCooling = false;          // latched by a hold-fire request while CoolExitHeat is set
    std::array<double, kDoctrineMaxMechs> ClearedAt{}; // when this pilot last found that enemy's remembered position empty
    int SweepLeg = 0;
    double SweepLegAt = 0.;

    // Telemetry (seconds), for measuring what the tactics actually did.
    double DuckSeconds = 0., CoveredSeconds = 0., RepeekSeconds = 0., SearchSeconds = 0.;
    int Ducks = 0, Repeeks = 0;
    double LaneHoldSeconds = 0.; // time a shot was withheld for a wingman near its path

    FCanyonTacticalMemory() { ClearedAt.fill(-1.e9); }
};
} // namespace CanyonAI2017
