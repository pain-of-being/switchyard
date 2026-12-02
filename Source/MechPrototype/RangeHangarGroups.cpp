#include "RangeHangarGroups.h"
#include "RangeKeyBindings.h"

#include "Brushes/SlateColorBrush.h"
#include "InputCoreTypes.h"
#include "RangeMechInventory.h"
#include "RangeWalker.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace HangarGroupsUI
{
const FLinearColor Panel(FColor(16, 16, 18));
const FLinearColor Header(FColor(55, 55, 63));
const FLinearColor Rim(FColor(81, 82, 89));
const FLinearColor White(FColor(231, 232, 236));
const FLinearColor Muted(FColor(165, 166, 171));
const FLinearColor Cyan(FColor(31, 211, 251));

const FSlateBrush* Fill() { return FCoreStyle::Get().GetBrush("WhiteBrush"); }

TSharedRef<STextBlock> Label(const FString& Value, int32 Size, FLinearColor Color)
{
    return SNew(STextBlock).Text(FText::FromString(Value))
        .Font(FCoreStyle::GetDefaultFontStyle("BoldCondensed", Size)).ColorAndOpacity(Color);
}

const FButtonStyle& FlatButton()
{
    static const FButtonStyle Style = FButtonStyle()
        .SetNormal(FSlateColorBrush(FLinearColor::White))
        .SetHovered(FSlateColorBrush(FLinearColor(1.65f, 1.65f, 1.65f)))
        .SetPressed(FSlateColorBrush(FLinearColor(.65f, .65f, .65f)))
        .SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
    return Style;
}

TSharedRef<SWidget> KeyHint(FName Action, const TCHAR* Description)
{
    return SNew(SBorder).BorderImage(Fill()).BorderBackgroundColor(FLinearColor(FColor(32, 32, 36))).Padding(4, 3)
    [
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
        [
            SNew(SBorder).BorderImage(Fill()).BorderBackgroundColor(Cyan).Padding(1)
            [
                SNew(SBorder).BorderImage(Fill()).BorderBackgroundColor(FLinearColor(FColor(17, 58, 78))).Padding(4, 1)
                [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("BoldCondensed", 8)).ColorAndOpacity(Cyan)
                    .Text_Lambda([Action] { return FText::FromString(RangeKeyBindings::ActionLabel(Action)); })]
            ]
        ]
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(5, 0, 1, 0)
        [Label(Description, 8, White)]
    ];
}

FString WeaponLabel(const Armory::FWeaponDefinition& Weapon)
{
    FString Name = UTF8_TO_TCHAR(Weapon.Name);
    if (Weapon.Faction == Armory::EFaction::Clan) Name = TEXT("C-") + Name;
    if (Weapon.Delivery == Armory::EDelivery::Beam) Name += TEXT(" LASER");
    return Name;
}
}

void SRangeHangarGroups::Construct(const FArguments& InArgs)
{
    Pilot = InArgs._Pilot;
    const auto Body = SNew(SVerticalBox);
    Body->AddSlot().AutoHeight()
    [
        SNew(SBorder).BorderImage(HangarGroupsUI::Fill()).BorderBackgroundColor(HangarGroupsUI::Rim).Padding(1)
        [
            SNew(SBorder).BorderImage(HangarGroupsUI::Fill()).BorderBackgroundColor(HangarGroupsUI::Panel).Padding(0)
            [SAssignNew(Table, SVerticalBox)]
        ]
    ];
    const auto Actions = SNew(SHorizontalBox);
    const auto AddAction = [this, &Actions](const TCHAR* Title, FName WidgetTag, FOnClicked Click)
    {
        Actions->AddSlot().AutoWidth().Padding(6, 0, 0, 0)
        [
            SNew(SBox).WidthOverride(84).HeightOverride(17)
            [
                SNew(SButton).Tag(WidgetTag).ButtonStyle(&HangarGroupsUI::FlatButton()).ButtonColorAndOpacity(FLinearColor(FColor(90, 92, 97)))
                .IsEnabled(this, &SRangeHangarGroups::HasChanges).ContentPadding(0)
                .HAlign(HAlign_Center).VAlign(VAlign_Center).Cursor(EMouseCursor::Hand).OnClicked(Click)
                [HangarGroupsUI::Label(Title, 9, HangarGroupsUI::White)]
            ]
        ];
    };
    AddAction(TEXT("SAVE"), TEXT("Hangar.Groups.Save"), FOnClicked::CreateSP(this, &SRangeHangarGroups::Save));
    AddAction(TEXT("REVERT"), TEXT("Hangar.Groups.Revert"), FOnClicked::CreateSP(this, &SRangeHangarGroups::Revert));
    Body->AddSlot().AutoHeight().HAlign(HAlign_Right).Padding(0, 7, 0, 7)[Actions];
    const TCHAR* Shortcuts[][2] = {
        {TEXT("GroupUp"), TEXT("HIGHLIGHT UP")}, {TEXT("GroupDown"), TEXT("HIGHLIGHT DOWN")},
        {TEXT("GroupLeft"), TEXT("HIGHLIGHT LEFT")}, {TEXT("GroupRight"), TEXT("HIGHLIGHT RIGHT")},
        {TEXT("GroupAssign"), TEXT("TOGGLE WEAPON GROUP")}
    };
    for (const auto& Shortcut : Shortcuts)
        Body->AddSlot().AutoHeight().HAlign(HAlign_Right).Padding(0, 1, 0, 0)[HangarGroupsUI::KeyHint(Shortcut[0], Shortcut[1])];

    ChildSlot.HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(38, 27, 0, 8)
    [
        SNew(SBox).WidthOverride(240)
        [
            SAssignNew(Scroller, SScrollBox).ScrollBarVisibility(EVisibility::Collapsed)
            + SScrollBox::Slot()[Body]
        ]
    ];
    if (const ARangeWalker* Walker = Pilot.Get())
        SetMech(RangeMechInventory::Load().ActiveId, Walker->GetArsenal().GetLoadout());
}

void SRangeHangarGroups::SetMech(int32 InOwnedId, const Armory::FLoadout& Installed)
{
    if (OwnedId == InOwnedId && HasChanges())
    {
        bool bSameWeapons = true;
        for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
            if (Fitted.WeaponIndex(Mount) != Installed.WeaponIndex(Mount)) bSameWeapons = false;
        if (bSameWeapons) return;
    }
    if (OwnedId != InOwnedId)
    {
        CursorRow = 0;
        CursorGroup = 1;
    }
    OwnedId = InOwnedId;
    Fitted = Installed;
    LoadGroups();
}

void SRangeHangarGroups::LoadGroups()
{
    Table->ClearChildren();
    RowWidgets.Reset();
    Mounts.Reset();
    if (OwnedId > 0)
    {
        const ARangeWalker* Walker = Pilot.Get();
        SavedGroups = Walker && RangeMechInventory::Load().ActiveId == OwnedId ?
            Walker->GetArsenal().Groups : RangeMechInventory::LoadGroups(OwnedId, Fitted);
        Draft = SavedGroups;
        AddMountSection(*Table, true);
        AddMountSection(*Table, false);
    }
    if (Mounts.IsEmpty())
    {
        Table->AddSlot().AutoHeight().Padding(9, 6)[HangarGroupsUI::Label(TEXT("NO WEAPONS FITTED"), 10, HangarGroupsUI::Muted)];
    }
    CursorRow = FMath::Clamp(CursorRow, 0, FMath::Max(0, Mounts.Num() - 1));
}

void SRangeHangarGroups::AddMountSection(SVerticalBox& Rows, bool bArms)
{
    Rows.AddSlot().AutoHeight()
    [
        SNew(SBorder).BorderImage(HangarGroupsUI::Fill()).BorderBackgroundColor(HangarGroupsUI::Header).Padding(5, 2)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [SNew(SBox).WidthOverride(16)[HangarGroupsUI::Label(bArms ? TEXT("○") : TEXT("+"), 10, HangarGroupsUI::Muted)]]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[HangarGroupsUI::Label(bArms ? TEXT("ARMS") : TEXT("TORSO"), 10, HangarGroupsUI::White)]
        ]
    ];
    const int32 SectionStart = Mounts.Num();
    for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        const auto Region = Fitted.RegionForMount(Mount);
        const bool bArm = Region == MechChassis::ERegion::LeftArm || Region == MechChassis::ERegion::RightArm;
        const auto* Weapon = Fitted.WeaponAt(Mount);
        if (bArm != bArms || !Weapon) continue;
        const int32 Row = Mounts.Add(Mount);
        const auto RowWidget = MakeMountRow(Row, *Weapon);
        RowWidgets.Add(RowWidget);
        Rows.AddSlot().AutoHeight()[RowWidget];
    }
    if (SectionStart == Mounts.Num() && Fitted.WeaponCount() > 0)
        Rows.AddSlot().AutoHeight().Padding(9, 4)[HangarGroupsUI::Label(TEXT("NO WEAPONS"), 9, HangarGroupsUI::Muted)];
}

TSharedRef<SWidget> SRangeHangarGroups::MakeMountRow(int32 Row, const Armory::FWeaponDefinition& Weapon)
{
    const int32 Mount = Mounts[Row];
    const FString Location = UTF8_TO_TCHAR(TimberWolf::MountLocation(Fitted.RegionForMount(Mount)));
    const FString Name = HangarGroupsUI::WeaponLabel(Weapon);
    const auto Cells = SNew(SHorizontalBox);
    for (int32 Group = 1; Group <= TimberWolf::GroupCount; ++Group)
    {
        Cells->AddSlot().AutoWidth()
        [
            SNew(SBox).WidthOverride(17).HeightOverride(18)
            [
                SNew(SButton).Tag(FName(*FString::Printf(TEXT("Hangar.Groups.Cell.%d.%d"), Mount, Group)))
                .ButtonStyle(&HangarGroupsUI::FlatButton()).IsFocusable(false).ContentPadding(0)
                .HAlign(HAlign_Center).VAlign(VAlign_Center).Cursor(EMouseCursor::Hand)
                .ToolTipText(FText::FromString(FString::Printf(TEXT("%s (%s)  /  Group %d"), *Name, *Location, Group)))
                .ButtonColorAndOpacity_Lambda([this, Row, Group]
                {
                    return FSlateColor(CursorRow == Row && CursorGroup == Group ? HangarGroupsUI::Header : HangarGroupsUI::Panel);
                })
                .OnClicked(this, &SRangeHangarGroups::ToggleCell, Row, Group)
                [
                    SNew(STextBlock).Text(FText::AsNumber(Group)).Font(FCoreStyle::GetDefaultFontStyle("BoldCondensed", 11))
                    .ColorAndOpacity_Lambda([this, Mount, Group]
                    {
                        return FSlateColor(Draft.Has(Mount, Group) ? HangarGroupsUI::Cyan : HangarGroupsUI::Muted);
                    })
                ]
            ]
        ];
    }
    Cells->AddSlot().FillWidth(1.f).VAlign(VAlign_Center).Padding(4, 0, 0, 0)
    [
        SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly).HAlign(HAlign_Left)
        [HangarGroupsUI::Label(Name, 10, HangarGroupsUI::White)]
    ];
    Cells->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(3, 0, 6, 0)[HangarGroupsUI::Label(Location, 8, HangarGroupsUI::Muted)];
    return SNew(SBorder).BorderImage(HangarGroupsUI::Fill()).BorderBackgroundColor(HangarGroupsUI::Panel).Padding(6, 0, 0, 0)[Cells];
}

FReply SRangeHangarGroups::ToggleCell(int32 Row, int32 Group)
{
    if (Pilot.IsValid() && Mounts.IsValidIndex(Row) && TimberWolf::FGroupSetup::ValidGroup(Group))
    {
        CursorRow = Row;
        CursorGroup = Group;
        Draft.Toggle(Mounts[Row], Group);
    }
    return FReply::Handled().SetUserFocus(AsShared());
}

bool SRangeHangarGroups::HasChanges() const
{
    return Pilot.IsValid() && Draft.Members != SavedGroups.Members;
}

FReply SRangeHangarGroups::Save()
{
    const auto Inventory = RangeMechInventory::Load();
    const auto* Owned = Inventory.Find(OwnedId);
    ARangeWalker* Walker = Pilot.Get();
    if (Walker && Owned)
    {
        const bool bCurrent = Inventory.ActiveId == OwnedId;
        const auto& Installed = bCurrent ? Walker->GetArsenal().GetLoadout() : Owned->Fit;
        auto Updated = bCurrent ? Walker->GetArsenal().Groups : RangeMechInventory::LoadGroups(OwnedId, Installed);
        for (const int32 Mount : Mounts)
        {
            if (Fitted.WeaponIndex(Mount) != Installed.WeaponIndex(Mount)) continue;
            for (int32 Group = 1; Group <= TimberWolf::GroupCount; ++Group)
            {
                const bool bAssigned = Draft.Has(Mount, Group);
                if (bAssigned != SavedGroups.Has(Mount, Group) && Updated.Has(Mount, Group) != bAssigned)
                    Updated.Toggle(Mount, Group);
            }
        }
        if (RangeMechInventory::SaveGroups(OwnedId, Installed, Updated))
        {
            if (bCurrent) Walker->RestoreOwnedWeaponGroups(OwnedId);
            Fitted = Installed;
            LoadGroups();
        }
    }
    return FReply::Handled().SetUserFocus(AsShared());
}

FReply SRangeHangarGroups::Revert()
{
    LoadGroups();
    return FReply::Handled().SetUserFocus(AsShared());
}

FReply SRangeHangarGroups::OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
    if (!Mounts.IsEmpty() && Pilot.IsValid())
    {
        if (RangeKeyBindings::MatchesAction(TEXT("GroupAssign"), Event))
            return Event.IsRepeat() ? FReply::Handled() : ToggleCell(CursorRow, CursorGroup);
        const bool bUp = RangeKeyBindings::MatchesAction(TEXT("GroupUp"), Event);
        if (bUp || RangeKeyBindings::MatchesAction(TEXT("GroupDown"), Event))
        {
            CursorRow = (CursorRow + (bUp ? -1 : 1) + Mounts.Num()) % Mounts.Num();
            Scroller->ScrollDescendantIntoView(RowWidgets[CursorRow], false);
            return FReply::Handled().SetUserFocus(AsShared());
        }
        const bool bLeft = RangeKeyBindings::MatchesAction(TEXT("GroupLeft"), Event);
        if (bLeft || RangeKeyBindings::MatchesAction(TEXT("GroupRight"), Event))
        {
            CursorGroup = (CursorGroup - 1 + (bLeft ? -1 : 1) + TimberWolf::GroupCount) % TimberWolf::GroupCount + 1;
            return FReply::Handled().SetUserFocus(AsShared());
        }
    }
    return SCompoundWidget::OnPreviewKeyDown(Geometry, Event);
}
