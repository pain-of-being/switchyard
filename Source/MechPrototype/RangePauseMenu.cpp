#include "RangePauseMenu.h"
#include "RangeKeyBindings.h"
#include "RangeMenuLayout.h"
#include "RangeSettings.h"

#include "Brushes/SlateNoResource.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameUserSettings.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Types/NavigationMetaData.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace RangePauseUI
{
TSharedRef<STextBlock> Text(const FText& Value, int32 Size, bool bBold = false)
{
    return SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(bBold ? "BoldCondensed" : "Regular", Size))
        .ColorAndOpacity(FLinearColor(FColor(238, 246, 255))).Text(Value);
}

// The range buttons have a vertical blue gradient and two opposite clipped corners.
class SPauseButton final : public SButton
{
public:
    SLATE_BEGIN_ARGS(SPauseButton) {}
        SLATE_ATTRIBUTE(FText, Label)
        SLATE_EVENT(FOnClicked, OnClicked)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        static const FButtonStyle Clear = FButtonStyle().SetNormal(FSlateNoResource()).SetHovered(FSlateNoResource())
            .SetPressed(FSlateNoResource()).SetDisabled(FSlateNoResource()).SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
        SButton::Construct(SButton::FArguments().ButtonStyle(&Clear).ContentPadding(FMargin(4, 0))
            .HAlign(HAlign_Center).VAlign(VAlign_Center).Cursor(EMouseCursor::Hand).OnClicked(Args._OnClicked)
            [
                SNew(STextBlock).Text(Args._Label).Font(FCoreStyle::GetDefaultFontStyle("BoldCondensed", 9))
                    .ColorAndOpacity(FLinearColor::White)
            ]);
    }

    int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Cull, FSlateWindowElementList& Out,
        int32 Layer, const FWidgetStyle& WidgetStyle, bool bParentEnabled) const override
    {
        const FVector2f S(G.GetLocalSize());
        const float Cut = FMath::Min(4.f, S.Y * .25f);
        const FVector2f P[] = {{0, 0}, {S.X - Cut, 0}, {S.X, Cut}, {S.X, S.Y}, {Cut, S.Y}, {0, S.Y - Cut}};
        FLinearColor Top(FColor(10, 60, 126)), Bottom(FColor(0, 116, 235));
        if (!ShouldBeEnabled(bParentEnabled)) { Top = FLinearColor(FColor(34, 43, 54)); Bottom = FLinearColor(FColor(52, 64, 73)); }
        else if (IsPressed()) { Top = Bottom; Bottom = FLinearColor(FColor(10, 66, 135)); }
        else if (IsHovered() || HasKeyboardFocus()) { Top = FLinearColor(FColor(17, 85, 158)); Bottom = FLinearColor(FColor(23, 151, 247)); }
        TArray<FSlateVertex> Verts;
        Verts.Reserve(6);
        for (const auto& Point : P)
        {
            const FLinearColor Shade = FMath::Lerp(Top, Bottom, Point.Y / FMath::Max(S.Y, 1.f));
            Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(G.GetAccumulatedRenderTransform(),
                Point, FVector2f(.5f, .5f), (Shade * WidgetStyle.GetColorAndOpacityTint()).ToFColorSRGB()));
        }
        static const TArray<SlateIndex> Indices{0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 5};
        FSlateDrawElement::MakeCustomVerts(Out, Layer, FCoreStyle::Get().GetBrush("WhiteBrush")->GetRenderingResource(), Verts, Indices, nullptr, 0, 0);
        FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(), TArray<FVector2f>{P[0], P[1], P[2]},
            ESlateDrawEffect::None, HasKeyboardFocus() ? FLinearColor(FColor(160, 222, 255)) : Top * 1.4f, true, 1.f);
        return SButton::OnPaint(Args, G, Cull, Out, Layer + 2, WidgetStyle, bParentEnabled);
    }
};

TSharedRef<SPauseButton> Button(const TCHAR* Label, const FOnClicked& Click)
{
    return SNew(SPauseButton).Label(FText::FromString(Label)).OnClicked(Click);
}

TSharedRef<SWidget> InsetPanel(TSharedRef<SWidget> Contents)
{
    static const FSlateRoundedBoxBrush Frame(FLinearColor(FColor(13, 25, 37, 246)), 2.f, FLinearColor(FColor(63, 104, 135)), 1.f);
    return SNew(SBox).WidthOverride(256)
        [SNew(SBorder).BorderImage(&Frame).Padding(12)[Contents]];
}

FReply Invoke(FSimpleDelegate Handler)
{
    Handler.ExecuteIfBound();
    return FReply::Handled();
}


}

void SRangePauseMenu::Construct(const FArguments& Args)
{
    Pilot = Args._Pilot;
    Resume = Args._OnResume;
    Quit = Args._OnQuitMatch;
    Exit = Args._OnExitGame;
    MechLab = Args._OnMechLab;
    bCanRefit = Args._CanRefit;
    MenuScalePercent = RangeMenuLayout::LoadScalePercent();
    ChildSlot
    [
        SNew(SOverlay)
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(TAttribute<FMargin>::CreateLambda([this]()
        {
            const FVector2D Size = GetCachedGeometry().GetLocalSize();
            return FMargin(FMath::Max(10., Size.X * .0134), 0, 0, FMath::Max(8., Size.Y * .019));
        }))
        [
            SNew(SDPIScaler).DPIScale_Lambda([this]() { return RangeMenuLayout::Scale(GetCachedGeometry().GetLocalSize(), MenuScalePercent); })
            [SAssignNew(Panel, SBox)]
        ]
        + SOverlay::Slot()[SAssignNew(SettingsLayer, SBox).Visibility(EVisibility::Collapsed)]
    ];
    const auto Navigation = Panel->FindOrAddMetaData<FNavigationMetaData>();
    for (const auto Direction : { EUINavigation::Next, EUINavigation::Previous, EUINavigation::Down, EUINavigation::Up })
        Navigation->SetNavigationWrap(Direction);
    Show(EView::Commands);
}

void SRangePauseMenu::Show(EView Next)
{
    const bool bHadFocus = HasKeyboardFocus() || HasFocusedDescendants();
    View = Next;
    if (View == EView::Settings)
    {
        Panel->SetContent(SNullWidget::NullWidget);
        Settings = SNew(SRangeSettings).Pilot(Pilot).OnClose_Lambda([this]() { Show(EView::Commands); });
        SettingsLayer->SetContent(Settings.ToSharedRef());
        SettingsLayer->SetVisibility(EVisibility::Visible);
        if (bHadFocus) FSlateApplication::Get().SetKeyboardFocus(Settings, EFocusCause::Navigation);
        return;
    }
    SettingsLayer->SetVisibility(EVisibility::Collapsed);
    SettingsLayer->SetContent(SNullWidget::NullWidget);
    Settings.Reset();
    MenuScalePercent = RangeMenuLayout::LoadScalePercent();
    switch (View)
    {
    case EView::Commands: Panel->SetContent(MakeCommands()); break;
    case EView::Settings: break;
    case EView::QuitMatch:
    case EView::ExitGame: Panel->SetContent(MakeConfirmation()); break;
    }
    if (bHadFocus) FSlateApplication::Get().SetKeyboardFocus(FirstButton, EFocusCause::Navigation);
}

FReply SRangePauseMenu::OnFocusReceived(const FGeometry&, const FFocusEvent& Event)
{
    if (Settings) return FReply::Handled().SetUserFocus(Settings.ToSharedRef(), Event.GetCause());
    return FReply::Handled().SetUserFocus(FirstButton.ToSharedRef(), Event.GetCause());
}

FReply SRangePauseMenu::Back()
{
    if (View == EView::Commands) return RangePauseUI::Invoke(Resume);
    Show(EView::Commands);
    return FReply::Handled();
}

FReply SRangePauseMenu::OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
    if (Settings) return Settings->PreviewKey(Event);
    if (RangeKeyBindings::MatchesAction(TEXT("PauseRange"), Event))
        return Event.IsRepeat() ? FReply::Handled() : Back();
    if (RangeKeyBindings::MatchesAction(TEXT("MechLab"), Event))
        return bCanRefit && !Event.IsRepeat() ? RangePauseUI::Invoke(MechLab) : FReply::Handled();
    return SCompoundWidget::OnPreviewKeyDown(Geometry, Event);
}

TSharedRef<SWidget> SRangePauseMenu::MakeCommands()
{
    namespace UI = RangePauseUI;
    const auto Rows = SNew(SVerticalBox);
    const auto Add = [&Rows](const TSharedRef<SButton>& Button)
    {
        Rows->AddSlot().AutoHeight().Padding(0, 3, 0, 0)
            [SNew(SBox).WidthOverride(80).HeightOverride(15)[Button]];
    };
    FirstButton = UI::Button(TEXT("RESUME GAME"), FOnClicked::CreateLambda([this]() { return UI::Invoke(Resume); }));
    Add(FirstButton.ToSharedRef());
    const auto SettingsCommand = UI::Button(TEXT("SETTINGS"), FOnClicked::CreateLambda([this]() { Show(EView::Settings); return FReply::Handled(); }));
    SettingsCommand->SetEnabled(UGameUserSettings::GetGameUserSettings() != nullptr);
    Add(SettingsCommand);
    const auto Lab = UI::Button(TEXT("MECHLAB"), FOnClicked::CreateLambda([this]() { return UI::Invoke(MechLab); }));
    Lab->SetEnabled(bCanRefit);
    Lab->SetToolTipText(FText::FromString(bCanRefit ? TEXT("Open the Timber Wolf MechLab (L)") : TEXT("Return to the cockpit to refit the Timber Wolf.")));
    Add(Lab);
    Add(UI::Button(TEXT("QUIT MATCH"), FOnClicked::CreateLambda([this]() { Show(EView::QuitMatch); return FReply::Handled(); })));
    Add(UI::Button(TEXT("EXIT GAME"), FOnClicked::CreateLambda([this]() { Show(EView::ExitGame); return FReply::Handled(); })));
    return Rows;
}

TSharedRef<SWidget> SRangePauseMenu::MakeConfirmation()
{
    namespace UI = RangePauseUI;
    const bool bQuitMatch = View == EView::QuitMatch;
    FirstButton = UI::Button(TEXT("BACK"), FOnClicked::CreateSP(this, &SRangePauseMenu::Back));
    const auto Confirm = UI::Button(bQuitMatch ? TEXT("QUIT MATCH") : TEXT("EXIT GAME"),
        FOnClicked::CreateLambda([this, bQuitMatch]()
        {
            const FSimpleDelegate Handler = bQuitMatch ? Quit : Exit;
            Show(EView::Commands);
            return UI::Invoke(Handler);
        }));
    return UI::InsetPanel(SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()
        [UI::Text(FText::FromString(bQuitMatch ? TEXT("Leave the testing grounds?") : TEXT("Exit Switchyard?")), 13, true)]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 2, 0)[SNew(SBox).HeightOverride(21)[FirstButton.ToSharedRef()]]
            + SHorizontalBox::Slot().FillWidth(1).Padding(2, 0, 0, 0)[Confirm]
        ]);
}
