#include "RangeKeyBindings.h"

#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerInput.h"
#include "Input/Events.h"
#include "Misc/ConfigCacheIni.h"

namespace RangeKeyBindings
{
namespace
{
constexpr uint8 Cockpit = 1, Observer = 2, Grid = 4, Art = 8, All = Cockpit | Observer | Grid | Art;
constexpr TCHAR Storage[] = TEXT("Switchyard.Controls");
constexpr TCHAR Move[] = TEXT("Movement"), Sight[] = TEXT("Targeting and view"), Fire[] = TEXT("Weapons"),
    Gear[] = TEXT("Equipment"), Info[] = TEXT("Cockpit and menus"), Range[] = TEXT("Training range"), Camera[] = TEXT("Spectator");

const FControl Controls[] = {
    {TEXT("Target"), TEXT("Select or cycle enemy target"), Sight, Cockpit},
    {TEXT("TargetOverlay"), TEXT("Show target overlay"), Sight, Cockpit},
    {TEXT("NextContact"), TEXT("Next contact"), Sight, Cockpit},
    {TEXT("PreviousContact"), TEXT("Previous contact"), Sight, Cockpit},
    {TEXT("ClearContact"), TEXT("Clear target"), Sight, Cockpit},
    {TEXT("FriendlyIcons"), TEXT("Friendly icons"), Sight, Cockpit},
    {TEXT("ArmLock"), TEXT("Toggle arm lock"), Sight, Cockpit},
    {TEXT("ArmLockHold"), TEXT("Hold arm lock override"), Sight, Cockpit},
    {TEXT("FreeLook"), TEXT("Hold free look"), Sight, Cockpit},
    {TEXT("Zoom"), TEXT("Cycle zoom"), Sight, Cockpit},
    {TEXT("ZoomIn"), TEXT("Zoom in"), Sight, Cockpit},
    {TEXT("ZoomOut"), TEXT("Zoom out"), Sight, Cockpit},
    {TEXT("ZoomReset"), TEXT("Reset zoom"), Sight, Cockpit},
    {TEXT("ZoomLevel1"), TEXT("Zoom level 1"), Sight, Cockpit},
    {TEXT("ZoomLevel2"), TEXT("Zoom level 2"), Sight, Cockpit},
    {TEXT("ZoomMax"), TEXT("Maximum zoom"), Sight, Cockpit},
    {TEXT("ToggleZoom1"), TEXT("Toggle zoom level 1"), Sight, Cockpit},
    {TEXT("ToggleZoom2"), TEXT("Toggle zoom level 2"), Sight, Cockpit},
    {TEXT("ToggleZoomMax"), TEXT("Toggle maximum zoom"), Sight, Cockpit},
    {TEXT("AdvancedZoom"), TEXT("Advanced zoom"), Sight, Cockpit},
    {TEXT("NightVision"), TEXT("Night vision"), Sight, Cockpit},
    {TEXT("ThermalVision"), TEXT("Thermal vision"), Sight, Cockpit},
    {TEXT("DriveForward"), TEXT("Increase throttle"), Move, Cockpit | Observer, TEXT("Drive"), 1},
    {TEXT("DriveReverse"), TEXT("Decrease throttle"), Move, Cockpit | Observer, TEXT("Drive"), -1},
    {TEXT("SteerLeft"), TEXT("Turn legs left"), Move, Cockpit | Observer, TEXT("Steer"), -1},
    {TEXT("SteerRight"), TEXT("Turn legs right"), Move, Cockpit | Observer, TEXT("Steer"), 1},
    {TEXT("FullStop"), TEXT("Full stop"), Move, Cockpit},
    {TEXT("CenterTorso"), TEXT("Center torso on legs"), Move, Cockpit},
    {TEXT("AlignLegs"), TEXT("Align legs to torso"), Move, Cockpit},
    {TEXT("Jets"), TEXT("Jump jets"), Move, Cockpit},
    {TEXT("Masc"), TEXT("MASC"), Move, Cockpit},
    {TEXT("ThrottleUp"), TEXT("Throttle up one step"), Move, Cockpit},
    {TEXT("ThrottleDown"), TEXT("Throttle down one step"), Move, Cockpit},
    {TEXT("ThrottleReverse"), TEXT("Reverse throttle"), Move, Cockpit},
    {TEXT("ThrottleDecay"), TEXT("Toggle throttle decay"), Move, Cockpit},
    {TEXT("ThrottlePreset1"), TEXT("Throttle 10%"), Move, Cockpit},
    {TEXT("ThrottlePreset2"), TEXT("Throttle 20%"), Move, Cockpit},
    {TEXT("ThrottlePreset3"), TEXT("Throttle 30%"), Move, Cockpit},
    {TEXT("ThrottlePreset4"), TEXT("Throttle 40%"), Move, Cockpit},
    {TEXT("ThrottlePreset5"), TEXT("Throttle 50%"), Move, Cockpit},
    {TEXT("ThrottlePreset6"), TEXT("Throttle 60%"), Move, Cockpit},
    {TEXT("ThrottlePreset7"), TEXT("Throttle 70%"), Move, Cockpit},
    {TEXT("ThrottlePreset8"), TEXT("Throttle 80%"), Move, Cockpit},
    {TEXT("ThrottlePreset9"), TEXT("Throttle 90%"), Move, Cockpit},
    {TEXT("ThrottlePreset10"), TEXT("Throttle 100%"), Move, Cockpit},
    {TEXT("FireGroup1"), TEXT("Fire group 1"), Fire, Cockpit},
    {TEXT("FireGroup2"), TEXT("Fire group 2"), Fire, Cockpit},
    {TEXT("FireGroup3"), TEXT("Fire group 3"), Fire, Cockpit},
    {TEXT("FireGroup4"), TEXT("Fire group 4"), Fire, Cockpit},
    {TEXT("FireGroup5"), TEXT("Fire group 5"), Fire, Cockpit},
    {TEXT("FireGroup6"), TEXT("Fire group 6"), Fire, Cockpit},
    {TEXT("FireMouse1"), TEXT("Fire group 1 (mouse assignment)"), Fire, Cockpit},
    {TEXT("FireMouse2"), TEXT("Fire group 2 (mouse assignment)"), Fire, Cockpit},
    {TEXT("FireMouse3"), TEXT("Fire group 3 (mouse assignment)"), Fire, Cockpit},
    {TEXT("FireMouse4"), TEXT("Fire group 4 (mouse assignment)"), Fire, Cockpit},
    {TEXT("FireSelected"), TEXT("Fire selected group"), Fire, Cockpit},
    {TEXT("AlphaStrike"), TEXT("Alpha strike"), Fire, Cockpit},
    {TEXT("GroupUp"), TEXT("Previous weapon"), Fire, Cockpit},
    {TEXT("GroupDown"), TEXT("Next weapon"), Fire, Cockpit},
    {TEXT("GroupLeft"), TEXT("Previous weapon group"), Fire, Cockpit},
    {TEXT("GroupRight"), TEXT("Next weapon group"), Fire, Cockpit},
    {TEXT("GroupAssign"), TEXT("Assign weapon to group"), Fire, Cockpit},
    {TEXT("ChainFire"), TEXT("Toggle group chain fire"), Fire, Cockpit},
    {TEXT("Power"), TEXT("Power up / shut down"), Gear, Cockpit},
    {TEXT("Override"), TEXT("Override shutdown"), Gear, Cockpit},
    {TEXT("ECM"), TEXT("ECM mode"), Gear, Cockpit},
    {TEXT("Stealth"), TEXT("Toggle stealth"), Gear, Cockpit},
    {TEXT("AMS"), TEXT("Toggle AMS"), Gear, Cockpit},
    {TEXT("Slot1"), TEXT("Equipment slot 1"), Gear, Cockpit},
    {TEXT("Slot2"), TEXT("Equipment slot 2"), Gear, Cockpit},
    {TEXT("Slot3"), TEXT("Equipment slot 3"), Gear, Cockpit},
    {TEXT("Slot4"), TEXT("Equipment slot 4"), Gear, Cockpit},
    {TEXT("Slot5"), TEXT("Equipment slot 5"), Gear, Cockpit},
    {TEXT("CockpitLamp"), TEXT("Cockpit light"), Gear, Cockpit},
    {TEXT("CockpitItem"), TEXT("Activate cockpit item"), Gear, Cockpit},
    {TEXT("Eject"), TEXT("Eject"), Gear, Cockpit},
    {TEXT("PauseRange"), TEXT("Pause menu"), Info, All},
    {TEXT("MechLab"), TEXT("Mech Lab"), Info, All},
    {TEXT("Help"), TEXT("Controls help"), Info, All},
    {TEXT("Scoreboard"), TEXT("Scoreboard"), Info, Cockpit},
    {TEXT("BattleGrid"), TEXT("Battle grid"), Info, Cockpit | Grid},
    {TEXT("GridInfo"), TEXT("Battle grid information"), Info, Grid},
    {TEXT("ToggleHUD"), TEXT("Show / hide HUD"), Info, All},
    {TEXT("Screenshot"), TEXT("Screenshot"), Info, All},
    {TEXT("Telemetry"), TEXT("Telemetry"), Info, All},
    {TEXT("MarkExchange"), TEXT("Bookmark duel exchange"), Info, Cockpit},
    {TEXT("ChangeTargetRange"), TEXT("Change target range"), Range, Cockpit},
    {TEXT("Inspect"), TEXT("Inspect damage"), Range, Cockpit},
    {TEXT("ResetDrill"), TEXT("Reset drill"), Range, Cockpit | Observer},
    {TEXT("EquipmentDrill"), TEXT("Equipment drill"), Range, Cockpit},
    {TEXT("ArtView"), TEXT("Review mech model"), Range, Cockpit | Art},
    {TEXT("ArtCloser"), TEXT("Camera closer"), Range, Art | Grid | Observer},
    {TEXT("ArtFarther"), TEXT("Camera farther"), Range, Art | Grid | Observer},
    {TEXT("CombatCamera"), TEXT("Combat camera"), Camera, Cockpit},
    {TEXT("Spectator"), TEXT("Toggle spectator camera"), Camera, Cockpit | Observer},
    {TEXT("SpectatorHud"), TEXT("Spectator HUD"), Camera, Observer},
    {TEXT("SpectateUp"), TEXT("Spectator rise"), Camera, Observer},
    {TEXT("SpectateDown"), TEXT("Spectator descend"), Camera, Observer},
    {TEXT("SpectateCursor"), TEXT("Spectator cursor"), Camera, Observer},
    {TEXT("SpectateOrbit"), TEXT("Spectator orbit"), Camera, Observer},
    {TEXT("SpectateExit"), TEXT("Leave spectator camera"), Camera, Observer},
    {TEXT("SpectateBoost"), TEXT("Spectator boost"), Camera, Observer},
};

FLayout ReadDefaults()
{
    FLayout Result;
    const auto* Settings = GetDefault<UInputSettings>();
    for (const FControl& Control : Controls)
    {
        auto& Keys = Result.Add(Control.Id);
        if (Control.Axis.IsNone())
        {
            for (const auto& Mapping : Settings->GetActionMappings())
                if (Mapping.ActionName == Control.Id && IsDigitalKey(Mapping.Key) &&
                    !(Control.Id == TEXT("SpectateOrbit") && Mapping.Key == EKeys::C))
                    Keys.AddUnique(FInputChord(Mapping.Key, Mapping.bShift, Mapping.bCtrl, Mapping.bAlt, Mapping.bCmd));
        }
        else
        {
            for (const auto& Mapping : Settings->GetAxisMappings())
                if (Mapping.AxisName == Control.Axis && Mapping.Scale == Control.Scale && IsDigitalKey(Mapping.Key))
                    Keys.AddUnique(FInputChord(Mapping.Key));
        }
    }
    return Result;
}

int32 ModifierMask(const FInputChord& Chord)
{
    return Chord.bShift | (Chord.bCtrl << 1) | (Chord.bAlt << 2) | (Chord.bCmd << 3);
}

FString Encode(const TArray<FInputChord>& Keys)
{
    TArray<FString> Parts;
    for (const auto& Key : Keys)
        Parts.Add(Key.Key.IsValid() ? FString::Printf(TEXT("%s:%d"), *Key.Key.GetFName().ToString(), ModifierMask(Key)) : TEXT("-"));
    return Parts.IsEmpty() ? FString(TEXT("-")) : FString::Join(Parts, TEXT(","));
}

bool Decode(const FString& Value, bool bAxis, TArray<FInputChord>& Keys)
{
    TArray<FString> Slots;
    Value.ParseIntoArray(Slots, TEXT(","), false);
    if (Slots.IsEmpty()) return false;
    for (const FString& Slot : Slots)
    {
        if (Slot == TEXT("-")) { Keys.Add(FInputChord()); continue; }
        FString Name, Bits;
        int32 Mask = 0;
        if (!Slot.Split(TEXT(":"), &Name, &Bits) || !LexTryParseString(Mask, *Bits) ||
            Mask < 0 || Mask > 15 || Bits != FString::FromInt(Mask) || (bAxis && Mask)) return false;
        const FKey Key{FName(*Name)};
        if (!IsDigitalKey(Key)) return false;
        const FInputChord Chord(Key, (Mask & 1) != 0, (Mask & 2) != 0, (Mask & 4) != 0, (Mask & 8) != 0);
        if (Keys.Contains(Chord)) return false;
        Keys.Add(Chord);
    }
    while (!Keys.IsEmpty() && !Keys.Last().Key.IsValid()) Keys.Pop(EAllowShrinking::No);
    return true;
}

FString Describe(const TArray<FInputChord>& Keys)
{
    TArray<FString> Labels;
    for (const auto& Chord : Keys)
        if (Chord.Key.IsValid()) Labels.Add(ChordLabel(Chord));
    return Labels.IsEmpty() ? FString(TEXT("Unbound")) : FString::Join(Labels, TEXT(" / "));
}

struct FSavedBindings
{
    FLayout Layout = Defaults();
    TSet<FName> AppliedRows;
    TMap<FName, FString> Labels;

    FSavedBindings()
    {
        for (const FControl& Control : Controls)
        {
            FString Value;
            TArray<FInputChord> Keys;
            if (GConfig && GConfig->GetString(Storage, *Control.Id.ToString(), Value, GGameUserSettingsIni) &&
                Decode(Value, !Control.Axis.IsNone(), Keys))
            {
                Layout[Control.Id] = MoveTemp(Keys);
                AppliedRows.Add(Control.Id);
            }
            Labels.Add(Control.Id, Describe(Layout[Control.Id]));
        }
    }
};

FSavedBindings& Store()
{
    static FSavedBindings Saved;
    return Saved;
}

bool Matches(FName Action, const FInputChord& Chord)
{
    const auto* Keys = Current().Find(Action);
    return Chord.Key.IsValid() && Keys && Keys->Contains(Chord);
}
}

TConstArrayView<FControl> Catalog() { return Controls; }

const FLayout& Defaults()
{
    static const FLayout Factory = ReadDefaults();
    return Factory;
}

const FLayout& Current() { return Store().Layout; }

bool IsDigitalKey(const FKey& Key)
{
    return Key.IsValid() && Key != EKeys::AnyKey && !Key.IsAnalog() && !Key.IsTouch() && Key.IsBindableToActions();
}

FInputChord MakeChord(FKey Key, const FModifierKeysState& Modifiers)
{
    return FInputChord(Key, Modifiers.IsShiftDown() && Key != EKeys::LeftShift && Key != EKeys::RightShift,
        Modifiers.IsControlDown() && Key != EKeys::LeftControl && Key != EKeys::RightControl,
        Modifiers.IsAltDown() && Key != EKeys::LeftAlt && Key != EKeys::RightAlt,
        Modifiers.IsCommandDown() && Key != EKeys::LeftCommand && Key != EKeys::RightCommand);
}

bool MatchesAction(FName Action, const FKeyEvent& Event) { return Matches(Action, MakeChord(Event.GetKey(), Event.GetModifierKeys())); }
bool MatchesAction(FName Action, const FPointerEvent& Event)
{
    FKey Key = Event.GetEffectingButton();
    if (!Key.IsValid() && Event.GetWheelDelta() != 0.f) Key = Event.GetWheelDelta() > 0.f ? EKeys::MouseScrollUp : EKeys::MouseScrollDown;
    return Matches(Action, MakeChord(Key, Event.GetModifierKeys()));
}

FString ChordLabel(const FInputChord& Chord, bool bLong)
{
    FString Text = Chord.GetInputText(bLong).ToString();
    // Slate's command formatter omits a modifier when it is itself the bound key.
    if (Chord.Key.IsModifierKey()) Text += Chord.Key.GetDisplayName(bLong).ToString();
    return Text;
}

FString ActionLabel(FName Action)
{
    if (const auto* Label = Store().Labels.Find(Action)) return *Label;
    return TEXT("Unbound");
}

FString AxisLabel(FName Axis, float Scale)
{
    for (const FControl& Control : Controls)
        if (Control.Axis == Axis && Control.Scale == Scale) return ActionLabel(Control.Id);
    return TEXT("Unbound");
}

void ApplyTo(UPlayerInput& Input)
{
    const auto& Saved = Store();
    if (Saved.AppliedRows.IsEmpty()) return;
    for (const FControl& Control : Controls)
    {
        if (!Saved.AppliedRows.Contains(Control.Id)) continue;
        const auto& Keys = Saved.Layout[Control.Id];
        if (Control.Axis.IsNone())
        {
            Input.ActionMappings.RemoveAll([&](const FInputActionKeyMapping& M) { return M.ActionName == Control.Id && IsDigitalKey(M.Key); });
            for (const auto& C : Keys)
                if (C.Key.IsValid()) Input.ActionMappings.AddUnique(FInputActionKeyMapping(Control.Id, C.Key, C.bShift, C.bCtrl, C.bAlt, C.bCmd));
        }
        else
        {
            Input.AxisMappings.RemoveAll([&](const FInputAxisKeyMapping& M) { return M.AxisName == Control.Axis && M.Scale == Control.Scale && IsDigitalKey(M.Key); });
            for (const auto& C : Keys)
                if (C.Key.IsValid()) Input.AxisMappings.AddUnique(FInputAxisKeyMapping(Control.Axis, C.Key, Control.Scale));
        }
    }
    Input.ForceRebuildingKeyMaps(false);
}

void SaveChanges(const FLayout& Original, const FLayout& Draft, UPlayerInput* LocalInput)
{
    auto& Saved = Store();
    bool bChanged = false;
    for (const FControl& Control : Controls)
    {
        const auto& Keys = Draft[Control.Id];
        if (Keys == Original[Control.Id]) continue;
        Saved.Layout[Control.Id] = Keys;
        Saved.Labels.Add(Control.Id, Describe(Keys));
        Saved.AppliedRows.Add(Control.Id); // Includes a restored default in this live input instance.
        if (Keys == Defaults()[Control.Id]) GConfig->RemoveKey(Storage, *Control.Id.ToString(), GGameUserSettingsIni);
        else GConfig->SetString(Storage, *Control.Id.ToString(), *Encode(Keys), GGameUserSettingsIni);
        bChanged = true;
    }
    if (!bChanged) return;
    GConfig->Flush(false, GGameUserSettingsIni);
    if (LocalInput)
    {
        LocalInput->FlushPressedKeys();
        ApplyTo(*LocalInput);
    }
}
}
