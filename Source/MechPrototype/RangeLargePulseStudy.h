#pragma once
#include "CoreMinimal.h"
#include "Misc/PackageName.h"
#include "TimberWolfArsenal.h"
#include "TimberWolfMounts.h"
namespace RangeLargePulseStudy
{
using P = TimberWolf::EPort;
struct FStation { int VictorSlot; P Port; bool Left; const char* Model; FVector Tip; };
inline bool IsPulse(const Armory::FWeaponDefinition* Gun) { return Gun && (Gun->ClientItemId == 1010 || Gun->ClientItemId == 1216); }
inline const FStation Rows[] = {
        {-1, P::ChinLaser, false, "SM_tbr_center_torso_laser_eh1", {389.43501, 12.73404, 1007.35591}},
        {-1, P::ArmUpper, true, "SM_tbr_left_arm_forearm_laser_eh1", {283.14573, -495.32405, 887.19541}},
        {-1, P::ArmLower, true, "SM_tbr_left_arm_forearm_laser_eh2", {283.14597, -494.58048, 820.24295}},
        {-1, P::CheekLaser, true, "SM_tbr_left_torso_laser_eh1", {371.30991, -121.60265, 1063.49703}},
        {-1, P::ShoulderInner, true, "SM_tbr_left_torso_shoulder_laser_eh1", {-35.41747, -253.25897, 1413.01691}},
        {-1, P::ShoulderMiddle, true, "SM_tbr_left_torso_shoulder_laser_eh2", {-35.41756, -353.06041, 1413.16194}},
        {-1, P::ShoulderOuter, true, "SM_tbr_left_torso_shoulder_laser_eh3", {-35.41747, -453.93227, 1413.02632}},
        {-1, P::ArmUpper, false, "SM_tbr_right_arm_forearm_laser_eh1", {283.14577, 494.9595, 886.33749}},
        {-1, P::ArmLower, false, "SM_tbr_right_arm_forearm_laser_eh2", {283.14577, 494.95979, 820.4147}},
        {-1, P::CheekLaser, false, "SM_tbr_right_torso_laser_eh1", {371.30991, 115.32234, 1069.77767}},
        // Right EEE is the later TBR-M pod. These are the installed client's native, unsymmetrized tips.
        {-1, P::ShoulderInner, false, "SM_tbr_right_torso_shoulder_laser_eh1", {-40.23957, 251.31818, 1413.5712}},
        {-1, P::ShoulderMiddle, false, "SM_tbr_right_torso_shoulder_laser_eh2", {-40.23962, 350.83466, 1413.57117}},
        {-1, P::ShoulderOuter, false, "SM_tbr_right_torso_shoulder_laser_eh3", {-40.2396, 449.26362, 1413.57113}},
        {0, P::None, true, "SM_vtr_left_arm_forearm_laser_eh1", {447.08903, -671.25908, 1169.66529}},
        {6, P::None, false, "SM_vtr_right_torso_laser_eh1", {331.99156, 180.16105, 1215.08042}},
        {8, P::None, false, "SM_vtr_right_torso_laser_eh2", {260.06454, 272.55453, 1164.34785}},
};

inline bool Installed()
{
    // These client-derived packages are local to the playtester. A source-only build can still fly both stock fits.
    static const bool bComplete = []
    {
        const FString Base = TEXT("/Game/LocalPlaytests/LargePulse2017/");
        for (const auto& Row : Rows)
            if (!FPackageName::DoesPackageExist(Base + UTF8_TO_TCHAR(Row.Model))) return false;
        for (const TCHAR* Name : {TEXT("SM_OctoberBeam"), TEXT("M_LPLBeamIS"), TEXT("M_LPLBeamClan"),
            TEXT("ISLargePulseFire"), TEXT("ClanLargePulseFire"), TEXT("M_timberwolf_pulse"), TEXT("M_victor_pulse"),
            TEXT("T_timberwolf_variant_dif"), TEXT("T_victor_variant_dif"), TEXT("T_LPL_BeamFrame0"),
            TEXT("M_NewShoulderVariant"), TEXT("M_NewShoulderGeneric"), TEXT("T_NewShoulderVariant"), TEXT("T_NewShoulderGeneric")})
            if (!FPackageName::DoesPackageExist(Base + Name)) return false;
        return true;
    }();
    return bComplete;
}

inline bool CanPresent(const Armory::FLoadout& Fit)
{
    for (int Slot = 0; Slot < Armory::SocketCount; ++Slot)
        if (IsPulse(Fit.WeaponAt(Slot))) return Installed();
    return true;
}

inline const FStation* Station(const Armory::FLoadout& Fit, int Slot)
{
    if (Fit.UsesStockPorts() || Slot < 0 || Slot >= Armory::SocketCount || !IsPulse(Fit.WeaponAt(Slot))) return nullptr;
    const auto Region = Fit.RegionForMount(Slot);
    const bool Left = Region == MechChassis::ERegion::LeftArm || Region == MechChassis::ERegion::LeftTorso;
    for (const auto& Row : Rows)
        if (Fit.IsDragonSlayer() ? Row.VictorSlot == Slot :
            Row.VictorSlot == -1 && Row.Port == TimberWolf::PortForMount(Fit,Slot) && (Row.Port == P::ChinLaser || Row.Left == Left)) return &Row;
    return nullptr;
}
}
