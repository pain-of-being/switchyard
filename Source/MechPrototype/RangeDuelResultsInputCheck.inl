// Development drills: press a Canyon duel results command the way a pilot does, with a keyboard Enter that Slate routes
// to the focused button. Include at file scope; it brings its own engine headers.
#include "RangeDuelController.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SWindow.h"

#if !UE_BUILD_SHIPPING
// Tag is DuelResults.Rematch or DuelResults.Hangar. True only when that button, visible and enabled on PC's open results
// screen, took the key down as its press and the key up as its click.
bool ClickDuelResultButton(ARangeDuelController& PC, FName Tag)
{
    auto* View = PC.GetWorld() ? PC.GetWorld()->GetGameViewport() : nullptr;
    const TSharedPtr<SWindow> Window = View ? View->GetWindow() : nullptr;
    if (!PC.IsLocalController() || !PC.GetResultsPairing() || !Window || !FSlateApplication::IsInitialized()) return false;
    TSharedPtr<SButton> Button;
    TArray<TSharedRef<SWidget>> Pending{Window.ToSharedRef()};
    while (!Pending.IsEmpty() && !Button)
    {
        const auto Widget = Pending.Pop();
        // A collapsed or disabled ancestor hides or disables everything beneath it.
        if (!Widget->GetVisibility().IsVisible() || !Widget->IsEnabled()) continue;
        if (Widget->GetTag() == Tag && Widget->GetWidgetClass().GetWidgetType() == SButton::StaticWidgetClass().GetWidgetType())
            Button = StaticCastSharedRef<SButton>(Widget);
        FChildren* Children = Widget->GetChildren();
        for (int32 I = 0; I < Children->Num(); ++I) Pending.Add(Children->GetChildAt(I));
    }
    if (!Button) return false;
    auto& Slate = FSlateApplication::Get();
    Slate.SetKeyboardFocus(Button, EFocusCause::Navigation);
    if (!Button->HasKeyboardFocus()) return false;
    const FKeyEvent Accept(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
    const bool bPressed = Slate.ProcessKeyDownEvent(Accept) && Button->IsPressed();
    const bool bClicked = Slate.ProcessKeyUpEvent(Accept);
    return bPressed && bClicked && !Button->IsPressed();
}
#endif
