#include "RangeWalker.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "RangeMechInventory.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/PackageName.h"
#include "RangeHangar.h"
#include "RangeHangarGroups.h"
#include "RangeHangarViewport.h"
#include "RangeMechLab.h"
#include "RangeLargePulseStudy.h"
#include "RangePauseMenu.h"
#include "RangePauseScene.h"

namespace
{
FName RangePackage(const UWorld& World)
{
    return FName(*UWorld::RemovePIEPrefix(World.GetPackage()->GetName()));
}

bool UsesTransientFit()
{
    return FParse::Param(FCommandLine::Get(), TEXT("RangeWeaponShowcase")) ||
        FParse::Param(FCommandLine::Get(), TEXT("RangeScaleSmoke"));
}
}

void ARangeWalker::LoadPilotFit()
{
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeWeaponShowcase")))
    {
        SetPilotChassis(Arsenal.GetLoadout());
        return;
    }
    auto Inventory = RangeMechInventory::Load();
    static bool RequestedStockAtStartup = false;
    FString RequestedId;
    if (!RequestedStockAtStartup && FParse::Value(FCommandLine::Get(), TEXT("PilotChassis="), RequestedId))
    {
        RequestedStockAtStartup = true;
        const FName Id(*RequestedId);
        const auto* Bay = Inventory.Owned.FindByPredicate([Id](const auto& Mech) { return Mech.ChassisId == Id; });
        if (Bay && RangeMechInventory::SelectOwned(Bay->Id)) Inventory = RangeMechInventory::Load();
        else UE_LOG(LogTemp, Warning, TEXT("Requested pilot chassis unavailable: %s"), *RequestedId);
    }
    static bool RequestedVictorAtStartup = false;
    if (!RequestedVictorAtStartup && FParse::Param(FCommandLine::Get(), TEXT("DragonSlayer")))
    {
        RequestedVictorAtStartup = true;
        if (!Inventory.Active().Fit.IsDragonSlayer())
        {
            const auto* Owned = Inventory.Owned.FindByPredicate([](const auto& Mech) { return Mech.Fit.IsDragonSlayer(); });
            if (Owned && RangeMechInventory::SelectOwned(Owned->Id)) Inventory = RangeMechInventory::Load();
            else UE_LOG(LogTemp, Warning, TEXT("Dragon Slayer unavailable. Import its local client assets to select VTR-DS."));
        }
    }
    // Earlier releases allowed over-tonnage builds. Fly the chassis' starter fit until its saved design is refitted.
    const auto& OwnedFit = Inventory.Active().Fit;
    const auto* ActiveChassis = RangeMechInventory::FindChassis(OwnedFit);
    const bool bAvailable = OwnedFit.IsDeployable() && RangeLargePulseStudy::CanPresent(OwnedFit);
    const auto& FlyingFit = !bAvailable && ActiveChassis ? ActiveChassis->StockFit : OwnedFit;
    if ((Inventory.bHasEquippedFit || !RangeMechInventory::UsesReferenceFits()) &&
        FlyingFit.IsDeployable() && SetPilotChassis(FlyingFit) && Arsenal.SetLoadout(FlyingFit))
    {
        RearmMissileDefense();
        if (HasActorBegunPlay()) RefreshFittedWeapons();
    }
    else
    {
        SetPilotChassis(Arsenal.GetLoadout());
    }
    bool bSavedGroups;
    const auto Groups = RangeMechInventory::LoadGroups(Inventory.ActiveId, Arsenal.GetLoadout(), &bSavedGroups);
    if (bSavedGroups) Arsenal.Groups = Groups;
}

void ARangeWalker::RestoreOwnedWeaponGroups(int32 OwnedId)
{
    Arsenal.Groups = RangeMechInventory::LoadGroups(OwnedId, Arsenal.GetLoadout());
}

void ARangeWalker::SavePilotWeaponGroups() const
{
    if (UsesTransientFit() || bBattleLoaner) return;
    const auto Inventory = RangeMechInventory::Load();
    // A temporary stock deployment must not replace the groups stored with an overweight legacy design.
    if (Inventory.Active().Fit.IsDeployable() && RangeLargePulseStudy::CanPresent(Inventory.Active().Fit)) RangeMechInventory::SaveGroups(Inventory.ActiveId, Arsenal.GetLoadout(), Arsenal.Groups);
}

bool ARangeWalker::ShowMenu(APlayerController& PC, ERangePage Page)
{
    UGameViewportClient* View = GetWorld()->GetGameViewport();
    if (!View || !PC.IsLocalController()) return false;
    HideMenu();
    bCursorBeforeMenu = PC.bShowMouseCursor;
    TSharedPtr<SWidget> Widget;
    if (Page == ERangePage::Pause)
    {
        PauseMenu = SNew(SRangePauseMenu)
            .Pilot(this)
            .CanRefit(!Systems.bSpectator && !InArtView())
            .OnResume_UObject(this, &ARangeWalker::SetPage, ERangePage::Cockpit)
            .OnMechLab_UObject(this, &ARangeWalker::ExecutePilotAction, EPilotAction::MechLab, true)
            .OnQuitMatch_UObject(this, &ARangeWalker::QuitTraining)
            .OnExitGame_UObject(this, &ARangeWalker::ExitFromPause);
        RangePauseScene::SetEnabled(*this, true);
        Widget = PauseMenu;
    }
    else
    {
        bUseSelectedMapOnApply = Page == ERangePage::Hangar;
        const auto Scene = SNew(SRangeHangarViewport).Loadout(Arsenal.GetLoadout());
        MechLab = SNew(SRangeMechLab)
            .WorldContext(this)
            .Loadout(Arsenal.GetLoadout())
            .OnDraftChanged(FOnRangeDraftChanged::CreateSP(Scene, &SRangeHangarViewport::SetLoadout))
            .OnApply_UObject(this, &ARangeWalker::ApplyMechLab)
            .OnCancel_UObject(this, &ARangeWalker::CancelMechLab);
        Hangar = SNew(SRangeHangar)
            .Pilot(this)
            .Loadout(Arsenal.GetLoadout())
            .Scene(Scene)
            .LoadoutPage(MechLab)
            .GroupsPage(SNew(SRangeHangarGroups).Pilot(TWeakObjectPtr<ARangeWalker>(this)))
            .StartInLab(Page == ERangePage::MechLab)
            .InitialMap(RangePackage(*GetWorld()))
            .OnDeploy_UObject(this, &ARangeWalker::DeployFromHangar)
            .OnCancel_UObject(this, &ARangeWalker::CancelMechLab);
        Widget = Hangar;
        bWorldRenderingDisabledBeforeHangar = View->bDisableWorldRendering;
        View->bDisableWorldRendering = true;
    }
    View->AddViewportWidgetContent(Widget.ToSharedRef(), 50);
    FInputModeUIOnly Input;
    Input.SetWidgetToFocus(Widget);
    Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    PC.SetInputMode(Input);
    PC.bShowMouseCursor = true;
    return true;
}

bool ARangeWalker::SetMenuVisibleForBenchmark(bool bVisible)
{
    auto* View = GetWorld()->GetGameViewport();
    auto* PC = Cast<APlayerController>(GetController());
    TSharedPtr<SWidget> Menu = Hangar;
    if (!Menu) Menu = PauseMenu;
    if (!View || !PC || !Menu) return false;

    // Keep the live Graphics page and its draft on the viewport while the flythrough owns the camera.
    Menu->SetVisibility(bVisible ? EVisibility::Visible : EVisibility::Collapsed);
    if (PauseMenu) RangePauseScene::SetEnabled(*this, bVisible);
    if (bVisible)
    {
        View->bDisableWorldRendering = bWorldRenderingDisabledBeforeBenchmark;
        FInputModeUIOnly Input;
        Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        PC->SetInputMode(Input);
    }
    else
    {
        bWorldRenderingDisabledBeforeBenchmark = View->bDisableWorldRendering;
        View->bDisableWorldRendering = false;
        PC->SetInputMode(FInputModeGameOnly());
    }
    PC->bShowMouseCursor = bVisible;
    PC->FlushPressedKeys();
    // The flythrough hides the HUD after this call and restores it before the next one.
    bBenchmarkCamera = !bVisible;
    SyncScopeCapture();
    return true;
}

TSharedPtr<SRangeMechLab> ARangeWalker::GetMechLab() const
{
    return Hangar && Hangar->GetPage() == EHangarPage::Loadout ? MechLab : nullptr;
}

void ARangeWalker::OpenHangarHome()
{
    if (Systems.Page == ERangePage::Hangar && Hangar)
        Hangar->SetPage(EHangarPage::Home);
    else
        SetPage(ERangePage::Hangar);
}

void ARangeWalker::QuitTraining()
{
    const auto Map = RangePackage(*GetWorld());
    SetPage(ERangePage::Cockpit);
    UGameplayStatics::OpenLevel(this, Map, true, TEXT("Hangar"));
}

void ARangeWalker::ExitFromPause()
{
    UKismetSystemLibrary::QuitGame(this, Cast<APlayerController>(GetController()), EQuitPreference::Quit, false);
}

bool ARangeWalker::PrepareSelectedBattleFit()
{
    if (!Hangar) return false;
    const auto& Fit = Hangar->GetSelectedFit();
    if (!Fit.IsDeployable() || !RangeLargePulseStudy::CanPresent(Fit) || (MechLab && MechLab->HasPendingChanges()))
    {
        Hangar->SetPage(EHangarPage::Loadout);
        return false;
    }
    const auto Inventory = RangeMechInventory::Load();
    return (Hangar->GetSelectedMechId() == Inventory.ActiveId && Inventory.bHasEquippedFit) || EquipHangarFit(Fit);
}

void ARangeWalker::DeployFromHangar()
{
    if (!Hangar) return;
    bUseSelectedMapOnApply = true;
    if (MechLab && (MechLab->HasPendingChanges() || !MechLab->GetDraft().IsDeployable()))
    {
        Hangar->SetPage(EHangarPage::Loadout);
        MechLab->PromptToApply();
        return;
    }
    if (Hangar->GetSelectedMechId() != RangeMechInventory::Load().ActiveId && !EquipHangarFit(Hangar->GetSelectedFit())) return;
    if (Damage.IsMechDestroyed() || Systems.Power == ERangePower::Ejected)
    {
        Arsenal.Rearm();
        FullStop();
        Speed = 0.f;
        RestorePilotChassis();
    }
    EnterTrainingRange(Hangar->GetSelectedMapPackage());
}

void ARangeWalker::EnterTrainingRange(FName Destination)
{
    const bool bTravel = !Destination.IsNone() && Destination != RangePackage(*GetWorld());
    if (bTravel && !FPackageName::DoesPackageExist(Destination.ToString())) return;
    if (!Destination.IsNone()) bEnteredWaterThisDrop = false;
    SetPage(ERangePage::Cockpit);
    if (bTravel) UGameplayStatics::OpenLevel(this, Destination, true, TEXT("Deploy"));
}

void ARangeWalker::HideMenu()
{
    if (!Hangar && !PauseMenu) return;
    if (auto* View = GetWorld()->GetGameViewport())
    {
        if (PauseMenu) View->RemoveViewportWidgetContent(PauseMenu.ToSharedRef());
        if (Hangar)
        {
            View->RemoveViewportWidgetContent(Hangar.ToSharedRef());
            View->bDisableWorldRendering = bWorldRenderingDisabledBeforeHangar;
        }
    }
    if (PauseMenu) RangePauseScene::SetEnabled(*this, false);
    PauseMenu.Reset();
    Hangar.Reset();
    MechLab.Reset();
    if (auto* PC = Cast<APlayerController>(GetController()))
    {
        PC->bShowMouseCursor = bCursorBeforeMenu;
        PC->SetInputMode(FInputModeGameOnly());
        PC->FlushPressedKeys();
    }
}

bool ARangeWalker::EquipHangarFit(const Armory::FLoadout& Fit)
{
    if (!Hangar || !Fit.IsDeployable() || !RangeLargePulseStudy::CanPresent(Fit)) return false;
    const int32 OwnedId = Hangar->GetSelectedMechId();
    const bool bChangedMech = OwnedId != RangeMechInventory::Load().ActiveId;
    const auto Previous = Arsenal.GetLoadout();
    if (!SetPilotChassis(Fit)) return false;
    if (!UsesTransientFit() && !RangeMechInventory::EquipFit(OwnedId, Fit))
    {
        SetPilotChassis(Previous);
        return false;
    }
    if (!Arsenal.SetLoadout(Fit)) return false;
    if (bChangedMech || Damage.IsMechDestroyed() || Systems.Power == ERangePower::Ejected)
    {
        bEnteredWaterThisDrop = false;
        if (bChangedMech) RestoreOwnedWeaponGroups(OwnedId);
        FullStop();
        Speed = 0.f;
        RestorePilotChassis();
    }
    else
    {
        for (const auto Region : MechChassis::AllRegions)
            if (Damage.IsDisabled(Region)) Arsenal.LoseSection(Region);
        RearmMissileDefense();
    }
    RefreshFittedWeapons();
    return true;
}

void ARangeWalker::ApplyMechLab(const Armory::FLoadout& Fit)
{
    if (!MechLab || !EquipHangarFit(Fit)) return;
    EnterTrainingRange(bUseSelectedMapOnApply ? Hangar->GetSelectedMapPackage() : NAME_None);
    Notice(TEXT("Mech refitted and rearmed"));
}

void ARangeWalker::CancelMechLab()
{
    SetPage(Systems.Page == ERangePage::Hangar ? ERangePage::Cockpit : PageBeforeLab);
}

void ARangeWalker::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    HideMenu();
    Super::EndPlay(EndPlayReason);
}
