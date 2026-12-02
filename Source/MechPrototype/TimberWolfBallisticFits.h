#pragma once

#include "TimberWolfMounts.h"
#include <optional>

namespace TimberWolf
{
// Difference from the station's MG fire helper in chassis-rest centimetres (+X forward, +Y right, +Z up).
// timberwolf-hardpoints.xml assigns Gauss/UAC10 to their named bh1 models on the arm and lower torso;
// on the upper torso their donor models are lbx5_bh2 and uac5_bh2 respectively.
constexpr std::optional<MechChassis::FVec3> WeaponTipOffset(EPort Port, bool Left, const char* WeaponId)
{
    using MechChassis::FVec3;
    if (Port == EPort::None || Port >= EPort::Count || !WeaponId || !*WeaponId) return std::nullopt;
    const bool Gauss = Armory::SameId(WeaponId, Armory::GaussRifle.Id);
    if (!Gauss && !Armory::SameId(WeaponId, Armory::UltraAutoCannon10.Id)) return FVec3{};
    switch (Port)
    {
        case EPort::ArmGun:
            if (Gauss) return Left ? FVec3{141.4665f, -0.0705f, -4.92f} : FVec3{141.46675f, 0.0215f, -4.92f};
            return Left ? FVec3{258.76775f, -0.069f, -1.43475f} : FVec3{258.767f, -0.05325f, -1.4345f};
        case EPort::CheekGun:
            if (Gauss) return Left ? FVec3{157.87825f, 10.38625f, -8.72525f} : FVec3{157.87825f, -10.4895f, -8.725f};
            return Left ? FVec3{233.52475f, 10.64525f, -4.57625f} : FVec3{233.525f, -10.5345f, -4.576f};
        case EPort::CheekGun2:
            if (Gauss) return Left ? FVec3{95.942f, 10.53175f, -7.8435f} : FVec3{95.94225f, -11.43975f, -7.84325f};
            return Left ? FVec3{242.938f, 10.4595f, -4.51175f} : FVec3{242.938f, -10.46875f, -4.51175f};
        case EPort::ChinGun: return FVec3{}; // The CT has one generic ballistic helper.
        default: return std::nullopt;
    }
}
}
