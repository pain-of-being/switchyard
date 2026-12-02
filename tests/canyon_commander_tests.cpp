#include "CanyonCommander.h"
#include <stdexcept>

using namespace CanyonAI2017;

void Check(bool Passed, const char* What)
{
    if (!Passed) throw std::runtime_error(What);
}

int main(int argc, char** argv)
{
    Check(argc <= 2, "expected at most one map path");
    FCanyonMap Map;
    const char* MapPath = argc == 2 ? argv[1] : "Content/CanyonAI/canyon_tactical_map.bin";
    Check(Map.LoadFromBinary(MapPath), "map");
    FCanyonArenaSim Sim(&Map, 971419);
    Sim.ResetMatch(8, true, nullptr, MechBot::FSkill::Elite());
    Sim.SetLiveClock(20.);
    auto& Walkers = Sim.GetMechsMutable();
    const FVec Start = Walkers[0].Position;
    for (auto& M : Walkers)
    {
        M.Position = {};
        M.EnemySeenDirect.fill(false);
        M.LastEnemySeenTime.fill(-100.);
    }

    FCanyonCommander Cmd;
    Check(!Cmd.Parse(".7,50,0,2"), "accepted an out-of-range support distance");
    Check(!Cmd.Parse(".7,165,0,2extra"), "accepted trailing config text");
    Check(Cmd.Parse("1,100,0,2"), "rejected a valid config");
    const int Enemy = 8;
    const auto Empty = Cmd.Plan(Sim, 0);
    Check(Empty.Focus < 0, "an unreported opponent received a focus order");
    Check(std::none_of(Empty.Press.begin(), Empty.Press.end(), [](bool B) { return B; }), "pressed without a contact");

    for (int Seat = 0; Seat < 8; ++Seat)
    {
        Walkers[Seat].EnemySeenDirect[Enemy] = true;
        Walkers[Seat].LastEnemySeenTime[Enemy] = 19.9;
        Walkers[Seat].DelayedEnemyPos[Enemy] = {5000., 0., 0.};
    }
    const auto Formed = Cmd.Plan(Sim, 0);
    Check(Formed.Focus == Enemy, "failed to focus a recent shared contact");
    Check(std::any_of(Formed.Press.begin(), Formed.Press.end(), [](bool B) { return B; }), "failed to order a supported press");
    Walkers[Enemy].Position = {900000., 700000., 0.};
    const auto EnemyMoved = Cmd.Plan(Sim, 0);
    Check(Formed.Focus == EnemyMoved.Focus && Formed.Press == EnemyMoved.Press && Formed.RallyWing == EnemyMoved.RallyWing,
          "the commander used hidden enemy coordinates");

    int Isolated = -1;
    for (int Seat = 0; Seat < 8; ++Seat)
    {
        auto& M = Walkers[Seat];
        M.DelayedEnemyPos[Enemy] = {45000., 0., 0.};
        if (M.Build.WeightClass == EWeightClass::Light) Check(!Formed.Press[Seat], "ordered a light to join the line");
        else Isolated = Seat;
    }
    Check(Isolated >= 0, "fixture lacks a line mech");
    Walkers[Isolated].Position = {20000., 0., 0.};
    const auto Split = Cmd.Plan(Sim, 0);
    Check(Split.RallyWing[Isolated] >= 0 && Split.RallyWing[Isolated] != Isolated, "did not rally a separated lead pilot");
    Check(std::none_of(Split.Press.begin(), Split.Press.end(), [](bool B) { return B; }), "pressed during a rally");

    Check(!Cmd.Parse("0,200,0,0,1,12,.4,1.1"), "accepted excessive hold cap");
    Check(Cmd.Parse("0,230,-1,2,1,0,.40,.32"), "rejected engagement commander configuration");
    for (int Seat = 0; Seat < 8; ++Seat)
    {
        Walkers[Seat].Position = Start;
        Walkers[Seat].EnemySeenDirect[Enemy] = false;
    }
    FVec Report{};
    std::vector<int> Covers;
    for (int Heading = 0; Heading < 360 && Covers.size() < 2; Heading += 30)
    {
        Report = Start + Direction(Heading, 0.) * 6500.;
        Covers.clear();
        for (int Seat = 0; Seat < 8; ++Seat)
            if (Walkers[Seat].Build.WeightClass != EWeightClass::Light &&
                Cmd.HasReadyLane(Map, Walkers[Seat], Report))
                Covers.push_back(Seat);
    }
    Check(Covers.size() >= 2, "fixture could not find a clear shared firing lane");
    for (int Seat : Covers)
    {
        Walkers[Seat].EnemySeenDirect[Enemy] = true;
        Walkers[Seat].DelayedEnemyPos[Enemy] = Report;
    }
    const auto Covered = Cmd.Plan(Sim, 0);
    const int Pilot = Covers.front();
    Check(Covered.PressTarget[Pilot] == Enemy && Covered.CoverWing[Pilot] != Pilot, "missed confirmed wingman cover");
    Walkers[Enemy].Position = Start + FVec{800000., 120000., 0.};
    const auto CoveredAfterMove = Cmd.Plan(Sim, 0);
    Check(Covered.PressTarget == CoveredAfterMove.PressTarget && Covered.Focus == CoveredAfterMove.Focus,
          "engagement planner saw hidden enemy movement");
    for (int Seat : Covers)
        if (Seat != Pilot) Walkers[Seat].EnemySeenDirect[Enemy] = false;
    const auto Alone = Cmd.Plan(Sim, 0);
    Check(!Alone.Press[Pilot] && Alone.HoldCap[Pilot] < .33f, "did not check unsupported advance");
    Walkers[Pilot].LastEnemySeenTime[Enemy] = 17.;
    const auto Stale = Cmd.Plan(Sim, 0);
    Check(Stale.Focus < 0 && Stale.HoldCap[Pilot] == 1.f, "issued orders based on a stale sighting");

    Sim.TeamComms[0] = ECanyonComms::Off;
    Check(Cmd.Plan(Sim, 0).Focus < 0, "issued focus with radio off");
    Check(Cmd.Parse("off") && !Cmd.Enabled, "off did not disable commander");
}
