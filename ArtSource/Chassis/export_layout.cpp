// Export the same firing tips and receiver names used by the fitted range chassis.
#include "ChassisModel.h"
#include "TimberWolfArsenal.h"
#include "TimberWolfMounts.h"
#include <cstdio>

int main()
{
    using namespace MechChassis;
    auto Vector = [](FVec3 V) { std::printf("[%g,%g,%g]", V.X, V.Y, V.Z); };
    std::printf("{\"pivot\":"); Vector(DefaultChassis.TorsoPivot);
    std::printf(",\"regions\":[");
    for (const auto& R : DefaultChassis.Regions)
    {
        if (R.Region != AllRegions.front()) std::printf(",");
        std::printf("{\"name\":\"%s\",\"upper\":%s,\"center\":",
            GetRegionName(R.Region), R.Frame == EFrame::Torso ? "true" : "false");
        Vector(R.Center);
        std::printf(",\"half\":"); Vector(R.HalfExtents);
        std::printf(",\"sockets\":[");
        bool First = true;
        const bool Left = R.Region == ERegion::LeftArm || R.Region == ERegion::LeftTorso;
        for (int Local = 0; Local < Armory::MountCount(R.Region); ++Local)
        {
            const auto Port = TimberWolf::ReferencePort(R.Region, Local);
            if (Port == TimberWolf::EPort::None) continue;
            const auto& Mount = TimberWolf::Hardpoints[Armory::MountIndex(R.Region, Local)];
            const auto Pos = TimberWolf::PortExit(Port, Left);
            const auto Pivot = DefaultChassis.TorsoPivot;
            std::printf("%s{\"name\":\"%s\",\"stock\":%s,\"face\":", First ? "" : ",", Mount.Socket,
                Mount.StockWeapon ? "true" : "false");
            Vector({(Pos.X-Pivot.X-R.Center.X)/R.HalfExtents.X, (Pos.Y-Pivot.Y-R.Center.Y)/R.HalfExtents.Y,
                (Pos.Z-Pivot.Z-R.Center.Z)/R.HalfExtents.Z});
            std::printf(",\"position\":"); Vector(Pos);
            std::printf("}");
            First = false;
        }
        std::printf("],\"ports\":{");
        std::array<bool, TimberWolf::PortDefinitions.size()> Seen{};
        First = true;
        for (const auto& Pod : Armory::PodLayouts)
        {
            if (Pod.Section != R.Region) continue;
            auto Fit = Armory::TimberWolfStock;
            Fit.SetPreset(R.Region, Pod.Preset);
            for (int Local = 0; Local < Armory::MountCount(R.Region); ++Local)
            {
                const auto Port = TimberWolf::MountPort(Fit, R.Region, Local);
                if (Port == TimberWolf::EPort::None || Seen[static_cast<int>(Port)]) continue;
                Seen[static_cast<int>(Port)] = true;
                std::printf("%s\"%s\":", First ? "" : ",", TimberWolf::PortLabel(Port));
                Vector(TimberWolf::PortExit(Port, Left));
                First = false;
            }
        }
        std::printf("}}");
    }
    std::puts("]}");
}
