#pragma once

#include "RangeMenuInput.h"

class ARangeDuelGameState;
class SButton;
struct FRangeDuelMatchResult;
struct FRangeDuelPilotResult;

DECLARE_DELEGATE_OneParam(FOnRangeDuelResultsKey, const FKey&);

// The local pilot's end-of-match screen for a Canyon duel or team match: the result from this pilot's side, the
// final score, each pilot's damage and rematch vote, and the Rematch and Return to Hangar commands. Every line reads
// the replicated board as it paints, so late replication and votes fill in place.
class SRangeDuelResults final : public SRangeShortcutMenu
{
public:
    SLATE_BEGIN_ARGS(SRangeDuelResults) {}
        SLATE_ARGUMENT(TWeakObjectPtr<const ARangeDuelGameState>, Board)
        SLATE_ATTRIBUTE(int32, LocalPlayerId)
        // This pilot's vote is on its way to the host.
        SLATE_ATTRIBUTE(bool, RematchRequested)
        SLATE_ATTRIBUTE(bool, Leaving)
        SLATE_EVENT(FSimpleDelegate, OnRematch)
        SLATE_EVENT(FSimpleDelegate, OnReturnToHangar)
        // The pilot's PauseRange key, for the cockpit to open its own menu.
        SLATE_EVENT(FOnRangeDuelResultsKey, OnMenuKey)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    bool SupportsKeyboardFocus() const override { return true; }
    FReply OnFocusReceived(const FGeometry& Geometry, const FFocusEvent& Event) override;
    FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
    // The backdrop keeps clicks off the cockpit view, so the screen keeps keyboard focus.
    FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
    // Rematch while it can be pressed, else Return to Hangar.
    TSharedPtr<SWidget> GetPreferredFocus() const;

private:
    const FRangeDuelMatchResult* Result() const;
    // Pilots in team order; null past the last.
    const FRangeDuelPilotResult* Row(int32 Index) const;
    const FRangeDuelPilotResult* Local() const;
    // The finished match still holds its pilots, so a vote can count.
    bool IsMatchOpen() const;
    bool HasLeft(int32 PlayerId) const;
    bool CanRematch() const;
    FText Title() const;
    FSlateColor TitleColor() const;
    FText SideNames(int32 Team) const;
    FText Score() const;
    FText Status() const;

    bool IsLocalReady() const;

    TWeakObjectPtr<const ARangeDuelGameState> Board;
    int32 MenuScalePercent = 100;
    TAttribute<int32> LocalPlayerId;
    TAttribute<bool> RematchRequested, Leaving;
    FSimpleDelegate Rematch, Hangar;
    FOnRangeDuelResultsKey MenuKey;
    TSharedPtr<SButton> RematchButton, HangarButton;
};
