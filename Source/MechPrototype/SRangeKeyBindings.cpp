#include "SRangeKeyBindings.h"

#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
const FLinearColor BindingInk(FColor(224, 238, 242)), BindingAccent(FColor(80, 218, 228)), BindingFill(FColor(38, 64, 77));
TSharedRef<STextBlock> BindingText(const FString& Value, bool bHeading = false)
{
    return SNew(STextBlock).Text(FText::FromString(Value)).ColorAndOpacity(bHeading ? BindingAccent : BindingInk)
        .Font(FCoreStyle::GetDefaultFontStyle(bHeading ? "Bold" : "Regular", 11));
}
TSharedRef<SButton> BindingButton(const FString& Title, const FString& WidgetId, const FString& Hint, FOnClicked OnPressed, bool bFocusable = true)
{
    const auto Button = SNew(SButton).ButtonColorAndOpacity(BindingFill).ContentPadding(FMargin(5, 3))
        .IsFocusable(bFocusable)
        .HAlign(HAlign_Center).ToolTipText(FText::FromString(Hint)).OnClicked(OnPressed)[BindingText(Title)];
    Button->SetTag(FName(*WidgetId));
    return Button;
}
void TrimEmpty(TArray<FInputChord>& Keys)
{
    while (!Keys.IsEmpty() && !Keys.Last().Key.IsValid()) Keys.Pop(EAllowShrinking::No);
}
}

void SRangeKeyBindings::Construct(const FArguments&)
{
    Original = Draft = RangeKeyBindings::Current();
    SetVisibility(EVisibility::Visible);
    const auto Normal = [this] { return IsListening() ? EVisibility::Collapsed : EVisibility::Visible; };
    const auto Capture = [this] { return IsListening() ? EVisibility::Visible : EVisibility::Collapsed; };
    // A click may choose Escape while the capture area still owns keyboard focus.
    const auto UseEscape = BindingButton(TEXT("Bind Escape"), TEXT("Controls.BindEscape"),
        TEXT("Assign Escape to this control."), FOnClicked::CreateLambda([this] { return FinishCapture(FInputChord(EKeys::Escape)); }), false);
    ChildSlot[SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[SNew(SHorizontalBox).Visibility_Lambda(Normal)
            + SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 5, 0)[SAssignNew(Search, SSearchBox)
                .HintText(FText::FromString(TEXT("Find a control or key"))).DelayChangeNotificationsWhileTyping(false)
                .OnTextChanged_Lambda([this](const FText& Text)
                {
                    Query = Text.ToString().TrimStartAndEnd();
                    List->SetScrollOffset(0.f);
                    RebuildRows();
                })]
            + SHorizontalBox::Slot().AutoWidth()[BindingButton(TEXT("Restore defaults"), TEXT("Controls.Reset"),
                TEXT("Restore the default bindings in this draft."), FOnClicked::CreateSP(this, &SRangeKeyBindings::RestoreDefaults))]]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 1)[SNew(STextBlock).AutoWrapText(true)
            .Visibility_Lambda([this] { return Notice.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
            .ColorAndOpacity(FLinearColor(FColor(255, 209, 139))).Text_Lambda([this] { return FText::FromString(Notice); })]
        + SVerticalBox::Slot().AutoHeight()[SNew(SBox).Visibility_Lambda(Normal).HeightOverride(260)
            [SAssignNew(List, SScrollBox)]]
        + SVerticalBox::Slot().AutoHeight()[SNew(SVerticalBox).Visibility_Lambda(Capture)
            + SVerticalBox::Slot().AutoHeight().Padding(0, 6)[SNew(SBox).HeightOverride(165)
                [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(BindingFill)
                    .Padding(14).HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(STextBlock).AutoWrapText(true)
                        .Justification(ETextJustify::Center).Text_Lambda([this]
                        {
                            const auto* Control = RangeKeyBindings::Catalog().FindByPredicate([this](const auto& C) { return C.Id == ListeningId; });
                            return FText::FromString(Control ? FString::Printf(TEXT("%s\n\nPress a key or click a mouse button here. Escape cancels."), Control->Label) : FString());
                        })]]]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)[SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)[UseEscape]
                + SHorizontalBox::Slot().AutoWidth()[BindingButton(TEXT("Cancel binding"), TEXT("Controls.CancelCapture"),
                    TEXT("Keep the previous binding."), FOnClicked::CreateLambda([this] { CancelCapture(); Notice.Reset(); return FReply::Handled(); }))]]]
    ];
    Search->SetTag(TEXT("Controls.Search"));
    RebuildRows();
}

bool SRangeKeyBindings::IsTypingSearch() const
{
    return Search && (Search->HasKeyboardFocus() || Search->HasFocusedDescendants());
}

void SRangeKeyBindings::Commit(UPlayerInput* Input)
{
    CancelCapture();
    RangeKeyBindings::SaveChanges(Original, Draft, Input);
    Original = Draft;
}

void SRangeKeyBindings::CancelCapture()
{
    ListeningId = NAME_None;
    ListeningSlot = INDEX_NONE;
    Pending = FInputChord();
}

void SRangeKeyBindings::RebuildRows(FName FocusId, int32 FocusSlot)
{
    List->ClearChildren();
    FString LastSection;
    TSharedPtr<SButton> FocusButton;
    for (const auto& Control : RangeKeyBindings::Catalog())
    {
        const auto& Keys = Draft[Control.Id];
        if (!Query.IsEmpty() && !FString(Control.Label).Contains(Query) && !Control.Id.ToString().Contains(Query) &&
            !FString(Control.Section).Contains(Query) && !Keys.ContainsByPredicate([this](const auto& Chord)
            { return Chord.Key.IsValid() && RangeKeyBindings::ChordLabel(Chord, true).Contains(Query); })) continue;
        if (LastSection != Control.Section)
        {
            LastSection = Control.Section;
            List->AddSlot().Padding(0, 8, 0, 2)[BindingText(LastSection, true)];
        }
        const auto Slots = SNew(SVerticalBox);
        const int32 Count = FMath::Max(2, Keys.Num());
        for (int32 Base = 0; Base < Count; Base += 2)
        {
            const auto Pair = SNew(SHorizontalBox);
            for (int32 I = Base; I < FMath::Min(Base + 2, Count); ++I)
            {
                const bool bAssigned = Keys.IsValidIndex(I) && Keys[I].Key.IsValid();
                const FString Position = FString::Printf(TEXT("%s.%d"), *Control.Id.ToString(), I);
                const FString KeyLabel = bAssigned ? RangeKeyBindings::ChordLabel(Keys[I]) : TEXT("Unbound");
                const auto Bind = BindingButton(KeyLabel, TEXT("Controls.Bind.") + Position,
                    FString::Printf(TEXT("Set binding %d for %s."), I + 1, Control.Label),
                    FOnClicked::CreateSP(this, &SRangeKeyBindings::StartCapture, Control.Id, I));
                const auto Clear = BindingButton(TEXT("×"), TEXT("Controls.Clear.") + Position,
                    FString::Printf(TEXT("Clear binding %d for %s."), I + 1, Control.Label),
                    FOnClicked::CreateSP(this, &SRangeKeyBindings::ClearSlot, Control.Id, I));
                Clear->SetEnabled(bAssigned);
                Pair->AddSlot().FillWidth(1).Padding(0, 1)[Bind];
                Pair->AddSlot().AutoWidth().Padding(1, 1, 4, 1)[Clear];
                if (FocusId == Control.Id && FocusSlot == I) FocusButton = Bind;
            }
            Slots->AddSlot().AutoHeight()[Pair];
        }
        const auto Add = BindingButton(TEXT("+"), TEXT("Controls.Add.") + Control.Id.ToString(),
            FString::Printf(TEXT("Add another binding for %s."), Control.Label),
            FOnClicked::CreateSP(this, &SRangeKeyBindings::StartCapture, Control.Id, Count));
        List->AddSlot()[SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(.9f).VAlign(VAlign_Center).Padding(0, 0, 4, 0)[BindingText(Control.Label)]
            + SHorizontalBox::Slot().FillWidth(1.25f)[Slots]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0, 1)[Add]];
    }
    if (LastSection.IsEmpty()) List->AddSlot().Padding(0, 10)[BindingText(TEXT("No matching controls."))];
    if (FocusButton) FSlateApplication::Get().SetKeyboardFocus(FocusButton, EFocusCause::SetDirectly);
}

FReply SRangeKeyBindings::StartCapture(FName ControlId, int32 SlotIndex)
{
    ListeningId = ControlId;
    ListeningSlot = SlotIndex;
    Pending = FInputChord();
    Notice.Reset();
    return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::SetDirectly);
}

FReply SRangeKeyBindings::FinishCapture(const FInputChord& Chord)
{
    const auto* Control = RangeKeyBindings::Catalog().FindByPredicate([this](const auto& C) { return C.Id == ListeningId; });
    if (!Control) return FReply::Unhandled();
    Pending = FInputChord();
    if (!RangeKeyBindings::IsDigitalKey(Chord.Key) || (!Control->Axis.IsNone() && (Chord.bShift || Chord.bCtrl || Chord.bAlt || Chord.bCmd)))
    {
        Notice = Control->Axis.IsNone() ? TEXT("Choose a digital key or mouse button.") : TEXT("Movement uses one plain key or mouse button.");
        return FReply::Handled().ReleaseMouseCapture();
    }
    auto& Keys = Draft[Control->Id];
    const int32 Existing = Keys.IndexOfByKey(Chord);
    if (Existing != INDEX_NONE && Existing != ListeningSlot)
    {
        Notice = FString::Printf(TEXT("%s already uses this key in binding %d."), Control->Label, Existing + 1);
        return FReply::Handled().ReleaseMouseCapture();
    }
    TArray<FString> Conflicts;
    for (const auto& Other : RangeKeyBindings::Catalog())
    {
        if (Other.Id == Control->Id || !(Other.Contexts & Control->Contexts)) continue;
        if (Draft[Other.Id].ContainsByPredicate([&](const FInputChord& Bound)
            { return Bound == Chord || ((!Other.Axis.IsNone() || !Control->Axis.IsNone()) && Bound.Key == Chord.Key); }))
            Conflicts.Add(Other.Label);
    }
    if (!Keys.IsValidIndex(ListeningSlot)) Keys.SetNum(ListeningSlot + 1);
    Keys[ListeningSlot] = Chord;
    Notice = Conflicts.IsEmpty() ? FString() : FString::Printf(TEXT("%s also operates %s in the same view. Both assignments are kept."),
        *RangeKeyBindings::ChordLabel(Chord, true), *FString::Join(Conflicts, TEXT(", ")));
    const int32 EditedSlot = ListeningSlot;
    CancelCapture();
    RebuildRows(Control->Id, EditedSlot);
    return FReply::Handled().ReleaseMouseCapture();
}

FReply SRangeKeyBindings::ClearSlot(FName ControlId, int32 SlotIndex)
{
    auto& Keys = Draft[ControlId];
    if (Keys.IsValidIndex(SlotIndex)) Keys[SlotIndex] = FInputChord();
    TrimEmpty(Keys);
    Notice.Reset();
    RebuildRows(ControlId, SlotIndex);
    return FReply::Handled();
}

FReply SRangeKeyBindings::RestoreDefaults()
{
    Draft = RangeKeyBindings::Defaults();
    Notice = TEXT("Default bindings restored. Apply to save.");
    RebuildRows();
    return FReply::Handled();
}

FReply SRangeKeyBindings::OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event)
{
    if (!IsListening()) return FReply::Unhandled();
    if (!Event.IsRepeat() && (!Event.GetKey().IsModifierKey() || !Pending.Key.IsValid() || Pending.Key.IsModifierKey()))
        Pending = RangeKeyBindings::MakeChord(Event.GetKey(), Event.GetModifierKeys());
    return FReply::Handled();
}

FReply SRangeKeyBindings::OnKeyUp(const FGeometry&, const FKeyEvent& Event)
{
    if (!IsListening()) return FReply::Unhandled();
    if (Event.GetKey() == EKeys::Escape) { CancelCapture(); Notice.Reset(); return FReply::Handled(); }
    return Event.GetKey() == Pending.Key ? FinishCapture(FInputChord(Pending)) : FReply::Handled();
}

FReply SRangeKeyBindings::OnMouseButtonDown(const FGeometry&, const FPointerEvent& Event)
{
    if (!IsListening()) return FReply::Unhandled();
    Pending = RangeKeyBindings::MakeChord(Event.GetEffectingButton(), Event.GetModifierKeys());
    return FReply::Handled().CaptureMouse(SharedThis(this));
}

FReply SRangeKeyBindings::OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event)
{
    if (!IsListening()) return FReply::Unhandled();
    if (Event.GetEffectingButton() == Pending.Key) return FinishCapture(FInputChord(Pending));
    return FReply::Handled().ReleaseMouseCapture();
}

FReply SRangeKeyBindings::OnMouseWheel(const FGeometry&, const FPointerEvent& Event)
{
    if (!IsListening() || Event.GetWheelDelta() == 0.f) return FReply::Unhandled();
    return FinishCapture(RangeKeyBindings::MakeChord(Event.GetWheelDelta() > 0 ? EKeys::MouseScrollUp : EKeys::MouseScrollDown, Event.GetModifierKeys()));
}

void SRangeKeyBindings::OnFocusLost(const FFocusEvent&)
{
    if (IsListening()) CancelCapture();
}
