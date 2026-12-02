// Run one balanced Canyon skirmish with the wingmate on both teams. Each CSV row
// samples one seat, including equipment, motion, personal sight, radio support, and
// referee exposure. The cover and buddy_cover columns count available allied
// lanes as a referee measurement. contact is the team's first detection, and
// seat_contact marks the pilot's own direct, radar, R-spot or callout receipt.
//
// Build from the training checkout:
// g++ -std=c++17 -O2 -ISource/MechPrototype tools/mech-ai/wingmate_skirmish_trials.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/wingmate-skirmish
// /tmp/wingmate-skirmish Content/CanyonAI/canyon_tactical_map.bin Content/CanyonAI/canyon_geometry.bin 402 > seats.csv
// Compile the same harness against each arm; repeat a seed with --swap-rosters
// to put the identical lineups at the opposite official drops. Supply --roster
// with one exact build name per line to reproduce a recorded native lineup.
//
// The gym supplies 30 Hz movement, hit geometry, contacts, and Elite gunnery. This
// scenario exercises ordinary ground maneuvers and precision-volley coordination.
// Native ridge surveys, jump assist, live collision recovery, and cold starts
// require a playable match. Pilot and public roster updates run at 6 Hz here.
#include "CanyonWingmate.h"
#include "CanyonWingmateIntent.h"

#include <charconv>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>

namespace CA = CanyonAI2017;
namespace WM = CanyonWingmate;

namespace
{
struct FOptions
{
    int Seed = 0;
    int TeamSize = 8;
    int Seconds = 100;
    int MatchSeconds = 600;
    bool Swap = false;
    bool Radio = true;
    std::string Roster;
    std::string Events;
};

int Number(const char* Text)
{
    int Value;
    const char* End = Text + std::strlen(Text);
    const auto Result = std::from_chars(Text, End, Value);
    if (Result.ec != std::errc() || Result.ptr != End || Value < 0)
        throw std::runtime_error(std::string("Expected a nonnegative integer, got ") + Text);
    return Value;
}

FOptions ReadOptions(int Argc, char** Argv)
{
    if (Argc < 4)
        throw std::runtime_error("Usage: wingmate-skirmish MAP GEOMETRY SEED [--seconds N] [--match-seconds N] [--team-size 8|12] [--swap-rosters] [--radio-off] [--roster FILE] [--events FILE]");
    FOptions O;
    O.Seed = Number(Argv[3]);
    for (int I = 4; I < Argc; ++I)
    {
        const std::string Arg = Argv[I];
        if (Arg == "--swap-rosters") O.Swap = true;
        else if (Arg == "--radio-off") O.Radio = false;
        else
        {
            if (++I == Argc) throw std::runtime_error("Missing value for " + Arg);
            if (Arg == "--team-size") O.TeamSize = Number(Argv[I]);
            else if (Arg == "--seconds") O.Seconds = Number(Argv[I]);
            else if (Arg == "--match-seconds") O.MatchSeconds = Number(Argv[I]);
            else if (Arg == "--roster") O.Roster = Argv[I];
            else if (Arg == "--events") O.Events = Argv[I];
            else throw std::runtime_error("Unknown option " + Arg);
        }
    }
    if (O.TeamSize != 8 && O.TeamSize != 12)
        throw std::runtime_error("Official skirmish trials use 8 or 12 seats per team");
    if (O.Seconds < 1 || O.MatchSeconds < O.Seconds)
        throw std::runtime_error("The sample must last at least one second and end within the public match clock");
    return O;
}

std::vector<int> Lineups(const std::vector<CA::FCuratedBuild>& Roster, const FOptions& O)
{
    std::vector<int> Result;
    if (O.Roster.empty())
    {
        MechBot::FRandom Draw(O.Seed);
        for (int Team = 0; Team < 2; ++Team)
        {
            const auto Line = CA::DrawBalancedCanyonTeam(Roster, static_cast<int>(Roster.size()), O.TeamSize, Draw);
            Result.insert(Result.end(), Line.begin(), Line.end());
        }
    }
    else
    {
        std::ifstream Input(O.Roster);
        if (!Input) throw std::runtime_error("Cannot open roster " + O.Roster);
        std::string Name;
        while (std::getline(Input, Name))
        {
            if (!Name.empty() && Name.back() == '\r') Name.pop_back();
            const auto It = std::find_if(Roster.begin(), Roster.end(), [&](const auto& Build) { return Name == Build.Name; });
            if (It == Roster.end()) throw std::runtime_error("Unrecognized build " + Name);
            Result.push_back(static_cast<int>(It - Roster.begin()));
        }
    }
    if (Result.size() != static_cast<size_t>(2 * O.TeamSize))
        throw std::runtime_error("Roster size must be twice the team size");
    if (O.Swap) std::rotate(Result.begin(), Result.begin() + O.TeamSize, Result.end());
    return Result;
}

struct FTrial : CA::FCanyonPoptartHook, CA::FCanyonMatchObserver
{
    WM::FController Pilot;
    std::array<int, CA::kMaxMechs> BlockedTicks{}, Emissions{};

    void RefineTracedCommand(const CA::FCanyonArenaSim& Sim, CA::FCanyonMech& Self, const CA::FTacticalAction&,
                             MechBot::FCommand& Command, const CA::FCanyonFireTrace& Fire, double) override
    {
        Pilot.Steer(Self.Index, Command, Sim.GetTime());
        Pilot.CoordinateVolley(Self.Index, Command, Fire, Sim.GetTime());
    }
    void OnCommand(const CA::FCanyonArenaSim&, const CA::FCanyonMech& Self, const CA::FCanyonFireTrace& Fire,
                   const CA::FTacticalAction&, const MechBot::FCommand&) override
    {
        BlockedTicks[Self.Index] += Fire.BlockedByAlly != 0;
    }
    void AfterMovement(const CA::FCanyonArenaSim&, double) override {}
    void OnEmission(const CA::FCanyonArenaSim&, const CA::FCanyonMech& Self, int, CA::ERegion, const char*,
                    const TimberWolf::FEmission&, double) override
    {
        ++Emissions[Self.Index];
    }
    void OnImpact(const CA::FCanyonMech& Shooter, const CA::FCanyonMech& Victim, CA::ERegion, double Amount, double) override
    {
        if (Shooter.Team != Victim.Team) Pilot.NoteEnemyDamage(Shooter.Index, Amount);
    }
};

struct FOpening
{
    std::array<CA::FVec, 2> Drop{}, Forward{};
    std::array<bool, 2> Contact{};
    std::array<int, 2> Leg{};
    std::array<bool, CA::kMaxMechs> SeatContact{};
    std::array<int, CA::kMaxMechs> SoloLeg{};

    explicit FOpening(const CA::FCanyonArenaSim& Sim)
    {
        for (const auto& M : Sim.GetMechs())
        {
            Drop[M.Team] = Drop[M.Team] + M.Position * (1. / Sim.GetTeamSize());
            Forward[M.Team] = Forward[M.Team] + CA::Direction(M.LegYaw, 0.);
        }
        for (auto& V : Forward) V = V * (1. / CA::Length2D(V));
    }

    void Update(CA::FCanyonArenaSim& Sim)
    {
        auto& Mechs = Sim.GetMechsMutable();
        for (const auto& M : Mechs)
        {
            if (!M.Alive() || !M.ReactorOnline() || SeatContact[M.Index]) continue;
            for (const auto& E : Mechs)
            {
                const int J = E.Index;
                if (E.Team == M.Team) continue;
                if (M.EnemySeenDirect[J] || M.SensorContact[J] || M.EnemySpottedByAlly[J] || M.LastTrackFromCallout[J])
                {
                    SeatContact[M.Index] = true;
                    Contact[M.Team] = true;
                    break;
                }
            }
        }
        std::array<bool, 2> Arrived{};
        for (auto& M : Mechs)
        {
            const int Side = M.Team;
            const bool Shared = Sim.CommsOn(Side);
            const int CurrentLeg = Shared ? Leg[Side] : SoloLeg[M.Index];
            M.bLiveWaypoint = !SeatContact[M.Index];
            M.LiveWaypoint = CurrentLeg % 2 ? Sim.GetMap().ThetaObjective() :
                Drop[Side] + Forward[Side] * (35000. * (1. + .5 * (CurrentLeg / 2)));
            if (M.bLiveWaypoint && M.Alive() && CA::Length2D(M.Position - M.LiveWaypoint) < 12000.)
            {
                if (Shared) Arrived[Side] = true;
                else ++SoloLeg[M.Index];
            }
        }
        for (int Side = 0; Side < 2; ++Side) Leg[Side] += Arrived[Side];
    }
};

void CsvString(const char* S)
{
    std::putchar('"');
    for (; *S; ++S)
    {
        if (*S == '"') std::putchar('"');
        std::putchar(*S);
    }
    std::putchar('"');
}

void Sample(const CA::FCanyonArenaSim& Sim, const CA::FCanyonMech& Self, const FTrial& Trial, const FOptions& O,
            const FOpening& Opening, const WM::FEngagementIntent& Intent, double Travel)
{
    int Direct = 0, SeenBy = 0, TrackedBy = 0, Cover = 0;
    const int Target = Self.SelectedEnemyIdx;
    for (const auto& M : Sim.GetMechs())
    {
        if (M.Team == Self.Team)
        {
            if (M.Index != Self.Index && Sim.IsCoveringAlly(M, Target)) ++Cover;
        }
        else if (M.Alive())
        {
            Direct += Self.EnemySeenDirect[M.Index];
            SeenBy += M.EnemySeenDirect[Self.Index];
            TrackedBy += M.EnemySeenDirect[Self.Index] && M.SelectedEnemyIdx == Self.Index;
        }
    }
    const auto& Buddy = Sim.GetMechs()[Self.Index ^ 1];
    std::printf("%d,%.3f,%d,", O.Seed, Sim.GetTime(), Self.Index);
    CsvString(Self.Build.Name);
    std::printf(",%d,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%s,%s,%.3f,%.3f,%.3f,%d,%d,%.3f,%d,%d\n",
        Self.Build.Loadout.Chassis().MaxTons, CA::RoleName(Self.Build.Role), Self.Alive(), int(Opening.Contact[Self.Team]),
        Direct, Target, Target >= 0 && Self.EnemySeenDirect[Target], Cover, Sim.IsCoveringAlly(Buddy, Target), SeenBy, TrackedBy,
        CA::Length2D(Self.Position - Buddy.Position) * .01, Travel, Self.Speed * .01, Self.Position.X * .01, Self.Position.Y * .01,
        Self.LegYaw, WM::OptionName(Trial.Pilot.Active(Self.Index)), Intent.Name, Self.EnemyDamageDealt, Self.DamageTakenHull,
        Self.DamageTakenShield, Trial.BlockedTicks[Self.Index], Trial.Emissions[Self.Index], Self.FriendlyDamageDealt, Self.bGrounded, int(Opening.SeatContact[Self.Index]));
}

void Run(CA::FCanyonMap& Map, const FOptions& O)
{
    CA::FCanyonArenaSim Sim(&Map, O.Seed);
    auto Ids = Lineups(Sim.GetRoster(), O);
    if (!Sim.ResetSkirmishMatch(O.TeamSize, O.Seed, &Ids, MechBot::FSkill::Elite()))
        throw std::runtime_error("Official skirmish start unavailable");
    Sim.SetMatchSeconds(O.MatchSeconds);
    Sim.TacticsV2 = {false, false};
    const auto Radio = O.Radio ? CA::ECanyonComms::Callouts : CA::ECanyonComms::Off;
    Sim.TeamComms = {Radio, Radio};
    for (auto& D : Sim.Doctrine) D.bMotorJink = false;
    FTrial Trial;
    Sim.MatchObserver = &Trial;
    Sim.PoptartHook = &Trial;
    std::ofstream Events;
    if (!O.Events.empty())
    {
        Events.open(O.Events);
        if (!Events) throw std::runtime_error("Cannot write " + O.Events);
    }
    WM::FHeaderInfo Info;
    Info.TeamSize = O.TeamSize;
    Info.Seed = O.Seed;
    Info.MatchSeconds = O.MatchSeconds;
    Info.Pilots = {"wingmate", "wingmate"};
    Trial.Pilot.Configure(Sim, {true, true}, true, {}, [&](const std::string& Line) {
        if (Events.is_open()) Events << Line << '\n';
    }, Info, {});

    FOpening Opening(Sim);
    const auto& Mechs = Sim.GetMechs();
    std::array<CA::FVec, CA::kMaxMechs> Previous{};
    std::array<double, CA::kMaxMechs> Travel{};
    std::array<WM::FEngagementIntent, CA::kMaxMechs> Intent{};
    std::vector<CA::FTacticalAction> Actions(Mechs.size());
    std::vector<CA::FTacticalAction*> Pointers;
    for (const auto& M : Mechs)
    {
        Previous[M.Index] = M.Position;
        Pointers.push_back(&Actions[M.Index]);
    }
    std::puts("seed,t,seat,build,tons,role,alive,contact,direct,target,direct_target,cover,buddy_cover,seenby,trackedby,gap_m,travel_m,speed_mps,x_m,y_m,yaw,option,intent,damage,hull_loss,armor_loss,blocked_ticks,emissions,friendly_dmg,grounded,seat_contact");
    for (int Step = 0; ; ++Step)
    {
        const double Now = Sim.GetTime();
        Opening.Update(Sim);
        const bool End = Sim.IsDone() || Now + 1.e-6 >= O.Seconds;
        std::array<int, 2> Alive{};
        for (const auto& M : Mechs)
        {
            Alive[M.Team] += M.Alive();
            Travel[M.Index] += CA::Length2D(M.Position - Previous[M.Index]) * .01;
            Previous[M.Index] = M.Position;
            if (Step % 6 == 0 || End)
                Sample(Sim, M, Trial, O, Opening, Intent[M.Index], Travel[M.Index]);
        }
        if (End)
        {
            Trial.Pilot.SetMatch({O.MatchSeconds - Now, Alive, Now});
            Trial.Pilot.Finish(Now, Sim.IsDone() ? Sim.WinningTeam() : -2, Sim.IsDone() ? "match_end" : "sample_end");
            break;
        }
        for (const auto& M : Mechs)
        {
            if (!M.Alive()) continue;
            Actions[M.Index] = Intent[M.Index].Decide(Sim, M.Index, Now);
            Trial.Pilot.SetBaseIntent(M.Index, Intent[M.Index].Name, Actions[M.Index].MoveForward < 0.f, Intent[M.Index].TrackedSeat);
            Trial.Pilot.Shape(M.Index, Actions[M.Index]);
        }
        Trial.Pilot.SetMatch({O.MatchSeconds - Now, Alive, Now});
        Sim.Step(Actions);
        Trial.Pilot.Update(Sim.GetTime(), Pointers);
    }
    if (Events.is_open() && !Events.flush()) throw std::runtime_error("Failed writing " + O.Events);
}

} // namespace

int main(int Argc, char** Argv)
{
    try
    {
        const auto Options = ReadOptions(Argc, Argv);
        CA::FCanyonMap Map;
        if (!Map.LoadFromBinary(Argv[1])) throw std::runtime_error("Could not load tactical map");
        Map.Geometry = CA::FCanyonGeometryDB::Load(Argv[2]);
        if (!Map.Geometry) throw std::runtime_error("Could not load fitted hit geometry");
        Run(Map, Options);
        if (std::fflush(stdout) != 0) throw std::runtime_error("Failed writing sampled seats");
    }
    catch (const std::exception& E)
    {
        std::fprintf(stderr, "%s\n", E.what());
        return 1;
    }
}
