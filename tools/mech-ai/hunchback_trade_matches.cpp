// Ordinary match entry point for the fixed Hunchback history rule. See docs/experiments/hunchback-cover-trade.
#include "HunchbackTradeMotor.h"
#include "CanyonWingmate.h"
#include "CanyonWingmateIntent.h"
#include <cstdio>
#include <stdexcept>

using namespace CanyonAI2017;

namespace
{
int FindFit(const std::vector<FCuratedBuild>& Roster, const char* Name)
{
    for (std::size_t I = 0; I < Roster.size(); ++I)
        if (std::strcmp(Roster[I].Name, Name) == 0)
            return static_cast<int>(I);
    throw std::runtime_error(Name);
}

struct FTrace
{
    std::ofstream* Stream = nullptr;
    int Seed = 0, Side = 0, Enabled = 0;
    void Write(double T, const char* Kind, const FCanyonMech& Mech, const HunchbackTrade::FTrade& Trade, const char* Option,
               const char* Reason, double Amount = 0.) const
    {
        if (!Stream)
            return;
        const int Target = Mech.SelectedEnemyIdx;
        *Stream << Seed << ',' << Side << ',' << Enabled << ',' << T << ',' << Kind << ',' << int(Trade.Phase) << ',' << Option << ','
                << Reason << ',' << Mech.Position.X * .01 << ',' << Mech.Position.Y * .01 << ',' << Mech.Speed * .01 << ','
                << Mech.Arsenal.Heat / std::max(1., Mech.HeatSinks().Capacity) << ',' << Target << ','
                << (Target >= 0 && Mech.EnemySeenDirect[Target]) << ',' << (Target < 0 ? -1. : T - Mech.LastEnemySeenTime[Target]) << ','
                << Length2D(Trade.FiringPoint - Trade.Pocket) * .01 << ',' << Amount << '\n';
    }
};
struct FMatchPilot : FCanyonPoptartHook
{
    int Focal = 0, Attempts = 0, Eligible = 0, Activations = 0, Returns = 0, Repeeks = 0;
    bool Enabled = false, Active = false, Single = false, Guard = false;
    FTrace Trace;
    double NextTry = 0., ActiveSeconds = 0., PersonalSeconds = 0., SlowSeconds = 0.;
    int ManeuverOpportunity = 0, MotionOpportunity = 0, DeepOpportunity = 0;
    CanyonWingmate::FController* Wingmate = nullptr;
    HunchbackTrade::FTravelHistory History;
    HunchbackTrade::FTrade Trade;
    void RefineCommand(const FCanyonArenaSim& Sim, FCanyonMech& Mech, const FTacticalAction&, MechBot::FCommand& Cmd, double Dt) override
    {
        const bool Assigned = Wingmate && Wingmate->Steer(Mech.Index, Cmd, Sim.GetTime());
        if (Mech.Index != Focal)
            return;
        const double Now = Sim.GetTime();
        const char* Option = Wingmate ? CanyonWingmate::OptionName(Wingmate->Active(Focal)) : "none";
        History.Sample(Mech, Now);
        if (std::count(Mech.EnemySeenDirect.begin(), Mech.EnemySeenDirect.end(), true) == 1)
        {
            PersonalSeconds += Dt;
            if (std::abs(Mech.Speed) <= 250.)
                SlowSeconds += Dt;
        }
        if (Assigned || (Wingmate && Wingmate->OwnsDecision(Focal)))
        {
            if (Active)
            {
                Trace.Write(Now, "yield", Mech, Trade, Option, "wingmate");
                Active = false;
                NextTry = Now + 3.;
            }
        }
        if (!Active && Now >= NextTry)
        {
            NextTry = Now + .4;
            ++Attempts;
            Trade = {};
            Trade.GuardRelocation = Guard;
            if (Trade.Begin(Sim, Mech, History))
            {
                ++Eligible;
                const bool Deep = Length2D(Trade.FiringPoint - Trade.Pocket) > 1500.;
                const bool Owned = Assigned || (Wingmate && Wingmate->OwnsDecision(Focal));
                if (Deep)
                {
                    ++DeepOpportunity;
                    if (Owned)
                        ++ManeuverOpportunity;
                    else if (std::abs(Mech.Speed) > 250.)
                        ++MotionOpportunity;
                }
                Active = Enabled && Deep && !Owned && std::abs(Mech.Speed) <= 250.;
                Trade.Repeated = !Single;
                Trace.Write(Now, Active ? "begin" : "eligible", Mech, Trade, Option,
                            !Deep                         ? "shallow"
                            : Owned                       ? "assigned"
                            : std::abs(Mech.Speed) > 250. ? "moving"
                            : Enabled                     ? "switch"
                                                          : "control");
                if (Active)
                    ++Activations;
            }
        }
        if (!Active)
            return;
        const auto BeforeReturns = Trade.Returns, BeforeRepeeks = Trade.Repeeks;
        const auto BeforePhase = Trade.Phase;
        Active = Trade.Move(Sim, Mech, Cmd);
        if (!Active || BeforePhase != Trade.Phase)
            Trace.Write(Now, Active ? "phase" : "end", Mech, Trade, Option, Trade.Reason);
        Returns += Trade.Returns - BeforeReturns;
        Repeeks += Trade.Repeeks - BeforeRepeeks;
        if (Active)
            ActiveSeconds += Dt;
        else
            NextTry = Now + 3.;
    }
};

struct FOutcome : FCanyonMatchObserver
{
    int Focal = 0, Starts = 0, Direct = 0;
    FMatchPilot* Pilot = nullptr;
    CanyonWingmate::FController* Wingmate = nullptr;
    double Dealt = 0., Taken = 0., Friendly = 0., Seen = 0., AliveSeconds = 0.;
    void OnCommand(const FCanyonArenaSim&, const FCanyonMech&, const FCanyonFireTrace&, const FTacticalAction&,
                   const MechBot::FCommand&) override
    {
    }
    void AfterMovement(const FCanyonArenaSim& Sim, double) override
    {
        const auto& Mech = Sim.GetMechs()[Focal];
        if (Mech.Alive())
            AliveSeconds += Sim.PhysicsDt;
        if (Mech.Alive() && std::any_of(Sim.GetMechs().begin(), Sim.GetMechs().end(), [&](const auto& Other) {
                return Other.Alive() && Other.Team != Mech.Team && Other.EnemySeenDirect[Focal];
            }))
            Seen += Sim.PhysicsDt;
    }
    void OnEmission(const FCanyonArenaSim& Sim, const FCanyonMech& M, int Mount, ERegion, const char*, const TimberWolf::FEmission& E,
                    double) override
    {
        if (M.Index != Focal || !(E.Starts && E.BeamDamage > 0.))
            return;
        ++Starts;
        if (Pilot)
            Pilot->Trace.Write(Sim.GetTime(), "laser_start", M, Pilot->Trade, "",
                               M.Arsenal.Groups.Members[Mount] == 1 ? "bank_1" : "bank_2", Mount);
        const int Target = M.SelectedEnemyIdx;
        if (Target >= 0 && M.EnemySeenDirect[Target] && Sim.GetTime() >= M.EarliestVisualShot[Target] &&
            Sim.GetTime() - M.LastEnemySeenTime[Target] <= .35)
            ++Direct;
    }
    void OnImpact(const FCanyonMech& Shooter, const FCanyonMech& Victim, ERegion, double Amount, double Now) override
    {
        if (Pilot && Shooter.Index == Focal)
            Pilot->Trace.Write(Now, "dealt", Shooter, Pilot->Trade, "", Shooter.Team == Victim.Team ? "friendly" : "enemy", Amount);
        if (Pilot && Victim.Index == Focal)
            Pilot->Trace.Write(Now, "taken", Victim, Pilot->Trade, "", Shooter.Team == Victim.Team ? "friendly" : "enemy", Amount);
        if (Wingmate && Shooter.Team != Victim.Team)
            Wingmate->NoteEnemyDamage(Shooter.Index, Amount);
        if (Shooter.Index == Focal)
        {
            if (Shooter.Team == Victim.Team)
                Friendly += Amount;
            else
                Dealt += Amount;
        }
        if (Victim.Index == Focal)
            Taken += Amount;
    }
};
} // namespace

int main(int Argc, char** Argv)
{
    if (Argc != 6)
    {
        std::fprintf(stderr, "seed0 seeds team-size max-seconds output.csv\n");
        return 2;
    }
    const int First = std::stoi(Argv[1]), Count = std::stoi(Argv[2]), Size = std::stoi(Argv[3]);
    if (Size != 1 && Size != 2 && Size != 8)
        return 2;
    const auto Duration = std::stod(Argv[4]);
    FCanyonMap Map;
    if (!Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin"))
        return 2;
    Map.Geometry = FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    if (!Map.Geometry)
        return 2;
    const auto& Roster = GetCurated2017Roster();
    const auto Hunch = FindFit(Roster, "HBK-4P 8xML Partyback");
    const auto Jager = FindFit(Roster, "JM6-DD 3xUAC5");
    const auto JagerHeavy = FindFit(Roster, "JM6-DD 2xAC20 BoomJager");
    std::ofstream TraceFile;
    const char* TracePath = std::getenv("HUNCHBACK_MATCH_EVENTS");
    if (TracePath)
    {
        TraceFile.open(TracePath);
        if (!TraceFile)
            return 2;
        TraceFile
            << "seed,side,enabled,t,event,phase,wingmate_option,reason,x_m,y_m,speed_mps,heat,target,personal,track_age,pocket_m,amount\n";
    }
    std::ofstream Out(Argv[5]);
    if (!Out)
        return 2;
    Out << "seed,side,team_size,enabled,time,attempts,eligible,activations,active_s,returns,repeeks,dealt,taken,friendly,seen,starts,legal,"
           "alive,won,personal_s,slow_s,deep,assigned,too_fast,alive_s\n";
    for (int Seed = First; Seed < First + Count; ++Seed)
    {
        for (int Side : {0, 1})
        {
            int Focal = Side * Size;
            std::vector<int> Fits;
            FCanyonArenaSim Initial(&Map, Seed, Roster);
            if (Size == 8)
            {
                // Keep the normal 2/2/2/2 weight-class composition. Ensure one focal Hunchback in the treated team's medium slot.
                MechBot::FRandom Draw(Seed);
                for (int Team : {0, 1})
                {
                    auto TeamFits = DrawBalancedCanyonTeam(Roster, static_cast<int>(Roster.size()), Size, Draw);
                    if (Team == 0)
                    {
                        auto Medium = std::find_if(TeamFits.begin(), TeamFits.end(),
                                                   [&](int Id) { return Roster[Id].WeightClass == Roster[Hunch].WeightClass; });
                        if (Medium == TeamFits.end())
                            throw std::runtime_error("balanced lineup missing medium");
                        Focal = static_cast<int>(Medium - TeamFits.begin()) + Side * Size;
                        *Medium = Hunch;
                    }
                    Fits.insert(Fits.end(), TeamFits.begin(), TeamFits.end());
                }
                if (Side)
                    std::rotate(Fits.begin(), Fits.begin() + Size, Fits.end());
                if (!Initial.ResetSkirmishMatch(Size, Seed, &Fits, MechBot::FSkill::Elite()))
                    throw std::runtime_error("official skirmish spawns missing");
                Initial.TacticsV2 = {false, false};
                Initial.TeamComms = {ECanyonComms::Callouts, ECanyonComms::Callouts};
                for (auto& Doc : Initial.Doctrine)
                    Doc.bMotorJink = false;
            }
            else
            {
                Fits.assign(2 * Size, Hunch);
                Fits[(1 - Side) * Size] = Seed % 2 ? Jager : JagerHeavy;
                Initial.ResetMatch(Size, true, &Fits, MechBot::FSkill::Elite());
                Initial.TacticsV2 = {true, true};
                for (auto& Doc : Initial.Doctrine)
                    if (!Doc.Load("tools/mech-ai/doctrines/canyon-steady-fire.txt"))
                        return 2;
            }
            Initial.SetMatchSeconds(Size == 8 ? 600. : Duration);
            int StockOffers = 0;
            for (bool Enabled : {false, true})
            {
                // No physics can diverge when the passive pass found zero legal starts. Skip that duplicate
                // under the optional geography screen. Every control still produces a denominator row.
                if (Enabled && std::getenv("HUNCHBACK_SCREEN_ELIGIBLE") && StockOffers == 0)
                    continue;
                auto Sim = Initial;
                FMatchPilot Pilot;
                Pilot.Focal = Focal;
                Pilot.Enabled = Enabled;
                Pilot.Single = std::getenv("HUNCHBACK_SINGLE_CYCLE") != nullptr;
                Pilot.Guard = std::getenv("HUNCHBACK_RELOCATION_GUARD") != nullptr;
                Pilot.Trace = {TracePath ? &TraceFile : nullptr, Seed, Side, Enabled};
                FOutcome Metrics;
                Metrics.Focal = Focal;
                Metrics.Pilot = &Pilot;
                Sim.PoptartHook = &Pilot;
                Sim.MatchObserver = &Metrics;
                CanyonWingmate::FController Wingmate;
                std::array<CanyonWingmate::FEngagementIntent, kMaxMechs> Intent{};
                std::array<FVec, 2> Drop{}, Forward{};
                std::array<bool, 2> Contact{};
                std::array<int, 2> Leg{};
                std::vector<FTacticalAction> Actions(2 * Size);
                std::vector<FTacticalAction*> Pointers;
                for (auto& Act : Actions)
                    Pointers.push_back(&Act);
                if (Size == 8)
                {
                    CanyonWingmate::FHeaderInfo Info;
                    Info.TeamSize = Size;
                    Info.Seed = Seed;
                    Info.MatchSeconds = 600.;
                    Info.Pilots = {"wingmate", "wingmate"};
                    Wingmate.Configure(Sim, {true, true}, true, {}, {}, Info, {});
                    Pilot.Wingmate = Metrics.Wingmate = &Wingmate;
                    for (const auto& M : Sim.GetMechs())
                    {
                        Drop[M.Team] = Drop[M.Team] + M.Position * (1. / Size);
                        Forward[M.Team] = Forward[M.Team] + Direction(M.LegYaw, 0.);
                    }
                    for (auto& Fwd : Forward)
                        Fwd = Fwd * (1. / Length2D(Fwd));
                }
                while (!Sim.IsDone() && Sim.GetTime() + 1.e-8 < Duration)
                {
                    const double Now = Sim.GetTime();
                    std::array<int, 2> Alive{};
                    std::array<bool, 2> Arrived{};
                    for (const auto& M : Sim.GetMechs())
                    {
                        Alive[M.Team] += M.Alive();
                        if (std::any_of(M.EnemySeenDirect.begin(), M.EnemySeenDirect.end(), [](bool V) { return V; }) ||
                            std::any_of(M.EnemySpottedByAlly.begin(), M.EnemySpottedByAlly.end(), [](bool V) { return V; }))
                            Contact[M.Team] = true;
                    }
                    for (auto& M : Sim.GetMechsMutable())
                    {
                        if (!M.Alive())
                            continue;
                        if (Size == 8)
                        {
                            M.bLiveWaypoint = !Contact[M.Team];
                            M.LiveWaypoint = Leg[M.Team] % 2 ? Map.ThetaObjective()
                                                             : Drop[M.Team] + Forward[M.Team] * (35000. * (1. + .5 * (Leg[M.Team] / 2)));
                            if (M.bLiveWaypoint && Length2D(M.Position - M.LiveWaypoint) < 12000.)
                                Arrived[M.Team] = true;
                            Actions[M.Index] = Intent[M.Index].Decide(Sim, M.Index, Now);
                            Wingmate.SetBaseIntent(M.Index, Intent[M.Index].Name, Actions[M.Index].MoveForward < 0.f);
                            Wingmate.Shape(M.Index, Actions[M.Index]);
                        }
                        else
                            Actions[M.Index] = FCanyonTeacherV2::Decide(Sim, M.Index, Now);
                    }
                    if (Size == 8)
                    {
                        Wingmate.SetMatch({600. - Now, Alive, Now});
                        for (int Team : {0, 1})
                            Leg[Team] += Arrived[Team];
                    }
                    Sim.Step(Actions);
                    if (Size == 8)
                        Wingmate.Update(Sim.GetTime(), Pointers);
                }
                if (!Enabled)
                    StockOffers = Pilot.DeepOpportunity - Pilot.ManeuverOpportunity - Pilot.MotionOpportunity;
                Out << Seed << ',' << Side << ',' << Size << ',' << Enabled << ',' << Sim.GetTime() << ',' << Pilot.Attempts << ','
                    << Pilot.Eligible << ',' << Pilot.Activations << ',' << Pilot.ActiveSeconds << ',' << Pilot.Returns << ','
                    << Pilot.Repeeks << ',' << Metrics.Dealt << ',' << Metrics.Taken << ',' << Metrics.Friendly << ',' << Metrics.Seen
                    << ',' << Metrics.Starts << ',' << Metrics.Direct << ',' << Sim.GetMechs()[Focal].Alive() << ','
                    << (Sim.IsDone() ? int(Sim.WinningTeam() == Side) : -1) << ',' << Pilot.PersonalSeconds << ',' << Pilot.SlowSeconds
                    << ',' << Pilot.DeepOpportunity << ',' << Pilot.ManeuverOpportunity << ',' << Pilot.MotionOpportunity << ','
                    << Metrics.AliveSeconds << std::endl;
            }
        }
    }
}
