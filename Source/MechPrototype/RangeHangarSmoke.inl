#include "RangeHangarSmoke.h"
#include "RangeCanyonBattle.h"
#include "ActiveSound.h"
#include "AudioThread.h"
#include "RangeMaps.h"
#include "RangeMenuMusic.h"
#include "RangeMechInventory.h"
#include "RangePilotProfile.h"
#include "Misc/ConfigCacheIni.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"

namespace
{
bool HasBayTestFit(const Armory::FLoadout& Fit, bool bEdited)
{
    return Fit.IsValid() && Fit.WeaponCount() == (bEdited ? 8 : 9) &&
        (bEdited ? Fit.WeaponAt(0) == nullptr : Armory::SameId(Fit.ItemIdAt(0), Armory::ERLargeLaser.Id));
}

bool ClickHangarItem(const TSharedPtr<SRangeHangar>& Hangar, const TCHAR* Tag, FName ScrollTag)
{
    const auto Item = FindLabControl(Hangar, FName(Tag));
    const auto Scroll = StaticCastSharedPtr<SScrollBox>(FindLabControl(Hangar, ScrollTag));
    if (!Item || !Scroll) return false;
    const FVector2D Center = Item->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(.5, .5));
    if (!Scroll->GetCachedGeometry().IsUnderLocation(Center))
    {
        Scroll->ScrollDescendantIntoView(Item, false);
        return false;
    }
    return UseLabPointer(Hangar, Tag);
}

bool ClickHangarChassis(const TSharedPtr<SRangeHangar>& Hangar, FName Family)
{
    return ClickHangarItem(Hangar, *(TEXT("Hangar.Chassis.") + Family.ToString()), TEXT("Hangar.ChassisScroll"));
}

bool HasBayTestGroup(const TimberWolf::FGroupSetup& Groups, bool bEdited)
{
    const bool Default = TimberWolf::FGroupSetup::ForLoadout(Armory::TimberWolfStock).Has(1, 6);
    return Groups.Has(1, 6) == (Default != bEdited);
}

bool HasVictorRefit(const Armory::FLoadout& Fit)
{
    return Fit.IsDragonSlayer() && Fit.IsValid() && Fit.WeaponCount() == 6 &&
        Armory::SameId(Fit.ItemIdAt(0), Armory::ISMediumPulseLaser.Id) &&
        Armory::SameId(Fit.ItemIdAt(7), Armory::ISSRM6.Id) &&
        Fit.AmmoBins(ERegion::LeftLeg, Armory::EAmmo::Gauss) == 1 && Fit.AMSMount() == 11;
}

bool ShowsVictorRefit(const UTimberWolfMeshComponent* Skin)
{
    if (!Skin) return false;
    const int32 Laser = Skin->GetBoneIndex(TEXT("VTR_Lab0_Laser"));
    const int32 PPC = Skin->GetBoneIndex(TEXT("VTR_Lab0_PPC"));
    const int32 Launcher = Skin->GetBoneIndex(TEXT("VTR_Lab7_SRM"));
    const int32 AMS = Skin->GetBoneIndex(TEXT("VTR_Lab11_AMS"));
    return AMS != INDEX_NONE && Skin->IsBoneDrawn(AMS) && Laser != INDEX_NONE && Skin->IsBoneDrawn(Laser) && PPC != INDEX_NONE && !Skin->IsBoneDrawn(PPC) &&
        Launcher != INDEX_NONE && Skin->IsBoneDrawn(Launcher);
}

bool HasCockpitGroupEdits(const TimberWolf::FGroupSetup& Groups)
{
    const auto Stock = TimberWolf::FGroupSetup::ForLoadout(Armory::TimberWolfStock);
    return Groups.Has(1, 1) != Stock.Has(1, 1) && Groups.IsChained(1);
}

int32 FirstExtraBay()
{
    return RangeMechInventory::Catalog().Num() + 1;
}

FString StoredCallName(int32 Id)
{
    const auto Bays = RangeMechInventory::Load();
    const auto* Bay = Bays.Find(Id);
    return Bay ? Bay->CallName : FString(TEXT("<no such bay>"));
}

bool HasIndependentBays(int32 ActiveId, int32 ExtraTimbers, bool bFirstEdited)
{
    const auto Bays = RangeMechInventory::Load();
    const auto Catalog = RangeMechInventory::Catalog();
    if (Bays.ActiveId != ActiveId || Bays.Owned.Num() != Catalog.Num() + ExtraTimbers) return false;
    for (int32 I = 0; I < Catalog.Num(); ++I)
    {
        const auto* Bay = Bays.Find(I + 1);
        if (!Bay || Bay->ChassisId != Catalog[I].Id) return false;
        const auto Default = Armory::DefaultBayFit(Catalog[I].StockFit);
        for (const ERegion Region : MechChassis::AllRegions)
            if (Armory::SectionDiffers(Bay->Fit, Default, Region)) return false;
    }
    for (int32 I = 0; I < ExtraTimbers; ++I)
    {
        const auto* Bay = Bays.Find(FirstExtraBay() + I);
        const bool bEdited = bFirstEdited && I == 0;
        if (!Bay || Bay->ChassisId != TEXT("TimberWolf") || !HasBayTestFit(Bay->Fit, bEdited) ||
            !HasBayTestGroup(RangeMechInventory::LoadGroups(Bay->Id, Bay->Fit), bEdited)) return false;
    }
    return true;
}

// This opt-in check reads an externally seeded V1 pilot. Bay 42's chassis is uninstalled.
bool HasMigratedBays(bool bAdded)
{
    const auto Bays = RangeMechInventory::Load();
    const auto Catalog = RangeMechInventory::Catalog();
    const FString& File = RangePilotProfile::InventoryIni();
    constexpr TCHAR InventorySection[] = TEXT("Switchyard.MechBay.Inventory");
    int32 StoredActive = 0;
    FString MissingGroups, Retired;
    TArray<FString> Rows;
    GConfig->GetArray(InventorySection, TEXT("Owned"), Rows, File);
    const auto* Edited = Bays.Find(7);
    if (!GConfig->GetInt(InventorySection, TEXT("ActiveId"), StoredActive, File) || (StoredActive != 7 && StoredActive != 42) ||
        Bays.ActiveId != (StoredActive == 7 ? 7 : 1) || !Edited || !HasBayTestFit(Edited->Fit, true) ||
        !Bays.Find(1) || Bays.Find(42) || Bays.Owned.Num() != Catalog.Num() + 1 + static_cast<int32>(bAdded) ||
        Rows.Num() != Bays.Owned.Num() || !Rows.Contains(TEXT("7:TimberWolf")) || !Rows.Contains(TEXT("42:AbsentChassis")) ||
        GConfig->GetString(InventorySection, TEXT("Balance"), Retired, File) ||
        !GConfig->GetString(TEXT("Switchyard.MechBay.Fit.42"), TEXT("WeaponGroups"), MissingGroups, File) || MissingGroups != TEXT("12,-"))
        return false;
    const auto Groups = RangeMechInventory::LoadGroups(7, Edited->Fit);
    if (!Groups.IsChained(5) || !Groups.Has(1, 6)) return false;
    for (int32 I = 1; I < Catalog.Num(); ++I)
    {
        const auto* Factory = Bays.Find(42 + I);
        if (!Factory || Factory->ChassisId != Catalog[I].Id) return false;
    }
    const auto* Extra = Bays.Find(42 + Catalog.Num());
    return !bAdded || (Extra && HasBayTestFit(Extra->Fit, false));
}

// Use the live viewport to reacquire the pilot every tick. No game-world or widget references span travel.
class FHangarInventorySmoke
{
public:
    FHangarInventorySmoke(FName InDestination, bool bReload) : Destination(InDestination)
    {
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeMenuMusic"))) { ScriptMenuMusic(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeInventoryMigration")))
        {
            Step(TEXT("legacy active choice, fitted equipment, groups and unavailable bay IDs survive reconciliation"), [bReload](ARangeWalker&)
            {
                return HasMigratedBays(bReload);
            });
            if (!bReload)
            {
                Button(TEXT("SELECT MECH"));
                Click(TEXT("Hangar.Catalog"));
                Step(TEXT("browse the Timber Wolf chassis"), [](ARangeWalker& Pilot) { return ClickHangarChassis(Pilot.GetHangar(), TEXT("Timber Wolf")); });
                Click(TEXT("Hangar.Add.TimberWolf"));
                Step(TEXT("a fresh copy uses the next available ID and preserves the migrated pilot"), [](ARangeWalker& Pilot)
                {
                    return Pilot.GetHangar() && Pilot.GetHangar()->GetSelectedMechId() == 42 + RangeMechInventory::Catalog().Num() &&
                        HasMigratedBays(true);
                });
            }
            return;
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeDragonSlayerBay")))
        {
            const auto Bays = RangeMechInventory::Load();
            const auto* Victor = Bays.Owned.FindByPredicate([](const auto& Bay) { return Bay.Fit.IsDragonSlayer(); });
            const int32 VictorId = Victor ? Victor->Id : 0;
            if (bReload)
            {
                Step(TEXT("a fresh process equips the Victor refit saved by its bay"), [VictorId](ARangeWalker& Pilot)
                {
                    return Pilot.GetHangar() && Pilot.GetHangar()->GetSelectedMechId() == VictorId &&
                        HasVictorRefit(Pilot.GetArsenal().GetLoadout()) && ShowsVictorRefit(Pilot.GetChassisMesh());
                });
                Button(TEXT("LOADOUT"));
                Button(TEXT("Restore starter fit"));
                Step(TEXT("restore uses the Victor factory loadout"), [](ARangeWalker& Pilot)
                {
                    const auto Lab = Pilot.GetMechLab();
                    return Lab && Lab->HasPendingChanges() && Lab->GetDraft().WeaponCount() == 5 &&
                        Armory::SameId(Lab->GetDraft().ItemIdAt(0), Armory::PPC.Id) &&
                        !Lab->GetDraft().WeaponAt(7) && !Lab->GetDraft().AmmoBins(ERegion::LeftLeg, Armory::EAmmo::Gauss);
                });
                Button(TEXT("Cancel"));
                Step(TEXT("cancel keeps the equipped Victor refit"), [](ARangeWalker& Pilot)
                {
                    return !Pilot.GetHangar() && HasVictorRefit(Pilot.GetArsenal().GetLoadout()) &&
                        HasVictorRefit(RangeMechInventory::Load().Active().Fit);
                });
                Step(TEXT("press L in the Victor cockpit"), [](ARangeWalker& Pilot)
                {
                    auto* PC = Cast<APlayerController>(Pilot.GetController());
                    if (!PC) return false;
                    PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::L, IE_Pressed, 1.f));
                    PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::L, IE_Released, 0.f));
                    return true;
                });
                Step(TEXT("the cockpit opens the saved Victor in Loadout"), [](ARangeWalker& Pilot)
                {
                    const auto Lab = Pilot.GetMechLab();
                    return Lab && HasVictorRefit(Lab->GetDraft()) && !Lab->HasPendingChanges();
                });
                Button(TEXT("Cancel"));
                OpenBays();
                ClickBay(1);
                Button(TEXT("TESTING GROUNDS"));
                Step(TEXT("the original Timber Wolf redeploys with its own rig, armor and nine guns"), [](ARangeWalker& Pilot)
                {
                    return !Pilot.GetHangar() && !Pilot.IsDragonSlayer() && MatchesInstalledCockpit(Pilot) &&
                        Pilot.HasRangeArt() && HasBayTestFit(Pilot.GetArsenal().GetLoadout(), false) &&
                        Pilot.GetDamageModel().GetHealth(ERegion::Hull).RearArmor == 18.;
                });
                return;
            }
            OpenBays();
            Step(TEXT("every installed chassis is already available once in a fresh pilot's bays"), [](ARangeWalker& Pilot)
            {
                return Pilot.GetHangar().IsValid() && HasIndependentBays(1, 0, false);
            });
            ClickBay(VictorId);
            Step(TEXT("selected Victor belongs to the pilot and the original Timber Wolf is still equipped"), [](ARangeWalker& Pilot)
            {
                const auto Inventory = RangeMechInventory::Load();
                const auto* Copy = Inventory.Find(Pilot.GetHangar()->GetSelectedMechId());
                return Copy && Copy->Fit.IsDragonSlayer() && !Pilot.IsDragonSlayer();
            });
            Button(TEXT("LOADOUT"));
            Click(TEXT("Lab.Socket.LeftArm.0"));
            Step(TEXT("the Victor warehouse offers its energy weapons and fixed stations"), [](ARangeWalker& Pilot)
            {
                const auto Lab = Pilot.GetMechLab();
                return Lab && Lab->GetDraft().IsDragonSlayer() && Lab->GetDraft().WeaponCount() == 5 &&
                    FindLabControl(Lab, TEXT("Lab.Warehouse.Weapon.PPC")) && FindLabControl(Lab, TEXT("Lab.Socket.LeftTorso.1")) &&
                    !FindLabControl(Lab, TEXT("Lab.Warehouse.Weapon.ERLargeLaser")) && !FindLabControl(Lab, TEXT("Lab.Tab.Pods"));
            });
            Click(TEXT("Lab.Warehouse.Weapon.ISMediumPulseLaser"));
            Click(TEXT("Lab.Socket.LeftTorso.1"));
            Click(TEXT("Lab.Warehouse.Weapon.ISSRM6"));
            Click(TEXT("Lab.Socket.RightTorso.2"));
            Button(TEXT("[  ]  Compatible hardpoints only"));
            Click(TEXT("Lab.Warehouse.Weapon.AMS"));
            Click(TEXT("Lab.Region.LeftLeg"));
            Click(TEXT("Lab.Tab.Ammo"));
            Click(TEXT("Lab.Warehouse.Ammo.Gauss"));
            Step(TEXT("the preview shows the changed left gun and the second SRM rack"), [](ARangeWalker& Pilot)
            {
                const auto View = LiveHangarView(Pilot);
                return View && ShowsVictorRefit(View->GetChassis()) && HasVictorRefit(Pilot.GetMechLab()->GetDraft());
            });
            Step(TEXT("the extra Gauss ammunition and AMS fit inside the Victor's 80 tons after trading fourteen leg armor points"), [](ARangeWalker& Pilot)
            {
                const auto Lab = Pilot.GetMechLab();
                return Lab && Lab->SetArmorFacing(ERegion::LeftLeg, false, 54) && Lab->GetDraft().IsDeployable();
            });
            Capture(TEXT("Victor-MechLab.png"));
            Button(TEXT("SELECT MECH"));
            ClickBay(1);
            Step(TEXT("the Timber Wolf bay still offers its stock weapons and OmniPods"), [](ARangeWalker& Pilot)
            {
                const auto Lab = Pilot.GetMechLab();
                return Lab && HasBayTestFit(Lab->GetDraft(), false) && FindLabControl(Lab, TEXT("Lab.Tab.Pods"));
            });
            Button(TEXT("SELECT MECH"));
            ClickBay(VictorId);
            Step(TEXT("returning to the Victor restores its pending edits"), [](ARangeWalker& Pilot)
            {
                const auto Lab = Pilot.GetMechLab();
                return Lab && Lab->HasPendingChanges() && HasVictorRefit(Lab->GetDraft());
            });
            Button(TEXT("TESTING GROUNDS"));
            Button(TEXT("APPLY & REARM"));
            Step(TEXT("deployment uses the refitted Victor guns, ammo, skin and native muzzle"), [VictorId](ARangeWalker& Pilot)
            {
                const auto Inventory = RangeMechInventory::Load();
                const auto* Starter = Inventory.Find(1);
                const auto& Arms = Pilot.GetArsenal();
                const auto* Skin = Pilot.GetChassisMesh();
                return !Pilot.GetHangar() && Pilot.HasNativeCockpit() && MatchesInstalledCockpit(Pilot) && HasVictorRefit(Arms.GetLoadout()) &&
                    Inventory.ActiveId == VictorId && HasVictorRefit(Inventory.Active().Fit) && Starter && HasBayTestFit(Starter->Fit, false) &&
                    Arms.RemainingAmmo(Armory::EAmmo::Gauss) == 36 && Arms.RemainingAmmo(Armory::EAmmo::SRM) == 300 &&
                    Pilot.CanUseMissileDefense() && Arms.RemainingAmmo(Armory::EAmmo::AMS) == 48 &&
                    ShowsVictorRefit(Skin) && Pilot.GetMuzzleLocation(0).Equals(Skin->GetSocketLocation(TEXT("VTR_Lab0_Laser")), .5f);
            });
            return;
        }
        if (bReload)
        {
            Step(TEXT("fresh process restores the selected bay, every factory chassis and all three independent copies"), [](ARangeWalker& Pilot)
            {
                return Pilot.GetHangar() && Pilot.GetHangar()->GetSelectedMechId() == FirstExtraBay() && HasIndependentBays(FirstExtraBay(), 3, true) &&
                    HasBayTestFit(Pilot.GetArsenal().GetLoadout(), true) && HasBayTestGroup(Pilot.GetArsenal().Groups, true) &&
                    HasCockpitGroupEdits(Pilot.GetArsenal().Groups);
            });
            Button(TEXT("SELECT MECH"));
            ClickBay(FirstExtraBay() + 1);
            Step(TEXT("an untouched copy still opens with its own stock equipment"), [](ARangeWalker& Pilot)
            {
                const auto Lab = Pilot.GetMechLab();
                return Lab && Pilot.GetHangar()->GetSelectedMechId() == FirstExtraBay() + 1 && HasBayTestFit(Lab->GetDraft(), false) && HasIndependentBays(FirstExtraBay(), 3, true);
            });
            Button(TEXT("SELECT MECH"));
            Step(TEXT("call names are loaded from the saved profile and searchable in the roster of a fresh process"), [](ARangeWalker& Pilot)
            {
                const auto Hangar = Pilot.GetHangar();
                if (!Hangar || StoredCallName(FirstExtraBay()) != TEXT("Ridge runner") || StoredCallName(FirstExtraBay() + 2) != TEXT("Ridge runner") ||
                    StoredCallName(FirstExtraBay() + 1) != TEXT("ABCDE 123456789012345678") || StoredCallName(1) != TEXT("Old starter") ||
                    (RangeMechInventory::Catalog().Num() > 1 && StoredCallName(2) != TEXT("Badname")) ||
                    Hangar->GetBayCallName(FirstExtraBay() + 1) != TEXT("ABCDE 123456789012345678") || !HasIndependentBays(FirstExtraBay(), 3, true)) return false;
                Hangar->SetBaySearch(TEXT("abcde"));
                const bool bOne = Hangar->GetMatchingBayCount() == 1;
                Hangar->SetBaySearch(TEXT("ridge"));
                const bool bTwo = Hangar->GetMatchingBayCount() == 2;
                Hangar->SetBaySearch(FString());
                return bOne && bTwo;
            });
            Click(FString::Printf(TEXT("Hangar.Select.%d"), FirstExtraBay() + 2));
            Click(TEXT("Hangar.Rename"));
            Click(TEXT("Hangar.RenameClear"));
            Step(TEXT("clearing a call name restores the chassis label and leaves other names, fits and groups alone"), [](ARangeWalker& Pilot)
            {
                const auto Hangar = Pilot.GetHangar();
                return Hangar && StoredCallName(FirstExtraBay() + 2).IsEmpty() && Hangar->GetBayCallName(FirstExtraBay() + 2).IsEmpty() &&
                    StoredCallName(FirstExtraBay()) == TEXT("Ridge runner") && StoredCallName(FirstExtraBay() + 1) == TEXT("ABCDE 123456789012345678") &&
                    HasIndependentBays(FirstExtraBay(), 3, true);
            });
            return;
        }

        Click(TEXT("Hangar.PilotAccount"));
        Step(TEXT("the guest account panel shows an email field and masks the password"), [](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            const auto Email = StaticCastSharedPtr<SEditableTextBox>(FindLabControl(Hangar, TEXT("Account.Email")));
            const auto Password = StaticCastSharedPtr<SEditableTextBox>(FindLabControl(Hangar, TEXT("Account.Password")));
            return Email && !Email->IsPassword() && Password && Password->IsPassword();
        });
        Click(TEXT("Account.Close"));
        Step(TEXT("clean starter inventory and an installed testing ground"), [this](ARangeWalker& Pilot)
        {
            const FName CurrentMap = Pilot.GetWorld()->GetPackage()->GetFName();
            const auto Maps = RangeMaps::Installed();
            return Pilot.GetHangar() && HasIndependentBays(1, 0, false) && Maps.Contains(CurrentMap) &&
                (Destination.IsNone() || (CurrentMap != Destination && Maps.Contains(Destination)));
        });
        Button(TEXT("SELECT MECH"));
        Click(TEXT("Hangar.Catalog"));
        Step(TEXT("the stock grid shows one tile per chassis and uses multiple columns"), [](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            const auto Grid = FindLabControl(Hangar, TEXT("Hangar.ChassisGrid"));
            const auto Scroll = StaticCastSharedPtr<SScrollBox>(FindLabControl(Hangar, TEXT("Hangar.ChassisScroll")));
            if (!Grid || !Scroll) return false;
            TSet<FName> Families;
            for (const auto& Variant : RangeMechInventory::Catalog()) Families.Add(Variant.Family);
            const auto* Tiles = Grid->GetChildren();
            if (Tiles->Num() != Families.Num()) return false;
            if (Tiles->Num() < 2) return true;
            const auto First = Tiles->GetChildAt(0)->GetCachedGeometry().GetAbsolutePosition();
            const auto Second = Tiles->GetChildAt(1)->GetCachedGeometry().GetAbsolutePosition();
            return Second.X > First.X && FMath::IsNearlyEqual(First.Y, Second.Y, 1.) &&
                (Tiles->Num() < 50 || Scroll->GetScrollOffsetOfEnd() > 0.f);
        });
        Step(TEXT("variants of one stock chassis share a tile and can be selected separately"),
            [Family = FName(), Variant = FName(), Exterior = static_cast<const TCHAR*>(nullptr)](ARangeWalker& Pilot) mutable
            {
                const auto Hangar = Pilot.GetHangar();
                if (Family.IsNone())
                {
                    TSet<FName> Seen;
                    for (const auto& Entry : RangeMechInventory::Catalog())
                    {
                        if (Seen.Contains(Entry.Family))
                        {
                            Family = Entry.Family;
                            Variant = Entry.Id;
                            Exterior = Entry.ExteriorAsset;
                            break;
                        }
                        Seen.Add(Entry.Family);
                    }
                    if (Family.IsNone()) return true;
                    Hangar->SetBaySearch(Family.ToString());
                    return false;
                }
                const auto View = LiveHangarView(Pilot);
                if (!View) return false;
                const auto* Expected = LoadObject<USkeletalMesh>(nullptr, Exterior);
                if (!View->GetChassis() || !Expected || View->GetChassis()->GetSkinnedAsset() != Expected)
                {
                    ClickHangarItem(Hangar, *(TEXT("Hangar.Stock.") + Variant.ToString()), TEXT("Hangar.VariantsScroll"));
                    return false;
                }
                const bool bSelected = FindLabControl(Hangar, FName(*(TEXT("Hangar.Add.") + Variant.ToString()))).IsValid();
                Hangar->SetBaySearch(FString());
                return bSelected;
            });
        Step(TEXT("catalog search previews the matching chassis and leaves ownership and selection alone"), [](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            if (!Hangar) return false;
            const auto Catalog = RangeMechInventory::Catalog();
            const auto* Longest = &Catalog[0];
            for (const auto& Entry : Catalog)
                if (Entry.Name.Len() > Longest->Name.Len()) Longest = &Entry;
            Hangar->SetBaySearch(Longest->Name);
            const auto View = LiveHangarView(Pilot);
            const auto* Mesh = View && View->GetChassis() ? View->GetChassis()->GetSkinnedAsset() : nullptr;
            const auto* Expected = LoadObject<USkeletalMesh>(nullptr, Longest->ExteriorAsset);
            return Hangar->GetSelectedMechId() == 1 && Mesh && Mesh == Expected &&
                FindLabControl(Hangar, FName(*(TEXT("Hangar.Add.") + Longest->Id.ToString()))) &&
                RangeMechInventory::Load().Owned.Num() == Catalog.Num();
        });
        Step(TEXT("the selected mech title takes one line and has a tooltip"), [](ARangeWalker& Pilot)
        {
            const auto Title = StaticCastSharedPtr<STextBlock>(FindLabControl(Pilot.GetHangar(), TEXT("Hangar.BayTitle")));
            if (!Title || !Title->GetToolTip()) return false;
            const auto SingleLine = SNew(STextBlock).Text(Title->GetText()).Font(Title->GetFont());
            SingleLine->SlatePrepass();
            return FMath::IsNearlyEqual(Title->GetCachedGeometry().GetLocalSize().Y, SingleLine->GetDesiredSize().Y, 1.);
        });
        Capture(TEXT("HangarLongChassisName.png"));
        Step(TEXT("an empty stock search clears the inspector and its add action"), [](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            if (!Hangar) return false;
            Hangar->SetBaySearch(TEXT("no-such-chassis"));
            const bool Empty = Hangar->GetMatchingBayCount() == 0 && !FindLabControl(Hangar, TEXT("Hangar.SelectedBay"));
            Hangar->SetBaySearch(FString());
            return Empty;
        });
        AddTimberCopy(FirstExtraBay(), 1);
        ClickBay(FirstExtraBay());
        Button(TEXT("WEAPON GROUPS"));
        Click(TEXT("Hangar.Groups.Cell.1.6"));
        Click(TEXT("Hangar.Groups.Save"));
        Step(TEXT("saving the first extra bay's group does not change the starter's live trigger assignment"), [](ARangeWalker& Pilot)
        {
            const auto Bays = RangeMechInventory::Load();
            const auto* Copy = Bays.Find(FirstExtraBay());
            return Copy && Bays.ActiveId == 1 && HasBayTestGroup(RangeMechInventory::LoadGroups(FirstExtraBay(), Copy->Fit), true) &&
                HasBayTestGroup(Pilot.GetArsenal().Groups, false);
        });
        Button(TEXT("LOADOUT"));
        Step(TEXT("remove the extra copy's left-arm laser in the fitting UI"), [](ARangeWalker& Pilot)
        {
            const auto Lab = Pilot.GetMechLab();
            return Lab && HasBayTestFit(Lab->GetDraft(), false) &&
                UseLabPointer(Lab, TEXT("Lab.Socket.LeftArm.0"), TEXT("Lab.Warehouse.Return"));
        });
        Button(TEXT("APPLY & REARM"));
        Step(TEXT("applying equips the refitted copy and leaves the starter untouched"), [](ARangeWalker& Pilot)
        {
            const auto Bays = RangeMechInventory::Load();
            const auto* Starter = Bays.Find(1);
            return !Pilot.GetHangar() && Bays.ActiveId == FirstExtraBay() && Starter && HasBayTestFit(Starter->Fit, false) &&
                HasBayTestFit(Bays.Active().Fit, true) && HasBayTestFit(Pilot.GetArsenal().GetLoadout(), true) &&
                HasBayTestGroup(Pilot.GetArsenal().Groups, true);
        });
        Step(TEXT("change the first extra bay's membership and chain fire from the cockpit"), [](ARangeWalker& Pilot)
        {
            auto* PC = Cast<APlayerController>(Pilot.GetController());
            if (!PC || Pilot.GetGroupCursorMount() != 1 || Pilot.GetGroupCursorGroup() != 1) return false;
            for (const FKey& Key : {EKeys::RightControl, EKeys::BackSpace})
            {
                PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1.f));
                PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0.f));
            }
            return true;
        });
        Step(TEXT("cockpit group changes persist only in the active bay"), [](ARangeWalker& Pilot)
        {
            const auto Bays = RangeMechInventory::Load();
            return Bays.ActiveId == FirstExtraBay() && HasCockpitGroupEdits(Pilot.GetArsenal().Groups) &&
                HasCockpitGroupEdits(RangeMechInventory::LoadGroups(FirstExtraBay(), Bays.Active().Fit)) &&
                !HasCockpitGroupEdits(RangeMechInventory::LoadGroups(1, Armory::TimberWolfStock));
        });
        Step(TEXT("disable the deployed copy's right torso and its ammunition"), [](ARangeWalker& Pilot)
        {
            const auto& Damage = Pilot.GetDamageModel();
            if (Damage.GetArmorFraction(ERegion::RightTorso, false) != 1.f || Damage.GetStructureFraction(ERegion::RightTorso) != 1.f) return false;
            const auto& Torso = Damage.GetHealth(ERegion::RightTorso);
            const auto Hit = Pilot.ApplyWeaponDamage(ERegion::RightTorso, Torso.FrontArmor + Torso.Structure, MechChassis::EArmorFacing::Front);
            return Hit.bDisabledByThisHit && Damage.IsDisabled(ERegion::RightTorso) &&
                Pilot.GetArsenal().RemainingAmmo(Armory::EAmmo::MachineGun) == 0;
        });
        OpenBays();
        ClickBay(1);
        Button(TEXT("TESTING GROUNDS"));
        Step(TEXT("deploying the starter reinstalls its stock equipment"), [](ARangeWalker& Pilot)
        {
            return !Pilot.GetHangar() && RangeMechInventory::Load().ActiveId == 1 &&
                Pilot.GetDamageModel().GetStructureFraction(ERegion::RightTorso) == 1.f &&
                Pilot.GetArsenal().RemainingAmmo(Armory::EAmmo::MachineGun) == TimberWolf::StockMGAmmo &&
                HasBayTestFit(Pilot.GetArsenal().GetLoadout(), false) &&
                HasBayTestGroup(Pilot.GetArsenal().Groups, false);
        });
        OpenBays();
        AddTimberCopy(FirstExtraBay() + 1, 1);
        Capture(TEXT("HangarOwnedBays.png"));
        Click(TEXT("Hangar.Select.1"));
        Step(TEXT("Select makes the starter the chosen bay and the roster stays open"), [](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            return Hangar && Hangar->GetPage() == EHangarPage::Bays && Hangar->GetSelectedMechId() == 1 &&
                FindLabControl(Hangar, TEXT("Hangar.SelectedBay")) && FindLabControl(Hangar, TEXT("Hangar.OpenLoadout"));
        });
        Capture(TEXT("HangarRoster.png"));
        AddTimberCopy(FirstExtraBay() + 2, 1);
        Step(TEXT("each additional bay retains its own equipment and group assignments"), [](ARangeWalker&)
        {
            return HasIndependentBays(1, 3, true);
        });
        // Call names: rename the newest copy, give an older copy the same name, cut unsafe text, then find them by search.
        Click(TEXT("Hangar.Rename"));
        Step(TEXT("rename opens a call-name box on the selected summary"), [](ARangeWalker& Pilot)
        {
            return FindLabControl(Pilot.GetHangar(), TEXT("Hangar.RenameBox")).IsValid();
        });
        TypeCallName(TEXT("  Ridge   runner  "));
        Click(TEXT("Hangar.RenameSave"));
        Step(TEXT("the call name is saved on one line; the copy keeps its ID, fit and groups and no other bay is named"), [](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            return StoredCallName(FirstExtraBay() + 2) == TEXT("Ridge runner") && StoredCallName(1).IsEmpty() &&
                StoredCallName(FirstExtraBay()).IsEmpty() && HasIndependentBays(1, 3, true) &&
                Hangar && Hangar->GetBayCallName(FirstExtraBay() + 2) == TEXT("Ridge runner") &&
                !FindLabControl(Hangar, TEXT("Hangar.RenameBox"));
        });
        Step(TEXT("unsafe or overlong text is cut to safe single-line text in the profile"), [](ARangeWalker&)
        {
            FString Stored;
            return RangeMechInventory::SetCallName(FirstExtraBay() + 1, TEXT("A\"B\\C;D=E 1234567890123456789012345678"), &Stored) &&
                Stored == TEXT("ABCDE 123456789012345678") && StoredCallName(FirstExtraBay() + 1) == Stored && HasIndependentBays(1, 3, true);
        });
        Click(FString::Printf(TEXT("Hangar.Select.%d"), FirstExtraBay()));
        Click(TEXT("Hangar.Rename"));
        TypeCallName(TEXT("Ridge runner"));
        Click(TEXT("Hangar.RenameSave"));
        Step(TEXT("duplicate call names are allowed and each bay keeps its own ID and fit"), [](ARangeWalker&)
        {
            return StoredCallName(FirstExtraBay()) == TEXT("Ridge runner") && StoredCallName(FirstExtraBay() + 2) == TEXT("Ridge runner") &&
                HasIndependentBays(1, 3, true);
        });
        Capture(TEXT("HangarCallNames.png"));
        Step(TEXT("search finds bays by their call name"), [](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            if (!Hangar) return false;
            Hangar->SetBaySearch(TEXT("ridge"));
            return Hangar->GetMatchingBayCount() == 2;
        });
        Step(TEXT("clearing the search lists every bay again"), [](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            if (!Hangar) return false;
            Hangar->SetBaySearch(FString());
            return Hangar->GetMatchingBayCount() == RangeMechInventory::Load().Owned.Num();
        });
        // Upgrade merge: an old local-only names file fills bays that have no name, never overrides one, and is archived once stored.
        Step(TEXT("an old local names file merges in: current names win, empty bays are filled, bad or unowned entries are ignored, the old file is archived"), [](ARangeWalker&)
        {
            const FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("BayNameImport"));
            const FString Old = FPaths::Combine(Folder, TEXT("BayNames.ini"));
            const FString Archived = FPaths::Combine(Folder, TEXT("BayNames.imported.ini"));
            IFileManager::Get().MakeDirectory(*Folder, true);
            FConfigFile Seed;
            Seed.SetString(TEXT("Switchyard.TimberWolf.Loadout"), TEXT("CallName"), TEXT("Old starter")); // the starter's own section
            Seed.SetString(*FString::Printf(TEXT("Switchyard.MechBay.Fit.%d"), FirstExtraBay()), TEXT("CallName"), TEXT("Old local"));
            Seed.SetString(*FString::Printf(TEXT("Switchyard.MechBay.Fit.%d"), FirstExtraBay() + 1), TEXT("CallName"), TEXT("Other"));
            Seed.SetString(TEXT("Switchyard.MechBay.Fit.2"), TEXT("CallName"), TEXT("Bad;=name")); // the second chassis' starter, when installed
            const int32 UnownedBayId = FirstExtraBay() + 3; // This pilot has bought three extra bays.
            Seed.SetString(*FString::Printf(TEXT("Switchyard.MechBay.Fit.%d"), UnownedBayId), TEXT("CallName"), TEXT("Nobody home"));
            if (!Seed.Write(Old)) return false;
            RangeMechInventory::ImportLocalCallNames(Old);
            FString Archive;
            FFileHelper::LoadFileToString(Archive, *Archived);
            const bool bSecond = RangeMechInventory::Catalog().Num() > 1;
            return StoredCallName(1) == TEXT("Old starter") && (!bSecond || StoredCallName(2) == TEXT("Badname")) &&
                StoredCallName(FirstExtraBay()) == TEXT("Ridge runner") && StoredCallName(FirstExtraBay() + 1) == TEXT("ABCDE 123456789012345678") &&
                StoredCallName(FirstExtraBay() + 2) == TEXT("Ridge runner") && StoredCallName(UnownedBayId) == TEXT("<no such bay>") &&
                !IFileManager::Get().FileExists(*Old) && Archive.Contains(TEXT("Old starter")) && HasIndependentBays(1, 3, true);
        });
        ClickBay(FirstExtraBay());
        Button(TEXT("HOME"));
        Step(TEXT("Home keeps the refitted copy selected for deployment"), [this](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            SourceWorld = Pilot.GetWorld();
            return Hangar && Hangar->GetSelectedMechId() == FirstExtraBay() && Hangar->GetSelectedMapPackage() == SourceWorld->GetPackage()->GetFName();
        });
        if (!Destination.IsNone())
        {
            Click(TEXT("Hangar.MapSelector"));
            Step(TEXT("click a second installed world in the open map selector"), [this](ARangeWalker& Pilot)
            {
                const auto Hangar = Pilot.GetHangar();
                const auto Combo = StaticCastSharedPtr<SComboBox<FName>>(FindLabControl(Hangar, TEXT("Hangar.MapSelector")));
                return Combo && Combo->IsOpen() && UseLabPointer(Combo->GetMenuWindow(), *Destination.ToString());
            });
            Step(TEXT("the selected map matches the clicked package"), [this](ARangeWalker& Pilot)
            {
                return Pilot.GetHangar() && Pilot.GetHangar()->GetSelectedMapPackage() == Destination;
            });
        }
        Button(TEXT("TESTING GROUNDS"));
        Step(TEXT("the selected world and copy have an active cockpit"), [this](ARangeWalker& Pilot)
        {
            const auto* World = Pilot.GetWorld();
            const auto* PC = World->GetFirstPlayerController();
            const bool bExpectedWorld = Destination.IsNone() ? World == SourceWorld.Get() :
                (World != SourceWorld.Get() && World->GetPackage()->GetFName() == Destination);
            return bExpectedWorld && World->GetTimeSeconds() > .5 &&
                PC && PC->GetViewTarget() == &Pilot && !PC->bShowMouseCursor && !Pilot.GetHangar() &&
                !UGameplayStatics::IsGamePaused(&Pilot) && HasIndependentBays(FirstExtraBay(), 3, true) && HasBayTestFit(Pilot.GetArsenal().GetLoadout(), true) &&
                HasBayTestGroup(Pilot.GetArsenal().Groups, true) && HasCockpitGroupEdits(Pilot.GetArsenal().Groups);
        });
    }

    bool Tick(float)
    {
        auto* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pilot = PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
        const auto& Current = Steps[Index];
        if (Pilot && Current.Check(*Pilot))
        {
            UE_LOG(LogTemp, Display, TEXT("Hangar smoke | %s"), *Current.Name);
            Start = FPlatformTime::Seconds();
            if (++Index < Steps.Num()) return true;
            UE_LOG(LogTemp, Display, TEXT("Hangar smoke PASSED"));
            FPlatformMisc::RequestExitWithStatus(false, 0);
            return false;
        }
        if (FPlatformTime::Seconds() - Start < 40.) return true;
        UE_LOG(LogTemp, Error, TEXT("Hangar smoke FAILED at %s | world %s"), *Current.Name, *GetNameSafe(World));
        FPlatformMisc::RequestExitWithStatus(false, 1);
        return false;
    }

private:
    struct FStep { FString Name; TFunction<bool(ARangeWalker&)> Check; };
    TArray<FStep> Steps;
    int32 Index = 0;
    double Start = FPlatformTime::Seconds();
    FName Destination;
    TWeakObjectPtr<UWorld> SourceWorld;
    void ScriptMenuMusic();

    void Step(const TCHAR* Name, TFunction<bool(ARangeWalker&)> Check) { Steps.Add({Name, MoveTemp(Check)}); }

    void Capture(const TCHAR* Filename)
    {
        FString Directory;
        if (!FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory) || Directory.IsEmpty()) return;
        IFileManager::Get().MakeDirectory(*Directory, true);
        const FString Path = FPaths::Combine(Directory, Filename);
        Step(Filename, [this, Path, FirstFrame = uint64(0)](ARangeWalker&) mutable
        {
            if (FirstFrame == 0) FirstFrame = GFrameCounter;
            if (GFrameCounter - FirstFrame < 2 || FPlatformTime::Seconds() - Start < .35 || FScreenshotRequest::IsScreenshotRequested()) return false;
            FScreenshotRequest::RequestScreenshot(Path, true, false);
            return true;
        });
        Step(TEXT("wait for the hangar screenshot to be written"), [Path](ARangeWalker&)
        {
            return !FScreenshotRequest::IsScreenshotRequested() && IFileManager::Get().FileSize(*Path) > 0;
        });
    }

    void Click(FString Tag)
    {
        Step(*Tag, [Tag](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            if (Tag.StartsWith(TEXT("Hangar.Select.")) || Tag.StartsWith(TEXT("Hangar.Stock.")))
                return ClickHangarItem(Hangar, *Tag, TEXT("Hangar.VariantsScroll"));
            return UseLabPointer(Hangar, *Tag);
        });
    }

    void ClickBay(int32 Id)
    {
        Step(TEXT("open the chassis for this bay"), [Id](ARangeWalker& Pilot)
        {
            const auto Hangar = Pilot.GetHangar();
            const auto Inventory = RangeMechInventory::Load();
            const auto* Bay = Inventory.Find(Id);
            const auto* Chassis = Bay ? RangeMechInventory::FindChassis(Bay->ChassisId) : nullptr;
            if (FindLabControl(Hangar, FName(*FString::Printf(TEXT("Hangar.Select.%d"), Id)))) return true;
            return Chassis && ClickHangarChassis(Hangar, Chassis->Family);
        });
        Click(FString::Printf(TEXT("Hangar.Select.%d"), Id));
        Click(TEXT("Hangar.OpenLoadout"));
    }

    void Button(const TCHAR* Label)
    {
        Step(Label, [Label](ARangeWalker& Pilot)
        {
            const auto Action = FindMenuButton(Pilot.GetHangar(), Label);
            if (!Action || !Action->IsEnabled() || (!Action->HasKeyboardFocus() &&
                !FSlateApplication::Get().SetKeyboardFocus(Action, EFocusCause::Navigation))) return false;
            TapHangarKey(EKeys::Enter);
            return true;
        });
    }

    void TypeCallName(const TCHAR* Value)
    {
        Step(TEXT("type a call name"), [Text = FString(Value)](ARangeWalker& Pilot)
        {
            const auto Box = StaticCastSharedPtr<SEditableTextBox>(FindLabControl(Pilot.GetHangar(), TEXT("Hangar.RenameBox")));
            if (!Box) return false;
            Box->SetText(FText::FromString(Text));
            return true;
        });
    }

    void OpenBays()
    {
        Step(TEXT("open the hangar"), [](ARangeWalker& Pilot) { Pilot.OpenHangarHome(); return Pilot.GetHangar().IsValid(); });
        Button(TEXT("SELECT MECH"));
    }

    void AddTimberCopy(int32 NewId, int32 EquippedId)
    {
        Click(TEXT("Hangar.Catalog"));
        Step(TEXT("browse the Timber Wolf chassis"), [](ARangeWalker& Pilot) { return ClickHangarChassis(Pilot.GetHangar(), TEXT("Timber Wolf")); });
        if (NewId == FirstExtraBay()) Capture(TEXT("HangarStockChassis.png"));
        Click(TEXT("Hangar.Add.TimberWolf"));
        Step(TEXT("the new factory copy is selected in the hangar while the equipped bay stays active"), [NewId, EquippedId](ARangeWalker& Pilot)
        {
            const auto Bays = RangeMechInventory::Load();
            const auto* NewMech = Bays.Find(NewId);
            const auto Hangar = Pilot.GetHangar();
            return Hangar && Hangar->GetSelectedMechId() == NewId && NewMech && HasBayTestFit(NewMech->Fit, false) &&
                Bays.Owned.Num() == NewId && Bays.ActiveId == EquippedId;
        });
    }
};
#include "RangeMenuMusicSmoke.inl"
}

void StartHangarSmokeFromCommandLine()
{
    static bool bStarted = false;
    if (bStarted) return;
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeEightBayCheck")))
    {
        bStarted = true;
        const double Start = FPlatformTime::Seconds();
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
            [Start, Step = 0, BayId = 0, Expected = TArray<uint8>()](float) mutable
        {
            auto* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Pilot = PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
            const auto Hangar = Pilot ? Pilot->GetHangar() : nullptr;
            if (Hangar && Step == 0)
            {
                FString User;
                if (!FParse::Value(FCommandLine::Get(), TEXT("USERDIR="), User) || RangePilotProfile::InventoryIni() != GGameUserSettingsIni)
                {
                    UE_LOG(LogTemp, Error, TEXT("CanyonEightBayCheck needs an isolated local profile"));
                    FPlatformMisc::RequestExitWithStatus(false, 1);
                    return false;
                }
                Hangar->SetPage(EHangarPage::Bays);
                ++Step;
            }
            else if (Hangar && Step == 1)
            {
                const auto Inv = RangeMechInventory::Load();
                const auto* Bay = Inv.Owned.FindByPredicate([&](const auto& B) { return B.Fit.IsDragonSlayer() && B.Id != Inv.ActiveId; });
                if (Bay && ClickHangarChassis(Hangar, RangeMechInventory::FindChassis(Bay->ChassisId)->Family))
                {
                    BayId = Bay->Id;
                    ++Step;
                }
            }
            else if (Hangar && Step == 2 && ClickHangarItem(Hangar, *FString::Printf(TEXT("Hangar.Select.%d"), BayId), TEXT("Hangar.VariantsScroll")))
            {
                const auto& Fit = Hangar->GetSelectedFit();
                auto Groups = RangeMechInventory::LoadGroups(BayId, Fit);
                Groups.Chained ^= 1u;
                if (Hangar->GetSelectedMechId() == BayId && RangeMechInventory::SaveGroups(BayId, Fit, Groups))
                {
                    Expected = RangeDuelFit::Pack(Fit, Groups);
                    Hangar->SetPage(EHangarPage::Home);
                    ++Step;
                }
            }
            else if (Hangar && Step == 3 && UseLabPointer(Hangar, TEXT("Hangar.PlayEight"))) ++Step;
            else if (Step == 4 && Pilot)
            {
                const auto* Mode = World->GetAuthGameMode<ARangeGameMode>();
                const auto* Battle = Mode ? Mode->GetCanyonBattle() : nullptr;
                if (Battle && Battle->GetPilots().Num() == 16)
                {
                    const auto& Guns = Pilot->GetArsenal();
                    auto* Enemy = Battle->GetPilots()[8];
                    const float Before = Enemy->GetSystems().DamageDealt;
                    FRangeContact Hit;
                    Hit.Walker = Pilot;
                    const auto Damage = Pilot->ApplySurfaceDamage(Hit, 1.f, Enemy);
                    const float Lost = Damage.ArmorDamage + Damage.StructureDamage;
                    const bool Credited = Lost > 0.f && FMath::IsNearlyEqual(Enemy->GetSystems().DamageDealt - Before, Lost);
                    const bool Pass = Credited && Battle->GetPilots()[0] == Pilot && !Pilot->IsBotPilot() && Expected.Num() > 0 &&
                        Expected == RangeDuelFit::Pack(Guns.GetLoadout(), Guns.Groups);
                    UE_LOG(LogTemp, Display, TEXT("CanyonEightBayCheck %s | owned bay %d | chassis %s | 16 seats | fit and groups %d bytes"),
                        Pass ? TEXT("PASS") : TEXT("FAIL"), BayId, UTF8_TO_TCHAR(Guns.GetLoadout().Chassis().Id), Expected.Num());
                    FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
                    return false;
                }
            }
            if (FPlatformTime::Seconds() - Start < 90.) return true;
            UE_LOG(LogTemp, Error, TEXT("CanyonEightBayCheck timed out at step %d"), Step);
            FPlatformMisc::RequestExitWithStatus(false, 1);
            return false;
        }), .2f);
        return;
    }
    FString ButtonName;
    const bool bVictorCheck = FParse::Param(FCommandLine::Get(), TEXT("RangeWatchVictorsCheck"));
    if (bVictorCheck || FParse::Value(FCommandLine::Get(), TEXT("RangeCanyonButtonCheck="), ButtonName))
    {
        const FString ButtonTag = bVictorCheck ? TEXT("Hangar.WatchVictors") : TEXT("Hangar.") + ButtonName;
        bStarted = true;
        const double Start = FPlatformTime::Seconds();
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Start, ButtonTag, bVictorCheck](float)
        {
            auto* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Pilot = PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
            if (Pilot && Pilot->GetHangar() && UseLabPointer(Pilot->GetHangar(), *ButtonTag))
            {
                if (bVictorCheck) UE_LOG(LogTemp, Display, TEXT("CanyonVictorWatchCheck clicked the hangar button"));
                UE_LOG(LogTemp, Display, TEXT("CanyonButtonCheck clicked %s"), *ButtonTag);
                return false;
            }
            if (FPlatformTime::Seconds() - Start < 30.) return true;
            UE_LOG(LogTemp, Error, TEXT("CanyonButtonCheck could not click %s"), *ButtonTag);
            FPlatformMisc::RequestExitWithStatus(false, 1);
            return false;
        }), .2f);
        return;
    }
    FString Map;
    const bool bReload = FParse::Param(FCommandLine::Get(), TEXT("RangeHangarReload"));
    if (!bReload && !FParse::Param(FCommandLine::Get(), TEXT("RangeMenuMusic")) && !FParse::Param(FCommandLine::Get(), TEXT("RangeDragonSlayerBay")) && !FParse::Param(FCommandLine::Get(), TEXT("RangeInventoryMigration")) && !FParse::Value(FCommandLine::Get(), TEXT("RangeHangarSmoke="), Map) &&
        !FParse::Param(FCommandLine::Get(), TEXT("RangeHangarSmoke"))) return;
    bStarted = true;
    const auto Smoke = MakeShared<FHangarInventorySmoke>(FName(*Map), bReload);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Smoke](float Delta) { return Smoke->Tick(Delta); }), .08f);
}
