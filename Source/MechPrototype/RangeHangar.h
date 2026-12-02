#pragma once

#include "MechLoadout.h"
#include "RangeMechInventory.h"
#include "RangeMenuInput.h"

class ARangeWalker;
class SRangeSettings;
class SRangePilotAccount;
class SBox;
class SEditableTextBox;
class SScrollBox;
class SSearchBox;
class SRangeMechLab;
class SRangeHangarGroups;
class SRangeHangarViewport;

enum class EHangarPage : uint8 { Home, Bays, Loadout, Groups };

class SRangeHangar final : public SRangeShortcutMenu
{
public:
    SLATE_BEGIN_ARGS(SRangeHangar) : _Loadout(Armory::TimberWolfStock), _StartInLab(false) {}
        SLATE_ARGUMENT(Armory::FLoadout, Loadout)
        SLATE_ARGUMENT(TSharedPtr<SRangeMechLab>, LoadoutPage)
        SLATE_ARGUMENT(TSharedPtr<SRangeHangarViewport>, Scene)
        SLATE_ARGUMENT(TSharedPtr<SRangeHangarGroups>, GroupsPage)
        SLATE_ARGUMENT(bool, StartInLab)
        SLATE_ARGUMENT(FName, InitialMap)
        SLATE_EVENT(FSimpleDelegate, OnDeploy)
        SLATE_EVENT(FSimpleDelegate, OnCancel)
        SLATE_ARGUMENT(TWeakObjectPtr<ARangeWalker>, Pilot)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    void SetPage(EHangarPage Next);
    EHangarPage GetPage() const { return Page; }
    int32 GetSelectedMechId() const { return SelectedMechId; }
    const Armory::FLoadout& GetSelectedFit() const { return Fit; }
    FName GetSelectedMapPackage() const { return SelectedMap; }
    // The pilot's call name for a bay, or empty. For the roster and its checks.
    FString GetBayCallName(int32 OwnedId) const;
    void SetBaySearch(const FString& Text);
    int32 GetMatchingBayCount() const { return MatchingBays; }
    bool SupportsKeyboardFocus() const override { return true; }
    FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
    FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
    FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
    FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;

private:
    FReply OpenSettings();
    void CloseSettings();
    FReply OpenPilotAccount();
    void ClosePilotAccount();
    bool HasPendingPilotDraft() const;
    TSharedRef<SWidget> MakeHeader();
    TSharedRef<SWidget> MakeRail();
    TSharedRef<SWidget> MakeFooter();
    TSharedRef<SWidget> MakeHome();
    TSharedRef<SWidget> MakeMapSelector();
    // A selectable fit within a chassis family.
    struct FBayEntry
    {
        const RangeMechInventory::FChassis* Chassis = nullptr;
        int32 OwnedId = 0;
        Armory::FLoadout Fit;
        FString CallName;
    };
    TSharedRef<SWidget> MakeBays();
    TSharedRef<SWidget> MakeBayFilters();
    TSharedRef<SWidget> MakeBayListing(const TArray<FBayEntry>& Entries);
    TSharedRef<SWidget> MakeChassisTile(const FBayEntry& Entry, int32 Count, bool bSelected);
    TSharedRef<SWidget> MakeBayVariants();
    FReply SelectBayEntry(int32 OwnedId, FName Variant);
    const RangeMechInventory::FChassis* BrowsedChassis() const;
    void RefreshBayPreview();
    TSharedRef<SWidget> MakeBayDetail();
    TArray<FBayEntry> CollectBays(bool bClassFilter) const;
    bool BayHasDraft(int32 OwnedId) const;
    void RefreshBayListing();
    void RefreshBayDetail();
    void ScrollSelectedBayIntoView();
    EActiveTimerReturnType ScrollBayTimer(double Now, float Delta);
    void BeginRename();
    void EndRename(bool bSave, bool bClear);
    EActiveTimerReturnType FocusRenameTimer(double Now, float Delta);
    // Makes a bay the selected one (keeping each bay's unsaved draft) without changing the page.
    void SelectOwned(int32 OwnedId);
    void ChooseMech(int32 OwnedId, EHangarPage Destination);
    void AddChassisCopy(FName ChassisId);
    TSharedRef<SWidget> MakeFitSummary();
    TSharedRef<SWidget> MakeNavigation(const TCHAR* Name, EHangarPage Destination, bool bTab = false);
    FVector2D DesignSize() const;

    Armory::FLoadout Fit;
    EHangarPage Page = EHangarPage::Home;
    TSharedPtr<SRangeMechLab> LoadoutPage;
    TSharedPtr<SRangeHangarGroups> GroupsPage;
    TSharedPtr<SRangeHangarViewport> Scene;
    TSharedPtr<SBox> PageHost;
    TSharedPtr<SSearchBox> BaySearch;
    TSharedPtr<SBox> BayListing;
    TSharedPtr<SBox> BayFilters;
    TSharedPtr<SBox> BayDetail;
    TSharedPtr<SScrollBox> BayScroll;
    TWeakPtr<SWidget> SelectedChassisTile;
    TArray<FBayEntry> VisibleFamilyBays;
    RangeMechInventory::FInventory Inventory;
    int32 SelectedMechId = 1;
    int32 MatchingBays = 0;
    int32 MatchingChassis = 0;
    bool bShowCatalog = false;
    FName CatalogPreview;
    TMap<int32, Armory::FLoadout> EditedFits;
    FSimpleDelegate Deploy, Cancel;
    TArray<FName> MapOptions;
    FName SelectedMap;
    FString SearchText;
    FString FitName;
    int32 MenuScalePercent = 100;
    TWeakObjectPtr<ARangeWalker> Pilot;
    TSharedPtr<SRangeSettings> Settings;
    TSharedPtr<SBox> SettingsLayer;
    TSharedPtr<SRangePilotAccount> PilotAccount;
    TSharedPtr<SBox> PilotAccountLayer;
    TSharedPtr<SEditableTextBox> RenameBox;
    bool bRenaming = false;
    FString BayClass; // Empty lists every class.
    FString BayNotice;
};
