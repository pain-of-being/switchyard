#pragma once

#include "RangeMechLabDrag.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "RangeMenuInput.h"

class SBox;
class SScrollBox;

DECLARE_DELEGATE_OneParam(FOnApplyRangeLoadout, const Armory::FLoadout&);
DECLARE_DELEGATE_OneParam(FOnRangeDraftChanged, const Armory::FLoadout&);

class SRangeMechLab final : public SRangeShortcutMenu
{
public:
    SLATE_BEGIN_ARGS(SRangeMechLab) : _Loadout(Armory::TimberWolfStock) {}
        SLATE_ARGUMENT(Armory::FLoadout, Loadout)
        SLATE_ARGUMENT(TWeakObjectPtr<UObject>, WorldContext)
        SLATE_EVENT(FOnApplyRangeLoadout, OnApply)
        SLATE_EVENT(FOnRangeDraftChanged, OnDraftChanged)
        SLATE_EVENT(FSimpleDelegate, OnCancel)
    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs);
    bool SupportsKeyboardFocus() const override { return true; }
    FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;

    const Armory::FLoadout& GetDraft() const { return Draft; }
    MechChassis::ERegion GetSelectedSection() const { return Section; }
    void SelectSection(MechChassis::ERegion Region);
    bool SetSectionVersion(MechChassis::ERegion Region, const char* VersionId);
    // Zero-based socket within this section. Null or empty clears the weapon.
    bool SetSocketWeapon(MechChassis::ERegion Region, int32 Socket, const char* WeaponId);
    bool SetArmorFacing(MechChassis::ERegion Region, bool bRear, int32 Points);
    bool SetFittedEngine(Armory::FEngine Engine);
    void RestoreStarterFit();
    void OpenOwnedFit(const Armory::FLoadout& Installed, const Armory::FLoadout& Working, const Armory::FLoadout& Starter);
    bool HasPendingChanges() const { return ModifiedSectionCount() != 0; }
    bool CancelWeaponPlacement();
    void PromptToApply();
    bool ApplyDraft();
    void CancelDraft();
    TSharedRef<SWidget> WithOutsideDropTarget(const TSharedRef<SWidget>& Content, TAttribute<bool> Active);

private:
    FString StationName(MechChassis::ERegion Region, int32 Local) const;
    TSharedRef<SWidget> MakeDiagram();
    TSharedRef<SWidget> MakeSectionCard(MechChassis::ERegion Region);
    TSharedRef<SWidget> MakeArmorControl(MechChassis::ERegion Region, bool bRear);
    TSharedRef<SWidget> MakeWarehouse();
    TSharedRef<SWidget> MakeWeaponComparison(int32 CandidateIndex, Armory::ESocketKind Family);
    void BeginWeaponPlacement(const RangeLabDrag::FItem& Item, MechChassis::ERegion Region, int32 Local);
    void ResetWeaponPlacement();
    TSharedRef<SWidget> MakeWeaponPlacement();
    TSharedRef<SWidget> MakeFooter();
    TSharedRef<SWidget> MakeFitStats();
    void RefreshWarehouse(bool bKeepScroll = false);
    void RefreshSection(MechChassis::ERegion Region);
    void RefreshFit(bool bKeepScroll = false);
    void NotifyDraftChanged();
    void EnsureActiveSocket();
    TSharedRef<SWidget> WithDropTarget(const RangeLabDrag::FTarget& Target, const TSharedRef<SWidget>& Content);
    enum class EDropAction { Test, Place, Confirm };
    bool TryDrop(const RangeLabDrag::FItem& Item, const RangeLabDrag::FTarget& Target, EDropAction Action);
    void RestoreMatchingAmmoPolicy(Armory::EAmmo Ammo);
    bool IsSectionModified(MechChassis::ERegion Region) const;
    int32 ModifiedSectionCount() const;
    FReply RevertSection();

    TWeakObjectPtr<UObject> WorldContext;
    bool bWasOverweight = false;
    bool bShowPreview = false;
    Armory::FLoadout InitialFit;
    Armory::FLoadout StarterFit;
    Armory::FLoadout Draft;
    Armory::FCriticalFit Space;
    MechChassis::ERegion Section = MechChassis::ERegion::LeftArm;
    FOnApplyRangeLoadout Apply;
    FOnRangeDraftChanged DraftChanged;
    FSimpleDelegate Cancel;
    int32 Socket = INDEX_NONE;
    bool bExplicitMount = false;
    TOptional<RangeLabDrag::FItem> PlacementItem;
    TSet<int32> CompatibleMounts;
    bool bReviewingMount = false;
    enum class EWarehouseTab { Equipment, Pods, Ammo, Utilities, Engines, Chassis };
    EWarehouseTab Tab = EWarehouseTab::Equipment;
    bool bCompatibleOnly = false;
    bool bPromptToApply = false;
    FString DropNotice;
    std::array<TSharedPtr<SBox>, MechChassis::RegionCount> Cards;
    TSharedPtr<SBox> Warehouse;
    TSharedPtr<SScrollBox> WarehouseList;
};
