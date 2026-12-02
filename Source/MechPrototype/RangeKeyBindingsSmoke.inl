// Run the same private profile on three launches: first apply bindings, then reload and
// restore them, then verify the restored defaults in a new process. All edits go through Slate.
#include "RangeKeyBindings.h"

void FRangeControlSmoke::ScriptKeyBindings()
{
    const bool Reload = FParse::Param(FCommandLine::Get(), TEXT("KeyBindingsReload"));
    const bool Restored = FParse::Param(FCommandLine::Get(), TEXT("KeyBindingsRestored"));
    const auto Root = [this]() -> TSharedPtr<SWidget> { return Pilot.GetPauseMenu(); };
    const auto FocusAndEnter = [](const TSharedPtr<SWidget>& Widget)
    {
        if (Widget && Widget->IsEnabled() && (Widget->HasKeyboardFocus() || FSlateApplication::Get().SetKeyboardFocus(Widget)))
            TapHangarKey(EKeys::Enter);
    };
    const auto Command = [this, Root, FocusAndEnter](const TCHAR* Label)
    {
        Do([Root, FocusAndEnter, Label] { FocusAndEnter(FindMenuButton(Root(), Label)); });
    };
    const auto Click = [this, Root, FocusAndEnter](const TCHAR* Tag)
    {
        Do([Root, FocusAndEnter, Tag] { FocusAndEnter(FindLabControl(Root(), Tag)); });
    };
    const auto OpenControls = [this, Root, Command, Click]
    {
        Tap(EKeys::Escape);
        Expect(TEXT("Escape opens the cockpit pause menu"), [Root] { return FindMenuButton(Root(), TEXT("SETTINGS")).IsValid(); });
        Command(TEXT("SETTINGS"));
        Click(TEXT("Settings.Controls"));
        Expect(TEXT("the Controls tab exposes the target binding"), [Root] { return FindLabControl(Root(), TEXT("Controls.Bind.Target.0")).IsValid(); });
    };
    const auto Bind = [this, Click](const TCHAR* Tag, FKey Key)
    {
        Click(Tag);
        Do([Key] { TapHangarKey(Key); });
    };
    const auto Resume = [this, Command]
    {
        Command(TEXT("RESUME GAME"));
        Expect(TEXT("the cockpit regains input after Settings"), [this] { return !Pilot.GetPauseMenu() && Sys().Page == ERangePage::Cockpit; });
    };
    const auto Probe = [this](bool Custom)
    {
        const FKey Select = Custom ? EKeys::Q : EKeys::R;
        const FKey Overlay = Custom ? EKeys::R : EKeys::Q;
        const FKey Cruise = Custom ? EKeys::E : EKeys::NumPadSeven;
        const FKey InactiveCruise = Custom ? EKeys::NumPadSeven : EKeys::E;
        const FKey Turn = Custom ? EKeys::PageDown : EKeys::A;
        const FKey InactiveTurn = Custom ? EKeys::A : EKeys::PageDown;
        Tap(EKeys::X);
        Tap(EKeys::Comma);
        Do([this]
        {
            Target.SetActorTickEnabled(false);
            const FVector Forward = Pilot.GetSightDirection();
            Target.SetActorRotation((-Forward).GetSafeNormal2D().Rotation());
            const FVector HullOffset = Target.GetRegionCenter(ERegion::Hull) - Target.GetActorLocation();
            Target.SetActorLocation(Pilot.GetSightOrigin() + Forward * 3500. - HullOffset, false, nullptr, ETeleportType::TeleportPhysics);
        });
        Expect(TEXT("the sights physically meet a detectable unselected opponent"), [this]
        {
            return !Pilot.GetSelectedContact() && Pilot.IsSensorContact(&Target) && Pilot.GetAimContact(Range, false).Walker == &Target;
        });
        Press(Overlay);
        Expect(TEXT("holding the overlay key shows information and leaves selection empty"), [this] { return Sys().bTargetOverlay && !Pilot.GetSelectedContact(); });
        Lift(Overlay);
        Expect(TEXT("releasing the same key closes the overlay"), [this] { return !Sys().bTargetOverlay && !Pilot.GetSelectedContact(); });
        Press(Select);
        Expect(TEXT("the select key acquires the aimed mech without opening the overlay"), [this] { return Pilot.GetSelectedContact() == &Target && !Sys().bTargetOverlay; });
        Lift(Select);
        Tap(EKeys::Comma);
        Tap(EKeys::NumPadOne);
        Tap(InactiveCruise);
        Expect(TEXT("the inactive cruise key leaves ten percent selected"), [this] { return FMath::IsNearlyEqual(Pilot.GetThrottle(), .1f); });
        Tap(Cruise);
        Expect(TEXT("the seventh cruise action selects seventy percent regardless of its physical key"), [this] { return FMath::IsNearlyEqual(Pilot.GetThrottle(), .7f); });
        Tap(EKeys::X);
        Do([this] { Mark = Pilot.GetActorRotation().Yaw; });
        Press(InactiveTurn);
        Wait(.14f);
        Lift(InactiveTurn);
        Expect(TEXT("the inactive steering key leaves the legs at their original heading"), [this]
            { return FMath::Abs(FMath::FindDeltaAngleDegrees(Mark, Pilot.GetActorRotation().Yaw)) < .1; });
        Press(Turn);
        ExpectMotion(TEXT("the assigned negative steering key turns the legs left"), [this]
            { return FMath::FindDeltaAngleDegrees(Mark, Pilot.GetActorRotation().Yaw) < -1.; }, 2.f);
        Lift(Turn);
        Do([this, Select, Overlay, Cruise, Turn]
        {
            UE_LOG(LogTemp, Display, TEXT("Key bindings | target %s | overlay %s | cruise 70%% %s | steer left %s"),
                *Select.ToString(), *Overlay.ToString(), *Cruise.ToString(), *Turn.ToString());
        });
    };

    Probe(Reload);
    if (Restored) return;
    OpenControls();
    if (Reload)
    {
        Click(TEXT("Controls.Reset"));
    }
    else
    {
        Bind(TEXT("Controls.Bind.Target.0"), EKeys::Q);
        Click(TEXT("Settings.Back"));
        Resume();
        Expect(TEXT("Back discards the incomplete draft"), [] { return RangeKeyBindings::ActionLabel(TEXT("Target")) == TEXT("R"); });
        OpenControls();
        Bind(TEXT("Controls.Bind.Target.0"), EKeys::Q);
        Bind(TEXT("Controls.Bind.TargetOverlay.0"), EKeys::R);
        Bind(TEXT("Controls.Bind.ThrottlePreset7.0"), EKeys::E);
        Bind(TEXT("Controls.Bind.SteerLeft.0"), EKeys::PageDown);
    }
    Click(TEXT("Settings.Apply"));
    Resume();
    Probe(!Reload);
}
