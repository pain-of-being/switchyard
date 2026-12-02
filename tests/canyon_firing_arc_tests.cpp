// Stationary torso-stop incident from match records, recreated on a surveyed firing lane.
#include "CanyonTeacherV2.h"
#include <cstdlib>
#include <cstdio>
#include <string_view>

using namespace CanyonAI2017;
namespace
{
void Check(bool ok, const char* description)
{
    if (!ok) { std::fprintf(stderr, "FAILED %s\n", description); std::exit(1); }
}

double StationaryRelease(const FCanyonMap& map, bool assist, bool startAhead, bool escape)
{
    std::vector<FCuratedBuild> roster;
    for (const auto& fit : GetCurated2017Roster())
        if (std::string_view(fit.Name).find("JM6-DD") == 0) roster.push_back(fit);
    Check(roster.size()==1, "Jager fixture fit");
    FCanyonArenaSim sim(&map, 10119, roster);
    sim.ResetMatch(1, true);
    sim.TacticsV2 = {true, true};
    sim.Doctrine[0].bFiringArc=assist;
    auto& a=sim.GetMechsMutable()[0];
    auto& b=sim.GetMechsMutable()[1];
    a.Position={47211.884914,23987.201274,0.};
    b.Position={14565.944505,32378.450968,0.};
    for (auto& m:sim.GetMechsMutable()) m.Position.Z=map.FloorHeightCm(m.Position.X,m.Position.Y);
    const double sight=YawOf(b.Position-a.Position);
    a.LegYaw=sight-(startAhead? 0.:168.);
    a.WeaponYaw=a.TorsoYaw=startAhead?0.f:a.YawAxis.TorsoLimit;
    a.Speed=b.Speed=0.;
    a.EnemySeenDirect[1]=true;
    a.DelayedEnemyPos[1]=b.Position;
    a.LastEnemySeenTime[1]=0.;
    b.LegYaw=YawOf(a.Position-b.Position);
    std::vector<FTacticalAction> acts(2);
    acts[0].FireChoice=escape?4:1;
    acts[0].TargetChoice=0;
    acts[1].FireChoice=0;
    const auto cmd=sim.TranslateTacticalAction(a,acts[0],sim.PhysicsDt);
    std::printf("assist %d, ahead %d, escape %d, steer %.2f, drive %.2f\n", assist,startAhead,escape,cmd.Steer,cmd.Drive);
    if (escape)
    {
        sim.Doctrine[0].bFiringArc=false;
        const auto ordinary=sim.TranslateTacticalAction(a,acts[0],sim.PhysicsDt);
        Check(ordinary.Steer==cmd.Steer && ordinary.Drive==cmd.Drive, "escape controls preserved");
        return -1.;
    }
    if (startAhead || !assist) Check(std::abs(cmd.Steer)<0.01, "no pivot for escape, aligned shot, or historical motor");
    else Check(cmd.Steer>0.5 && std::abs(cmd.Drive)<0.01, "pivot at zero throttle when the sight exceeds traverse");
    for (int i=0;i<60;++i)
    {
        sim.Step(acts);
        for (const auto& c : a.Arsenal.Cycles)
            if (c.LastEmission>=0.) return sim.GetTime();
    }
    return -1.;
}
}
int main()
{
    FCanyonMap map;
    Check(map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin"),"load map");
    map.Geometry=FCanyonGeometryDB::Load("Content/CanyonAI/canyon_geometry.bin");
    Check(bool(map.Geometry),"load collision geometry");
    const auto base=StationaryRelease(map,false,false,false);
    const auto candidate=StationaryRelease(map,true,false,false);
    const auto aligned=StationaryRelease(map,true,true,false);
    StationaryRelease(map,true,false,true);
    std::printf("Stationary first release within 10 s: baseline %.2f s, assisted %.2f s, aligned %.2f s\n",base,candidate,aligned);
    Check(candidate>0. && candidate<3. && (base<0. || candidate+2.0<base) && aligned>0.,
          "the body pivot brings forward the first physical release");
}
