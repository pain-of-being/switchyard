#include "RangeMechInventory.h"
#include "RangeStockPort.h"
#include "RangePilotProfile.h"

#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace RangeMechInventory
{
namespace
{
constexpr TCHAR StarterFitSection[] = TEXT("Switchyard.TimberWolf.Loadout");
constexpr int32 FitVersion = 1;
constexpr TCHAR ChassisUpgradeKey[] = TEXT("ChassisUpgrades");
constexpr const TCHAR* AmmoKeys[] = {TEXT("Ammo.MachineGun"), TEXT("Ammo.LRM"), TEXT("Ammo.AMS"), TEXT("Ammo.Gauss"), TEXT("Ammo.SRM"), TEXT("Ammo.ClanGauss"), TEXT("Ammo.AC5"),
    TEXT("Ammo.AC10"), TEXT("Ammo.AC20"), TEXT("Ammo.MachineGunHalf"), TEXT("Ammo.LB10X"), TEXT("Ammo.UltraAC5"), TEXT("Ammo.AC2"), TEXT("Ammo.StreakSRM"), TEXT("Ammo.ClanStreakSRM"),
    TEXT("Ammo.UltraAC2"), TEXT("Ammo.UltraAC10"), TEXT("Ammo.UltraAC20"), TEXT("Ammo.ClanUltraAC2"), TEXT("Ammo.ClanUltraAC5"), TEXT("Ammo.ClanUltraAC10"), TEXT("Ammo.ClanUltraAC20"), TEXT("Ammo.ClanUltraAC10Half"), TEXT("Ammo.ClanUltraAC5Half"),
    TEXT("Ammo.NARC"), TEXT("Ammo.NARCHalf"), TEXT("Ammo.SRMArtemis"), TEXT("Ammo.SRMArtemisHalf"),
    TEXT("Ammo.LRMArtemis"), TEXT("Ammo.LRMArtemisHalf"), TEXT("Ammo.LB2X"), TEXT("Ammo.LB2XHalf"),
    TEXT("Ammo.RotaryAC2"), TEXT("Ammo.RotaryAC2Half"), TEXT("Ammo.RotaryAC5"), TEXT("Ammo.RotaryAC5Half"),
    TEXT("Ammo.HeavyMachineGun"), TEXT("Ammo.HeavyMachineGunHalf"), TEXT("Ammo.MRM"), TEXT("Ammo.MRMHalf"),
    TEXT("Ammo.ClanLB2X"), TEXT("Ammo.ClanLB2XHalf"), TEXT("Ammo.ClanLB5X"), TEXT("Ammo.ClanLB5XHalf"),
    TEXT("Ammo.ClanLB10X"), TEXT("Ammo.ClanLB10XHalf"), TEXT("Ammo.ClanLB20X"), TEXT("Ammo.ClanLB20XHalf"),
    TEXT("Ammo.ClanLRMArtemis"), TEXT("Ammo.ClanLRMArtemisHalf"), TEXT("Ammo.ClanSRMArtemis"), TEXT("Ammo.ClanSRMArtemisHalf"),
    TEXT("Ammo.ClanNARC"), TEXT("Ammo.ClanNARCHalf"), TEXT("Ammo.ClanLightMachineGun"), TEXT("Ammo.ClanLightMachineGunHalf"),
    TEXT("Ammo.ClanHeavyMachineGun"), TEXT("Ammo.ClanHeavyMachineGunHalf"), TEXT("Ammo.ClanATM"), TEXT("Ammo.ClanATMHalf")};
static_assert(UE_ARRAY_COUNT(AmmoKeys) == Armory::AmmoTypes.size());

bool ReadChassisUpgrades(const FString& Row, Armory::FLoadout& Fit)
{
    TArray<FString> Fields;
    Row.ParseIntoArray(Fields, TEXT(","), false);
    const int32 JetsEnd = 4 + int32(Armory::JetSections.size());
    const bool Manual = Fields.Num() == JetsEnd + int32(MechChassis::RegionCount);
    int32 Material, Sinks;
    if ((Fields.Num() != 4 && Fields.Num() != JetsEnd && !Manual) || !LexTryParseString(Material, *Fields[0]) || !LexTryParseString(Sinks, *Fields[3]) ||
        Material < 0 || Material >= static_cast<int32>(std::size(Armory::InnerSphereArmor)) ||
        (Fields[1] != TEXT("0") && Fields[1] != TEXT("1")) || (Fields[2] != TEXT("0") && Fields[2] != TEXT("1"))) return false;
    auto Updated = Fit;
    if (Fit.HasChassisUpgrades() && (!Updated.SetArmorMaterial(static_cast<Armory::EArmorMaterial>(Material)) ||
        !Updated.SetEndo(Fields[1] == TEXT("1")) || !Updated.SetDoubleSinks(Fields[2] == TEXT("1")) ||
        (!Manual && !Updated.SetSinkCount(Sinks)))) return false;
    if (Fields.Num() > 4)
    {
        Armory::FRegionSlots Layout{};
        for (int32 I = 4; I < JetsEnd; ++I)
        {
            int32 Count;
            if (!LexTryParseString(Count, *Fields[I]) || FString::FromInt(Count) != Fields[I]) return false;
            Layout[MechChassis::ToIndex(Armory::JetSections[I - 4])] = Count;
        }
        if (!Updated.SetJumpJetLayout(Layout)) return false;
    }
    if (Manual)
    {
        Armory::FRegionSlots External{};
        for (int32 I = 0; I < int32(External.size()); ++I)
            if (!LexTryParseString(External[I], *Fields[JetsEnd + I]) || External[I] < 0 || External[I] > Armory::SectionCapacity[I]) return false;
        if (Sinks < 0 || Sinks > Armory::MaxInnerSphereSinks ||
            !Updated.SetSinkLayout(External, Sinks - Updated.GetEngine().IntegralSinks() - Armory::JetTotal(External))) return false;
    }
    Fit = Updated;
    return true;
}

void WriteFit(const TCHAR* FitSection, const Armory::FLoadout& Fit)
{
    const FString& File = RangePilotProfile::InventoryIni();
    GConfig->SetInt(FitSection, TEXT("Version"), FitVersion, File);
    const auto Engine = Fit.GetEngine();
    GConfig->SetInt(FitSection, TEXT("EngineRating"), Engine.Rating, File);
    GConfig->SetString(FitSection, TEXT("EngineType"), UTF8_TO_TCHAR(Armory::EngineId(Fit.GetEngine().Type)), File);
    if (Fit.HasChassisUpgrades() || Fit.MaxJumpJets() || Fit.HasManualSinks())
    {
        const FString& UpgradeFile = RangePilotProfile::ChassisUpgradeIni();
        FString Row = FString::Printf(TEXT("%d,%d,%d,%d"), static_cast<int32>(Fit.GetArmorMaterial()),
            static_cast<int32>(Fit.UsesEndo()), static_cast<int32>(Fit.UsesDoubleSinks()), Fit.GetSinkCount());
        if (Fit.HasManualSinks() || Fit.JumpJetLayout() != Armory::FactoryJetLayout(Fit.Chassis()))
            for (const auto Region : Armory::JetSections)
                Row += FString::Printf(TEXT(",%d"), Fit.JumpJetLayout()[MechChassis::ToIndex(Region)]);
        if (Fit.HasManualSinks())
            for (const auto Region : MechChassis::AllRegions) Row += FString::Printf(TEXT(",%d"), Fit.ExternalSinkCount(Region));
        GConfig->SetString(FitSection, ChassisUpgradeKey, *Row, UpgradeFile);
        if (UpgradeFile != File) GConfig->Flush(false, UpgradeFile);
    }
    for (const auto Region : MechChassis::AllRegions)
    {
        const FString Key = FString::Printf(TEXT("Armor.%s"), UTF8_TO_TCHAR(MechChassis::GetRegionName(Region)));
        const FString Row = FString::Printf(TEXT("%d,%d"), Fit.Armor(Region), Fit.Armor(Region, true));
        GConfig->SetString(FitSection, *Key, *Row, File);
    }
    for (const auto Section : MechChassis::AllRegions)
    {
        if (!Fit.MountCount(Section) && !Fit.HasPods(Section)) continue;
        FString Row = Fit.HasPods(Section) ? UTF8_TO_TCHAR(Armory::PresetId(Fit.GetPreset(Section))) : TEXT("-");
        for (int Socket = 0; Socket < Fit.MountCount(Section); ++Socket)
        {
            const char* Id = Fit.ItemIdAt(Fit.MountIndex(Section, Socket));
            Row += TEXT(",");
            Row += *Id ? UTF8_TO_TCHAR(Id) : TEXT("-");
        }
        GConfig->SetString(FitSection, UTF8_TO_TCHAR(MechChassis::GetRegionName(Section)), *Row, File);
    }
    for (const auto Kind : Armory::AmmoTypes)
    {
        const TCHAR* Key = AmmoKeys[static_cast<std::size_t>(Kind)];
        if (!Fit.OffersAmmo(Kind) || Fit.AmmoIsAutomatic(Kind))
        {
            GConfig->RemoveKey(FitSection, Key, File);
            continue;
        }
        TArray<FString> Counts;
        for (const auto Section : MechChassis::AllRegions) Counts.Add(FString::FromInt(Fit.AmmoBins(Section, Kind)));
        GConfig->SetString(FitSection, Key, *FString::Join(Counts, TEXT(",")), File);
    }
}

bool ReadFit(const TCHAR* FitSection, Armory::FLoadout& Fit)
{
    const FString& File = RangePilotProfile::InventoryIni();
    int32 Version = 0;
    if (!GConfig->GetInt(FitSection, TEXT("Version"), Version, File) || Version != FitVersion) return false;

    // Original version-one saves can omit fit fields. Written fits store every weapon slot and plate.
    const int Factory = Armory::FactoryIndex(Fit);
    if (Factory < 0) return false;
    Fit = *Armory::FactoryFits[Factory];
    int32 Rating = 0;
    FString Type;
    if (GConfig->GetInt(FitSection, TEXT("EngineRating"), Rating, File) &&
        GConfig->GetString(FitSection, TEXT("EngineType"), Type, File))
    {
        if (Fit.Chassis().Technology == Armory::EFaction::Clan)
        {
            if (Type == TEXT("STD")) Fit.SetEngine({Armory::EEngineType::Standard, Rating});
            else if (Type == TEXT("CXL")) Fit.SetEngine({Armory::EEngineType::ClanXL, Rating});
            else if (Type == TEXT("XLR") || Type == TEXT("XL")) Fit.SetEngine({Fit.LegacyXlrEngineType(), Rating});
        }
        else if (Type == TEXT("XLR") || Type == TEXT("STD") || Type == TEXT("XL") || Type == TEXT("CXL"))
            Fit.SetEngine({Armory::EEngineType::XLR, Rating});
    }
    {
        FString Row;
        if (GConfig->GetString(FitSection, ChassisUpgradeKey, Row, RangePilotProfile::ChassisUpgradeIni()))
            ReadChassisUpgrades(Row, Fit);
    }
    for (const auto Region : MechChassis::AllRegions)
    {
        const FString Key = FString::Printf(TEXT("Armor.%s"), UTF8_TO_TCHAR(MechChassis::GetRegionName(Region)));
        FString Row, Front, Rear;
        int32 F = 0, R = 0;
        if (GConfig->GetString(FitSection, *Key, Row, File) && Row.Split(TEXT(","), &Front, &Rear) &&
            Front.IsNumeric() && Rear.IsNumeric() && LexTryParseString(F, *Front) && LexTryParseString(R, *Rear) &&
            FString::FromInt(F) == Front && FString::FromInt(R) == Rear) Fit.SetArmor(Region, F, R);
    }
    for (const auto Section : MechChassis::AllRegions)
    {
        FString Row;
        if (!GConfig->GetString(FitSection, UTF8_TO_TCHAR(MechChassis::GetRegionName(Section)), Row, File)) continue;
        TArray<FString> Fields;
        Row.ParseIntoArray(Fields, TEXT(","), false);
        const int32 Count = Fit.MountCount(Section);
        // Older local fits have fewer recorded torso positions. Preserve their known slots.
        if (Fields.IsEmpty()) continue;
        // Legacy rectangular rows can end in unused "-" cells on sparse stock chassis.
        bool bUnsupportedStation = false;
        for (int32 I = Count + 1; I < Fields.Num(); ++I)
            if (Fields[I] != TEXT("-")) bUnsupportedStation = true;
        if (bUnsupportedStation) continue;
        if (Fit.HasPods(Section))
        {
            const auto Preset = Armory::PresetFromId(TCHAR_TO_UTF8(*Fields[0]));
            if (!Preset || !Fit.SetPreset(Section, *Preset)) continue;
        }
        else if (Fields[0] != TEXT("-")) continue;
        for (int32 Socket = 0; Socket < Count; ++Socket)
        {
            const int32 Mount = Fit.MountIndex(Section, Socket);
            if (!Fit.IsActive(Mount)) continue;
            if (!Fields.IsValidIndex(Socket + 1))
            {
                Fit.SetWeapon(Mount, nullptr);
                continue;
            }
            const FString& Id = Fields[Socket + 1];
            if (Id == TEXT("-") || !Fit.SetWeapon(Mount, TCHAR_TO_UTF8(*Id)))
                Fit.SetWeapon(Mount, nullptr);
        }
    }
    // Ammo rows are optional extensions to the existing fit format. Missing rows keep that family's original stock feed.
    for (const auto Kind : Armory::AmmoTypes)
    {
        FString Row;
        if (!Fit.OffersAmmo(Kind) || !GConfig->GetString(FitSection, AmmoKeys[static_cast<std::size_t>(Kind)], Row, File)) continue;
        TArray<FString> Fields;
        Row.ParseIntoArray(Fields, TEXT(","), false);
        Armory::FAmmoBins Bins{};
        if (Fields.Num() != static_cast<int32>(Bins.size())) continue;
        bool Valid = true;
        for (int32 I = 0; I < Fields.Num(); ++I)
        {
            const FString& Field = Fields[I];
            const int32 Count = FCString::Atoi(*Field);
            if (Field != FString::FromInt(Count) || Count < 0 || Count > Fit.AmmoBinLimit(MechChassis::AllRegions[I]))
            {
                Valid = false;
                break;
            }
            Bins[I] = static_cast<std::uint8_t>(Count);
        }
        if (Valid) Fit.SetAmmoLayout(Kind, Bins);
    }
    return Fit.IsValid();
}

// Optional per-bay key beside the fit. Older saves have none, and nothing that writes a fit touches it.
constexpr TCHAR CallNameKey[] = TEXT("CallName");

constexpr TCHAR InventorySection[] = TEXT("Switchyard.MechBay.Inventory");
constexpr int32 InventoryVersion = 1;
constexpr int32 StarterId = 1;

bool CanWrite()
{
    int32 Version = 0;
    return GConfig && (!GConfig->GetInt(InventorySection, TEXT("Version"), Version, RangePilotProfile::InventoryIni()) || Version == InventoryVersion);
}

FString FitSectionFor(int32 Id)
{
    return Id == StarterId ? FString(StarterFitSection) : FString::Printf(TEXT("Switchyard.MechBay.Fit.%d"), Id);
}

FString LoadCallName(int32 Id)
{
    FString Stored;
    if (!GConfig || !GConfig->GetString(*FitSectionFor(Id), CallNameKey, Stored, RangePilotProfile::BayNameIni())) return FString();
    return SanitizeCallName(Stored);
}

bool ReadOwnedRow(const FString& Row, int32& Id, FString& Chassis)
{
    FString Number;
    return Row.Split(TEXT(":"), &Number, &Chassis) && LexTryParseString(Id, *Number) && Id > StarterId && !Chassis.IsEmpty();
}

// Keep IDs reserved for chassis whose content is currently uninstalled.
int32 AppendStockRow(TArray<FString>& Rows, FName ChassisId)
{
    TSet<int32> Reserved;
    int32 Highest = StarterId;
    for (const FString& Row : Rows)
    {
        int32 Id = 0;
        FString Name;
        if (ReadOwnedRow(Row, Id, Name))
        {
            Highest = FMath::Max(Highest, Id);
            Reserved.Add(Id);
        }
    }
    int32 NewId = StarterId + 1;
    if (Highest < MAX_int32) NewId = Highest + 1;
    else
    {
        while (Reserved.Contains(NewId))
        {
            if (NewId == MAX_int32) return 0;
            ++NewId;
        }
    }
    Rows.Add(FString::Printf(TEXT("%d:%s"), NewId, *ChassisId.ToString()));
    return NewId;
}

void FlushInventory()
{
    const FString& File = RangePilotProfile::InventoryIni();
    GConfig->Flush(false, File);
    RangePilotProfile::InventorySaved();
}

void WriteInventoryVersion()
{
    GConfig->SetInt(InventorySection, TEXT("Version"), InventoryVersion, RangePilotProfile::InventoryIni());
}

void WriteGroups(int32 Id, const Armory::FLoadout& Fit, const TimberWolf::FGroupSetup& Groups)
{
    TArray<FString> Fields{FString::FromInt(Groups.Chained)};
    for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        const auto* Weapon = Fit.WeaponAt(Mount);
        Fields.Add(Weapon ? FString::Printf(TEXT("%s:%u"), UTF8_TO_TCHAR(Weapon->Id), static_cast<uint32>(Groups.Members[Mount])) : TEXT("-"));
    }
    GConfig->SetString(*FitSectionFor(Id), TEXT("WeaponGroups"), *FString::Join(Fields, TEXT(",")), RangePilotProfile::InventoryIni());
}

}

FString SanitizeCallName(const FString& Raw)
{
    FString Clean;
    bool bGap = false;
    for (int32 I = 0; I < Raw.Len() && Clean.Len() < MaxCallNameLength; ++I)
    {
        const TCHAR Character = Raw[I];
        if (FChar::IsWhitespace(Character))
        {
            bGap = !Clean.IsEmpty();
            continue;
        }
        const bool bAllowed = FChar::IsAlnum(Character) || Character == TEXT('-') || Character == TEXT('_') || Character == TEXT('.') ||
            Character == TEXT('\'') || Character == TEXT('#') || Character == TEXT('+') || Character == TEXT('!');
        if (!bAllowed) continue;
        if (bGap && Clean.Len() + 1 < MaxCallNameLength) Clean.AppendChar(TEXT(' '));
        else if (bGap) break;
        bGap = false;
        Clean.AppendChar(Character);
    }
    return Clean;
}

bool SetCallName(int32 Id, const FString& Name, FString* Stored)
{
    const FString Clean = SanitizeCallName(Name);
    if (Stored) *Stored = Clean;
    if (!CanWrite() || !Load().Find(Id)) return false;
    // Names live in their own file when the account's inventory cannot carry them, so they never ride along with a fit save.
    const FString& File = RangePilotProfile::BayNameIni();
    const FString Section = FitSectionFor(Id);
    if (Clean.IsEmpty()) GConfig->RemoveKey(*Section, CallNameKey, File);
    else GConfig->SetString(*Section, CallNameKey, *Clean, File);
    if (File == RangePilotProfile::InventoryIni())
    {
        WriteInventoryVersion();
        FlushInventory();
    }
    else GConfig->Flush(false, File);
    return true;
}

void ImportLocalCallNames(const FString& OldFile)
{
    const FString& File = RangePilotProfile::BayNameIni();
    if (!GConfig || OldFile.IsEmpty() || OldFile == File || !CanWrite() || !IFileManager::Get().FileExists(*OldFile)) return;
    FConfigFile Old;
    Old.Read(OldFile);
    if (Old.Num() == 0) return;
    TArray<TPair<int32, FString>> Pending;
    const FInventory Bays = Load();
    for (const FOwnedMech& Bay : Bays.Owned)
    {
        // The current names win; the old file only fills bays that have none.
        FString Raw;
        if (!Bay.CallName.IsEmpty() || !Old.GetString(*FitSectionFor(Bay.Id), CallNameKey, Raw)) continue;
        const FString Clean = SanitizeCallName(Raw);
        if (!Clean.IsEmpty()) Pending.Emplace(Bay.Id, Clean);
    }
    if (!Pending.IsEmpty())
    {
        for (const auto& Row : Pending) GConfig->SetString(*FitSectionFor(Row.Key), CallNameKey, *Row.Value, File);
        GConfig->Flush(false, File);
        // Only a file that really holds the names lets the old one go.
        FConfigFile Stored;
        Stored.Read(File);
        for (const auto& Row : Pending)
        {
            FString Found;
            if (!Stored.GetString(*FitSectionFor(Row.Key), CallNameKey, Found) || Found != Row.Value) return;
        }
    }
    const FString Archive = FPaths::Combine(FPaths::GetPath(OldFile), TEXT("BayNames.imported.ini"));
    if (IFileManager::Get().Move(*Archive, *OldFile, true) && GConfig->FindConfigFile(OldFile)) GConfig->UnloadFile(OldFile);
}

void ImportLocalChassisUpgrades(const FString& OldFile)
{
    const FString& File = RangePilotProfile::ChassisUpgradeIni();
    if (!GConfig || OldFile == File || !CanWrite() || !IFileManager::Get().FileExists(*OldFile)) return;
    FConfigFile Old;
    Old.Read(OldFile);
    bool bChanged = false;
    for (const auto& Bay : Load().Owned)
    {
        const FString Section = FitSectionFor(Bay.Id);
        FString Row;
        if (GConfig->GetString(*Section, ChassisUpgradeKey, Row, File) || !Old.GetString(*Section, ChassisUpgradeKey, Row)) continue;
        auto Fit = Bay.Fit;
        if (!ReadChassisUpgrades(Row, Fit)) continue;
        GConfig->SetString(*Section, ChassisUpgradeKey, *Row, File);
        bChanged = true;
    }
    if (bChanged) GConfig->Flush(false, File);
}

bool UsesReferenceFits()
{
#if !UE_BUILD_SHIPPING
    // Existing combat and hangar drills exercise the original armed configurations.
    const TCHAR* Args = FCommandLine::Get();
    FString FixtureValue;
    return FParse::Value(Args, TEXT("AirFit="), FixtureValue) || FParse::Value(Args, TEXT("RangeHangarSmoke="), FixtureValue) ||
        FParse::Param(Args, TEXT("RangeSmoke")) || FParse::Param(Args, TEXT("RangeCanyonSmoke")) ||
        FParse::Param(Args, TEXT("RangeImpactDemo")) || FParse::Param(Args, TEXT("RangeSightSmoke")) ||
        FParse::Param(Args, TEXT("RangeParitySmoke")) || FParse::Param(Args, TEXT("RangeLaserPreview")) ||
        FParse::Param(Args, TEXT("RangeDrivePreview")) || FParse::Param(Args, TEXT("RangeMechLabSmoke")) ||
        FParse::Param(Args, TEXT("RangeScaleSmoke")) || FParse::Param(Args, TEXT("RangeMechLabReload")) ||
        FParse::Param(Args, TEXT("RangeHangarReload")) || FParse::Param(Args, TEXT("RangeHangarSmoke")) ||
        FParse::Param(Args, TEXT("RangeDragonSlayerBay")) || FParse::Param(Args, TEXT("RangeInventoryMigration")) ||
        FParse::Param(Args, TEXT("RangeMenuMusic"));
#else
    return false;
#endif
}

TConstArrayView<FChassis> Catalog()
{
    static const TArray<FChassis> Available = []
    {
        TArray<FChassis> Entries;
        const auto Add = [&Entries](const Armory::FLoadout& Stock, const TCHAR* Name, const TCHAR* ChassisClass,
            const TCHAR* Exterior, const TCHAR* Interior)
        {
            const FString Variant = UTF8_TO_TCHAR(Stock.Chassis().Id);
            FString Family(Name);
            // Roster labels end in the variant ID. The Victor predates that convention.
            if (Stock.IsDragonSlayer()) Family = TEXT("Victor");
            else Family.RemoveFromEnd(TEXT(" ") + Variant, ESearchCase::IgnoreCase);
            Entries.Add({FName(*Variant), Name, ChassisClass, Stock.Chassis().MaxTons,
                (UsesReferenceFits() || Stock.UsesStockPorts()) ? Stock : Armory::MechLabStarterFit(Stock.Chassis()), Exterior, Interior, FName(*Family)});
        };
        Add(Armory::TimberWolfStock, TEXT("Timber Wolf"), TEXT("Heavy"), DragonSlayer::TimberExterior(),
            TEXT("/Game/LocalPlaytests/TimberWolfCockpit/SM_TimberWolfCockpit"));
        if (DragonSlayer::Installed())
            Add(Armory::DragonSlayerStock, TEXT("Victor Dragon Slayer"), TEXT("Assault"), DragonSlayer::Skin, DragonSlayer::Interior);
        for (const auto& Port : RangeStockPort::Ports)
            if (Port.Installed()) Add(Port.Factory, Port.Name, Port.Class, Port.Skin, Port.Interior);
        return Entries;
    }();
    return Available;
}

const FChassis* FindChassis(FName Id)
{
    for (const FChassis& Chassis : Catalog()) if (Chassis.Id == Id) return &Chassis;
    return nullptr;
}

const FChassis* FindChassis(const Armory::FLoadout& Fit)
{
    return FindChassis(FName(UTF8_TO_TCHAR(Fit.Chassis().Id)));
}

const FOwnedMech* FInventory::Find(int32 Id) const
{
    return Owned.FindByPredicate([Id](const FOwnedMech& Mech) { return Mech.Id == Id; });
}

const FOwnedMech& FInventory::Active() const
{
    const FOwnedMech* Mech = Find(ActiveId);
    return Mech ? *Mech : Owned[0];
}

FInventory Load()
{
    FInventory Inventory;
    const FChassis& Starter = Catalog()[0];
    Inventory.Owned.Add({StarterId, Starter.Id, Starter.StockFit});
    TArray<FString> Rows;
    const bool bWritable = CanWrite();
    bool bChanged = false;
    // Bay 1 uses the original fit section, even for saves predating the inventory.
    if (GConfig)
    {
        Inventory.bHasEquippedFit = ReadFit(StarterFitSection, Inventory.Owned[0].Fit);
        Inventory.Owned[0].CallName = LoadCallName(StarterId);
    }
    if (bWritable)
    {
        const FString& File = RangePilotProfile::InventoryIni();
        GConfig->GetArray(InventorySection, TEXT("Owned"), Rows, File);
        for (const FString& Row : Rows)
        {
            int32 Id = 0;
            FString Chassis;
            if (!ReadOwnedRow(Row, Id, Chassis) || Inventory.Find(Id)) continue;
            const FChassis* Definition = FindChassis(FName(*Chassis));
            if (!Definition) continue;
            FOwnedMech Mech{Id, Definition->Id, Definition->StockFit};
            ReadFit(*FitSectionFor(Id), Mech.Fit);
            Mech.CallName = LoadCallName(Id);
            Inventory.Owned.Add(MoveTemp(Mech));
        }
        int32 Selected = 0;
        if (GConfig->GetInt(InventorySection, TEXT("ActiveId"), Selected, File) && Inventory.Find(Selected))
        {
            Inventory.ActiveId = Selected;
            Inventory.bHasEquippedFit = true;
        }
        // Strip the retired account field before a migrated profile can be synchronized.
        bChanged = GConfig->RemoveKey(InventorySection, TEXT("Balance"), File);
    }
    for (const FChassis& Chassis : Catalog())
    {
        if (Inventory.Owned.ContainsByPredicate([&Chassis](const FOwnedMech& Bay) { return Bay.ChassisId == Chassis.Id; })) continue;
        const int32 Id = AppendStockRow(Rows, Chassis.Id);
        if (Id == 0) continue;
        const auto Fit = Armory::DefaultBayFit(Chassis.StockFit);
        Inventory.Owned.Add({Id, Chassis.Id, Fit});
        if (bWritable)
        {
            WriteFit(*FitSectionFor(Id), Fit);
            bChanged = true;
        }
    }
    if (bChanged)
    {
        WriteInventoryVersion();
        GConfig->SetArray(InventorySection, TEXT("Owned"), Rows, RangePilotProfile::InventoryIni());
        FlushInventory();
    }
    return Inventory;
}

int32 AddStockCopy(FName ChassisId)
{
    const FChassis* Chassis = FindChassis(ChassisId);
    if (!Chassis || !CanWrite()) return 0;
    Load();
    TArray<FString> Rows;
    GConfig->GetArray(InventorySection, TEXT("Owned"), Rows, RangePilotProfile::InventoryIni());
    const int32 Id = AppendStockRow(Rows, ChassisId);
    if (!Id) return 0;
    WriteInventoryVersion();
    GConfig->SetArray(InventorySection, TEXT("Owned"), Rows, RangePilotProfile::InventoryIni());
    WriteFit(*FitSectionFor(Id), Armory::DefaultBayFit(Chassis->StockFit));
    FlushInventory();
    return Id;
}

bool SelectOwned(int32 Id)
{
    if (!CanWrite() || !Load().Find(Id)) return false;
    WriteInventoryVersion();
    GConfig->SetInt(InventorySection, TEXT("ActiveId"), Id, RangePilotProfile::InventoryIni());
    FlushInventory();
    return true;
}

bool EquipFit(int32 Id, const Armory::FLoadout& Fit)
{
    const auto Inventory = Load();
    const auto* Owned = Inventory.Find(Id);
    if (!CanWrite() || !Fit.IsDeployable() || !Owned || !Owned->Fit.SameChassis(Fit)) return false;
    bool bHasGroups;
    const auto Groups = LoadGroups(Id, Fit, &bHasGroups);
    if (bHasGroups) WriteGroups(Id, Fit, Groups);
    WriteFit(*FitSectionFor(Id), Fit);
    WriteInventoryVersion();
    GConfig->SetInt(InventorySection, TEXT("ActiveId"), Id, RangePilotProfile::InventoryIni());
    FlushInventory();
    return true;
}

TimberWolf::FGroupSetup LoadGroups(int32 Id, const Armory::FLoadout& Fit, bool* bFound)
{
    auto Groups = TimberWolf::FGroupSetup::ForLoadout(Fit);
    if (bFound) *bFound = false;
    FString Row;
    if (!GConfig || !GConfig->GetString(*FitSectionFor(Id), TEXT("WeaponGroups"), Row, RangePilotProfile::InventoryIni())) return Groups;
    TArray<FString> Fields;
    Row.ParseIntoArray(Fields, TEXT(","), false);
    constexpr int32 MaxMask = (1 << TimberWolf::GroupCount) - 1;
    int32 Chains;
    if (Fields.IsEmpty() || !LexTryParseString(Chains, *Fields[0]) || Chains < 0 || Chains > MaxMask) return Groups;
    Groups.Chained = static_cast<unsigned>(Chains);
    for (int32 Mount = 0; Mount < Armory::SocketCount && Fields.IsValidIndex(Mount + 1); ++Mount)
    {
        const auto* Weapon = Fit.WeaponAt(Mount);
        FString WeaponId, MaskText;
        int32 Mask = 0;
        if (Weapon && Fields[Mount + 1].Split(TEXT(":"), &WeaponId, &MaskText) &&
            WeaponId == UTF8_TO_TCHAR(Weapon->Id) && LexTryParseString(Mask, *MaskText) && Mask >= 0 && Mask <= MaxMask)
            Groups.Members[Mount] = static_cast<uint8>(Mask);
    }
    if (bFound) *bFound = true;
    return Groups;
}

bool SaveGroups(int32 Id, const Armory::FLoadout& Fit, const TimberWolf::FGroupSetup& Groups)
{
    const auto Inventory = Load();
    const auto* Owned = Inventory.Find(Id);
    if (!CanWrite() || !Fit.IsValid() || !Owned || !Owned->Fit.SameChassis(Fit)) return false;
    WriteGroups(Id, Fit, Groups);
    FlushInventory();
    return true;
}
}
