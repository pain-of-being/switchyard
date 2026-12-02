#include "RangeHangar.h"
#include "RangeCanyonBattle.h"
#include "RangeKeyBindings.h"
#include "RangeDuelJoin.h"
#include "RangeSettings.h"
#include "RangeHangarGroups.h"
#include "RangeHangarViewport.h"
#include "RangeMechLab.h"
#include "RangeMenuLayout.h"
#include "RangeMaps.h"
#include "RangePilotProfile.h"
#include "RangeWalker.h"
#include "SRangePilotAccount.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateNoResource.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Containers/Ticker.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Kismet/GameplayStatics.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "UObject/Package.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace HangarUI
{
const FLinearColor Glass(FColor(20, 24, 29, 235));
const FLinearColor Steel(FColor(52, 56, 63, 242));
const FLinearColor Edge(FColor(83, 89, 96));
const FLinearColor Cyan(FColor(24, 191, 234));
const FLinearColor Amber(FColor(255, 169, 61));
const FLinearColor Gold(FColor(136, 98, 44));
const FLinearColor Text(FColor(232, 234, 235));
const FLinearColor Muted(FColor(172, 178, 182));
const FLinearColor Brown(FColor(43, 35, 28, 232));

const FSlateBrush* White() { return FCoreStyle::Get().GetBrush("WhiteBrush"); }

TSharedRef<STextBlock> Type(const FString& Value, int Size = 10, const FLinearColor& Tint = Text, bool Bold = false)
{
    return SNew(STextBlock).Text(FText::FromString(Value)).ColorAndOpacity(Tint)
        .Font(FCoreStyle::GetDefaultFontStyle(Bold ? "Bold" : "Regular", Size));
}

TSharedRef<SWidget> Surface(TSharedRef<SWidget> Content, const FLinearColor& Fill, const FMargin& Padding)
{
    return SNew(SBorder).BorderImage(White()).BorderBackgroundColor(Fill).Padding(Padding)[Content];
}

TSharedRef<SWidget> Rule(const FLinearColor& Tint)
{
    return SNew(SBox).HeightOverride(1)[SNew(SImage).Image(White()).ColorAndOpacity(Tint)];
}

// A clipped upper corner and a raised upper rim echo the folded sheet-metal frame of the bay.
class SRailButton final : public SButton
{
public:
    SLATE_BEGIN_ARGS(SRailButton) : _Base(Steel), _Selected(false), _Centered(false) {}
        SLATE_ARGUMENT(FString, Title)
        SLATE_ARGUMENT(FLinearColor, Base)
        SLATE_ATTRIBUTE(bool, Selected)
        SLATE_ARGUMENT(bool, Centered)
        SLATE_EVENT(FOnClicked, OnClicked)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Base = Args._Base;
        Selected = Args._Selected;
        static const FButtonStyle Clear = FButtonStyle().SetNormal(FSlateNoResource()).SetHovered(FSlateNoResource())
            .SetPressed(FSlateNoResource()).SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
        SButton::Construct(SButton::FArguments().ButtonStyle(&Clear)
            .HAlign(Args._Centered ? HAlign_Center : HAlign_Left).VAlign(VAlign_Center).ContentPadding(FMargin(5, 3))
            .Cursor(EMouseCursor::Hand).OnClicked(Args._OnClicked)
            [
                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("BoldCondensed", 9))
                    .ColorAndOpacity_Lambda([this]() { return Selected.Get() ? FSlateColor(FColor(8, 24, 31)) : FSlateColor(Text); })
                    .Text(FText::FromString(Args._Title))
            ]);
    }

    int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Cull, FSlateWindowElementList& Out,
        int32 Layer, const FWidgetStyle& WidgetStyle, bool bEnabled) const override
    {
        const FVector2f Size(G.GetLocalSize());
        const float Bevel = FMath::Min(6.f, Size.Y * .25f);
        const FVector2f P[] = {{0, 0}, {Size.X - Bevel, 0}, {Size.X, Bevel}, {Size.X, Size.Y}, {0, Size.Y}};
        FLinearColor Fill = Selected.Get() ? Cyan : Base;
        if (IsPressed()) Fill = FMath::Lerp(Fill, FLinearColor::Black, .15f);
        else if (IsHovered() || HasKeyboardFocus()) Fill = FMath::Lerp(Fill, FLinearColor::White, .18f);
        TArray<FSlateVertex> Vertices;
        for (const auto& Corner : P)
            Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(G.GetAccumulatedRenderTransform(),
                Corner, FVector2f(.5f, .5f), (Fill * WidgetStyle.GetColorAndOpacityTint()).ToFColorSRGB()));
        const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3, 0, 3, 4};
        FSlateDrawElement::MakeCustomVerts(Out, Layer, White()->GetRenderingResource(), Vertices, Indices, nullptr, 0, 0);
        FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(),
            TArray<FVector2f>{P[0], P[1], P[2]}, ESlateDrawEffect::None,
            Selected.Get() || HasKeyboardFocus() ? FLinearColor::White : Edge, true, 1.f);
        return SButton::OnPaint(Args, G, Cull, Out, Layer + 2, WidgetStyle, bEnabled);
    }

private:
    FLinearColor Base;
    TAttribute<bool> Selected;
};

TSharedRef<SWidget> Instrument(const FString& Name, const FString& Value, bool Right = false)
{
    const EHorizontalAlignment Align = Right ? HAlign_Right : HAlign_Left;
    return Surface(SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().HAlign(Align)[Type(Name, 8, Amber, true)]
        + SVerticalBox::Slot().AutoHeight().HAlign(Align).Padding(0, 2, 0, 0)[Type(Value, 13, Text, true)],
        Brown, FMargin(8, 5));
}

FString BayLoadoutLabel(const Armory::FLoadout& Fit)
{
    const auto* Chassis = RangeMechInventory::FindChassis(Fit);
    if (Chassis)
        for (const auto Region : MechChassis::AllRegions)
            if (Armory::SectionDiffers(Fit, Chassis->StockFit, Region)) return TEXT("CUSTOM FIT");
    return UTF8_TO_TCHAR(Fit.Chassis().StockLabel);
}

const FLinearColor Teal(FColor(16, 111, 104));
const FLinearColor Danger(FColor(232, 86, 72));
const FLinearColor Ink(FColor(8, 24, 31));

FLinearColor KindTint(int32 Kind)
{
    return Kind == 0 ? FLinearColor(FColor(151, 98, 36)) : Kind == 1 ? FLinearColor(FColor(105, 65, 148)) : FLinearColor(FColor(77, 119, 48));
}

const TCHAR* KindName(int32 Kind)
{
    return Kind == 0 ? TEXT("ENERGY") : Kind == 1 ? TEXT("BALLISTIC") : TEXT("MISSILE");
}

// What a fit carries, grouped the way pilots tell two copies of one chassis apart.
struct FArmament
{
    int32 Count[3] = {0, 0, 0}; // Energy, ballistic, missile.
    TArray<TPair<FString, int32>> Weapons;
    TArray<TPair<FString, int32>> ByKind[3];
    bool bAms = false;
    double Tons = 0.;
    double MaxTons = 0.;
    bool bOverweight = false;
};

FArmament Summarize(const Armory::FLoadout& Fit)
{
    FArmament Result;
    const auto Add = [](TArray<TPair<FString, int32>>& Rows, const FString& Name)
    {
        if (TPair<FString, int32>* Row = Rows.FindByPredicate([&Name](const TPair<FString, int32>& Entry) { return Entry.Key == Name; })) ++Row->Value;
        else Rows.Emplace(Name, 1);
    };
    for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        const auto* Weapon = Fit.WeaponAt(Mount);
        if (!Weapon) continue;
        const int32 Kind = Weapon->Mount == Armory::EMount::Energy ? 0 : Weapon->Mount == Armory::EMount::Ballistic ? 1 : 2;
        const FString Name = UTF8_TO_TCHAR(Weapon->Name);
        ++Result.Count[Kind];
        Add(Result.Weapons, Name);
        Add(Result.ByKind[Kind], Name);
    }
    Result.bAms = Fit.HasAMS();
    Result.Tons = Fit.TotalTons();
    Result.MaxTons = Fit.Chassis().MaxTons;
    Result.bOverweight = Result.Tons > Result.MaxTons + 1.e-6;
    return Result;
}

FString JoinWeapons(const TArray<TPair<FString, int32>>& Rows, const TCHAR* Separator)
{
    TArray<FString> Parts;
    for (const auto& Row : Rows) Parts.Add(Row.Value > 1 ? FString::Printf(TEXT("%d× %s"), Row.Value, *Row.Key) : Row.Key);
    return FString::Join(Parts, Separator);
}

FString WeaponList(const FArmament& Armament)
{
    FString List = JoinWeapons(Armament.Weapons, TEXT("  ·  "));
    if (Armament.bAms) List += List.IsEmpty() ? TEXT("AMS") : TEXT("  ·  AMS");
    return List.IsEmpty() ? FString(TEXT("No weapons fitted")) : List;
}

FString Tonnage(const FArmament& Armament)
{
    return FString::Printf(TEXT("%.1f / %.0f t"), Armament.Tons, Armament.MaxTons);
}

TSharedRef<SWidget> Chip(const FString& Label, const FLinearColor& Fill, const FLinearColor& Tint = Text)
{
    return Surface(Type(Label, 10, Tint, true), Fill, FMargin(5, 1));
}

// A roster row. The painted bar and outline mark the selected bay and the keyboard focus.
class SBayRowButton final : public SButton
{
public:
    SLATE_BEGIN_ARGS(SBayRowButton) : _Selected(false) {}
        SLATE_ARGUMENT(bool, Selected)
        SLATE_EVENT(FOnClicked, OnClicked)
        SLATE_DEFAULT_SLOT(FArguments, Content)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        bSelected = Args._Selected;
        static const FSlateColorBrush Idle(FLinearColor(FColor(22, 27, 33, 238))), IdleHover(FLinearColor(FColor(38, 47, 57, 246))),
            IdlePress(FLinearColor(FColor(52, 62, 74, 250))), Chosen(FLinearColor(FColor(15, 54, 68, 244))),
            ChosenHover(FLinearColor(FColor(22, 72, 90, 248))), ChosenPress(FLinearColor(FColor(30, 88, 108, 250)));
        static const FButtonStyle IdleStyle = FButtonStyle().SetNormal(Idle).SetHovered(IdleHover).SetPressed(IdlePress)
            .SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
        static const FButtonStyle ChosenStyle = FButtonStyle().SetNormal(Chosen).SetHovered(ChosenHover).SetPressed(ChosenPress)
            .SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
        SButton::Construct(SButton::FArguments().ButtonStyle(bSelected ? &ChosenStyle : &IdleStyle).ContentPadding(FMargin(0))
            .HAlign(HAlign_Fill).VAlign(VAlign_Fill).Cursor(EMouseCursor::Hand).OnClicked(Args._OnClicked)[Args._Content.Widget]);
    }

    int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Cull, FSlateWindowElementList& Out,
        int32 Layer, const FWidgetStyle& WidgetStyle, bool bEnabled) const override
    {
        const int32 Top = SButton::OnPaint(Args, G, Cull, Out, Layer, WidgetStyle, bEnabled);
        const FVector2f Size(G.GetLocalSize());
        const bool bFocused = HasKeyboardFocus();
        if (bSelected)
            FSlateDrawElement::MakeBox(Out, Top + 1, G.ToPaintGeometry(FVector2f(4.f, Size.Y), FSlateLayoutTransform(FVector2f(0.f, 0.f))),
                White(), ESlateDrawEffect::None, Cyan * WidgetStyle.GetColorAndOpacityTint());
        FSlateDrawElement::MakeLines(Out, Top + 2, G.ToPaintGeometry(),
            TArray<FVector2f>{{0.f, 0.f}, {Size.X, 0.f}, {Size.X, Size.Y}, {0.f, Size.Y}, {0.f, 0.f}}, ESlateDrawEffect::None,
            bFocused ? FLinearColor::White : (bSelected ? Cyan : Edge), true, bFocused ? 2.f : 1.f);
        return Top + 2;
    }

private:
    bool bSelected = false;
};
}

void SRangeHangar::Construct(const FArguments& Args)
{
    namespace UI = HangarUI;
    Pilot = Args._Pilot;
    Fit = Args._Loadout;
    Inventory = RangeMechInventory::Load();
    SelectedMechId = Inventory.ActiveId;
    // A range can supply a different starting fit for a fresh pilot.
    for (auto& Mech : Inventory.Owned)
        if (Mech.Id == SelectedMechId)
        {
            if (Mech.Fit.IsDeployable()) Mech.Fit = Fit;
            else Fit = Mech.Fit; // A legacy overweight design stays editable while the pilot flies its stock chassis.
        }
    MenuScalePercent = RangeMenuLayout::LoadScalePercent();
    FitName = UI::BayLoadoutLabel(Fit);
    LoadoutPage = Args._LoadoutPage;
    GroupsPage = Args._GroupsPage;
    Scene = Args._Scene;
    if (const auto* Chassis = RangeMechInventory::FindChassis(Inventory.Active().ChassisId))
        LoadoutPage->OpenOwnedFit(Fit, Fit, Chassis->StockFit);
    SetTag(TEXT("Hangar.Orbit"));
    SetVisibility(EVisibility::Visible);
    Deploy = Args._OnDeploy;
    Cancel = Args._OnCancel;
    MapOptions = RangeMaps::Installed();
    // Keep an instrumented deployment on its own course when the test opens the real hangar.
    if (Args._InitialMap == RangeMaps::ControlCourse()) MapOptions.AddUnique(Args._InitialMap);
    SelectedMap = MapOptions.Contains(Args._InitialMap) ? Args._InitialMap : RangeMaps::DefaultPackage();
    if (!MapOptions.Contains(SelectedMap)) SelectedMap = MapOptions.IsEmpty() ? NAME_None : MapOptions[0];
    const auto Main = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[MakeHeader()]
        + SVerticalBox::Slot().FillHeight(1)
        [
            SNew(SOverlay)
            + SOverlay::Slot().Padding(TAttribute<FMargin>::CreateLambda([this]() { return FMargin(Page == EHangarPage::Home ? 0.f : 122.f, 0, 0, 0); }))
            [SAssignNew(PageHost, SBox)]
            + SOverlay::Slot().HAlign(HAlign_Left).Padding(5, 7, 0, 6)
            [SNew(SBox).WidthOverride(104)[MakeRail()]]
        ]
        + SVerticalBox::Slot().AutoHeight()[MakeFooter()];

    const auto Layers = SNew(SOverlay).Clipping(EWidgetClipping::ClipToBounds)
        + SOverlay::Slot()
        [Scene.ToSharedRef()]
        + SOverlay::Slot()
        [
            SNew(SImage).Image(UI::White()).ColorAndOpacity(FLinearColor(.002f, .008f, .015f, .48f))
                .Visibility_Lambda([this]() { return Page == EHangarPage::Loadout ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
        ]
        + SOverlay::Slot()
        [
            SNew(SDPIScaler).IsEnabled_Lambda([this]() {
                return !Settings && !PilotAccount && RangePilotProfile::Phase() != RangePilotProfile::EPhase::Working;
            }).DPIScale_Lambda([this]() { return RangeMenuLayout::Scale(GetCachedGeometry().GetLocalSize(), MenuScalePercent); })[Main]
        ]
        + SOverlay::Slot()[SAssignNew(SettingsLayer, SBox).Visibility(EVisibility::Collapsed)]
        + SOverlay::Slot()[SAssignNew(PilotAccountLayer, SBox).Visibility(EVisibility::Collapsed)];
    // Mech cards and the warehouse handle their drops before Slate reaches this ancestor.
    ChildSlot[LoadoutPage->WithOutsideDropTarget(Layers, TAttribute<bool>::CreateLambda([this]
    {
        return Page == EHangarPage::Loadout && !Settings && !PilotAccount &&
            RangePilotProfile::Phase() != RangePilotProfile::EPhase::Working;
    }))];
    SetPage(Args._StartInLab ? EHangarPage::Loadout : EHangarPage::Home);
}

FVector2D SRangeHangar::DesignSize() const
{
    const FVector2D View = GetCachedGeometry().GetLocalSize();
    if (View.X <= 0. || View.Y <= 0.) return {1600., 900.};
    return View / RangeMenuLayout::Scale(View, MenuScalePercent);
}

TSharedRef<SWidget> SRangeHangar::MakeNavigation(const TCHAR* Name, EHangarPage Destination, bool bTab)
{
    const auto Button = SNew(HangarUI::SRailButton).Title(Name).Centered(bTab)
        .Selected_Lambda([this, Destination, bTab]() {
            return bTab && Destination == EHangarPage::Bays ? Page != EHangarPage::Home : Page == Destination;
        })
        .OnClicked_Lambda([this, Destination]() { SetPage(Destination); return FReply::Handled(); });
    if (bTab && Destination == EHangarPage::Bays) Button->SetTag(TEXT("Hangar.Bays"));
    return Button;
}

TSharedRef<SWidget> SRangeHangar::MakeHeader()
{
    namespace UI = HangarUI;
    const auto Tabs = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(.36f).HAlign(HAlign_Left).VAlign(VAlign_Center).Padding(8, 0)
        [UI::Type(TEXT("SWITCHYARD"), 11, UI::Amber, true)]
        + SHorizontalBox::Slot().AutoWidth().Padding(1, 0)
        [SNew(SBox).WidthOverride(92)[MakeNavigation(TEXT("HOME"), EHangarPage::Home, true)]]
        + SHorizontalBox::Slot().AutoWidth().Padding(1, 0)
        [SNew(SBox).WidthOverride(92)[MakeNavigation(TEXT("MECHLAB"), EHangarPage::Bays, true)]]
        + SHorizontalBox::Slot().FillWidth(.33f)[SNew(SSpacer)]
        + SHorizontalBox::Slot().AutoWidth().Padding(1, 0, 8, 0)
        [
            SNew(SBox).WidthOverride(149)
            [SNew(UI::SRailButton).Title(TEXT("TESTING GROUNDS")).Centered(true).Base(FColor(16, 111, 104))
                .IsEnabled_Lambda([this] { return !SelectedMap.IsNone() && !(Page == EHangarPage::Bays && bShowCatalog); })
                .ToolTipText_Lambda([this]() { return FText::FromString(Page == EHangarPage::Bays && bShowCatalog ? TEXT("Select an owned bay to deploy.") : SelectedMap.IsNone() ? TEXT("No installed maps") :
                    FString::Printf(TEXT("Enter %s with the installed loadout."), *RangeMaps::DisplayName(SelectedMap))); })
                .OnClicked_Lambda([this]() { const FSimpleDelegate Handler = Deploy; Handler.ExecuteIfBound(); return FReply::Handled(); })]
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
        [
            SNew(SBox).WidthOverride(149)
            [SNew(UI::SRailButton).Title(TEXT("JOIN PLAYTEST")).Centered(true).Base(FColor(36, 82, 128))
                .ToolTipText(FText::FromString(TEXT("Join the two-pilot Canyon duel on the cloud playtest server. Needs a signed-in pilot; press again to cancel.")))
                .OnClicked_Lambda([this]()
                {
                    if (RangeDuelJoin::IsBusy()) RangeDuelJoin::Cancel();
                    else RangeDuelJoin::Start(UGameplayStatics::GetPlayerController(Pilot.Get(), 0));
                    return FReply::Handled();
                })]
        ]
        + SHorizontalBox::Slot().FillWidth(.31f)[SNew(SSpacer)];
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(23)[UI::Surface(Tabs, UI::Glass, FMargin(0))]]
        + SVerticalBox::Slot().AutoHeight()[UI::Rule(UI::Edge)]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0, 3, 8, 0)
        [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 8)).ColorAndOpacity(UI::Amber)
            .Visibility_Lambda([]() { return RangeDuelJoin::Status().IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
            .Text_Lambda([]() { return FText::FromString(RangeDuelJoin::Status()); })];
}

TSharedRef<SWidget> SRangeHangar::MakeRail()
{
    namespace UI = HangarUI;
    const auto Rail = SNew(SVerticalBox);
    Rail->AddSlot().AutoHeight()
    [
        UI::Surface(SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 8)).ColorAndOpacity(UI::Muted)
            .Text_Lambda([this]() { return FText::FromString(Page == EHangarPage::Home ? TEXT("HANGAR") : TEXT("ENGINEER")); }),
            UI::Glass, FMargin(7, 3))
    ];
    Rail->AddSlot().AutoHeight().Padding(0, 2)[MakeNavigation(TEXT("SELECT MECH"), EHangarPage::Bays)];
    Rail->AddSlot().AutoHeight()[MakeNavigation(TEXT("LOADOUT"), EHangarPage::Loadout)];
    Rail->AddSlot().AutoHeight().Padding(0, 2)[MakeNavigation(TEXT("WEAPON GROUPS"), EHangarPage::Groups)];
    Rail->AddSlot().AutoHeight()[SNew(UI::SRailButton).Title(TEXT("SETTINGS")).OnClicked(this, &SRangeHangar::OpenSettings)];
    const auto AccountButton = SNew(UI::SRailButton).Title(TEXT("PILOT ACCOUNT")).OnClicked(this, &SRangeHangar::OpenPilotAccount);
    AccountButton->SetTag(TEXT("Hangar.PilotAccount"));
    Rail->AddSlot().AutoHeight().Padding(0, 2)[AccountButton];
    Rail->AddSlot().FillHeight(1)[SNew(SSpacer)];
    const auto Identity = SNew(SVerticalBox).Visibility_Lambda([this]
    {
        return Page == EHangarPage::Loadout || Page == EHangarPage::Groups ? EVisibility::Visible : EVisibility::Collapsed;
    });
    Identity->AddSlot().AutoHeight()[UI::Surface(UI::Type(TEXT("CURRENT MECH"), 8, UI::Muted, true), UI::Steel, FMargin(6, 3))];
    Identity->AddSlot().AutoHeight()[UI::Surface(SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
        .ColorAndOpacity(UI::Text).AutoWrapText(true).Text_Lambda([this]() {
            return FText::FromString(RangeMechInventory::FindChassis(Inventory.Find(SelectedMechId)->ChassisId)->Name);
        }), UI::Glass, FMargin(6, 4))];
    Identity->AddSlot().AutoHeight()[UI::Surface(SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
        .ColorAndOpacity(UI::Amber).Text_Lambda([this]() {
            return FText::FromString(FString::Printf(TEXT("BAY %02d\n%s"), SelectedMechId, *FitName));
        }), UI::Glass, FMargin(6, 2, 6, 4))];
    Rail->AddSlot().AutoHeight()[Identity];
    return Rail;
}

FReply SRangeHangar::OpenSettings()
{
    Settings = SNew(SRangeSettings).Pilot(Pilot).OnClose(this, &SRangeHangar::CloseSettings);
    SettingsLayer->SetContent(Settings.ToSharedRef());
    SettingsLayer->SetVisibility(EVisibility::Visible);
    return FReply::Handled().SetUserFocus(Settings.ToSharedRef(), EFocusCause::Navigation);
}

void SRangeHangar::CloseSettings()
{
    SettingsLayer->SetContent(SNullWidget::NullWidget);
    SettingsLayer->SetVisibility(EVisibility::Collapsed);
    Settings.Reset();
    MenuScalePercent = RangeMenuLayout::LoadScalePercent();
    FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::Navigation);
}

bool SRangeHangar::HasPendingPilotDraft() const
{
    if (LoadoutPage && LoadoutPage->HasPendingChanges()) return true;
    for (const auto& Previous : EditedFits)
        if (Previous.Key != SelectedMechId) return true;
    return false;
}

FReply SRangeHangar::OpenPilotAccount()
{
    TWeakObjectPtr<UGameInstance> Game = Pilot.IsValid() ? Pilot->GetGameInstance() : nullptr;
    // The hangar pauses the world. Refresh on the next engine tick, even if the panel has since closed.
    const auto ReloadPilot = FSimpleDelegate::CreateLambda([Game]
    {
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Game](float)
        {
            UWorld* World = Game.IsValid() ? Game->GetWorld() : nullptr;
            if (World)
            {
                const FName Map(*UWorld::RemovePIEPrefix(World->GetPackage()->GetName()));
                UGameplayStatics::OpenLevel(World, Map, true, TEXT("Hangar"));
            }
            return false;
        }));
    });
    PilotAccount = SNew(SRangePilotAccount).HasLabDraft(this, &SRangeHangar::HasPendingPilotDraft)
        .OnProfileChanged(ReloadPilot).OnClose(this, &SRangeHangar::ClosePilotAccount);
    PilotAccountLayer->SetContent(PilotAccount.ToSharedRef());
    PilotAccountLayer->SetVisibility(EVisibility::Visible);
    return FReply::Handled().SetUserFocus(PilotAccount.ToSharedRef(), EFocusCause::Navigation);
}

void SRangeHangar::ClosePilotAccount()
{
    PilotAccountLayer->SetContent(SNullWidget::NullWidget);
    PilotAccountLayer->SetVisibility(EVisibility::Collapsed);
    PilotAccount.Reset();
    FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::Navigation);
}

TSharedRef<SWidget> SRangeHangar::MakeFooter()
{
    namespace UI = HangarUI;
    return SNew(SBox).HeightOverride(18)
    [
        UI::Surface(SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 8)).ColorAndOpacity(UI::Muted)
                .Text_Lambda([] {
                    if (RangePilotProfile::Phase() == RangePilotProfile::EPhase::SignedIn)
                        return FText::FromString(FString::Printf(TEXT("PILOT  /  %s"), *RangePilotProfile::Callsign()));
                    return FText::FromString(RangePilotProfile::Phase() == RangePilotProfile::EPhase::Working ?
                        TEXT("PILOT  /  CONNECTING") : TEXT("PILOT  /  LOCAL"));
                })]
            + SHorizontalBox::Slot().FillWidth(1).HAlign(HAlign_Center).VAlign(VAlign_Center)
            [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9)).ColorAndOpacity(UI::Text)
                .Text_Lambda([this]() { return FText::FromString(RangeMaps::DisplayName(SelectedMap).ToUpper()); })]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8)).ColorAndOpacity(UI::Muted)
                .Text_Lambda([] { return FText::FromString(RangeKeyBindings::ActionLabel(TEXT("PauseRange")) + TEXT("   CLOSE HANGAR")); })], UI::Glass, FMargin(8, 0))
    ];
}

void SRangeHangar::SetPage(EHangarPage Next)
{
    if (!PageHost || (Next == EHangarPage::Loadout && !LoadoutPage) || (Next == EHangarPage::Groups && !GroupsPage)) return;
    const bool bHadFocus = HasKeyboardFocus() || HasFocusedDescendants();
    if (Page == EHangarPage::Loadout && Page != Next && LoadoutPage) LoadoutPage->CancelWeaponPlacement();
    Page = Next;
    Scene->SetPresentation(Page == EHangarPage::Home);
    if (Page != EHangarPage::Bays) Scene->SetLoadout(Page == EHangarPage::Loadout ? LoadoutPage->GetDraft() : Fit);
    BaySearch.Reset();
    BayListing.Reset();
    BayFilters.Reset();
    BayDetail.Reset();
    BayScroll.Reset();
    SelectedChassisTile.Reset();
    RenameBox.Reset();
    bRenaming = false;
    switch (Page)
    {
    case EHangarPage::Home: PageHost->SetContent(MakeHome()); break;
    case EHangarPage::Bays: PageHost->SetContent(MakeBays()); break;
    case EHangarPage::Loadout:
        PageHost->SetContent(LoadoutPage.ToSharedRef());
        break;
    case EHangarPage::Groups:
        GroupsPage->SetMech(SelectedMechId, Fit);
        PageHost->SetContent(GroupsPage.ToSharedRef());
        break;
    }
    if (bHadFocus)
    {
        TSharedPtr<SWidget> Destination = SharedThis(this);
        if (Page == EHangarPage::Loadout) Destination = LoadoutPage;
        if (Page == EHangarPage::Groups) Destination = GroupsPage;
        FSlateApplication::Get().SetKeyboardFocus(Destination, EFocusCause::SetDirectly);
    }
}

FReply SRangeHangar::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
    const FReply Shortcut = SRangeShortcutMenu::OnMouseButtonDown(Geometry, Event);
    if (Shortcut.IsEventHandled()) return Shortcut;
    if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
        return FReply::Handled().CaptureMouse(AsShared());
    return SCompoundWidget::OnMouseButtonDown(Geometry, Event);
}

FReply SRangeHangar::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (HasMouseCapture() && Event.IsMouseButtonDown(EKeys::LeftMouseButton))
    {
        const float Width = Geometry.GetAbsoluteSize().X;
        if (Width > 0.f) Scene->Orbit(-180.f * Event.GetCursorDelta().X / Width);
        return FReply::Handled();
    }
    return SCompoundWidget::OnMouseMove(Geometry, Event);
}

FReply SRangeHangar::OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (HasMouseCapture() && Event.GetEffectingButton() == EKeys::LeftMouseButton)
        return FReply::Handled().ReleaseMouseCapture();
    return SCompoundWidget::OnMouseButtonUp(Geometry, Event);
}

FReply SRangeHangar::OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
    const bool bBack = RangeKeyBindings::MatchesAction(TEXT("PauseRange"), Event);
    const bool bLab = RangeKeyBindings::MatchesAction(TEXT("MechLab"), Event);
    const bool bTyping = (IsTyping() || (BaySearch && (BaySearch->HasKeyboardFocus() || BaySearch->HasFocusedDescendants()))) &&
        Event.GetKey() != EKeys::Escape && !Event.GetKey().IsMouseButton();
    if (PilotAccount)
    {
        if ((!bBack || bTyping) && Event.GetKey() != EKeys::Escape) return FReply::Unhandled();
        if (!Event.IsRepeat()) ClosePilotAccount();
        return FReply::Handled();
    }
    if (Settings) return Settings->PreviewKey(Event);
    if (RangePilotProfile::Phase() == RangePilotProfile::EPhase::Working && bLab && !bTyping)
        return FReply::Handled();
    if (bRenaming && Event.GetKey() == EKeys::Escape)
    {
        if (!Event.IsRepeat()) EndRename(false, false);
        return FReply::Handled();
    }
    // Ctrl+F finds a bay by typing. It produces no character, so nothing lands in the box.
    if (Page == EHangarPage::Bays && BaySearch && Event.GetKey() == EKeys::F && Event.IsControlDown())
    {
        if (!Event.IsRepeat()) FSlateApplication::Get().SetKeyboardFocus(BaySearch, EFocusCause::SetDirectly);
        return FReply::Handled();
    }
    if (Page == EHangarPage::Loadout && Event.GetKey() == EKeys::Escape && !Event.IsRepeat() &&
        LoadoutPage && LoadoutPage->CancelWeaponPlacement()) return FReply::Handled();
    if (!bTyping && (bBack || bLab))
    {
        if (!Event.IsRepeat())
        {
            if (bLab && !bBack && Page != EHangarPage::Loadout)
                SetPage(EHangarPage::Loadout);
            else
            {
                const FSimpleDelegate Handler = Cancel;
                Handler.ExecuteIfBound();
            }
        }
        return FReply::Handled();
    }
    return SCompoundWidget::OnPreviewKeyDown(Geometry, Event);
}

TSharedRef<SWidget> SRangeHangar::MakeFitSummary()
{
    namespace UI = HangarUI;
    const auto* Mech = Inventory.Find(SelectedMechId);
    const auto* Chassis = Mech ? RangeMechInventory::FindChassis(Mech->ChassisId) : nullptr;
    if (!Chassis) return SNullWidget::NullWidget;
    const FString Title = Mech->CallName.IsEmpty() ? Chassis->Name : Mech->CallName;
    const FString Summary = FString::Printf(TEXT("%s  /  %d t   ·   %s"), *Chassis->ClassName, Chassis->Tons, *FitName);
    return UI::Surface(SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[UI::Type(FString::Printf(TEXT("BAY %02d"), SelectedMechId), 9, UI::Cyan, true)]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 3)[SNew(STextBlock).Text(FText::FromString(Title))
            .Font(FCoreStyle::GetDefaultFontStyle("BoldCondensed", 24)).AutoWrapText(true).ColorAndOpacity(UI::Text)]
        + SVerticalBox::Slot().AutoHeight()[UI::Type(Summary, 11, UI::Muted)]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)[SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 3, 0)[SNew(SBox).HeightOverride(28)
                [SNew(UI::SRailButton).Title(TEXT("BROWSE MECHS")).Centered(true).Base(UI::Teal)
                    .OnClicked_Lambda([this] { bShowCatalog = false; SetPage(EHangarPage::Bays); return FReply::Handled(); })]]
            + SHorizontalBox::Slot().FillWidth(1)[SNew(SBox).HeightOverride(28)[MakeNavigation(TEXT("EDIT LOADOUT"), EHangarPage::Loadout)]]],
        UI::Glass, FMargin(14, 12));
}

TSharedRef<SWidget> SRangeHangar::MakeMapSelector()
{
    namespace UI = HangarUI;
    if (MapOptions.Num() <= 1) return UI::Instrument(TEXT("LOCATION"), RangeMaps::DisplayName(SelectedMap));
    return UI::Surface(SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[UI::Type(TEXT("LOCATION"), 8, UI::Amber, true)]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 0)
        [
            SNew(SComboBox<FName>).Tag(TEXT("Hangar.MapSelector")).OptionsSource(&MapOptions)
                .InitiallySelectedItem(SelectedMap).ContentPadding(FMargin(5, 2)).MaxListHeight(240)
                .ToolTipText(FText::FromString(TEXT("Choose a testing ground")))
                .OnGenerateWidget_Lambda([](FName Package) -> TSharedRef<SWidget>
                {
                    return SNew(SBox).Tag(Package).MinDesiredWidth(180).Padding(FMargin(4, 3))
                        .ToolTipText(FText::FromName(Package))[HangarUI::Type(RangeMaps::DisplayName(Package), 11)];
                })
                .OnSelectionChanged_Lambda([this](FName Package, ESelectInfo::Type)
                {
                    if (!Package.IsNone()) SelectedMap = Package;
                })
                [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11)).ColorAndOpacity(UI::Text)
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    .Text_Lambda([this]() { return FText::FromString(RangeMaps::DisplayName(SelectedMap)); })]
        ], UI::Brown, FMargin(8, 4));
}

TSharedRef<SWidget> SRangeHangar::MakeHome()
{
    namespace UI = HangarUI;
    // Menu map travel recreates this widget. Keep the comparison fixture for this play session.
    static int32 LastPairSeed = 0;
    static bool bRepeatPairSeed = false;
    const auto BattleButton = [this](const TCHAR* Title, const TCHAR* Mode, const TCHAR* Tip, bool bWatch, FName ButtonTag = NAME_None)
    {
        return SNew(UI::SRailButton).Tag(ButtonTag).Title(Title).Centered(true)
            .ToolTipText(FText::FromString(Tip))
            .OnClicked_Lambda([this, Mode, bWatch]()
            {
                if (Pilot.IsValid() && Pilot->GetNetMode()==NM_Standalone)
                {
                    if (!bWatch && !Pilot->PrepareSelectedBattleFit())
                        return FReply::Handled();
                    FString Options = FString::Printf(TEXT("Deploy?CanyonBattle=%s?CanyonMatchAI%s"),Mode,bWatch ? TEXT("?CanyonBattleFreeFly") : TEXT(""));
                    if (FCString::Strcmp(Mode, TEXT("2v2")) == 0)
                    {
                        if (!bRepeatPairSeed || LastPairSeed == 0) LastPairSeed = FMath::RandHelper(MAX_int32-1)+1;
                        Options += FString::Printf(TEXT("?CanyonBattleSeed=%d"), LastPairSeed);
                    }
                    UGameplayStatics::OpenLevel(Pilot.Get(), TEXT("/Game/LocalPlaytests/CanyonNetwork2017"), true, Options);
                }
                return FReply::Handled();
            });
    };
    const auto BattleRow = [&BattleButton](const TCHAR* Mode, const TCHAR* PlayTitle, const TCHAR* WatchTitle,
        const TCHAR* PlayTip, const TCHAR* WatchTip, FName PlayTag, FName WatchTag)
    {
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1)[BattleButton(PlayTitle, Mode, PlayTip, false, PlayTag)]
            + SHorizontalBox::Slot().FillWidth(1).Padding(3,0,0,0)[BattleButton(WatchTitle, Mode, WatchTip, true, WatchTag)];
    };
    return SNew(SOverlay)
        + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 12, 14, 0)
        [SNew(SBox).WidthOverride(220)[SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[MakeMapSelector()]
            + SVerticalBox::Slot().AutoHeight().Padding(0,6,0,2)[UI::Type(TEXT("CANYON SKIRMISH"), 10, UI::Amber, true)]
            + SVerticalBox::Slot().AutoHeight()[BattleRow(TEXT("2v2"), TEXT("PLAY 2v2"), TEXT("WATCH 2v2"),
                TEXT("Deploy your selected mech with a Dragon Slayer wingmate."), TEXT("Spectate four Dragon Slayers on Canyon."),
                TEXT("Hangar.PlayTwo"), TEXT("Hangar.WatchVictors"))]
            + SVerticalBox::Slot().AutoHeight().Padding(0,2,0,0)[BattleRow(TEXT("8v8"), TEXT("PLAY 8v8"), TEXT("WATCH 8v8"),
                TEXT("Deploy your selected mech with seven AI teammates."), TEXT("Spectate two eight-mech teams on Canyon."),
                TEXT("Hangar.PlayEight"), TEXT("Hangar.WatchEight"))]
            + SVerticalBox::Slot().AutoHeight().Padding(0,2,0,0)
              [SNew(SCheckBox).IsEnabled(LastPairSeed != 0)
                .IsChecked_Lambda([]{ return bRepeatPairSeed ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                .OnCheckStateChanged_Lambda([](ECheckBoxState State){ bRepeatPairSeed = State == ECheckBoxState::Checked; })
                [UI::Type(TEXT("Repeat last 2v2 seed"), 10, UI::Text)]]
            + SVerticalBox::Slot().AutoHeight().Padding(0,2,0,0)
              [SNew(UI::SRailButton).Title(TEXT("MATCH RECORDINGS")).Centered(true)
                .ToolTipText(FText::FromString(TEXT("Open the saved matches folder. Open Review.html and choose a match log.")))
                .OnClicked_Lambda([]
                {
                    const FString Folder = ARangeCanyonBattle::RecordingsDirectory();
                    IFileManager::Get().MakeDirectory(*Folder, true);
                    const FString Packaged = FPaths::ProjectDir() / TEXT("../Replay/CanyonWingmateReview.html");
                    const FString Local = FPaths::ProjectDir() / TEXT("tools/mech-ai/canyon_wingmate_review.html");
                    const FString& Review = FPaths::FileExists(Packaged) ? Packaged : Local;
                    if (FPaths::FileExists(Review))
                        IFileManager::Get().Copy(*(Folder / TEXT("Review.html")), *Review, true);
                    FPlatformProcess::ExploreFolder(*Folder);
                    return FReply::Handled();
                })]
        ]]
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(122, 0, 0, 12)
        [SNew(SBox).WidthOverride(265)[MakeFitSummary()]];
}

bool SRangeHangar::BayHasDraft(int32 OwnedId) const
{
    if (OwnedId == SelectedMechId) return LoadoutPage && LoadoutPage->HasPendingChanges();
    return EditedFits.Contains(OwnedId);
}

void SRangeHangar::SelectOwned(int32 OwnedId)
{
    const auto* Mech = Inventory.Find(OwnedId);
    if (!Mech || SelectedMechId == OwnedId) return;
    bRenaming = false;
    RenameBox.Reset();
    if (LoadoutPage->HasPendingChanges()) EditedFits.Add(SelectedMechId, LoadoutPage->GetDraft());
    else EditedFits.Remove(SelectedMechId);
    SelectedMechId = OwnedId;
    Fit = Mech->Fit;
    FitName = HangarUI::BayLoadoutLabel(Fit);
    const auto* Draft = EditedFits.Find(OwnedId);
    const auto* Chassis = RangeMechInventory::FindChassis(Mech->ChassisId);
    LoadoutPage->OpenOwnedFit(Fit, Draft ? *Draft : Fit, Chassis->StockFit);
}

void SRangeHangar::ChooseMech(int32 OwnedId, EHangarPage Destination)
{
    if (!Inventory.Find(OwnedId)) return;
    SelectOwned(OwnedId);
    SetPage(Destination);
}

void SRangeHangar::AddChassisCopy(FName ChassisId)
{
    const int32 NewId = RangeMechInventory::AddStockCopy(ChassisId);
    // Preserve the current map's starter fit when the pilot hasn't saved it yet.
    const Armory::FLoadout Equipped = Inventory.Active().Fit;
    Inventory = RangeMechInventory::Load();
    for (auto& Mech : Inventory.Owned)
        if (Mech.Id == Inventory.ActiveId) Mech.Fit = Equipped;
    if (!NewId)
    {
        BayNotice = TEXT("The new bay could not be saved to this pilot's profile.");
        RefreshBayListing();
        return;
    }
    BayNotice.Reset();
    bShowCatalog = false;
    BayClass.Reset();
    SearchText.Reset();
    ChooseMech(NewId, EHangarPage::Bays);
    ScrollSelectedBayIntoView();
}

EActiveTimerReturnType SRangeHangar::ScrollBayTimer(double, float)
{
    if (BayScroll)
        if (const TSharedPtr<SWidget> Row = SelectedChassisTile.Pin()) BayScroll->ScrollDescendantIntoView(Row, false);
    return EActiveTimerReturnType::Stop;
}

// The list is laid out on the next frame, so the scroll has to wait for it.
void SRangeHangar::ScrollSelectedBayIntoView()
{
    RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SRangeHangar::ScrollBayTimer));
}

TArray<SRangeHangar::FBayEntry> SRangeHangar::CollectBays(bool bClassFilter) const
{
    TArray<FBayEntry> Result;
    TArray<FString> Terms;
    SearchText.ParseIntoArray(Terms, TEXT(" "), true);
    const auto Consider = [&](const RangeMechInventory::FChassis& Chassis, int32 OwnedId, const Armory::FLoadout& Installed, const FString& CallName)
    {
        if (bClassFilter && !BayClass.IsEmpty() && !Chassis.ClassName.Equals(BayClass, ESearchCase::IgnoreCase)) return;
        if (!Terms.IsEmpty())
        {
            // Every typed word has to match something: the chassis, bay, class, weight, fit, weapons or the bay's state.
            const auto Armament = HangarUI::Summarize(Installed);
            FString Keywords = FString::Printf(TEXT("%s %s %s %d t %s BAY %02d %s"), *Chassis.Name, *Chassis.Id.ToString(), *Chassis.ClassName,
                Chassis.Tons, *HangarUI::BayLoadoutLabel(Installed), OwnedId, *HangarUI::WeaponList(Armament));
            for (int32 Kind = 0; Kind < 3; ++Kind)
                if (Armament.Count[Kind] > 0) Keywords += TEXT(" ") + FString(HangarUI::KindName(Kind));
            if (!CallName.IsEmpty()) Keywords += TEXT(" ") + CallName;
            if (OwnedId == 0) Keywords += TEXT(" STOCK CATALOG");
            if (OwnedId == SelectedMechId && OwnedId != 0) Keywords += TEXT(" SELECTED");
            if (OwnedId == Inventory.ActiveId && OwnedId != 0) Keywords += TEXT(" EQUIPPED ACTIVE");
            if (OwnedId != 0 && BayHasDraft(OwnedId)) Keywords += TEXT(" UNSAVED DRAFT EDITED");
            if (Armament.bOverweight) Keywords += TEXT(" OVERWEIGHT");
            for (const FString& Term : Terms)
                if (!Keywords.Contains(Term, ESearchCase::IgnoreCase)) return;
        }
        FBayEntry Entry;
        Entry.Chassis = &Chassis;
        Entry.OwnedId = OwnedId;
        Entry.Fit = Installed;
        Entry.CallName = CallName;
        Result.Add(MoveTemp(Entry));
    };
    if (bShowCatalog)
    {
        for (const auto& Chassis : RangeMechInventory::Catalog()) Consider(Chassis, 0, Chassis.StockFit, FString());
    }
    else
    {
        for (const auto& Mech : Inventory.Owned)
            if (const auto* Chassis = RangeMechInventory::FindChassis(Mech.ChassisId)) Consider(*Chassis, Mech.Id, Mech.Fit, Mech.CallName);
    }
    return Result;
}

FString SRangeHangar::GetBayCallName(int32 OwnedId) const
{
    const auto* Mech = Inventory.Find(OwnedId);
    return Mech ? Mech->CallName : FString();
}

void SRangeHangar::SetBaySearch(const FString& Text)
{
    SearchText = Text.TrimStartAndEnd();
    if (BaySearch) BaySearch->SetText(FText::FromString(SearchText));
    if (BayScroll) BayScroll->ScrollToStart();
    RefreshBayListing();
}

EActiveTimerReturnType SRangeHangar::FocusRenameTimer(double, float)
{
    if (bRenaming && RenameBox) FSlateApplication::Get().SetKeyboardFocus(RenameBox, EFocusCause::SetDirectly);
    return EActiveTimerReturnType::Stop;
}

void SRangeHangar::BeginRename()
{
    if (!Inventory.Find(SelectedMechId)) return;
    bRenaming = true;
    RefreshBayDetail();
    RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SRangeHangar::FocusRenameTimer));
}

// Saves (or clears) the selected bay's call name through the inventory and refreshes the roster. The bay keeps its ID, fit and groups.
void SRangeHangar::EndRename(bool bSave, bool bClear)
{
    if (!bRenaming) return;
    const FString Typed = bClear || !RenameBox ? FString() : RenameBox->GetText().ToString();
    bRenaming = false;
    RenameBox.Reset();
    if (bSave || bClear)
    {
        FString Stored;
        if (RangeMechInventory::SetCallName(SelectedMechId, Typed, &Stored))
        {
            for (auto& Mech : Inventory.Owned)
                if (Mech.Id == SelectedMechId) Mech.CallName = Stored;
            BayNotice.Reset();
            if (Stored.Replace(TEXT(" "), TEXT("")) != Typed.Replace(TEXT(" "), TEXT("")))
                BayNotice = FString::Printf(TEXT("Saved as \"%s\": call names keep up to %d letters, numbers, spaces and - _ . ' # + ! only."),
                    *Stored, RangeMechInventory::MaxCallNameLength);
        }
        else BayNotice = TEXT("The call name could not be saved to this pilot's profile.");
    }
    RefreshBayListing();
    RefreshBayDetail();
    const TSharedPtr<SWidget> Row = SelectedChassisTile.Pin();
    FSlateApplication::Get().SetKeyboardFocus(Row.IsValid() ? Row : AsShared().ToSharedPtr(), EFocusCause::SetDirectly);
}

const RangeMechInventory::FChassis* SRangeHangar::BrowsedChassis() const
{
    if (bShowCatalog) return RangeMechInventory::FindChassis(CatalogPreview);
    const auto* Mech = Inventory.Find(SelectedMechId);
    return Mech ? RangeMechInventory::FindChassis(Mech->ChassisId) : nullptr;
}

FReply SRangeHangar::SelectBayEntry(int32 OwnedId, FName Variant)
{
    if (OwnedId) SelectOwned(OwnedId);
    else CatalogPreview = Variant;
    RefreshBayPreview();
    if (const auto Tile = SelectedChassisTile.Pin())
        return FReply::Handled().SetUserFocus(Tile.ToSharedRef(), EFocusCause::SetDirectly);
    return FReply::Handled();
}

TSharedRef<SWidget> SRangeHangar::MakeChassisTile(const FBayEntry& Entry, int32 Count, bool bSelected)
{
    namespace UI = HangarUI;
    const auto& Chassis = *Entry.Chassis;
    const FString Name = Chassis.Family.ToString();
    const TCHAR* Unit = bShowCatalog ? (Count == 1 ? TEXT("variant") : TEXT("variants")) : (Count == 1 ? TEXT("bay") : TEXT("bays"));
    const auto Tile = SNew(UI::SBayRowButton).Selected(bSelected)
        .ToolTipText(FText::FromString(Name))
        .OnClicked_Lambda([this, Id = Entry.OwnedId, Variant = Chassis.Id] { return SelectBayEntry(Id, Variant); })
        [SNew(SBox).Padding(FMargin(8, 4))
            [SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [SNew(STextBlock).Text(FText::FromString(Name)).Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
                    .ColorAndOpacity(UI::Text).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)
                [UI::Type(FString::Printf(TEXT("%d t  ·  %d %s"), Chassis.Tons, Count, Unit), 9, UI::Muted)]]];
    Tile->SetTag(FName(*(TEXT("Hangar.Chassis.") + Name)));
    if (bSelected) SelectedChassisTile = Tile;
    return SNew(SBox).WidthOverride(132).HeightOverride(52)[Tile];
}

TSharedRef<SWidget> SRangeHangar::MakeBayVariants()
{
    namespace UI = HangarUI;
    const auto Options = SNew(SScrollBox).Tag(TEXT("Hangar.VariantsScroll"));
    for (const FBayEntry& Entry : VisibleFamilyBays)
    {
        const auto& Chassis = *Entry.Chassis;
        const bool bSelected = bShowCatalog ? CatalogPreview == Chassis.Id : SelectedMechId == Entry.OwnedId;
        const FString Variant = Chassis.Id == TEXT("TimberWolf") ? FString(UTF8_TO_TCHAR(Entry.Fit.Chassis().StockLabel)) : Chassis.Id.ToString().ToUpper();
        const FString Label = Entry.CallName.IsEmpty() ? Variant : Entry.CallName;
        const auto Row = SNew(UI::SBayRowButton).Selected(bSelected)
            .OnClicked_Lambda([this, Id = Entry.OwnedId, VariantId = Chassis.Id] { return SelectBayEntry(Id, VariantId); })
            [SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(6, 3)
                [SNew(STextBlock).Text(FText::FromString(Label)).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
                    .ColorAndOpacity(UI::Text).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2, 3, 6, 3)
                [bShowCatalog ? SNullWidget::NullWidget : StaticCastSharedRef<SWidget>(
                    UI::Type(FString::Printf(TEXT("BAY %02d"), Entry.OwnedId), 9, UI::Muted))]];
        Row->SetToolTipText(FText::FromString(Entry.CallName.IsEmpty() ? Chassis.Name : Chassis.Name + TEXT(" · ") + Entry.CallName));
        Row->SetTag(bShowCatalog ? FName(*(TEXT("Hangar.Stock.") + Chassis.Id.ToString())) :
            FName(*FString::Printf(TEXT("Hangar.Select.%d"), Entry.OwnedId)));
        Options->AddSlot().Padding(0, 0, 0, 2)[SNew(SBox).HeightOverride(24)[Row]];
        if (bSelected) Options->ScrollDescendantIntoView(Row, false);
    }
    return SNew(SBox).MaxDesiredHeight(108)[Options];
}

void SRangeHangar::RefreshBayPreview()
{
    if (!bShowCatalog) Scene->SetLoadout(Fit);
    RefreshBayListing();
}

TSharedRef<SWidget> SRangeHangar::MakeBayFilters()
{
    namespace UI = HangarUI;
    // One chip per class the catalog has, counting what the search leaves, so the tags stay the same whatever is installed.
    TArray<FString> Classes;
    for (const auto& Chassis : RangeMechInventory::Catalog()) Classes.AddUnique(Chassis.ClassName);
    const auto Rank = [](const FString& Name)
    {
        const TCHAR* Order[] = {TEXT("Light"), TEXT("Medium"), TEXT("Heavy"), TEXT("Assault")};
        for (int32 I = 0; I < UE_ARRAY_COUNT(Order); ++I) if (Name.Equals(Order[I], ESearchCase::IgnoreCase)) return I;
        return static_cast<int32>(UE_ARRAY_COUNT(Order));
    };
    Classes.StableSort([&Rank](const FString& A, const FString& B) { return Rank(A) < Rank(B); });
    const auto Row = SNew(SHorizontalBox);
    const TArray<FBayEntry> Matches = CollectBays(false);
    TSet<FName> Families;
    TMap<FString, TSet<FName>> ByClass;
    for (const auto& Entry : Matches)
    {
        Families.Add(Entry.Chassis->Family);
        ByClass.FindOrAdd(Entry.Chassis->ClassName).Add(Entry.Chassis->Family);
    }
    const auto AddChip = [this, &Row](const FString& Class, const FString& Title, int32 Count)
    {
        const bool bOn = BayClass.Equals(Class, ESearchCase::IgnoreCase);
        const auto Chip = SNew(HangarUI::SRailButton).Title(FString::Printf(TEXT("%s  %d"), *Title, Count)).Centered(true).Selected(bOn)
            .ToolTipText(FText::FromString(Class.IsEmpty() ? TEXT("Show every class") : FString::Printf(TEXT("Show only %s mechs"), *Title.ToLower())))
            .OnClicked_Lambda([this, Class]()
            {
                BayClass = Class;
                BayScroll->ScrollToStart();
                RefreshBayListing();
                return FReply::Handled();
            });
        Chip->SetTag(FName(*(TEXT("Hangar.Class.") + (Class.IsEmpty() ? FString(TEXT("All")) : Class))));
        Row->AddSlot().FillWidth(Class.IsEmpty() ? .72f : 1.f).Padding(1, 0, 0, 0)[SNew(SBox).HeightOverride(22)[Chip]];
    };
    AddChip(FString(), TEXT("ALL"), Families.Num());
    for (const FString& Class : Classes)
    {
        const auto* InClass = ByClass.Find(Class);
        AddChip(Class, Class.ToUpper(), InClass ? InClass->Num() : 0);
    }
    return Row;
}

void SRangeHangar::RefreshBayListing()
{
    if (!BayListing) return;
    const auto Matches = CollectBays(true);
    if (bShowCatalog)
    {
        if (!Matches.ContainsByPredicate([this](const FBayEntry& Entry) { return Entry.Chassis->Id == CatalogPreview; }))
            CatalogPreview = Matches.IsEmpty() ? NAME_None : Matches[0].Chassis->Id;
        const auto* Stock = RangeMechInventory::FindChassis(CatalogPreview);
        Scene->SetLoadout(Stock ? Stock->StockFit : Fit);
    }
    const auto* Chassis = BrowsedChassis();
    VisibleFamilyBays.Reset();
    if (Chassis)
        for (const auto& Entry : Matches)
            if (Entry.Chassis->Family == Chassis->Family) VisibleFamilyBays.Add(Entry);
    RefreshBayDetail();
    if (BayFilters) BayFilters->SetContent(MakeBayFilters());
    BayListing->SetContent(MakeBayListing(Matches));
}

void SRangeHangar::RefreshBayDetail()
{
    if (BayDetail) BayDetail->SetContent(MakeBayDetail());
}

TSharedRef<SWidget> SRangeHangar::MakeBayListing(const TArray<FBayEntry>& Entries)
{
    namespace UI = HangarUI;
    const auto List = SNew(SVerticalBox);
    MatchingBays = Entries.Num();
    SelectedChassisTile.Reset();
    struct FFamilyGroup
    {
        const FBayEntry* Representative = nullptr;
        int32 Count = 0;
    };
    TMap<FName, FFamilyGroup> Families;
    const auto* Selected = BrowsedChassis();
    for (const auto& Entry : Entries)
    {
        auto& Group = Families.FindOrAdd(Entry.Chassis->Family);
        const bool bSelected = bShowCatalog ? CatalogPreview == Entry.Chassis->Id : SelectedMechId == Entry.OwnedId;
        if (!Group.Representative || bSelected) Group.Representative = &Entry;
        ++Group.Count;
    }
    MatchingChassis = Families.Num();
    if (MatchingChassis)
    {
        TArray<FName> Names;
        Families.GetKeys(Names);
        Names.Sort(FNameLexicalLess());
        const auto Grid = SNew(SWrapBox).Tag(TEXT("Hangar.ChassisGrid")).UseAllottedSize(true).InnerSlotPadding(FVector2D(5, 5));
        for (const FName Family : Names)
        {
            const auto& Group = Families.FindChecked(Family);
            Grid->AddSlot()[MakeChassisTile(*Group.Representative, Group.Count, Selected && Selected->Family == Family)];
        }
        List->AddSlot().AutoHeight()[Grid];
    }
    if (!MatchingBays)
    {
        const bool bFiltered = !SearchText.IsEmpty() || !BayClass.IsEmpty();
        List->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(6)
            [UI::Surface(SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()[UI::Type(bFiltered ? TEXT("No mechs match this search") : TEXT("No mechs to show"), 11, UI::Text, true)]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, bFiltered ? 6 : 0)
                [UI::Type(bFiltered ? TEXT("Clear the search or the class filter to see every chassis.") :
                    TEXT("Open Stock Catalog to add a free stock copy."), 9, UI::Muted)]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
                [bFiltered ? StaticCastSharedRef<SWidget>(SNew(SBox).WidthOverride(120).HeightOverride(22)
                    [SNew(UI::SRailButton).Title(TEXT("CLEAR FILTERS")).Centered(true)
                        .OnClicked_Lambda([this]()
                        {
                            SearchText.Reset();
                            BayClass.Reset();
                            if (BaySearch) BaySearch->SetText(FText::GetEmpty());
                            RefreshBayListing();
                            return FReply::Handled();
                        })]) : SNullWidget::NullWidget], UI::Glass, FMargin(10, 8))];
    }
    return List;
}

TSharedRef<SWidget> SRangeHangar::MakeBayDetail()
{
    namespace UI = HangarUI;
    const auto* Mech = Inventory.Find(SelectedMechId);
    const auto* Chassis = BrowsedChassis();
    if (!Chassis || !Mech || VisibleFamilyBays.IsEmpty()) return SNullWidget::NullWidget;
    const auto& DisplayFit = bShowCatalog ? Chassis->StockFit : Mech->Fit;
    const auto Armament = UI::Summarize(DisplayFit);

    const auto Name = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8, 3));
    if (bRenaming)
    {
        // The call name is typed in place, on the selected summary. Enter saves, Escape cancels, CLEAR returns to the chassis name.
        Name->AddSlot().VAlign(VAlign_Center)[UI::Type(Chassis->Name.ToUpper(), 11, UI::Muted, true)];
        Name->AddSlot().VAlign(VAlign_Center)[UI::Type(FString::Printf(TEXT("BAY %02d"), Mech->Id), 11, UI::Amber, true)];
        Name->AddSlot().VAlign(VAlign_Center)[UI::Type(TEXT("CALL NAME"), 9, UI::Muted, true)];
        Name->AddSlot().VAlign(VAlign_Center)
        [SNew(SBox).WidthOverride(194)
            [SAssignNew(RenameBox, SEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
                .Text(FText::FromString(Mech->CallName)).HintText(FText::FromString(TEXT("e.g. Ridge runner")))
                .SelectAllTextWhenFocused(true).ClearKeyboardFocusOnCommit(false)
                .ToolTipText(FText::FromString(FString::Printf(TEXT("Up to %d characters: letters, numbers, space and - _ . ' # + !"),
                    RangeMechInventory::MaxCallNameLength)))
                .OnVerifyTextChanged_Lambda([](const FText& Value, FText& Error)
                {
                    const FString Typed = Value.ToString();
                    if (Typed.Len() > RangeMechInventory::MaxCallNameLength || RangeMechInventory::SanitizeCallName(Typed).Replace(TEXT(" "), TEXT("")) != Typed.Replace(TEXT(" "), TEXT("")))
                    {
                        Error = FText::FromString(FString::Printf(TEXT("Up to %d characters: letters, numbers, space and - _ . ' # + !"), RangeMechInventory::MaxCallNameLength));
                        return false;
                    }
                    return true;
                })
                .OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type Reason)
                {
                    if (Reason == ETextCommit::OnEnter) EndRename(true, false);
                })]];
        RenameBox->SetTag(TEXT("Hangar.RenameBox"));
        const auto Save = SNew(UI::SRailButton).Title(TEXT("SAVE NAME")).Centered(true).Base(UI::Teal)
            .ToolTipText(FText::FromString(TEXT("Save this call name (Enter)")))
            .OnClicked_Lambda([this]() { EndRename(true, false); return FReply::Handled(); });
        Save->SetTag(TEXT("Hangar.RenameSave"));
        Name->AddSlot().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(84).HeightOverride(22)[Save]];
        if (!Mech->CallName.IsEmpty())
        {
            const auto Clear = SNew(UI::SRailButton).Title(TEXT("CLEAR")).Centered(true)
                .ToolTipText(FText::FromString(FString::Printf(TEXT("Remove the call name and show %s again"), *Chassis->Name)))
                .OnClicked_Lambda([this]() { EndRename(false, true); return FReply::Handled(); });
            Clear->SetTag(TEXT("Hangar.RenameClear"));
            Name->AddSlot().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(62).HeightOverride(22)[Clear]];
        }
        const auto Dismiss = SNew(UI::SRailButton).Title(TEXT("CANCEL")).Centered(true)
            .ToolTipText(FText::FromString(TEXT("Keep the current name (Esc)")))
            .OnClicked_Lambda([this]() { EndRename(false, false); return FReply::Handled(); });
        Dismiss->SetTag(TEXT("Hangar.RenameCancel"));
        Name->AddSlot().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(70).HeightOverride(22)[Dismiss]];
    }
    else
    {
        if (!bShowCatalog && !Mech->CallName.IsEmpty())
            Name->AddSlot()[UI::Type(Chassis->Name, 11, UI::Muted)];
        if (!bShowCatalog && Inventory.ActiveId == Mech->Id)
            Name->AddSlot()[UI::Chip(TEXT("Equipped"), UI::Teal)];
        if (!bShowCatalog && BayHasDraft(Mech->Id))
            Name->AddSlot()[UI::Chip(TEXT("Unsaved edits"), UI::Gold)];
        Name->AddSlot()[UI::Type(UI::BayLoadoutLabel(DisplayFit), 10, UI::Muted, true)];
    }

    const auto Body = SNew(SVerticalBox);
    const FString Heading = bShowCatalog || Mech->CallName.IsEmpty() ? Chassis->Name : Mech->CallName;
    const FString Kicker = bShowCatalog ? FString(TEXT("FACTORY LOADOUT")) : FString::Printf(TEXT("BAY %02d"), Mech->Id);
    Body->AddSlot().AutoHeight()[UI::Type(Kicker, 9, UI::Cyan, true)];
    Body->AddSlot().AutoHeight().Padding(0, 3, 0, 1)
        [SNew(STextBlock).Tag(TEXT("Hangar.BayTitle")).Text(FText::FromString(Heading)).ToolTipText(FText::FromString(Heading))
            .Font(FCoreStyle::GetDefaultFontStyle("BoldCondensed", 24)).ColorAndOpacity(UI::Text)
            .OverflowPolicy(ETextOverflowPolicy::Ellipsis).Clipping(EWidgetClipping::ClipToBounds)];
    Body->AddSlot().AutoHeight()[UI::Type(FString::Printf(TEXT("%s   /   %d tonnes"), *Chassis->ClassName, Chassis->Tons), 12, UI::Muted)];
    Body->AddSlot().AutoHeight().Padding(0, 8, 0, 3)[UI::Type(bShowCatalog ? TEXT("Variants") : TEXT("Bays"), 10, UI::Muted)];
    Body->AddSlot().AutoHeight()[MakeBayVariants()];
    Body->AddSlot().AutoHeight().Padding(0, 7, 0, 10)[Name];
    Body->AddSlot().AutoHeight()[UI::Rule(UI::Edge)];
    Body->AddSlot().AutoHeight().Padding(0, 8, 0, 6)[SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(1)[UI::Type(TEXT("Fitted mass"), 10, UI::Muted)]
        + SHorizontalBox::Slot().AutoWidth()[UI::Type(UI::Tonnage(Armament), 11, Armament.bOverweight ? UI::Danger : UI::Text, true)]];
    const auto Ports = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4, 3));
    const auto AddPorts = [&](Armory::ESocketKind Kind, const TCHAR* Label, const FLinearColor& Tint)
    {
        int32 Count = 0;
        for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
            Count += DisplayFit.IsActive(Mount) && DisplayFit.MountKind(Mount) == Kind;
        if (Count) Ports->AddSlot()[UI::Chip(FString::Printf(TEXT("%d %s"), Count, Label), Tint)];
    };
    AddPorts(Armory::ESocketKind::Energy, TEXT("energy"), UI::KindTint(0));
    AddPorts(Armory::ESocketKind::Ballistic, TEXT("ballistic"), UI::KindTint(1));
    AddPorts(Armory::ESocketKind::Missile, TEXT("missile"), UI::KindTint(2));
    AddPorts(Armory::ESocketKind::AMS, TEXT("AMS"), UI::Steel);
    Body->AddSlot().AutoHeight()[UI::Type(TEXT("Hardpoints"), 10, UI::Muted)];
    Body->AddSlot().AutoHeight().Padding(0, 3, 0, 10)[Ports];
    Body->AddSlot().AutoHeight()[UI::Rule(UI::Edge)];
    Body->AddSlot().AutoHeight().Padding(0, 8, 0, 3)[UI::Type(TEXT("Installed weapons"), 12, UI::Text, true)];
    for (int32 Kind = 0; Kind < 3; ++Kind)
    {
        if (Armament.ByKind[Kind].IsEmpty()) continue;
        Body->AddSlot().AutoHeight().Padding(0, 3)[SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)[SNew(SBox).WidthOverride(3)[UI::Surface(SNullWidget::NullWidget, UI::KindTint(Kind), 0)]]
            + SHorizontalBox::Slot().FillWidth(1)[SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()[UI::Type(UI::KindName(Kind), 8, UI::Muted, true)]
                + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(UI::JoinWeapons(Armament.ByKind[Kind], TEXT("  ·  "))))
                    .AutoWrapText(true).ColorAndOpacity(UI::Text).Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))]]];
    }
    if (Armament.bAms) Body->AddSlot().AutoHeight()[UI::Type(TEXT("Automatic AMS"))];
    if (Armament.Weapons.IsEmpty() && !Armament.bAms) Body->AddSlot().AutoHeight()[UI::Type(TEXT("No weapons fitted"), 10, UI::Muted)];

    const auto Primary = SNew(UI::SRailButton).Centered(true).Base(UI::Teal)
        .Title(bShowCatalog ? TEXT("ADD STOCK COPY") : TEXT("OPEN LOADOUT"))
        .OnClicked_Lambda([this, Id = Chassis->Id]
        {
            if (bShowCatalog) AddChassisCopy(Id);
            else ChooseMech(SelectedMechId, EHangarPage::Loadout);
            return FReply::Handled();
        });
    Primary->SetTag(bShowCatalog ? FName(*(TEXT("Hangar.Add.") + Chassis->Id.ToString())) : FName(TEXT("Hangar.OpenLoadout")));
    Body->AddSlot().AutoHeight().Padding(0, 12, 0, 0)[SNew(SBox).HeightOverride(32)[Primary]];
    if (!bShowCatalog && !bRenaming)
    {
        const auto Rename = SNew(UI::SRailButton).Title(TEXT("RENAME BAY")).Centered(true)
            .OnClicked_Lambda([this] { BeginRename(); return FReply::Handled(); });
        Rename->SetTag(TEXT("Hangar.Rename"));
        const auto Copy = SNew(UI::SRailButton).Title(TEXT("ADD STOCK COPY")).Centered(true)
            .ToolTipText(FText::FromString(TEXT("Create a new bay with this chassis's factory loadout.")))
            .OnClicked_Lambda([this, Id = Chassis->Id] { AddChassisCopy(Id); return FReply::Handled(); });
        Copy->SetTag(FName(*(TEXT("Hangar.AddCopy.") + Chassis->Id.ToString())));
        Body->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 2, 0)[Rename]
            + SHorizontalBox::Slot().FillWidth(1).Padding(2, 0, 0, 0)[Copy]];
    }
    const auto Strip = UI::Surface(Body, UI::Glass, FMargin(14, 12));
    Strip->SetTag(TEXT("Hangar.SelectedBay"));
    return Strip;
}

TSharedRef<SWidget> SRangeHangar::MakeBays()
{
    namespace UI = HangarUI;
    const auto BayPanel = SNew(SVerticalBox);
    const auto Header = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1)[UI::Type(TEXT("Mech hangar"), 20, UI::Text, true)]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
                .ColorAndOpacity(UI::Muted).Text_Lambda([this]
                {
                    return FText::FromString(FString::Printf(TEXT("%d chassis"), MatchingChassis));
                })]]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 3)
            [SAssignNew(BaySearch, SSearchBox).HintText(FText::FromString(TEXT("Search chassis, call name or weapon")))
                .ToolTipText(FText::FromString(TEXT("Search all terms. Ctrl+F focuses search.")))
                .InitialText(FText::FromString(SearchText)).DelayChangeNotificationsWhileTyping(false)
                .OnTextChanged_Lambda([this](const FText& Value)
                {
                    SearchText = Value.ToString().TrimStartAndEnd();
                    if (BayScroll) BayScroll->ScrollToStart();
                    RefreshBayListing();
                })];
    BaySearch->SetTag(TEXT("Hangar.Search"));
    BayPanel->AddSlot().AutoHeight()[UI::Surface(Header, UI::Glass, FMargin(8, 6, 8, 3))];

    const auto Mode = SNew(SHorizontalBox);
    for (const bool ShowCatalog : {false, true})
    {
        const auto Button = SNew(UI::SRailButton).Title(ShowCatalog ? TEXT("STOCK CATALOG") : TEXT("MY BAYS")).Centered(true)
            .ToolTipText(FText::FromString(ShowCatalog ? TEXT("Browse the stock catalog and add a free copy") : TEXT("Mechs in your bays")))
            .Selected_Lambda([this, ShowCatalog] { return bShowCatalog == ShowCatalog; })
            .OnClicked_Lambda([this, ShowCatalog]
            {
                bShowCatalog = ShowCatalog;
                bRenaming = false;
                RenameBox.Reset();
                BayNotice.Reset();
                BayScroll->ScrollToStart();
                RefreshBayPreview();
                return FReply::Handled();
            });
        Button->SetTag(ShowCatalog ? TEXT("Hangar.Catalog") : TEXT("Hangar.Owned"));
        Mode->AddSlot().AutoWidth().Padding(0, 0, 3, 0)[SNew(SBox).WidthOverride(92).HeightOverride(22)[Button]];
    }

    BayPanel->AddSlot().AutoHeight()[UI::Surface(Mode, UI::Glass, FMargin(8, 3, 8, 6))];
    BayPanel->AddSlot().AutoHeight()
    [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9)).ColorAndOpacity(UI::Amber)
        .Visibility_Lambda([this]() { return BayNotice.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
        .Text_Lambda([this]() { return FText::FromString(BayNotice); })];
    BayPanel->AddSlot().AutoHeight().Padding(6, 0, 6, 8)[SAssignNew(BayFilters, SBox)];
    BayPanel->AddSlot().AutoHeight()[UI::Rule(UI::Edge)];
    BayPanel->AddSlot().FillHeight(1).Padding(4, 4, 4, 4)
    [SAssignNew(BayScroll, SScrollBox).Tag(TEXT("Hangar.ChassisScroll")).Clipping(EWidgetClipping::ClipToBounds)
        + SScrollBox::Slot()[SAssignNew(BayListing, SBox)]];
    if (CatalogPreview.IsNone()) CatalogPreview = Inventory.Active().ChassisId;
    const auto Layout = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(0, 8, 0, 6)
        [SNew(SBox).WidthOverride_Lambda([this]{ return FOptionalSize(FMath::Clamp(DesignSize().X * .365, 340., 620.)); })
            [UI::Surface(BayPanel, UI::Glass, FMargin(2))]]
        + SHorizontalBox::Slot().AutoWidth().Padding(9, 8, 0, 6)
        [SNew(SBox).WidthOverride_Lambda([this]{ return FOptionalSize(FMath::Clamp(DesignSize().X * .20, 240., 322.)); })
            [SNew(SScrollBox).Visibility(EVisibility::SelfHitTestInvisible)
                + SScrollBox::Slot()[SAssignNew(BayDetail, SBox)]]]
        + SHorizontalBox::Slot().FillWidth(1)[SNew(SSpacer)];
    RefreshBayPreview();
    return Layout;
}
