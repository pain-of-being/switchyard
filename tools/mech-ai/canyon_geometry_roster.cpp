// Facts the geometry baker needs from the C++ source of truth, printed as JSON:
//   builds   curated builds in curated order: exact Chassis().Id, flags, stock stations, pod presets and fitted mounts
//   weapons  every live weapon's client item id and whether it mounts as an energy weapon
//   pods     Timber Wolf: for every pod preset of every section, the EPort of each local mount
// Built and run by bake_canyon_geometry.py:  g++ -std=c++17 -ISource/MechPrototype tools/mech-ai/canyon_geometry_roster.cpp
//                                               Source/MechPrototype/ChassisModel.cpp
#include <cstdio>

#include "CanyonRoster2017.h"
#include "TimberWolfMounts.h"

using namespace CanyonAI2017;

int main()
{
    const auto& Roster = GetCurated2017Roster();
    std::printf("{\n\"builds\": [\n");
    for (std::size_t I = 0; I < Roster.size(); ++I)
    {
        const auto& Fit = Roster[I].Loadout;
        const auto& Chassis = Fit.Chassis();
        std::printf("  {\"index\": %zu, \"name\": \"%s\", \"chassis\": \"%s\", \"stock_ports\": %s, \"dragon_slayer\": %s, \"stations\": [",
                    I, Roster[I].Name, Chassis.Id, Fit.UsesStockPorts() ? "true" : "false", Fit.IsDragonSlayer() ? "true" : "false");
        bool bFirst = true;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
            if (const auto* Station = Chassis.Station(Mount))
            {
                std::printf("%s{\"mount\": %d, \"item\": %d, \"beams\": [%d, %d, %d]}", bFirst ? "" : ", ", Mount,
                            Station->ClientItem, Station->StandardBeams[0], Station->StandardBeams[1], Station->StandardBeams[2]);
                bFirst = false;
            }
        std::printf("], \"presets\": {");
        bFirst = true;
        for (const auto Region : Armory::FittingSections)
        {
            std::printf("%s\"%d\": %d", bFirst ? "" : ", ", static_cast<int>(Region), static_cast<int>(Fit.GetPreset(Region)));
            bFirst = false;
        }
        std::printf("}, \"fit\": {");
        bFirst = true;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto* Weapon = Fit.WeaponAt(Mount);
            const bool bAms = Armory::SameId(Fit.ItemIdAt(Mount), "AMS");
            if (!Weapon && !bAms) continue;
            std::printf("%s\"%d\": %d", bFirst ? "" : ", ", Mount, bAms ? -1 : Weapon->ClientItemId);
            bFirst = false;
        }
        std::printf("}}%s\n", I + 1 < Roster.size() ? "," : "");
    }
    std::printf("],\n\"weapons\": [\n");
    for (std::size_t I = 0; I < Armory::LiveWeapons.size(); ++I)
    {
        const auto& W = *Armory::LiveWeapons[I];
        std::printf("  {\"id\": \"%s\", \"item\": %d, \"energy\": %s, \"kind\": %d, \"ppc\": %s}%s\n", W.Id, W.ClientItemId,
                    W.Mount == Armory::EMount::Energy ? "true" : "false", static_cast<int>(W.Mount), W.IsPPC() ? "true" : "false",
                    I + 1 < Armory::LiveWeapons.size() ? "," : "");
    }
    std::printf("],\n\"pods\": [\n");
    // Any Timber Wolf fit works as the base: MountPort reads only the pod preset of the section.
    Armory::FLoadout Base = Roster.front().Loadout;
    for (const auto& Build : Roster)
        if (Armory::SameId(Build.Loadout.Chassis().Id, "TimberWolf")) { Base = Build.Loadout; break; }
    bool bFirst = true;
    for (const auto& Pod : Armory::PodLayouts)
    {
        Armory::FLoadout Fit = Base;
        if (!Fit.SetPreset(Pod.Section, Pod.Preset)) continue;
        for (int Local = 0; Local < Armory::MountCount(Pod.Section); ++Local)
        {
            const int Mount = Fit.MountIndex(Pod.Section, Local);
            if (Mount < 0) continue;
            std::printf("%s  {\"region\": %d, \"preset\": %d, \"local\": %d, \"mount\": %d, \"port\": %d}", bFirst ? "" : ",\n",
                        static_cast<int>(Pod.Section), static_cast<int>(Pod.Preset), Local, Mount,
                        static_cast<int>(TimberWolf::MountPort(Fit, Pod.Section, Local)));
            bFirst = false;
        }
    }
    std::printf("\n]\n}\n");
    return 0;
}
