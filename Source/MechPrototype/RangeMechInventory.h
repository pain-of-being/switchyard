#pragma once

#include "CoreMinimal.h"
#include "TimberWolfArsenal.h"

namespace RangeMechInventory
{
struct FChassis
{
    FName Id;
    FString Name;
    FString ClassName;
    int32 Tons;
    Armory::FLoadout StockFit;
    const TCHAR* ExteriorAsset;
    const TCHAR* InteriorAsset;
    FName Family;
};

struct FOwnedMech
{
    int32 Id;
    FName ChassisId;
    Armory::FLoadout Fit;
    // Optional pilot-chosen name for this bay. Empty keeps the chassis name. Always passed through SanitizeCallName.
    FString CallName;
};

struct FInventory
{
    int32 ActiveId = 1;
    TArray<FOwnedMech> Owned;
    bool bHasEquippedFit = false;

    const FOwnedMech* Find(int32 Id) const;
    const FOwnedMech& Active() const;
};

bool UsesReferenceFits();
TConstArrayView<FChassis> Catalog();
const FChassis* FindChassis(FName Id);
const FChassis* FindChassis(const Armory::FLoadout& Fit);
FInventory Load();

inline constexpr int32 MaxCallNameLength = 24;
// A call name is one line of letters, digits, spaces and - _ . ' # + !, trimmed, with runs of space collapsed, cut to
// MaxCallNameLength. Everything else, including every character a config line treats specially, is dropped.
FString SanitizeCallName(const FString& Raw);
// Stores (or, for an empty result, removes) the bay's call name beside its fit and leaves every other key alone. The
// bay keeps its ID, fit and groups; duplicate names are allowed. Returns false if the bay is unknown or not writable.
bool SetCallName(int32 Id, const FString& Name, FString* Stored = nullptr);
// Upgrade migration: copies the valid, nonempty call names an old local-only names file holds for owned bays that have no name
// in the current names file (the current names win), flushes that file once without uploading, then archives the old file as
// BayNames.imported.ini beside it. If the names cannot be stored, the old file stays where it was.
void ImportLocalCallNames(const FString& OldFile);
void ImportLocalChassisUpgrades(const FString& OldFile);

// Adds an independent factory loadout in a new bay and returns its ID, or zero on failure.
int32 AddStockCopy(FName ChassisId);
// Selects an existing bay without rewriting its saved design. Deployment separately validates tonnage.
bool SelectOwned(int32 Id);
bool EquipFit(int32 Id, const Armory::FLoadout& Fit);
TimberWolf::FGroupSetup LoadGroups(int32 Id, const Armory::FLoadout& Fit, bool* bFound = nullptr);
bool SaveGroups(int32 Id, const Armory::FLoadout& Fit, const TimberWolf::FGroupSetup& Groups);
}
