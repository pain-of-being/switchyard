#include "RangeWalker.h"

#include "Components/InputComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "RangeGameMode.h"
#include "RangeKeyBindings.h"
#include "RangeMenuMusic.h"
#include "UnrealClient.h"

using A = EPilotAction;

void ARangeWalker::BindPilotAction(UInputComponent* Input, const TCHAR* Name, A Action, bool bRelease)
{
    auto Add = [&](EInputEvent Event)
    {
        FInputActionBinding Binding(FName(Name), Event);
        Binding.ActionDelegate.GetDelegateForManualSet().BindUObject(this, &ARangeWalker::ExecutePilotAction, Action, Event == IE_Pressed);
        Binding.bExecuteWhenPaused = true;
        Input->AddActionBinding(MoveTemp(Binding));
    };
    Add(IE_Pressed);
    if (bRelease) Add(IE_Released);
}

void ARangeWalker::SetupPilotInput(UInputComponent* Input)
{
    struct FControl { const TCHAR* Name; A Action; bool Hold = false; };
    const FControl Common[] = {
        {TEXT("Help"), A::Help}, {TEXT("PauseRange"), A::PauseRange}, {TEXT("Screenshot"), A::Screenshot},
        {TEXT("ToggleHUD"), A::ToggleHUD}, {TEXT("Telemetry"), A::Telemetry}, {TEXT("MechLab"), A::MechLab}
    };
    const FControl Cockpit[] = {
        {TEXT("ThrottleUp"), A::ThrottleUp}, {TEXT("ThrottleDown"), A::ThrottleDown},
        {TEXT("ThrottleReverse"), A::ThrottleReverse}, {TEXT("ThrottleDecay"), A::ThrottleDecay},
        {TEXT("ZoomIn"), A::ZoomIn}, {TEXT("ZoomOut"), A::ZoomOut}, {TEXT("ZoomReset"), A::ZoomReset},
        {TEXT("ZoomLevel1"),A::ZoomLevel1}, {TEXT("ZoomLevel2"),A::ZoomLevel2}, {TEXT("ZoomMax"),A::ZoomMax},
        {TEXT("ToggleZoom1"),A::ToggleZoom1}, {TEXT("ToggleZoom2"),A::ToggleZoom2}, {TEXT("ToggleZoomMax"),A::ToggleZoomMax},
        {TEXT("CoolShot"),A::Slot1}, {TEXT("LaunchUAV"),A::Slot2}, {TEXT("ArtilleryStrike"),A::Slot3}, {TEXT("AirStrike"),A::Slot4},
        {TEXT("Power"), A::Power}, {TEXT("Override"), A::Override},
        {TEXT("ThermalVision"), A::ThermalVision}, {TEXT("NightVision"), A::NightVision}, {TEXT("AdvancedZoom"), A::AdvancedZoom},
        {TEXT("CockpitLamp"), A::CockpitLamp}, {TEXT("CockpitItem"), A::CockpitItem},
        {TEXT("Jets"), A::Jets,true}, {TEXT("Masc"), A::Masc,true}, {TEXT("ECM"), A::ECM}, {TEXT("Stealth"), A::Stealth},
        {TEXT("AMS"), A::AMS}, {TEXT("Eject"), A::Eject}, {TEXT("Slot1"), A::Slot1}, {TEXT("Slot2"), A::Slot2},
        {TEXT("Slot3"), A::Slot3}, {TEXT("Slot4"), A::Slot4}, {TEXT("Slot5"), A::Slot5},
        {TEXT("NextContact"), A::NextContact}, {TEXT("PreviousContact"), A::PreviousContact}, {TEXT("ClearContact"), A::ClearContact},
        {TEXT("TargetOverlay"), A::TargetOverlay,true}, {TEXT("FriendlyIcons"), A::FriendlyIcons},
        {TEXT("BattleGrid"), A::BattleGrid}, {TEXT("Scoreboard"), A::Scoreboard,true},
        {TEXT("CombatCamera"), A::CombatCamera}, {TEXT("Spectator"), A::Spectator}, {TEXT("EquipmentDrill"), A::EquipmentDrill}
    };
    const FControl Page[] = {
        {TEXT("BattleGrid"), A::BattleGrid}, {TEXT("GridInfo"), A::GridInfo},
        {TEXT("ArtCloser"), A::ArtCloser}, {TEXT("ArtFarther"), A::ArtFarther}
    };
    const FControl Observer[] = {
        {TEXT("Spectator"), A::Spectator}, {TEXT("SpectatorHud"), A::SpectatorHud},
        {TEXT("SpectateUp"), A::SpectateUp,true}, {TEXT("SpectateDown"), A::SpectateDown,true},
        {TEXT("SpectateCursor"), A::SpectateCursor}, {TEXT("SpectateOrbit"), A::SpectateOrbit},
        {TEXT("SpectateExit"), A::SpectateExit}, {TEXT("SpectateBoost"), A::SpectateBoost,true},
        {TEXT("ArtCloser"), A::ArtCloser}, {TEXT("ArtFarther"), A::ArtFarther}
    };
    auto* PC = CastChecked<APlayerController>(GetController());
    // Older Input.ini files can still carry the former default alongside a custom orbit key.
    if (PC->IsLocalController() && PC->PlayerInput)
    {
        PC->PlayerInput->RemoveActionMapping(FInputActionKeyMapping(TEXT("SpectateOrbit"), EKeys::C));
        RangeKeyBindings::ApplyTo(*PC->PlayerInput);
    }
    // Camera and modal controls live above the pawn. A reused physical key has exactly one receiver.
    PageInput = NewObject<UInputComponent>(PC, TEXT("RangePageInput"));
    ObserverInput = NewObject<UInputComponent>(PC, TEXT("RangeObserverInput"));
    for (auto* Context : {PageInput.Get(), ObserverInput.Get()})
    {
        Context->bBlockInput = true;
        Context->Priority = Context == PageInput.Get() ? 100 : 60;
        Context->RegisterComponent();
    }
    for (const auto& Entry : Common)
        for (auto* Context : {Input, PageInput.Get(), ObserverInput.Get()})
            BindPilotAction(Context, Entry.Name, Entry.Action, Entry.Hold);
    for (const auto& Entry : Cockpit) BindPilotAction(Input, Entry.Name, Entry.Action, Entry.Hold);
    for (const auto& Entry : Page) BindPilotAction(PageInput, Entry.Name, Entry.Action, Entry.Hold);
    for (const auto& Entry : Observer) BindPilotAction(ObserverInput, Entry.Name, Entry.Action, Entry.Hold);
    ObserverInput->BindAxis(TEXT("Drive"), this, &ARangeWalker::MoveObserverForward);
    ObserverInput->BindAxis(TEXT("Steer"), this, &ARangeWalker::MoveObserverRight);
    ObserverInput->BindAxis(TEXT("AimYaw"), this, &ARangeWalker::ObserverYaw);
    ObserverInput->BindAxis(TEXT("AimPitch"), this, &ARangeWalker::ObserverPitch);
    ObserverInput->BindAction(TEXT("ResetDrill"), IE_Pressed, this, &ARangeWalker::ResetDrill);
    if (PC->IsLocalController())
        if (auto* Music = UGameInstance::GetSubsystem<URangeMenuMusic>(GetGameInstance()))
            Music->SetInMatch(Systems.Page != ERangePage::Hangar);
}

void ARangeWalker::SetSeatObserver(APlayerController* Viewer)
{
    if (SeatObserver.Get() == Viewer) return;
    if (auto* Previous = SeatObserver.Get())
        Previous->PopInputComponent(SeatOpticsInput);
    SetScope(false);
    SeatObserver = Viewer;
    if (!Viewer) return;
    if (!SeatOpticsInput)
    {
        SeatOpticsInput = NewObject<UInputComponent>(this, TEXT("SeatOpticsInput"));
        SeatOpticsInput->BindAction(TEXT("AdvancedZoom"), IE_Pressed, this, &ARangeWalker::ToggleAdvancedZoom);
        SeatOpticsInput->RegisterComponent();
    }
    if (Viewer->PlayerInput) RangeKeyBindings::ApplyTo(*Viewer->PlayerInput);
    Viewer->PushInputComponent(SeatOpticsInput);
}

void ARangeWalker::SetPage(ERangePage Next)
{
    auto* PC = Cast<APlayerController>(GetController());
    if (!PC || !PageInput || Next == Systems.Page) return;
    const auto Previous = Systems.Page;
    const auto IsMenu = [](ERangePage Page)
    {
        return Page == ERangePage::Pause || Page == ERangePage::MechLab || Page == ERangePage::Hangar;
    };
    if (IsMenu(Next))
    {
        if (!ShowMenu(*PC, Next)) return;
        if (Next == ERangePage::MechLab) PageBeforeLab = Previous;
    }
    else if (IsMenu(Previous)) HideMenu();
    if (Previous == ERangePage::Cockpit)
    {
        ClearPilotInput();
        PC->PushInputComponent(PageInput);
    }
    Systems.Page = Next;
    SyncScopeCapture();
    if (Next == ERangePage::Cockpit) PC->PopInputComponent(PageInput);
    if (IsMenu(Previous) != IsMenu(Next))
    {
        const bool bOpen = IsMenu(Next);
        SetMenuAudioPaused(bOpen);
        PC->SetPause(bOpen);
    }
    if ((Previous == ERangePage::Hangar) != (Next == ERangePage::Hangar))
        if (auto* Music = UGameInstance::GetSubsystem<URangeMenuMusic>(GetGameInstance()))
            Music->SetInMatch(Next != ERangePage::Hangar);
}

void ARangeWalker::ExecutePilotAction(A Action, bool bPressed)
{
    auto* PC = CastChecked<APlayerController>(GetController());
    switch (Action)
    {
    case A::MechLab:
        if (Systems.Page == ERangePage::MechLab) CancelMechLab();
        else if (!Systems.bSpectator && !InArtView() && (Systems.Page == ERangePage::Cockpit || Systems.Page == ERangePage::Pause))
            SetPage(ERangePage::MechLab);
        return;
    case A::Help:
        Systems.HelpPage = 0;
        SetPage(Systems.Page == ERangePage::Controls ? ERangePage::Cockpit : ERangePage::Controls);
        return;
    case A::PauseRange:
        SetPage(Systems.Page == ERangePage::Cockpit ? ERangePage::Pause : ERangePage::Cockpit);
        return;
    case A::Screenshot:
        FScreenshotRequest::RequestScreenshot(false);
        Notice(TEXT("Screenshot requested"));
        return;
    case A::Telemetry: Systems.bTelemetry = !Systems.bTelemetry; return;
    case A::ToggleHUD: Systems.bHud = !Systems.bHud; SyncScopeCapture(); return;
    case A::BattleGrid:
        SetPage(Systems.Page == ERangePage::Grid ? ERangePage::Cockpit : ERangePage::Grid);
        return;
    case A::GridInfo:
        if (Systems.Page == ERangePage::Grid) Systems.bGridInfo = !Systems.bGridInfo;
        return;
    case A::ArtCloser:
    case A::ArtFarther:
    {
        const int32 Direction = Action == A::ArtFarther ? 1 : -1;
        if (Systems.Page == ERangePage::Controls) Systems.HelpPage = (Systems.HelpPage + Direction + 3) % 3;
        else if (Systems.bSpectator) ObserverRadius = FMath::Clamp(ObserverRadius * (Direction > 0 ? 1.2f : .83f), 800.f, 8000.f);
        return;
    }
    case A::Scoreboard: Systems.bScoreboard = bPressed; return;
    case A::NextContact: CycleContact(1); return;
    case A::PreviousContact: CycleContact(-1); return;
    case A::ClearContact: ClearContact(); return;
    case A::TargetOverlay: Systems.bTargetOverlay = bPressed; return;
    case A::FriendlyIcons: Systems.bFriendlyIcons = !Systems.bFriendlyIcons; return;
    case A::Spectator: case A::SpectateExit:
        if (Systems.Power == ERangePower::Ejected) Notice(FString::Printf(TEXT("Pilot ejected   /   %s to redeploy"), *RangeKeyBindings::ActionLabel(TEXT("ResetDrill"))));
        else SetSpectator(!Systems.bSpectator);
        return;
    case A::SpectatorHud: Systems.bSpectatorHud = !Systems.bSpectatorHud; return;
    case A::SpectateUp: bObserverRising = bPressed; return;
    case A::SpectateDown: bObserverFalling = bPressed; return;
    case A::SpectateBoost: bObserverBoost = bPressed; return;
    case A::SpectateCursor: PC->bShowMouseCursor = !PC->bShowMouseCursor; return;
    case A::SpectateOrbit: Systems.bOrbit = !Systems.bOrbit; return;
    case A::CombatCamera: Systems.bThirdPerson = !Systems.bThirdPerson; SetScope(false); return;
    case A::EquipmentDrill:
        Systems.bRig = !Systems.bRig;
        ResetDrill();
        Notice(Systems.bRig ? TEXT("Equipment drill fitted   /   hostile lock simulator online") : TEXT("Canyon loadout restored"));
        return;
    case A::Eject:
        Systems.Power = ERangePower::Ejected;
        Systems.PowerSecondsLeft = 0.f;
        SetOptic(ERangeOptic::Day);
        SetScope(false);
        FullStop();
        SetSpectator(true);
        Notice(FString::Printf(TEXT("Pilot ejected   /   %s to redeploy"), *RangeKeyBindings::ActionLabel(TEXT("ResetDrill"))));
        return;
    case A::Power:
        Systems.TogglePower();
        if (Systems.Power == ERangePower::Stopping || Systems.Power == ERangePower::Offline)
        {
            ClearPilotInput();
            SetOptic(ERangeOptic::Day);
            SetScope(false);
            Systems.bLamp = Systems.bStealth = false;
            CockpitLight->SetVisibility(false);
            ClearContact();
            FullStop();
        }
        return;
    case A::Override:
        bHeatOverride = !bHeatOverride;
        bAnnouncedOverrideDamage = false;
        if (bHeatOverride) Arsenal.Shutdown = false;
        Notice(bHeatOverride ? TEXT("Shutdown override armed") : TEXT("Heat protection enabled"));
        return;
    case A::CockpitItem: Systems.bItem = !Systems.bItem; return;
    case A::ThrottleDecay:
        bThrottleDecay = !bThrottleDecay;
        Notice(bThrottleDecay ? TEXT("Throttle decay on") : TEXT("Throttle decay off"));
        return;
    default: break;
    }
    if (!bPressed)
    {
        if (Action == A::Jets) Systems.bJets = false;
        if (Action == A::Masc) Systems.bMasc = false;
        return;
    }
    if (!ReactorOnline()) { Notice(TEXT("Reactor offline")); return; }
    switch (Action)
    {
    case A::Jets:
        if (!HasJumpJets()) { Notice(TEXT("No jump jets installed")); return; }
        if (IsStartupMovementLocked()) { Notice(TEXT("Startup in progress")); return; }
        Systems.bJets = Systems.Fuel >= .12f;
        if (!Systems.bJets) Notice(TEXT("Jump jet fuel low"));
        return;
    case A::ThrottleUp: case A::ThrottleDown: case A::ThrottleReverse:
        if (Action == A::ThrottleReverse) Throttle = FMath::IsNearlyZero(Throttle) ? -1.f : -Throttle;
        else Throttle = FMath::Clamp(Throttle + (Action == A::ThrottleUp ? .1f : -.1f), -1.f, 1.f);
        bThrottlePreset = true;
        bWaitForThrottleRelease = false;
        return;
    case A::AdvancedZoom: ToggleAdvancedZoom(); return;
    case A::ZoomIn: SetZoomIndex(ZoomIndex + 1); return;
    case A::ZoomOut: SetZoomIndex(ZoomIndex - 1); return;
    case A::ZoomReset: SetZoomIndex(0); return;
    case A::ZoomLevel1: SetZoomIndex(1); return;
    case A::ZoomLevel2: case A::ZoomMax: SetZoomIndex(2); return;
    case A::ToggleZoom1: SetZoomIndex(ZoomIndex == 1 ? 0 : 1); return;
    case A::ToggleZoom2: case A::ToggleZoomMax: SetZoomIndex(ZoomIndex == 2 ? 0 : 2); return;
    case A::ThermalVision: SetOptic(Systems.Optic == ERangeOptic::Thermal ? ERangeOptic::Day : ERangeOptic::Thermal); return;
    case A::NightVision: SetOptic(Systems.Optic == ERangeOptic::Night ? ERangeOptic::Day : ERangeOptic::Night); return;
    case A::AMS:
        if (!CanUseMissileDefense()) Notice(TEXT("AMS unavailable"));
        else
        {
            Systems.bAMS = !Systems.bAMS;
            Notice(Systems.bAMS ? TEXT("AMS armed") : TEXT("AMS inhibited"));
        }
        return;
    case A::CockpitLamp:
        Systems.bLamp = !Systems.bLamp;
        CockpitLight->SetVisibility(Systems.bLamp);
        return;
    default: break;
    }
    if (!Systems.bRig) { Notice(FString::Printf(TEXT("Not fitted to the canyon loadout   /   %s equipment drill"), *RangeKeyBindings::ActionLabel(TEXT("EquipmentDrill")))); return; }
    switch (Action)
    {
    case A::Masc: Systems.bMasc = true; break;
    case A::ECM:
        Systems.bCounter = !Systems.bCounter;
        if (Systems.bCounter) Systems.bStealth = false;
        Notice(Systems.bCounter ? TEXT("ECM counter   /   enemy jammer suppressed") : TEXT("ECM disrupt   /   enemy acquisition delayed"));
        break;
    case A::Stealth:
        Systems.bStealth = !Systems.bStealth;
        if (Systems.bStealth) Systems.bCounter = false;
        Notice(Systems.bStealth ? TEXT("Stealth armor active") : TEXT("Stealth armor offline"));
        break;
    case A::Slot1: case A::Slot2: case A::Slot3: case A::Slot4: case A::Slot5:
        UseConsumable(static_cast<int32>(Action) - static_cast<int32>(A::Slot1));
        break;
    default: break;
    }
}
