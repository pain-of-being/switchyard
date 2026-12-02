#include "RangeHangar.h"
#include "RangeHangarEnvironment.h"
#include "RangeHangarViewport.h"
#include "RangePauseMenu.h"
#include "RangeMenuLayout.h"
#include "RangeNativeTimberWolf.h"
#include "TimberWolfBallisticFits.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "Components/RectLightComponent.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
void TapHangarKey(const FKey& Key)
{
    const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
    FSlateApplication::Get().ProcessKeyDownEvent(Event);
    FSlateApplication::Get().ProcessKeyUpEvent(Event);
}

TSharedPtr<SWidget> FindMenuButton(const TSharedPtr<SWidget>& Root, const TCHAR* Label)
{
    if (!Root) return nullptr;
    TArray<TSharedRef<SWidget>> Pending{Root.ToSharedRef()};
    while (!Pending.IsEmpty())
    {
        const auto Widget = Pending.Pop();
        if (!Widget->GetVisibility().IsVisible()) continue;
        if (Widget->GetType() == TEXT("STextBlock") && StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString() == Label)
        {
            for (auto Parent = Widget->GetParentWidget(); Parent; Parent = Parent->GetParentWidget())
                if (Parent->GetWidgetClass().GetWidgetType() == SButton::StaticWidgetClass().GetWidgetType()) return Parent;
        }
        FChildren* Children = Widget->GetChildren();
        for (int32 I = 0; I < Children->Num(); ++I) Pending.Add(Children->GetChildAt(I));
    }
    return nullptr;
}

TSharedPtr<SWidget> FindLabControl(const TSharedPtr<SWidget>& Root, FName Tag)
{
    if (!Root || !Root->GetVisibility().IsVisible()) return nullptr;
    if (Root->GetTag() == Tag) return Root;
    FChildren* Children = Root->GetChildren();
    for (int32 I = 0; I < Children->Num(); ++I)
        if (auto Match = FindLabControl(Children->GetChildAt(I), Tag)) return Match;
    return nullptr;
}

// The imported Timber Wolf uses the donor's own housings, one per port and side.
bool IsNativeTimberBody(const USkinnedMeshComponent* Skin)
{
    return Skin && Skin->GetBoneIndex(TEXT("TBR_ArmBlank_L")) != INDEX_NONE;
}

// Layouts this check fits, by section and version. A donor without their housings skips the step.
bool OffersLayouts(std::initializer_list<TPair<MechChassis::ERegion, const char*>> Layouts)
{
    for (const auto& Layout : Layouts)
        if (!RangeNativeTimberWolf::OffersLayout(Armory::TimberWolfStock, Layout.Key, Layout.Value)) return false;
    return true;
}

void LogSkippedLayouts(const TCHAR* Step)
{
    UE_LOG(LogTemp, Display, TEXT("Range smoke skipped %s: this Timber Wolf version lacks those housings"), Step);
}

TSharedPtr<SRangeHangarViewport> LiveHangarView(const ARangeWalker& Pilot)
{
    return StaticCastSharedPtr<SRangeHangarViewport>(FindLabControl(Pilot.GetHangar(), TEXT("Hangar.SceneView")));
}

bool PreviewShowsWeapon(const ARangeWalker& Pilot, int32 PreviewMount, int32 InstalledMount)
{
    const auto View = LiveHangarView(Pilot);
    const auto* Preview = View ? View->GetFittedModel(PreviewMount) : nullptr;
    const auto* Installed = Pilot.GetFittedModel(InstalledMount);
    if (!Installed || !Installed->GetStaticMesh() || !Preview || Preview == Installed || !Preview->IsRegistered() ||
        Preview->GetWorld() != View->GetPreviewWorld() || !Preview->IsVisible() || !Preview->GetStaticMesh()) return false;
    if (Preview->GetStaticMesh() == Installed->GetStaticMesh()) return true;
    // Native housings differ by side and port, so a weapon moved across arms shows that side's housing of the same kind.
    if (!IsNativeTimberBody(Pilot.GetChassisMesh())) return false;
    const FString Shown = Preview->GetStaticMesh()->GetName(), Source = Installed->GetStaticMesh()->GetName();
    const auto Region = TimberWolf::Hardpoints[PreviewMount].Region;
    const bool Left = Region == ERegion::LeftArm || Region == ERegion::LeftTorso;
    int32 KindAt = INDEX_NONE;
    return Source.FindLastChar(TEXT('_'), KindAt) && Shown.StartsWith(TEXT("SM_TBR_")) &&
        Shown.EndsWith(Source.Mid(KindAt)) && Shown.Contains(Left ? TEXT("_L_") : TEXT("_R_"));
}

enum class EHangarTestDonor { D, BH2, N };

// Read the actual component sockets in chassis bind space so a posed pilot can be compared
// with a neutral draft in a different world. Pin each donor to its authored first mouth.
bool SampleHangarDonor(const UTimberWolfMeshComponent& Skin, const Armory::FLoadout& Fit,
    TFunctionRef<UStaticMeshComponent*(int32)> ModelAt, EHangarTestDonor Donor, const ARangeWalker* Pilot, TArray<FVector>& Points)
{
    using TimberWolf::EPort;
    struct FRack { int32 Mount; EPort Port; const TCHAR* Mesh; double FirstY, FirstZ; };
    static const FRack Racks[] = {
        {7, EPort::ShoulderRack, TEXT("SM_LRM20"), 84.75, -.22}, {8, EPort::ShoulderRack, TEXT("SM_LRM20_R"), 88.03, 24.89},
        {4, EPort::TorsoRack15, TEXT("SM_LRM20_15"), 72.48, 69.60}, {6, EPort::TorsoRack15, TEXT("SM_LRM20_15_R"), 3.83, 69.91},
        {9, EPort::TorsoRack6, TEXT("SM_LRM20_6"), 24.40, 39.12}, {12, EPort::TorsoRack6, TEXT("SM_LRM20_6_R"), -24.40, 39.50},
        {10, EPort::InnerRack6, TEXT("SM_LRM20_6_Inner"), 17.05, -3.28}, {13, EPort::InnerRack6, TEXT("SM_LRM20_6_Inner_R"), -17.34, -3.03}
    };
    Points.Reset();
    auto MountFrame = [&Skin](FName Socket) { return Skin.GetBindToPose(Socket) * Skin.GetComponentTransform(); };
    auto NativeAxes = [](const FTransform& ModelToBind)
    {
        return ModelToBind.GetRotation().Equals(FQuat::Identity, .0001) &&
            ModelToBind.GetScale3D().Equals(FVector::OneVector, .001);
    };
    // The native body fits the donor's own racks, named by port and side, and placed so the
    // rack's exit lands on its donor origin. Their tube mouths are the donor's helpers.
    const bool NativeBody = Skin.GetBoneIndex(TEXT("TBR_ArmBlank_L")) != INDEX_NONE;
    if (Donor != EHangarTestDonor::N)
    {
        for (const auto& Rack : Racks)
        {
            const bool Left = TimberWolf::Hardpoints[Rack.Mount].Region == ERegion::LeftTorso;
            const FName ExpectedMesh = NativeBody
                ? FName(*FString::Printf(TEXT("SM_TBR_%d_%s_LRM"), int32(Rack.Port), Left ? TEXT("L") : TEXT("R")))
                : FName(Rack.Mesh);
            if (Rack.Port != EPort::ShoulderRack && (Rack.Port == EPort::TorsoRack15) != (Donor == EHangarTestDonor::D)) continue;
            const auto* Model = ModelAt(Rack.Mount);
            const FName Socket(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Rack.Mount].Socket));
            if (TimberWolf::PortForMount(Fit, Rack.Mount) != Rack.Port ||
                !Model || !Model->IsVisible() || !Model->GetStaticMesh() || Model->GetStaticMesh()->GetFName() != ExpectedMesh ||
                Model->GetAttachParent() != &Skin || Model->GetAttachSocketName() != Socket || !Model->DoesSocketExist(RangeWeaponArt::Exit)) return false;
            const auto Frame = MountFrame(Socket);
            if (!NativeAxes(Model->GetComponentTransform().GetRelativeTransform(Frame))) return false;
            const auto Tip = TimberWolf::PortExit(Rack.Port, Left);
            const FVector ExitInBind = Frame.InverseTransformPosition(Model->GetSocketLocation(RangeWeaponArt::Exit));
            const auto* Origin = NativeBody ? Model->GetStaticMesh()->FindSocket(TEXT("DonorOrigin")) : nullptr;
            if (NativeBody && !Origin) return false;
            const FVector ExpectedExit = NativeBody ? Origin->RelativeLocation : FVector(Tip.X, Tip.Y, Tip.Z);
            if (!ExitInBind.Equals(ExpectedExit, .05)) return false;
            const int32 Mouths = TimberWolf::TubeCount(Rack.Port);
            if (Model->GetAllSocketNames().Num() != Mouths + (NativeBody ? 2 : 1)) return false;
            for (int32 I = 0; I < Mouths; ++I)
            {
                const FName Tube = RangeWeaponArt::Tube(I);
                if (!Model->DoesSocketExist(Tube)) return false;
                const FVector Mouth = Frame.InverseTransformPosition(Model->GetSocketLocation(Tube));
                if (I == 0 && !NativeBody && !(Mouth-ExitInBind).Equals(FVector(0, Rack.FirstY, Rack.FirstZ), .05)) return false;
                Points.Add(Mouth);
            }
        }
        return Points.Num() == (Donor == EHangarTestDonor::D ? 70 : 64);
    }

    // Gauss and UAC/10 are showcase meshes. Check their seats on the empty arm and stacked
    // TBR-N ballistic sockets in the real draft and on the walker after Apply.
    for (const int32 Mount : {0, 1, 9, 10, 6, 11})
    {
        auto* Model = ModelAt(Mount);
        const auto& HP = TimberWolf::Hardpoints[Mount];
        const FName Socket(UTF8_TO_TCHAR(HP.Socket));
        if (!Model || Model->GetStaticMesh() || Model->IsVisible() || Model->GetAttachParent() != &Skin ||
            Model->GetAttachSocketName() != Socket || Fit.MountKind(Mount) != Armory::ESocketKind::Ballistic) return false;
        const bool Left = HP.Region == ERegion::LeftArm || HP.Region == ERegion::LeftTorso;
        const auto Port = TimberWolf::PortForMount(Fit, Mount);
        const auto Tip = TimberWolf::PortExit(Port, Left);
        for (const auto* Weapon : {&Armory::GaussRifle, &Armory::UltraAutoCannon10})
        {
            const FString Name = UTF8_TO_TCHAR(Weapon->Look.Mesh);
            auto* Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Switchyard/Weapons/%s.%s"), *Name, *Name));
            const auto Offset = TimberWolf::WeaponTipOffset(Port, Left, Weapon->Id);
            const auto Seat = Pilot ? Pilot->GetWeaponSeatTransform(Mount, Mesh, Weapon->Id) :
                RangeWeaponArt::SeatTransform(Skin, Fit, Mount, Mesh, Weapon->Id);
            if (!Seat || !Offset || !Mesh || !Model->SetStaticMesh(Mesh)) return false;
            const auto EmptySeat = Model->GetRelativeTransform();
            Model->SetRelativeTransform(*Seat);
            const auto Frame = MountFrame(Socket);
            const FVector End = Frame.InverseTransformPosition(Model->GetSocketLocation(RangeWeaponArt::Exit));
            const bool bCorrect = Model->DoesSocketExist(RangeWeaponArt::Exit) && NativeAxes(Model->GetComponentTransform().GetRelativeTransform(Frame)) &&
                End.Equals(FVector(Tip.X + Offset->X, Tip.Y + Offset->Y, Tip.Z + Offset->Z), .05);
            Model->SetStaticMesh(nullptr);
            Model->SetRelativeTransform(EmptySeat);
            if (!bCorrect) return false;
            Points.Add(End);
        }
    }
    return Points.Num() == 12;
}

bool EntirePreviewFits(const SRangeHangarViewport& View)
{
    const auto* Chassis = View.GetChassis();
    if (!Chassis) return false;
    const auto OnScreen = [&View](const FTransform& Transform, const FVector& Corner)
    {
        FVector2D UV;
        return View.ProjectPreviewPoint(Transform.TransformPosition(Corner), UV) &&
            UV.X >= 0. && UV.X <= 1. && UV.Y >= 0. && UV.Y <= 1.;
    };
    TArray<FVector> ChassisCorners;
    Chassis->GetDrawnCorners(ChassisCorners);
    if (ChassisCorners.IsEmpty()) return false;
    for (const auto& Corner : ChassisCorners)
        if (!OnScreen(Chassis->GetComponentTransform(), Corner)) return false;
    for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        const auto* Model = View.GetFittedModel(Mount);
        if (!Model || !Model->IsVisible() || !Model->GetStaticMesh()) continue;
        FVector Corners[8];
        Model->GetStaticMesh()->GetBoundingBox().GetVertices(Corners);
        for (const auto& Corner : Corners)
            if (!OnScreen(Model->GetComponentTransform(), Corner)) return false;
    }
    return true;
}

FWidgetPath PaintedMenuPath(const TSharedRef<SWindow>& Window, FVector2D Position)
{
    auto Widgets = Window->GetHittestGrid().GetBubblePath(Position, 0.f, false, 0);
    return FWidgetPath(Widgets);
}

FPointerEvent MenuPointerEvent(FVector2D Position, FVector2D Last, const TSet<FKey>& Buttons, FKey Key)
{
    return FPointerEvent(FSlateApplication::CursorPointerIndex, Position, Last, Buttons, Key, 0.f, FModifierKeysState());
}

bool DragHangarCamera(const TSharedPtr<SRangeHangar>& Hangar)
{
    if (!Hangar) return false;
    auto& Slate = FSlateApplication::Get();
    const auto Window = Slate.FindWidgetWindow(Hangar.ToSharedRef());
    if (!Window) return false;
    const FGeometry& Frame = Hangar->GetCachedGeometry();
    const FVector2D Start = Frame.GetAbsolutePositionAtCoordinates(FVector2D(.83, .48));
    const FVector2D End = Frame.GetAbsolutePositionAtCoordinates(FVector2D(.91, .48));
    const auto StartPath = PaintedMenuPath(Window.ToSharedRef(), Start);
    const auto EndPath = PaintedMenuPath(Window.ToSharedRef(), End);
    if (!StartPath.ContainsWidget(Hangar.Get()) || !EndPath.ContainsWidget(Hangar.Get())) return false;
    const TSet<FKey> Pressed{EKeys::LeftMouseButton}, Released;
    Slate.RoutePointerMoveEvent(StartPath, MenuPointerEvent(Start, Slate.GetCursorPos(), Released, FKey()), false);
    Slate.RoutePointerDownEvent(StartPath, MenuPointerEvent(Start, Start, Pressed, EKeys::LeftMouseButton));
    const bool Captured = Hangar->HasMouseCapture();
    Slate.RoutePointerMoveEvent(EndPath, MenuPointerEvent(End, Start, Pressed, FKey()), false);
    Slate.RoutePointerUpEvent(EndPath, MenuPointerEvent(End, End, Released, EKeys::LeftMouseButton));
    return Captured && !Hangar->HasMouseCapture();
}

// The rack geometry demonstrations exercise up to six launchers. Spend armor points on those racks
// exactly as a pilot would in the bay, leaving each measured weapon and its attachment intact.
void BudgetRackFit(SRangeMechLab& Lab)
{
    const auto& Fit = Lab.GetDraft();
    int32 Points = FMath::CeilToInt((Fit.TotalTons() - Fit.Chassis().MaxTons) * Fit.Chassis().ArmorPerTon);
    for (const auto Region : MechChassis::AllRegions)
    {
        for (bool Rear : {false, true})
        {
            if (Points <= 0) return;
            const int32 Current = Fit.Armor(Region, Rear);
            const int32 Remove = FMath::Min(Points, Current);
            if (Remove && Lab.SetArmorFacing(Region, Rear, Current - Remove)) Points -= Remove;
        }
    }
}

// Use the painted hit grid so covered controls, clipped targets and incorrect scale break this test.
// None of these events move the desktop cursor during an offscreen playtest.
bool UseLabPointer(const TSharedPtr<SWidget>& Lab, const TCHAR* SourceTag, const TCHAR* TargetTag = nullptr, double LocalX = .5)
{
    const auto Source = FindLabControl(Lab, SourceTag);
    const auto Target = TargetTag ? FindLabControl(Lab, TargetTag) : Source;
    if (!Source || !Target) return false;
    auto& Slate = FSlateApplication::Get();
    const auto Window = Slate.FindWidgetWindow(Source.ToSharedRef());
    if (!Window) return false;
    const FVector2D Position(LocalX, .5);
    const FVector2D Start = Source->GetCachedGeometry().GetAbsolutePositionAtCoordinates(Position);
    const FVector2D End = Target->GetCachedGeometry().GetAbsolutePositionAtCoordinates(Position);
    const FWidgetPath StartPath = PaintedMenuPath(Window.ToSharedRef(), Start);
    const FWidgetPath EndPath = PaintedMenuPath(Window.ToSharedRef(), End);
    if (!StartPath.ContainsWidget(Source.Get()) || !EndPath.ContainsWidget(Target.Get()))
    {
        UE_LOG(LogTemp, Warning, TEXT("MechLab pointer could not hit %s at %s or %s at %s"),
            SourceTag, *Start.ToString(), TargetTag ? TargetTag : SourceTag, *End.ToString());
        return false;
    }
    const TSet<FKey> Pressed{EKeys::LeftMouseButton}, Released;
    Slate.RoutePointerMoveEvent(StartPath, MenuPointerEvent(Start, Slate.GetCursorPos(), Released, FKey()), false);
    Slate.RoutePointerDownEvent(StartPath, MenuPointerEvent(Start, Start, Pressed, EKeys::LeftMouseButton));
    bool bStarted = false;
    if (TargetTag)
    {
        const FVector2D Lift = Start + (End - Start).GetSafeNormal() * (Slate.GetDragTriggerDistance() + 2.f);
        Slate.RoutePointerMoveEvent(PaintedMenuPath(Window.ToSharedRef(), Lift), MenuPointerEvent(Lift, Start, Pressed, FKey()), false);
        bStarted = Slate.IsDragDropping();
        Slate.RoutePointerMoveEvent(EndPath, MenuPointerEvent(End, Lift, Pressed, FKey()), false);
    }
    Slate.RoutePointerUpEvent(EndPath, MenuPointerEvent(End, End, Released, EKeys::LeftMouseButton));
    return !TargetTag || bStarted;
}

// What a pilot does with the mouse wheel before clicking: when the tagged control's centre lies outside a scroll box that holds it
// (the weapon catalog is taller than its panel), that box scrolls it into view and the caller polls again on a later frame, once Slate
// has applied the scroll. A control outside every scroll box, or already in view, is reported at once. Nothing is clicked here; the
// click still goes through UseLabPointer's painted hit test.
bool RevealLabControl(const TSharedPtr<SWidget>& Lab, const TCHAR* Tag)
{
    const auto Control = FindLabControl(Lab, Tag);
    if (!Control) return false;
    const FVector2D Center = Control->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(.5, .5));
    static const FName ScrollType(TEXT("SScrollBox"));
    for (auto Ancestor = Control->GetParentWidget(); Ancestor; Ancestor = Ancestor->GetParentWidget())
    {
        if (Ancestor->GetType() != ScrollType || Ancestor->GetCachedGeometry().IsUnderLocation(Center)) continue;
        StaticCastSharedPtr<SScrollBox>(Ancestor)->ScrollDescendantIntoView(Control, false);
        return false;
    }
    return true;
}
}

// Exercises the actual cockpit binding, widget draft, persisted fit and fitted muzzle effects.
void FRangeControlSmoke::ScriptMechLab(bool bReload)
{
    using namespace TimberWolf;
    const auto HasTestFit = [this]
    {
        const auto& Fit = Arms().GetLoadout();
        return Fit.GetPreset(ERegion::LeftArm) == Armory::EPreset::B &&
            Fit.GetPreset(ERegion::RightTorso) == Armory::EPreset::EBMMM &&
            Fit.GetPreset(ERegion::Hull) == Armory::EPreset::None && Fit.HasAMS() &&
            Arms().MountedWeapon(0) == EWeapon::MachineGun && Arms().MountedWeapon(11) == EWeapon::MediumPulse &&
            Arms().MountedWeapon(12) == EWeapon::LRM20 && !Arms().MountedWeapon(13) &&
            !Arms().MountedWeapon(2) && !Arms().MountedWeapon(4) && !Arms().MountedWeapon(5) &&
            Arms().MountedWeapon(7) == EWeapon::LRM20 && Arms().MountedWeapon(8) == EWeapon::LRM20;
    };
    if (bReload)
    {
        Expect(TEXT("second process loads the saved physical slots, empty CT, inactive slots and automatic AMS"), HasTestFit);
        Expect(TEXT("second process restores the extra leg bin and its live capacity"), [this]
        {
            return Arms().GetLoadout().AmmoBins(ERegion::LeftLeg, Armory::EAmmo::MachineGun) == 1 &&
                Arms().RemainingAmmo(Armory::EAmmo::MachineGun) == StockMGAmmo + Armory::RoundsPerBin(Armory::EAmmo::MachineGun);
        });
        Expect(TEXT("the fitted defensive system receives ammunition on restart"), [this] { return Sys().AMSAmmo == 48; });
        Tap(EKeys::L);
        Do([this] { if (auto Lab = Pilot.GetMechLab()) { Lab->RestoreStarterFit(); Lab->ApplyDraft(); } });
        Expect(TEXT("starter restore rearms and removes the fitted AMS"), [this]
        {
            return Arms().GetLoadout().WeaponCount() == 9 && !Arms().GetLoadout().HasAMS() && Sys().AMSAmmo == 0 &&
                Arms().MountedWeapon(0) == EWeapon::ERLarge && Arms().MountedWeapon(5) == EWeapon::MachineGun &&
                !Arms().MountedWeapon(13) && Sys().Page == ERangePage::Cockpit;
        });
        return;
    }

    const auto Activate = [this](const TCHAR* Label, const TCHAR* RequiredButton = nullptr)
    {
        Do([this, Label, RequiredButton]
        {
            TSharedPtr<SWidget> Menu = Pilot.GetPauseMenu();
            if (!Menu) Menu = Pilot.GetHangar();
            if (RequiredButton && !FindMenuButton(Menu, RequiredButton)) return;
            const auto Button = FindMenuButton(Menu, Label);
            if (Button && Button->IsEnabled() && (Button->HasKeyboardFocus() ||
                FSlateApplication::Get().SetKeyboardFocus(Button, EFocusCause::Navigation)))
                TapHangarKey(EKeys::Enter);
            else
                UE_LOG(LogTemp, Warning, TEXT("Menu smoke could not activate %s"), Label);
        });
    };
    const auto CheckPage = [this](EHangarPage Page, const TCHAR* Description)
    {
        Expect(Description, [this, Page]
        {
            const auto Hangar = Pilot.GetHangar();
            return Hangar && Hangar->GetPage() == Page && Controller.bShowMouseCursor && UGameplayStatics::IsGamePaused(&Pilot);
        });
    };
    const auto Gesture = [this](const TCHAR* Source, const TCHAR* Target = nullptr)
    {
        Do([this, Source, Target] { Count = UseLabPointer(Pilot.GetMechLab(), Source, Target) ? 1 : 0; });
    };
    // An unnamed, optional step: it waits (up to a second) until a catalog row is scrolled into the visible list, and is never a check.
    // If the row cannot be shown, the following Gesture and its assertions fail exactly as before.
    const auto Reveal = [this](const TCHAR* Tag)
    {
        Steps.Add({FString(), nullptr, [this, Tag] { return RevealLabControl(Pilot.GetMechLab(), Tag); }, 1.f, false});
    };
    const auto CaptureUI = [this](const TCHAR* Filename)
    {
        Do([Filename]
        {
            FString Directory;
            if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
                FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, Filename), true, false);
        });
        Wait(.35f);
    };

    struct FObservedPreview
    {
        TWeakPtr<SRangeHangarViewport> View;
        TWeakObjectPtr<UWorld> World;
        FVector2D HomeCenter = FVector2D::ZeroVector;
        FVector2D BeforeDrag = FVector2D::ZeroVector;
        float BeforeYaw = 0.f;
        bool Dragged = false;
        uint64 LoadoutOpenFrame = 0;
        uint64 IdleRenderCount = 0;
    };
    const auto Observed = MakeShared<FObservedPreview>();
    // A catalog pick and a mount, in either order, or a drop on an occupied weapon hardpoint opens a placement review that
    // changes nothing until Lab.Placement.Confirm. A drag to an empty hardpoint and Compare.Fit stay direct.
    const auto Review = [this] { return FindLabControl(Pilot.GetHangar(), TEXT("Lab.Placement.Confirm")); };
    const auto Placement = [this](const TCHAR* Tag)
    {
        Do([this, Tag] { Count = UseLabPointer(Pilot.GetHangar(), Tag) ? 1 : 0; });
    };
    const auto DraftBefore = MakeShared<TOptional<Armory::FLoadout>>();
    const auto KeepDraft = [this, DraftBefore]
    {
        Do([this, DraftBefore] { if (const auto Lab = Pilot.GetMechLab()) *DraftBefore = Lab->GetDraft(); });
    };
    // The whole draft against the kept one: weapons, layouts, armor, ammunition and engine. Except may differ.
    const auto Unchanged = [this, DraftBefore](int32 Except = INDEX_NONE)
    {
        const auto Lab = Pilot.GetMechLab();
        if (!Lab || !DraftBefore->IsSet()) return false;
        const auto& Now = Lab->GetDraft();
        const auto& Kept = DraftBefore->GetValue();
        for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
            if (Mount != Except && (Now.IsActive(Mount) != Kept.IsActive(Mount) || !Armory::SameId(Now.ItemIdAt(Mount), Kept.ItemIdAt(Mount))))
                return false;
        for (const auto Region : MechChassis::AllRegions)
        {
            if (Now.GetPreset(Region) != Kept.GetPreset(Region) || Now.Armor(Region, false) != Kept.Armor(Region, false) ||
                Now.Armor(Region, true) != Kept.Armor(Region, true)) return false;
            for (const auto Kind : Armory::AmmoTypes)
                if (Now.AmmoBins(Region, Kind) != Kept.AmmoBins(Region, Kind)) return false;
        }
        return Now.GetEngine() == Kept.GetEngine();
    };
    ScriptHeavyBallisticFit();
    for (const auto Donor : {EHangarTestDonor::D, EHangarTestDonor::BH2, EHangarTestDonor::N})
    {
        const TCHAR* Name = Donor == EHangarTestDonor::D ? TEXT("TBR-D") : Donor == EHangarTestDonor::BH2 ? TEXT("TBR-BH2") : TEXT("TBR-N");
        const bool Offered = Donor == EHangarTestDonor::D ?
            OffersLayouts({{ERegion::LeftTorso, "MM"}, {ERegion::RightTorso, "MM"}}) :
            Donor == EHangarTestDonor::N ? OffersLayouts({{ERegion::LeftArm, "B"}, {ERegion::RightArm, "B"},
                {ERegion::LeftTorso, "EBBM"}, {ERegion::RightTorso, "EBBM"}}) :
            OffersLayouts({{ERegion::LeftTorso, "BMMM"}, {ERegion::RightTorso, "EBMMM"}});
        if (!Offered)
        {
            Do([Name] { LogSkippedLayouts(*FString::Printf(TEXT("the %s donor layout"), Name)); });
            continue;
        }
        const auto DraftPoints = MakeShared<TArray<FVector>>();
        Tap(EKeys::L);
        Do([this, Donor]
        {
            const auto Lab = Pilot.GetMechLab();
            if (!Lab) return;
            for (const auto Arm : {ERegion::LeftArm, ERegion::RightArm})
            {
                if (Donor == EHangarTestDonor::N) Lab->SetSectionVersion(Arm, "B");
                for (int32 Slot = 0; Slot < Armory::MountCount(Arm); ++Slot)
                    Lab->SetSocketWeapon(Arm, Slot, nullptr);
            }
            for (const auto Side : {ERegion::LeftTorso, ERegion::RightTorso})
            {
                const char* Preset = Donor == EHangarTestDonor::D ? "MM" : Donor == EHangarTestDonor::N ? "EBBM" :
                    Side == ERegion::LeftTorso ? "BMMM" : "EBMMM";
                Lab->SetSectionVersion(Side, Preset);
                for (int32 Local = 0; Local < Armory::MountCount(Side); ++Local)
                {
                    const auto Kind = Lab->GetDraft().MountKind(Armory::MountIndex(Side, Local));
                    if ((Donor == EHangarTestDonor::N && Kind == Armory::ESocketKind::Ballistic) ||
                        (Donor == EHangarTestDonor::BH2 && Kind != Armory::ESocketKind::Missile)) Lab->SetSocketWeapon(Side, Local, nullptr);
                    if (Donor != EHangarTestDonor::N && Kind == Armory::ESocketKind::Missile) Lab->SetSocketWeapon(Side, Local, Armory::LRM20.Id);
                }
            }
            if (Donor == EHangarTestDonor::BH2) Lab->SetSectionVersion(ERegion::Hull, "NONE");
            BudgetRackFit(*Lab);
        });
        if (Donor == EHangarTestDonor::BH2)
        {
            // Three LRM 20s use all twelve slots on each side. Carry the two bins in the empty arms.
            Gesture(TEXT("Lab.Bin.LeftTorso.LRM"), TEXT("Lab.Region.LeftArm"));
            Gesture(TEXT("Lab.Bin.RightTorso.LRM"), TEXT("Lab.Region.RightArm"));
        }
        Expect(*FString::Printf(TEXT("%s draft uses its measured donor meshes, exits and axes before Apply"), Name), [this, Donor, DraftPoints]
        {
            const auto Lab = Pilot.GetMechLab();
            const auto View = LiveHangarView(Pilot);
            return Lab && View && View->GetChassis() && Lab->HasPendingChanges() &&
                Arms().GetLoadout().GetPreset(ERegion::LeftTorso) != Lab->GetDraft().GetPreset(ERegion::LeftTorso) &&
                SampleHangarDonor(*View->GetChassis(), Lab->GetDraft(), [&View](int32 I) { return View->GetFittedModel(I); }, Donor, nullptr, *DraftPoints);
        });
        Do([this] { if (auto Lab = Pilot.GetMechLab()) Lab->ApplyDraft(); });
        Expect(*FString::Printf(TEXT("%s installed weapon geometry reproduces the draft's socket positions"), Name), [this, Donor, DraftPoints]
        {
            TArray<FVector> Installed;
            if (Pilot.GetMechLab() || !SampleHangarDonor(*Pilot.GetChassisMesh(), Arms().GetLoadout(),
                [this](int32 I) { return Pilot.GetFittedModel(I); }, Donor, &Pilot, Installed) || Installed.Num() != DraftPoints->Num()) return false;
            for (int32 I = 0; I < Installed.Num(); ++I)
                if (!Installed[I].Equals((*DraftPoints)[I], .05)) return false;
            return true;
        });
    }
    Tap(EKeys::L);
    Do([this] { if (auto Lab = Pilot.GetMechLab()) { Lab->RestoreStarterFit(); Lab->ApplyDraft(); } });
    Do([this] { Pilot.OpenHangarHome(); });
    CheckPage(EHangarPage::Home, TEXT("the hangar opens at Home and pauses the range"));
    Expect(TEXT("Home centers a rendered Timber Wolf in a separate world and keeps the pilot possessed"), [this, Observed]
    {
        const auto View = LiveHangarView(Pilot);
        const auto* Chassis = View ? View->GetChassis() : nullptr;
        const auto* GameViewport = Pilot.GetWorld()->GetGameViewport();
        if (!Chassis || !Chassis->IsRegistered() || !Chassis->GetSkinnedAsset() || Chassis == Pilot.GetChassisMesh() ||
            Chassis->GetSkinnedAsset() != Pilot.GetChassisMesh()->GetSkinnedAsset() || !View->GetPreviewWorld() ||
            Chassis->GetWorld() != View->GetPreviewWorld() || Chassis->GetWorld() == Pilot.GetWorld() ||
            !GameViewport || !GameViewport->bDisableWorldRendering || Controller.GetPawn() != &Pilot || Controller.GetViewTarget() != &Pilot ||
            !PreviewShowsWeapon(Pilot, 0, 0) || !View->ProjectPreviewPoint(Chassis->GetSocketLocation(TEXT("Pelvis")), Observed->HomeCenter)) return false;
        Observed->View = View;
        Observed->World = View->GetPreviewWorld();
        return FMath::Abs(Observed->HomeCenter.X - .5) < .14 && FMath::Abs(Observed->HomeCenter.Y - .5) < .19 &&
            EntirePreviewFits(*View);
    }, 4.f);
    Expect(TEXT("the bay expands for a tall chassis and a distant camera, then returns to stock without resizing the mech"), [this]
    {
        const auto View = LiveHangarView(Pilot);
        if (!View || !View->GetChassis() || !View->GetPreviewWorld()) return false;
        const FTransform Mech = View->GetChassis()->GetComponentTransform();
        for (TActorIterator<AActor> Actor(View->GetPreviewWorld()); Actor; ++Actor)
        {
            AActor& Stage = **Actor;
            const auto* Fixture = Stage.FindComponentByClass<URectLightComponent>();
            if (!Fixture) continue;
            const FBox Stock(FVector(-150., -200., 0.), FVector(150., 200., 700.));
            FBox Tall = Stock;
            Tall.Max.Z = 2200.;
            const FVector NearCamera(1100., 0., 400.);
            RangeHangarEnvironment::SetClearance(Stage, Stock, NearCamera);
            const FVector StockFixture = Fixture->GetComponentLocation();
            RangeHangarEnvironment::SetClearance(Stage, Tall, NearCamera);
            const double TallDistance = Fixture->GetComponentLocation().Size();
            const bool TallKeepsMech = View->GetChassis()->GetComponentTransform().Equals(Mech);
            RangeHangarEnvironment::SetClearance(Stage, Stock, FVector(10000., 0., 400.));
            const double DistantDistance = Fixture->GetComponentLocation().Size();
            const bool DistantKeepsMech = View->GetChassis()->GetComponentTransform().Equals(Mech);
            RangeHangarEnvironment::SetClearance(Stage, Stock, NearCamera);
            View->Orbit(0.f); // Refresh the live clearance for the actual viewport on its next tick.
            return TallDistance > StockFixture.Size() * 1.5 && DistantDistance > TallDistance &&
                Fixture->GetComponentLocation().Equals(StockFixture, .01) && TallKeepsMech && DistantKeepsMech;
        }
        return false;
    });
    CaptureUI(TEXT("HangarHome.png"));
    Activate(TEXT("SELECT MECH"));
    CheckPage(EHangarPage::Bays, TEXT("Select Mech opens the mech bays"));
    CaptureUI(TEXT("HangarBays.png"));
    const auto BayClick = [this](const TCHAR* Tag)
    {
        Do([this, Tag] { Count = UseLabPointer(Pilot.GetHangar(), Tag) ? 1 : 0; });
    };
    if (DragonSlayer::Installed())
    {
        BayClick(TEXT("Hangar.Class.Assault"));
        Expect(TEXT("the assault filter hides the owned Timber Wolf"), [this]
            { return Count && !FindLabControl(Pilot.GetHangar(), TEXT("Hangar.Select.1")); });
        BayClick(TEXT("Hangar.Class.All"));
    }
    BayClick(TEXT("Hangar.Select.1"));
    CheckPage(EHangarPage::Bays, TEXT("inspecting a bay leaves the roster open"));
    BayClick(TEXT("Hangar.OpenLoadout"));
    CheckPage(EHangarPage::Loadout, TEXT("Loadout opens the fitting workspace"));
    Do([Observed] { Observed->LoadoutOpenFrame = GFrameCounter; });
    ExpectMotion(TEXT("the fitted preview renders and settles"), [this, Observed]
    {
        const auto View = LiveHangarView(Pilot);
        if (!View || !View->GetRenderCount() || GFrameCounter - Observed->LoadoutOpenFrame < 16) return false;
        Observed->IdleRenderCount = View->GetRenderCount();
        return true;
    });
    Wait(.25f);
    Expect(TEXT("an idle Mech Lab reuses the rendered preview"), [this, Observed]
    {
        const auto View = LiveHangarView(Pilot);
        return View && View->GetRenderCount() == Observed->IdleRenderCount;
    });
    Gesture(TEXT("Lab.Filter.Compatible"));
    Gesture(TEXT("Lab.Region.LeftLeg"));
    Expect(TEXT("a leg selection still lists weapons for all hardpoints on the current Timber Wolf"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && Lab->GetSelectedSection() == ERegion::LeftLeg &&
            FindLabControl(Lab, TEXT("Lab.Warehouse.Weapon.LRM20")) &&
            FindLabControl(Lab, TEXT("Lab.Warehouse.Weapon.MachineGun")) &&
            FindLabControl(Lab, TEXT("Lab.Warehouse.Weapon.ERLargeLaser")) &&
            !FindLabControl(Lab, TEXT("Lab.Warehouse.Weapon.AMS"));
    });
    Gesture(TEXT("Lab.Filter.Compatible"));
    Gesture(TEXT("Lab.Socket.LeftArm.1"));
    Reveal(TEXT("Lab.Compare.ERLargeLaser"));
    Gesture(TEXT("Lab.Compare.ERLargeLaser"));
    Expect(TEXT("weapon comparison prices the swap without changing the draft or the flown mech"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        if (!Count || !Lab) return false;
        const auto Mass = FindLabControl(Lab, TEXT("Lab.Compare.ProjectedMass"));
        auto Proposed = Lab->GetDraft();
        if (!Mass || Lab->HasPendingChanges() || !Proposed.SetWeapon(2, Armory::ERLargeLaser.Id)) return false;
        const FString Total = FString::Printf(TEXT("%.2f / %d t"), Proposed.TotalTons(), Proposed.Chassis().MaxTons);
        return StaticCastSharedPtr<STextBlock>(Mass)->GetText().ToString().StartsWith(Total) &&
            Arms().MountedWeapon(2) == EWeapon::ERMedium;
    });
    Expect(TEXT("ER large comparison displays its native weapon portrait"), [this]
    {
        const auto Image = FindLabControl(Pilot.GetMechLab(), TEXT("Lab.Compare.Portrait"));
        const auto* Texture = FindObject<UTexture2D>(nullptr, TEXT("/Game/Switchyard/Weapons/Portraits/T_SM_ERLargeLaser.T_SM_ERLargeLaser"));
        if (!Image || !Texture || !Texture->GetResource()) return false;
#if WITH_EDITOR
        if (Texture->IsCompiling()) return false;
#endif
        return Image->GetCachedGeometry().GetLocalSize().GetMin() > 0.;
    }, 5.f);
    Wait(.1f);
    CaptureUI(TEXT("Lab-WeaponComparison.png"));
    Gesture(TEXT("Lab.Compare.Fit"));
    Expect(TEXT("fitting from comparison changes only the working hardpoint, with no review"), [this, Review]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && !Review() && Armory::SameId(Lab->GetDraft().ItemIdAt(2), Armory::ERLargeLaser.Id) &&
            Arms().MountedWeapon(2) == EWeapon::ERMedium;
    });
    // Another section first, so no mount is chosen: the pick waits for one, and the review only proposes.
    Gesture(TEXT("Lab.Region.RightArm"));
    KeepDraft();
    Reveal(TEXT("Lab.Warehouse.Weapon.ERMediumLaser"));
    Gesture(TEXT("Lab.Warehouse.Weapon.ERMediumLaser"));
    Expect(TEXT("a catalog pick alone changes nothing"), [this, Unchanged] { return Count && Unchanged(); });
    CaptureUI(TEXT("Lab-ChooseMount.png"));
    Gesture(TEXT("Lab.Socket.LeftArm.0"));
    Expect(TEXT("a catalog pick and then an occupied mount open a placement review without changing the draft or the flown mech"),
        [this, Review, Unchanged]
    {
        return Count && Review() && FindLabControl(Pilot.GetHangar(), TEXT("Lab.Placement.Cancel")) && Unchanged() &&
            Arms().MountedWeapon(0) == EWeapon::ERLarge;
    });
    CaptureUI(TEXT("Lab-PlacementReview.png"));
    Placement(TEXT("Lab.Placement.Cancel"));
    Expect(TEXT("cancelling the placement review clears it and leaves the draft exactly as it was"), [this, Review, Unchanged]
    {
        return Count && !Review() && Unchanged();
    });
    Gesture(TEXT("Lab.Socket.LeftArm.0"));
    KeepDraft();
    Reveal(TEXT("Lab.Warehouse.Weapon.ERMediumLaser"));
    Gesture(TEXT("Lab.Warehouse.Weapon.ERMediumLaser"));
    Expect(TEXT("an explicit mount and then a catalog pick open the review and leave the draft alone"), [this, Review, Unchanged]
    {
        return Count && Review() && Unchanged() && Arms().MountedWeapon(0) == EWeapon::ERLarge;
    });
    Placement(TEXT("Lab.Placement.Confirm"));
    Expect(TEXT("confirming the review fits the pick to the chosen mount and changes nothing else"), [this, Review, Unchanged]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && !Review() && Armory::SameId(Lab->GetDraft().ItemIdAt(0), Armory::ERMediumLaser.Id) && Unchanged(0) &&
            Arms().MountedWeapon(0) == EWeapon::ERLarge;
    });
    Gesture(TEXT("Lab.Placement.Move"));
    Gesture(TEXT("Lab.Socket.LeftArm.1"));
    Expect(TEXT("clicking Move / swap previews the exchange and leaves both fitted guns in place"), [this, Review]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && Review() && Armory::SameId(Lab->GetDraft().ItemIdAt(0), Armory::ERMediumLaser.Id) &&
            Armory::SameId(Lab->GetDraft().ItemIdAt(2), Armory::ERLargeLaser.Id);
    });
    Placement(TEXT("Lab.Placement.Cancel"));
    Gesture(TEXT("Lab.Socket.LeftArm.0"));
    Expect(TEXT("the Lab camera frames the same chassis to the right of its Home position"), [this, Observed]
    {
        const auto View = LiveHangarView(Pilot);
        FVector2D LabCenter;
        return View && View == Observed->View.Pin() && View->GetChassis() &&
            View->ProjectPreviewPoint(View->GetChassis()->GetSocketLocation(TEXT("Pelvis")), LabCenter) &&
            LabCenter.X > Observed->HomeCenter.X + .1 && LabCenter.X < .95 && FMath::Abs(LabCenter.Y - .5) < .21 &&
            EntirePreviewFits(*View);
    }, 3.f);
    Expect(TEXT("full-width fitting board uses the available workspace"), [this]
    {
        const auto Hangar = Pilot.GetHangar();
        const auto Arm = FindLabControl(Pilot.GetMechLab(), TEXT("Lab.Region.RightArm"));
        const auto Depot = FindLabControl(Pilot.GetMechLab(), TEXT("Lab.Warehouse.Return"));
        const auto Apply = FindMenuButton(Hangar, TEXT("APPLY & REARM"));
        if (!Hangar || !Arm || !Depot || !Apply) return false;
        const FGeometry& Frame = Hangar->GetCachedGeometry();
        const FVector2D Size = Frame.GetLocalSize();
        const auto Position = [&Frame, Size](const auto& Widget, FVector2D Corner)
        {
            return Frame.AbsoluteToLocal(Widget->GetCachedGeometry().GetAbsolutePositionAtCoordinates(Corner)) / Size;
        };
        const FVector2D First = Position(Arm, {0, 0});
        const FVector2D WarehouseEnd = Position(Depot, {1, 0});
        const FVector2D Last = Position(Apply, {1, 1});
        const bool bWide = Size.X >= 1.76 * Size.Y;
        return First.X > 0. && First.Y > 0. && WarehouseEnd.X > First.X && Last.X <= 1. && Last.Y <= 1. &&
            (!bWide || (First.X < .11 && WarehouseEnd.X > .90 && WarehouseEnd.X <= 1.01));
    });
    CaptureUI(TEXT("HangarLoadout.png"));
    Gesture(TEXT("Lab.TogglePreview"));
    Do([this, Observed]
    {
        const auto View = LiveHangarView(Pilot);
        if (!View || !View->GetChassis() || !View->ProjectPreviewPoint(View->GetChassis()->GetSocketLocation(TEXT("Forearm_R")), Observed->BeforeDrag)) return;
        Observed->BeforeYaw = View->GetOrbitDegrees();
        Observed->Dragged = DragHangarCamera(Pilot.GetHangar());
    });
    Expect(TEXT("dragging the open scene orbits the rendered camera and releases the pointer"), [this, Observed]
    {
        const auto View = LiveHangarView(Pilot);
        FVector2D After;
        return Observed->Dragged && View && View->GetChassis() && FMath::Abs(FMath::FindDeltaAngleDegrees(Observed->BeforeYaw, View->GetOrbitDegrees())) > 1.f &&
            View->ProjectPreviewPoint(View->GetChassis()->GetSocketLocation(TEXT("Forearm_R")), After) && FVector2D::Distance(After, Observed->BeforeDrag) > .002 &&
            Controller.GetViewTarget() == &Pilot && EntirePreviewFits(*View);
    }, 3.f);
    CaptureUI(TEXT("HangarOrbit.png"));
    Gesture(TEXT("Lab.Socket.LeftTorso.1"), TEXT("Lab.Warehouse.Return"));
    Expect(TEXT("removing the last left shoulder weapon hides its carrier only in the framed preview"), [this]
    {
        const auto View = LiveHangarView(Pilot);
        const auto* Skin = View ? View->GetChassis() : nullptr;
        const int32 Pod = Skin ? Skin->GetBoneIndex(TEXT("Pod_L")) : INDEX_NONE;
        return Count && Pod != INDEX_NONE && !Skin->IsBoneDrawn(Pod) && Pilot.GetChassisMesh()->IsBoneDrawn(Pod) &&
            Arms().MountedWeapon(7) == EWeapon::LRM20 && EntirePreviewFits(*View);
    });
    Activate(TEXT("Restore starter fit"));
    Expect(TEXT("restoring the starter fit returns the left launcher and its framed shoulder carrier"), [this]
    {
        const auto View = LiveHangarView(Pilot);
        const auto* Skin = View ? View->GetChassis() : nullptr;
        const int32 Pod = Skin ? Skin->GetBoneIndex(TEXT("Pod_L")) : INDEX_NONE;
        return Pod != INDEX_NONE && Skin->IsBoneDrawn(Pod) && PreviewShowsWeapon(Pilot, 7, 7) && EntirePreviewFits(*View);
    });
    Gesture(TEXT("Lab.Socket.Hull.0"), TEXT("Lab.Warehouse.Return"));
    Expect(TEXT("dragging a fitted weapon back to the warehouse clears only the draft hardpoint"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        const auto View = LiveHangarView(Pilot);
        const auto* PreviewGun = View ? View->GetFittedModel(5) : nullptr;
        const auto* PilotGun = Pilot.GetFittedModel(5);
        return Count && Lab && !Lab->GetDraft().WeaponAt(5) && Arms().MountedWeapon(5) == EWeapon::MachineGun &&
            View && (!PreviewGun || !PreviewGun->GetStaticMesh() || !PreviewGun->IsVisible()) && PilotGun && PilotGun->GetStaticMesh();
    });
    Gesture(TEXT("Lab.Warehouse.Weapon.MachineGun"), TEXT("Lab.Socket.Hull.0"));
    Expect(TEXT("a warehouse weapon dragged to an empty socket fits directly, with no review"), [this, Review]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && !Review() && Armory::SameId(Lab->GetDraft().ItemIdAt(5), Armory::MachineGun.Id) && PreviewShowsWeapon(Pilot, 5, 5);
    });
    Gesture(TEXT("Lab.Socket.Hull.0"), TEXT("Lab.Socket.RightArm.0"));
    Expect(TEXT("an incompatible drop preserves the weapon at both ends and cannot be confirmed"), [this, Review]
    {
        const auto Lab = Pilot.GetMechLab();
        const auto Confirm = Review();
        return Count && Lab && !Lab->HasPendingChanges() && (!Confirm || !Confirm->IsEnabled());
    });
    Do([this] { if (FindLabControl(Pilot.GetHangar(), TEXT("Lab.Placement.Cancel"))) UseLabPointer(Pilot.GetHangar(), TEXT("Lab.Placement.Cancel")); });
    KeepDraft();
    Gesture(TEXT("Lab.Socket.RightArm.1"), TEXT("Lab.Socket.LeftArm.0"));
    Expect(TEXT("dropping a fitted weapon on an occupied hardpoint asks before swapping"), [this, Review, Unchanged]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && Review() && Unchanged() && !Lab->HasPendingChanges();
    });
    Placement(TEXT("Lab.Placement.Confirm"));
    Expect(TEXT("both swapped arm meshes and the posed chassis stay inside the rendered view"), [this, Review]
    {
        const auto Lab = Pilot.GetMechLab();
        const auto View = LiveHangarView(Pilot);
        return Count && Lab && View && !Review() && EntirePreviewFits(*View) && Armory::SameId(Lab->GetDraft().ItemIdAt(0), Armory::ERMediumLaser.Id) &&
            Armory::SameId(Lab->GetDraft().ItemIdAt(3), Armory::ERLargeLaser.Id) && PreviewShowsWeapon(Pilot, 0, 3) &&
            PreviewShowsWeapon(Pilot, 3, 0) && Arms().MountedWeapon(0) == EWeapon::ERLarge && Arms().MountedWeapon(3) == EWeapon::ERMedium;
    });
    const auto InstalledPreview = [this] { return PreviewShowsWeapon(Pilot, 0, 0) && PreviewShowsWeapon(Pilot, 3, 3); };
    const auto VisitInstalled = [this, &Activate, InstalledPreview](const TCHAR* Label, EHangarPage Page, const TCHAR* Description)
    {
        Activate(Label);
        Expect(Description, [this, InstalledPreview, Page]
        {
            const auto Hangar = Pilot.GetHangar();
            return Hangar && Hangar->GetPage() == Page && InstalledPreview();
        });
    };
    VisitInstalled(TEXT("WEAPON GROUPS"), EHangarPage::Groups, TEXT("Weapon Groups shows the installed arm meshes while loadout edits are pending"));
    VisitInstalled(TEXT("HOME"), EHangarPage::Home, TEXT("Home shows the installed arm meshes"));
    VisitInstalled(TEXT("SELECT MECH"), EHangarPage::Bays, TEXT("the mech bays show the installed arm meshes"));
    Activate(TEXT("LOADOUT"));
    Expect(TEXT("returning to Loadout shows the two edited meshes again"), [this]
        { return Pilot.GetMechLab() && PreviewShowsWeapon(Pilot, 0, 3) && PreviewShowsWeapon(Pilot, 3, 0); });
    Gesture(TEXT("Lab.Pod.LeftArm"));
    Gesture(TEXT("Lab.Warehouse.Pod.LeftArm.B"), TEXT("Lab.Region.RightArm"));
    Expect(TEXT("an OmniPod for the opposite arm leaves both layouts intact"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && Lab->GetDraft().GetPreset(ERegion::RightArm) == Armory::EPreset::EE &&
            Lab->GetDraft().GetPreset(ERegion::LeftArm) == Armory::EPreset::EE;
    });
    Gesture(TEXT("Lab.Warehouse.Pod.LeftArm.B"), TEXT("Lab.Region.LeftArm"));
    Expect(TEXT("dropping an OmniPod rebuilds that section's hardpoints"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && Lab->GetDraft().GetPreset(ERegion::LeftArm) == Armory::EPreset::B &&
            Lab->GetDraft().MountKind(0) == Armory::ESocketKind::Ballistic;
    });
    Gesture(TEXT("Lab.Tab.Ammo"));
    Gesture(TEXT("Lab.Warehouse.Ammo.MG"), TEXT("Lab.Region.RightLeg"));
    Gesture(TEXT("Lab.Bin.RightLeg.MG"), TEXT("Lab.Region.LeftLeg"));
    Expect(TEXT("a fitted ammo bin moves between the legs without duplicating"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && Lab->GetDraft().AmmoBins(ERegion::RightLeg, Armory::EAmmo::MachineGun) == 0 &&
            Lab->GetDraft().AmmoBins(ERegion::LeftLeg, Armory::EAmmo::MachineGun) == 1;
    });
    CaptureUI(TEXT("HangarAmmo.png"));
    Gesture(TEXT("Lab.Bin.LeftLeg.MG"), TEXT("Lab.Warehouse.Return"));
    Expect(TEXT("returning an ammo bin removes it from that section"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && Lab->GetDraft().AmmoBins(ERegion::LeftLeg, Armory::EAmmo::MachineGun) == 0;
    });
    Gesture(TEXT("Lab.Warehouse.Ammo.MG"), TEXT("Lab.Region.LeftLeg"));
    Do([this] { Count = UseLabPointer(Pilot.GetHangar(), TEXT("Lab.Bin.LeftLeg.MG"), TEXT("Hangar.PilotAccount")) ? 1 : 0; });
    Expect(TEXT("dropping a bin on the hangar rail removes one bin from the draft"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && Lab->GetDraft().AmmoBins(ERegion::LeftLeg, Armory::EAmmo::MachineGun) == 0 &&
            Arms().GetLoadout().AmmoBins(ERegion::LeftLeg, Armory::EAmmo::MachineGun) == 0;
    });
    Do([this] { Count = UseLabPointer(Pilot.GetHangar(), TEXT("Lab.Socket.RightArm.0"), TEXT("Hangar.PilotAccount")) ? 1 : 0; });
    Expect(TEXT("dropping an equipped laser on the hangar rail clears its draft slot"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        const int32 Mount = Armory::MountIndex(ERegion::RightArm, 0);
        return Count && Lab && !Lab->GetDraft().WeaponAt(Mount) && Arms().MountedWeapon(Mount).has_value();
    });
    Activate(TEXT("Restore starter fit"));
    Expect(TEXT("restoring the starter draft restores both arm meshes in the preview"), InstalledPreview);
    Do([this] { if (auto Lab = Pilot.GetMechLab()) Lab->SetSocketWeapon(ERegion::LeftArm, 0, nullptr); });
    Activate(TEXT("TESTING GROUNDS"));
    Expect(TEXT("deployment keeps an unapplied draft open and the installed fit intact"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Lab && Lab->HasPendingChanges() && Arms().MountedWeapon(0) == EWeapon::ERLarge;
    });
    Activate(TEXT("Restore starter fit"));
    Activate(TEXT("WEAPON GROUPS"));
    CheckPage(EHangarPage::Groups, TEXT("Weapon Groups opens the group matrix"));
    CaptureUI(TEXT("HangarGroups.png"));

    Do([this] { Count = Arms().Groups.Has(0, 2); TapHangarKey(EKeys::Right); });
    Do([] { TapHangarKey(EKeys::RightControl); });
    Expect(TEXT("a keyboard edit enables Save while leaving the cockpit groups unchanged"), [this]
    {
        const auto Button = FindMenuButton(Pilot.GetHangar(), TEXT("SAVE"));
        return Button && Button->IsEnabled() && Arms().Groups.Has(0, 2) == (Count != 0);
    });
    Activate(TEXT("REVERT"));
    Expect(TEXT("Revert clears the edit and leaves the installed assignment intact"), [this]
    {
        const auto Button = FindMenuButton(Pilot.GetHangar(), TEXT("SAVE"));
        return Button && !Button->IsEnabled() && Arms().Groups.Has(0, 2) == (Count != 0);
    });
    Do([] { TapHangarKey(EKeys::RightControl); });
    Activate(TEXT("SAVE"));
    Expect(TEXT("Save updates the real cockpit group for the selected mount"), [this]
        { return Arms().Groups.Has(0, 2) != (Count != 0); });
    Activate(TEXT("TESTING GROUNDS"));
    Expect(TEXT("deployment releases cockpit input with the saved weapon groups"), [this]
    {
        return !Pilot.GetHangar() && !Controller.bShowMouseCursor && !UGameplayStatics::IsGamePaused(&Pilot) &&
            Sys().Page == ERangePage::Cockpit && Arms().Groups.Has(0, 2) != (Count != 0);
    });
    Expect(TEXT("deployment releases the preview and returns rendering to the pilot's active cockpit"), [this, Observed]
    {
        const auto* GameViewport = Pilot.GetWorld()->GetGameViewport();
        const auto* World = Observed->World.Get();
        return !Observed->View.IsValid() && (!World || !GEngine->GetWorldContextFromWorld(World)) &&
            GameViewport && !GameViewport->bDisableWorldRendering && Controller.GetPawn() == &Pilot &&
            Controller.GetViewTarget() == &Pilot && Controller.PlayerCameraManager &&
            FVector::Dist(Controller.PlayerCameraManager->GetCameraLocation(), Pilot.GetSightOrigin()) < 30.;
    }, 3.f);
    Do([this] { Pilot.OpenHangarHome(); });
    Activate(TEXT("WEAPON GROUPS"));
    Do([] { TapHangarKey(EKeys::Right); });
    Do([] { TapHangarKey(EKeys::RightControl); });
    Activate(TEXT("SAVE"));
    Do([] { TapHangarKey(EKeys::Escape); });
    Expect(TEXT("reopening the matrix restores the saved group and Escape returns to the cockpit"), [this]
    {
        return !Pilot.GetHangar() && !UGameplayStatics::IsGamePaused(&Pilot) && Sys().Page == ERangePage::Cockpit &&
            Arms().Groups.Has(0, 2) == (Count != 0);
    });

    const auto PauseCommands = [this]
    {
        return Sys().Page == ERangePage::Pause && !Pilot.GetHangar() && UGameplayStatics::IsGamePaused(&Pilot) &&
            Controller.bShowMouseCursor && FindMenuButton(Pilot.GetPauseMenu(), TEXT("RESUME GAME")).IsValid();
    };
    Tap(EKeys::Escape);
    Expect(TEXT("in-range Escape opens the training pause commands over the cockpit"), PauseCommands);
    Expect(TEXT("the cockpit HUD stays enabled and the pause commands sit at lower left"), [this]
    {
        const auto Menu = Pilot.GetPauseMenu();
        const auto Resume = FindMenuButton(Menu, TEXT("RESUME GAME"));
        if (!Resume || !Controller.GetHUD() || !Controller.GetHUD()->bShowHUD || !Sys().bHud ||
            Sys().bThirdPerson || Sys().bSpectator || Pilot.InArtView() || Controller.GetViewTarget() != &Pilot) return false;
        const FGeometry& Frame = Menu->GetCachedGeometry();
        const FGeometry& Button = Resume->GetCachedGeometry();
        const FVector2D Size = Frame.GetLocalSize();
        const FVector2D Center = Frame.AbsoluteToLocal(Button.GetAbsolutePositionAtCoordinates(FVector2D(.5, .5)));
        return Button.GetLocalSize().X > 0 && Center.X > 0 && Center.X < Size.X * .4 && Center.Y > Size.Y * .5 && Center.Y < Size.Y;
    });
    CaptureUI(TEXT("TrainingPause.png"));
    Do([this]
    {
        const auto Button = FindMenuButton(Pilot.GetPauseMenu(), TEXT("RESUME GAME"));
        Number = Button ? Button->GetCachedGeometry().GetAbsoluteSize().X : 0.f;
    });
    Activate(TEXT("SETTINGS"));
    Expect(TEXT("Settings offers Back and Apply while the range stays paused"), [this]
    {
        const auto Menu = Pilot.GetPauseMenu();
        return UGameplayStatics::IsGamePaused(&Pilot) && FindMenuButton(Menu, TEXT("BACK")) && FindMenuButton(Menu, TEXT("APPLY"));
    });
    Activate(TEXT("100%"));
    Activate(TEXT("BACK"));
    Expect(TEXT("Back discards the pending scale change and restores the training commands"), [this, PauseCommands]
        { return PauseCommands() && RangeMenuLayout::LoadScalePercent() == 100; });
    Activate(TEXT("SETTINGS"));
    Activate(TEXT("100%"));
    Activate(TEXT("APPLY"));
    Expect(TEXT("applying menu scale enlarges the painted controls and persists the preference"), [this, PauseCommands]
    {
        const auto Button = FindMenuButton(Pilot.GetPauseMenu(), TEXT("RESUME GAME"));
        return PauseCommands() && RangeMenuLayout::LoadScalePercent() == 115 && Number > 0.f &&
            Button->GetCachedGeometry().GetAbsoluteSize().X > Number * 1.04f;
    });
    Activate(TEXT("SETTINGS"));
    Activate(TEXT("115%"));
    Activate(TEXT("130%"));
    Activate(TEXT("APPLY"));
    Expect(TEXT("restoring default scale restores the original command width"), [this, PauseCommands]
    {
        const auto Button = FindMenuButton(Pilot.GetPauseMenu(), TEXT("RESUME GAME"));
        return PauseCommands() && RangeMenuLayout::LoadScalePercent() == 100 &&
            FMath::IsNearlyEqual(Button->GetCachedGeometry().GetAbsoluteSize().X, Number, 1.f);
    });
    const auto CheckConfirmation = [this, &Activate](const TCHAR* Command, const TCHAR* Description)
    {
        // The confirmation uses the same label as its command. Only activate it on the main pause page.
        Activate(Command, TEXT("RESUME GAME"));
        Expect(Description, [this, Command]
        {
            const auto Menu = Pilot.GetPauseMenu();
            const auto Back = FindMenuButton(Menu, TEXT("BACK"));
            return UGameplayStatics::IsGamePaused(&Pilot) && Back && Back->HasKeyboardFocus() && FindMenuButton(Menu, Command);
        });
        Activate(TEXT("BACK"));
    };
    CheckConfirmation(TEXT("QUIT MATCH"), TEXT("Quit Match asks for confirmation with Back focused"));
    Expect(TEXT("Back from Quit Match keeps the pilot in the paused range"), PauseCommands);
    CheckConfirmation(TEXT("EXIT GAME"), TEXT("Exit Game asks for confirmation with Back focused"));
    Expect(TEXT("Back from Exit Game restores the in-range commands"), PauseCommands);
    Activate(TEXT("MECHLAB"));
    Expect(TEXT("the pause menu opens a focused Mech Lab with the starter configuration"), [this]
    {
        return UGameplayStatics::IsGamePaused(&Pilot) && Controller.bShowMouseCursor && Pilot.GetMechLab() &&
            Sys().Page == ERangePage::MechLab && Pilot.GetMechLab()->GetDraft().WeaponCount() == 9;
    });
    Do([this]
    {
        if (auto Lab = Pilot.GetMechLab()) Lab->SetSectionVersion(ERegion::RightTorso,"EBMMM");
        TapHangarKey(EKeys::Escape);
    });
    Expect(TEXT("Escape discards the draft and returns to the paused range"), [this]
    {
        return !Pilot.GetMechLab() && !Pilot.GetHangar() && Pilot.GetPauseMenu() && Sys().Page == ERangePage::Pause && UGameplayStatics::IsGamePaused(&Pilot) &&
            Arms().GetLoadout().GetPreset(ERegion::RightTorso) == Armory::EPreset::BM;
    });
    Do([] { TapHangarKey(EKeys::L); });
    CheckPage(EHangarPage::Loadout, TEXT("the training pause shortcut opens the MechLab"));
    Do([] { TapHangarKey(EKeys::Escape); });
    Expect(TEXT("canceling the paused MechLab restores the training commands"), PauseCommands);
    Activate(TEXT("RESUME GAME"));
    Expect(TEXT("Resume Game releases the cursor and unpauses the cockpit"), [this]
    {
        return !Pilot.GetPauseMenu() && !Pilot.GetHangar() && !Controller.bShowMouseCursor &&
            !UGameplayStatics::IsGamePaused(&Pilot) && Sys().Page == ERangePage::Cockpit;
    });
    if (!OffersLayouts({{ERegion::LeftArm, "B"}, {ERegion::LeftTorso, "AM"}, {ERegion::Hull, "NONE"}, {ERegion::RightTorso, "EBMMM"}}))
    {
        Do([] { LogSkippedLayouts(TEXT("the Warrant, C and BH2 training refit")); });
        return;
    }
    Tap(EKeys::L);
    Do([this]
    {
        if (auto Lab = Pilot.GetMechLab())
        {
            bool bOk = Lab->SetSectionVersion(ERegion::LeftArm,"B") &&
                Lab->SetSocketWeapon(ERegion::LeftArm,0,Armory::MachineGun.Id) &&
                Lab->SetSectionVersion(ERegion::LeftTorso,"AM") &&
                Lab->SetSocketWeapon(ERegion::LeftTorso,0,"AMS") &&
                Lab->SetSocketWeapon(ERegion::LeftTorso,1,Armory::LRM20.Id) &&
                Lab->SetSectionVersion(ERegion::Hull,"NONE") &&
                Lab->SetSectionVersion(ERegion::RightTorso,"EBMMM");
            const char* WeaponsToFit[] = {Armory::MachineGun.Id, Armory::LRM20.Id,
                Armory::MediumPulseLaser.Id, Armory::LRM20.Id, nullptr};
            for (int32 Slot = 0; Slot < 5; ++Slot)
                bOk &= Lab->SetSocketWeapon(ERegion::RightTorso,Slot, WeaponsToFit[Slot]);
            bOk &= !Lab->SetSectionVersion(ERegion::LeftArm,"MM") &&
                !Lab->SetSocketWeapon(ERegion::RightTorso,4,Armory::ERLargeLaser.Id);
            Lab->SelectSection(ERegion::RightTorso);
            Count = bOk ? 1 : 0;
        }
    });
    Expect(TEXT("the lab fits genuine Warrant, C and BH2 layouts and rejects incompatible choices"), [this]
    {
        return Count == 1 && Pilot.GetMechLab() && Pilot.GetMechLab()->GetDraft().IsValid() &&
            Arms().MountedWeapon(0) == EWeapon::ERLarge;
    });
    CaptureUI(TEXT("MechLab.png"));
    Gesture(TEXT("Lab.Tab.Ammo"));
    Gesture(TEXT("Lab.Warehouse.Ammo.MG"), TEXT("Lab.Region.LeftLeg"));
    Expect(TEXT("training-ground refit stages an extra MG bin in the left leg"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && Lab->GetDraft().AmmoBins(ERegion::LeftLeg, Armory::EAmmo::MachineGun) == 1 &&
            Arms().RemainingAmmo(Armory::EAmmo::MachineGun) == StockMGAmmo;
    });
    Do([this] { if (auto Lab = Pilot.GetMechLab()) { BudgetRackFit(*Lab); Lab->ApplyDraft(); } });
    Expect(TEXT("Apply installs and rearms every active location and returns cockpit input"), [this,HasTestFit]
    {
        return HasTestFit() && !UGameplayStatics::IsGamePaused(&Pilot) && !Controller.bShowMouseCursor &&
            !Pilot.GetMechLab() && Sys().Page == ERangePage::Cockpit && Sys().AMSAmmo == 48;
    });
    Expect(TEXT("range targets retain their starter armament"), [this]
    {
        return Target.GetArsenal().MountedWeapon(0) == EWeapon::ERLarge &&
            !Target.GetArsenal().MountedWeapon(13) && !Target.GetArsenal().GetLoadout().HasAMS();
    });
    Tap(EKeys::Tilde);
    Expect(TEXT("a fitted TBR-C anti-missile system can be inhibited outside the equipment drill"),
        [this] { return !Sys().bRig && !Sys().bAMS; });
    Tap(EKeys::Tilde);
    Do([this]
    {
        const auto& LeftTorso = Pilot.GetDamageModel().GetHealth(ERegion::LeftTorso);
        Pilot.ApplyWeaponDamage(ERegion::LeftTorso, LeftTorso.FrontArmor + LeftTorso.Structure, MechChassis::EArmorFacing::Front);
    });
    Expect(TEXT("losing the fitted AMS torso takes missile defense offline"), [this]
    {
        return Pilot.GetDamageModel().IsDisabled(ERegion::LeftTorso) && Sys().AMSAmmo == 0;
    });
    Tap(EKeys::F6);
    Expect(TEXT("repairing the AMS torso restores its installed magazine"), [this]
    {
        return !Pilot.GetDamageModel().IsDisabled(ERegion::LeftTorso) && Sys().bAMS && Sys().AMSAmmo > 0 &&
            Sys().AMSAmmo == Arms().RemainingAmmo(Armory::EAmmo::AMS);
    });
    Tap(EKeys::F2);
    Tap(EKeys::Three);
    Expect(TEXT("the refitted pulse laser emits from the additional right torso socket"), [this]
    {
        FVector Start, End;
        return Pilot.GetActiveBeamSegment(11, Start, End) && Start.Equals(Pilot.GetMuzzleLocation(11), .5) &&
            FVector::DistSquared(Start,End) > 100. && !Pilot.GetActiveBeamSegment(4, Start, End);
    });
    Tap(EKeys::Five);
    Expect(TEXT("the three fitted launchers expend sixty rounds, across both side torsos"), [this]
    {
        return Pilot.GetWeaponGroupStatus(5).Ammo == StockLRMAmmo-60 && Started(7) && Started(8) && Started(12) && !Started(13);
    });
    Tap(EKeys::Four);
    Expect(TEXT("the Warrant arm machine gun fires from its reassigned group"), [this]
    {
        return Arms().RemainingAmmo(Armory::EAmmo::MachineGun) < StockMGAmmo + Armory::RoundsPerBin(Armory::EAmmo::MachineGun) && Started(0);
    });
    Tap(EKeys::F6);
    Expect(TEXT("repair keeps the custom fit and replenishes its ammunition"), [this,HasTestFit]
    {
        return HasTestFit() && Arms().RemainingAmmo(Armory::EAmmo::MachineGun) == StockMGAmmo + Armory::RoundsPerBin(Armory::EAmmo::MachineGun) && Arms().Ammo(EWeapon::LRM20) == StockLRMAmmo &&
            Pilot.GetMissilesInFlight() == 0;
    });
}
