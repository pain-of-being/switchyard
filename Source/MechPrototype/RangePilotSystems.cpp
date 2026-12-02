#include "RangePilotSystems.h"
#include "RangeWalker.h"
#include "RangeClassicAudio.h"
#include "TimberWolfMeshComponent.h"

#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RangeCanyonBattle.h"
#include "RangeGameMode.h"
#include "RangeDuelWalker.h"
#include "Misc/App.h"
#include "UObject/ConstructorHelpers.h"

using MechChassis::ERegion;

void FRangePilotSystems::TogglePower()
{
    if (Power == ERangePower::Ejected) return;
    const bool bStart = Power == ERangePower::Offline || Power == ERangePower::Stopping;
    const bool bReversing = Power == ERangePower::Starting || Power == ERangePower::Stopping;
    PowerSecondsLeft = bReversing ? PowerTransitionSeconds - PowerSecondsLeft : PowerTransitionSeconds;
    Power = bStart ? ERangePower::Starting : ERangePower::Stopping;
    AdvancePower(0.f);
}

void FRangePilotSystems::AdvancePower(float DeltaSeconds)
{
    if (Power != ERangePower::Starting && Power != ERangePower::Stopping) return;
    PowerSecondsLeft = FMath::Max(0.f, PowerSecondsLeft - DeltaSeconds);
    if (PowerSecondsLeft == 0.f)
        Power = Power == ERangePower::Starting ? ERangePower::Online : ERangePower::Offline;
}

void ARangeWalker::SetupPilotComponents()
{
    CockpitLight = CreateDefaultSubobject<USpotLightComponent>(TEXT("CockpitLamp"));
    CockpitLight->SetupAttachment(Sight);
    CockpitLight->SetRelativeLocation(FVector(40, 0, -10));
    CockpitLight->SetIntensity(800000.f);
    CockpitLight->SetAttenuationRadius(6500.f);
    CockpitLight->SetOuterConeAngle(32.f);
    CockpitLight->SetInnerConeAngle(18.f);
    CockpitLight->SetLightColor(FLinearColor(1.f, .86f, .68f));
    CockpitLight->SetCastShadows(false);
    CockpitLight->SetVisibility(false);
    Scope = CreateDefaultSubobject<USceneCaptureComponent2D>(TEXT("AdvancedOptic"));
    Scope->SetupAttachment(Sight);
    Scope->bCaptureEveryFrame = Scope->bCaptureOnMovement = false;
    Scope->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
    Scope->FOVAngle = 2.f;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/Game/Switchyard/Chassis/M_CockpitOptics.M_CockpitOptics"));
    OpticsMaterial = Material.Object;
}

void ARangeWalker::InitPilotSystems()
{
    if (OpticsMaterial) OpticsInstance = UMaterialInstanceDynamic::Create(OpticsMaterial, this);
}

bool ARangeWalker::ReactorOnline() const
{
    return Systems.Power == ERangePower::Online && !Arsenal.Shutdown &&
        !Damage.IsMechDestroyed();
}

bool ARangeWalker::CanUseSensors() const
{
    // Sensors, targeting and weapons stay dark until the cold start's report ends.
    return ReactorOnline() && !IsStartupMovementLocked() && !Systems.bSpectator && !InArtView();
}

bool ARangeWalker::CanOperateWeapons() const
{
    return CanUseSensors() && Systems.Page == ERangePage::Cockpit;
}

bool ARangeWalker::IsSensorContact() const
{
    const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    return IsSensorContact(Range ? Range->GetRangeTarget() : nullptr);
}

bool ARangeWalker::IsSensorContact(const ARangeWalker* Target) const
{
    if (!CanUseSensors() || !IsValid(Target) || Target == this || Target->Damage.IsMechDestroyed()) return false;
    if (const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>())
    {
        if (const auto* Battle = Range->GetCanyonBattle(); Battle && !Battle->Opponents(this, Target)) return false;
        return HasPersonalSensorContact(*Range, *Target) || Range->HasAlliedSpot(*this, *Target);
    }
    const auto* Duel = Cast<ARangeDuelWalker>(this);
    return Duel && Duel->CanSeePilot(Target);
}

bool ARangeWalker::HasPersonalSensorContact(const ARangeGameMode& Range, const ARangeWalker& Target) const
{
    if (Systems.UavLeft > 0.f && FVector::DistSquared2D(Target.GetActorLocation(), Systems.UavOrigin) <= FMath::Square(RangeSensors::UavRangeCm)) return true;
    if (!InDirectSensorRange(Target.GetActorLocation())) return false;
    // The scanner, minimap, contact card and weapon seeker read the same contact in a frame.
    if (SensorSightFrame != GFrameCounter)
    {
        SensorSightFrame = GFrameCounter;
        SensorSight.Reset();
    }
    if (const bool* Visible = SensorSight.Find(&Target)) return *Visible;
    const bool Visible = HasDirectSensorSight(Range, Target);
    SensorSight.Add(&Target, Visible);
    return Visible;
}

bool ARangeWalker::HasDirectSensorSight(const ARangeGameMode& Range, const ARangeWalker& Target) const
{
    const FVector Eye = GetSightOrigin();
    // Each collision BVH root encloses all of its posed triangles. Include the same
    // fitted-mesh bounds used by IntersectBody, including high racks and extended barrels.
    FBox Envelope = Target.GetChassisMesh()->GetSurfaceWorldBounds();
    for (const auto& Model : Target.FittedModels)
        if (Model && Model->GetStaticMesh()) Envelope += Model->Bounds.GetBox();
    // The 1.4.139 client tests an upper-body point against its unzoomed aim before tracing for visibility.
    // Its normalized dot threshold is strictly greater than 0.5 (60 degrees from the forward axis).
    const FVector UpperBody = Envelope.IsValid ? Envelope.GetCenter() + FVector(0., 0., .5 * Envelope.GetExtent().Z) :
        Target.GetRegionCenter(ERegion::Cockpit);
    if (FVector::DotProduct((UpperBody - Eye).GetSafeNormal(), GetWeaponAimDirection()) <= .5) return false;
    if (Envelope.IsValid) Envelope = Envelope.ExpandBy(2.);
    const double Near = Envelope.IsValid ? FMath::Sqrt(Envelope.ComputeSquaredDistanceToPoint(Eye)) : 0.;
    const FCollisionQueryParams CoverQuery(SCENE_QUERY_STAT(SensorTerrain), true, this);
    const auto SeesMetal = [&](const FVector& End)
    {
        const FVector Span = End - Eye;
        if (Envelope.IsValid && !FMath::LineBoxIntersection(Envelope, Eye, End, Span)) return false;
        // Cover nearer than every possible target surface rules out this ray only.
        // All other rays still resolve the first real plate, terrain, or intervening mech.
        if (Near > 0. && GetWorld()->LineTraceTestByChannel(Eye, Eye + Span.GetSafeNormal() * FMath::Min(Near, Span.Size()),
            ECC_Visibility, CoverQuery)) return false;
        return Range.TraceRange(Eye, End, this).Walker == &Target;
    };

    // A ridge can hide the spine while a shoulder rack clears it. Extend each probe through
    // its sample so a hollow muzzle or a joint outside the skin needs visible metal behind it.
    const auto HitsTarget = [&](const FVector& Sample)
    {
        const FVector Beyond = Sample + (Sample - Eye).GetSafeNormal() * Target.ActualHalfHeight();
        return SeesMetal(Beyond);
    };
    for (ERegion Region : {ERegion::Hull, ERegion::Cockpit, ERegion::LeftTorso, ERegion::RightTorso, ERegion::LeftArm,
                          ERegion::RightArm, ERegion::LeftLeg, ERegion::RightLeg})
    {
        if (!Target.IsSectionShed(Region) && HitsTarget(Target.GetRegionCenter(Region))) return true;
    }
    for (ERegion Region : {ERegion::Cockpit, ERegion::LeftTorso, ERegion::RightTorso})
    {
        if (Target.IsSectionShed(Region)) continue;
        const auto& Section = MechChassis::GetRegionDefinition(Target.Damage.Definition(), Region);
        const FVector Roof = Target.GetRegionCenter(Region) + FVector::UpVector * (.75 * Section.HalfExtents.Z);
        if (HitsTarget(Roof)) return true;
    }
    for (int32 Index = 0; Index < Target.FittedModels.Num(); ++Index)
    {
        const auto* Model = Target.GetFittedModel(Index);
        if (Model && Model->GetStaticMesh() && !Target.IsSectionShed(Target.GetArsenal().GetLoadout().RegionForMount(Index)) &&
            HitsTarget(Model->Bounds.Origin)) return true;
    }
    // Selecting or holding a fine edge under either reticle also works between the sample points.
    if (SeesMetal(Eye + GetWeaponAimDirection() * GetSightRange())) return true;
    return !IsArmLocked() && SeesMetal(Eye + GetSightDirection() * GetSightRange());
}

double ARangeWalker::SensorRangeCm() const
{
    // The range rig places the pilot in the field of an unskilled 2017 ECM.
    return RangeSensors::DirectRangeCm * (Systems.bRig && !Systems.bCounter ? .7 : 1.);
}

bool ARangeWalker::InDirectSensorRange(const FVector& Point) const
{
    return FVector::DistSquared2D(GetActorLocation(), Point) <= FMath::Square(SensorRangeCm());
}

void ARangeWalker::Notice(const FString& Text)
{
    Systems.Notice = Text;
    Systems.NoticeUntil = GetWorld()->GetRealTimeSeconds() + 3.;
}

void ARangeWalker::ClearPilotInput()
{
    DriveInput = SteerInput = 0.f;
    PendingCockpitAim = FVector2D::ZeroVector;
    CockpitTurn = FVector2D::ZeroVector;
    HeldFireSlots = 0;
    bInvertArmLock = false;
    Systems.bJets = Systems.bMasc = Systems.bScoreboard = Systems.bTargetOverlay = false;
    ObserverForward = ObserverRight = ObserverUp = 0.f;
    bObserverBoost = bObserverRising = bObserverFalling = false;
    EndFreeLook();
}

void ARangeWalker::ResetPilotSystems()
{
    ResetCockpitAlerts();
    auto& S = Systems;
    if (S.bSpectator) SetSpectator(false);
    ClearPilotInput();
    SetOptic(ERangeOptic::Day);
    SetScope(false);
    S.Power = ERangePower::Online;
    S.bStealth = S.bCounter = false;
    bHeatOverride = false;
    S.PowerSecondsLeft = S.CoolLeft = S.UavLeft = S.EnemyLock = S.Stress = 0.f;
    S.Interceptions = S.IncomingHits = 0;
    S.IncomingTime = -1.f;
    S.Fuel = 1.f;
    RearmMissileDefense();
    for (int32& Charge : S.Charges) Charge = S.bRig ? 1 : 0;
    S.Charges[4] = 0; // The rig carries four consumables. The fifth inventory slot is empty.
    Strikes.Reset();
}

void ARangeWalker::SetOptic(ERangeOptic Next)
{
    Systems.Optic = Next;
    // Desaturate before the sensor pass so reflected light and bloom share the chosen palette.
    for (auto* Settings : {&Sight->PostProcessSettings, &Scope->PostProcessSettings})
    {
        Settings->bOverride_ColorSaturation = Next != ERangeOptic::Day;
        Settings->ColorSaturation = FVector4(0.f,0.f,0.f,1.f);
    }
    if (OpticsInstance)
    {
        OpticsInstance->SetScalarParameterValue(TEXT("Mode"), Next == ERangeOptic::Night ? 2.f : 1.f);
        const float Weight = Next == ERangeOptic::Day ? 0.f : 1.f;
        Sight->PostProcessSettings.AddBlendable(OpticsInstance, Weight);
        Scope->PostProcessSettings.AddBlendable(OpticsInstance, Weight);
    }
}

void ARangeWalker::ToggleAdvancedZoom()
{
    if (Systems.bThirdPerson) Notice(TEXT("Advanced zoom requires cockpit view"));
    else if (Systems.bAdvancedZoom || CanUseSensors()) SetScope(!Systems.bAdvancedZoom);
}

void ARangeWalker::SetScope(bool bEnabled)
{
    if (bEnabled && !ScopeTexture)
    {
        ScopeTexture = NewObject<UTextureRenderTarget2D>(this);
        ScopeTexture->RenderTargetFormat = RTF_RGBA8;
        ScopeTexture->InitAutoFormat(512, 512);
        ScopeTexture->UpdateResourceImmediate(true);
        Scope->TextureTarget = ScopeTexture;
        Scope->HideActorComponents(this);
    }
    Systems.bAdvancedZoom = bEnabled;
    if (bEnabled) UpdateScopeFov();
    SyncScopeCapture();
}

bool ARangeWalker::IsScopePanelShown() const
{
    const auto& S = Systems;
    if (!S.bAdvancedZoom || !ScopeTexture || !S.bHud || S.bThirdPerson || bBenchmarkCamera ||
        (S.Page != ERangePage::Cockpit && S.Page != ERangePage::Pause) || !CanUseSensors()) return false;
    const auto* PC = SeatObserver.IsValid() ? SeatObserver.Get() : Cast<APlayerController>(GetController());
    const auto* HUD = PC && PC->IsLocalController() && PC->GetViewTarget() == this ? PC->GetHUD() : nullptr;
    return HUD && HUD->bShowHUD;
}

void ARangeWalker::SyncScopeCapture()
{
    const bool bShow = IsScopePanelShown();
    if (Scope->bCaptureEveryFrame == bShow) return;
    Scope->bCaptureEveryFrame = bShow;
    if (bShow)
    {
        // The pilot may have moved while the panel was hidden. Refresh even if its component tick is paused.
        Scope->bCameraCutThisFrame = true;
        Scope->CaptureSceneDeferred();
    }
}

void ARangeWalker::UpdateScopeFov()
{
    const auto* PC = SeatObserver.IsValid() ? SeatObserver.Get() : Cast<APlayerController>(GetController());
    if (!PC) return;
    int32 Width = 0, Height = 0;
    PC->GetViewportSize(Width, Height);
    if (Width <= 0 || Height <= 0) return;
    const float ScopePixels = RangeScopeWidth * RangeHudScale(Width, Height);
    const float BaseTangent = FMath::Tan(FMath::DegreesToRadians(GetCockpitVerticalFov() * 0.5f));
    // Horizontal focal length sets the scale on both axes; the HUD crops the square capture vertically.
    const float ScopeTangent = BaseTangent * (ScopePixels / Height) / RangeScopeMagnification;
    Scope->FOVAngle = 2.f * FMath::RadiansToDegrees(FMath::Atan(ScopeTangent));
}

void ARangeWalker::SetSpectator(bool bEnabled)
{
    auto* PC = Cast<APlayerController>(GetController());
    if (!PC || !ObserverInput || Systems.bSpectator == bEnabled) return;
    ClearPilotInput();
    Systems.bSpectator = bEnabled;
    PC->bShowMouseCursor = false;
    if (bEnabled)
    {
        FullStop();
        Systems.bOrbit = false;
        SetScope(false);
        ObserverPosition = GetSightOrigin() - GetActorForwardVector() * 1200.f + FVector(0, 0, 750);
        ObserverRotation = (GetRegionCenter(ERegion::Hull) - ObserverPosition).Rotation();
        PC->PushInputComponent(ObserverInput);
    }
    else PC->PopInputComponent(ObserverInput);
}

void ARangeWalker::ObserverYaw(float Value)
{
    const auto* PC = Cast<APlayerController>(GetController());
    if (PC && !PC->bShowMouseCursor) ObserverRotation.Yaw = FRotator::NormalizeAxis(ObserverRotation.Yaw + Value*.16f);
}

void ARangeWalker::ObserverPitch(float Value)
{
    const auto* PC = Cast<APlayerController>(GetController());
    if (PC && !PC->bShowMouseCursor) ObserverRotation.Pitch = FMath::Clamp(ObserverRotation.Pitch + Value*.16f,-86.f,86.f);
}

void ARangeWalker::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
    Super::CalcCamera(DeltaTime, OutResult);
    // Chase and observer reuse this pawn as the view target, so switching modes does not call BecomeViewTarget.
    const auto* Viewer = Cast<APlayerController>(GetController());
    if (!Viewer) Viewer = SeatObserver.Get(); // a spectator in this seat
    if (Viewer && Viewer->GetViewTarget() == this)
    {
        UpdatePilotCockpitView(Viewer);
        if (Systems.bAdvancedZoom && !ReactorOnline()) SetScope(false);
    }
    if (Systems.bSpectator)
    {
        OutResult.Location = ObserverPosition;
        OutResult.Rotation = ObserverRotation;
        OutResult.FOV = 70.f;
        OutResult.PostProcessBlendWeight = 0.f;
        return;
    }
    if (!Systems.bThirdPerson)
    {
        // The local camera can lead the simulated torso while turning.
        if (!bFreeLook)
        {
            OutResult.Rotation.Yaw += CockpitTurn.X;
            OutResult.Rotation.Pitch += CockpitTurn.Y;
        }
        if (Systems.bAdvancedZoom && Viewer && Viewer->GetViewTarget() == this)
        {
            Scope->SetWorldRotation(OutResult.Rotation);
            UpdateScopeFov();
            SyncScopeCapture();
        }
        return;
    }
    constexpr float ChaseHorizontalFov = 65.f;
    const float ChaseTangent = FMath::Tan(FMath::DegreesToRadians(ChaseHorizontalFov * 0.5f)) / GetZoom();
    OutResult.FOV = 2.f * FMath::RadiansToDegrees(FMath::Atan(ChaseTangent));
    const FVector Pivot = GetSightOrigin();
    const FRotator View = Sight->GetComponentRotation();
    const FVector Goal = Pivot - View.Vector()*2300.f + FVector(0,0,380);
    FHitResult Cover;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ChaseCamera), false, this);
    const bool bHit = GetWorld()->SweepSingleByChannel(Cover, Pivot, Goal, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(18.f), Query);
    OutResult.Location = bHit ? Cover.Location : Goal;
    OutResult.Rotation = (Pivot + View.Vector()*1000.f - FVector(0,0,240) - OutResult.Location).Rotation();
}

void ARangeWalker::UpdateThermalSignature(float Dt)
{
    const float Core = ReactorOnline() ? .64f + FMath::Clamp(GetHeatFraction(),0.f,1.f)*.36f : .05f;
    SkinTemperature = FMath::FInterpConstantTo(SkinTemperature,Core,Dt,Core > SkinTemperature ? .10f : .045f);
    const int32 Stencil = FMath::Clamp(FMath::RoundToInt(SkinTemperature*255.f),1,255);
    if (LastThermalStencil == Stencil) return;
    LastThermalStencil = Stencil;
    ChassisMesh->SetCustomDepthStencilValue(Stencil);
    for (int32 I = 0; I < FittedModels.Num(); ++I)
        FittedModels[I]->SetCustomDepthStencilValue(IsSectionShed(Arsenal.GetLoadout().RegionForMount(I)) ? 13 : Stencil);
}

float ARangeWalker::InternalDamage(ERegion Region, float Amount)
{
    if (Damage.IsMechDestroyed()) return 0.f;
    const auto Previous = Damage.GetAllHealth();
    uint8 Changed = 0;
    const float Loss = Damage.ApplyInternalDamage(Region, Amount, &Changed);
    UpdateDamagedSections(Changed, Previous);
    return Loss;
}

void ARangeWalker::UpdatePilotSystems(float Dt)
{
    auto& S = Systems;
    S.Elapsed += Dt;
    const float RealMs = static_cast<float>(FApp::GetDeltaTime() * 1000.);
    S.FrameMs = FMath::Lerp(S.FrameMs, RealMs, FMath::Min(1.f,Dt*5.f));
    S.AdvancePower(Dt);
    if (bHeatOverride && GetHeatFraction() > 1.f)
    {
        const float Loss = InternalDamage(ERegion::Hull, Dt*(1.f+18.f*(GetHeatFraction()-1.f)));
        if (Loss > 0.f && !bAnnouncedOverrideDamage && IsPlayerControlled() && IsLocallyControlled())
        {
            bAnnouncedOverrideDamage = true;
            RangeClassicAudio::PlayReaction(this, TEXT("OverrideDamage"));
        }
    }
    if (!ReactorOnline())
    {
        S.bJets = S.bMasc = S.bStealth = false;
        if (S.bAdvancedZoom) SetScope(false);
        if (S.Optic != ERangeOptic::Day) SetOptic(ERangeOptic::Day);
        ClearContact();
    }
    if (S.bSpectator && S.Page == ERangePage::Cockpit)
    {
        const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
        const auto* Subject = Range ? Range->GetRangeTarget() : nullptr;
        if (S.bOrbit && Subject)
        {
            ObserverRadius = FMath::Clamp(ObserverRadius - ObserverForward*Dt*1600.f, 800.f, 8000.f);
            ObserverPosition = Subject->GetRegionCenter(ERegion::Hull) - ObserverRotation.Vector()*ObserverRadius;
        }
        else
        {
            const FVector Vertical(0,0,static_cast<int>(bObserverRising)-static_cast<int>(bObserverFalling));
            const FVector Direction = ObserverRotation.Vector()*ObserverForward +
                FRotationMatrix(ObserverRotation).GetUnitAxis(EAxis::Y)*ObserverRight + Vertical;
            ObserverPosition += Direction.GetClampedToMaxSize(1.) * Dt * (bObserverBoost ? 10000.f : 2800.f);
        }
        ObserverPosition.Z = FMath::Max(100., ObserverPosition.Z);
    }
    UpdateTrainingEquipment(Dt);
}
