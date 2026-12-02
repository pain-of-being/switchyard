#pragma once

#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Widgets/SCompoundWidget.h"

// Child buttons and scroll boxes get the pointer first. Unhandled mouse shortcuts then follow
// the same command mapping and modifier rules as keyboard shortcuts in the menu.
class SRangeShortcutMenu : public SCompoundWidget
{
public:
    FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
    {
        return OnPreviewKeyDown(Geometry, ShortcutKey(Event, Event.GetEffectingButton()));
    }

    FReply OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override
    {
        const FKey Key = Event.GetWheelDelta() > 0.f ? EKeys::MouseScrollUp : EKeys::MouseScrollDown;
        return OnPreviewKeyDown(Geometry, ShortcutKey(Event, Key));
    }

protected:
    static FKeyEvent ShortcutKey(const FPointerEvent& Event, FKey Key)
    {
        return FKeyEvent(Key, Event.GetModifierKeys(), Event.GetUserIndex(), false, 0, 0);
    }

    static bool IsTyping()
    {
        const auto Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
        return Focused && (Focused->GetType() == FName(TEXT("SEditableText")) ||
            Focused->GetType() == FName(TEXT("SMultiLineEditableText")));
    }
};
