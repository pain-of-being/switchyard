#pragma once
#include "RangeDragonSlayer.h"

// Standard geometry contract used by donor-port meshes in both the hangar and the game.
namespace RangeStockPort
{
struct FArt
{
    const Armory::FLoadout& Factory;
    const TCHAR* Name;
    const TCHAR* PilotLabel;
    const TCHAR* Class;
    const TCHAR* Skin;
    const TCHAR* Interior;
    const TCHAR* HitModel;
    bool Installed() const
    {
        return FPackageName::DoesPackageExist(Skin) && FPackageName::DoesPackageExist(Interior) &&
            FPackageName::DoesPackageExist(HitModel);
    }
};
inline const FArt Ports[] = {
    {Armory::StalkerStock, TEXT("Stalker STK-3F"), TEXT("STALKER STK-3F"), TEXT("Assault"),
        TEXT("/Game/LocalPlaytests/Stalker/SK_Stalker"), TEXT("/Game/LocalPlaytests/Stalker/SM_StalkerCockpit"),
        TEXT("/Game/LocalPlaytests/Stalker/DA_StalkerHits")},
    {Armory::CenturionStock, TEXT("Centurion CN9-A"), TEXT("CENTURION CN9-A"), TEXT("Medium"),
        TEXT("/Game/LocalPlaytests/Centurion/SK_Centurion"), TEXT("/Game/LocalPlaytests/Centurion/SM_CenturionCockpit"),
        TEXT("/Game/LocalPlaytests/Centurion/DA_CenturionHits")},
    {Armory::CatapultStock, TEXT("Catapult CPLT-C1"), TEXT("CATAPULT CPLT-C1"), TEXT("Heavy"),
        TEXT("/Game/LocalPlaytests/Catapult/SK_Catapult"), TEXT("/Game/LocalPlaytests/Catapult/SM_CatapultCockpit"),
        TEXT("/Game/LocalPlaytests/Catapult/DA_CatapultHits")},
    {Armory::TrebuchetStock, TEXT("Trebuchet TBT-5N"), TEXT("TREBUCHET TBT-5N"), TEXT("Medium"),
        TEXT("/Game/LocalPlaytests/Trebuchet/SK_Trebuchet"), TEXT("/Game/LocalPlaytests/Trebuchet/SM_TrebuchetCockpit"),
        TEXT("/Game/LocalPlaytests/Trebuchet/DA_TrebuchetHits")},
    {Armory::LocustStock, TEXT("Locust LCT-1E"), TEXT("LOCUST LCT-1E"), TEXT("Light"),
        TEXT("/Game/LocalPlaytests/Locust/SK_Locust"), TEXT("/Game/LocalPlaytests/Locust/SM_LocustCockpit"),
        TEXT("/Game/LocalPlaytests/Locust/DA_LocustHits")},
    {Armory::PiranhaStock, TEXT("Piranha PIR-1"), TEXT("PIRANHA PIR-1"), TEXT("Light"),
        TEXT("/Game/LocalPlaytests/Piranha/SK_Piranha"), TEXT("/Game/LocalPlaytests/Piranha/SM_PiranhaCockpit"),
        TEXT("/Game/LocalPlaytests/Piranha/DA_PiranhaHits")},
    {Armory::SunderStock, TEXT("Sunder SD1-O"), TEXT("SUNDER SD1-O"), TEXT("Assault"),
        TEXT("/Game/LocalPlaytests/Sunder/SK_Sunder"), TEXT("/Game/LocalPlaytests/Sunder/SM_SunderCockpit"),
        TEXT("/Game/LocalPlaytests/Sunder/DA_SunderHits")},
#define ROSTER_FIT(Asset, Variant, Label, UpperLabel, WeightClass) \
    {Armory::Asset##Stock, TEXT(Label), TEXT(UpperLabel), TEXT(WeightClass), \
        TEXT("/Game/LocalPlaytests/StockRoster/") TEXT(#Asset) TEXT("/SK_") TEXT(#Asset), \
        TEXT("/Game/LocalPlaytests/StockRoster/") TEXT(#Asset) TEXT("/SM_") TEXT(#Asset) TEXT("Cockpit"), \
        TEXT("/Game/LocalPlaytests/StockRoster/") TEXT(#Asset) TEXT("/DA_") TEXT(#Asset) TEXT("Hits")},
#include "RosterFactoryCatalog.inl"
#undef ROSTER_FIT
};
inline const FName Eye(TEXT("Port_Eye"));

inline FName Port(int32 Slot) { return FName(*FString::Printf(TEXT("Port_%d"), Slot)); }
inline FName Tube(int32 Slot, int32 Index) { return FName(*FString::Printf(TEXT("Port_%d_Tube_%02d"), Slot, Index)); }
inline const FArt* Find(const Armory::FLoadout& Fit)
{
    for (const auto& Art : Ports) if (Art.Factory.SameChassis(Fit)) return &Art;
    return nullptr;
}
inline FName FittedSocket(const Armory::FLoadout& Fit, int32 Mount)
{
    if (!Fit.IsActive(Mount)) return NAME_None;
    if (Fit.UsesStockPorts()) return Port(Mount);
    if (Fit.IsDragonSlayer()) return DragonSlayer::FittedMuzzle(Fit, Mount);
    return FName(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket));
}
inline bool UsesStockGun(const Armory::FLoadout& Fit, int32 Mount)
{
    const auto* Port = Fit.Chassis().Station(Mount);
    const auto* Weapon = Fit.WeaponAt(Mount);
    return Port && Weapon && Port->UsesGun(Weapon->ClientItemId);
}
}
