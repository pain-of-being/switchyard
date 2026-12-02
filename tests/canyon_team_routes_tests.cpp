// Exercise the shared movement command against three locations on the shipped Canyon navigation survey.
#include <cstdio>
#include "CanyonTeacherV2.h"
#include "../tools/mech-ai/CanyonFitTrials.h"

using namespace CanyonAI2017;

namespace
{
// ResetMatch samples contacts for the random drop. Discard that picture when moving seats to a drill.
void Place(FCanyonMech& M, FVec Position, double Yaw)
{
    const auto Build = M.Build;
    M.Init(M.Index, M.Team, Build, Position, Yaw, MechBot::FSkill::Elite(), 37 + M.Index);
}

struct FResult
{
    MechBot::FCommand Command;
    int HighLegs;
    double YieldSeconds;
    FVec Shoulder;
};

FResult Drive(const FCanyonMap& Map, FVec Position, double AllyGap, bool bRoutes, bool bV2 = true, double WingmanYaw = 0.)
{
    FCanyonArenaSim Sim(&Map, 37, GetCanyonFitPool().Builds);
    Sim.ResetMatch(2, true);
    Sim.Doctrine[0].bTeamRoutes = bRoutes;
    Sim.TacticsV2[0] = bV2;
    auto& Mechs = Sim.GetMechsMutable();
    auto& Pilot = Mechs[0];
    auto& Wingman = Mechs[1];
    Position.Z = Map.FloorHeightCm(Position.X, Position.Y);
    Place(Pilot, Position, 0.);
    Pilot.bLiveWaypoint = true;
    Pilot.LiveWaypoint = Position + FVec{25000., 0., 0.};
    const double X = Position.X + AllyGap;
    Place(Wingman, {X, Position.Y, Map.FloorHeightCm(X, Position.Y)}, WingmanYaw);

    FTacticalAction Walk{};
    Walk.MoveForward = 1.f;
    auto Command = Sim.TranslateTacticalAction(Pilot, Walk, FCanyonArenaSim::PhysicsDt);
    return {Command, Pilot.HighRouteLegs, Pilot.TrafficYieldSeconds, Pilot.HighRoutePoint};
}
struct FLanceRun { double CrowdedPairSeconds = 0., RearProgressM = 0.; };

FLanceRun DriveLance(const FCanyonMap& Map, bool bRoutes)
{
    FCanyonArenaSim Sim(&Map, 37, GetCanyonFitPool().Builds);
    Sim.ResetMatch(4, true);
    Sim.TacticsV2[0] = true;
    Sim.Doctrine[0].bTeamRoutes = bRoutes;
    auto& Mechs = Sim.GetMechsMutable();
    std::vector<FTacticalAction> Actions(8);
    for (auto& M : Mechs)
    {
        const double X = M.Team == 0 ? 70200. + M.Index * 1800. : -90000. + M.Index * 2500.;
        const double Y = M.Team == 0 ? -110200. : 70000.;
        Place(M, Map.FindNearestWalkable(X, Y), 0.);
        M.bLiveWaypoint = true;
        M.LiveWaypoint = {95200., -110200., 0.};
        Actions[M.Index].FireChoice = 0;
    }
    const FVec Start = Mechs[0].Position;
    FLanceRun R;
    for (int I = 0; I < 81; ++I)
    {
        for (int J = 0; J < 4; ++J) Actions[J].MoveForward = J == 3 && I < 36 ? 0.f : 1.f;
        Sim.Step(Actions);
        for (int A = 0; A < 4; ++A)
            for (int B = A + 1; B < 4; ++B)
            {
                const double Footprint = 480. * (Mechs[A].ChassisScale + Mechs[B].ChassisScale);
                if (Length2D(Mechs[A].Position - Mechs[B].Position) < Footprint + 250.)
                    R.CrowdedPairSeconds += Sim.PhysicsDt * Sim.ActionRepeat;
            }
    }
    R.RearProgressM = (Mechs[0].Position.X - Start.X) * .01;
    return R;
}
// Four approaches converge on one open junction. Comparing initial commands and actual exits
// catches both reciprocal metering and a controller that leaves everybody moving in place.
int CrossJunction(const FCanyonMap& Map, bool bRoutes)
{
    FCanyonArenaSim Sim(&Map, 107, GetCanyonFitPool().Builds);
    Sim.ResetMatch(4, true);
    Sim.TacticsV2[0] = true;
    Sim.Doctrine[0].bTeamRoutes = bRoutes;
    auto& Mechs = Sim.GetMechsMutable();
    std::vector<FTacticalAction> Actions(8);
    const FVec Junction{-133400., -133400., 0.};
    for (auto& M : Mechs)
    {
        if (M.Team == 1) { Place(M, Map.FindNearestWalkable(80000. + 2500. * M.Index, 70000.), 0.); continue; }
        M.LegYaw = 90. * M.Index;
        const FVec Lane = Direction(M.LegYaw, 0.);
        const FVec Right{-Lane.Y, Lane.X, 0.};
        const FVec Start = Junction - Lane * (2200. + 350. * M.Index) + Right * 400.;
        Place(M, Map.FindNearestWalkable(Start.X, Start.Y), M.LegYaw);
        M.bLiveWaypoint = true;
        M.LiveWaypoint = Junction + Lane * 14000. + Right * 400.;
        Actions[M.Index].MoveForward = 1.f;
        Actions[M.Index].FireChoice = 0;
    }
    std::array<bool, 4> Cleared{};
    for (int I = 0; I < 84; ++I)
    {
        Sim.Step(Actions);
        for (int J = 0; J < 4; ++J)
            if (Dot(Mechs[J].Position - Junction, Direction(90. * J, 0.)) > 2000.) Cleared[J] = true;
    }
    return static_cast<int>(std::count(Cleared.begin(), Cleared.end(), true));
}
}

int main()
{
    FCanyonMap Map;
    if (!Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin")) return 1;
    const FVec Ramp{70200., -110200., 0.};
    const FResult Default = Drive(Map, Ramp, 1700., false);
    const FResult Queue = Drive(Map, Ramp, 1700., true);
    const FResult Lead = Drive(Map, Ramp, -1700., true);
    const FResult Pass = Drive(Map, {-143400., -125400., 0.}, 1700., true);
    const FVec Valley{-101000., 83400., 0.};
    const FResult Up = Drive(Map, Valley, -7000., true);
    const FResult Straight = Drive(Map, Valley, -7000., false);
    std::printf("ramp throttle default %.2f, follower %.2f, leader %.2f; open shoulder steer %.2f; high leg %d, gain %.1fm\n",
        Default.Command.Drive, Queue.Command.Drive, Lead.Command.Drive, Pass.Command.Steer, Up.HighLegs,
        (Up.Shoulder.Z - Map.FloorHeightCm(Valley.X, Valley.Y)) * .01);
    // A legacy motor stays frozen even when it shares a doctrine file with a v2 team.
    const auto Legacy = Drive(Map, Valley, 0., true, false);
    if (Legacy.HighLegs != 0 || Legacy.YieldSeconds != 0.) return 1;
    const auto Opposing = Drive(Map, Ramp, 1700., true, true, 180.);
    const auto Crossing = Drive(Map, Ramp, 1700., true, true, 90.);
    const int OldExits = CrossJunction(Map, false);
    const int NewExits = CrossJunction(Map, true);
    std::printf("opposing and crossing followers yield %.3f/%.3fs; four-way junction exits %d -> %d of 4\n",
                Opposing.YieldSeconds, Crossing.YieldSeconds, OldExits, NewExits);
    const auto Before = DriveLance(Map, false);
    const auto After = DriveLance(Map, true);
    std::printf("lance crowded pair-seconds %.1f -> %.1f, rear eastward progress %.1f -> %.1fm\n",
        Before.CrowdedPairSeconds, After.CrowdedPairSeconds, Before.RearProgressM, After.RearProgressM);
    return !(Opposing.YieldSeconds == 0. && Crossing.YieldSeconds == 0. && NewExits == 4 &&
             After.CrowdedPairSeconds < Before.CrowdedPairSeconds && After.RearProgressM > 10. &&
             Default.YieldSeconds == 0. && Queue.YieldSeconds > 0. && Queue.Command.Drive < Default.Command.Drive * 0.5f &&
             Lead.YieldSeconds == 0. && Lead.Command.Drive > Queue.Command.Drive &&
             Pass.YieldSeconds > 0. && std::abs(Pass.Command.Steer) > 0.5f &&
             Up.HighLegs == 1 && Up.Shoulder.Z > Map.FloorHeightCm(Valley.X, Valley.Y) + 550. &&
             Straight.HighLegs == 0 && std::abs(Straight.Command.Steer) < 0.1f);
}
