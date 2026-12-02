#pragma once

#include "RangeLargePulseStudy.h"
#include "MechLoadout.h"
#include "CoreMinimal.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"

// Original-client geometry is imported locally. Both assets are required for a usable pilot seat.
namespace DragonSlayer
{
inline constexpr TCHAR Skin[] = TEXT("/Game/LocalPlaytests/DragonSlayer/SK_VictorDragonSlayer");
inline constexpr TCHAR Interior[] = TEXT("/Game/LocalPlaytests/DragonSlayer/SM_DragonSlayerCockpit");
inline constexpr TCHAR TimberSkin[] = TEXT("/Game/Switchyard/Chassis/Rig/SK_TimberWolf");
// The Timber Wolf body: imported from the October 2017 client or the latest client, each in its
// own folder, or the old hand-made body. A session uses one, chosen at launch and fixed until exit.
// Values are sent in duel fits, so append only.
enum class ETimberBuild : uint8 { October2017 = 0, Latest = 1, Old = 2, Count };
inline constexpr TCHAR TimberBuildSection[] = TEXT("Switchyard.Chassis");
inline constexpr TCHAR TimberBuildKey[] = TEXT("TimberWolfBuild");
inline const TCHAR* TimberBuildName(ETimberBuild Build)
{
    return Build == ETimberBuild::Latest ? TEXT("Latest") : Build == ETimberBuild::Old ? TEXT("Old") : TEXT("2017");
}
inline TOptional<ETimberBuild> ParseTimberBuild(const FString& Text)
{
    if (Text.Equals(TEXT("2017"), ESearchCase::IgnoreCase)) return ETimberBuild::October2017;
    if (Text.Equals(TEXT("Latest"), ESearchCase::IgnoreCase)) return ETimberBuild::Latest;
    if (Text.Equals(TEXT("Old"), ESearchCase::IgnoreCase)) return ETimberBuild::Old;
    return {};
}
inline const TCHAR* NativeTimberFolder(ETimberBuild Build)
{
    // The old body has no import folder; this path never exists, so it is never mistaken for a native one.
    return Build == ETimberBuild::Latest ? TEXT("/Game/LocalPlaytests/TimberWolfLatest") :
        Build == ETimberBuild::Old ? TEXT("/Game/LocalPlaytests/TimberWolfNone") : TEXT("/Game/LocalPlaytests/TimberWolf2017");
}
inline const TCHAR* NativeTimberSkin(ETimberBuild Build)
{
    static const FString Paths[] = {FString(NativeTimberFolder(ETimberBuild::October2017)) + TEXT("/SK_TimberWolfMWO"),
        FString(NativeTimberFolder(ETimberBuild::Latest)) + TEXT("/SK_TimberWolfMWO"),
        FString(NativeTimberFolder(ETimberBuild::Old)) + TEXT("/SK_TimberWolfMWO")};
    return *Paths[uint8(Build)];
}
inline const TCHAR* NativeTimberHitModel(ETimberBuild Build)
{
    static const FString Paths[] = {FString(NativeTimberFolder(ETimberBuild::October2017)) + TEXT("/DA_TimberWolfHitModel"),
        FString(NativeTimberFolder(ETimberBuild::Latest)) + TEXT("/DA_TimberWolfHitModel"),
        FString(NativeTimberFolder(ETimberBuild::Old)) + TEXT("/DA_TimberWolfHitModel")};
    return *Paths[uint8(Build)];
}
inline bool NativeTimberInstalled(ETimberBuild Build)
{
    return Build != ETimberBuild::Old &&
        FPackageName::DoesPackageExist(NativeTimberSkin(Build)) && FPackageName::DoesPackageExist(NativeTimberHitModel(Build));
}
// Without a choice: Latest when it is installed or packaged, else 2017, else the old body. Latest is the
// project's body, the only one with every OmniPod housing. A package with only some bodies defaults to what it contains.
inline ETimberBuild DefaultTimberBuild()
{
    if (NativeTimberInstalled(ETimberBuild::Latest)) return ETimberBuild::Latest;
    if (NativeTimberInstalled(ETimberBuild::October2017)) return ETimberBuild::October2017;
    return ETimberBuild::Old;
}
// -TimberWolfBuild=2017|Latest|Old, else the pilot's saved choice, else the default above.
inline ETimberBuild SelectedTimberBuild()
{
    static TOptional<ETimberBuild> Session;
    if (Session.IsSet()) return *Session;
    FString Text;
    if (FParse::Value(FCommandLine::Get(), TEXT("TimberWolfBuild="), Text))
        if (const auto Build = ParseTimberBuild(Text)) return *(Session = *Build);
    if (!GConfig || GGameUserSettingsIni.IsEmpty()) return DefaultTimberBuild();
    if (GConfig->GetString(TimberBuildSection, TimberBuildKey, Text, GGameUserSettingsIni))
        if (const auto Build = ParseTimberBuild(Text)) return *(Session = *Build);
    return *(Session = DefaultTimberBuild());
}
// Takes effect on the next launch: walkers resolve their exterior when the game starts.
inline void SaveTimberBuild(ETimberBuild Build)
{
    if (!GConfig || GGameUserSettingsIni.IsEmpty()) return;
    GConfig->SetString(TimberBuildSection, TimberBuildKey, TimberBuildName(Build), GGameUserSettingsIni);
    GConfig->Flush(false, GGameUserSettingsIni);
}
inline const TCHAR* NativeTimberFolder() { return NativeTimberFolder(SelectedTimberBuild()); }
inline const TCHAR* NativeTimberSkin() { return NativeTimberSkin(SelectedTimberBuild()); }
inline const TCHAR* NativeTimberHitModel() { return NativeTimberHitModel(SelectedTimberBuild()); }
// The selected imported body only when its hit data is installed too; otherwise, or when Old is
// chosen, the old hand-made body. Never the other imported version.
inline const TCHAR* TimberExterior()
{
    return NativeTimberInstalled(SelectedTimberBuild()) ? NativeTimberSkin() : TimberSkin;
}
inline constexpr TCHAR HitModel[] = TEXT("/Game/LocalPlaytests/DragonSlayer/DA_VictorHitModel");
inline bool Installed()
{
    return FPackageName::DoesPackageExist(Skin) && FPackageName::DoesPackageExist(Interior) &&
        FPackageName::DoesPackageExist(HitModel);
}

inline FName Muzzle(int32 Index)
{
    switch (Index)
    {
        case 0: return TEXT("VTR_PPC");
        case 1: return TEXT("VTR_Gauss");
        case 4: return TEXT("VTR_SRM");
        case 6: return TEXT("VTR_Pulse1");
        case 8: return TEXT("VTR_Pulse2");
        default: return NAME_None;
    }
}

// The client's AC/5 at the two ballistic hardpoints of the Victor's right arm: its fire helper in chassis centimetres, from
// vtr_right_arm_forearm_ac5_bh1 and _bh2 of 1.4.343.0 (the barrel runs straight along +X from both). bh2 is the baked donor of
// VTR_Lab3_Gauss, which already carries that shell and tip. bh1 has no baked AC/5: SM_AutoCannon stands with its Exit on the tip
// and the baked Gauss shell of VTR_Lab1_Gauss is hidden.
struct FAutoCannon5Station
{
    int32 Mount;
    bool bBaked;
    const TCHAR* Bone;
    FVector Tip;
};

inline const FAutoCannon5Station AutoCannon5Stations[] = {
    {1, false, TEXT("Forearm_R"), {750.80191, 596.55599, 1113.81}},
    {3, true, TEXT("Forearm_R"), {750.80191, 493.44299, 1098.39}},
};

inline const FAutoCannon5Station* AutoCannon5Station(const Armory::FLoadout& Fit, int32 Mount)
{
    const auto* Weapon = Fit.WeaponAt(Mount);
    if (!Fit.IsDragonSlayer() || !Weapon || Weapon->ClientItemId != 1019) return nullptr;
    for (const auto& Station : AutoCannon5Stations)
        if (Station.Mount == Mount) return &Station;
    return nullptr;
}

// An AC/5 whose mesh is seated on a locator at the tip, as a large pulse is; the baked donor needs none.
inline const FAutoCannon5Station* AutoCannon5Seat(const Armory::FLoadout& Fit, int32 Mount)
{
    const auto* Station = AutoCannon5Station(Fit, Mount);
    return Station && !Station->bBaked ? Station : nullptr;
}

struct FImportedStation
{
    int32 Mount;
    int32 Item;
    const TCHAR* Mesh;
    const TCHAR* Bone;
    FVector Tip;
    FQuat Rotation;
};

inline const FImportedStation ImportedStations[] = {
#include "VictorStockWeaponSeats.inl"
};

inline const FImportedStation* ImportedStation(const Armory::FLoadout& Fit, int32 Mount)
{
    if (!Fit.IsDragonSlayer()) return nullptr;
    const auto* Weapon = Fit.WeaponAt(Mount);
    if (!Weapon || !Weapon->Look.bArchivedMesh) return nullptr;
    for (const auto& Station : ImportedStations)
        if (Station.Mount == Mount && Station.Item == Weapon->ClientItemId) return &Station;
    return nullptr;
}

// Each replaceable part is a rigid joint in the native skin. Both bay and pilot use the same selection.
inline const TCHAR* PartKind(const Armory::FLoadout& Fit, int32 Mount)
{
    if (Armory::SameId(Fit.ItemIdAt(Mount), "AMS")) return TEXT("AMS");
    const auto* Weapon = Fit.WeaponAt(Mount);
    if (!Weapon) return TEXT("Empty");
    if (RangeLargePulseStudy::IsPulse(Weapon) || ImportedStation(Fit,Mount)) return TEXT("October2017");
    if (Weapon->Mount == Armory::EMount::Missile) return TEXT("SRM");
    // The second ballistic station's baked shell is the client's AC/5. No joint is named AC5, so a seated AC/5 hides the Gauss.
    if (Weapon->Mount == Armory::EMount::Ballistic) return AutoCannon5Seat(Fit, Mount) ? TEXT("AC5") : TEXT("Gauss");
    return Weapon->IsPPC() ? TEXT("PPC") : TEXT("Laser");
}

inline FName FittedMuzzle(const Armory::FLoadout& Fit, int32 Mount)
{
    if (!*Fit.ItemIdAt(Mount)) return NAME_None;
    if (RangeLargePulseStudy::Station(Fit, Mount) || AutoCannon5Seat(Fit, Mount) || ImportedStation(Fit, Mount))
        return FName(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket));
    // The original stock helpers also exist on earlier private imports.
    if (Armory::SameId(Fit.ItemIdAt(Mount), Armory::DragonSlayerStock.ItemIdAt(Mount))) return Muzzle(Mount);
    return FName(*FString::Printf(TEXT("VTR_Lab%d_%s"), Mount, PartKind(Fit, Mount)));
}

}
