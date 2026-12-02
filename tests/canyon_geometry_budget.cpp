// Compare equal numbers of full Sim.Step calls on the retail map. Teacher decisions, setup,
// baking and file loads are outside the timer. Alternate run order and use a paired median.
#include "MechNeuralPilot.h"
#include "../tools/mech-ai/CanyonFitTrials.h"
#include <chrono>
#include <iomanip>
#include <iostream>
#include <stdexcept>

using namespace CanyonAI2017;
namespace
{
using FClock = std::chrono::steady_clock;
struct FSample { double Seconds = 0., Damage = 0.; unsigned Steps = 0, BakedMechs = 0; };

void VerifyFittedStations(const FCanyonGeometryDB& Geometry)
{
    const auto& Builds = GetCanyonFitPool().Builds;
    unsigned Stations = 0;
    for (const auto& Build : Builds)
    {
        FCanyonBodyGeometry Body;
        Body.Bind(&Geometry, Build.Loadout);
        if (!Body.HasModel()) throw std::runtime_error(std::string("missing chassis geometry for ") + Build.Name);
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            if (!Build.Loadout.WeaponAt(Mount) && !Armory::SameId(Build.Loadout.ItemIdAt(Mount), "AMS")) continue;
            FVec Muzzle;
            if (!Body.MuzzleLocal(Mount, -1, 33., Muzzle) ||
                !std::isfinite(Muzzle.X) || !std::isfinite(Muzzle.Y) || !std::isfinite(Muzzle.Z))
                throw std::runtime_error(std::string("missing fitted muzzle on ") + Build.Name + " mount " + std::to_string(Mount));
            ++Stations;
        }
    }
    std::cout << "verified " << Stations << " fitted stations across " << Builds.size() << " parent and edited builds\n";
}

void VerifyWorldQueries(const FCanyonMap& Map)
{
    const auto& Roster = GetCurated2017Roster();
    const auto Timber = std::find_if(Roster.begin(), Roster.end(), [](const auto& B) {
        return Armory::SameId(B.Loadout.Chassis().Id, "TimberWolf");
    });
    if (Timber == Roster.end()) throw std::runtime_error("missing Timber Wolf regression fit");
    const std::vector<int> Builds(4, static_cast<int>(Timber-Roster.begin()));
    FCanyonArenaSim Arena(&Map, 93719);
    Arena.ResetMatch(2, true, &Builds);
    auto& Mechs = Arena.GetMechsMutable();
    const FVec Origin{1500., -3100., 30000.};
    for (auto& M : Mechs) { M.Position = Origin + FVec{10000.,10000.,0.}; M.LegYaw = 57.; M.TorsoYaw = 35.f; }
    const FVec Pivot{MechChassis::TorsoYawPivot.X, MechChassis::TorsoYawPivot.Y, MechChassis::TorsoYawPivot.Z};
    const auto Upper = [&](FVec P) { return Origin + RotateYaw(Pivot + RotateYaw(P-Pivot,35.),57.); };
    const FVec Start = Upper({3000.,18.,1163.2}), End = Upper({-3000.,18.,1163.2});
    Mechs[2].Position = Origin;
    Mechs[1].Position = Origin + UnitOr(End-Start, {})*1500.;
    auto Hit = Arena.TraceRange(Start, End, 0);
    if (Hit.Mech != 2 || Hit.Region != ERegion::Cockpit || std::abs(3000.-6000.*Hit.Fraction-457.23113547045) > .001)
        throw std::runtime_error("world transform, golden head shot or nearest body selection failed");
    std::swap(Mechs[1].Position,Mechs[2].Position);
    if (Arena.TraceRange(Start,End,0).Mech != 1) throw std::runtime_error("nearer ally failed to block a shot");
    Mechs[2].Position = Mechs[3].Position;
    const auto Leg = [&](FVec P) { return Origin + RotateYaw(P,57.); };
    if (Arena.TraceRange(Leg({3000.,0.,40.}),Leg({-3000.,0.,40.}),0).HasSurface())
        throw std::runtime_error("shot through the gap between the feet hit a surface");
    for (auto& M : Mechs) M.Position = {Origin.X, Origin.Y, -100000.};
    Hit = Arena.TraceRange(Origin, {Origin.X,Origin.Y,-100000.}, 0);
    if (!Hit.HasSurface() || Hit.Mech >= 0) throw std::runtime_error("terrain failed to block a shot");
}

FSample Measure(const FCanyonMap& Map)
{
    const auto& Roster = GetCurated2017Roster();
    FSample Sample;
    for (int Size : {1, 2, 4})
        for (unsigned Case = 0; Case < 12; ++Case)
        {
            const uint64_t Seed = 379807 + 1201 * Case + 113 * Size;
            std::vector<int> Builds(2 * Size);
            for (int I = 0; I < 2 * Size; ++I) Builds[I] = int((Case*11 + I*17 + Size) % Roster.size());
            FCanyonArenaSim Sim(&Map, Seed);
            std::vector<FTacticalAction> Actions(2 * Size);
            for (int Step = 0; Step < 240; ++Step)
            {
                if (Step == 0 || Sim.IsDone())
                {
                    Sim.ResetMatch(Size, Case % 3 != 2, &Builds);
                    for (const auto& M : Sim.GetMechs()) Sample.BakedMechs += M.Body.HasModel();
                }
                for (const auto& M : Sim.GetMechs())
                    if (M.Alive()) Actions[M.Index] = FCanyonHeuristicTeacher::Decide(Sim, M.Index, Sim.GetTime());
                const auto Start = FClock::now();
                Sim.Step(Actions);
                Sample.Seconds += std::chrono::duration<double>(FClock::now() - Start).count();
                ++Sample.Steps;
                if (Step == 239 || Sim.IsDone())
                    for (const auto& M : Sim.GetMechs()) Sample.Damage += M.EnemyDamageDealt;
            }
        }
    return Sample;
}
}

int main(int argc, char** argv)
try
{
    if (argc < 3 || argc > 5) throw std::runtime_error("usage: canyon_geometry_budget MAP GEOMETRY [max-ratio=1.50] [pairs=5]");
    const double Budget = argc > 3 ? std::stod(argv[3]) : 1.5;
    const int Pairs = argc > 4 ? std::stoi(argv[4]) : 5;
    if (!(Budget > 0.) || Pairs < 1 || Pairs > 101) throw std::runtime_error("invalid budget or pair count");
    FCanyonMap Generic;
    if (!Generic.LoadFromBinary(argv[1])) throw std::runtime_error("cannot load retail map");
    FCanyonMap Baked = Generic;
    Baked.Geometry = FCanyonGeometryDB::Load(argv[2]);
    VerifyWorldQueries(Baked);
    VerifyFittedStations(*Baked.Geometry);
    std::vector<double> Ratios;
    std::cout << std::fixed << std::setprecision(3);
    for (int I = 0; I < Pairs; ++I)
    {
        FSample Base, Donor;
        if (I % 2) { Donor = Measure(Baked); Base = Measure(Generic); }
        else { Base = Measure(Generic); Donor = Measure(Baked); }
        if (Base.Steps != Donor.Steps || Base.BakedMechs || !Donor.BakedMechs || Base.Damage <= 0. || Donor.Damage <= 0.)
            throw std::runtime_error("benchmark did not exercise both combat paths");
        Ratios.push_back(Donor.Seconds / Base.Seconds);
        std::cout << "pair=" << I+1 << " steps_per_mode=" << Base.Steps
                  << " generic_us=" << 1.e6*Base.Seconds/Base.Steps << " baked_us=" << 1.e6*Donor.Seconds/Donor.Steps
                  << " ratio=" << Ratios.back() << " generic_damage=" << Base.Damage << " baked_damage=" << Donor.Damage << '\n';
    }
    std::sort(Ratios.begin(), Ratios.end());
    const double Median = .5*(Ratios[(Ratios.size()-1)/2] + Ratios[Ratios.size()/2]);
    std::cout << "median_ratio=" << Median << " budget=" << Budget << (Median <= Budget ? " PASS\n" : " FAIL\n");
    return Median <= Budget ? 0 : 1;
}
catch (const std::exception& E) { std::cerr << E.what() << '\n'; return 2; }
