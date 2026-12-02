// The same cockpit history must give the same decision when unseen enemies move.
// A human wingmate and the opposing reference pilot retain ownership of their commands.
#include "CanyonWingmate.h"
#include "CanyonWingmateIntent.h"
#include <cstdio>
#include <cstdlib>

namespace WM = CanyonWingmate;
namespace CA = CanyonAI2017;

static void Require(bool Ok, const char* Message)
{
    if (!Ok) { std::fprintf(stderr, "%s\n", Message); std::exit(1); }
}

static std::vector<std::string> Observe(CA::FCanyonArenaSim Sim, bool PerturbHiddenState, bool Enable)
{
    auto& Mechs = Sim.GetMechsMutable();
    auto& Viewer = Mechs[1];
    Viewer.NavigationContact = Viewer.SelectedEnemyIdx = -1;
    Viewer.EnemySeenDirect = {};
    Viewer.EnemySpottedByAlly = {};
    Viewer.LastEnemySeenTime.fill(-1000.);
    if (PerturbHiddenState)
    {
        for (int I : {2, 3})
        {
            Mechs[I].Position.X += 31000.;
            Mechs[I].Position.Y -= 62000.;
            Mechs[I].LegYaw += 111.;
            for (auto& Cycle : Mechs[I].Arsenal.Cycles) Cycle.ReadyAt += 18.;
        }
    }
    WM::FController Controller;
    std::vector<WM::FSeatLive> Live(4);
    Live[0].bBot = false;
    std::vector<std::string> Decisions;
    auto Capture = [&](const std::string& Line)
    {
        if (Line.find("\"k\":\"decision\"") != std::string::npos && Line.find("\"seat\":1,") != std::string::npos)
            Decisions.push_back(Line);
        Require(!(Line.find("\"k\":\"decision\"") != std::string::npos && Line.find("\"seat\":0,") != std::string::npos),
                "The human seat emitted a bot decision");
    };
    WM::FHeaderInfo Info;
    Require(Controller.Configure(Sim, {Enable, false}, true, {}, Capture, Info, Live), "Recorder did not start");
    std::vector<CA::FTacticalAction> Actions(4);
    std::vector<CA::FTacticalAction*> Pointers{nullptr, &Actions[1], &Actions[2], &Actions[3]};
    for (int Step = 0; Step < 10; ++Step)
    {
        double Time = 4. + Step * .5;
        Sim.SetLiveClock(Time);
        Controller.Update(Time, Pointers);
        for (int I : {0, 2, 3})
        {
            Require(!Controller.Controls(I) && !Controller.OwnsDecision(I), "Unassigned seat was controlled");
            MechBot::FCommand Cmd;
            Cmd.Drive = -.44f;
            Require(!Controller.Steer(I, Cmd, Time) && Cmd.Drive == -.44f, "Unassigned motor changed");
        }
        if (!Enable) Require(!Controller.OwnsDecision(1), "Recording took control");
    }
    Controller.Finish(9., -2, "shutdown");
    Require(!Decisions.empty(), "Missing wingmate observations");
    return Decisions;
}

// Hold the cockpit view and weapon cycles fixed while varying the lane or public score.
static std::string TradeDecision(CA::FCanyonArenaSim Sim, bool ClearLane, double Reload, std::array<int, 2> Score)
{
    auto& Mechs = Sim.GetMechsMutable();
    auto& Pilot = Mechs[1];
    Pilot.Position = {47211.88, 23987.20, 0};
    Pilot.Position.Z = Sim.GetMap().FloorHeightCm(Pilot.Position.X, Pilot.Position.Y);
    Mechs[0].Position = Pilot.Position + CA::FVec{0., 8000., 0.};
    auto Contact = CA::FVec{14565.94, 32378.45, 0.};
    Contact.Z = Sim.GetMap().FloorHeightCm(Contact.X, Contact.Y);
    Pilot.LegYaw = CA::YawOf(Contact - Pilot.Position);
    Pilot.SelectedEnemyIdx = Pilot.NavigationContact = 2;
    Pilot.EnemySeenDirect = {};
    Pilot.EnemySeenDirect[2] = true;
    Pilot.DelayedEnemyPos[2] = Contact;
    Pilot.LastEnemySeenTime[2] = 5.;
    Pilot.bGrounded = true;
    for (auto& Cycle : Pilot.Arsenal.Cycles)
    {
        Cycle.ReadyAt = Pilot.Arsenal.Time + Reload;
        Cycle.CycleLength = 1.;
    }
    Sim.LiveDirectFireLane = [ClearLane](int, int, int){ return ClearLane; };
    Sim.SetLiveClock(5.);
    WM::FGeometry Geometry;
    Geometry.Clear = [ClearLane](CA::FVec, CA::FVec){ return ClearLane; };
    WM::FController Controller;
    std::string Decision;
    std::vector<WM::FSeatLive> Live(4);
    Live[0].bBot = false;
    Controller.Configure(Sim, {true, false}, true, Geometry, [&](const std::string& Record)
    {
        if (Record.find("\"k\":\"decision\"") != std::string::npos && Record.find("\"seat\":1,") != std::string::npos)
            Decision = Record;
    }, {}, Live);
    WM::FMatchPublic Hud;
    Hud.SecondsLeft = 12.;
    Hud.Alive = Score;
    Controller.SetMatch(Hud);
    std::vector<CA::FTacticalAction> Acts(4);
    Controller.Update(5., {nullptr, &Acts[1], &Acts[2], &Acts[3]});
    Require(!Decision.empty(), "Missing trade decision");
    return Decision;
}

static void CheckTargetMemory(CA::FCanyonArenaSim Sim)
{
    auto& Mechs = Sim.GetMechsMutable();
    auto& Self = Mechs[1];
    Self.EnemySeenDirect[2] = Self.EnemySeenDirect[3] = true;
    Self.DelayedEnemyPos[2] = Self.Position + CA::FVec{0., 20000., 0.};
    Self.DelayedEnemyPos[3] = Self.Position + CA::FVec{0., 50000., 0.};
    Mechs[0].SharedSelection = -1;
    Sim.TeamComms[0] = CA::ECanyonComms::Callouts;
    WM::FEngagementIntent Intent;
    Intent.Decide(Sim, 1, 10.);
    Require(Intent.TrackedSeat == 2, "Initial contact should be the nearby visible mech");
    Mechs[0].SharedSelection = 3;
    Intent.Decide(Sim, 1, 10.5);
    Require(Intent.TrackedSeat == 2, "Fresh call broke an ongoing aim commitment");
    Intent.Decide(Sim, 1, 13.);
    Require(Intent.TrackedSeat == 3, "Pilot failed to join the wingmate's focus after its commitment");
}

// The airborne pilot intends to shoot seat 3, while the ordinary gunner would select the nearer seat 2.
static void CheckRidgeAim(CA::FCanyonArenaSim Sim, bool bAirborne, bool bVisible, int Preferred, int Expected)
{
    auto& Pilot = Sim.GetMechsMutable()[1];
    Pilot.bGrounded = !bAirborne;
    Pilot.EnemySeenDirect[2] = true;
    Pilot.EnemySeenDirect[3] = bVisible;
    Pilot.DelayedEnemyPos[2] = Pilot.Position + CA::FVec{15000., 0., 0.};
    Pilot.DelayedEnemyPos[3] = Pilot.Position + CA::FVec{45000., 0., 0.};
    Pilot.LastEnemySeenTime[2] = Pilot.LastEnemySeenTime[3] = 10.;
    Pilot.EarliestVisualShot[2] = Pilot.EarliestVisualShot[3] = 11.;
    Sim.SetLiveClock(10.);
    CA::FCanyonFireTrace Trace;
    const auto Command = Sim.TranslateTacticalAction(Pilot, {}, 1./60., &Trace, Preferred);
    Require(Trace.Target == Expected && Pilot.SelectedEnemyIdx == Expected, "Ridge gunner selected the wrong contact");
    Require(Trace.bRidgeAimOverride == (Expected == 3), "Unexpected ridge target override");
    Require(Command.TappedGroups == 0 && Command.ChargedReleaseMounts == 0 &&
            std::string(Trace.Gate) == "visual_reaction", "Ridge priority bypassed the reaction gate");
}

static void CheckOpeningPace(CA::FCanyonArenaSim& Sim, int Fit)
{
    const std::vector<int> Fits(16, Fit);
    Sim.ResetMatch(8, true, &Fits);
    auto& Wing = Sim.GetMechsMutable()[0];
    auto& Pilot = Sim.GetMechsMutable()[1];
    Pilot.Position = Wing.Position + CA::FVec{15000., 0., 0.};
    Pilot.LegYaw = 180.;
    Pilot.TorsoYaw = 0.;
    Pilot.Pitch = static_cast<float>(CA::PitchOf(Wing.Eye() - Pilot.Eye()));
    Require(Sim.SeesFriendlyMarker(Pilot, Wing), "Pacing fixture needs a personally visible wingmate");
    Pilot.LiveWaypoint = Pilot.Position + CA::FVec{30000., 0., 0.};
    Pilot.bLiveWaypoint = true;
    Wing.Speed = 0.;
    Sim.TeamComms[0] = CA::ECanyonComms::Callouts;
    WM::FController Controller;
    std::vector<WM::FSeatLive> Live(16);
    Live[0].bBot = false;
    Controller.Configure(Sim, {true, false}, true, {}, [](const auto&){}, {}, Live);
    std::vector<CA::FTacticalAction*> Actions(16);
    Sim.SetLiveClock(1.);
    Controller.Update(1., Actions);
    const auto Drive = [&](int Seat, float Requested)
    {
        MechBot::FCommand Command;
        Command.Drive = Requested;
        Command.Steer = -.35f;
        Controller.Steer(Seat, Command, 1.1);
        Require(Command.Steer == -.35f, "Buddy pacing changed steering");
        return Command.Drive;
    };
    Require(Drive(1, .8f) < .8f && Drive(1, .8f) > 0.f, "Leading buddy should ease off but continue scouting");
    Require(Drive(1, -.6f) == -.6f, "Buddy pacing changed reverse");
    Require(Drive(0, .8f) == .8f, "Buddy pacing took over the player");
    Pilot.LiveWaypoint = Wing.Position;
    Require(Drive(1, .8f) == .8f, "Trailing buddy should close normally");
    Pilot.LiveWaypoint = Pilot.Position + CA::FVec{30000., 0., 0.};
    Pilot.bLiveWaypoint = false;
    Require(Drive(1, .8f) == .8f, "Opening speed cap persisted after contact");
    Pilot.bLiveWaypoint = true;
    Sim.TeamComms[0] = CA::ECanyonComms::Off;
    Require(Drive(1, .8f) == .8f, "Pilot used an unavailable radio fix");
}

static void CheckMatchSeats(CA::FCanyonArenaSim& Sim, int TeamSize, int Fit, bool bWatch)
{
    const int N = 2 * TeamSize;
    const std::vector<int> Fits(N, Fit);
    Sim.ResetMatch(TeamSize, true, &Fits);
    WM::FController Controller;
    WM::FHeaderInfo Info;
    Info.TeamSize = TeamSize;
    std::vector<WM::FSeatLive> Live(N);
    Live[0].bBot = bWatch;
    std::vector<std::string> Trace;
    Controller.Configure(Sim, {true, true}, true, {}, [&](const std::string& Line){ Trace.push_back(Line); }, Info, Live);
    Require(!Trace.empty(), "Missing match header");
    const auto& Header = Trace.front();
    std::vector<CA::FTacticalAction> Actions(N);
    std::vector<CA::FTacticalAction*> Commands(N);
    for (int I = 0; I < N; ++I)
    {
        const bool bBot = bWatch || I != 0;
        if (bBot) Commands[I] = &Actions[I];
        Require(Controller.Controls(I) == bBot, "Wrong match seat ownership");
        auto Start = Header.find("\"seat\":" + std::to_string(I) + ",");
        Require(Start != std::string::npos, "Missing seat in match trace");
        const auto Seat = Header.substr(Start, Header.find('}', Start) - Start);
        Require(Seat.ends_with("\"ally\":" + std::to_string(I ^ 1)), "Incorrect wingmate assignment within a lance");
    }
    auto& Eye = Sim.GetMechsMutable()[0];
    Eye.EnemySeenDirect.fill(false);
    Eye.SensorContact.fill(false);
    Eye.EnemySpottedByAlly.fill(false);
    Eye.EnemySeenDirect[TeamSize] = true;
    Eye.SensorContact[TeamSize + 1] = true;
    Eye.EnemySpottedByAlly[TeamSize] = true;
    Sim.SetLiveClock(1.);
    Controller.Update(1., Commands);
    Sim.SetLiveClock(1.1);
    Controller.Update(1.1, Commands);
    Sim.SetLiveClock(1.3);
    Controller.Update(1.3, Commands);
    int HumanSamples = 0;
    for (const auto& Line : Trace)
    {
        if (Line.find(R"("k":"human_view")") == std::string::npos) continue;
        ++HumanSamples;
        const std::string Known = R"("sight":)" + std::to_string(1 << TeamSize) +
            R"(,"radar":)" + std::to_string(1 << (TeamSize + 1)) +
            R"(,"allied_r":)" + std::to_string(1 << TeamSize) + ",";
        Require(Line.find(Known) != std::string::npos, "Player trace confused sight, radar and allied R evidence");
        Require(Line.find(R"("charged":)") != std::string::npos, "Player trace omitted its Gauss charge state");
    }
    Require(HumanSamples == (bWatch ? 0 : 2), "Expected a quarter-second cockpit sample only for the player seat");
    for (int I = 0; I < N; ++I)
    {
        const std::string SeatKey = "\"seat\":" + std::to_string(I) + ",";
        const bool bDecision = std::any_of(Trace.begin(), Trace.end(), [&](const auto& Line) {
            return Line.find("\"k\":\"decision\"") != std::string::npos && Line.find(SeatKey) != std::string::npos;
        });
        Require(bDecision == (bWatch || I != 0), "Missing bot decision or unexpected human decision");
    }
    Controller.NoteEnemyDamage(N - 1, 10.);
    Controller.Finish(1., -1, "test");
    Require(Trace.back().find("\"dealt_hook\":1") != std::string::npos, "Last seat's damage was not recorded");
}

static void CheckAirborneTarget(CA::FCanyonArenaSim Sim)
{
    Sim.SetLiveClock(5.);
    auto& Mechs = Sim.GetMechsMutable();
    auto& Self = Mechs[0];
    Self.EnemySeenDirect[2] = Self.EnemySeenDirect[3] = true;
    Self.DelayedEnemyPos[2] = Self.Position + CA::FVec{0., 10000., 0.};
    Self.DelayedEnemyPos[3] = Self.Position + CA::FVec{0., 50000., 0.};
    Self.LastEnemySeenTime[2] = Self.LastEnemySeenTime[3] = 5.;
    Mechs[1].SharedSelection = -1;
    Self.EarliestVisualShot[3] = 5.2;
    const auto Sample = [&](int Preferred)
    {
        // Take each reading on the same pilot state, before the sample's aim intent is applied.
        auto Pilot = Self;
        CA::FCanyonFireTrace Trace;
        const auto Cmd = Sim.TranslateTacticalAction(Pilot, {}, 1. / 30., &Trace, Preferred);
        Require(Trace.Target == Pilot.SelectedEnemyIdx && Trace.Target == Pilot.NavigationContact &&
                Trace.Target == Pilot.IntentVictim, "Ridge aim and movement selected different enemies");
        if (Trace.Target == 3)
            Require(!Cmd.Trigger && !Cmd.TappedGroups && !Cmd.ChargedReleaseMounts, "Ridge request bypassed visual reaction");
        return Trace.Target;
    };
    Self.bGrounded = false;
    Require(Sample(-1) == 2 && Sample(3) == 3, "Airborne pilot did not acquire its visible committed target");
    Require(Sample(1) == 2 && Sample(40) == 2, "Invalid ridge target changed normal aim");
    Self.bGrounded = true;
    Require(Sample(3) == 2, "Grounded pilot retained its airborne target preference");
    Self.bGrounded = false;
    Self.EnemySeenDirect[3] = false;
    Self.EnemySpottedByAlly[3] = true;
    Require(Sample(3) == 2, "A radio report alone took over the airborne gunner");
    Self.EnemySeenDirect[3] = true;
    Self.IntentVictim = 2;
    Self.Arsenal.Cycles[0].BurnLeft = .1;
    Require(Sample(3) == 2, "Ridge preference redirected an ongoing beam");
}

int main()
{
    CA::FCanyonMap Map;
    Require(Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin"), "Missing survey");
    Map.Geometry = CA::FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    Require(bool(Map.Geometry), "Missing fitted geometry");
    const auto Roster = CA::GetCurated2017Roster();
    CA::FCanyonArenaSim Sim(&Map, 942511, Roster);
    const std::vector<int> Fits(4, [&]{
        for (int I = 0; I < static_cast<int>(Roster.size()); ++I)
            if (std::string(Roster[I].Name) == "JM6-DD 3xUAC5") return I;
        return -1;
    }());
    Require(Fits[0] >= 0, "Missing Jager fit");
    Sim.ResetMatch(2, true, &Fits);
    Require(TradeDecision(Sim, true, 0., {2, 2}).find("\"trade\":\"ok\"") != std::string::npos, "Clear, ready trade was rejected");
    Require(TradeDecision(Sim, false, 0., {2, 2}).find("\"trade\":\"no_lane\"") != std::string::npos, "Blocked muzzle accepted as a trade");
    Require(TradeDecision(Sim, true, .8, {2, 1}).find("\"trade\":\"recycling\"") != std::string::npos, "Late lead ignored the reload");
    Require(TradeDecision(Sim, true, .8, {1, 2}).find("\"trade\":\"ok\"") != std::string::npos, "Late deficit failed to anticipate the reload");
    CheckRidgeAim(Sim, true, true, 3, 3);
    CheckRidgeAim(Sim, true, false, 3, 2);
    CheckRidgeAim(Sim, false, true, 3, 2);
    CheckRidgeAim(Sim, true, true, -1, 2);
    CheckTargetMemory(Sim);
    CheckAirborneTarget(Sim);
    Observe(Sim, false, false);
    const auto Base = Observe(Sim, false, true);
    Require(Base == Observe(Sim, true, true), "Hidden enemy state changed the selected pilot's trace");
    CheckOpeningPace(Sim, Fits[0]);
    for (int TeamSize : {2, 8})
        for (bool bWatch : {false, true}) CheckMatchSeats(Sim, TeamSize, Fits[0], bWatch);
    std::puts("Wingmate observation, reciprocal pairing, play and watch ownership checks passed");
}
