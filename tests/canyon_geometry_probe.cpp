// Line-oriented adapter for the independent donor oracle (test_canyon_geometry_parity.py).
#include "CanyonTacticalGym.h"
#include <iomanip>
#include <iostream>
#include <sstream>

using namespace CanyonAI2017;
int main(int argc, char** argv)
try
{
    if (argc != 2) throw std::runtime_error("usage: canyon_geometry_probe GEOMETRY");
    const auto DB = FCanyonGeometryDB::Load(argv[1]);
    const auto& Roster = GetCurated2017Roster();
    std::vector<FCanyonMech> Mechs(Roster.size());
    for (std::size_t I = 0; I < Roster.size(); ++I)
        Mechs[I].Init(static_cast<int>(I), 0, Roster[I], {}, 0., MechBot::FSkill::Regular(), 1, DB.get());
    std::cout << std::setprecision(15);
    std::string Line;
    while (std::getline(std::cin, Line))
    {
        std::istringstream In(Line);
        char Op;
        std::size_t I;
        if (!(In >> Op >> I) || I >= Mechs.size()) throw std::runtime_error("bad build: " + Line);
        auto& Mech = Mechs[I];
        auto& Body = Mech.Body;
        auto& Fit = Mech.Build.Loadout;
        if (Op == 'F' || Op == 'H')
        {
            if (Op == 'F')
            {
                int Mount;
                std::string Item;
                if (!(In >> Mount >> Item) || !Fit.SetWeapon(Mount, Item == "NONE" ? "" : Item.c_str()))
                    throw std::runtime_error("invalid fit edit: " + Line);
            }
            else Fit = Roster[I].Loadout;
            Body.Bind(DB.get(), Fit);
            std::cout << "ok\n";
            continue;
        }
        if (!Body.HasModel()) { std::cout << "generic\n"; continue; }
        double Yaw;
        if (!(In >> Yaw)) throw std::runtime_error("missing yaw: " + Line);
        Mech.TorsoYaw = static_cast<float>(Yaw);
        MechBot::FVec P;
        if (Op == 'R')
        {
            MechBot::FVec From, To;
            if (!(In >> From.X >> From.Y >> From.Z >> To.X >> To.Y >> To.Z)) throw std::runtime_error("invalid ray: " + Line);
            FCanyonGeometryHit Hit;
            if (Mech.IntersectBody(From, To, Hit))
                std::cout << "hit " << int(Hit.Region) << ' ' << int(Hit.Facing) << ' ' << Hit.Fraction << '\n';
            else std::cout << "miss\n";
            continue;
        }
        if (Op == 'E') P = Mech.Eye();
        else if (Op == 'T')
        {
            int Region;
            if (!(In >> Region) || Region < 0 || Region >= int(MechChassis::RegionCount)) throw std::runtime_error("invalid region");
            P = Mech.RegionCenter(static_cast<MechChassis::ERegion>(Region));
        }
        else if (Op == 'M')
        {
            int Mount, Tube;
            if (!(In >> Mount >> Tube)) throw std::runtime_error("invalid station");
            if (!Body.MuzzleLocal(Mount, Tube, Yaw, P)) { std::cout << "miss\n"; continue; }
            P = Mech.MuzzleOrigin(Mount, Tube);
        }
        else throw std::runtime_error("unknown command: " + Line);
        std::cout << P.X << ' ' << P.Y << ' ' << P.Z << '\n';
    }
    return 0;
}
catch (const std::exception& E) { std::cerr << E.what() << '\n'; return 1; }
