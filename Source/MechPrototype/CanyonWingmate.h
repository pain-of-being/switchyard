#pragma once

// Canyon wingmate controller and its decision trace (native, fictional Canyon game).
//
// What it is. A layer over whichever decision pilot flies a bot seat (network, hybrid, v1, v2). At 2 Hz it reads what that pilot
// legally knows (own instruments and paperdoll, own sight and sensor returns, allied R spots and callouts, its wingmate's position,
// radio health and published selection, the public match clock and survivor counts) and checks five sustained maneuvers. On a
// controlled seat it owns one at a time until it completes or aborts:
//
//   late_hold   late numbers lead and no contact for either pilot: the anchor (a human wingmate, else the more damaged bot) brakes
//               where it stands, the other returns to a verified slot 30 m from it and brakes there; any new contact, damage,
//               scoreboard or clock change, or the wingmate going down ends it (public scoreboard, own tracks and radio only)
//   withdraw    fighting withdrawal to the wingmate (only from a known threat): own hull <= 40% (55% when leading late), or two known threats and no ally within 600 m
//   cool_cover  break sight to cool: hot (or cycling and warm), exposed to a known threat, a verified cover pocket within 60 m
//   trade       the ordinary exchange: commit to the pilot's own target and a stand point (here, or a 8-25 m step) from which a loaded,
//               nearly ready mount of this fit has a clear live muzzle lane that does not cross the wingmate; hold it, fire, and
//               release on the volley, a lost lane, a thermal veto, a target switch or loss, or the wingmate failing
//   crossfire   support the wingmate's published target: the nearest reachable point 12-40 m away that opens a view with a lane clear
//               of the wingmate and does not narrow the angle off its line; exposed points only with a held, reporting anchor
//   regroup     close on the wingmate when more than 220 m apart and not already trading
//
// Ownership. A running maneuver owns the seat's decision: it shapes fire discipline, target choice and twist at every 6 Hz decision.
// An in-place trade brakes at the verified firing spot while the command layer continues turning for the shot.
// A step trade travels to its verified point. Aim and trigger always stay with the
// command layer. Priority is the order above; a higher option may preempt after 1 s. Two wingmates never both close on each other,
// and a seat never starts a crossfire, nor an exposed trade step, while its wingmate is relocating. An in-place trade only brakes
// where no other known enemy sees it, or a held anchor reports covering lanes; otherwise the ordinary motor keeps the walker moving.
// Nothing reads an enemy's true position, heat or armour.
//
// Engine-free. The live adapter (RangeCanyonPilot.cpp) feeds the gym mirror it already keeps plus live terrain and muzzle callbacks;
// a gym harness can use the baked map instead (FGeometry left empty).
//
// ---------------------------------------------------------------------------------------------------------------------------------
// Trace schema "canyon-wingmate-trace", version 1. Each record is ONE log line:  LogTemp: Display: CanyonWingmate {compact JSON}
// Every record carries "k" (kind), "v":1 and "t": the public battle clock when the adapter supplies FMatchPublic::Elapsed, else the
// controller's solver clock (gym harnesses). Episode "dur", outcome "t" (the decision's time) and the 4/12 s outcome horizons use the
// same trace clock; tactics, contact ages, volley_t and opp_t use the solver clock. Seats are the
// battle's seat indices. Booleans are 0/1. -1 means unknown or not evaluated. Distances in metres. "ctx" holds only what that pilot
// legally knows; "out", "h4", "h12" and tick "act" are referee measurements.
//
//   header   schema, prefix, seed, team_size, match_s, mode ("control"|"record"), control_teams [0/1,0/1], source ("cli"|"options"),
//            pilots [..], tactics [1|2,..], comms [0..2,..], options ["regroup","crossfire","cool_cover","withdraw","trade","late_hold"],
//            horizons [4,12], eval_hz, tick_hz, late_s, seats [{seat,team,ctl ("wingmate"|"baseline"|"human"),fit,tons,jets,ally}]
//   decision id, seat, team, ctl, owner ("baseline"|"wingmate": a controlled seat with a running option or a base intent),
//            base_intent (the cockpit decision provider's intent on a controlled seat, "" otherwise), active (option|"none"),
//            ep (episode id|-1), best (highest-priority
//            eligible option|"none", same rules for every controller), start (option started now|"none"), motor (who drove the
//            walker on the last frame: "maneuver"|"ordinary" (an episode is open but the ordinary motor drives)|"baseline"),
//            elig {regroup,crossfire,cool_cover,withdraw,trade,late_hold: "ok"|reason}, act {fwd,str,twist,fire,tgt,aim,jet},
//            ctx {hull,hp,heat,ready,ready_in,loaded,fuel,spd,eff_m,tgt,nav,sees,spots,tgt_seen,tgt_m,tgt_age,lane,threats,nearby,
//                 exposed,cover_m,ally,ally_h,ally_alive,ally_m,ally_hull,ally_drop3,ally_tgt,ally_tgt_known,
//                 clock_left,own_alive,enemy_alive,stance ("early"|"lead"|"even"|"trail"),
//                 ally_lane (wingmate's reported lane on nav), quiet_s (s since the freshest own track; -1 none),
//                 ally_lanes {"<enemy seat>": 1|0|-1}}
//            xf {sep0, sep1, goal_m, ally_lane, rej {blocked|crowd|out_of_reach|past_ally|no_gain|no_view|anchor_moving|
//                exposed_unsupported|support_unknown: count}} when the crossfire search ran.
//            Written on a change of best/elig/active, on a start or end, and at least every 2 s per living bot seat.
//   lane     a bot seat's voice report changed (Callouts radio only; humans never report): seat, team, target, lane (1 ready
//            muzzle lane within 0.6 s, 0 none), lanes (usable mounts), ready_in, known (it tracks that enemy at all).
//            A reader of a wingmate's lane sees 1/0 from a report under 1 s old, 0 when the wingmate is destroyed, and -1
//            (no legal report) for a human wingmate, no Callouts radio, its own reactor off, or a stale or missing report.
//   maneuver phase "start": ep, dec, seat, team, name, goal [x,y,z] (cm, world), goal_m, route_n, target, ally, ally_h, why,
//                           preempts, in_place, lanes, choice (target choice held), stance, shooting (the command layer's target
//                           now), support ("none_needed"|"shares_target"|"covers_exposer"|""), ally_lane (on target), exposers
//                           [enemy seats that would also see the stand point], step_yaw, step_m
//                           brake (in-place trade allowed to stand still), ally_moving (wingmate relocating), and for crossfire
//                           sep0/sep1 (degrees off the wingmate's line now / at the point) and rej {reason: candidates rejected}
//                           and for late_hold role ("anchor"|"returner"), anchor (seat), clock_left, own_alive, enemy_alive,
//                           quiet_s, ally_hull
//            phase "replan" (cool_cover only): ep, seat, team, name, reason ("cover_open"), replans, goal, goal_m
//            phase "end":   ep, seat, team, name, result ("complete"|"abort"), reason, dur,
//                           out {hp_lost,ally_hp_lost,enemy_hp_lost,dealt,heat0,heat1,ally_m0,ally_m1,goal_m1,reached,sight,volley,
//                                died,ally_died, motor_s (s the maneuver drove), released_s (s the ordinary motor drove inside the
//                                episode), volley_t, opp_t (s from start; -1 none), window (s allowed for the offered shot), turn_s,
//                                charge_s, switches, shooting, support, ally_lane (at the end), no_support, open_evals, replans,
//                                anchor_quiet, anchor_moving, brake_off (checks with the in-place brake withheld), role, anchor}
//   tick     1 Hz for every living bot seat, baseline or wingmate, in or between maneuvers: ep (-1 between), seat, ctl, name
//            (option|"none"), base_intent, motor (the last layer that wrote locomotion: "baseline" command layer, "ordinary" command layer under a
//            running in-place trade, "assist" jet assist, "recovery" stall detour, "maneuver", "yield"), over [layers that touched
//            locomotion this frame, in order], assist ("ridge"|"peek"|"poptart"|"search"|""), goal_m, ally_m, heat, tgt_seen,
//            tgt (the command layer's shot target), commit (the episode's target, -1 between), released (episode open, maneuver not
//            driving),
//            base {drive,steer,jets} (the command layer's own output), cmd {drive,steer,jets,twisting,yaw,pitch,trig,taps} (what the
//            walker received), act {thr,spd,moved_m,yaw,jets,grounded} (the walker afterwards; moved_m since the previous tick),
//            rej ("none"|"startup"|"shutdown"|"stalled": why the walker did not do what it was told, when known)
//   outcome  one per decision record, after 12 s (or at the end, trunc 1): dec, seat, t (the decision's time), trunc,
//            h4 / h12 {hp_lost,ally_hp_lost,enemy_hp_lost,dealt,died,ally_died,enemy_down} or null
//   end      reason ("finish"|"shutdown"), winner (-2 unknown, -1 draw, 0, 1), alive [a,b], decisions, episodes, dealt_hook, trunc
//
// End reasons. complete: reached, joined, sight, cooled, threat_gone, target_down, volley. abort: stuck, timeout, hot, hull, offline,
// dead, thermal, lost_lane, no_shot (the offered shot's window passed), support_lost (an exposed step's wingmate lane went away),
// anchor_quiet (an exposed crossfire's anchor stopped reporting a covering lane), anchor_moving (the anchor started relocating),
// cover_open (the claimed pocket stayed in a known threat's sight after one replan), target_switch, target_lost, target_changed,
// ally_down, ally_failure, ally_needs_help, preempt:<option>, match_end. Trade "elig" adds no_support (the wingmate reported no lane
// that would cover an exposed step), support_unknown (no legal report of one) and anchor_moving (the wingmate is relocating);
// crossfire "elig" adds ally_moving (one mover at a time) and no_angle (every candidate rejected; see xf.rej); withdraw "elig" adds
// no_threat; late_hold "elig": early, not_leading, no_score, no_radio, contact, partner_contact, too_far, no_route, no_ally.
// late_hold ends complete on contact / partner_contact, abort on damaged, partner_damaged, score_change, lead_lost, clock_change,
// no_score, partner_down, stuck or timeout (returner travel). "dealt" counts damage reported through FController::NoteEnemyDamage;
// when end.dealt_hook is 0 nobody reported any.
// ---------------------------------------------------------------------------------------------------------------------------------

#include "CanyonPoptartAssist.h"
#include "CanyonTacticalGym.h"
#include "CanyonVictorRidgeChoice.h"
#include "CanyonWingmateVolley.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace CanyonWingmate
{
namespace CA = CanyonAI2017;
using CA::FVec;
using MechChassis::ERegion;

inline constexpr int kSchemaVersion = 1;
inline constexpr const char* kSchemaName = "canyon-wingmate-trace";
inline constexpr const char* kLogPrefix = "CanyonWingmate";

// RidgeHold is started only by the Victor ridge-choice selector (FController::bVictorRidgeChoice), never by its own eligibility.
enum class EOption : uint8_t { None, Regroup, Crossfire, CoolCover, Withdraw, Trade, LateHold, RidgeVolley, RidgeHold };
inline constexpr int kOptionCount = 8;
// Header and "elig" order.
inline constexpr std::array<EOption, kOptionCount> kOptions{EOption::Regroup, EOption::Crossfire, EOption::CoolCover, EOption::Withdraw,
                                                            EOption::Trade, EOption::LateHold, EOption::RidgeVolley, EOption::RidgeHold};
// Selection order, highest priority first. late_hold is only eligible with no contact at all, so it never displaces a fight.
inline constexpr std::array<EOption, kOptionCount> kPriority{EOption::LateHold, EOption::Withdraw, EOption::RidgeVolley, EOption::RidgeHold,
                                                             EOption::CoolCover, EOption::Trade, EOption::Crossfire, EOption::Regroup};

inline const char* OptionName(EOption Option)
{
    switch (Option)
    {
    case EOption::RidgeVolley: return "ridge_volley";
    case EOption::RidgeHold: return "ridge_hold";
    case EOption::Regroup: return "regroup";
    case EOption::Crossfire: return "crossfire";
    case EOption::CoolCover: return "cool_cover";
    case EOption::Withdraw: return "withdraw";
    case EOption::Trade: return "trade";
    case EOption::LateHold: return "late_hold";
    default: return "none";
    }
}
inline int Rank(EOption Option)
{
    switch (Option)
    {
    case EOption::RidgeVolley: return 5;
    case EOption::RidgeHold: return 5; // a ridge volley never displaces a chosen hold; withdraw and late hold still do
    case EOption::Withdraw: return 6;
    case EOption::CoolCover: return 4;
    case EOption::Trade: return 3;
    case EOption::LateHold: return 7;
    case EOption::Crossfire: return 2;
    case EOption::Regroup: return 1;
    default: return 0;
    }
}
inline int SlotOf(EOption Option) { return static_cast<int>(Option) - 1; } // index into kOptions-ordered arrays

enum class ECtl : uint8_t { Human, Baseline, Wingmate };
inline const char* CtlName(ECtl Ctl) { return Ctl == ECtl::Human ? "human" : Ctl == ECtl::Wingmate ? "wingmate" : "baseline"; }

enum class EStance : uint8_t { Early, Lead, Even, Trail };
inline const char* StanceName(EStance Stance)
{
    return Stance == EStance::Lead ? "lead" : Stance == EStance::Even ? "even" : Stance == EStance::Trail ? "trail" : "early";
}

// Why a crossfire candidate point was rejected (counted per evaluation, traced as "xf" on decisions and "rej" on starts).
enum class EXfReject : uint8_t { Blocked, Crowd, OutOfReach, PastAlly, NoGain, NoView, AnchorMoving, Unsupported, SupportUnknown, Count };
inline const char* XfRejectName(EXfReject Reason)
{
    switch (Reason)
    {
    case EXfReject::Blocked: return "blocked";
    case EXfReject::Crowd: return "crowd";
    case EXfReject::OutOfReach: return "out_of_reach";
    case EXfReject::PastAlly: return "past_ally";
    case EXfReject::NoGain: return "no_gain";
    case EXfReject::NoView: return "no_view";
    case EXfReject::AnchorMoving: return "anchor_moving";
    case EXfReject::Unsupported: return "exposed_unsupported";
    case EXfReject::SupportUnknown: return "support_unknown";
    default: return "?";
    }
}
inline constexpr int kXfRejectCount = static_cast<int>(EXfReject::Count);

// Every threshold in one place. Times in seconds, distances in cm, fractions 0..1.
struct FTuning
{
    static constexpr double EvalPeriod = 0.5;
    static constexpr double RecordHeartbeat = 2.0;
    static constexpr double TickPeriod = 1.0;
    static constexpr double MinHold = 1.0; // before a higher-priority option may preempt
    static constexpr double StuckSeconds = 3.0, StuckMoveCm = 300.;
    static constexpr double ArriveCm = 600.;
    // Verified points must be reached, not approached: a trade's lane and a pocket's cover hold at the point checked, and steps are
    // only 8-25 m (pockets 15-60 m), so the 6 m slot tolerance would stop short of the lane or still in sight.
    static constexpr double TradeArriveCm = 150., PocketArriveCm = 200.;
    static constexpr double KnownTrackSec = 8.0;
    // Radio off: a wingmate seen in the cockpit view is remembered where it stood for this long, then its position is unknown.
    static constexpr double AllyFixSec = 6.0;
    static constexpr double ScoutLeadCm = 11000., BuddyLeadCm = 8000.;
    static constexpr double LateSeconds = 30.; // public clock at or below this: survivors decide, so the stance applies
    // Late numbers-lead hold: with this little public clock left, more living mechs than the enemy on the public scoreboard, and no
    // contact for either pilot, the pair stops roaming. The anchor (a human wingmate, else the more damaged bot) brakes where it
    // stands; the other returns to a verified slot near it and brakes there.
    static constexpr double LateHoldSec = 60.;
    static constexpr double LateQuietSec = 10.;         // no own track (sight, spot, callout) fresher than this
    static constexpr double LateSlotCm = 3000.;         // the returner's slot: this far from the anchor, on the returner's side
    static constexpr double LateAtSlotCm = 4500.;       // a returner this close already holds where it is
    static constexpr double LateMaxRegroupCm = 25000.;  // a partner farther than this is not rejoined (too_far)
    static constexpr double LateReturnTimeout = 20.;
    static constexpr double LateAnchorHullGap = 0.05;   // known hull difference that decides which bot anchors (else lower seat)
    static constexpr double StalledDrive = 0.3, StalledSpeedCm = 50.; // a driven walker making good less than this per second

    static constexpr double RegroupStartCm = 22000., RegroupJoinCm = 11000., RegroupSlotCm = 7000., RegroupTimeout = 14.;
    static constexpr double RegroupMinHull = 0.25;

    static constexpr double CrossMinHull = 0.45, CrossMaxHeat = 0.70, CrossMinReady = 0.34, CrossTimeout = 10.;
    static constexpr double CrossAbortHeat = 0.85, CrossAbortHull = 0.35, CrossSightHold = 1.0;
    // Near crossfire: the smallest reachable move (rings of 12-40 m from this pilot, sideways first) that opens a view of the
    // wingmate's target with a lane clear of the wingmate and does not narrow the angle off the wingmate's line.
    static constexpr double CrossLaneClearCm = 1500.;   // a lane passing the wingmate closer than this is "stacked"
    static constexpr double CrossAllyMinCm = 1500.;     // never stand closer than this to the wingmate
    static constexpr double CrossGainSlackDeg = 0.5;    // a candidate may not reduce the angle off the wingmate's line by more
    static constexpr double CrossTargetLostSec = 2.0;

    // Anchors: exposed movement (an exposed trade step or crossfire) needs the wingmate held - not relocating (its own maneuver, on
    // the Callouts radio) and not moving faster than a jinking walker (public) - with a fresh reported lane. Two checks without it
    // end the move (anchor_moving / anchor_quiet; support_lost for trade steps) and the option may be reconsidered 1.5 s later.
    static constexpr double AnchorHeldSpeedCm = 900.;
    static constexpr int AnchorEvals = 2;
    static constexpr double AnchorRetrySec = 1.5;

    static constexpr double CoolStartHeat = 0.72, CoolLeadHeat = 0.60, CoolTrailHeat = 0.88;
    static constexpr double CoolCyclingHeat = 0.55, CoolCyclingReady = 0.25;
    static constexpr double CoolDoneHeat = 0.40, CoolHoldHeat = 0.55, CoolHoldSec = 2.5, CoolTimeout = 8.;
    static constexpr double CoolHelpDrop = 0.12, CoolHelpRangeCm = 35000., CoolHelpHeat = 0.60;

    static constexpr double WithdrawHull = 0.40, WithdrawLeadHull = 0.55, WithdrawStartCm = 12000., WithdrawJoinCm = 9000.;
    static constexpr double WithdrawBehindCm = 5000., WithdrawTimeout = 15., WithdrawReverseCm = 15000.;

    static constexpr double TradeTrackSec = 4.0;      // a contact this fresh may be committed to without a current sight
    static constexpr double TradeReadyIn = 0.6, TradeTrailReadyIn = 1.0; // gun readiness needed to commit (s until ready)
    static constexpr double TradeHeatCap = 0.80, TradeTrailHeatCap = 0.94; // the command layer's own fire caps
    static constexpr double TradeLeadHull = 0.50;     // leading late: keep the survivor rather than trade below this
    static constexpr double TradeAllyDrop = 0.12, TradeAllyRangeCm = 35000.;
    static constexpr double TradeAllyLaneCm = 800.;   // a muzzle lane passing this close to the wingmate is not usable
    static constexpr double TradeSwitchSec = 1.0, TradeTimeout = 6.0;
    static constexpr int TradeLostLaneEvals = 2;      // consecutive 2 Hz checks with no usable lane
    static constexpr double TradeOpportunityReady = 0.05; // a gun this close to ready with a lane: the shot is on offer now
    static constexpr double TradeShotSlack = 0.6;     // beyond reaction + turn + charge before an offered shot counts as passed

    // On the voice channel a bot names at most one direct lane for its wingmate per second.
    static constexpr double LaneReadyLead = 0.6;      // "ready": a loaded mount this close to its next shot
    static constexpr double LaneStaleSec = 1.0;       // an older report is no report
    static constexpr int SupportLostEvals = 2;        // consecutive 2 Hz checks without the support an exposed step relied on

    static constexpr int CoverOpenEvals = 2;          // consecutive 2 Hz checks with the claimed pocket in a known threat's sight
    static constexpr int CoverReplans = 1;            // fresh pockets tried before cool_cover gives up with cover_open

    static constexpr double GoalFollowCm = 2500.; // replan a moving goal (the wingmate's slot) once it drifts this far
    static constexpr double ReplanSec = 4.0;
    static constexpr double Horizon4 = 4.0, Horizon12 = 12.0;

    // Same option again after it completed / aborted.
    // Victor ridge choice: a chosen hold brakes behind cover for VictorHoldSec, then the pilot decides again at the same covered start.
    // VictorHoldBudgetSec of holding at one anchor (within VictorAnchorCm, same target) hands the seat back to general navigation and
    // rests its ridge volley for VictorHoldLockoutSec. The trade search mirrors training (4-34 m in 2 m steps).
    static constexpr double VictorHoldSec = 2.5, VictorHoldBudgetSec = 10.0, VictorHoldLockoutSec = 8.0, VictorAnchorCm = 800.;
    static constexpr double VictorRiseCeilingCm = 1550., VictorRiseStepCm = 25., VictorMinStepCm = 400., VictorMaxStepCm = 3400.;

    static double Cooldown(EOption Option, bool bComplete)
    {
        if (Option == EOption::RidgeHold) return 0.;
        if (Option == EOption::RidgeVolley) return bComplete ? 0. : 2.;
        if (Option == EOption::Trade) return bComplete ? 0. : 1.5;
        return bComplete ? 3.0 : 6.0;
    }
    static bool IsAnchorReason(const std::string& Reason)
    {
        return Reason == "anchor_quiet" || Reason == "anchor_moving" || Reason == "support_lost";
    }
};

// --- Compact JSON line writer -----------------------------------------------------------------------------------------------------

class FJson
{
public:
    FJson(const char* Kind, double Time)
    {
        Out.reserve(1024);
        Open('{');
        Str("k", Kind);
        Int("v", kSchemaVersion);
        Num("t", Time, 3);
    }
    FJson& Obj(const char* Key) { Name(Key); Open('{'); return *this; }
    FJson& Arr(const char* Key) { Name(Key); Open('['); return *this; }
    FJson& ItemObj() { Item(); Open('{'); return *this; }
    FJson& Close()
    {
        if (Stack.empty()) return *this;
        Out += Stack.back() == '{' ? '}' : ']';
        Stack.pop_back();
        First.pop_back();
        return *this;
    }
    FJson& Int(const char* Key, long long Value) { Name(Key); AppendInt(Value); return *this; }
    FJson& Num(const char* Key, double Value, int Places = 2) { Name(Key); AppendNum(Value, Places); return *this; }
    FJson& Str(const char* Key, const char* Value) { Name(Key); AppendStr(Value); return *this; }
    FJson& Str(const char* Key, const std::string& Value) { return Str(Key, Value.c_str()); }
    FJson& Bool(const char* Key, bool Value) { return Int(Key, Value ? 1 : 0); }
    FJson& Null(const char* Key) { Name(Key); Out += "null"; return *this; }
    FJson& ItemInt(long long Value) { Item(); AppendInt(Value); return *this; }
    FJson& ItemNum(double Value, int Places = 2) { Item(); AppendNum(Value, Places); return *this; }
    FJson& ItemStr(const char* Value) { Item(); AppendStr(Value); return *this; }
    std::string Finish()
    {
        while (!Stack.empty()) Close();
        return std::move(Out);
    }

private:
    std::string Out;
    std::vector<char> Stack;
    std::vector<bool> First;

    void Open(char C) { Out += C; Stack.push_back(C); First.push_back(true); }
    void Item()
    {
        if (First.empty()) return;
        if (!First.back()) Out += ',';
        First.back() = false;
    }
    void Name(const char* Key) { Item(); AppendStr(Key); Out += ':'; }
    void AppendInt(long long Value)
    {
        char Buffer[32];
        std::snprintf(Buffer, sizeof(Buffer), "%lld", Value);
        Out += Buffer;
    }
    void AppendNum(double Value, int Places)
    {
        if (!std::isfinite(Value)) { Out += "null"; return; }
        char Buffer[48];
        std::snprintf(Buffer, sizeof(Buffer), "%.*f", std::clamp(Places, 0, 6), Value);
        std::string Text(Buffer);
        if (Text.find('.') != std::string::npos)
        {
            while (!Text.empty() && Text.back() == '0') Text.pop_back();
            if (!Text.empty() && Text.back() == '.') Text.pop_back();
        }
        if (Text == "-0") Text = "0";
        Out += Text;
    }
    void AppendStr(const char* Value)
    {
        Out += '"';
        for (const char* P = Value ? Value : ""; *P; ++P)
        {
            const unsigned char C = static_cast<unsigned char>(*P);
            if (C == '"' || C == '\\') { Out += '\\'; Out += static_cast<char>(C); }
            else if (C < 0x20)
            {
                char Escape[8];
                std::snprintf(Escape, sizeof(Escape), "\\u%04x", C);
                Out += Escape;
            }
            else Out += static_cast<char>(C);
        }
        Out += '"';
    }
};

// --- Small geometry helpers -------------------------------------------------------------------------------------------------------

inline FVec Flat(FVec V) { return {V.X, V.Y, 0.}; }
inline FVec Unit2D(FVec V, FVec Fallback = {1., 0., 0.})
{
    const double L = CA::Length2D(V);
    return L > 1.e-6 ? FVec{V.X / L, V.Y / L, 0.} : Fallback;
}
inline FVec Rotate2D(FVec V, double Degrees)
{
    const double C = std::cos(CA::Rad(Degrees)), S = std::sin(CA::Rad(Degrees));
    return {V.X * C - V.Y * S, V.X * S + V.Y * C, 0.};
}
inline double SegmentDistance2D(FVec P, FVec A, FVec B)
{
    const FVec AB = Flat(B - A), AP = Flat(P - A);
    const double L2 = CA::Dot(AB, AB);
    const double T = L2 > 1.e-6 ? std::clamp(CA::Dot(AP, AB) / L2, 0., 1.) : 0.;
    return CA::Length2D(AP - AB * T);
}
inline double RouteLength(FVec From, const std::vector<FVec>& Route)
{
    double Sum = 0.;
    for (const FVec& P : Route) { Sum += CA::Length2D(P - From); From = P; }
    return Sum;
}

// Armour plus structure left on every section (a referee measurement; pilots only read their own paperdoll).
inline double TotalHp(const CA::FCanyonMech& M)
{
    double Sum = 0.;
    for (const auto& Region : M.Damage.GetAllHealth()) Sum += static_cast<double>(Region.Armor) + static_cast<double>(Region.Structure);
    return Sum;
}

// --- Inputs from the live adapter -------------------------------------------------------------------------------------------------

// Live queries. Clear: static world line of sight with every walker ignored. Floor: a walkable floor point near Near (false when none).
// Muzzle: the world position of a seat's mount right now (false when it has none). Any left empty falls back to the baked map / eye.
struct FRidgeSite
{
    FVec Floor{};
    double Rise = 0.;
};
struct FGeometry
{
    std::function<bool(int Seat, int Target, FRidgeSite&)> FindRidge;
    std::function<bool(FVec From, FVec To)> Clear;
    std::function<bool(FVec Near, FVec& Floor)> Floor;
    std::function<bool(int Seat, int Mount, FVec& World)> Muzzle;
};

struct FSeatLive
{
    bool bBot = true;            // false: the human seat (observed, never driven, never recorded as a decision maker)
    bool bStartupLocked = false; // cold start: the walker cannot move yet
    bool bHasEye = false;
    FVec Eye{};                  // the walker's real sight origin
    bool bCanUseSensors = true;  // the live walker can send and receive cockpit reports
};

// The public match picture every pilot sees on its HUD: time left and living mechs per team (-1 when unknown).
struct FMatchPublic
{
    double SecondsLeft = -1.;
    std::array<int, 2> Alive{-1, -1};
    // The public battle clock (seconds since the match started) when the adapter supplies it. Every trace record is timestamped from
    // it; the controller's own solver clock (the Clock argument) still drives every tactical decision and contact age.
    double Elapsed = -1.;
};

// One bot seat's locomotion this frame, as the adapter applied it, and the walker's state afterwards.
struct FMotorFrame
{
    MechBot::FCommand Base;     // the command layer's own output (TranslateTacticalAction)
    MechBot::FCommand Final;    // what ApplyBotCommand received
    const CA::FCanyonFireTrace* Fire = nullptr; // selected target and gunnery gates from this command sample
    bool bAssist = false;       // a jet assist changed jets or steering
    const char* AssistKind = ""; // "ridge" | "peek" | "poptart" | "search"
    bool bRecovery = false;     // stall recovery drove a detour
    bool bYield = false;        // mutual yield steered
    bool bManeuver = false;     // FController::Steer drove
    float Throttle = 0.f;       // the walker's own throttle after the command
    double SpeedCmPerSec = 0.;
    double LegYaw = 0.;
    FVec Position{};
    bool bGrounded = true, bJetsActive = false, bStartupLocked = false, bReactorOnline = true;
};

struct FHeaderInfo
{
    int Seed = 0;
    int TeamSize = 2;
    double MatchSeconds = 150.;
    std::array<std::string, 2> Pilots{"network", "network"};
    std::array<int, 2> Tactics{1, 1};
    std::string Source = "cli";
};

// --- The controller -------------------------------------------------------------------------------------------------------------

class FController
{
public:
    using FSink = std::function<void(const std::string& Json)>;

    // The trained Victor ridge-choice selector (CanyonVictorRidgeChoice.h) for controlled seats flying a jump-capable Gauss + two PPC
    // fit. Off by default; set before or after Configure, read at every evaluation. A verified ridge volley that reaches its site
    // decides there - peek (the volley lifts), hold (ridge_hold) or trade - and never lifts before that decision. Each decision is
    // logged as a "victor_choice" record. Needs Geometry.FindRidge (no ridge episode, no decision).
    bool bVictorRidgeChoice = false;
    bool bAirborneFallback = true;

    // ControlTeams: teams whose bot seats the wingmate drives. bRecord: write the trace (every bot seat, both teams). Live: one entry per
    // seat (team = mirror team). Call once the mirror holds the walkers' state. Returns false when neither control nor recording is on.
    bool Configure(CA::FCanyonArenaSim& InSim, std::array<bool, 2> InControlTeams, bool bInRecord, FGeometry InGeometry, FSink InSink,
                   const FHeaderInfo& Info, const std::vector<FSeatLive>& Live)
    {
        Sim = &InSim;
        ControlTeams = InControlTeams;
        bRecord = bInRecord || ControlTeams[0] || ControlTeams[1];
        Geometry = std::move(InGeometry);
        Sink = std::move(InSink);
        const auto& Mechs = Sim->GetMechs();
        const int N = static_cast<int>(Mechs.size());
        Seats.assign(static_cast<std::size_t>(N), FSeatState{});
        std::array<int, 2> Unpaired{-1, -1};
        for (int I = 0; I < N; ++I)
        {
            FSeatState& S = Seats[static_cast<std::size_t>(I)];
            S.Live = I < static_cast<int>(Live.size()) ? Live[static_cast<std::size_t>(I)] : FSeatLive{};
            S.Team = Mechs[static_cast<std::size_t>(I)].Team;
            S.Ctl = !S.Live.bBot ? ECtl::Human : ControlTeams[static_cast<std::size_t>(S.Team & 1)] ? ECtl::Wingmate : ECtl::Baseline;
            // The drop roster is in lance and slot order. Pair adjacent seats within each team, including a player's seat.
            int& Partner = Unpaired[static_cast<std::size_t>(S.Team)];
            if (Partner < 0) Partner = I;
            else
            {
                S.Ally = Partner;
                Seats[static_cast<std::size_t>(Partner)].Ally = I;
                Partner = -1;
            }
            const double Phase = static_cast<double>(I) / N;
            S.NextEval = FTuning::EvalPeriod * (0.25 + 0.8 * Phase);
            S.NextTick = FTuning::TickPeriod * (0.1 + 0.8 * Phase);
            S.TickPos = Mechs[static_cast<std::size_t>(I)].Position;
            S.InitialHp = std::max(1., TotalHp(Mechs[static_cast<std::size_t>(I)]));
        }
        for (int I = 0; I < N; ++I)
            if (Seats[static_cast<std::size_t>(I)].Ctl != ECtl::Human) SampleWingmate(I, Sim->GetTime());
        Dealt.assign(static_cast<std::size_t>(N), 0.);
        PublicSeen = {-1, -1};
        DropAt = {-1.e9, -1.e9};
        bFinished = false;
        if (!bRecord) return false;
        WriteHeader(Info);
        return true;
    }

    bool IsRecording() const { return bRecord && !bFinished; }
    bool Controls(int Seat) const { return Valid(Seat) && Seats[static_cast<std::size_t>(Seat)].Ctl == ECtl::Wingmate; }
    EOption Active(int Seat) const { return Valid(Seat) ? Seats[static_cast<std::size_t>(Seat)].Ep.Option : EOption::None; }
    // A controlled seat with a running maneuver: the maneuver owns its decision (fire discipline, target choice, twist).
    bool OwnsDecision(int Seat) const { return Controls(Seat) && Active(Seat) != EOption::None; }

    // A matched trial starts after a prescribed ridge decision, with the pilot already at the pocket.
    void BeginAssignedRidge(int Seat, int KnownTarget, double EstimatedRiseCm)
    {
        auto& Ep = Seats.at(static_cast<std::size_t>(Seat)).Ep;
        Ep = {};
        Ep.Option = EOption::RidgeVolley;
        Ep.Goal = Mech(Seat).Position;
        Ep.Target = KnownTarget;
        Ep.Rise = EstimatedRiseCm;
        Ep.bReached = true;
        Ep.bChoiceMade = true;
        if (EstimatedRiseCm <= 0.) Ep.RidgeEnd = "no_reported_lane";
    }

    int AirborneRidgeTarget(int Seat) const
    {
        if (!Controls(Seat) || Mech(Seat).bGrounded) return -1;
        const auto& Ep = Seats[static_cast<std::size_t>(Seat)].Ep;
        return Ep.Option == EOption::RidgeVolley && Ep.RidgePhase == ERidgePhase::Lift && !Ep.RidgeEnd ? Ep.Target : -1;
    }

    const char* AssignedRidgeEndReason(int Seat) const
    {
        return Seats.at(static_cast<std::size_t>(Seat)).Ep.RidgeEnd;
    }

    void SetLive(int Seat, const FSeatLive& Live)
    {
        if (Valid(Seat)) Seats[static_cast<std::size_t>(Seat)].Live = Live;
    }
    void SetMatch(const FMatchPublic& Public) { Match = Public; }

    // The cockpit decision provider's current intent for a controlled seat (a stable string: a literal, or storage outliving the
    // controller; nullptr or "" clears). Traced as base_intent; a controlled seat with an intent and no running option is owned by
    // the wingmate (owner "wingmate", active "none"). Ignored for baseline and human seats.
    void SetBaseIntent(int Seat, const char* Name, bool bWantsToRetreat = false, int Contact = -1)
    {
        if (!Controls(Seat)) return;
        FSeatState& Pilot = Seats[static_cast<std::size_t>(Seat)];
        Pilot.BaseIntent = Name && *Name ? Name : nullptr;
        Pilot.bBaseRetreat = bWantsToRetreat;
        Pilot.BaseTarget = Contact;
        Pilot.BaseSource = "none";
        if (Valid(Contact))
        {
            const auto& M = Mech(Seat);
            Pilot.BaseSource = M.EnemySeenDirect[Contact] ? "personal_sight" :
                M.SensorContact[Contact] ? "personal_radar" : M.EnemySpottedByAlly[Contact] ? "allied_spot" :
                M.LastTrackFromCallout[Contact] ? "voice_report" : "last_known_position";
        }
    }

    void NoteEnemyDamage(int Seat, double Amount)
    {
        if (!Valid(Seat) || !(Amount > 0.) || !std::isfinite(Amount)) return;
        Dealt[static_cast<std::size_t>(Seat)] += Amount;
        ++DealtHookCalls;
    }

    // Decision time (6 Hz, after the decision pilot): the running maneuver's fields win over the pilot's.
    void Shape(int Seat, CA::FTacticalAction& Act) const
    {
        if (!OwnsDecision(Seat)) return;
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        const CA::FCanyonMech& M = Mech(Seat);
        const EStance Stance = StanceFor(S.Team);
        const bool bLateTrail = Stance == EStance::Trail, bLateLead = Stance == EStance::Lead;
        Act.JumpJet = -1.f; // the maneuver owns locomotion, jets included
        switch (S.Ep.Option)
        {
        case EOption::Regroup:
            if (Act.FireChoice == 4) Act.FireChoice = 1;
            break;
        case EOption::Crossfire:
        {
            // The team's majority target can differ from our partner's contact.
            const int Choice = CommitChoice(Seat, S.Ep.Target, &Act);
            if (Choice >= 0) Act.TargetChoice = Choice;
            if (Act.FireChoice == 0 || Act.FireChoice == 4) Act.FireChoice = 1;
            break;
        }
        case EOption::CoolCover:
        {
            Act.FireChoice = 0; // the command layer presents the shield side while holding cool
            const float ShieldDirection = static_cast<float>(-M.EffectiveShieldSide(-1));
            Act.TorsoTwist = ShieldDirection * (M.Build.ShieldSide != 0 ? 1.f : 0.8f);
            break;
        }
        case EOption::Withdraw:
            if (Act.FireChoice == 2 || Act.FireChoice == 4) Act.FireChoice = 1;
            break;
        case EOption::RidgeVolley:
        case EOption::Trade:
            // Committed: the same target choice that resolved to the committed contact, and a firing discipline.
            if (S.Ep.Choice >= 0) Act.TargetChoice = S.Ep.Choice;
            if (Act.FireChoice == 0 || Act.FireChoice == 4) Act.FireChoice = bLateTrail ? 2 : 1;
            else if (Act.FireChoice == 2 && bLateLead) Act.FireChoice = 1;
            else if (bLateTrail && Act.FireChoice == 1) Act.FireChoice = 2;
            break;
        default:
            break;
        }
    }

    // Every frame, after TranslateTacticalAction, for every bot seat. Returns true when the maneuver drove this frame: the caller then
    // leaves locomotion alone (no jet assists, no stall recovery). False leaves the ordinary motor in charge. Aim and trigger untouched.
    // Each frame is accounted to the maneuver or to the ordinary motor, so the trace never credits a maneuver with the baseline's travel.
    bool Steer(int Seat, MechBot::FCommand& Cmd, double Clock)
    {
        if (!Valid(Seat)) return false;
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        S.bPacingWing = false;
        S.bFiringStep = false;
        if (!OwnsDecision(Seat))
        {
            const auto& M = Mech(Seat);
            // During the opening advance, keep a scouting screen ahead of the wingmate's last HUD fix.
            if (Controls(Seat) && Sim->GetTeamSize() >= 8 && M.bLiveWaypoint && M.bGrounded && Cmd.Drive > 0.f &&
                S.bAllyInView && M.ReactorOnline() && Sim->CommsOn(M.Team))
            {
                const double Lead = CA::Length2D(S.AllyPos - M.LiveWaypoint) - CA::Length2D(M.Position - M.LiveWaypoint);
                const double Screen = M.Build.WeightClass == CA::EWeightClass::Light ? FTuning::ScoutLeadCm : FTuning::BuddyLeadCm;
                if (Lead > Screen)
                {
                    const double Closing = CA::Dot(S.AllyVelocity, Unit2D(M.LiveWaypoint - S.AllyPos));
                    const double Speed = std::max(0., Closing) - (Lead - Screen) * .12;
                    const float Cap = static_cast<float>(std::clamp(Speed / std::max(100., M.Drive.Forward), .3, 1.));
                    S.bPacingWing = Cap < Cmd.Drive;
                    Cmd.Drive = std::min(Cap, Cmd.Drive);
                }
            }
            S.LastMotor = EMotor::Baseline;
            return false;
        }
        FEpisode& Ep = S.Ep;
        const double Dt = Ep.LastSteerAt >= 0. ? std::clamp(Clock - Ep.LastSteerAt, 0., 0.1) : 0.;
        Ep.LastSteerAt = Clock;
        const bool bDrove = SteerOwned(Seat, Cmd, Clock);
        (bDrove ? Ep.MotorSeconds : Ep.ReleasedSeconds) += Dt;
        S.LastMotor = bDrove ? EMotor::Maneuver : EMotor::Ordinary;
        return bDrove;
    }

    // Refine the selected bot's gunner command after locomotion. Only a verified ridge
    // owns the jets; an ordinary open-lane trade can still synchronize the same weapon fit.
    void CoordinateVolley(int Seat, MechBot::FCommand& Cmd, const CA::FCanyonFireTrace& Gun, double Clock)
    {
        if (!Controls(Seat)) return;
        auto& Ep = Seats[static_cast<std::size_t>(Seat)].Ep;
        const auto& M = Mech(Seat);
        const bool Ridge = Ep.Option == EOption::RidgeVolley;
        const int E = Ridge ? Ep.Target : Gun.Target;
        if (E < 0 || !M.ReactorOnline()) return;
        const auto V = FPrecisionVolley::Read(M, CA::Length(M.DelayedEnemyPos[E] - M.Position) * .01);
        if (!V.Paired()) { if (Ridge) Ep.RidgeEnd = "pair_unavailable"; return; }
        const bool Visible = Gun.Target == E && M.EnemySeenDirect[E];
        const bool Affordable = M.Arsenal.Heat + V.Heat <= .8 * M.HeatSinks().Capacity;
        if (!Ridge)
        {
            if (!Cmd.bTwisting && Gun.Tolerance > 0. && Affordable)
                V.Apply(Cmd, Gun, Visible, Visible);
            return;
        }
        const auto Stage = [&](const char* Phase, const char* Why)
        {
            if (!IsRecording()) return;
            FJson J("ridge", TraceTime(Clock));
            J.Int("seat", Seat).Int("ep", Ep.Id).Int("target", E).Int("shot_target", Ep.bVolley ? Ep.LastVolleyAim : -1).Str("phase", Phase).Str("why", Why)
                .Int("mounts", V.Mask()).Bool("charged", V.bCharged).Bool("grounded", M.bGrounded)
                .Num("fuel", M.JetFuel, 3).Num("rise_m", Ep.Rise * .01, 2);
            if (Ep.DropCause)
                J.Str("drop_cause", Ep.DropCause).Int("intended_frames", Ep.IntendedFrames)
                    .Int("alternate_frames", Ep.AlternateFrames).Int("clear_frames", Ep.ClearFrames)
                    .Int("release_frames", Ep.ReleaseFrames).Int("aim_override_frames", Ep.AimOverrideFrames);
            Emit(J);
        };
        // Always check the committed opponent's last known position as well as other
        // current threats. A lost radio contact alone cannot certify a covered landing.
        const auto CoveredHere = [&]()
        {
            const FVec Report = M.DelayedEnemyPos[E] + FVec{0., 0., EyeHeight(Seat) * .75};
            return !Clear(Report, EyeOf(Seat)) && !PocketOpen(Seat, M.Position);
        };
        Cmd.bJets = false;
        if (Ep.RidgePhase == ERidgePhase::Approach && Ep.bReached)
        {
            // Verify actual cockpit cover on arrival, including drift from the surveyed spot.
            if (!CoveredHere()) Ep.RidgeEnd = "approach_exposed";
            else { Ep.RidgePhase = ERidgePhase::Charge; Stage("charge", "behind_cover"); }
        }
        if (Ep.RidgeEnd || Ep.RidgePhase == ERidgePhase::Approach)
        {
            V.Apply(Cmd, Gun, false, false);
            return;
        }
        if (Ep.RidgePhase == ERidgePhase::Charge)
        {
            if (Ep.RidgeHoldToExpiry)
            {
                // Keep the mature rifle held under cover. Its own normal expiry then releases the feet for a new decision.
                V.Apply(Cmd, Gun, false, false);
                if (V.bCharging) Cmd.Trigger |= V.GaussGroups;
                else Ep.RidgeEnd = Ep.RidgeHoldToExpiry;
                return;
            }
            if (!CoveredHere()) Ep.RidgeEnd = "cover_lost";
            const bool Fresh = Clock - M.LastEnemySeenTime[E] <= 8.;
            if (!Fresh) Ep.RidgeEnd = "track_expired";
            // Track the remembered bearing behind the ridge. The gunner resumes direct aim on sight.
            const auto Bearing = M.DelayedEnemyPos[E] + FVec{0., 0., EyeHeight(Seat) * .6} - EyeOf(Seat);
            Cmd.DesiredYaw = static_cast<float>(CA::DeltaAngle(M.LegYaw, CA::YawOf(Bearing)));
            Cmd.DesiredPitch = static_cast<float>(CA::PitchOf(Bearing));
            const double Turn = CA::DeltaAngle(M.LegYaw + M.TorsoYaw, CA::YawOf(M.DelayedEnemyPos[E] - M.Position));
            const bool Prepare = !Ep.RidgeEnd && Affordable && M.JetFuel >= .3 && std::abs(Turn) < 28.;
            V.Apply(Cmd, Gun, Prepare, false);
            if (Prepare && V.bCharged && V.ReadyIn <= .05 && Ep.bChoiceMade)
            {
                // The rifle must stay charged long enough to crest and react to a personal sighting.
                const double Rise = std::max(0., Ep.Goal.Z + Ep.Rise - M.Position.Z);
                const double ClimbCap = 950., Acceleration = 1350.; // Native canyon jet speed and acceleration (cm/s and cm/s²).
                const double RampHeight = .5 * ClimbCap * ClimbCap / Acceleration;
                const double ClimbSeconds = Rise <= RampHeight ? std::sqrt(2. * Rise / Acceleration) :
                    ClimbCap / Acceleration + (Rise - RampHeight) / ClimbCap;
                if (V.ChargeLeft <= ClimbSeconds + M.Skill.ReactionTime)
                    Ep.RidgeHoldToExpiry = "charge_window_short";
                if (Ep.RidgeHoldToExpiry)
                {
                    Stage("hold", Ep.RidgeHoldToExpiry);
                    return;
                }
                Ep.RidgePhase = ERidgePhase::Lift; Ep.LiftAt = Clock;
                Ep.VisibleAtLift = M.EnemySeenDirect;
                Ep.Expected = V.Mask(); Ep.ArsenalStart = M.Arsenal.Time; Cmd.bJets = true;
                Stage("lift", "charged_and_ready");
            }
            return;
        }
        if (Ep.RidgePhase == ERidgePhase::Lift)
        {
            bool AllFired = true;
            for (int I = 0; I < Armory::SocketCount; ++I)
                if ((Ep.Expected & (uint64_t{1} << I)) && M.Arsenal.Cycles[I].LastEmission <= Ep.ArsenalStart)
                    AllFired = false;
            if (AllFired || Clock - Ep.LiftAt > 2.5 || M.JetFuel < .12 || !V.bCharging || !Affordable)
            {
                Ep.DropCause = AllFired ? "group_fired" : !V.bCharging ? "charge_ended" : !Affordable ? "heat_limit" :
                    M.JetFuel < .12 ? "fuel_reserve" : "lift_timeout";
                Ep.bVolley = AllFired;
                if (AllFired) Ep.VolleyAt = Clock;
                Ep.RidgePhase = ERidgePhase::Drop;
                Stage("drop", AllFired ? "volley_emitted" : "window_closed");
            }
            else
            {
                if (Gun.bRidgeAimOverride) ++Ep.AimOverrideFrames;
                if (Valid(Gun.Target) && M.EnemySeenDirect[Gun.Target])
                {
                    if (Gun.Target == E) ++Ep.IntendedFrames;
                    else ++Ep.AlternateFrames;
                }
                // Cut thrust as soon as every muzzle has a usable lane. The walker
                // coasts over the lip; native barrel checks jointly authorize the release.
                int Shot = E;
                if (bAirborneFallback && !M.bGrounded && !M.EnemySeenDirect[E] && Valid(Gun.Target) &&
                    Gun.Target == M.SelectedEnemyIdx && Mech(Gun.Target).Team != M.Team && !Ep.VisibleAtLift[Gun.Target] &&
                    M.EnemySeenDirect[Gun.Target] && Clock >= M.EarliestVisualShot[Gun.Target])
                {
                    const double RangeM = CA::Length(M.DelayedEnemyPos[Gun.Target] - M.Position) * .01;
                    if (FPrecisionVolley::Read(M, RangeM).Mask() == Ep.Expected && V.Mask() == Ep.Expected)
                        Shot = Gun.Target;
                }
                bool Clear = Gun.Target == Shot && M.EnemySeenDirect[Shot] && static_cast<bool>(Sim->LiveDirectFireLane);
                for (int I = 0; Clear && I < Armory::SocketCount; ++I)
                    if (Ep.Expected & (uint64_t{1} << I)) Clear = Sim->LiveDirectFireLane(Seat, I, Shot);
                const bool Release = V.Apply(Cmd, Gun, true, Clear);
                if (Clear) ++Ep.ClearFrames;
                if (Release) { ++Ep.ReleaseFrames; Ep.LastVolleyAim = Shot; }
                // A glimpse of a second contact need not cut the original lift short while the gunner is still acquiring it.
                Cmd.bJets = !(Shot == E ? Clear : Release) && (M.Position.Z - Ep.Goal.Z) < Ep.Rise + 160.;
                if (Release && Shot != E && IsRecording())
                {
                    FJson J("ridge", TraceTime(Clock));
                    J.Int("seat", Seat).Int("ep", Ep.Id).Int("target", E).Int("shot_target", Shot)
                        .Str("phase", "fallback_request").Str("why", "new_visual_contact");
                    Emit(J);
                }
                return;
            }
        }
        V.Apply(Cmd, Gun, false, false);
        if (M.bGrounded)
        {
            const bool Covered = CoveredHere();
            Ep.RidgeEnd = !Covered ? "landing_exposed" : Ep.bVolley ? "back_in_cover" : "empty_peek";
            Stage("land", Ep.RidgeEnd);
        }
    }

    // A 1 Hz motor sample cannot distinguish a same-frame target switch from a human reaction.
    // Record the change and the first tap or charged release. Actual emissions are logged by the walker.
    void NoteGunner(int Seat, const CA::FCanyonFireTrace& Gun, const MechBot::FCommand& Cmd, double Clock)
    {
        if (!IsRecording() || !Controls(Seat) || !Valid(Gun.Target)) return;
        auto& S = Seats[static_cast<std::size_t>(Seat)];
        const auto& M = Mech(Seat);
        if (Gun.Target != S.LastAimTarget)
        {
            FJson J("aim", TraceTime(Clock));
            J.Int("seat", Seat).Str("phase", "select").Int("from", S.LastAimTarget).Int("target", Gun.Target)
                .Int("requested", Gun.RequestedTarget).Bool("seen", M.EnemySeenDirect[Gun.Target])
                .Num("reaction_left_s", std::max(0., std::max(M.EarliestVisualShot[Gun.Target], M.SwitchReadyAt) - Clock), 3);
            Emit(J);
            S.LastAimTarget = Gun.Target;
            S.AimChangedAt = Clock;
            S.bAwaitingPress = true;
        }
        if (S.bAwaitingPress && (Cmd.TappedGroups || Cmd.ChargedReleaseMounts))
        {
            FJson J("aim", TraceTime(Clock));
            J.Int("seat", Seat).Str("phase", "press").Int("target", Gun.Target)
                .Num("after_s", Clock - S.AimChangedAt, 3).Int("taps", Cmd.TappedGroups)
                .Int("charged_release", Cmd.ChargedReleaseMounts);
            Emit(J);
            S.bAwaitingPress = false;
        }
    }

    // True when NoteMotor would write this seat's tick now (so the adapter only gathers the frame once a second).
    bool TickDue(int Seat, double Clock) const
    {
        return IsRecording() && Valid(Seat) && Seats[static_cast<std::size_t>(Seat)].Ctl != ECtl::Human &&
               Clock >= Seats[static_cast<std::size_t>(Seat)].NextTick && Mech(Seat).Alive();
    }

    // For a bot seat, after the command reached the walker (call when TickDue). Writes the 1 Hz tick record.
    void NoteMotor(int Seat, const FMotorFrame& Frame, double Clock)
    {
        if (!IsRecording() || !Valid(Seat)) return;
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        if (S.Ctl == ECtl::Human || Clock < S.NextTick || !Mech(Seat).Alive()) return;
        const double Span = std::max(1.e-3, Clock - S.TickAt);
        const double Moved = CA::Length2D(Frame.Position - S.TickPos);
        S.NextTick = Clock + FTuning::TickPeriod;
        S.TickAt = Clock;
        S.TickPos = Frame.Position;
        const CA::FCanyonMech& M = Mech(Seat);
        const bool bEpisode = S.Ep.Option != EOption::None;
        const char* Motor = Frame.bYield ? "yield" : Frame.bManeuver ? "maneuver" : Frame.bRecovery ? "recovery" :
                            Frame.bAssist ? "assist" : bEpisode && S.Ctl == ECtl::Wingmate ? "ordinary" : "baseline";
        const char* Rejected = Frame.bStartupLocked ? "startup" : !Frame.bReactorOnline ? "shutdown" :
            (std::abs(Frame.Final.Drive) >= FTuning::StalledDrive && Frame.bGrounded && Moved / Span < FTuning::StalledSpeedCm) ? "stalled" : "none";
        FJson J("tick", TraceTime(Clock));
        J.Int("ep", bEpisode ? S.Ep.Id : -1).Int("seat", Seat).Str("ctl", CtlName(S.Ctl)).Str("name", OptionName(S.Ep.Option))
            .Str("base_intent", IntentOf(S)).Int("base_target", S.BaseTarget).Str("base_source", S.BaseSource)
            .Bool("retreat_order", S.bBaseRetreat).Str("motor", Motor);
        J.Arr("over");
        if (Frame.bAssist) J.ItemStr("assist");
        if (Frame.bRecovery) J.ItemStr("recovery");
        if (Frame.bManeuver) J.ItemStr("maneuver");
        if (S.bPacingWing) J.ItemStr("pace_wingmate");
        if (S.bFiringStep) J.ItemStr("mobile_firing_step");
        if (Frame.bYield) J.ItemStr("yield");
        J.Close();
        J.Str("assist", Frame.bAssist && Frame.AssistKind ? Frame.AssistKind : "");
        J.Num("goal_m", bEpisode ? CA::Length2D(S.Ep.Goal - M.Position) * 0.01 : -1., 1).Num("ally_m", AllyRangeM(Seat), 1)
            .Num("heat", HeatOf(M), 3);
        const int Tgt = bEpisode && S.Ep.Target >= 0 ? S.Ep.Target : M.NavigationContact;
        J.Int("tgt_seen", Tgt >= 0 && M.EnemySeenDirect[static_cast<std::size_t>(Tgt)] ? 1 : 0);
        // Whom the command layer is shooting now vs. what the episode committed to, and whether the ordinary motor has the walker
        // although an episode is still open (a released trade, an in-place trade under the ordinary motor).
        J.Int("tgt", M.SelectedEnemyIdx).Int("commit", bEpisode ? S.Ep.Target : -1).Bool("released", bEpisode && !Frame.bManeuver);
        J.Obj("base").Num("drive", Frame.Base.Drive, 3).Num("steer", Frame.Base.Steer, 3).Bool("jets", Frame.Base.bJets).Close();
        J.Obj("cmd").Num("drive", Frame.Final.Drive, 3).Num("steer", Frame.Final.Steer, 3).Bool("jets", Frame.Final.bJets)
            .Bool("twisting", Frame.Final.bTwisting).Num("yaw", Frame.Final.DesiredYaw, 1).Num("pitch", Frame.Final.DesiredPitch, 1)
            .Int("trig", Frame.Final.Trigger).Int("taps", Frame.Final.TappedGroups).Close();
        J.Obj("act").Num("thr", Frame.Throttle, 3).Num("spd", Frame.SpeedCmPerSec * 0.01, 2).Num("moved_m", Moved * 0.01, 2)
            .Num("yaw", Frame.LegYaw, 1).Bool("jets", Frame.bJetsActive).Bool("grounded", Frame.bGrounded).Close();
        WriteCockpitSample(J, M);
        if (Frame.Fire)
        {
            const auto& Gun = *Frame.Fire;
            J.Obj("fire").Str("gate", Gun.Gate).Int("request", Gun.RequestedTarget).Int("target", Gun.Target)
                .Bool("fallback", Gun.bShotFallback).Int("deferred_target", Gun.DeferredGunTarget)
                .Num("optical_age_s", Gun.OpticalSampleAge, 3)
                .Num("arm_error_deg", Gun.ArmError, 2)
                .Num("torso_error_deg", Gun.TorsoError, 2).Num("tolerance_deg", Gun.Tolerance, 2)
                .Int("aim_blocked_mounts", Gun.BlockedByAim).Int("ally_blocked_mounts", Gun.BlockedByAlly)
                .Int("out_of_range_mounts", Gun.OutOfRange).Int("recycling_mounts", Gun.Recycling)
                .Int("waiting_for_ppc", Gun.WaitingForPpc).Int("release_charged", Frame.Final.ChargedReleaseMounts)
                .Int("before_lane", Gun.PreLane).Int("after_lane", Gun.PostLane).Int("after_budget", Gun.PostBudget);
            if (M.HudSelection)
            {
                const int Hud = *M.HudSelection;
                J.Int("hud_target", Hud).Num("hud_scan", Sim->HasCurrentSensorContact(M, Hud) ? M.Scans[Hud].Fraction : 0., 2);
            }
            J.Close();
        }
        J.Str("rej", Rejected);
        Emit(J);
    }

    // Every frame after the command loop. Acts[I] is seat I's current tactical action (nullptr when it has none); a maneuver that
    // starts here shapes it at once instead of waiting for the next decision.
    void Update(double Clock, const std::vector<CA::FTacticalAction*>& Acts)
    {
        if (!IsRecording()) return;
        LastClock = Clock;
        NoteDeaths(Clock);
        for (int I = 0; I < static_cast<int>(Seats.size()); ++I)
        {
            FSeatState& S = Seats[static_cast<std::size_t>(I)];
            const bool Human = S.Ctl == ECtl::Human;
            // Small-match samples use the same cadence for humans and their AI counterparts.
            // Large matches already include every bot's cockpit in its once-a-second motor trace.
            if (Sink && (Human || Seats.size() <= 4) && Mech(I).Alive() && Clock >= S.NextCockpitSample)
            {
                FJson J(Human ? "human_view" : "pilot_view", TraceTime(Clock));
                J.Int("seat", I);
                WriteCockpitSample(J, Mech(I));
                Emit(J);
                S.NextCockpitSample = Clock + .25;
            }
            if (Human) continue;
            if (Clock < S.NextEval) continue;
            if (!Mech(I).Alive() && S.Ep.Option == EOption::None) continue; // nothing left to decide or close
            S.NextEval = Clock + FTuning::EvalPeriod;
            CA::FTacticalAction* Act = I < static_cast<int>(Acts.size()) ? Acts[static_cast<std::size_t>(I)] : nullptr;
            Evaluate(I, Clock, Act);
        }
        ResolveOutcomes(Clock, false);
    }

    // Close every episode and pending outcome and write the end record. Winner: -2 unknown, -1 draw, 0 or 1.
    void Finish(double Clock, int Winner, const char* Reason)
    {
        if (!IsRecording()) return;
        for (int I = 0; I < static_cast<int>(Seats.size()); ++I)
            if (Seats[static_cast<std::size_t>(I)].Ep.Option != EOption::None) EndEpisode(I, Clock, false, "match_end");
        const int Truncated = ResolveOutcomes(Clock, true);
        std::array<int, 2> Alive{};
        for (const auto& M : Sim->GetMechs()) Alive[static_cast<std::size_t>(M.Team & 1)] += M.Alive() ? 1 : 0;
        FJson J("end", TraceTime(Clock));
        J.Str("reason", Reason ? Reason : "finish").Int("winner", Winner);
        J.Arr("alive").ItemInt(Alive[0]).ItemInt(Alive[1]).Close();
        J.Int("decisions", NextDecision).Int("episodes", NextEpisode).Int("dealt_hook", DealtHookCalls).Int("trunc", Truncated);
        Emit(J);
        bFinished = true;
    }

    double GetLastClock() const { return LastClock; }

private:
    struct FContext
    {
        double Hull = 0., Hp = 0., Heat = 0., Ready = 0., ReadyIn = -1., MinShotHeat = -1., Fuel = -1., Spd = 0., EffM = 0.;
        int Loaded = 0, Tgt = -1, Nav = -1, Sees = 0, Spots = 0, TgtSeen = 0, Lane = -1, Threats = 0, Nearby = 0, Exposed = -1;
        double TgtM = -1., TgtAge = -1., CoverM = -1.;
        int Ally = -1, AllyH = 0, AllyAlive = 0, AllyTgt = -1, AllyTgtKnown = 0;
        double AllyM = -1., AllyHull = -1., AllyDrop3 = 0.;
        int AllyLane = -1; // the wingmate's reported ready lane on this pilot's navigation contact: 1, 0, or -1 with no legal report
        double ClockLeft = -1.;
        double QuietS = -1.; // seconds since this pilot's freshest track on any living enemy (-1: never had one)
        int OwnAlive = -1, EnemyAlive = -1;
        EStance Stance = EStance::Early;
        bool bOnline = false, bGrounded = true, bStartup = false;
    };

    struct FPlan
    {
        const char* Status = "unchecked";
        const char* Why = "";
        double Rise = 0.;
        FVec Goal{};
        int Target = -1;
        std::vector<FVec> Route;
        bool bInPlace = false;
        int Lanes = 0;
        // Trade steps: who besides the target would see the stand point, and the reported wingmate lane that made it acceptable.
        const char* Support = "";   // "none_needed" | "shares_target" | "covers_exposer" (exposed steps only take the last two)
        uint32_t Exposers = 0;      // bit per enemy seat
        int AllyLane = -1;          // the wingmate's lane on the target when planned
        double StepYaw = 0., StepReachCm = 0.;
        // Crossfire: candidate rejections, the angle off the wingmate's line before and at the point, and whether it was evaluated.
        std::array<uint16_t, kXfRejectCount> Rej{};
        double Sep0 = -1., Sep1 = -1.;
        bool bSearched = false;
        bool bBrake = true;         // in-place trade: brake at the spot (false: an exposed spot without a held, supporting anchor)
        // late_hold: this seat's role and the anchor it holds on.
        const char* Role = "";      // "anchor" | "returner"
        int AnchorSeat = -1;
    };

    struct FSnapshot
    {
        std::array<double, CA::kMaxMechs> Hp{};
        std::array<bool, CA::kMaxMechs> Alive{};
        std::array<double, CA::kMaxMechs> Dealt{};
    };

    enum class ERidgePhase { Approach, Charge, Lift, Drop };

    struct FEpisode
    {
        int Id = -1;
        EOption Option = EOption::None;
        int Decision = -1;
        double Start = 0.;
        FVec Goal{};
        int Target = -1;
        std::vector<FVec> Route;
        std::size_t Next = 0;
        double PlannedAt = -1.e9;
        FVec ProgressAnchor{};
        double ProgressSince = 0.;
        double AtGoalSince = -1., SightSince = -1., TargetLostSince = -1., SwitchSince = -1.;
        bool bReached = false, bSight = false, bVolley = false, bInPlace = false;
        ERidgePhase RidgePhase = ERidgePhase::Approach;
        double Rise = 0., LiftAt = -1.;
        uint64_t Expected = 0;
        std::array<bool, CA::kMaxMechs> VisibleAtLift{};
        int LastVolleyAim = -1;
        const char* RidgeEnd = nullptr;
        const char* RidgeHoldToExpiry = nullptr;
        const char* DropCause = nullptr;
        int IntendedFrames = 0, AlternateFrames = 0, AimOverrideFrames = 0, ClearFrames = 0, ReleaseFrames = 0;
        int Choice = -1, NoLaneEvals = 0;
        bool bChoiceMade = true; // ridge_volley under bVictorRidgeChoice: false until the selector decided at the site
        double ArsenalStart = 0.;
        double Heat0 = 0., AllyM0 = -1.;
        FSnapshot S0;
        // Trade: support an exposed step relies on, the offered shot (opportunity start and its window), commitment evidence.
        const char* Support = "";
        uint32_t Exposers = 0;
        int NoSupportEvals = 0, Switches = 0, OpenEvals = 0, Replans = 0;
        double OppAt = -1., Window = -1., TurnS = -1., ChargeS = -1., VolleyAt = -1., ClaimedAt = -1.;
        // Honest motor accounting: seconds the maneuver actually drove vs. seconds the ordinary motor had the walker.
        double MotorSeconds = 0., ReleasedSeconds = 0., LastSteerAt = -1.;
        double StartTrace = 0.; // the episode's actual (trace) start, for dur
        // Exposed movement relying on the wingmate (crossfire), and the in-place brake gate.
        int AnchorQuietEvals = 0, AnchorMovingEvals = 0, BrakeOffEvals = 0;
        bool bBrake = true, bShortStep = false;
        // late_hold: role, anchor, and the public picture and partner state it started from.
        const char* Role = "";
        int AnchorSeat = -1;
        std::array<int, 2> Alive0{-1, -1};
        double ClockPrev = -1., AllyHull0 = -1.;
    };

    // One addressed voice message: the named target and whether this pilot has a ready direct lane.
    struct FLaneReport
    {
        int Target = -1, Lane = -1;
        double At = -100.;
    };
    struct FPartnerIntent
    {
        EOption Plan = EOption::None; // only regroup or withdraw is named
        bool bMoving = false;
        double At = -100.;
    };
    enum class EMotor : uint8_t { Baseline, Ordinary, Maneuver };
    static const char* MotorName(EMotor Motor)
    {
        return Motor == EMotor::Maneuver ? "maneuver" : Motor == EMotor::Ordinary ? "ordinary" : "baseline";
    }

    struct FSeatState
    {
        ECtl Ctl = ECtl::Baseline;
        FSeatLive Live;
        int Team = 0, Ally = -1;
        double InitialHp = 1.;
        double NextEval = 0.;
        double NextTick = 0., TickAt = 0., NextCockpitSample = 0.;
        FVec TickPos{};
        std::deque<std::pair<double, double>> AllyHull; // (time, known hull) samples from the last few seconds
        FEpisode Ep;
        std::array<double, kOptionCount> CoolUntil{};
        double LastRecord = -1.e9;
        std::string LastSignature;
        FContext Ctx;
        std::array<FPlan, kOptionCount> Plans;
        FLaneReport SentLane, HeardLane;
        FPartnerIntent SentIntent, HeardIntent;
        int WitnessedTarget = -1; // one newly witnessed casualty may be named at the next voice opportunity
        double WitnessedAt = -100.;
        EMotor LastMotor = EMotor::Baseline;            // who drove the walker on the last frame
        bool bBaseRetreat = false;
        const char* BaseIntent = nullptr;               // SetBaseIntent (controlled seats only)
        int BaseTarget = -1;
        const char* BaseSource = "none"; // What supported the movement decision when the pilot made it.
        int LastAimTarget = -1;
        double AimChangedAt = 0.;
        bool bAwaitingPress = false;
        // Victor ridge choice: seconds held at the current anchor (position and target), reset when either changes.
        FVec HoldAnchor{};
        int HoldTarget = -1;
        double HoldSpent = 0.;
        // Beyond its own tracks: where it last knew its wingmate stood (the radio, else its cockpit view; ReadContext), the
        // wingmate's last known hull, and which enemies it knows are down (LearnDeaths).
        FVec AllyPos{}, AllyVelocity{};
        double AllyFixAt = -1., AllyHullKnown = -1.;
        bool bAllyKnown = false, bAllyInView = false, bPacingWing = false;
        bool bFiringStep = false;
        std::array<bool, CA::kMaxMechs> KnownDown{};
    };
    static const char* IntentOf(const FSeatState& S) { return S.BaseIntent ? S.BaseIntent : ""; }

    struct FHorizon
    {
        double HpLost = 0., AllyHpLost = 0., EnemyHpLost = 0., Dealt = 0.;
        int Died = 0, AllyDied = 0, EnemyDown = 0;
    };

    struct FPending
    {
        int Decision = -1, Seat = -1;
        double Time = 0.;
        FSnapshot S0;
        bool bH4 = false;
        FHorizon H4;
    };

    CA::FCanyonArenaSim* Sim = nullptr;
    CA::FCanyonNavigator Navigator;
    std::array<bool, 2> ControlTeams{};
    bool bRecord = false, bFinished = false;
    FGeometry Geometry;
    FSink Sink;
    FMatchPublic Match;
    std::vector<FSeatState> Seats;
    std::vector<double> Dealt;
    // When each team's public survivor count last fell (the scoreboard, which never names the mech).
    std::array<int, 2> PublicSeen{-1, -1};
    std::array<double, 2> DropAt{-1.e9, -1.e9};
    std::deque<FPending> Pending;
    int NextDecision = 0, NextEpisode = 0, DealtHookCalls = 0;
    double LastClock = 0.;

    bool Valid(int Seat) const { return Sim && Seat >= 0 && Seat < static_cast<int>(Seats.size()); }
    // Trace timestamps: the public battle clock when supplied (FMatchPublic::Elapsed), else the solver clock (gym harnesses).
    double TraceTime(double Clock) const { return Match.Elapsed >= 0. ? Match.Elapsed : Clock; }

    // The maneuver's locomotion for a seat whose decision it owns (see Steer).
    bool SteerOwned(int Seat, MechBot::FCommand& Cmd, double Clock)
    {
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        FEpisode& Ep = S.Ep;
        const CA::FCanyonMech& M = Mech(Seat);
        if (Ep.Option == EOption::Trade)
        {
            if (!Ep.bVolley && VolleySince(M, Ep.ArsenalStart))
            {
                Ep.bVolley = true;
                Ep.VolleyAt = Clock;
            }
            if (Ep.bVolley) return false;
            if (Ep.bInPlace && !Ep.bBrake)
            {
                // Keep a short firing step instead of charging on a fully open throttle.
                // A pilot already giving ground retains its retreat speed.
                if (Ep.bShortStep && !S.bBaseRetreat)
                {
                    S.bFiringStep = std::abs(Cmd.Drive) > .001f;
                    Cmd.Drive = std::clamp(Cmd.Drive, -.35f, .35f);
                }
                return false;
            }
            if (Ep.bInPlace)
            {
                Cmd.Drive = 0.f;
                Cmd.bJets = false;
                Ep.bReached = true;
                if (Ep.AtGoalSince < 0.) Ep.AtGoalSince = Clock; // bookkeeping only: when the hold at the firing spot began
                return true;
            }
        }
        Cmd.bJets = false;
        if (!M.ReactorOnline() || S.Live.bStartupLocked)
        {
            Cmd.Drive = Cmd.Steer = 0.f;
            Ep.ProgressAnchor = M.Position;
            Ep.ProgressSince = Clock;
            return true;
        }
        if (CA::Length2D(M.Position - Ep.ProgressAnchor) > FTuning::StuckMoveCm)
        {
            Ep.ProgressAnchor = M.Position;
            Ep.ProgressSince = Clock;
        }
        const auto& Map = Sim->GetMap();
        const double Arrive = Ep.Option == EOption::Trade ? FTuning::TradeArriveCm :
                              (Ep.Option == EOption::CoolCover || Ep.Option == EOption::RidgeVolley || Ep.Option == EOption::RidgeHold) ?
                              FTuning::PocketArriveCm : FTuning::ArriveCm;
        // Intermediate waypoints pass at 4 m; the last one only at the option's arrival tolerance.
        while (Ep.Next < Ep.Route.size() &&
               (CA::Length2D(Ep.Route[Ep.Next] - M.Position) < (Ep.Next + 1 == Ep.Route.size() ? Arrive : 400.) ||
                (Ep.Next + 1 < Ep.Route.size() && Map.IsWalkLineClear(M.Position, Ep.Route[Ep.Next + 1], 0.3 * Map.GridCellCm()))))
            ++Ep.Next;
        const double ToGoal = CA::Length2D(Ep.Goal - M.Position);
        if (ToGoal <= Arrive || Ep.Next >= Ep.Route.size())
        {
            if (Ep.AtGoalSince < 0.) Ep.AtGoalSince = Clock;
            Ep.bReached = true;
            Ep.ProgressAnchor = M.Position;
            Ep.ProgressSince = Clock;
            Cmd.Drive = 0.f;
            if (Ep.Option == EOption::Trade) return true; // hold the stand point; the command layer's own steer turns for the shot
            // Hold the front armour toward the nearest known threat while standing.
            const int Threat = NearestKnownEnemy(M, M.Position, Clock);
            const double Face = Threat >= 0 ? CA::DeltaAngle(M.LegYaw, CA::YawOf(M.DelayedEnemyPos[static_cast<std::size_t>(Threat)] - M.Position)) : 0.;
            Cmd.Steer = static_cast<float>(std::clamp(Face / 20., -1., 1.));
            return true;
        }
        Ep.AtGoalSince = -1.;
        const FVec Waypoint = Ep.Route[Ep.Next];
        const double Yaw = CA::YawOf(Waypoint - M.Position);
        const double Delta = CA::DeltaAngle(M.LegYaw, Yaw);
        bool bReverse = false;
        if (Ep.Option == EOption::CoolCover || Ep.Option == EOption::RidgeVolley) bReverse = std::abs(Delta) > 100.;
        else if (Ep.Option == EOption::Withdraw)
            bReverse = std::abs(Delta) > 100. && ToGoal < FTuning::WithdrawReverseCm && RecentlySawThreat(M, Clock);
        else if (Ep.Option == EOption::Trade) bReverse = std::abs(Delta) > 100.; // short steps: keep the front toward the target
        else bReverse = std::abs(Delta) > 120. && ToGoal < 3000.;
        const double HeadingError = bReverse ? CA::DeltaAngle(M.LegYaw, Yaw + 180.) : Delta;
        // Short verified trips (steps, pockets) keep full drive until the last 8 m.
        const bool bShort = Arrive < FTuning::ArriveCm;
        const double Approach = std::clamp(ToGoal / (bShort ? 800. : 1500.), bShort ? 0.25 : 0.35, 1.);
        Cmd.Steer = static_cast<float>(std::clamp(HeadingError / 20., -1., 1.));
        Cmd.Drive = static_cast<float>((bReverse ? -0.9 : 0.9) * Approach * std::clamp((70. - std::abs(HeadingError)) / 45., 0., 1.));
        return true;
    }

    const CA::FCanyonMech& Mech(int Seat) const { return Sim->GetMechs()[static_cast<std::size_t>(Seat)]; }
    void Emit(FJson& J)
    {
        if (Sink) Sink(J.Finish());
    }

    // A seat's available cockpit information at the sample time. Keep the same fields
    // for people and bots so later studies can compare like fits and contact windows.
    // Visual means in the cockpit field with a clear sightline, not that a person noticed it.
    void WriteCockpitSample(FJson& J, const CA::FCanyonMech& M) const
    {
        uint32_t Sight = 0, Radar = 0, AlliedR = 0;
        for (const auto& Enemy : Sim->GetMechs())
        {
            if (Enemy.Team == M.Team) continue;
            const auto Bit = uint32_t{1} << Enemy.Index;
            if (M.EnemySeenDirect[Enemy.Index]) Sight |= Bit;
            if (M.SensorContact[Enemy.Index]) Radar |= Bit;
            if (M.EnemySpottedByAlly[Enemy.Index]) AlliedR |= Bit;
        }
        const auto Online = M.OnlineMounts();
        uint64_t Ready = 0, Charging = 0, Charged = 0, Firing = 0;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto State = M.Arsenal.Readout(Mount, Online[Mount]).State;
            if (State == TimberWolf::EMountState::Offline) continue;
            const auto Bit = uint64_t{1} << Mount;
            if (State == TimberWolf::EMountState::Ready) Ready |= Bit;
            if (State == TimberWolf::EMountState::Firing) Firing |= Bit;
            const auto& Cycle = M.Arsenal.Cycles[Mount];
            if (Cycle.ChargeStart >= 0.)
            {
                Charging |= Bit;
                if (Cycle.bAtFullCharge) Charged |= Bit;
            }
        }
        const int Selected = M.HudSelection.value_or(-1);
        J.Obj("cockpit").Bool("grounded", M.bGrounded).Int("sight", Sight).Int("radar", Radar).Int("allied_r", AlliedR)
            .Int("selected", Selected).Num("scan", Sim->HasCurrentSensorContact(M, Selected) ? M.Scans[Selected].Fraction : 0., 3)
            .Int("ready", Ready).Int("charging", Charging).Int("charged", Charged).Int("firing", Firing)
            .Num("heat", HeatOf(M), 3).Num("aim_yaw", M.LegYaw + (M.bArmLocked ? M.TorsoYaw : M.WeaponYaw), 1)
            .Num("aim_pitch", M.bArmLocked ? M.Pitch : M.WeaponPitch, 1).Close();
    }

    static double HeatOf(const CA::FCanyonMech& M) { return M.Arsenal.Heat / std::max(1., M.HeatSinks().Capacity); }

    // Any mount released since the given arsenal time (the walker's own fixed-step clock).
    static bool VolleySince(const CA::FCanyonMech& M, double ArsenalTime)
    {
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
            if (M.Arsenal.MountedWeapon(Mount) && M.Arsenal.Cycles[static_cast<std::size_t>(Mount)].LastEmission > ArsenalTime + 1.e-6)
                return true;
        return false;
    }

    // Survivors decide a match at the clock, so late in it the public score sets how much risk a trade is worth.
    EStance StanceFor(int Team) const
    {
        if (Match.SecondsLeft < 0. || Match.SecondsLeft > FTuning::LateSeconds) return EStance::Early;
        const int Own = PublicAlive(Team), Other = PublicAlive(Team + 1);
        return Own > Other ? EStance::Lead : Own < Other ? EStance::Trail : EStance::Even;
    }

    // A team's living mechs on the public scoreboard: the adapter's figure, else the same aggregate counted from the mirror. It never
    // says which mech died.
    int PublicAlive(int Team) const
    {
        const std::size_t T = static_cast<std::size_t>(Team & 1);
        if (Match.Alive[0] >= 0 && Match.Alive[1] >= 0) return Match.Alive[T];
        int Alive = 0;
        for (const auto& M : Sim->GetMechs()) Alive += (M.Team & 1) == static_cast<int>(T) && M.Alive() ? 1 : 0;
        return Alive;
    }

    void NoteDeaths(double Clock)
    {
        for (int Team = 0; Team < 2; ++Team)
        {
            const int Now = PublicAlive(Team);
            if (PublicSeen[static_cast<std::size_t>(Team)] >= 0 && Now < PublicSeen[static_cast<std::size_t>(Team)])
                DropAt[static_cast<std::size_t>(Team)] = Clock;
            PublicSeen[static_cast<std::size_t>(Team)] = Now;
        }
    }

    // Whether this pilot knows enemy seat E is down. One it has not learned of stays a contact whose track ages out.
    bool KnownDown(int Seat, int E) const
    {
        return E >= 0 && E < CA::kMaxMechs && Seats[static_cast<std::size_t>(Seat)].KnownDown[static_cast<std::size_t>(E)];
    }
    bool PartnerKnownDown(int Seat) const
    {
        const auto& S = Seats[static_cast<std::size_t>(Seat)];
        if (S.Ally < 0) return false;
        // A living pilot with one survivor on its side is alone. Larger counts don't name its wingmate.
        return Mech(Seat).WitnessedDestruction[S.Ally] || (Mech(Seat).Alive() && PublicAlive(S.Team) == 1);
    }

    // An enemy this pilot still counts: the other team and not known down.
    bool Counts(int Seat, const CA::FCanyonMech& E) const { return E.Team != Seats[static_cast<std::size_t>(Seat)].Team && !KnownDown(Seat, E.Index); }

    // How a pilot learns which enemy went down (the scoreboard alone never names it): it watched the destruction (WitnessedDestruction,
    // set by perception only on an observed death), its bot wingmate called it on the radio, or the public count leaves no doubt (none
    // left, or every survivor accounted for by a contact since the count last fell).
    void LearnDeaths(int Seat)
    {
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        const CA::FCanyonMech& M = Mech(Seat);
        const int Enemy = (M.Team + 1) & 1;
        const auto Confirmed = [&](std::size_t J)
        {
            return M.EnemySeenDirect[J] || M.EnemySpottedByAlly[J] || M.SensorContact[J] ||
                   M.LastEnemySeenTime[J] > std::max(DropAt[static_cast<std::size_t>(Enemy)], -50.);
        };
        int Candidates = 0, Alive = 0;
        for (const auto& E : Sim->GetMechs())
        {
            const std::size_t J = static_cast<std::size_t>(E.Index);
            if (E.Team == M.Team || J >= S.KnownDown.size() || S.KnownDown[J]) continue;
            if (M.WitnessedDestruction[J])
            {
                S.WitnessedTarget = E.Index;
                S.WitnessedAt = LastClock;
                S.KnownDown[J] = true;
                continue;
            }
            ++Candidates;
            Alive += Confirmed(J) ? 1 : 0;
        }
        const int Survivors = PublicAlive(Enemy);
        if (Candidates <= Survivors || (Survivors > 0 && Alive != Survivors)) return;
        for (const auto& E : Sim->GetMechs())
        {
            const std::size_t J = static_cast<std::size_t>(E.Index);
            if (E.Team != M.Team && J < S.KnownDown.size() && !S.KnownDown[J] && (Survivors == 0 || !Confirmed(J))) S.KnownDown[J] = true;
        }
    }

    bool Clear(FVec From, FVec To) const
    {
        return Geometry.Clear ? Geometry.Clear(From, To) : Sim->GetMap().HasLineOfSight(From, To);
    }
    bool FloorAt(FVec Near, FVec& Floor) const
    {
        const auto& Map = Sim->GetMap();
        if (!Map.IsWalkable(Near.X, Near.Y)) return false;
        if (Geometry.Floor) return Geometry.Floor(Near, Floor);
        Floor = {Near.X, Near.Y, Map.FloorHeightCm(Near.X, Near.Y)};
        return true;
    }
    FVec EyeOf(int Seat) const
    {
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        return S.Live.bHasEye ? S.Live.Eye : Mech(Seat).Eye();
    }
    double EyeHeight(int Seat) const { return std::max(300., EyeOf(Seat).Z - Mech(Seat).Position.Z); }
    // Offset from the mech's feet to a mount's muzzle right now (the eye when the live muzzle is not available).
    FVec MuzzleOffset(int Seat, int Mount) const
    {
        FVec World;
        if (Geometry.Muzzle && Geometry.Muzzle(Seat, Mount, World)) return World - Mech(Seat).Position;
        return EyeOf(Seat) - Mech(Seat).Position;
    }

    // --- Partner lanes (team information) ----------------------------------------------------------------------------------------

    bool RadioReady(int Seat) const
    {
        const auto& S = Seats[static_cast<std::size_t>(Seat)];
        return Mech(Seat).ReactorOnline() && S.Live.bCanUseSensors && !S.Live.bStartupLocked &&
            Sim->TeamComms[static_cast<std::size_t>(S.Team & 1)] == CA::ECanyonComms::Callouts;
    }

    // Answer a published R designation, withdraw a lost positive, or name the visible contact nearest the reticle.
    int LaneToReport(int Seat, double Clock) const
    {
        const auto& Sender = Seats[static_cast<std::size_t>(Seat)];
        const auto& M = Mech(Seat);
        const auto& Old = Sender.SentLane;
        int Target = M.SharedSelection >= 0 ? M.SharedSelection : Sender.Ctx.AllyTgt;
        if (Target >= 0 && (Target >= static_cast<int>(Seats.size()) || !Counts(Seat, Mech(Target)))) Target = -1;
        if (Target < 0 && Old.Lane == 1 && Clock - Old.At < 2. * CA::FCanyonArenaSim::CalloutIntervalSec &&
            Counts(Seat, Mech(Old.Target)) && !M.EnemySeenDirect[Old.Target]) Target = Old.Target;
        if (Target < 0)
        {
            double Best = -2.;
            const FVec Look = CA::Direction(M.LegYaw + M.TorsoYaw, M.Pitch);
            for (const auto& Enemy : Sim->GetMechs())
            {
                if (!Counts(Seat, Enemy) || !M.EnemySeenDirect[Enemy.Index]) continue;
                const FVec To = M.DelayedEnemyPos[Enemy.Index] - M.Eye();
                const double Alignment = CA::Dot(Look, To) / std::max(1., CA::Length(To));
                if (Alignment > Best) { Target = Enemy.Index; Best = Alignment; }
            }
        }
        return Target;
    }

    // One paired call per voice interval. It can describe the speaker's movement and name one casualty or lane.
    // The speaker spends the slot even when the partner is offline. Only what the partner heard reaches its cockpit.
    void PublishPartnerCall(int Seat, double Clock)
    {
        auto& Sender = Seats[static_cast<std::size_t>(Seat)];
        constexpr double Interval = CA::FCanyonArenaSim::CalloutIntervalSec;
        if (Sender.Ctl == ECtl::Human || Sender.Ally < 0 || !RadioReady(Seat) ||
            Clock + 1.e-8 < Sender.SentIntent.At + Interval) return;
        const auto Plan = Sender.Ep.Option == EOption::Regroup || Sender.Ep.Option == EOption::Withdraw ?
            Sender.Ep.Option : EOption::None;
        const bool bMoving = Sender.Ep.Option != EOption::None && Sender.LastMotor == EMotor::Maneuver && !Sender.Ep.bReached;
        const bool bEndingMove = Sender.SentIntent.Plan != EOption::None || Sender.SentIntent.bMoving;
        const int Down = Clock - Sender.WitnessedAt <= 2. * Interval ? Sender.WitnessedTarget : -1;
        Sender.WitnessedTarget = -1;
        const int Target = Down < 0 ? LaneToReport(Seat, Clock) : -1;
        if (Target < 0 && Down < 0 && Plan == EOption::None && !bMoving && !bEndingMove) return;

        const auto& M = Mech(Seat);
        const int Lanes = Target >= 0 && M.EnemySeenDirect[Target] ? UsableLanes(Seat, M.Position, Target, FTuning::LaneReadyLead, true) : 0;
        if (Target >= 0) Sender.SentLane = {Target, Lanes > 0 ? 1 : 0, Clock};
        Sender.SentIntent = {Plan, bMoving, Clock};
        if (!RadioReady(Sender.Ally)) return;
        auto& Receiver = Seats[static_cast<std::size_t>(Sender.Ally)];
        Receiver.HeardIntent = Sender.SentIntent;
        if (Down >= 0) Receiver.KnownDown[static_cast<std::size_t>(Down)] = true;
        FJson Call("partner_call", TraceTime(Clock));
        Call.Int("seat", Seat).Int("recipient", Sender.Ally).Str("plan", OptionName(Plan)).Bool("moving", bMoving)
            .Int("down", Down).Int("lane_target", Target);
        Emit(Call);
        if (Target < 0) return;
        const bool bNewReceipt = Receiver.HeardLane.Target != Target || Receiver.HeardLane.Lane != Sender.SentLane.Lane;
        Receiver.HeardLane = Sender.SentLane;
        if (!bNewReceipt) return;
        FJson J("lane", TraceTime(Clock));
        J.Int("seat", Seat).Int("team", Sender.Team).Int("target", Target).Int("lane", Sender.SentLane.Lane).Int("lanes", Lanes)
            .Num("ready_in", Sender.Ctx.ReadyIn, 2).Bool("known", Knows(M, Target, Clock)).Int("recipient", Sender.Ally);
        Emit(J);
    }

    // 1 or 0 only while this cockpit retains the addressed message for the named target.
    int PartnerLane(int Seat, int Target, double Clock) const
    {
        const auto& S = Seats[static_cast<std::size_t>(Seat)];
        if (S.Ally < 0 || Target < 0 || Target >= static_cast<int>(Seats.size()) || !RadioReady(Seat)) return -1;
        if (PartnerKnownDown(Seat)) return 0;
        const auto& Call = S.HeardLane;
        if (Call.Target != Target || Clock - Call.At > FTuning::LaneStaleSec) return -1;
        return Call.Lane;
    }

    // Known enemies other than Target that, from where this pilot believes they stand, would see a head at Head (bit per seat).
    uint32_t ExposersAt(int Seat, FVec Head, int Target, double Clock) const
    {
        const CA::FCanyonMech& M = Mech(Seat);
        const double EyeH = EyeHeight(Seat);
        uint32_t Mask = 0;
        for (const auto& E : Sim->GetMechs())
        {
            if (!Counts(Seat, E) || E.Index == Target || E.Index >= 32 || !Knows(M, E.Index, Clock)) continue;
            if (Clear(M.DelayedEnemyPos[static_cast<std::size_t>(E.Index)] + FVec{0., 0., EyeH}, Head)) Mask |= 1u << E.Index;
        }
        return Mask;
    }

    // Support an exposed trade step may rely on: the wingmate reports a ready lane on the target (both on it), or on every enemy that
    // would see the stand point (they are covered). Returns the basis, or nullptr; Unknown tells "no report" from "reported absent".
    const char* SupportFor(int Seat, int Target, uint32_t Exposers, double Clock, bool& bUnknown) const
    {
        bUnknown = false;
        const int OnTarget = PartnerLane(Seat, Target, Clock);
        if (OnTarget == 1) return "shares_target";
        bUnknown |= OnTarget < 0;
        bool bAll = Exposers != 0;
        for (int E = 0; E < 32 && E < static_cast<int>(Seats.size()); ++E)
        {
            if (!(Exposers & (1u << E))) continue;
            const int Lane = PartnerLane(Seat, E, Clock);
            bUnknown |= Lane < 0;
            bAll &= Lane == 1;
        }
        return bAll ? "covers_exposer" : nullptr;
    }

    bool HasRecentIntent(int Seat) const
    {
        const auto& S = Seats[static_cast<std::size_t>(Seat)];
        return S.Ally >= 0 && RadioReady(Seat) &&
               LastClock - S.HeardIntent.At <= CA::FCanyonArenaSim::CalloutIntervalSec + FTuning::EvalPeriod;
    }

    // The wingmate is relocating: a bot running a maneuver that drives its walker and has not reached its point (heard on the radio),
    // or a wingmate it can locate now (radio, or in its cockpit view) moving faster than a jinking walker.
    bool AllyIsMover(int Seat) const
    {
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        if (S.Ally < 0 || PartnerKnownDown(Seat)) return false;
        if (S.bAllyInView && CA::Length2D(S.AllyVelocity) > FTuning::AnchorHeldSpeedCm) return true;
        return HasRecentIntent(Seat) && S.HeardIntent.bMoving;
    }

    // A held anchor: the wingmate lives and is not relocating.
    bool AnchorHeld(int Seat) const
    {
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        return S.Ally >= 0 && !PartnerKnownDown(Seat) && !AllyIsMover(Seat);
    }

    // A mobile skirmisher keeps its ordinary footwork under two personally visible sightlines,
    // unless its wingmate reports a held firing lane. The trade still owns the shot.
    bool BrakeAllowed(int Seat, int Target, uint32_t Exposers, double Clock) const
    {
        if (!Exposers) return true;
        const auto& M = Mech(Seat);
        if (!Seats[static_cast<std::size_t>(Seat)].bBaseRetreat)
        {
            const bool Mobile = M.Build.Role == CA::ETacticalRole::LightHarasser || M.Build.Role == CA::ETacticalRole::MediumSkirmisher;
            if (!Mobile || Sim->GetTeamSize() < 8 || Target < 0 || !M.EnemySeenDirect[Target]) return true;
            bool SecondInSight = false;
            for (int I = 0; I < static_cast<int>(Seats.size()); ++I)
                if ((Exposers & (1u << I)) && M.EnemySeenDirect[I]) { SecondInSight = true; break; }
            if (!SecondInSight) return true;
        }
        bool bUnknown = false;
        return AnchorHeld(Seat) && SupportFor(Seat, Target, Exposers, Clock, bUnknown) != nullptr;
    }

    // Standing at From, the wingmate is in this pilot's lane to Known (stacked): the lane passes it closer than the lane clearance
    // and it stands nearer the target.
    bool InWingLane(int Seat, FVec From, FVec Known) const
    {
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        if (S.Ally < 0 || PartnerKnownDown(Seat) || !S.bAllyKnown) return false;
        const FVec A = S.AllyPos;
        return SegmentDistance2D(A, From, Known) < FTuning::CrossLaneClearCm && CA::Length2D(A - Known) < CA::Length2D(From - Known);
    }

    // Seconds a pilot needs to bring its guns onto the target's believed position and release: the torso (and, past the torso limit,
    // the legs) turning together from a standstill, and the longest trigger charge among the fit's direct-fire mounts. The caller adds
    // the pilot's reaction time and a slack.
    void ShotTime(int Seat, int Target, double& TurnS, double& ChargeS) const
    {
        const CA::FCanyonMech& M = Mech(Seat);
        const double Need = CA::DeltaAngle(M.LegYaw, CA::YawOf(M.DelayedEnemyPos[static_cast<std::size_t>(Target)] - M.Position));
        const double Limit = std::max(1., static_cast<double>(M.YawAxis.TorsoLimit));
        const double TorsoRate = std::max(1., static_cast<double>(M.YawAxis.TorsoRate));
        const double LegRate = std::max(1., MechBot::Deg(M.Drive.Turn.At(0.)));
        const double TorsoGoal = std::clamp(Need, -Limit, Limit);
        const double TorsoS = std::abs(TorsoGoal - static_cast<double>(M.TorsoYaw)) / TorsoRate;
        const double LegS = std::max(0., std::abs(Need) - Limit) / LegRate;
        TurnS = std::max(TorsoS, LegS);
        ChargeS = 0.;
        const auto Online = M.OnlineMounts();
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto Weapon = M.Arsenal.MountedWeapon(Mount);
            if (!Weapon || !Online[static_cast<std::size_t>(Mount)] || TimberWolf::IsGuidedRack(Weapon)) continue;
            ChargeS = std::max(ChargeS, static_cast<double>(TimberWolf::WeaponDefinition(*Weapon).Projectile.Charge));
        }
    }

    // A claimed cover pocket is open when a known threat, from where this pilot believes it stands, would see a head there.
    bool PocketOpen(int Seat, FVec Pocket) const
    {
        const auto Threats = Sim->KnownThreats(Mech(Seat));
        const FVec Head = Pocket + FVec{0., 0., EyeHeight(Seat)};
        for (int K = 0; K < Threats.Count; ++K)
            if (Clear(Threats.Eye[static_cast<std::size_t>(K)], Head)) return true;
        return false;
    }

    bool Knows(const CA::FCanyonMech& M, int E, double Clock) const
    {
        const std::size_t J = static_cast<std::size_t>(E);
        return M.EnemySeenDirect[J] || M.EnemySpottedByAlly[J] || Clock - M.LastEnemySeenTime[J] < FTuning::KnownTrackSec;
    }
    // The living enemy this pilot knows of whose believed position is nearest Point.
    int NearestKnownEnemy(const CA::FCanyonMech& M, FVec Point, double Clock) const
    {
        int Best = -1;
        double BestD = 1.e18;
        for (const auto& E : Sim->GetMechs())
        {
            if (!Counts(M.Index, E) || !Knows(M, E.Index, Clock)) continue;
            const double D = CA::Length2D(M.DelayedEnemyPos[static_cast<std::size_t>(E.Index)] - Point);
            if (D < BestD) { BestD = D; Best = E.Index; }
        }
        return Best;
    }
    bool RecentlySawThreat(const CA::FCanyonMech& M, double Clock) const
    {
        for (const auto& E : Sim->GetMechs())
            if (Counts(M.Index, E) &&
                (M.EnemySeenDirect[static_cast<std::size_t>(E.Index)] || Clock - M.LastEnemySeenTime[static_cast<std::size_t>(E.Index)] < 1.5))
                return true;
        return false;
    }
    double AllyRangeM(int Seat) const
    {
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        if (S.Ally < 0 || PartnerKnownDown(Seat) || !S.bAllyKnown) return -1.;
        return CA::Length2D(S.AllyPos - Mech(Seat).Position) * 0.01;
    }

    // Direct-fire mounts of this fit that could shoot Target from Stand: online, loaded, not a guided rack, ready within ReadyLead
    // seconds, in reach, with a clear live muzzle lane (this mount's offset moved to Stand) to the target's believed centre that does
    // not pass the wingmate. bHere with a target in sight uses the walker's real muzzles against the visible body.
    int UsableLanes(int Seat, FVec Stand, int Target, double ReadyLead, bool bHere) const
    {
        const CA::FCanyonMech& M = Mech(Seat);
        if (Target < 0 || KnownDown(Seat, Target)) return 0;
        const std::size_t E = static_cast<std::size_t>(Target);
        const bool bVisible = bHere && M.EnemySeenDirect[E] && static_cast<bool>(Sim->LiveDirectFireLane);
        const FVec Aim = M.DelayedEnemyPos[E] + FVec{0., 0., 0.55 * EyeHeight(Seat)};
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        const bool bWing = S.Ally >= 0 && !PartnerKnownDown(Seat) && S.bAllyKnown; // where this pilot believes its wingmate stands
        const auto Online = M.OnlineMounts();
        int Count = 0;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto Weapon = M.Arsenal.MountedWeapon(Mount);
            if (!Weapon || !Online[static_cast<std::size_t>(Mount)] || TimberWolf::IsGuidedRack(Weapon)) continue;
            const auto Readout = M.Arsenal.Readout(Mount, true);
            if (Readout.State == TimberWolf::EMountState::Offline || Readout.Ammo == 0) continue;
            if (Readout.State != TimberWolf::EMountState::Ready &&
                M.Arsenal.Cycles[static_cast<std::size_t>(Mount)].ReadyAt - M.Arsenal.Time > ReadyLead)
                continue;
            const FVec From = Stand + MuzzleOffset(Seat, Mount);
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*Weapon)];
            if (CA::Length(Aim - From) * 0.01 > Spec.MaxMeters) continue;
            if (bWing && SegmentDistance2D(S.AllyPos, From, Aim) < FTuning::TradeAllyLaneCm &&
                CA::Length2D(S.AllyPos - From) < CA::Length2D(Aim - From))
                continue; // never fire past the wingmate
            const bool bLane = bVisible ? Sim->LiveDirectFireLane(Seat, Mount, Target) : Clear(From, Aim);
            Count += bLane ? 1 : 0;
        }
        return Count;
    }

    // --- What the pilot legally knows -------------------------------------------------------------------------------------------
    //
    // Enemies are read only through this pilot's own tracks (EnemySeenDirect, EnemySpottedByAlly, SensorContact, DelayedEnemyPos,
    // LastEnemySeenTime), their team, and the deaths it has learned of (LearnDeaths; the scoreboard alone never names one). Never an
    // enemy's true position, motion, heat, weapons, damage, aim or what it sees. Line of sight is static terrain (Clear ignores every
    // walker) from or to believed positions; the live per-muzzle lane to a target's real body is asked only while this pilot sees it.
    // Wingmate: alive or not (its own team's count), position and motion on the radio or in the cockpit view (KnowsAllyLocation, then
    // remembered for AllyFixSec), hull via KnownAllyHealth, its plans and lanes only on the radio.
    // tests/canyon_wingmate_knowledge_tests.cpp holds decisions fixed while the hidden enemy state changes; the Victor ridge-choice
    // inputs follow the same rules (tests/canyon_victor_ridge_choice_tests.cpp).

    void SampleWingmate(int Seat, double Clock)
    {
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        if (S.Ally < 0) return;
        const auto& M = Mech(Seat);
        const auto& Wing = Mech(S.Ally);
        const bool bPrevious = S.bAllyInView;
        const auto Fix = Sim->FriendlyFix(M, Wing);
        S.bAllyInView = Fix && Fix->bVisual && std::abs(Clock - Fix->At) < 1.e-6;
        if (Fix && Fix->At > S.AllyFixAt)
        {
            const double Dt = Fix->At - S.AllyFixAt;
            S.AllyVelocity = bPrevious && S.bAllyInView && Dt > 0. && Dt <= 2. * FTuning::EvalPeriod ?
                (Fix->Position - S.AllyPos) * (1. / Dt) : FVec{};
            S.AllyVelocity.Z = 0.;
            S.AllyPos = Fix->Position;
            S.AllyFixAt = Fix->At;
        }
        S.bAllyKnown = S.AllyFixAt >= 0. && Clock - S.AllyFixAt <= FTuning::AllyFixSec;
    }

    FContext ReadContext(int Seat, double Clock)
    {
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        const CA::FCanyonMech& M = Mech(Seat);
        SampleWingmate(Seat, Clock);
        LearnDeaths(Seat);
        FContext C;
        C.bOnline = M.ReactorOnline();
        C.bGrounded = M.bGrounded;
        C.bStartup = S.Live.bStartupLocked;
        C.Hull = M.Damage.GetStructureFraction(ERegion::Hull);
        C.Hp = TotalHp(M) / S.InitialHp;
        C.Heat = HeatOf(M);
        const auto Online = M.OnlineMounts();
        int Ready = 0;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto Weapon = M.Arsenal.MountedWeapon(Mount);
            if (!Weapon || !Online[static_cast<std::size_t>(Mount)]) continue;
            const auto Readout = M.Arsenal.Readout(Mount, true);
            if (Readout.State == TimberWolf::EMountState::Offline || Readout.Ammo == 0) continue;
            ++C.Loaded;
            const double In = Readout.State == TimberWolf::EMountState::Ready ? 0. :
                std::max(0., M.Arsenal.Cycles[static_cast<std::size_t>(Mount)].ReadyAt - M.Arsenal.Time);
            C.ReadyIn = C.ReadyIn < 0. ? In : std::min(C.ReadyIn, In);
            if (In <= 0.35)
            {
                ++Ready;
                const double Shot = TimberWolf::Weapons[static_cast<std::size_t>(*Weapon)].InstalledHeat();
                C.MinShotHeat = C.MinShotHeat < 0. ? Shot : std::min(C.MinShotHeat, Shot);
            }
        }
        C.Ready = C.Loaded > 0 ? static_cast<double>(Ready) / C.Loaded : 0.;
        C.Fuel = M.HasJumpJets() ? M.JetFuel : -1.;
        C.Spd = std::abs(M.Speed) * 0.01;
        C.EffM = M.ComputeLiveEffectiveRangeMeters();
        C.Tgt = M.SelectedEnemyIdx;
        C.Nav = M.NavigationContact;
        for (const auto& E : Sim->GetMechs())
        {
            if (!Counts(Seat, E)) continue;
            const std::size_t J = static_cast<std::size_t>(E.Index);
            C.Sees += M.EnemySeenDirect[J] ? 1 : 0;
            C.Spots += !M.EnemySeenDirect[J] && M.EnemySpottedByAlly[J] ? 1 : 0;
        }
        if (C.Nav >= 0 && Counts(Seat, Mech(C.Nav)))
        {
            const std::size_t J = static_cast<std::size_t>(C.Nav);
            C.TgtSeen = M.EnemySeenDirect[J] ? 1 : 0;
            C.TgtM = CA::Length2D(M.DelayedEnemyPos[J] - M.Position) * 0.01;
            C.TgtAge = std::max(0., Clock - M.LastEnemySeenTime[J]);
            if (C.TgtSeen) C.Lane = UsableLanes(Seat, M.Position, C.Nav, 1.e9, true) > 0 ? 1 : 0;
        }
        const CA::FCanyonSquadPicture Picture = Sim->SquadPicture(M, C.Nav);
        C.Threats = Picture.LocalThreats;
        C.Nearby = Picture.NearbyAllies;
        // Exposed: a known threat, looking from where this pilot believes it stands, has terrain line of sight to this pilot's eye.
        const auto Threats = Sim->KnownThreats(M);
        if (Threats.Count > 0)
        {
            const FVec Eye = EyeOf(Seat);
            C.Exposed = 0;
            for (int K = 0; K < Threats.Count && !C.Exposed; ++K)
                if (Clear(Threats.Eye[static_cast<std::size_t>(K)], Eye)) C.Exposed = 1;
        }

        C.Ally = S.Ally;
        if (S.Ally >= 0)
        {
            const CA::FCanyonMech& A = Mech(S.Ally);
            C.AllyH = Seats[static_cast<std::size_t>(S.Ally)].Ctl == ECtl::Human ? 1 : 0;
            C.AllyAlive = PartnerKnownDown(Seat) ? 0 : 1;
            if (C.AllyAlive)
            {
                // Its position: the radio, else its cockpit view, else where it was last seen (AllyFixSec); -1 unknown.
                C.AllyM = S.bAllyKnown ? CA::Length2D(S.AllyPos - M.Position) * 0.01 : -1.;
                // Damage samples come from integer overall integrity on the friendly HUD.
                if (const auto Shown = Sim->ReadAllyIntegrity(M, A))
                {
                    S.AllyHullKnown = *Shown;
                    S.AllyHull.emplace_back(Clock, *Shown);
                }
                C.AllyHull = S.AllyHullKnown >= 0. ? S.AllyHullKnown : .75;
                while (!S.AllyHull.empty() && Clock - S.AllyHull.front().first > 3.05) S.AllyHull.pop_front();
                double Peak = C.AllyHull;
                for (const auto& Sample : S.AllyHull) Peak = std::max(Peak, Sample.second);
                C.AllyDrop3 = std::max(0., Peak - C.AllyHull);
                // The wingmate's published R selection travels on the radio only.
                if (Sim->CommsOn(M.Team) && M.ReactorOnline() && A.SharedSelection >= 0 && !KnownDown(Seat, A.SharedSelection))
                {
                    C.AllyTgt = A.SharedSelection;
                    C.AllyTgtKnown = Knows(M, C.AllyTgt, Clock) ? 1 : 0;
                }
            }
            else S.AllyHull.clear();
        }

        C.AllyLane = C.Nav >= 0 ? PartnerLane(Seat, C.Nav, Clock) : -1;
        for (const auto& E : Sim->GetMechs())
        {
            if (!Counts(Seat, E)) continue;
            const std::size_t J = static_cast<std::size_t>(E.Index);
            const double Age = M.EnemySeenDirect[J] || M.EnemySpottedByAlly[J] ? 0. : Clock - M.LastEnemySeenTime[J];
            if (M.LastEnemySeenTime[J] > -50. || Age == 0.) C.QuietS = C.QuietS < 0. ? Age : std::min(C.QuietS, Age);
        }
        C.ClockLeft = Match.SecondsLeft;
        if (Match.Alive[0] >= 0 && Match.Alive[1] >= 0)
        {
            C.OwnAlive = Match.Alive[static_cast<std::size_t>(M.Team & 1)];
            C.EnemyAlive = Match.Alive[static_cast<std::size_t>((M.Team + 1) & 1)];
        }
        C.Stance = StanceFor(M.Team);
        return C;
    }

    // --- Eligibility and plans ----------------------------------------------------------------------------------------------------

    bool PlanRoute(int Seat, FVec Goal, std::vector<FVec>& Route, double MaxTravelCm = 1.e18)
    {
        const CA::FCanyonMech& M = Mech(Seat);
        const auto& Map = Sim->GetMap();
        if (Map.IsWalkLineClear(M.Position, Goal, 0.3 * Map.GridCellCm()))
        {
            Route.assign(1, Goal);
            return CA::Length2D(Goal - M.Position) <= MaxTravelCm;
        }
        if (!Navigator.FindRoute(Map, M.Position, Goal, Route) || Route.empty()) return false;
        if (CA::Length2D(Route.back() - Goal) > 1500.) return false; // FindRoute stopped at the nearest reachable cell instead
        return RouteLength(M.Position, Route) <= MaxTravelCm;
    }

    // A candidate goal near Want: live floor, walkable, route. Fills Plan.Goal and Plan.Route.
    bool AcceptGoal(int Seat, FVec Want, FPlan& Plan, double MaxTravelCm = 1.e18)
    {
        FVec Floor;
        if (!FloorAt(Want, Floor)) return false;
        std::vector<FVec> Route;
        if (!PlanRoute(Seat, Floor, Route, MaxTravelCm)) return false;
        Plan.Goal = Floor;
        Plan.Route = std::move(Route);
        return true;
    }

    // Shared gates: a pilot that cannot act, or is mid-air, starts nothing.
    static const char* CommonGate(const FContext& C)
    {
        if (!C.bOnline) return "offline";
        if (C.bStartup) return "startup";
        if (!C.bGrounded) return "airborne";
        return nullptr;
    }

    // The wingmate called that it is running A or B (heard on the radio only; without it a pilot cannot know its partner's plan).
    bool AllyRuns(int Seat, EOption A, EOption B = EOption::None) const
    {
        if (!HasRecentIntent(Seat)) return false;
        const EOption Running = Seats[static_cast<std::size_t>(Seat)].HeardIntent.Plan;
        return Running != EOption::None && (Running == A || Running == B);
    }

    static bool AllyFailing(const FContext& C)
    {
        return C.AllyAlive && C.AllyDrop3 >= FTuning::TradeAllyDrop && C.AllyM >= 0. && C.AllyM * 100. <= FTuning::TradeAllyRangeCm;
    }

    void CheckRegroup(int Seat, const FContext& C, FPlan& P, double Clock)
    {
        const CA::FCanyonMech& M = Mech(Seat);
        if (const char* Gate = CommonGate(C)) { P.Status = Gate; return; }
        if (C.Ally < 0 || !C.AllyAlive) { P.Status = "no_ally"; return; }
        if (C.Stance == EStance::Trail) { P.Status = "late_trail"; return; } // behind late: fight where it stands
        if (C.AllyM < 0.) { P.Status = "ally_unknown"; return; }             // radio off and not seen lately
        if (C.AllyM * 100. <= FTuning::RegroupStartCm) { P.Status = "close"; return; }
        if (C.Hull < FTuning::RegroupMinHull) { P.Status = "hull"; return; }
        if (C.TgtSeen && C.TgtM >= 0. && C.TgtM <= 1.2 * C.EffM && C.Heat < 0.8 && C.AllyDrop3 < FTuning::CoolHelpDrop)
        {
            P.Status = "engaged";
            return;
        }
        if (AllyRuns(Seat, EOption::Regroup, EOption::Withdraw)) { P.Status = "ally_moving"; return; }
        const FVec AllyPos = Seats[static_cast<std::size_t>(Seat)].AllyPos;
        const int Threat = NearestKnownEnemy(M, AllyPos, Clock);
        const FVec Away = Threat >= 0 ? Unit2D(AllyPos - M.DelayedEnemyPos[static_cast<std::size_t>(Threat)], Unit2D(M.Position - AllyPos))
                                      : Unit2D(M.Position - AllyPos);
        // Off the wingmate's shoulder, on the side nearer this pilot, so neither stands in the other's lane.
        const FVec ToMe = Unit2D(M.Position - AllyPos);
        const double Side = CA::Dot(Rotate2D(Away, 70.), ToMe) >= CA::Dot(Rotate2D(Away, -70.), ToMe) ? 1. : -1.;
        for (const double Turn : {70. * Side, -70. * Side, 0.})
        {
            if (AcceptGoal(Seat, AllyPos + Rotate2D(Away, Turn) * FTuning::RegroupSlotCm, P))
            {
                P.Status = "ok";
                P.Why = Threat >= 0 ? "separated_threat" : "separated";
                return;
            }
        }
        P.Status = "no_route";
    }

    // Near crossfire on the wingmate's published target: when this pilot has no view of it, or its lane is stacked behind the
    // wingmate, the nearest reachable point (rings 12-40 m, sideways away from the wingmate first) that opens a view with a lane clear
    // of the wingmate without narrowing the angle off the wingmate's line. A point another known enemy would also see needs a held
    // anchor with a fresh reported lane. Never while the wingmate is itself relocating. Rejections are counted per reason.
    void CheckCrossfire(int Seat, const FContext& C, FPlan& P, double Clock)
    {
        const CA::FCanyonMech& M = Mech(Seat);
        if (const char* Gate = CommonGate(C)) { P.Status = Gate; return; }
        if (C.Ally < 0 || !C.AllyAlive) { P.Status = "no_ally"; return; }
        if (!Sim->CommsOn(M.Team)) { P.Status = "no_radio"; return; }
        if (C.AllyTgt < 0) { P.Status = "no_ally_target"; return; }
        if (!C.AllyTgtKnown) { P.Status = "unknown_target"; return; }
        if (C.Loaded <= 0) { P.Status = "no_weapons"; return; }
        if (C.Hull < FTuning::CrossMinHull) { P.Status = "hull"; return; }
        if (C.Heat > FTuning::CrossMaxHeat) { P.Status = "hot"; return; }
        if (C.Ready < FTuning::CrossMinReady) { P.Status = "not_ready"; return; }
        if (C.AllyM < 0.) { P.Status = "ally_unknown"; return; }
        const FVec AllyPos = Seats[static_cast<std::size_t>(Seat)].AllyPos;
        const int Target = C.AllyTgt;
        const std::size_t E = static_cast<std::size_t>(Target);
        const FVec Known = M.DelayedEnemyPos[E];
        const bool bSeen = M.EnemySeenDirect[E];
        const bool bStacked = InWingLane(Seat, M.Position, Known);
        if (bSeen && !bStacked) { P.Status = "has_angle"; return; }
        if (AllyIsMover(Seat)) { P.Status = "ally_moving"; return; } // one mover at a time
        const double AllyAngle = CA::YawOf(AllyPos - Known);
        const double Sep0 = std::abs(CA::DeltaAngle(CA::YawOf(M.Position - Known), AllyAngle));
        const double EyeH = EyeHeight(Seat);
        const FVec Chest = Known + FVec{0., 0., 0.75 * EyeH};
        const auto& Map = Sim->GetMap();
        const double ToTarget = CA::YawOf(Known - M.Position);
        // Away from the wingmate: the side of this pilot's line to the target opposite the wingmate.
        const FVec Line = Unit2D(Known - M.Position);
        const FVec ToAlly = AllyPos - M.Position;
        const double Away = (Line.X * ToAlly.Y - Line.Y * ToAlly.X) > 0. ? -1. : 1.; // +90 is to the left of the line
        P.bSearched = true;
        P.Sep0 = Sep0;
        P.Target = Target;
        P.AllyLane = PartnerLane(Seat, Target, Clock);
        const auto Reject = [&P](EXfReject Why) { ++P.Rej[static_cast<std::size_t>(Why)]; };
        for (const double Reach : {1200., 2000., 3000., 4000.})
            for (const double Turn : {90., 60., 120., 30., -90., -60., -120., -30.})
            {
                const FVec Want = M.Position + CA::Direction(ToTarget + Away * Turn, 0.) * Reach;
                FVec Floor;
                if (!Map.IsWalkable(Want.X, Want.Y) || !Map.IsWalkLineClear(M.Position, Want, 230.) || !FloorAt(Want, Floor))
                {
                    Reject(EXfReject::Blocked);
                    continue;
                }
                if (CA::Length2D(Floor - AllyPos) < FTuning::CrossAllyMinCm) { Reject(EXfReject::Crowd); continue; }
                if (!Sim->HasLoadedWeapon(M, CA::Length(Chest - (Floor + FVec{0., 0., EyeH})))) { Reject(EXfReject::OutOfReach); continue; }
                if (InWingLane(Seat, Floor, Known)) { Reject(EXfReject::PastAlly); continue; }
                const double Sep1 = std::abs(CA::DeltaAngle(CA::YawOf(Floor - Known), AllyAngle));
                if (Sep1 + FTuning::CrossGainSlackDeg < Sep0) { Reject(EXfReject::NoGain); continue; }
                if (!Clear(Floor + FVec{0., 0., EyeH}, Chest)) { Reject(EXfReject::NoView); continue; }
                const uint32_t Exposers = ExposersAt(Seat, Floor + FVec{0., 0., EyeH}, Target, Clock);
                const char* Support = "none_needed";
                if (Exposers)
                {
                    if (!AnchorHeld(Seat)) { Reject(EXfReject::AnchorMoving); continue; }
                    bool bUnknown = false;
                    Support = SupportFor(Seat, Target, Exposers, Clock, bUnknown);
                    if (!Support) { Reject(bUnknown ? EXfReject::SupportUnknown : EXfReject::Unsupported); continue; }
                }
                P.Status = "ok";
                P.Why = bSeen ? "stacked" : "no_sight";
                P.Goal = Floor;
                P.Route.assign(1, Floor);
                P.Support = Support;
                P.Exposers = Exposers;
                P.Sep1 = Sep1;
                P.StepYaw = ToTarget + Away * Turn;
                P.StepReachCm = Reach;
                return;
            }
        P.Status = "no_angle";
    }

    void CheckRidge(int Seat, const FContext& C, FPlan& P, double Clock)
    {
        if (!Controls(Seat) || !Geometry.FindRidge) { P.Status = "off"; return; }
        if (Active(Seat) == EOption::RidgeVolley) { P.Status = "committed"; return; }
        if (const char* Gate = CommonGate(C)) { P.Status = Gate; return; }
        const auto& M = Mech(Seat);
        const int E = C.Tgt >= 0 ? C.Tgt : C.Nav;
        if (E < 0 || Clock - M.LastEnemySeenTime[E] > 6.) { P.Status = "no_track"; return; }
        if (AllyFailing(C)) { P.Status = "ally_failing"; return; }
        if (!M.HasJumpJets() || C.Fuel < .3) { P.Status = "fuel"; return; }
        const auto V = FPrecisionVolley::Read(M, CA::Length(M.DelayedEnemyPos[E] - M.Position) * .01);
        if (!V.Paired()) { P.Status = "no_pair"; return; }
        FRidgeSite Site;
        if (!Geometry.FindRidge(Seat, E, Site)) { P.Status = "no_ridge"; return; }
        P.Status = "ok"; P.Why = "covered_salvo"; P.Target = E;
        P.Rise = Site.Rise; P.Goal = Site.Floor; P.Route.assign(1, Site.Floor);
    }

    void CheckCoolCover(int Seat, FContext& C, FPlan& P)
    {
        const CA::FCanyonMech& M = Mech(Seat);
        if (const char* Gate = CommonGate(C)) { P.Status = Gate; return; }
        const double StartHeat = C.Stance == EStance::Lead ? FTuning::CoolLeadHeat :
                                 C.Stance == EStance::Trail ? FTuning::CoolTrailHeat : FTuning::CoolStartHeat;
        const bool bHot = C.Heat >= StartHeat;
        const bool bCycling = C.Stance != EStance::Trail && C.Loaded > 0 && C.Heat >= FTuning::CoolCyclingHeat &&
                              C.Ready < FTuning::CoolCyclingReady;
        if (!bHot && !bCycling) { P.Status = "cool"; return; }
        if (C.Exposed < 0) { P.Status = "no_threat"; return; }
        if (C.Exposed == 0) { P.Status = "covered"; return; }
        const auto Threats = Sim->KnownThreats(M);
        const auto& Map = Sim->GetMap();
        const double EyeH = EyeHeight(Seat);
        const double Away = CA::YawOf(M.Position - Threats.Eye[0]);
        for (const double Reach : {1500., 2500., 4000., 6000.})
        {
            double BestScore = 1.e18;
            FVec BestFloor{};
            for (int K = 0; K < 12; ++K)
            {
                const double Turn = K <= 6 ? K * 30. : (12 - K) * 30.;
                const FVec Want = M.Position + CA::Direction(Away + K * 30., 0.) * Reach;
                if (!Map.IsWalkable(Want.X, Want.Y) || !Map.IsWalkLineClear(M.Position, Want, 230.)) continue;
                FVec Floor;
                if (!FloorAt(Want, Floor)) continue;
                const FVec Head = Floor + FVec{0., 0., EyeH};
                bool bExposed = false;
                for (int T = 0; T < Threats.Count && !bExposed; ++T) bExposed = Clear(Threats.Eye[static_cast<std::size_t>(T)], Head);
                if (bExposed) continue;
                const double Score = 6. * Turn + Reach * 0.01;
                if (Score < BestScore) { BestScore = Score; BestFloor = Floor; }
            }
            if (BestScore < 1.e17)
            {
                P.Status = "ok";
                P.Why = bHot ? "hot" : "cycling";
                P.Goal = BestFloor;
                P.Route.assign(1, BestFloor);
                C.CoverM = CA::Length2D(BestFloor - M.Position) * 0.01;
                return;
            }
        }
        P.Status = "no_cover";
    }

    void CheckWithdraw(int Seat, const FContext& C, FPlan& P, double Clock)
    {
        const CA::FCanyonMech& M = Mech(Seat);
        if (const char* Gate = CommonGate(C)) { P.Status = Gate; return; }
        if (C.Ally < 0 || !C.AllyAlive) { P.Status = "no_ally"; return; }
        const bool bHurt = C.Hull <= (C.Stance == EStance::Lead ? FTuning::WithdrawLeadHull : FTuning::WithdrawHull);
        const bool bOutmatched = C.Threats >= 2 && C.Nearby == 0;
        if (!bHurt && !bOutmatched) { P.Status = "healthy"; return; }
        if (NearestKnownEnemy(M, M.Position, Clock) < 0) { P.Status = "no_threat"; return; } // a fighting withdrawal needs something to withdraw from
        if (C.Stance == EStance::Trail && !bHurt) { P.Status = "late_trail"; return; }
        if (C.AllyM < 0.) { P.Status = "ally_unknown"; return; }
        if (C.AllyM * 100. <= FTuning::WithdrawStartCm) { P.Status = "close"; return; }
        if (AllyRuns(Seat, EOption::Withdraw, EOption::Regroup)) { P.Status = "ally_moving"; return; }
        const FVec AllyPos = Seats[static_cast<std::size_t>(Seat)].AllyPos;
        const int Threat = NearestKnownEnemy(M, M.Position, Clock);
        const FVec Behind = Threat >= 0 ? Unit2D(AllyPos - M.DelayedEnemyPos[static_cast<std::size_t>(Threat)], Unit2D(AllyPos - M.Position))
                                        : Unit2D(AllyPos - M.Position);
        for (const double Turn : {0., 40., -40.})
            if (AcceptGoal(Seat, AllyPos + Rotate2D(Behind, Turn) * FTuning::WithdrawBehindCm, P))
            {
                P.Status = "ok";
                P.Why = bHurt ? "hull" : "outmatched";
                return;
            }
        P.Status = "no_route";
    }

    // The ordinary exchange. Own target: the contact the command layer is shooting, else a fresh navigation contact. Stand point: here
    // when a lane exists now, else the nearest 8-25 m step (sideways first) with one.
    void CheckTrade(int Seat, const FContext& C, FPlan& P, double Clock)
    {
        const CA::FCanyonMech& M = Mech(Seat);
        if (const char* Gate = CommonGate(C)) { P.Status = Gate; return; }
        int Target = -1;
        if (M.SelectedEnemyIdx >= 0 && !KnownDown(Seat, M.SelectedEnemyIdx) && M.EnemySeenDirect[static_cast<std::size_t>(M.SelectedEnemyIdx)])
            Target = M.SelectedEnemyIdx;
        else if (C.Nav >= 0 && Counts(Seat, Mech(C.Nav)) &&
                 Clock - M.LastEnemySeenTime[static_cast<std::size_t>(C.Nav)] <= FTuning::TradeTrackSec)
            Target = C.Nav;
        if (Target < 0) { P.Status = "no_target"; return; }
        if (C.Loaded <= 0) { P.Status = "no_weapons"; return; }
        if (C.Stance == EStance::Lead && C.Hull < FTuning::TradeLeadHull) { P.Status = "preserve"; return; }
        const bool bTrail = C.Stance == EStance::Trail;
        const double Lead = bTrail ? FTuning::TradeTrailReadyIn : FTuning::TradeReadyIn;
        if (C.ReadyIn < 0. || C.ReadyIn > Lead) { P.Status = "recycling"; return; }
        const double Cap = bTrail ? FTuning::TradeTrailHeatCap : FTuning::TradeHeatCap;
        if (C.Heat >= Cap || (C.MinShotHeat >= 0. && C.Heat + C.MinShotHeat / std::max(1., M.HeatSinks().Capacity) > Cap))
        {
            P.Status = "thermal";
            return;
        }
        if (AllyFailing(C)) { P.Status = "ally_failing"; return; }
        P.Target = Target;
        P.AllyLane = PartnerLane(Seat, Target, Clock);
        const int Here = UsableLanes(Seat, M.Position, Target, Lead, true);
        if (Here > 0)
        {
            P.Status = "ok";
            P.Why = "in_place";
            P.bInPlace = true;
            P.Lanes = Here;
            P.Goal = M.Position;
            P.Route.assign(1, M.Position);
            P.Exposers = ExposersAt(Seat, EyeOf(Seat), Target, Clock); // standing here is not a new exposure, so it never blocks the trade
            P.bBrake = BrakeAllowed(Seat, Target, P.Exposers, Clock);   // ... but it decides whether the trade may stand still here
            return;
        }
        const auto& Map = Sim->GetMap();
        const double Bearing = CA::YawOf(M.DelayedEnemyPos[static_cast<std::size_t>(Target)] - M.Position);
        bool bExposedOnly = false, bSupportUnknown = false, bSupportAbsent = false, bAnchorMoving = false;
        for (const double Reach : {800., 1500., 2500.})
            for (const double Turn : {90., -90., 45., -45., 135., -135., 180., 0.})
            {
                const FVec Want = M.Position + CA::Direction(Bearing + Turn, 0.) * Reach;
                if (!Map.IsWalkable(Want.X, Want.Y) || !Map.IsWalkLineClear(M.Position, Want, 230.)) continue;
                FVec Floor;
                if (!FloorAt(Want, Floor)) continue;
                const int Lanes = UsableLanes(Seat, Floor, Target, Lead, false);
                if (Lanes <= 0) continue;
                // A point another known enemy would also see is an exposed step: only with the wingmate's reported support.
                const uint32_t Exposers = ExposersAt(Seat, Floor + FVec{0., 0., EyeHeight(Seat)}, Target, Clock);
                const char* Support = "none_needed";
                if (Exposers)
                {
                    if (!AnchorHeld(Seat))
                    {
                        bExposedOnly = true;
                        bAnchorMoving = true;
                        continue;
                    }
                    bool bUnknown = false;
                    Support = SupportFor(Seat, Target, Exposers, Clock, bUnknown);
                    if (!Support)
                    {
                        bExposedOnly = true;
                        bSupportUnknown |= bUnknown;
                        bSupportAbsent |= !bUnknown;
                        continue;
                    }
                }
                P.Status = "ok";
                P.Why = "step";
                P.Lanes = Lanes;
                P.Goal = Floor;
                P.Route.assign(1, Floor);
                P.Support = Support;
                P.Exposers = Exposers;
                P.StepYaw = Bearing + Turn;
                P.StepReachCm = Reach;
                return;
            }
        P.Status = !bExposedOnly ? "no_lane" : bSupportUnknown ? "support_unknown" : bSupportAbsent || !bAnchorMoving ? "no_support" : "anchor_moving";
    }

    // The wingmate shows contact on the radio: a published R selection, or a fresh reported ready lane on any living enemy.
    bool PartnerHasContact(int Seat, const FContext& C, double Clock) const
    {
        if (C.AllyTgt >= 0) return true;
        for (const auto& E : Sim->GetMechs())
            if (Counts(Seat, E) && PartnerLane(Seat, E.Index, Clock) == 1) return true;
        return false;
    }

    // Late numbers-lead hold. Public evidence only: the scoreboard (clock, living mechs), this pilot's own tracks (which include its
    // wingmate's callouts and spots), and the wingmate's radio (selection, lane reports). A human wingmate is always the anchor and is
    // never commanded; between two bots the more damaged one anchors (ties: the lower seat).
    void CheckLateHold(int Seat, const FContext& C, FPlan& P)
    {
        const CA::FCanyonMech& M = Mech(Seat);
        if (const char* Gate = CommonGate(C)) { P.Status = Gate; return; }
        if (C.Ally < 0 || !C.AllyAlive) { P.Status = "no_ally"; return; }
        if (C.ClockLeft < 0. || C.OwnAlive < 0 || C.EnemyAlive < 0) { P.Status = "no_score"; return; }
        if (C.ClockLeft > FTuning::LateHoldSec) { P.Status = "early"; return; }
        if (C.OwnAlive <= C.EnemyAlive) { P.Status = "not_leading"; return; } // tied or behind: keep searching
        if (!Sim->CommsOn(M.Team)) { P.Status = "no_radio"; return; }        // no way to hear the wingmate's contact
        if (C.QuietS >= 0. && C.QuietS < FTuning::LateQuietSec) { P.Status = "contact"; return; }
        if (PartnerHasContact(Seat, C, LastClock)) { P.Status = "partner_contact"; return; }
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        const bool bHumanAnchor = Seats[static_cast<std::size_t>(S.Ally)].Ctl == ECtl::Human;
        const double OwnIntegrity = .01 * std::nearbyint(M.Damage.GetIntegrityPercent());
        const auto& Ally = Mech(S.Ally);
        const bool bMutualPanel = Sim->InLancePanel(M, Ally) && Sim->InLancePanel(Ally, M);
        const bool bSelfAnchor = !bHumanAnchor && (bMutualPanel && std::abs(OwnIntegrity - C.AllyHull) > FTuning::LateAnchorHullGap ?
            OwnIntegrity < C.AllyHull : Seat < S.Ally);
        P.AnchorSeat = bSelfAnchor ? Seat : S.Ally;
        if (!bSelfAnchor && C.AllyM < 0.) { P.Status = "ally_unknown"; return; }
        if (bSelfAnchor || C.AllyM * 100. <= FTuning::LateAtSlotCm)
        {
            P.Status = "ok";
            P.Role = bSelfAnchor ? "anchor" : "returner";
            P.Why = bSelfAnchor ? "late_lead_anchor" : "late_lead_at_slot";
            P.Goal = M.Position;
            P.Route.assign(1, M.Position);
            return;
        }
        if (C.AllyM * 100. > FTuning::LateMaxRegroupCm) { P.Status = "too_far"; return; }
        if (!AcceptGoal(Seat, S.AllyPos + Unit2D(M.Position - S.AllyPos) * FTuning::LateSlotCm, P, 1.5 * FTuning::LateMaxRegroupCm))
        {
            P.Status = "no_route";
            return;
        }
        P.Status = "ok";
        P.Role = "returner";
        P.Why = bHumanAnchor ? "late_lead_return_to_human" : "late_lead_return";
    }

    // --- Episodes -----------------------------------------------------------------------------------------------------------------

    FSnapshot Snapshot() const
    {
        FSnapshot S;
        const auto& Mechs = Sim->GetMechs();
        for (std::size_t I = 0; I < Mechs.size() && I < S.Hp.size(); ++I)
        {
            S.Hp[I] = TotalHp(Mechs[I]);
            S.Alive[I] = Mechs[I].Alive();
            S.Dealt[I] = I < Dealt.size() ? Dealt[I] : 0.;
        }
        return S;
    }

    FHorizon Measure(int Seat, const FSnapshot& S0) const
    {
        FHorizon H;
        const FSnapshot S1 = Snapshot();
        const auto& Mechs = Sim->GetMechs();
        const int Team = Mechs[static_cast<std::size_t>(Seat)].Team;
        const int Ally = Seats[static_cast<std::size_t>(Seat)].Ally;
        const std::size_t Me = static_cast<std::size_t>(Seat);
        H.HpLost = std::max(0., S0.Hp[Me] - S1.Hp[Me]);
        H.Died = S0.Alive[Me] && !S1.Alive[Me] ? 1 : 0;
        H.Dealt = std::max(0., S1.Dealt[Me] - S0.Dealt[Me]);
        if (Ally >= 0)
        {
            const std::size_t A = static_cast<std::size_t>(Ally);
            H.AllyHpLost = std::max(0., S0.Hp[A] - S1.Hp[A]);
            H.AllyDied = S0.Alive[A] && !S1.Alive[A] ? 1 : 0;
        }
        for (std::size_t J = 0; J < Mechs.size(); ++J)
        {
            if (Mechs[J].Team == Team) continue;
            H.EnemyHpLost += std::max(0., S0.Hp[J] - S1.Hp[J]);
            H.EnemyDown += S0.Alive[J] && !S1.Alive[J] ? 1 : 0;
        }
        return H;
    }

    static void WriteRejects(FJson& J, const char* Key, const std::array<uint16_t, kXfRejectCount>& Rej)
    {
        J.Obj(Key);
        for (int K = 0; K < kXfRejectCount; ++K)
            if (Rej[static_cast<std::size_t>(K)]) J.Int(XfRejectName(static_cast<EXfReject>(K)), Rej[static_cast<std::size_t>(K)]);
        J.Close();
    }

    static void WriteSeats(FJson& J, const char* Key, uint32_t Mask)
    {
        J.Arr(Key);
        for (int E = 0; E < 32; ++E)
            if (Mask & (1u << E)) J.ItemInt(E);
        J.Close();
    }

    static void WriteHorizon(FJson& J, const char* Key, const FHorizon& H)
    {
        J.Obj(Key).Num("hp_lost", H.HpLost, 1).Num("ally_hp_lost", H.AllyHpLost, 1).Num("enemy_hp_lost", H.EnemyHpLost, 1)
            .Num("dealt", H.Dealt, 1).Int("died", H.Died).Int("ally_died", H.AllyDied).Int("enemy_down", H.EnemyDown).Close();
    }

    // The target choice (as given, then 0..3) under which the command layer resolves to Target, or -1 when none does.
    // --- Victor ridge choice ----------------------------------------------------------------------------------------------------

    // A jump-capable fit with a Gauss and at least two PPCs mounted (the Victor Dragon Slayer the selector was trained on).
    static bool VictorFit(const CA::FCanyonMech& M)
    {
        if (!M.HasJumpJets()) return false;
        int Gauss = 0, Ppc = 0;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
            if (const auto W = M.Arsenal.MountedWeapon(Mount))
            {
                const auto& Def = TimberWolf::WeaponDefinition(*W);
                Gauss += Def.Projectile.Charge > 0. ? 1 : 0;
                Ppc += Def.IsPPC() ? 1 : 0;
            }
        return Gauss >= 1 && Ppc >= 2;
    }

    // The wingmate holds a firing position when this cockpit heard a ready lane and has no report or observation of a withdrawal.
    double VictorWingCover(int Seat, int Target, double Clock) const
    {
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        if (S.Ally < 0 || PartnerKnownDown(Seat) || Target < 0) return 0.;
        if (AllyIsMover(Seat) || AllyRuns(Seat, EOption::Withdraw, EOption::Regroup)) return 0.;
        return PartnerLane(Seat, Target, Clock) == 1 ? 1. : 0.;
    }

    struct FVictorGate
    {
        bool bFit = false, bTrack = false, bEyeCovered = false, bSeen = false;
        int GroundLanes = 0, Exposed = -1;
        double SiteM = -1.;
        bool Covered() const { return bFit && bTrack && bEyeCovered && !bSeen && GroundLanes == 0 && Exposed != 1; }
    };

    // The selector's inputs from this pilot's own knowledge, as in training (tools/mech-ai/victor_ridge_trials.cpp): its report on
    // Target, its own arsenal, heat and fuel, the static terrain between its muzzles and the reported point, and the radio. Returns
    // whether this is a covered start: the report cannot see its eye, no precision muzzle has a lane from here, it does not see the
    // target, and no known threat sees it.
    bool VictorInputs(int Seat, int Target, double Clock, CanyonVictorRidgeChoice::FFeatures& F, FVictorGate& G) const
    {
        namespace VR = CanyonVictorRidgeChoice;
        const CA::FCanyonMech& M = Mech(Seat);
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        G.bFit = VictorFit(M);
        G.bTrack = Target >= 0 && Target < static_cast<int>(Seats.size()) && Mech(Target).Team != M.Team && !KnownDown(Seat, Target) &&
                   Knows(M, Target, Clock);
        G.Exposed = S.Ctx.Exposed;
        G.SiteM = CA::Length2D(S.Ep.Goal - M.Position) * 0.01;
        if (!G.bFit || !G.bTrack) return false;
        const std::size_t J = static_cast<std::size_t>(Target);
        const FVec Report = M.DelayedEnemyPos[J];
        const FVec Known = CA::FCanyonPoptartAssist::KnownTargetPoint(*Sim, M, Target);
        const FVec Eye = EyeOf(Seat);
        G.bSeen = M.EnemySeenDirect[J];
        G.bEyeCovered = !Clear(Report + FVec{0., 0., EyeHeight(Seat)}, Eye);
        uint64_t Prec = 0;
        double ReadyIn = 0.;
        const auto Online = M.OnlineMounts();
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto W = M.Arsenal.MountedWeapon(Mount);
            if (!W || !Online[static_cast<std::size_t>(Mount)]) continue;
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            if (!Def.IsPPC() && Def.Projectile.Charge <= 0.) continue;
            Prec |= uint64_t{1} << Mount;
            ReadyIn = std::max(ReadyIn, M.Arsenal.Cycles[static_cast<std::size_t>(Mount)].ReadyAt - M.Arsenal.Time);
        }
        const auto Lanes = [&](FVec Stand, double Rise, int& Total)
        {
            int Clear_ = 0;
            Total = 0;
            for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
                if (Prec & (uint64_t{1} << Mount))
                {
                    ++Total;
                    Clear_ += Clear(Stand + MuzzleOffset(Seat, Mount) + FVec{0., 0., Rise}, Known) ? 1 : 0;
                }
            return Clear_;
        };
        int Total = 0;
        G.GroundLanes = Lanes(M.Position, 0., Total);
        double Rise = -1.;
        for (double R = 0.; R <= FTuning::VictorRiseCeilingCm + 1. && Rise < 0.; R += FTuning::VictorRiseStepCm)
            if (Total > 0 && Lanes(M.Position, R, Total) == Total) Rise = R * 0.01;
        double Step = -1.;
        const auto& Map = Sim->GetMap();
        const double Bearing = CA::YawOf(Report - M.Position);
        for (double D = FTuning::VictorMinStepCm; D <= FTuning::VictorMaxStepCm + 1. && Step < 0.; D += 200.)
            for (const double Off : {0., 15., -15., 30., -30., 45., -45., 60., -60.})
            {
                const FVec Want = M.Position + CA::Direction(Bearing + Off, 0.) * D;
                FVec Floor;
                if (!Map.IsWalkable(Want.X, Want.Y) || !FloorAt(Want, Floor) || !Map.IsWalkLineClear(M.Position, Floor, 230.)) continue;
                int Unused = 0;
                if (Lanes(Floor, 0., Unused) > 0) { Step = D * 0.01; break; }
            }
        F.X[VR::TrackAge] = std::max(0., Clock - M.LastEnemySeenTime[J]);
        F.X[VR::WingCover] = VictorWingCover(Seat, Target, Clock);
        F.X[VR::ReadyIn] = std::max(0., ReadyIn);
        F.X[VR::RangeM] = CA::Length(Report - Eye) * 0.01;
        F.X[VR::RiseM] = Rise;
        F.X[VR::TradeStepM] = Step;
        F.X[VR::GroundLaneMounts] = G.GroundLanes;
        F.X[VR::Heat] = HeatOf(M);
        F.X[VR::Fuel] = M.JetFuel;
        return G.Covered();
    }

    void WriteVictorChoice(int Seat, double Clock, int RidgeEp, int Decision, int Target, const char* Action, const char* Applied,
                           const char* Reason, const CanyonVictorRidgeChoice::FDecision& D, bool bPeekOk, bool bTradeOk,
                           const CanyonVictorRidgeChoice::FFeatures& F, const FVictorGate& G)
    {
        namespace VR = CanyonVictorRidgeChoice;
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        FJson J("victor_choice", TraceTime(Clock));
        J.Int("seat", Seat).Int("team", S.Team).Int("ep", RidgeEp).Int("dec", Decision).Int("target", Target).Str("action", Action)
            .Str("applied", Applied).Str("reason", Reason).Num("peek_gain", D.PeekGain, 3).Num("trade_gain", D.TradeGain, 3)
            .Num("min_gain", VR::kMinimumGain, 1).Bool("peek_ok", bPeekOk).Bool("trade_ok", bTradeOk).Str("policy", VR::kPolicyId);
        for (int K = 0; K < VR::FeatureCount; ++K) J.Num(VR::kFeatureNames[static_cast<std::size_t>(K)], F.X[static_cast<std::size_t>(K)], 3);
        J.Int("wing_lane", PartnerLane(Seat, Target, Clock)).Bool("eye_covered", G.bEyeCovered).Int("ground_lanes", G.GroundLanes).Int("exposed", G.Exposed).Bool("seen", G.bSeen)
            .Num("site_m", G.SiteM, 2).Num("hold_spent_s", S.HoldSpent, 2);
        Emit(J);
    }

    // At a reached ridge site: decide, log the decision, and apply it. Returns true when the seat left its ridge volley.
    bool ConsultVictor(int Seat, double Clock, CA::FTacticalAction* Act, int Decision, EOption& Started)
    {
        namespace VR = CanyonVictorRidgeChoice;
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        const CA::FCanyonMech& M = Mech(Seat);
        const int Target = S.Ep.Target, RidgeEp = S.Ep.Id;
        VR::FFeatures F;
        FVictorGate G;
        const bool bCovered = bVictorRidgeChoice && VictorInputs(Seat, Target, Clock, F, G);
        S.Ep.bChoiceMade = true;
        if (!bCovered)
        {
            // Not a covered start (or the selector was switched off meanwhile): the verified volley proceeds as it would without it.
            VR::FDecision None;
            None.PeekGain = None.TradeGain = 0.;
            WriteVictorChoice(Seat, Clock, RidgeEp, Decision, Target, "none", "peek",
                              !bVictorRidgeChoice ? "off" : !G.bFit ? "fit" : !G.bTrack ? "no_track" : G.bSeen ? "in_sight" :
                              G.GroundLanes > 0 ? "ground_lane" : G.Exposed == 1 ? "exposed" : "eye_visible", None, true, false, F, G);
            return false;
        }
        if (CA::Length2D(M.Position - S.HoldAnchor) > FTuning::VictorAnchorCm || S.HoldTarget != Target)
        {
            S.HoldAnchor = M.Position;
            S.HoldTarget = Target;
            S.HoldSpent = 0.;
        }
        const auto V = FPrecisionVolley::Read(M, F.X[VR::RangeM]);
        const bool bPeekOk = V.Paired() && M.JetFuel >= .3 && M.Arsenal.Heat + V.Heat <= .8 * M.HeatSinks().Capacity;
        FPlan& TradePlan = S.Plans[static_cast<std::size_t>(SlotOf(EOption::Trade))];
        const bool bTradeOk = std::strcmp(TradePlan.Status, "ok") == 0 && TradePlan.Target == Target;
        const VR::FDecision D = VR::Decide(F, bPeekOk, bTradeOk);
        const char* Action = VR::ChoiceName(D.Policy);
        if (D.Choice == VR::EChoice::Peek)
        {
            WriteVictorChoice(Seat, Clock, RidgeEp, Decision, Target, Action, "peek", D.Reason, D, bPeekOk, bTradeOk, F, G);
            return false;
        }
        if (D.Choice == VR::EChoice::Trade)
        {
            WriteVictorChoice(Seat, Clock, RidgeEp, Decision, Target, Action, "trade", D.Reason, D, bPeekOk, bTradeOk, F, G);
            EndEpisode(Seat, Clock, true, "choice_trade");
            StartEpisode(Seat, EOption::Trade, TradePlan, Decision, Clock, EOption::RidgeVolley, Act);
            Started = EOption::Trade;
            return true;
        }
        if (S.HoldSpent >= FTuning::VictorHoldBudgetSec)
        {
            // The stay is spent at this anchor: back to general navigation, and no ridge volley here for the lockout.
            WriteVictorChoice(Seat, Clock, RidgeEp, Decision, Target, Action, "release", "hold_budget", D, bPeekOk, bTradeOk, F, G);
            EndEpisode(Seat, Clock, false, "hold_budget");
            S.CoolUntil[static_cast<std::size_t>(SlotOf(EOption::RidgeVolley))] = Clock + FTuning::VictorHoldLockoutSec;
            S.HoldSpent = 0.;
            return true;
        }
        WriteVictorChoice(Seat, Clock, RidgeEp, Decision, Target, Action, "ridge_hold", D.Reason, D, bPeekOk, bTradeOk, F, G);
        FPlan Hold;
        Hold.Status = "ok";
        Hold.Why = "selector_hold";
        Hold.Goal = M.Position;
        Hold.Route.assign(1, M.Position);
        Hold.Target = Target;
        EndEpisode(Seat, Clock, true, "choice_hold");
        StartEpisode(Seat, EOption::RidgeHold, Hold, Decision, Clock, EOption::RidgeVolley, Act);
        Started = EOption::RidgeHold;
        return true;
    }

    int CommitChoice(int Seat, int Target, const CA::FTacticalAction* Act) const
    {
        const CA::FCanyonMech& M = Mech(Seat);
        const int Focus = Sim->AlliedFocusTarget(M);
        const std::array<int, 5> Choices{Act ? Act->TargetChoice : 1, 0, 1, 2, 3};
        for (const int Choice : Choices)
            if (Sim->SelectTargetForAction(M, Choice, Focus, M.EnemySeenDirect[static_cast<std::size_t>(Target)]) == Target) return Choice;
        return -1;
    }

    void StartEpisode(int Seat, EOption Option, FPlan& Plan, int Decision, double Clock, EOption Preempted, const CA::FTacticalAction* Act)
    {
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        const CA::FCanyonMech& M = Mech(Seat);
        FEpisode Ep;
        Ep.Id = NextEpisode++;
        Ep.Option = Option;
        Ep.Decision = Decision;
        Ep.Start = Clock;
        Ep.StartTrace = TraceTime(Clock);
        Ep.Goal = Plan.Goal;
        Ep.Rise = Plan.Rise;
        Ep.Target = Plan.Target;
        Ep.Route = Plan.Route;
        Ep.bInPlace = Plan.bInPlace;
        Ep.PlannedAt = Clock;
        Ep.ProgressAnchor = M.Position;
        Ep.ProgressSince = Clock;
        Ep.ArsenalStart = M.Arsenal.Time;
        Ep.Heat0 = HeatOf(M);
        Ep.AllyM0 = AllyRangeM(Seat);
        Ep.S0 = Snapshot();
        if ((Option == EOption::Trade || Option == EOption::RidgeVolley) && Plan.Target >= 0) Ep.Choice = CommitChoice(Seat, Plan.Target, Act);
        Ep.bChoiceMade = !(Option == EOption::RidgeVolley && bVictorRidgeChoice && S.Ctl == ECtl::Wingmate && VictorFit(M));
        Ep.Support = Plan.Support;
        Ep.Exposers = Plan.Exposers;
        Ep.bBrake = Plan.bBrake;
        Ep.bShortStep = Plan.bInPlace && !Plan.bBrake && !S.bBaseRetreat;
        Ep.Role = Plan.Role;
        Ep.AnchorSeat = Plan.AnchorSeat;
        Ep.Alive0 = {S.Ctx.OwnAlive, S.Ctx.EnemyAlive};
        Ep.ClockPrev = S.Ctx.ClockLeft;
        Ep.AllyHull0 = S.Ctx.AllyHull;
        S.Ep = std::move(Ep);
        FJson J("maneuver", TraceTime(Clock));
        J.Str("phase", "start").Int("ep", S.Ep.Id).Int("dec", Decision).Int("seat", Seat).Int("team", S.Team)
            .Str("name", OptionName(Option));
        J.Arr("goal").ItemNum(S.Ep.Goal.X, 0).ItemNum(S.Ep.Goal.Y, 0).ItemNum(S.Ep.Goal.Z, 0).Close();
        J.Num("goal_m", CA::Length2D(S.Ep.Goal - M.Position) * 0.01, 1).Int("route_n", static_cast<long long>(S.Ep.Route.size()))
            .Int("target", S.Ep.Target).Int("ally", S.Ally)
            .Int("ally_h", S.Ally >= 0 && Seats[static_cast<std::size_t>(S.Ally)].Ctl == ECtl::Human ? 1 : 0)
            .Str("why", Plan.Why).Str("preempts", OptionName(Preempted)).Bool("in_place", Plan.bInPlace).Int("lanes", Plan.Lanes)
            .Int("choice", S.Ep.Choice).Str("stance", StanceName(S.Ctx.Stance));
        // Which shot it committed to and why that point was acceptable.
        J.Int("shooting", M.SelectedEnemyIdx).Str("support", Plan.Support).Int("ally_lane", Plan.AllyLane);
        WriteSeats(J, "exposers", Plan.Exposers);
        J.Num("step_yaw", Plan.StepReachCm > 0. ? Plan.StepYaw : 0., 1).Num("step_m", Plan.StepReachCm * 0.01, 1);
        J.Bool("brake", Option == EOption::Trade && Plan.bInPlace && Plan.bBrake).Bool("ally_moving", AllyIsMover(Seat));
        if (Option == EOption::RidgeVolley) J.Num("rise_m", Plan.Rise * .01, 2);
        if (Option == EOption::LateHold)
            J.Str("role", Plan.Role).Int("anchor", Plan.AnchorSeat).Num("clock_left", S.Ctx.ClockLeft, 1).Int("own_alive", S.Ctx.OwnAlive)
                .Int("enemy_alive", S.Ctx.EnemyAlive).Num("quiet_s", S.Ctx.QuietS, 1).Num("ally_hull", S.Ctx.AllyHull, 3);
        if (Plan.bSearched)
        {
            J.Num("sep0", Plan.Sep0, 1).Num("sep1", Plan.Sep1, 1);
            WriteRejects(J, "rej", Plan.Rej);
        }
        Emit(J);
    }

    void EndEpisode(int Seat, double Clock, bool bComplete, const std::string& Reason)
    {
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        FEpisode& Ep = S.Ep;
        if (Ep.Option == EOption::None) return;
        const CA::FCanyonMech& M = Mech(Seat);
        const FHorizon H = Measure(Seat, Ep.S0);
        FJson J("maneuver", TraceTime(Clock));
        J.Str("phase", "end").Int("ep", Ep.Id).Int("seat", Seat).Int("team", S.Team).Str("name", OptionName(Ep.Option))
            .Str("result", bComplete ? "complete" : "abort").Str("reason", Reason).Num("dur", TraceTime(Clock) - Ep.StartTrace, 2);
        J.Obj("out").Num("hp_lost", H.HpLost, 1).Num("ally_hp_lost", H.AllyHpLost, 1).Num("enemy_hp_lost", H.EnemyHpLost, 1)
            .Num("dealt", H.Dealt, 1).Num("heat0", Ep.Heat0, 3).Num("heat1", HeatOf(M), 3).Num("ally_m0", Ep.AllyM0, 1)
            .Num("ally_m1", AllyRangeM(Seat), 1).Num("goal_m1", CA::Length2D(Ep.Goal - M.Position) * 0.01, 1)
            .Bool("reached", Ep.bReached).Bool("sight", Ep.bSight).Bool("volley", Ep.bVolley).Int("died", H.Died)
            .Int("ally_died", H.AllyDied)
            // Who actually moved the walker, and the evidence behind the end reason.
            .Num("motor_s", Ep.MotorSeconds, 2).Num("released_s", Ep.ReleasedSeconds, 2)
            .Num("volley_t", Ep.VolleyAt >= 0. ? Ep.VolleyAt - Ep.Start : -1., 2).Num("opp_t", Ep.OppAt >= 0. ? Ep.OppAt - Ep.Start : -1., 2)
            .Num("window", Ep.Window, 2).Num("turn_s", Ep.TurnS, 2).Num("charge_s", Ep.ChargeS, 2).Int("switches", Ep.Switches)
            .Int("shooting", M.SelectedEnemyIdx).Str("support", Ep.Support)
            .Int("ally_lane", Ep.Target >= 0 ? PartnerLane(Seat, Ep.Target, Clock) : -1).Int("no_support", Ep.NoSupportEvals)
            .Int("open_evals", Ep.OpenEvals).Int("replans", Ep.Replans).Int("anchor_quiet", Ep.AnchorQuietEvals)
            .Int("anchor_moving", Ep.AnchorMovingEvals).Int("brake_off", Ep.BrakeOffEvals).Str("role", Ep.Role).Int("anchor", Ep.AnchorSeat)
            .Close();
        Emit(J);
        S.CoolUntil[static_cast<std::size_t>(SlotOf(Ep.Option))] =
            Clock + (FTuning::IsAnchorReason(Reason) ? FTuning::AnchorRetrySec : FTuning::Cooldown(Ep.Option, bComplete));
        if (Ep.Option == EOption::RidgeHold) S.HoldSpent += std::max(0., Clock - Ep.Start);
        S.Ep = FEpisode{};
    }

    // Completion and abort rules for the running episode; nullptr while it should continue.
    const char* CheckEnd(int Seat, const FContext& C, double Clock, bool& bComplete)
    {
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        FEpisode& Ep = S.Ep;
        const CA::FCanyonMech& M = Mech(Seat);
        bComplete = false;
        if (!M.Alive()) return "dead";
        if (!C.bOnline) return "offline";
        const double Age = Clock - Ep.Start;
        const bool bStuck = !Ep.bReached && !C.bStartup && Clock - Ep.ProgressSince > FTuning::StuckSeconds;
        switch (Ep.Option)
        {
        case EOption::RidgeVolley:
            if (Ep.RidgeEnd) { bComplete = Ep.bVolley && std::strcmp(Ep.RidgeEnd, "back_in_cover") == 0; return Ep.RidgeEnd; }
            if (Age > 13. || bStuck) return bStuck ? "stuck" : "timeout";
            if (Ep.RidgePhase != ERidgePhase::Drop && (AllyFailing(C) || Clock - M.LastEnemySeenTime[Ep.Target] > 8.)) return "lost_window";
            return nullptr;
        case EOption::Regroup:
            if (!C.AllyAlive) return "ally_down";
            bComplete = true;
            if (C.AllyM >= 0. && C.AllyM * 100. <= FTuning::RegroupJoinCm) return "joined";
            if (Ep.bReached) return "reached";
            bComplete = false;
            if (bStuck) return "stuck";
            if (Age > FTuning::RegroupTimeout) return "timeout";
            return nullptr;
        case EOption::Crossfire:
        {
            const int E = Ep.Target;
            bComplete = true;
            if (E < 0 || KnownDown(Seat, E)) return "target_down";
            const std::size_t J = static_cast<std::size_t>(E);
            const bool A = C.Ally >= 0 && C.AllyAlive;
            const bool bStacked = A && InWingLane(Seat, M.Position, M.DelayedEnemyPos[J]);
            if (M.EnemySeenDirect[J] && !bStacked)
            {
                if (Ep.SightSince < 0.) Ep.SightSince = Clock;
                Ep.bSight = true;
                if (Clock - Ep.SightSince >= FTuning::CrossSightHold) return "sight";
            }
            else Ep.SightSince = -1.;
            if (Ep.bReached) return "reached";
            bComplete = false;
            if (!A) return "ally_down";
            // An exposed move stands on its anchor: reconsider once the wingmate relocates or its reported lane goes quiet.
            if (Ep.Exposers)
            {
                Ep.AnchorMovingEvals = AnchorHeld(Seat) ? 0 : Ep.AnchorMovingEvals + 1;
                bool bUnknown = false;
                Ep.AnchorQuietEvals = SupportFor(Seat, E, Ep.Exposers, Clock, bUnknown) ? 0 : Ep.AnchorQuietEvals + 1;
                if (Ep.AnchorMovingEvals >= FTuning::AnchorEvals) return "anchor_moving";
                if (Ep.AnchorQuietEvals >= FTuning::AnchorEvals) return "anchor_quiet";
            }
            if (C.AllyTgt != E)
            {
                if (Ep.TargetLostSince < 0.) Ep.TargetLostSince = Clock;
                if (Clock - Ep.TargetLostSince > FTuning::CrossTargetLostSec) return "target_changed";
            }
            else Ep.TargetLostSince = -1.;
            if (C.Heat >= FTuning::CrossAbortHeat) return "hot";
            if (C.Hull < FTuning::CrossAbortHull) return "hull";
            if (bStuck) return "stuck";
            if (Age > FTuning::CrossTimeout) return "timeout";
            return nullptr;
        }
        case EOption::CoolCover:
            bComplete = true;
            if (C.Heat <= FTuning::CoolDoneHeat) return "cooled";
            if (Ep.AtGoalSince >= 0. && Clock - Ep.AtGoalSince >= FTuning::CoolHoldSec && C.Heat <= FTuning::CoolHoldHeat) return "cooled";
            if (C.Exposed < 0 && C.Heat <= FTuning::CoolHoldHeat) return "threat_gone";
            bComplete = false;
            if (C.AllyAlive && C.AllyDrop3 >= FTuning::CoolHelpDrop && C.AllyM >= 0. && C.AllyM * 100. <= FTuning::CoolHelpRangeCm &&
                C.Heat <= FTuning::CoolHelpHeat)
                return "ally_needs_help";
            {
                // The claimed pocket must stay closed: at it, the pilot's own live sight from known threats; on the way, the pocket.
                const bool bOpen = Ep.AtGoalSince >= 0. ? C.Exposed == 1 : PocketOpen(Seat, Ep.Goal);
                Ep.OpenEvals = bOpen ? Ep.OpenEvals + 1 : 0;
                if (Ep.OpenEvals >= FTuning::CoverOpenEvals)
                {
                    const FPlan& Fresh = S.Plans[static_cast<std::size_t>(SlotOf(EOption::CoolCover))];
                    if (Ep.Replans >= FTuning::CoverReplans || std::strcmp(Fresh.Status, "ok") != 0 ||
                        CA::Length2D(Fresh.Goal - Ep.Goal) < 300.)
                        return "cover_open";
                    ++Ep.Replans;
                    Ep.ClaimedAt = Clock;
                    Ep.Goal = Fresh.Goal;
                    Ep.Route = Fresh.Route;
                    Ep.Next = 0;
                    Ep.bReached = false;
                    Ep.AtGoalSince = -1.;
                    Ep.OpenEvals = 0;
                    Ep.ProgressAnchor = M.Position;
                    Ep.ProgressSince = Clock;
                    FJson J("maneuver", TraceTime(Clock));
                    J.Str("phase", "replan").Int("ep", Ep.Id).Int("seat", Seat).Int("team", S.Team).Str("name", OptionName(Ep.Option))
                        .Str("reason", "cover_open").Int("replans", Ep.Replans);
                    J.Arr("goal").ItemNum(Ep.Goal.X, 0).ItemNum(Ep.Goal.Y, 0).ItemNum(Ep.Goal.Z, 0).Close();
                    J.Num("goal_m", CA::Length2D(Ep.Goal - M.Position) * 0.01, 1);
                    Emit(J);
                    return nullptr;
                }
            }
            if (bStuck) return "stuck";
            if (Clock - (Ep.ClaimedAt >= 0. ? Ep.ClaimedAt : Ep.Start) > FTuning::CoolTimeout) return "timeout"; // per claimed pocket
            return nullptr;
        case EOption::Withdraw:
            if (!C.AllyAlive) return "ally_down";
            bComplete = true;
            if (C.AllyM >= 0. && C.AllyM * 100. <= FTuning::WithdrawJoinCm) return "joined";
            if (Ep.bReached) return "reached";
            bComplete = false;
            if (bStuck) return "stuck";
            if (Age > FTuning::WithdrawTimeout) return "timeout";
            return nullptr;
        case EOption::Trade:
        {
            const int E = Ep.Target;
            bComplete = true;
            if (E < 0 || KnownDown(Seat, E)) return "target_down";
            if (Ep.bVolley || VolleySince(M, Ep.ArsenalStart))
            {
                Ep.bVolley = true;
                return "volley";
            }
            bComplete = false;
            // An exposed step stands on its wingmate's reported lane: gone (wingmate down) at once, missing for two checks otherwise.
            if (!Ep.bInPlace && Ep.Exposers)
            {
                bool bUnknown = false;
                const bool bHeld = SupportFor(Seat, E, Ep.Exposers, Clock, bUnknown) != nullptr;
                Ep.NoSupportEvals = bHeld ? 0 : Ep.NoSupportEvals + 1;
                if ((C.Ally >= 0 && !C.AllyAlive) || Ep.NoSupportEvals >= FTuning::SupportLostEvals) return "support_lost";
                Ep.AnchorMovingEvals = AnchorHeld(Seat) ? 0 : Ep.AnchorMovingEvals + 1;
                if (Ep.AnchorMovingEvals >= FTuning::AnchorEvals) return "anchor_moving";
            }
            // In-place brake gate: standing still where another known enemy also sees this pilot needs a held, supporting anchor;
            // otherwise the ordinary motor keeps the walker moving while the commitment (target, fire discipline) stays.
            if (Ep.bInPlace)
            {
                Ep.Exposers = ExposersAt(Seat, EyeOf(Seat), E, Clock);
                Ep.bBrake = BrakeAllowed(Seat, E, Ep.Exposers, Clock);
                Ep.bShortStep = !Ep.bBrake && !S.bBaseRetreat;
                Ep.BrakeOffEvals += Ep.bBrake ? 0 : 1;
            }
            if (Ep.AllyM0 >= 0. && !C.AllyAlive) return "ally_failure";
            if (AllyFailing(C)) return "ally_failure";
            const bool bTrail = C.Stance == EStance::Trail;
            const double Cap = bTrail ? FTuning::TradeTrailHeatCap : FTuning::TradeHeatCap;
            if (C.Heat >= Cap || (C.MinShotHeat >= 0. && C.Heat + C.MinShotHeat / std::max(1., M.HeatSinks().Capacity) > Cap))
                return "thermal";
            if (!Knows(M, E, Clock)) return "target_lost";
            const std::size_t J = static_cast<std::size_t>(E);
            // The command layer shooting another enemy breaks the commitment whether or not the committed one is in sight.
            if (M.SelectedEnemyIdx >= 0 && M.SelectedEnemyIdx != E)
            {
                if (Ep.SwitchSince < 0.)
                {
                    Ep.SwitchSince = Clock;
                    ++Ep.Switches;
                }
                if (Clock - Ep.SwitchSince > FTuning::TradeSwitchSec) return "target_switch";
            }
            else Ep.SwitchSince = -1.;
            if (Ep.bInPlace || Ep.bReached)
            {
                Ep.bSight |= M.EnemySeenDirect[J];
                const int Lanes = UsableLanes(Seat, M.Position, E, 1.e9, true);
                Ep.NoLaneEvals = Lanes > 0 ? 0 : Ep.NoLaneEvals + 1;
                if (Ep.NoLaneEvals >= FTuning::TradeLostLaneEvals) return "lost_lane";
                // The offered shot: at the firing point with a gun ready now and a lane. It passes once reaction, the turn onto the
                // believed target, the longest charge and a slack have all elapsed without a release.
                if (Ep.OppAt < 0. && UsableLanes(Seat, M.Position, E, FTuning::TradeOpportunityReady, true) > 0)
                {
                    Ep.OppAt = Clock;
                    ShotTime(Seat, E, Ep.TurnS, Ep.ChargeS);
                    Ep.Window = M.Skill.ReactionTime + Ep.TurnS + Ep.ChargeS + FTuning::TradeShotSlack;
                }
                if (Ep.OppAt >= 0. && Clock - Ep.OppAt > Ep.Window) return "no_shot";
            }
            if (!Ep.bInPlace && bStuck) return "stuck";
            // Travel is timed from the start, the hold at the firing point from its arrival (the shot window ends it sooner).
            if ((Ep.AtGoalSince >= 0. ? Clock - Ep.AtGoalSince : Age) > FTuning::TradeTimeout) return "timeout";
            return nullptr;
        }
        case EOption::RidgeHold:
        {
            // A finite stay behind cover: it ends after VictorHoldSec (the pilot then decides again), or at once when the cover opens,
            // the target comes into sight or its track is lost, or the wingmate is failing nearby.
            const int E = Ep.Target;
            if (Age >= FTuning::VictorHoldSec) { bComplete = true; return "stay_done"; }
            if (C.Exposed == 1) return "exposed";
            if (E < 0 || KnownDown(Seat, E) || !Knows(M, E, Clock)) return "track_lost";
            if (M.EnemySeenDirect[static_cast<std::size_t>(E)]) return "contact";
            if (AllyFailing(C)) return "ally_failure";
            return nullptr;
        }
        case EOption::LateHold:
        {
            // Interrupted by anything new: a contact of its own or on the wingmate's radio, damage to either pilot, the scoreboard or
            // clock moving other than by ticking down, or the wingmate going down. Otherwise it holds to the end of the match.
            if (C.Ally < 0 || !C.AllyAlive) return "partner_down";
            bComplete = true;
            for (const auto& E : Sim->GetMechs())
            {
                if (!Counts(Seat, E)) continue;
                const std::size_t J = static_cast<std::size_t>(E.Index);
                if (M.EnemySeenDirect[J] || M.EnemySpottedByAlly[J] || M.LastEnemySeenTime[J] > Ep.Start) return "contact";
            }
            if (PartnerHasContact(Seat, C, Clock)) return "partner_contact";
            bComplete = false;
            if (TotalHp(M) < Ep.S0.Hp[static_cast<std::size_t>(Seat)] - 1.) return "damaged";
            if (Ep.AllyHull0 >= 0. && C.AllyHull >= 0. && C.AllyHull < Ep.AllyHull0 - 0.005) return "partner_damaged";
            if (C.ClockLeft < 0. || C.OwnAlive < 0 || C.EnemyAlive < 0) return "no_score";
            if (C.OwnAlive != Ep.Alive0[0] || C.EnemyAlive != Ep.Alive0[1]) return C.OwnAlive > C.EnemyAlive ? "score_change" : "lead_lost";
            if (Ep.ClockPrev >= 0. && C.ClockLeft > Ep.ClockPrev + 0.5) return "clock_change";
            Ep.ClockPrev = C.ClockLeft;
            if (std::strcmp(Ep.Role, "returner") == 0 && !Ep.bReached)
            {
                if (bStuck) return "stuck";
                if (Age > FTuning::LateReturnTimeout) return "timeout";
            }
            return nullptr;
        }
        default:
            return nullptr;
        }
    }

    // Keep a moving goal (the wingmate's slot, a drifting target) current without restarting the episode.
    void FollowGoal(int Seat, const FPlan& Fresh, double Clock)
    {
        FEpisode& Ep = Seats[static_cast<std::size_t>(Seat)].Ep;
        if (Ep.Option == EOption::CoolCover || Ep.Option == EOption::Trade || Ep.Option == EOption::RidgeVolley || Ep.Option == EOption::RidgeHold)
            return; // a verified pocket or stand point stays put
        const bool bMoved = std::strcmp(Fresh.Status, "ok") == 0 && CA::Length2D(Fresh.Goal - Ep.Goal) > FTuning::GoalFollowCm;
        if (bMoved)
        {
            Ep.Goal = Fresh.Goal;
            Ep.Route = Fresh.Route;
            Ep.Next = 0;
            Ep.PlannedAt = Clock;
            Ep.bReached = false;
            Ep.AtGoalSince = -1.;
            return;
        }
        if (Clock - Ep.PlannedAt > FTuning::ReplanSec)
        {
            std::vector<FVec> Route;
            if (PlanRoute(Seat, Ep.Goal, Route)) { Ep.Route = std::move(Route); Ep.Next = 0; }
            Ep.PlannedAt = Clock;
        }
    }

    void Evaluate(int Seat, double Clock, CA::FTacticalAction* Act)
    {
        FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        S.Ctx = ReadContext(Seat, Clock);
        for (auto& Plan : S.Plans) Plan = FPlan{};
        CheckRegroup(Seat, S.Ctx, S.Plans[static_cast<std::size_t>(SlotOf(EOption::Regroup))], Clock);
        CheckCrossfire(Seat, S.Ctx, S.Plans[static_cast<std::size_t>(SlotOf(EOption::Crossfire))], Clock);
        CheckCoolCover(Seat, S.Ctx, S.Plans[static_cast<std::size_t>(SlotOf(EOption::CoolCover))]);
        CheckWithdraw(Seat, S.Ctx, S.Plans[static_cast<std::size_t>(SlotOf(EOption::Withdraw))], Clock);
        CheckTrade(Seat, S.Ctx, S.Plans[static_cast<std::size_t>(SlotOf(EOption::Trade))], Clock);
        CheckRidge(Seat, S.Ctx, S.Plans[static_cast<std::size_t>(SlotOf(EOption::RidgeVolley))], Clock);
        CheckLateHold(Seat, S.Ctx, S.Plans[static_cast<std::size_t>(SlotOf(EOption::LateHold))]);
        S.Plans[static_cast<std::size_t>(SlotOf(EOption::RidgeHold))].Status = bVictorRidgeChoice ? "selector_only" : "off";

        EOption Best = EOption::None;
        for (const EOption Option : kPriority)
            if (std::strcmp(S.Plans[static_cast<std::size_t>(SlotOf(Option))].Status, "ok") == 0) { Best = Option; break; }

        // The decision id is reserved now so the episode records can point at it; the record itself may still be skipped below.
        const int Decision = NextDecision;
        bool bEvent = false;
        EOption Started = EOption::None;
        // A ridge volley that reached its site decides there (bVictorRidgeChoice); a switch to hold or trade skips this pass's end checks.
        bool bSwitched = false;
        if (S.Ctl == ECtl::Wingmate && S.Ep.Option == EOption::RidgeVolley && !S.Ep.bChoiceMade && S.Ep.bReached && !S.Ep.RidgeEnd)
        {
            bSwitched = ConsultVictor(Seat, Clock, Act, Decision, Started);
            bEvent = true;
        }
        if (S.Ep.Option != EOption::None && !bSwitched)
        {
            bool bComplete = false;
            if (const char* Reason = CheckEnd(Seat, S.Ctx, Clock, bComplete))
            {
                EndEpisode(Seat, Clock, bComplete, Reason);
                bEvent = true;
            }
            else if (Best != EOption::None && Rank(Best) > Rank(S.Ep.Option) && Clock - S.Ep.Start >= FTuning::MinHold &&
                     S.Ctl == ECtl::Wingmate && Clock >= S.CoolUntil[static_cast<std::size_t>(SlotOf(Best))])
            {
                const EOption Previous = S.Ep.Option;
                EndEpisode(Seat, Clock, false, std::string("preempt:") + OptionName(Best));
                StartEpisode(Seat, Best, S.Plans[static_cast<std::size_t>(SlotOf(Best))], Decision, Clock, Previous, Act);
                Started = Best;
                bEvent = true;
            }
            else
                FollowGoal(Seat, S.Plans[static_cast<std::size_t>(SlotOf(S.Ep.Option))], Clock);
        }
        if (S.Ctl == ECtl::Wingmate && S.Ep.Option == EOption::None && Started == EOption::None)
        {
            for (const EOption Option : kPriority)
            {
                const std::size_t K = static_cast<std::size_t>(SlotOf(Option));
                if (std::strcmp(S.Plans[K].Status, "ok") != 0 || Clock < S.CoolUntil[K]) continue;
                StartEpisode(Seat, Option, S.Plans[K], Decision, Clock, EOption::None, Act);
                Started = Option;
                bEvent = true;
                break;
            }
        }
        if (Started != EOption::None && Act) Shape(Seat, *Act);
        PublishPartnerCall(Seat, Clock);

        std::string Signature = OptionName(Best);
        Signature += '|';
        Signature += OptionName(S.Ep.Option);
        Signature += '|';
        Signature += IntentOf(S);
        for (const auto& Plan : S.Plans) { Signature += '|'; Signature += Plan.Status; }
        if (!bEvent && Signature == S.LastSignature && Clock - S.LastRecord < FTuning::RecordHeartbeat) return;
        S.LastSignature = std::move(Signature);
        S.LastRecord = Clock;
        WriteDecision(Seat, Decision, Clock, Best, Started, Act);
        ++NextDecision;
    }

    void WriteDecision(int Seat, int Decision, double Clock, EOption Best, EOption Started, const CA::FTacticalAction* Act)
    {
        const FSeatState& S = Seats[static_cast<std::size_t>(Seat)];
        const FContext& C = S.Ctx;
        FJson J("decision", TraceTime(Clock));
        J.Int("id", Decision).Int("seat", Seat).Int("team", S.Team).Str("ctl", CtlName(S.Ctl))
            .Str("owner", S.Ctl == ECtl::Wingmate && (S.Ep.Option != EOption::None || S.BaseIntent) ? "wingmate" : "baseline")
            .Str("base_intent", IntentOf(S)).Int("base_target", S.BaseTarget).Str("base_source", S.BaseSource)
            .Str("active", OptionName(S.Ep.Option)).Int("ep", S.Ep.Option != EOption::None ? S.Ep.Id : -1)
            .Str("best", OptionName(Best)).Str("start", OptionName(Started)).Str("motor", MotorName(S.LastMotor));
        J.Obj("elig");
        for (const EOption Option : kOptions) J.Str(OptionName(Option), S.Plans[static_cast<std::size_t>(SlotOf(Option))].Status);
        J.Close();
        // The crossfire search, when it ran: rejected candidates by reason, and the angle off the wingmate's line now / at the point.
        const FPlan& Xf = S.Plans[static_cast<std::size_t>(SlotOf(EOption::Crossfire))];
        if (Xf.bSearched)
        {
            J.Obj("xf").Num("sep0", Xf.Sep0, 1).Num("sep1", Xf.Sep1, 1).Num("goal_m", std::strcmp(Xf.Status, "ok") == 0 ?
                CA::Length2D(Xf.Goal - Mech(Seat).Position) * 0.01 : -1., 1).Int("ally_lane", Xf.AllyLane);
            WriteRejects(J, "rej", Xf.Rej);
            J.Close();
        }
        J.Obj("act");
        if (Act)
            J.Num("fwd", Act->MoveForward, 3).Num("str", Act->MoveStrafe, 3).Num("twist", Act->TorsoTwist, 3).Int("fire", Act->FireChoice)
                .Int("tgt", Act->TargetChoice).Int("aim", Act->AimChoice).Num("jet", Act->JumpJet, 3);
        J.Close();
        J.Obj("ctx").Num("hull", C.Hull, 3).Num("hp", C.Hp, 3).Num("heat", C.Heat, 3).Num("ready", C.Ready, 3).Num("ready_in", C.ReadyIn, 2)
            .Int("loaded", C.Loaded).Num("fuel", C.Fuel, 3).Num("spd", C.Spd, 1).Num("eff_m", C.EffM, 0).Int("tgt", C.Tgt).Int("nav", C.Nav)
            .Int("sees", C.Sees).Int("spots", C.Spots).Int("tgt_seen", C.TgtSeen).Num("tgt_m", C.TgtM, 1).Num("tgt_age", C.TgtAge, 2)
            .Int("lane", C.Lane).Int("threats", C.Threats).Int("nearby", C.Nearby).Int("exposed", C.Exposed).Num("cover_m", C.CoverM, 1)
            .Int("ally", C.Ally).Int("ally_h", C.AllyH).Int("ally_alive", C.AllyAlive).Num("ally_m", C.AllyM, 1)
            .Num("ally_hull", C.AllyHull, 3).Num("ally_drop3", C.AllyDrop3, 3).Int("ally_tgt", C.AllyTgt).Int("ally_tgt_known", C.AllyTgtKnown)
            .Num("clock_left", C.ClockLeft, 1).Int("own_alive", C.OwnAlive).Int("enemy_alive", C.EnemyAlive)
            .Str("stance", StanceName(C.Stance)).Int("ally_lane", C.AllyLane).Num("quiet_s", C.QuietS, 1);
        // The wingmate's reported lane on every living enemy, keyed by seat: 1, 0, or -1 with no legal report.
        J.Obj("ally_lanes");
        for (const auto& E : Sim->GetMechs())
        {
            if (!Counts(Seat, E)) continue;
            char Key[8];
            std::snprintf(Key, sizeof(Key), "%d", E.Index);
            J.Int(Key, PartnerLane(Seat, E.Index, Clock));
        }
        J.Close();
        J.Close();
        Emit(J);
        FPending P;
        P.Decision = Decision;
        P.Seat = Seat;
        P.Time = TraceTime(Clock); // the decision's actual (trace) time: its outcome and 4/12 s horizons are measured on the same clock
        P.S0 = Snapshot();
        Pending.push_back(std::move(P));
    }

    // Emits every outcome whose 12 s horizon has passed (all of them, marked truncated, when bAll). Returns how many were truncated.
    int ResolveOutcomes(double Clock, bool bAll)
    {
        const double Now = TraceTime(Clock);
        int Truncated = 0;
        for (auto It = Pending.begin(); It != Pending.end();)
        {
            FPending& P = *It;
            if (!P.bH4 && Now - P.Time >= FTuning::Horizon4)
            {
                P.H4 = Measure(P.Seat, P.S0);
                P.bH4 = true;
            }
            const bool bDue = Now - P.Time >= FTuning::Horizon12;
            if (!bDue && !bAll) { ++It; continue; }
            FJson J("outcome", P.Time);
            J.Int("dec", P.Decision).Int("seat", P.Seat).Int("trunc", bDue ? 0 : 1);
            if (P.bH4) WriteHorizon(J, "h4", P.H4);
            else J.Null("h4");
            if (bDue) WriteHorizon(J, "h12", Measure(P.Seat, P.S0));
            else J.Null("h12");
            Emit(J);
            Truncated += bDue ? 0 : 1;
            It = Pending.erase(It);
        }
        return Truncated;
    }

    void WriteHeader(const FHeaderInfo& Info)
    {
        FJson J("header", 0.);
        J.Str("schema", kSchemaName).Str("prefix", kLogPrefix).Int("seed", Info.Seed).Int("team_size", Info.TeamSize)
            .Num("match_s", Info.MatchSeconds, 1).Str("mode", ControlTeams[0] || ControlTeams[1] ? "control" : "record");
        J.Arr("control_teams").ItemInt(ControlTeams[0] ? 1 : 0).ItemInt(ControlTeams[1] ? 1 : 0).Close();
        J.Str("source", Info.Source);
        J.Arr("pilots").ItemStr(Info.Pilots[0].c_str()).ItemStr(Info.Pilots[1].c_str()).Close();
        J.Arr("tactics").ItemInt(Info.Tactics[0]).ItemInt(Info.Tactics[1]).Close();
        J.Arr("comms").ItemInt(static_cast<int>(Sim->TeamComms[0])).ItemInt(static_cast<int>(Sim->TeamComms[1])).Close();
        J.Arr("options");
        for (const EOption Option : kOptions) J.ItemStr(OptionName(Option));
        J.Close();
        J.Arr("horizons").ItemNum(FTuning::Horizon4, 0).ItemNum(FTuning::Horizon12, 0).Close();
        J.Num("eval_hz", 1. / FTuning::EvalPeriod, 1).Num("tick_hz", 1. / FTuning::TickPeriod, 1).Num("late_s", FTuning::LateSeconds, 0);
        J.Arr("seats");
        for (int I = 0; I < static_cast<int>(Seats.size()); ++I)
        {
            const FSeatState& S = Seats[static_cast<std::size_t>(I)];
            const CA::FCanyonMech& M = Mech(I);
            J.ItemObj().Int("seat", I).Int("team", S.Team).Str("ctl", CtlName(S.Ctl)).Str("fit", M.Build.Name)
                .Num("tons", static_cast<double>(M.Build.Loadout.Chassis().MaxTons), 0).Bool("jets", M.HasJumpJets()).Int("ally", S.Ally)
                .Close();
        }
        J.Close();
        Emit(J);
    }
};
} // namespace CanyonWingmate
