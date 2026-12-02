#include "RangeDuelResults.h"
#include "RangeDuelGameState.h"
#include "RangeKeyBindings.h"
#include "RangeMenuLayout.h"

#include "Brushes/SlateNoResource.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "GameFramework/PlayerState.h"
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

namespace RangeDuelResultsUI
{
// The cockpit menu's palette, with the hangar's cyan and amber for the two sides.
const FLinearColor Ink(FColor(238, 246, 255));
const FLinearColor Muted(FColor(150, 166, 180));
const FLinearColor SideOne(FColor(24, 191, 234));
const FLinearColor SideTwo(FColor(255, 169, 61));
const FLinearColor Loss(FColor(232, 76, 61));

FSlateFontInfo Font(int32 Size, bool bBold = false)
{
    return FCoreStyle::GetDefaultFontStyle(bBold ? "BoldCondensed" : "Regular", Size);
}

FLinearColor SideColor(int32 Team) { return Team == 1 ? SideTwo : SideOne; }

TSharedRef<STextBlock> Label(const TCHAR* Text, int32 Size, const FLinearColor& Color = Muted, bool bBold = true)
{
    return SNew(STextBlock).Font(Font(Size, bBold)).ColorAndOpacity(Color).Text(FText::FromString(Text));
}

// The pause menu's button: a vertical blue gradient with two opposite clipped corners.
class SResultsButton final : public SButton
{
public:
    SLATE_BEGIN_ARGS(SResultsButton) {}
        SLATE_ATTRIBUTE(FText, Label)
        SLATE_EVENT(FOnClicked, OnClicked)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        static const FButtonStyle Clear = FButtonStyle().SetNormal(FSlateNoResource()).SetHovered(FSlateNoResource())
            .SetPressed(FSlateNoResource()).SetDisabled(FSlateNoResource()).SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
        SButton::Construct(SButton::FArguments().ButtonStyle(&Clear).ContentPadding(FMargin(6, 0))
            .HAlign(HAlign_Center).VAlign(VAlign_Center).Cursor(EMouseCursor::Hand).OnClicked(Args._OnClicked)
            [
                SNew(STextBlock).Text(Args._Label).Font(Font(10, true)).ColorAndOpacity(FLinearColor::White)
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
}

void SRangeDuelResults::Construct(const FArguments& Args)
{
    namespace UI = RangeDuelResultsUI;
    Board = Args._Board;
    LocalPlayerId = Args._LocalPlayerId;
    RematchRequested = Args._RematchRequested;
    Leaving = Args._Leaving;
    Rematch = Args._OnRematch;
    Hangar = Args._OnReturnToHangar;
    MenuKey = Args._OnMenuKey;
    MenuScalePercent = RangeMenuLayout::LoadScalePercent();

    RematchButton = SNew(UI::SResultsButton).Tag(TEXT("DuelResults.Rematch"))
        .Label_Lambda([this]()
        {
            return FText::FromString(IsLocalReady() || RematchRequested.Get() ? TEXT("WAITING…") : TEXT("REMATCH"));
        })
        .OnClicked_Lambda([this]()
        {
            if (CanRematch()) Rematch.ExecuteIfBound();
            return FReply::Handled();
        });
    RematchButton->SetEnabled(TAttribute<bool>::CreateSP(this, &SRangeDuelResults::CanRematch));
    HangarButton = SNew(UI::SResultsButton).Tag(TEXT("DuelResults.Hangar"))
        .Label(FText::FromString(TEXT("RETURN TO HANGAR")))
        .OnClicked_Lambda([this]()
        {
            if (!Leaving.Get()) Hangar.ExecuteIfBound();
            return FReply::Handled();
        });
    HangarButton->SetEnabled(TAttribute<bool>::CreateLambda([this]() { return !Leaving.Get(); }));

    const auto Pilots = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1)[UI::Label(TEXT("PILOT"), 8)]
            + SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(80).HAlign(HAlign_Right)[UI::Label(TEXT("DAMAGE"), 8)]]
            + SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(96).HAlign(HAlign_Right)[UI::Label(TEXT("REMATCH"), 8)]]
        ];
    for (int32 Index = 0; Index < ARangeDuelGameState::TeamSeats; ++Index)
    {
        // A wider gap separates the two sides.
        Pilots->AddSlot().AutoHeight().Padding(TAttribute<FMargin>::CreateLambda([this, Index]()
        {
            const auto* Above = Row(Index - 1);
            const auto* Pilot = Row(Index);
            return FMargin(0, Above && Pilot && Above->Team != Pilot->Team ? 9 : 2, 0, 0);
        }))
        [
            SNew(SHorizontalBox)
            .Visibility_Lambda([this, Index]() { return Row(Index) ? EVisibility::Visible : EVisibility::Collapsed; })
            + SHorizontalBox::Slot().FillWidth(1)
            [
                SNew(STextBlock)
                .Font_Lambda([this, Index]() { const auto* Pilot = Row(Index); return UI::Font(11, Pilot && Pilot == Local()); })
                .ColorAndOpacity_Lambda([this, Index]() { const auto* Pilot = Row(Index); return FSlateColor(UI::SideColor(Pilot ? Pilot->Team : 0)); })
                .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                .Text_Lambda([this, Index]()
                {
                    const auto* Pilot = Row(Index);
                    if (!Pilot) return FText::GetEmpty();
                    return FText::FromString(Pilot == Local() ? Pilot->Name + TEXT("   (YOU)") : Pilot->Name);
                })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SBox).WidthOverride(80).HAlign(HAlign_Right)
                [
                    SNew(STextBlock).Font(UI::Font(11)).ColorAndOpacity(UI::Ink).Text_Lambda([this, Index]()
                    {
                        const auto* Pilot = Row(Index);
                        return Pilot ? FText::AsNumber(FMath::RoundToInt(Pilot->Damage)) : FText::GetEmpty();
                    })
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SBox).WidthOverride(96).HAlign(HAlign_Right)
                [
                    SNew(STextBlock).Font(UI::Font(10, true))
                    .ColorAndOpacity_Lambda([this, Index]()
                    {
                        const auto* Pilot = Row(Index);
                        const auto* Shared = Board.Get();
                        if (Pilot && Shared && Shared->IsRematchReady(Pilot->PlayerId)) return FSlateColor(UI::SideOne);
                        return FSlateColor(Pilot && HasLeft(Pilot->PlayerId) ? UI::Loss : UI::Muted);
                    })
                    .Text_Lambda([this, Index]()
                    {
                        const auto* Pilot = Row(Index);
                        const auto* Shared = Board.Get();
                        if (!Pilot || !Shared) return FText::GetEmpty();
                        if (Shared->IsRematchReady(Pilot->PlayerId)) return FText::FromString(TEXT("READY"));
                        return FText::FromString(HasLeft(Pilot->PlayerId) ? TEXT("LEFT") : TEXT("—"));
                    })
                ]
            ]
        ];
    }

    const auto Commands = SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 3, 0)[SNew(SBox).HeightOverride(26)[RematchButton.ToSharedRef()]]
        + SHorizontalBox::Slot().FillWidth(1).Padding(3, 0, 0, 0)[SNew(SBox).HeightOverride(26)[HangarButton.ToSharedRef()]];
    const auto Navigation = Commands->FindOrAddMetaData<FNavigationMetaData>();
    for (const auto Direction : {EUINavigation::Next, EUINavigation::Previous, EUINavigation::Left, EUINavigation::Right})
        Navigation->SetNavigationWrap(Direction);

    static const FSlateRoundedBoxBrush Frame(FLinearColor(FColor(13, 25, 37, 246)), 2.f, FLinearColor(FColor(63, 104, 135)), 1.f);
    const FString MenuKeyLabel = RangeKeyBindings::ActionLabel(TEXT("PauseRange")).ToUpper();
    ChildSlot
    [
        SNew(SOverlay)
        + SOverlay::Slot()
        [
            SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0.f, .006f, .012f, .58f))
        ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
        [
            SNew(SDPIScaler).DPIScale_Lambda([this]() { return RangeMenuLayout::Scale(GetCachedGeometry().GetLocalSize(), MenuScalePercent); })
            [
                SNew(SBox).WidthOverride(470)
                [
                    SNew(SBorder).BorderImage(&Frame).Padding(FMargin(20, 16))
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                        [
                            SNew(STextBlock).Font(UI::Font(28, true))
                            .Text(TAttribute<FText>::CreateSP(this, &SRangeDuelResults::Title))
                            .ColorAndOpacity(TAttribute<FSlateColor>::CreateSP(this, &SRangeDuelResults::TitleColor))
                        ]
                        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 1, 0, 0)
                        [
                            SNew(STextBlock).Font(UI::Font(9, true)).ColorAndOpacity(UI::Muted).Text_Lambda([this]()
                            {
                                const auto* Shared = Board.Get();
                                return FText::FromString(Shared && Shared->IsTeamMatch() ?
                                    TEXT("CANYON TEAM MATCH  ·  FINAL SCORE") : TEXT("CANYON DUEL  ·  FINAL SCORE"));
                            })
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                            [
                                SNew(STextBlock).Font(UI::Font(11, true)).ColorAndOpacity(UI::SideOne).Justification(ETextJustify::Right)
                                .OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this]() { return SideNames(0); })
                            ]
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(14, 0)
                            [
                                SNew(STextBlock).Font(UI::Font(24, true)).ColorAndOpacity(UI::Ink)
                                .Text(TAttribute<FText>::CreateSP(this, &SRangeDuelResults::Score))
                            ]
                            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                            [
                                SNew(STextBlock).Font(UI::Font(11, true)).ColorAndOpacity(UI::SideTwo)
                                .OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this]() { return SideNames(1); })
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                        [
                            SNew(STextBlock).Font(UI::Font(9)).ColorAndOpacity(UI::Muted)
                            .Visibility_Lambda([this]() { const auto* Final = Result(); return Final && Final->Draws > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                            .Text_Lambda([this]()
                            {
                                const auto* Final = Result();
                                const int32 Draws = Final ? Final->Draws : 0;
                                return FText::FromString(FString::Printf(TEXT("%d drawn round%s"), Draws, Draws == 1 ? TEXT("") : TEXT("s")));
                            })
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)
                        [
                            SNew(SBox).HeightOverride(1)
                            [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(FColor(63, 104, 135)))]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)[Pilots]
                        + SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 0)
                        [
                            SNew(SBox).MinDesiredHeight(16).HAlign(HAlign_Center)
                            [
                                SNew(STextBlock).Font(UI::Font(10)).ColorAndOpacity(UI::Ink).AutoWrapText(true).Justification(ETextJustify::Center)
                                .Text(TAttribute<FText>::CreateSP(this, &SRangeDuelResults::Status))
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)[Commands]
                        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 8, 0, 0)
                        [
                            UI::Label(*FString::Printf(TEXT("ENTER  Select      ← →  Move      %s  Menu"), *MenuKeyLabel), 8, UI::Muted, false)
                        ]
                    ]
                ]
            ]
        ]
    ];
}

FReply SRangeDuelResults::OnFocusReceived(const FGeometry&, const FFocusEvent& Event)
{
    return FReply::Handled().SetUserFocus(GetPreferredFocus().ToSharedRef(), Event.GetCause());
}

FReply SRangeDuelResults::OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
    if (RangeKeyBindings::MatchesAction(TEXT("PauseRange"), Event))
    {
        if (!Event.IsRepeat()) MenuKey.ExecuteIfBound(Event.GetKey());
        return FReply::Handled();
    }
    return SCompoundWidget::OnPreviewKeyDown(Geometry, Event);
}

FReply SRangeDuelResults::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
    SRangeShortcutMenu::OnMouseButtonDown(Geometry, Event);
    return FReply::Handled();
}

TSharedPtr<SWidget> SRangeDuelResults::GetPreferredFocus() const
{
    return CanRematch() ? RematchButton : HangarButton;
}

const FRangeDuelMatchResult* SRangeDuelResults::Result() const
{
    const auto* Shared = Board.Get();
    return Shared && Shared->GetMatchResult().Pairing ? &Shared->GetMatchResult() : nullptr;
}

const FRangeDuelPilotResult* SRangeDuelResults::Row(int32 Index) const
{
    const auto* Final = Result();
    if (!Final || Index < 0 || Index >= Final->Pilots.Num()) return nullptr;
    TArray<int32, TInlineAllocator<8>> Order;
    for (int32 Pilot = 0; Pilot < Final->Pilots.Num(); ++Pilot) Order.Add(Pilot);
    Order.StableSort([Final](int32 A, int32 B) { return Final->Pilots[A].Team < Final->Pilots[B].Team; });
    return &Final->Pilots[Order[Index]];
}

const FRangeDuelPilotResult* SRangeDuelResults::Local() const
{
    const auto* Final = Result();
    const int32 Id = LocalPlayerId.Get();
    return Final ? Final->Pilots.FindByPredicate([Id](const FRangeDuelPilotResult& Pilot) { return Pilot.PlayerId == Id; }) : nullptr;
}

bool SRangeDuelResults::IsMatchOpen() const
{
    const auto* Shared = Board.Get();
    const auto* Final = Result();
    return Shared && Final && Shared->IsPaired() && Shared->GetPairing() == Final->Pairing;
}

bool SRangeDuelResults::HasLeft(int32 PlayerId) const
{
    const auto* Shared = Board.Get();
    if (!Shared || IsMatchOpen()) return false;
    return !Shared->PlayerArray.ContainsByPredicate([PlayerId](const APlayerState* Pilot) { return Pilot && Pilot->GetPlayerId() == PlayerId; });
}

bool SRangeDuelResults::IsLocalReady() const
{
    const auto* Shared = Board.Get();
    return Shared && Shared->IsRematchReady(LocalPlayerId.Get());
}

bool SRangeDuelResults::CanRematch() const
{
    return IsMatchOpen() && Local() && !Leaving.Get() && !RematchRequested.Get() && !IsLocalReady();
}

FText SRangeDuelResults::Title() const
{
    const auto* Final = Result();
    if (!Final) return FText::GetEmpty();
    if (Final->Winner != 0 && Final->Winner != 1) return FText::FromString(TEXT("DRAW"));
    const auto* Mine = Local();
    if (!Mine) return FText::FromString(TEXT("MATCH COMPLETE"));
    return FText::FromString(Mine->Team == Final->Winner ? TEXT("VICTORY") : TEXT("DEFEAT"));
}

FSlateColor SRangeDuelResults::TitleColor() const
{
    namespace UI = RangeDuelResultsUI;
    const auto* Final = Result();
    const auto* Mine = Local();
    if (!Final || !Mine) return UI::Ink;
    if (Final->Winner != 0 && Final->Winner != 1) return UI::SideTwo;
    return Mine->Team == Final->Winner ? UI::SideOne : UI::Loss;
}

FText SRangeDuelResults::SideNames(int32 Team) const
{
    const auto* Final = Result();
    TArray<FString> Names;
    if (Final)
        for (const auto& Pilot : Final->Pilots)
            if (Pilot.Team == Team) Names.Add(Pilot.Name);
    if (Names.IsEmpty()) return FText::FromString(Team ? TEXT("TEAM TWO") : TEXT("TEAM ONE"));
    return FText::FromString(FString::Join(Names, TEXT("  ·  ")));
}

FText SRangeDuelResults::Score() const
{
    const auto* Final = Result();
    return Final ? FText::FromString(FString::Printf(TEXT("%d  –  %d"), Final->WinsA, Final->WinsB)) : FText::GetEmpty();
}

FText SRangeDuelResults::Status() const
{
    const auto* Shared = Board.Get();
    const auto* Final = Result();
    if (!Shared || !Final) return FText::GetEmpty();
    if (Leaving.Get()) return FText::FromString(TEXT("Returning to the hangar…"));
    if (!IsMatchOpen())
        return FText::FromString(Shared->IsTeamMatch() ? TEXT("A pilot has left the match. Rematch is unavailable.") :
            TEXT("Your opponent has left. Rematch is unavailable."));
    const int32 Me = LocalPlayerId.Get();
    TArray<FString> Waiting, Ready;
    for (const auto& Pilot : Final->Pilots)
        if (Pilot.PlayerId != Me) (Shared->IsRematchReady(Pilot.PlayerId) ? Ready : Waiting).Add(Pilot.Name);
    if (IsLocalReady())
        return FText::FromString(Waiting.IsEmpty() ? TEXT("Every pilot is ready. Starting the rematch…") :
            FString::Printf(TEXT("Waiting for %s…"), *FString::Join(Waiting, TEXT(", "))));
    if (RematchRequested.Get()) return FText::FromString(TEXT("Rematch requested…"));
    if (!Ready.IsEmpty())
        return FText::FromString(FString::Printf(TEXT("%s %s a rematch."), *FString::Join(Ready, TEXT(", ")), Ready.Num() == 1 ? TEXT("wants") : TEXT("want")));
    return FText::FromString(TEXT("A rematch starts once every pilot votes."));
}
