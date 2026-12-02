#pragma once

#include "RangeKeyBindings.h"
#include "Widgets/SCompoundWidget.h"

class SScrollBox;
class SSearchBox;
class SButton;

class SRangeKeyBindings final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SRangeKeyBindings) {}
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    bool IsListening() const { return !ListeningId.IsNone(); }
    bool IsTypingSearch() const;
    void Commit(UPlayerInput* Input);
    void CancelCapture();

    bool SupportsKeyboardFocus() const override { return true; }
    FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event) override;
    FReply OnKeyUp(const FGeometry&, const FKeyEvent& Event) override;
    FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent& Event) override;
    FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event) override;
    FReply OnMouseWheel(const FGeometry&, const FPointerEvent& Event) override;
    void OnFocusLost(const FFocusEvent& Event) override;

private:
    void RebuildRows(FName FocusId = NAME_None, int32 FocusSlot = INDEX_NONE);
    FReply StartCapture(FName ControlId, int32 SlotIndex);
    FReply FinishCapture(const FInputChord& Chord);
    FReply ClearSlot(FName ControlId, int32 SlotIndex);
    FReply RestoreDefaults();

    RangeKeyBindings::FLayout Original, Draft;
    TSharedPtr<SSearchBox> Search;
    TSharedPtr<SScrollBox> List;
    FString Query, Notice;
    FName ListeningId;
    int32 ListeningSlot = INDEX_NONE;
    FInputChord Pending;
};
