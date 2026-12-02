#pragma once

#include "TimberWolfArsenal.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "RangeMenuInput.h"

class ARangeWalker;
class SScrollBox;
class SVerticalBox;

class SRangeHangarGroups final : public SRangeShortcutMenu
{
public:
    SLATE_BEGIN_ARGS(SRangeHangarGroups) {}
        SLATE_ARGUMENT(TWeakObjectPtr<ARangeWalker>, Pilot)
    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs);
    void SetMech(int32 InOwnedId, const Armory::FLoadout& Installed);
    bool SupportsKeyboardFocus() const override { return true; }
    FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;

private:
    void LoadGroups();
    void AddMountSection(SVerticalBox& Table, bool bArms);
    TSharedRef<SWidget> MakeMountRow(int32 Row, const Armory::FWeaponDefinition& Weapon);
    FReply ToggleCell(int32 Row, int32 Group);
    FReply Save();
    FReply Revert();
    bool HasChanges() const;

    TWeakObjectPtr<ARangeWalker> Pilot;
    int32 OwnedId = 0;
    Armory::FLoadout Fitted;
    TimberWolf::FGroupSetup SavedGroups;
    TimberWolf::FGroupSetup Draft;
    TArray<int32> Mounts;
    TArray<TSharedRef<SWidget>> RowWidgets;
    TSharedPtr<SVerticalBox> Table;
    TSharedPtr<SScrollBox> Scroller;
    int32 CursorRow = 0;
    int32 CursorGroup = 1;
};
