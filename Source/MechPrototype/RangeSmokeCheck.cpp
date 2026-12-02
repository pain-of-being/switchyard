#include "RangeGameMode.h"
#include "RangeMaps.h"
#include "RangeCanyonBrush.h"
#include "EngineUtils.h"
#include "Components/InstancedStaticMeshComponent.h"

#include "Audio.h"
#include "AudioDevice.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Containers/Ticker.h"
#include "Engine/GameViewportClient.h"
#include "ImageWriteQueue.h"
#include "ImageWriteTask.h"
#include "Modules/ModuleManager.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/Material.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RangeHUD.h"
#include "RangeMechLab.h"
#include "RangeMechInventory.h"
#include "Framework/Application/SlateApplication.h"
#include "RangeArena.h"
#include "RangeImpactFXComponent.h"
#include "RangeWalker.h"
#include "RangeStockPort.h"
#include "RangeNativeHitModel.h"
#include "RangeDuelHistory.h"
#include "RangeDuelFit.h"
#include "RangeDuelWalker.h"
#include "RangeNativeHitModel.h"
#include "RangeClassicAudio.h"
#include "RangeFootstepSurface.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "RangeCanyonAudio.h"
#include "RangeGaussPreview.h"
#include "RangeWeaponPresentation.h"
#include "Sound/SoundWave.h"
#include "TimberWolfMeshComponent.h"
#include "TimberWolfMounts.h"
#include "Engine/SkinnedAsset.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "UObject/Package.h"
#include "TimerManager.h"
#include "UnrealClient.h"

using MechChassis::ERegion;

namespace
{
bool CheckCockpitOptic(APlayerController& Controller, const ARangeWalker& Pilot, float Zoom, bool bReport);
bool CheckScopeOptic(APlayerController& Controller, ARangeWalker& Pilot, bool bReport);

bool MatchesInstalledCockpit(ARangeWalker& Pilot)
{
    const auto* Chassis = RangeMechInventory::FindChassis(Pilot.GetArsenal().GetLoadout());
    const auto* Seat = Cast<UStaticMeshComponent>(Pilot.GetDefaultSubobjectByName(TEXT("NativePilotInterior")));
    if (!Chassis || !Seat) return false;
    const UStaticMesh* Mesh = Seat->GetStaticMesh();
    if (!Pilot.IsDragonSlayer() && Mesh && Mesh->GetOutermost()->GetName() == TEXT("/Game/LocalPlaytests/TimberWolfCockpit/SM_TimberWolfCockpitShell"))
        return Mesh->GetNumTriangles(0) == 26095 && Seat->DoesSocketExist(TEXT("Control_Joystick")) && Seat->DoesSocketExist(TEXT("Control_Throttle"));
    return Mesh ? Mesh->GetOutermost()->GetName() == Chassis->InteriorAsset :
        !FPackageName::DoesPackageExist(Chassis->InteriorAsset);
}

FString ExpectedStockLaserPackage(const TimberWolf::FHardpoint& Mount, TimberWolf::EWeapon Weapon)
{
    const auto& Def = TimberWolf::WeaponDefinition(Weapon);
    const auto& Look = Def.Look;
    const bool bRight = Mount.Region == ERegion::RightArm && *Look.PairedFireSound;
    const FString Original(UTF8_TO_TCHAR(bRight ? Look.PairedFireSound : Look.FireSound));
    if (RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump)
        return TEXT("/Game/Switchyard/Audio/Trump/ClassicLaserMix/") + Original;
    const char* Approved = Armory::StandardLaserFireSound(Def.ClientItemId);
    if ((!Approved || FParse::Param(FCommandLine::Get(), TEXT("ClassicLaserMix"))) &&
        IConsoleManager::Get().FindConsoleVariable(TEXT("sy.ClassicLaserLayer"))->GetInt() != 0)
        if (auto* Layer = RangeClassicAudio::FindWave(Original, TEXT("ClassicLaserMix")))
            return Layer->GetOutermost()->GetName();
    return TEXT("/Game/Switchyard/Audio/") + (Approved ? FString(UTF8_TO_TCHAR(Approved)) : Original);
}
}

#include "RangeControlSmoke.inl"
#include "RangeApprovedLaserSmoke.inl"
#include "RangeCockpitControlsSmoke.inl"
#include "RangeMovementSmoke.inl"
#include "RangeCanyonBrushSmoke.inl"
#include "RangeSensorCoverSmoke.inl"
#include "RangeSensorArcSmoke.inl"
#include "RangeWeaponFalloffSmoke.inl"
#include "RangeImpactAttachmentSmoke.inl"
#include "RangeParitySmoke.inl"
#include "RangeFittingSmoke.inl"
#include "RangeLargePulseStudySmoke.inl"
#include "RangeClanGaussSmoke.inl"
#include "RangeLabSystemsSmoke.inl"
#include "RangeCockpitAlertsSmoke.inl"
#include "RangeTrumpCombatSmoke.inl"
#include "RangeTrackEnvironmentSmoke.inl"
#include "RangeHangarSmoke.inl"
#include "RangeVideoSettingsSmoke.inl"
#include "RangeKeyBindingsSmoke.inl"
#include "RangeTrumpWeaponsSmoke.inl"
#include "RangeHeavyFitSmoke.inl"
#include "RangeMountSmoke.inl"
#include "RangeNativeTimberWolfSmoke.inl"

// Only instantiated for -RangeSmoke. Every action below goes through the packaged input bindings.
class FRangeSmokeCheck : public TSharedFromThis<FRangeSmokeCheck>
{
public:
    FRangeSmokeCheck(ARangeGameMode& Game, APlayerController& Player, ARangeWalker& Walker, ARangeWalker& Dummy)
        : Range(Game), Controller(Player), Pilot(Walker), Target(Dummy) {}

    void Start(TFunction<bool(const Armory::FLoadout&)> LaserFixture = {})
    {
        if (LaserFixture) { StartControls(false, false, MoveTemp(LaserFixture)); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeNativeTimberWolfHits"))) { CheckNativeTimberWolfHits(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeNativeTimberWolf")) ||
            FParse::Param(FCommandLine::Get(), TEXT("RangeNativeTimberWolfPods"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeStockBatch"))) { CheckStockBatch(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeStockPort"))) { CheckStockPort(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeDragonSlayerSmoke"))) { CheckDragonSlayer(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeVideoSettings")) ||
            FParse::Param(FCommandLine::Get(), TEXT("RangeKeyBindings")) ||
            FParse::Param(FCommandLine::Get(), TEXT("RangeAudioTrackSmoke")) ||
            FParse::Param(FCommandLine::Get(), TEXT("RangeTrumpWeapons"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeCockpitControls")) ||
            FParse::Param(FCommandLine::Get(), TEXT("RangeMovementSmoke")) ||
            FParse::Param(FCommandLine::Get(), TEXT("RangeObserverSmoke"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeSensorCover")) ||
            FParse::Param(FCommandLine::Get(), TEXT("RangeSensorArc"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeClanGauss"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeWeaponFalloff")) || FParse::Param(FCommandLine::Get(), TEXT("RangeLargePulseStudy"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeLabSystems")) ||
            FParse::Param(FCommandLine::Get(), TEXT("RangeLabSystemsReload"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeBeamSides"))) { StartBeamSides(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeCockpitView"))) { CheckCockpitView(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangePresentation"))) { StartPresentation(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeCockpitAlerts"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeTrumpCombat"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeTrackEnvironment"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeActionAudio"))) { StartActionAudio(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeClassicAmbience"))) { StartClassicAmbience(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeWeaponShowcase"))) { StartWeaponShowcase(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeLaserPreview")) ||
            FParse::Param(FCommandLine::Get(), TEXT("RangeDrivePreview")))
        {
            if (FParse::Param(FCommandLine::Get(), TEXT("ClassicLaserMix")))
            {
                PreviewLayerBefore = IConsoleManager::Get().FindConsoleVariable(TEXT("sy.ClassicLaserLayer"))->GetInt();
                Tap(EKeys::Y);
                After(.12f, &FRangeSmokeCheck::RestorePreviewLayer);
            }
            else StartAudioPreview();
            return;
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeScaleSmoke")) ||
            FParse::Param(FCommandLine::Get(), TEXT("RangeMechLabSmoke")) || FParse::Param(FCommandLine::Get(), TEXT("RangeMechLabReload"))) { StartControls(false); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeParitySmoke"))) { StartControls(false, true); return; }
        if (FParse::Param(FCommandLine::Get(),TEXT("RangeCanyonSmoke"))) { StartControls(true); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeSightSmoke"))) { StartSightSmoke(); return; }
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeTargetHud")))
        {
            bTargetPreview = true;
            const auto Device = Range.GetWorld()->GetAudioDevice();
            Check(Device.IsValid(), TEXT("the cockpit mixer is ready for targeting cues"));
            FApp::SetUnfocusedVolumeMultiplier(1.f);
            if (Device.IsValid()) Device.GetAudioDevice()->StartRecording(nullptr, 12.f);
            const FVector Eye = Pilot.GetSightOrigin(), Aim = Pilot.GetSightDirection();
            const FVector HullOffset = Target.GetRegionCenter(ERegion::Hull) - Target.GetActorLocation();
            Target.SetActorLocation(Eye + Aim * 9000. - HullOffset);
            if (auto* Flank = Range.GetFlankTarget())
                Flank->SetActorLocation(Eye + Aim*4500. + Pilot.GetActorRightVector()*2500. - HullOffset);
            Capture(TEXT("HUD-Aligned.png"));
            After(.18f, &FRangeSmokeCheck::SelectArmorContact);
            return;
        }
        CheckSurfaceContacts();
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeImpactDemo"))) { StartImpactDemo(); return; }
        const auto* HUD = Cast<ARangeHUD>(Controller.GetHUD());
        Check(HUD && !Pilot.HasSelectedTarget(), TEXT("cockpit starts with the local armor pair and clear target selection"));
        Check(Pilot.HasRangeArt() && Target.HasRangeArt(), TEXT("articulated Timber Wolf, authored muzzle bones, auxiliary torso stations and weapon audio"));
        const auto* Mesh = Pilot.FindComponentByClass<UTimberWolfMeshComponent>();
        if (Mesh && Mesh->GetSkinnedAsset())
        {
            for (int32 Index = 0; Index < Armory::LegacySocketCount; ++Index)
            {
                const auto& Mount = TimberWolf::Hardpoints[Index];
                int Local = 0;
                while (Armory::MountIndex(Mount.Region, Local) != Index && Local < Armory::MaxSectionSockets) ++Local;
                const auto Port = TimberWolf::ReferencePort(Mount.Region, Local);
                if (Port == TimberWolf::EPort::None) continue;
                const auto Point = TimberWolf::PortExit(Port, Mount.Region == ERegion::LeftArm || Mount.Region == ERegion::LeftTorso);
                const FVector BindPosition(Point.X, Point.Y, Point.Z);
                const FName Socket(UTF8_TO_TCHAR(Mount.Socket));
                if (Mount.StockWeapon && TimberWolf::WeaponDefinition(*Mount.StockWeapon).Mount == Armory::EMount::Energy)
                {
                    const int32 Type = static_cast<int32>(*Mount.StockWeapon);
                    const auto& Spec = TimberWolf::Weapons[Type];
                    const UAudioComponent* Emitter = FindObject<UAudioComponent>(&Pilot, *(TEXT("Fire_") + Socket.ToString()));
                    const auto* Wave = Emitter ? Cast<USoundWave>(Emitter->Sound) : nullptr;
                    Check(Wave && Emitter->GetAttachParent() && Emitter->GetAttachParent()->GetAttachParent() == Mesh &&
                        Emitter->GetAttachParent()->GetAttachSocketName() == Socket && Emitter->GetAttachSocketName() == TEXT("Exit") &&
                        Emitter->GetComponentLocation().Equals(Emitter->GetAttachParent()->GetSocketLocation(TEXT("Exit")), .1) &&
                        Wave->GetOutermost()->GetName() == ExpectedStockLaserPackage(Mount, *Mount.StockWeapon) && !Wave->bLooping && Emitter->PitchMultiplier == 1.f &&
                        Wave->GetLoadingBehavior() == ESoundWaveLoadingBehavior::ForceInline &&
                        Wave->Duration + .002 >= Spec.Burn,
                        TEXT("each laser muzzle has a native-pitch one-shot covering the beam burn"));
                }
                Check(Mesh->DoesSocketExist(Socket), TEXT("all fourteen stock and auxiliary mount locators are available"));
                if (Mount.StockWeapon)
                    Check(Mesh->GetSkinnedAsset()->GetComposedRefPoseMatrix(Socket).GetOrigin().Equals(BindPosition, .2),
                        TEXT("the imported stock joint agrees with the measured reference point"));
                const FVector Expected = Mesh->GetBindToPose(Mesh->GetMountPoseBone(Socket)).TransformPosition(BindPosition);
                Check(Mesh->GetSocketTransform(Socket, RTS_Component).GetLocation().Equals(Expected, .2),
                    TEXT("the fitted locator follows its actual forearm, shoulder carrier or cheek"));
                if (Mount.StockWeapon)
                    Check(Pilot.GetMuzzleLocation(Index).Equals(Mesh->GetSocketLocation(Socket), .2),
                        TEXT("the rendered stock muzzle exit and chassis firing locator coincide"));
            }
        }
        StartPose = Pilot.GetActorTransform();
        StartPitch = Pilot.GetSightDirection().Rotation().Pitch;
        Check(Range.GetArena() && Range.GetArena()->HasRangeArt() && Range.GetArena()->HasSite(TEXT("TargetFar")),
            TEXT("the calibration floor exposes its near and far firing stations"));
        Capture(TEXT("HUD-Aligned.png"));
        After(.18f, &FRangeSmokeCheck::SelectArmorContact);
    }

    void SelectArmorContact()
    {
        Tap(EKeys::R);
        After(.78f, &FRangeSmokeCheck::ScanningArmor);
    }

    void CheckTargetCue(FName Channel, FName Expected)
    {
        TInlineComponentArray<UAudioComponent*> Voices(&Pilot);
        for (const auto* Voice : Voices)
        {
            if (Voice->GetFName() != Channel) continue;
            const auto* Wave = Cast<USoundWave>(Voice->Sound);
            const auto* SelectedVoice = Channel == TEXT("TargetCallout") ?
                RangeClassicAudio::FindTrackVoice(RangeClassicAudio::ActiveTrack(), Expected.ToString(), TEXT("ClassicTargeting2017")) : nullptr;
            Check(Wave && (SelectedVoice ? Wave == SelectedVoice : Wave->GetFName() == Expected), *FString::Printf(TEXT("%s plays %s"), *Channel.ToString(), *Expected.ToString()));
            if (Wave) UE_LOG(LogTemp, Display, TEXT("Cockpit cue | %s | %s"), *Channel.ToString(), *Wave->GetPathName());
            return;
        }
        Check(false, *FString::Printf(TEXT("missing cockpit audio channel %s"), *Channel.ToString()));
    }

    void ScanningArmor()
    {
        Check(Pilot.GetSelectedContact()==&Target && Pilot.GetTargetScanFraction()>.25 && Pilot.GetTargetScanFraction()<.55,
            TEXT("a close contact appears immediately and its two-second armor scan is in progress"));
        if (bTargetPreview)
        {
            Check(Pilot.GetReadoutIntro() == 0.f && FMath::IsNearlyEqual(Pilot.GetMissileLockFraction(), .78f, .075f),
                TEXT("the stock seeker gains one unit per second while the target panel is hidden"));
            CheckTargetCue(TEXT("TargetCallout"), TEXT("TargetAcquired"));
            CheckTargetCue(TEXT("MissileSeeker"), TEXT("MissileAcquiring"));
        }
        Capture(TEXT("HUD-Scanning.png"));
        if (bTargetPreview) After(.33f, &FRangeSmokeCheck::ConfirmSeeker);
        else After(1.45f, &FRangeSmokeCheck::SelectedArmor);
    }

    void ConfirmSeeker()
    {
        Check(Pilot.GetMissileLockFraction() >= 1.f && Pilot.GetTargetScanFraction() < 1.,
            TEXT("seeker confirmation precedes the two-second armor readout"));
        CheckTargetCue(TEXT("MissileSeeker"), TEXT("MissileAcquired"));
        Capture(TEXT("HUD-MissileLock.png"));
        After(1.12f, &FRangeSmokeCheck::SelectedArmor);
    }

    void SelectedArmor()
    {
        Check(Pilot.GetSelectedContact()==&Target && Pilot.IsSensorContact(&Target) && Pilot.GetTargetScanFraction()==1.,
            TEXT("the second armor pair follows a fully scanned sensor contact"));
        if (bTargetPreview) CheckTargetCue(TEXT("MissileSeeker"), TEXT("MissileAcquired"));
        Capture(TEXT("HUD-Target.png"));
        After(.18f, &FRangeSmokeCheck::DamageFacings);
    }

    void DamageFacings()
    {
        const auto Travel=Target.GetActorForwardVector();
        Check(TargetHealth()==697. && Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor==72.f,
            TEXT("Timber Wolf spawns with 460 armor and 237 structure"));
        const auto CenterHit=Target.ApplyWeaponDamage(ERegion::Hull,16.f,Target.GetImpactFacing(Travel));
        const auto EarHit=Target.ApplyWeaponDamage(ERegion::RightTorso,47.f,Target.GetImpactFacing(-Travel));
        const auto Strip = Pilot.ApplyWeaponDamage(ERegion::LeftTorso, 14.f, Pilot.GetImpactFacing(Pilot.GetActorForwardVector()));
        Check(CenterHit.ArmorDamage==16.f && CenterHit.StructureDamage==0.f &&
            EarHit.ArmorDamage==47.f && EarHit.StructureDamage==0.f,
            TEXT("center torso and loaded shoulder take the full hit on the struck plate"));
        Check(Strip.ArmorDamage == 14.f && Strip.StructureDamage == 0.f &&
            Pilot.GetDamageModel().GetHealth(ERegion::LeftTorso).Structure == 32.f,
            TEXT("an exact strip on the pilot leaves full internal structure"));
        const auto& D=Target.GetDamageModel();
        const auto& Own=Pilot.GetDamageModel();
        Check(D.GetArmorFraction(ERegion::Hull,true)<.15f && D.GetArmorFraction(ERegion::Hull,false)==1.f &&
            D.GetArmorFraction(ERegion::RightTorso,false)<.30f && D.GetArmorFraction(ERegion::RightTorso,true)==1.f &&
            D.GetStructureFraction(ERegion::Hull) == 1.f && D.GetStructureFraction(ERegion::RightTorso) == 1.f,
            TEXT("worn target plates protect pristine internal structure"));
        Check(Own.GetArmorFraction(ERegion::LeftTorso,true)==0.f && Own.GetArmorFraction(ERegion::LeftTorso,false)==1.f &&
            Own.GetStructureFraction(ERegion::LeftTorso) == 1.f, TEXT("the pilot's open rear plate surrounds undamaged structure"));
        After(.18f, &FRangeSmokeCheck::CaptureFacings);
    }

    void CaptureFacings()
    {
        Capture(TEXT("HUD-ArmorFacings.png"));
        After(.18f, &FRangeSmokeCheck::InspectSections);
    }

    void InspectSections()
    {
        const auto Hit = Target.ApplyWeaponDamage(ERegion::Hull, 6.f, MechChassis::EArmorFacing::Rear);
        const auto& CT = Target.GetDamageModel().GetHealth(ERegion::Hull);
        Check(Hit.ArmorDamage == 2.f && Hit.StructureDamage == 4.f &&
            CT.FrontArmor == 72.f && CT.RearArmor == 0.f && CT.Structure == 42.f,
            TEXT("the target inspector shows a breached rear center torso with intact front armor"));
        const auto Penetration = Pilot.ApplyWeaponDamage(ERegion::LeftTorso, 18.f, MechChassis::EArmorFacing::Rear);
        const auto& LT = Pilot.GetDamageModel().GetHealth(ERegion::LeftTorso);
        Check(Penetration.ArmorDamage == 0.f && FMath::IsNearlyEqual(Penetration.StructureDamage, 18.f, .001f) &&
            LT.FrontArmor == 50.f && LT.RearArmor == 0.f && FMath::IsNearlyEqual(LT.Structure, 14.f, .001f),
            TEXT("both pilot views share internal damage from a hit through the open rear plate"));
        Tap(EKeys::F8);
        After(.18f, &FRangeSmokeCheck::CaptureSections);
    }

    void CaptureSections()
    {
        Check(Pilot.ShowInspection(), TEXT("F8 opens numerical armor and internal structure inspection"));
        Capture(TEXT("HUD-ComponentHealth.png"));
        if (bTargetPreview)
        {
            After(.25f, &FRangeSmokeCheck::StripTargetSection);
            return;
        }
        After(.18f, &FRangeSmokeCheck::CheckLegDestruction);
    }

    void StripTargetSection()
    {
        Tap(EKeys::F8);
        Target.ApplyWeaponDamage(ERegion::RightArm, 200.f, MechChassis::EArmorFacing::Front);
        Pilot.ApplyWeaponDamage(ERegion::LeftArm, 200.f, MechChassis::EArmorFacing::Front);
        After(.24f, &FRangeSmokeCheck::CaptureDestroyedSection);
    }

    void CaptureDestroyedSection()
    {
        const double Now = Range.GetWorld()->GetTimeSeconds();
        const auto Hit = Target.GetSectionHitFlash(ERegion::RightArm, false, Now);
        Check(Target.GetDamageModel().IsDisabled(ERegion::RightArm) && Pilot.GetDamageModel().IsDisabled(ERegion::LeftArm) &&
            Hit.Armor == 0.f && Hit.Structure == 0.f, TEXT("a destroyed section hides both layers throughout the hit animation"));
        Capture(TEXT("HUD-DestroyedSection.png"));
        After(.2f, &FRangeSmokeCheck::SwitchArmorContact);
    }

    void SwitchArmorContact()
    {
        Check(Pilot.IsSensorContact(Range.GetFlankTarget()), TEXT("the alternate contact is visible to the test pilot"));
        Tap(EKeys::Equals);
        After(.08f, &FRangeSmokeCheck::CheckContactSwitch);
    }

    void CheckContactSwitch()
    {
        Check(Pilot.GetSelectedContact() && Pilot.GetSelectedContact() != &Target && Pilot.GetReadoutIntro() == 0.f,
            TEXT("switching contacts dismisses the previous damage readout"));
        CheckTargetCue(TEXT("TargetCallout"), TEXT("NewTargetAcquired"));
        CheckTargetCue(TEXT("MissileSeeker"), TEXT("MissileLost"));
        After(1.8f, &FRangeSmokeCheck::SaveAudioPreview);
    }

    void CheckLegDestruction()
    {
        Tap(EKeys::F8);
        auto* Flank = Range.GetFlankTarget();
        if (Flank)
        {
            const int32 PreviousKills = Pilot.GetSystems().Kills;
            using MechChassis::EArmorFacing;
            Flank->ApplyWeaponDamage(ERegion::LeftLeg,96.f,EArmorFacing::Front);
            Check(!Flank->GetDamageModel().IsMechDestroyed(), TEXT("a Timber Wolf survives losing one leg"));
            auto Stump = Flank->ApplyWeaponDamage(ERegion::LeftLeg,10.f,EArmorFacing::Rear);
            Check(FMath::IsNearlyEqual(Stump.ArmorDamage,4.f,.001f) &&
                FMath::IsNearlyEqual(Flank->GetDamageModel().GetHealth(ERegion::LeftTorso).RearArmor,10.f,.001f),
                TEXT("a second shot on the lost leg transfers damage to its matching side torso"));
            Flank->ApplyWeaponDamage(ERegion::RightLeg,96.f,EArmorFacing::Front);
            const float Scored = Pilot.GetSystems().DamageDealt;
            Flank->ApplyWeaponDamage(ERegion::Hull,16.f,EArmorFacing::Front);
            Check(Flank->GetDamageModel().IsMechDestroyed() && !Pilot.IsSensorContact(Flank) &&
                Pilot.GetSystems().Kills==PreviousKills+1 && Pilot.GetSystems().DamageDealt==Scored,
                TEXT("loss of both legs disables sensors and scores the wreck only once"));
        }
        After(.18f, &FRangeSmokeCheck::RestoreFacings);
    }

    void RestoreFacings()
    {
        Tap(EKeys::F6);
        After(.15f, &FRangeSmokeCheck::VerifyRestoredFacings);
    }

    void VerifyRestoredFacings()
    {
        Check(Pilot.GetDamageModel().GetArmorFraction(ERegion::LeftTorso,true)==1.f &&
            Target.GetDamageModel().GetArmorFraction(ERegion::Hull,true)==1.f, TEXT("redeploy restores both armor facings"));
        Tap(EKeys::F4);
        After(.95f, &FRangeSmokeCheck::ChassisView);
    }

    void ChassisView()
    {
        Check(Pilot.InArtView() && Controller.GetViewTarget() != &Pilot, TEXT("F4 opens the external model camera"));
        ArtStart = Controller.PlayerCameraManager->GetCameraLocation();
        Capture(TEXT("Art-TimberWolf.png"));
        After(.14f, &FRangeSmokeCheck::Dolly);
    }

    void Dolly()
    {
        Tap(EKeys::MouseScrollUp);
        Input(EKeys::MouseX, IE_Axis, 92.f);
        Tap(EKeys::LeftMouseButton);
        After(.4f, &FRangeSmokeCheck::DollyAgain);
    }

    void DollyAgain()
    {
        Tap(EKeys::MouseScrollUp);
        After(.5f, &FRangeSmokeCheck::DetailView);
    }

    void DetailView()
    {
        const FVector Current = Controller.PlayerCameraManager->GetCameraLocation();
        Check(FVector::Dist(Current, ArtStart) > 225. && !Pilot.GetWeaponGroupStatus(1).bFiring,
            TEXT("external camera orbits and dollies with the weapon controls isolated"));
        Capture(TEXT("Art-Detail.png"));
        After(.12f, &FRangeSmokeCheck::OpenOverview);
    }

    void OpenOverview()
    {
        Tap(EKeys::F4);
        After(.65f, &FRangeSmokeCheck::Overview);
    }

    void Overview()
    {
        Check(Pilot.InArtView() && Controller.PlayerCameraManager->GetCameraLocation().Z > 2000.,
            TEXT("F4 opens the range overlook"));
        Capture(TEXT("Art-Range.png"));
        After(.12f, &FRangeSmokeCheck::ReturnToCockpit);
    }

    void ReturnToCockpit()
    {
        Tap(EKeys::F4);
        After(.15f, &FRangeSmokeCheck::StartWeapons);
    }

    void StartWeapons()
    {
        Check(!Pilot.InArtView() && Controller.GetViewTarget() == &Pilot, TEXT("F4 returns control to the pilot"));
        Target.ResetTarget();
        if (Pilot.IsArmLocked())
        {
            Tap(EKeys::G);
        }
        Tap(EKeys::LeftMouseButton);
        After(0.34f, &FRangeSmokeCheck::CheckLaserBurn);
    }

private:
    ARangeGameMode& Range;
    APlayerController& Controller;
    ARangeWalker& Pilot;
    ARangeWalker& Target;
    FTimerHandle Timer;
    FTransform StartPose;
    double StartPitch = 0.;
    double LegHeading = 0.;
    double SightHeading = 0.;
    double CruiseSettleDeadline = 0.;
    FVector ArtStart = FVector::ZeroVector;
    FVector ReleasedAt = FVector::ZeroVector;
    FVector ReverseStart = FVector::ZeroVector;
    FVector ExpectedImpact = FVector::ZeroVector;
    FVector ExpectedMuzzleImpact = FVector::ZeroVector;
    double FiredAt = 0.;
    bool bPassed = true;
    int32 MGAfterBurst = 0;
    UBoxComponent* TestCover = nullptr;
    TSharedPtr<FRangeControlSmoke> Controls;
    int32 SightFrame = 0, MeasuredBeams = 0;
    uint8 ConvergedMounts = 0;
    double LargestBeamError = 0.;
    bool bSawHitFlash = false;
    double RateStartTime = 0.;
    FRotator RateStartTorso, RateStartArm;
    void StartSightSmoke();
    void SampleSights();
    void CheckOpticalDepth();
    void CheckConvergedBeams(const FRangeContact& Aim);
    void StartWeaponShowcase();
    int32 StockPortStep = 0;
    FVector StockPortWalkStart = FVector::ZeroVector;
    void CheckStockPort();
    void CheckStockBatch();
    void CheckDragonSlayer();
    void CheckNativeTimberWolfHits();
    int32 VictorStep = 0;
    FVector VictorMotionStart = FVector::ZeroVector;
    void CheckCockpitView();
    int32 CockpitViewStep = 0;
    void StartBeamSides();
    void StepBeamSides();
    void AimBeamSides();
    void CheckBeamPair(const FString& Name, const int32 (&Mounts)[2], const ARangeWalker* Contact);
    TWeakObjectPtr<ARangeWalker> BeamSidesTarget;
    int32 BeamSidesStep = 0, BeamSidesAim = 0;
    float BeamSidesWait = 0.f;
    TArray<TWeakObjectPtr<UMaterialInterface>> OriginalHullFinishes;
    TWeakObjectPtr<UMaterialInterface> OriginalCockpitGlass;
    void StartActionAudio();
#include "RangePresentationSmoke.inl"
    void StepActionAudio();
    bool bActionAudio = false;
    int32 ActionGaussAmmo = 0;
    void StartClassicAmbience();
    void CheckClassicAmbience();
    void CheckGust();
    double GustDeadline = 0.;
    int32 AmbienceStep = 0;
    bool bTargetPreview = false;
    bool bAmbiencePreview = false;
    bool FilmWeapons(float DeltaTime);
    void PrepareWallSweep();
    void AimCamera(const FVector& Position, const FVector& Focus, float Fov);
    void AimPilot(const FVector& Point);
    void FitShowcase(int32 Take);
    void CheckShowcaseBeam(int32 Mount);
    TWeakObjectPtr<ARangeGaussPreview> Gauss;
    FString ShowcaseDir;
    FTransform NearTarget, SweepTarget;
    FVector WallPoint, StageRight;
    TWeakObjectPtr<USceneComponent> WallSurface;
    int32 ShowcaseFrame = 0, ArmSamples = 0, PodSamples = 0;
    double NextShowcaseFrame = 0., RecordingStarted = 0.;
    TArray<double> FrameTimes;
    TArray<TFuture<bool>> PictureWrites;
    FDelegateHandle OnPicture;
    bool bReportedBeamError[2] = {};
    bool bFollowingSlug = false;
    int32 ArmDamageSamples = 0, PodDamageSamples = 0;
    double FirstReceipt[2] = {-1., -1.}, LastReceipt[2] = {-1., -1.};
    bool bWeaponShowcase = false, bSawMovingArmor = false, bSawWall = false, bSawAlpha = false;
    int32 PreviewStep = 0;
    int32 PreviewLayerBefore = -1;
    bool bDrivePreview = false;
    double ServoSettleDeadline = 0.;
    double LaserPreviewWorldStart = 0., LaserPreviewMixerStart = 0.;
    static constexpr float LaserPreviewCheckDelay = .15f;

    void RestorePreviewLayer()
    {
        const int32 Active = IConsoleManager::Get().FindConsoleVariable(TEXT("sy.ClassicLaserLayer"))->GetInt();
        Check((Active != 0) != (PreviewLayerBefore != 0), TEXT("Y changes the audition mix"));
        Tap(EKeys::Y);
        After(.12f, &FRangeSmokeCheck::StartAudioPreview);
    }

    void StartAudioPreview()
    {
        const auto Device = Range.GetWorld()->GetAudioDevice();
        if (!Device.IsValid())
        {
            UE_LOG(LogTemp, Error, TEXT("Cockpit audio preview needs an audio mixer"));
            FPlatformMisc::RequestExitWithStatus(false, 1);
            return;
        }
        // Keep quiet intervals on the recorded clock, including the powered-down cockpit.
        if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.NeverDisableSubmixes")))
            CVar->Set(true, ECVF_SetByCode);
        FApp::SetUnfocusedVolumeMultiplier(1.f);
        if (PreviewLayerBefore >= 0)
            Check(IConsoleManager::Get().FindConsoleVariable(TEXT("sy.ClassicLaserLayer"))->GetInt() == PreviewLayerBefore,
                TEXT("Y restores the audition mix"));
        bDrivePreview = FParse::Param(FCommandLine::Get(), TEXT("RangeDrivePreview"));
        if (bDrivePreview)
        {
            Tap(EKeys::F2); // Move the target to 300 m so the drive lane is clear.
            Device.GetAudioDevice()->StartRecording(nullptr, 20.f);
            if (FParse::Param(FCommandLine::Get(), TEXT("VerifyClassicAudio")))
            {
                MouseDrag(.65f, 1400.f, 680.f);
                After(.28f, &FRangeSmokeCheck::CheckDriveServos);
            }
            else After(1.f, &FRangeSmokeCheck::StepDrivePreview);
        }
        else
        {
            Pilot.AddActorWorldRotation(FRotator(0., 90., 0.)); // Bare terrain keeps impact cues out of the comparison.
            LaserPreviewWorldStart = Range.GetWorld()->GetTimeSeconds();
            LaserPreviewMixerStart = Device.GetAudioDevice()->GetAudioClock();
            Device.GetAudioDevice()->StartRecording(nullptr, 18.f);
            After(.45f, &FRangeSmokeCheck::FirePreviewGroup);
        }
    }

    void FirePreviewGroup()
    {
        const FKey Keys[] = {EKeys::One, EKeys::Two, EKeys::Three};
        const bool bSalvo = PreviewStep == 3;
        const TCHAR* Takes[] = {TEXT("ER large pair"), TEXT("ER medium pair"), TEXT("medium pulse"), TEXT("five-laser salvo")};
        const auto Device = Range.GetWorld()->GetAudioDevice();
        const double MixerTime = Device.IsValid() ? Device.GetAudioDevice()->GetAudioClock() - LaserPreviewMixerStart : -1.;
        UE_LOG(LogTemp, Display, TEXT("Laser audio preview | %s | trigger at world %.3f s, mixer %.3f s"), Takes[PreviewStep],
            Range.GetWorld()->GetTimeSeconds() - LaserPreviewWorldStart, MixerTime);
        for (int32 Group = 1; Group <= UE_ARRAY_COUNT(Keys); ++Group)
        {
            if (!bSalvo && Group != PreviewStep + 1) continue;
            Check(Pilot.GetGroupReadiness(Group).Ready == (Group == 3 ? 1 : 2), TEXT("every requested laser is ready at the trigger"));
            Tap(Keys[Group - 1]);
        }
        After(LaserPreviewCheckDelay, &FRangeSmokeCheck::CheckLaserPreviewFire);
    }

    void CheckLaserPreviewFire()
    {
        const auto& Arsenal = Pilot.GetArsenal();
        double FirstStart = -1.;
        int32 Playing = 0;
        for (int32 Index = 0; Index < static_cast<int32>(TimberWolf::Hardpoints.size()); ++Index)
        {
            const auto& Mount = TimberWolf::Hardpoints[Index];
            if (!Mount.StockWeapon || TimberWolf::WeaponDefinition(*Mount.StockWeapon).Mount != Armory::EMount::Energy) continue;
            const FString Socket = UTF8_TO_TCHAR(Mount.Socket);
            const auto* Emitter = FindObject<UAudioComponent>(&Pilot, *(TEXT("Fire_") + Socket));
            const auto* Wave = Emitter ? Cast<USoundWave>(Emitter->Sound) : nullptr;
            const bool bRequested = PreviewStep == 3 || Mount.Group() == PreviewStep + 1;
            const auto& Cycle = Arsenal.Cycles[Index];
            Check(Wave && Wave->GetOutermost()->GetName() == ExpectedStockLaserPackage(Mount, *Mount.StockWeapon) && Emitter->IsPlaying() == bRequested &&
                (Cycle.BurnLeft > 0.) == bRequested, *FString::Printf(TEXT("%s plays its assigned wave during its burn"), *Socket));
            if (Emitter && Emitter->IsPlaying()) ++Playing;
            if (!bRequested) continue;
            const double StartedAt = Cycle.ReadyAt - Cycle.CycleLength;
            if (FirstStart < 0.) FirstStart = StartedAt;
            Check(FMath::IsNearlyEqual(StartedAt, FirstStart, 1.e-6), TEXT("requested laser muzzles start on the same arsenal tick"));
        }
        Check(Arsenal.RemainingAmmo(Armory::EAmmo::MachineGun) == TimberWolf::StockMGAmmo && Arsenal.Ammo(TimberWolf::EWeapon::LRM20) == TimberWolf::StockLRMAmmo &&
            Pilot.GetSystems().DamageDealt == 0.f, TEXT("laser preview leaves ballistic and missile ammunition and target damage untouched"));
        UE_LOG(LogTemp, Display, TEXT("Laser audio preview | take %d | %d playing muzzles | arsenal start %.4f s"),
            PreviewStep + 1, Playing, FirstStart);
        const float Gaps[] = {4.f, 3.3f, 4.f, 4.f};
        const float Wait = Gaps[PreviewStep++] - LaserPreviewCheckDelay;
        After(Wait, PreviewStep < UE_ARRAY_COUNT(Gaps) ? &FRangeSmokeCheck::FirePreviewGroup : &FRangeSmokeCheck::SaveAudioPreview);
    }

    void CheckDriveServos()
    {
        const auto* Yaw = FindObject<UAudioComponent>(&Pilot, TEXT("TorsoYawMotor"));
        const auto* Pitch = FindObject<UAudioComponent>(&Pilot, TEXT("TorsoPitchMotor"));
        Check(Yaw && Pitch && Yaw->IsPlaying() && Pitch->IsPlaying(), TEXT("turning the sight runs both actual torso motors"));
        // Allow the physical servo voices to fade after the last turn.
        ServoSettleDeadline = Range.GetWorld()->GetTimeSeconds() + 2.75;
        After(.55f, &FRangeSmokeCheck::WaitForDriveServos);
    }

    void WaitForDriveServos()
    {
        const auto* Yaw = FindObject<UAudioComponent>(&Pilot, TEXT("TorsoYawMotor"));
        const auto* Pitch = FindObject<UAudioComponent>(&Pilot, TEXT("TorsoPitchMotor"));
        const bool bStopped = Yaw && Pitch && !Yaw->IsPlaying() && !Pitch->IsPlaying();
        if (!bStopped && Range.GetWorld()->GetTimeSeconds() < ServoSettleDeadline)
        {
            After(.08f, &FRangeSmokeCheck::WaitForDriveServos);
            return;
        }
        Check(bStopped, TEXT("the torso motors settle after the physical sight finishes its movement"));
        UE_LOG(LogTemp, Display, TEXT("Drive audio | settled motors %d | %.2f s before timeout"), bStopped,
            ServoSettleDeadline - Range.GetWorld()->GetTimeSeconds());
        StepDrivePreview();
    }

    void StepDrivePreview()
    {
        const auto* Idle = FindObject<UAudioComponent>(&Pilot, TEXT("ReactorIdleLoop"));
        const auto* Load = FindObject<UAudioComponent>(&Pilot, TEXT("DrivetrainLoop"));
        const auto* IdleWave = Idle ? Cast<USoundWave>(Idle->Sound) : nullptr;
        const auto* LoadWave = Load ? Cast<USoundWave>(Load->Sound) : nullptr;
        if (!IdleWave || !LoadWave || !IdleWave->bLooping || !LoadWave->bLooping)
        {
            Check(false, TEXT("both cooked drive sounds are present and loop"));
            SaveAudioPreview();
            return;
        }
        UE_LOG(LogTemp, Display, TEXT("Drive audio | step %d | speed %.2f km/h | idle %d, load %d, gain %.3f, pitch %.3f"),
            PreviewStep, Pilot.GetSpeed()*.036, Idle->IsPlaying(), Load->IsPlaying(), Load->VolumeMultiplier, Load->PitchMultiplier);
        if (FParse::Param(FCommandLine::Get(), TEXT("VerifyClassicAudio")))
        {
            const auto* Hum = FindObject<UAudioComponent>(&Pilot, TEXT("CabinElectronics"));
            const auto* Motor = FindObject<UAudioComponent>(&Pilot, TEXT("ReactorIgnition"));
            const auto* Yaw = FindObject<UAudioComponent>(&Pilot, TEXT("TorsoYawMotor"));
            const auto* Pitch = FindObject<UAudioComponent>(&Pilot, TEXT("TorsoPitchMotor"));
            Check(IdleWave->GetPathName().Contains(TEXT("/ClassicAudio2017/")) && LoadWave->GetPathName().Contains(TEXT("/ClassicAudio2017/")),
                TEXT("normal gameplay selects the local engine and drivetrain mixes"));
            Check(Hum && Hum->IsPlaying() == (PreviewStep != 5), TEXT("cockpit electronics follow reactor power"));
            if (PreviewStep == 0)
                Check(Yaw && Pitch && !Yaw->IsPlaying() && !Pitch->IsPlaying(), TEXT("the stationary torso is quiet after the mouse stops"));
            if (PreviewStep == 1)
                Check(Pilot.GetChassisMesh()->GetFootfallSoundCount() >= 2, TEXT("foot contacts play during the recorded stride"));
            if (PreviewStep == 5 || PreviewStep == 6)
                Check(Motor && Motor->Sound && Motor->Sound->GetName() == (PreviewStep == 5 ? TEXT("PowerDown") : TEXT("PowerUp")) && Motor->IsPlaying(),
                    TEXT("the recorded power transition plays at the reactor"));
        }
        float Wait = 0.f;
        switch (PreviewStep++)
        {
        case 0:
            Check(Idle->IsPlaying() && !Load->IsPlaying(), TEXT("a parked, powered cockpit has only its reactor bed"));
            Tap(EKeys::NumPadZero);
            Wait = 3.05f;
            break;
        case 1:
            Check(Pilot.GetSpeedFraction() > .98f && Load->IsPlaying() && Load->VolumeMultiplier > .4f,
                TEXT("full ground speed brings up the drivetrain"));
            Tap(EKeys::X);
            Wait = 1.9f;
            break;
        case 2:
            Check(FMath::IsNearlyZero(Pilot.GetSpeed()), TEXT("the forward drive comes to a stop"));
            Input(EKeys::S, IE_Pressed, 1.f);
            Wait = 2.8f;
            break;
        case 3:
            Check(Pilot.GetSpeedFraction() < -.98f && Load->IsPlaying() && Load->VolumeMultiplier > .4f,
                TEXT("full reverse carries drivetrain load"));
            Input(EKeys::S, IE_Released, 0.f);
            Tap(EKeys::X);
            Wait = 3.2f;
            break;
        case 4:
            Check(FMath::IsNearlyZero(Pilot.GetSpeed()) && Idle->IsPlaying() && !Load->IsPlaying(),
                TEXT("braking out of reverse returns to idle"));
            Tap(EKeys::P);
            Wait = FRangePilotSystems::PowerTransitionSeconds + .35f;
            break;
        case 5:
            Check(Pilot.GetSystems().Power == ERangePower::Offline && !Idle->IsPlaying() && !Load->IsPlaying(),
                TEXT("shutdown silences both hull voices"));
            Tap(EKeys::P);
            Wait = FRangePilotSystems::PowerTransitionSeconds + .55f;
            break;
        default:
            Check(Pilot.GetSystems().Power == ERangePower::Online && Idle->IsPlaying() && !Load->IsPlaying(),
                TEXT("the reactor bed returns after startup"));
            Tap(EKeys::Three);
            After(1.65f, &FRangeSmokeCheck::SaveAudioPreview);
            return;
        }
        After(Wait, &FRangeSmokeCheck::StepDrivePreview);
    }

    void SaveAudioPreview()
    {
        const auto Device = Range.GetWorld()->GetAudioDevice();
        float Channels = 0.f, Rate = 0.f;
        TArray<int16> Pcm;
        float Peak = 0.f;
        if (Device.IsValid())
        {
            const auto& Mix = Device.GetAudioDevice()->StopRecording(nullptr, Channels, Rate);
            Pcm.Reserve(Mix.Num());
            for (const float Sample : Mix)
            {
                Peak = FMath::Max(Peak, FMath::Abs(Sample));
                Pcm.Add(static_cast<int16>(FMath::RoundToInt(FMath::Clamp(Sample, -1.f, 1.f) * 32767.f)));
            }
        }
        const FString Directory = (bWeaponShowcase || bActionAudio) && !ShowcaseDir.IsEmpty() ? ShowcaseDir : FPaths::ProjectSavedDir() / TEXT("AudioPreviews");
        const FString Path = Directory / (bTargetPreview ? TEXT("Targeting.wav") : bActionAudio ? (Pilot.IsDragonSlayer() ? TEXT("DragonSlayerActions.wav") : TEXT("TimberWolfActions.wav")) : bWeaponShowcase ? TEXT("WeaponShowcase.wav") : bAmbiencePreview ? TEXT("CanyonAmbience.wav") : bDrivePreview ? TEXT("TimberWolfDrive.wav") : TEXT("TimberWolfLasers.wav"));
        bool bSaved = false;
        if (Peak > .001f && Channels > 0.f && Rate > 0.f && IFileManager::Get().MakeDirectory(*Directory, true))
        {
            TArray<uint8> Wav;
            SerializeWaveFile(Wav, reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * sizeof(int16),
                FMath::RoundToInt(Channels), FMath::RoundToInt(Rate));
            bSaved = FFileHelper::SaveArrayToFile(Wav, *Path);
        }
        if (OnPicture.IsValid())
        {
            UGameViewportClient::OnScreenshotCaptured().Remove(OnPicture);
            for (auto& Picture : PictureWrites) Check(Picture.IsValid() && Picture.Get(), TEXT("encoded a captured game frame"));
            Check(PictureWrites.Num() == 675, TEXT("captured every requested game frame"));
        }
        const bool bGood = bSaved && bPassed && Peak < 1.f;
        UE_LOG(LogTemp, Display, TEXT("Audio capture | mixer frames %d | app volume %.3f | master %.3f"),
                Pcm.Num() / FMath::Max(1, FMath::RoundToInt(Channels)), FApp::GetVolumeMultiplier(),
                Device.IsValid() ? Device.GetAudioDevice()->GetPrimaryVolume() : 0.f);
        UE_LOG(LogTemp, Display, TEXT("%s preview %s | %s | %.0f Hz, %.0f channels, peak %.3f"),
            bTargetPreview ? TEXT("Targeting") : bActionAudio ? TEXT("Action audio") : bWeaponShowcase ? TEXT("Weapon showcase") : bAmbiencePreview ? TEXT("Ambience") : bDrivePreview ? TEXT("Drive") : TEXT("Laser"), bGood ? TEXT("PASSED") : TEXT("FAILED"), *Path, Rate, Channels, Peak);
        FPlatformMisc::RequestExitWithStatus(false, bGood ? 0 : 1);
    }

    FVector2D MouseVelocity = FVector2D::ZeroVector;
    float DragTime = 0.f;
    void MouseDrag(float Duration, float CountsX, float CountsY = 0.f)
    {
        MouseVelocity = FVector2D(CountsX, CountsY);
        DragTime = Duration;
        SendDragSample();
    }
    void SendDragSample()
    {
        const float Step = FMath::Min(DragTime, Range.GetWorld()->GetDeltaSeconds());
        if (MouseVelocity.X != 0.) Input(EKeys::MouseX, IE_Axis, MouseVelocity.X * Step);
        if (MouseVelocity.Y != 0.) Input(EKeys::MouseY, IE_Axis, MouseVelocity.Y * Step);
        DragTime -= Step;
        if (DragTime > UE_KINDA_SMALL_NUMBER)
            Range.GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateSP(AsShared(), &FRangeSmokeCheck::SendDragSample));
    }

    double TargetHealth() const
    {
        double Total = 0.;
        for (const auto Region : MechChassis::AllRegions)
        {
            const auto& Health = Target.GetDamageModel().GetHealth(Region);
            Total += Health.Armor + Health.Structure;
        }
        return Total;
    }
    double FreshHealth = 0.;
    float ScoreBeforeSalvo = 0.f;

    void CheckSurfaceContacts()
    {
        Target.ResetTarget();
        auto* Mesh = Target.GetChassisMesh();
        const FTransform Frame = Mesh->GetComponentTransform();
        auto Ray = [&](double Y, double Z)
        {
            return Range.TraceRange(Frame.TransformPosition(FVector(1000,Y,Z)),
                Frame.TransformPosition(FVector(-1000,Y,Z)), &Pilot);
        };
        const auto Gap = Ray(30., 1450.);
        Check(!Gap.Walker && Gap.Bone.IsNone(), TEXT("a shot beside the antenna clears the canopy between the two carriers"));
        const auto Shin = Ray(288., 400.);
        Check(Shin.Walker == &Target && Shin.Region == ERegion::RightLeg && Shin.Bone == TEXT("Shin_R") &&
            Frame.InverseTransformPosition(Shin.Point).Equals(FVector(-48.91,288,400), .3) &&
            Shin.Normal.IsUnit() && FVector::DotProduct(Shin.Normal, Frame.GetUnitAxis(EAxis::X)) > .75,
            TEXT("a front shot lands on the right shin triangle at its authored depth with its surface normal"));
        const auto Arm = Ray(495., 900.);
        Check(Arm.Walker == &Target && Arm.Region == ERegion::RightArm && Arm.Bone == TEXT("Forearm_R"),
            TEXT("gun barrel and forearm score the arm plate"));
        const auto Canopy = Ray(0., 1229.);
        Check(Canopy.Walker == &Target && Canopy.Region == ERegion::Cockpit && Canopy.Facing == MechChassis::EArmorFacing::Front,
            TEXT("the foremost panel wins where cockpit and torso overlap"));
        const auto Rear = Range.TraceRange(Frame.TransformPosition(FVector(-1000,0,1229)),
            Frame.TransformPosition(FVector(1000,0,1229)), &Pilot);
        Check(Rear.Walker == &Target && Rear.Facing == MechChassis::EArmorFacing::Rear &&
            Frame.InverseTransformPosition(Rear.Point).X < 0., TEXT("rear-facing fire enters at the back of the model"));
        const auto FrontCT = Ray(0., 1000.);
        const auto RearCT = Range.TraceRange(Frame.TransformPosition(FVector(-1000,0,1000)),
            Frame.TransformPosition(FVector(1000,0,1000)), &Pilot);
        const bool bCT = FrontCT.Walker == &Target && RearCT.Walker == &Target && FrontCT.Region == ERegion::Hull &&
            RearCT.Region == ERegion::Hull && FrontCT.Facing == MechChassis::EArmorFacing::Front &&
            RearCT.Facing == MechChassis::EArmorFacing::Rear && FrontCT.Bone == RearCT.Bone;
        Check(bCT, TEXT("the rendered center torso has distinct front and rear entry surfaces"));
        if (bCT)
        {
            Target.ApplySurfaceDamage(RearCT, 16.f);
            const auto Breach = Target.ApplySurfaceDamage(RearCT, 6.f);
            const auto& HP = Target.GetDamageModel().GetHealth(ERegion::Hull);
            Check(Breach.ArmorDamage == 2.f && Breach.StructureDamage == 4.f &&
                HP.FrontArmor == 72.f && HP.RearArmor == 0.f && HP.Structure == 42.f,
                TEXT("a rear surface hit with two armor left takes two armor and four structure from six damage"));
            const double Now = Range.GetWorld()->GetTimeSeconds();
            const auto FrontFlash = Target.GetSectionHitFlash(ERegion::Hull, false, Now + 7./30.);
            const auto RearFlash = Target.GetSectionHitFlash(ERegion::Hull, true, Now + 7./30.);
            Check(FrontFlash.Armor == 0.f && RearFlash.Armor == 0.f && FrontFlash.Structure > .99f &&
                FrontFlash.Structure == RearFlash.Structure, TEXT("a rear breach hides the stripped rim even at peak structure flash"));
            Target.ResetTarget();
        }
        if (Arm.Walker)
        {
            const FTransform AtRest = Mesh->GetSocketTransform(Arm.Bone);
            const FVector OnBone = AtRest.InverseTransformPosition(Arm.Point);
            const FVector NormalOnBone = AtRest.InverseTransformVectorNoScale(Arm.Normal);
            Mesh->Pose(0, 24, 7, 16, 0, 0, false, false);
            const FTransform Posed = Mesh->GetSocketTransform(Arm.Bone);
            const FVector Moved = Posed.TransformPosition(OnBone);
            const FVector Away = Posed.TransformVectorNoScale(NormalOnBone);
            const auto Follow = Range.TraceRange(Moved + Away, Moved - Away, &Pilot);
            Check(!Moved.Equals(Arm.Point, 10.) && Follow.Bone == Arm.Bone && Follow.Point.Equals(Moved, .4),
                TEXT("the firing surface follows a posed shoulder and forearm"));
            Mesh->Pose(0, 0, 0, 0, 0, 0, false, false);
        }
        if (auto* Friendly = Range.GetRangeFriendly())
        {
            const auto Service = Friendly->GetChassisMesh()->GetComponentTransform();
            const auto Contact = Range.TraceRange(Service.TransformPosition(FVector(1100,0,1000)),
                Service.TransformPosition(FVector(-1100,0,1000)), &Pilot);
            const auto Absorbed = Contact.Walker == Friendly ? Friendly->ApplySurfaceDamage(Contact, 11.f) : MechChassis::FDamageResult{};
            Check(Contact.bProtected && Absorbed.DiscardedDamage == 11.f && Absorbed.ArmorDamage == 0.f,
                TEXT("the service mech blocks the shot and retains its range protection"));
        }
    }

    void After(float Seconds, void (FRangeSmokeCheck::*Step)())
    {
        Range.GetWorldTimerManager().SetTimer(Timer, FTimerDelegate::CreateSP(AsShared(), Step), Seconds, false);
    }

    void Input(const FKey& Key, EInputEvent Event, float Amount)
    {
        Controller.InputKey(FInputKeyEventArgs::CreateSimulated(Key, Event, Amount));
    }

    void Tap(const FKey& Key)
    {
        Input(Key, IE_Pressed, 1.f);
        Input(Key, IE_Released, 0.f);
    }

    void Check(bool Condition, const TCHAR* Description)
    {
        if (!Condition)
        {
            UE_LOG(LogTemp, Error, TEXT("Range smoke failed at %s"), Description);
            bPassed = false;
        }
    }

    void Capture(const TCHAR* Filename)
    {
        FString Directory;
        if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
        {
            FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, Filename), false, false);
        }
    }

    // Film the normal cockpit weapon inputs from a camera beside the target.
    int32 DemoFrame = 0;
    bool bFilmFrames = false;
    bool bSawLaserStroke = false, bSawBallistic = false, bSawExplosion = false;
    TWeakObjectPtr<ACameraActor> DemoCamera;

    void StartImpactDemo()
    {
        bFilmFrames = FParse::Param(FCommandLine::Get(), TEXT("RangeImpactFrames"));
        auto* HUD = Controller.GetHUD();
        if (HUD) HUD->bShowHUD = false;
        auto* Camera = Range.GetWorld()->SpawnActor<ACameraActor>();
        DemoCamera = Camera;
        const auto Frame = Target.GetChassisMesh()->GetComponentTransform();
        const FVector Eye = Frame.TransformPosition(FVector(1960, -645, 1340));
        Camera->SetActorLocationAndRotation(Eye, (Frame.TransformPosition(FVector(84,0,1050))-Eye).Rotation());
        Camera->GetCameraComponent()->SetFieldOfView(59.f);
        Camera->GetCameraComponent()->SetConstraintAspectRatio(false);
        Controller.SetViewTarget(Camera);
        Range.GetWorldTimerManager().SetTimer(Timer, FTimerDelegate::CreateSP(AsShared(),
            &FRangeSmokeCheck::FilmImpacts), 1.f/30.f, true);
    }

    void FilmImpacts()
    {
        const int32 N = DemoFrame++;
        const float Sweep = FMath::Clamp((N - 16) / 32.f, 0.f, 1.f);
        FVector AimLocal(140., 130., 1120.);
        if (N < 65) AimLocal = FVector(140., FMath::Lerp(-155., 155., Sweep), FMath::Lerp(1000., 1200., Sweep));
        if (N >= 181) AimLocal = FVector(260., 0., 1170.);
        const auto Frame = Target.GetChassisMesh()->GetComponentTransform();
        if (auto* Camera = DemoCamera.Get())
        {
            const float Zoom = FMath::SmoothStep(8.f, 41.f, float(N)) - .72f*FMath::SmoothStep(133.f, 160.f, float(N));
            Camera->GetCameraComponent()->SetFieldOfView(FMath::Lerp(59.f, 44.f, Zoom));
            const FVector Focus = Frame.TransformPosition(FVector(85., 0., FMath::Lerp(865.f, 1080.f, Zoom)));
            Camera->SetActorRotation((Focus - Camera->GetActorLocation()).Rotation());
        }
        const auto TorsoPose = Target.GetChassisMesh()->GetBindToPose(TEXT("Torso"));
        const FVector Aim = Frame.TransformPosition(N >= 181 ? TorsoPose.TransformPosition(AimLocal) : AimLocal);
        const auto Desired = (Aim - Pilot.GetSightOrigin()).Rotation();
        const auto Current = Pilot.GetSightDirection().Rotation();
        Input(EKeys::MouseX, IE_Axis, static_cast<float>(FMath::Clamp(FMath::FindDeltaAngleDegrees(Current.Yaw, Desired.Yaw)*14., -60., 60.)));
        Input(EKeys::MouseY, IE_Axis, static_cast<float>(FMath::Clamp((Desired.Pitch - Current.Pitch)*14., -60., 60.)));
        if (N == 16) Tap(EKeys::One);
        if (N == 73) Input(EKeys::Four, IE_Pressed, 1.f);
        if (N == 94) Input(EKeys::Four, IE_Released, 0.f);
        if (N == 99) Tap(EKeys::R);
        if (N == 152) Tap(EKeys::Five);
        if (N == 202) { Tap(EKeys::One); Tap(EKeys::Two); Tap(EKeys::Three); }
        const auto* FX = Target.GetImpactEffects();
        bSawLaserStroke |= FX->GetActiveLaserLinkCount() > 0;
        bSawBallistic |= FX->GetActiveBallisticCount() > 0 && Pilot.GetTracersInFlight() > 0;
        bSawExplosion |= FX->GetActiveMissileCount() > 0;
        if (bFilmFrames) Capture(*FString::Printf(TEXT("Frame-%04d.png"), N));
        else if (N == 44) Capture(TEXT("Impact-Laser.png"));
        else if (N == 67) Capture(TEXT("Impact-Scorch.png"));
        else if (N == 86) Capture(TEXT("Impact-MG.png"));
        else if (N == 170) Capture(TEXT("Impact-LRM.png"));
        else if (N == 238) Capture(TEXT("Impact-Destruction.png"));
        if (N == 272)
        {
            Check(bSawLaserStroke, TEXT("sweeping a live laser joins contacts on a moving plate"));
            Check(bSawBallistic, TEXT("the demo records ballistic surface impacts and flight"));
            Check(bSawExplosion, TEXT("the demo records a missile explosion on the enemy"));
            Check(FX->GetDestructionBurstCount() > 0, TEXT("concentrated cockpit fire causes a destruction burst"));
            const int32 Bursts = FX->GetDestructionBurstCount();
            const auto Wreck = Range.TraceRange(Pilot.GetSightOrigin(), Aim, &Pilot);
            const bool bWreck = Wreck.Walker == &Target && Target.GetDamageModel().IsMechDestroyed();
            Check(bWreck, TEXT("the final burn disables the target and the wreck still blocks fire"));
            if (bWreck)
                Target.ApplySurfaceDamage(Wreck, 11.f);
            Check(FX->GetDestructionBurstCount() == Bursts, TEXT("hitting a wreck cannot replay its destruction"));
            Target.ResetTarget();
            Check(FX->GetDestructionBurstCount() == 0, TEXT("repair clears the wreck effects"));
            Range.GetWorldTimerManager().ClearTimer(Timer);
            UE_LOG(LogTemp, Display, TEXT("Range impact demo %s | %s"), bPassed ? TEXT("PASSED") : TEXT("FAILED"), *Range.GetBuildLabel());
            FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
        }
    }

    void CheckLaserBurn()
    {
        const int Counts[] = {2, 2, 1, 2, 2};
        for (int32 Group = 1; Group <= 5; ++Group)
        {
            const auto Status = Pilot.GetWeaponGroupStatus(Group);
            Check(Status.Online == Counts[Group-1] && Status.Installed == Counts[Group-1], TEXT("stock group populated and online"));
        }
        const auto& Shot = Pilot.GetLastShot();
        Check(Shot.bHitChassis && Shot.Damage.ArmorDamage > 0.f && Pilot.GetWeaponGroupStatus(1).bFiring,
            TEXT("paired ER large lasers burn over time"));
        FVector BeamStart, BeamEnd;
        Check(Shot.Victim == &Target && !Shot.Bone.IsNone() && Shot.Normal.IsUnit() &&
            Pilot.GetActiveBeamSegment(Shot.Hardpoint, BeamStart, BeamEnd) && BeamEnd.Equals(Shot.Impact, 1.) &&
            Target.GetImpactEffects()->GetActiveScorchCount() > 0, TEXT("the live beam and scorch share the armor contact"));
        Check(Pilot.GetMuzzleLocation(0).Y < Pilot.GetMuzzleLocation(1).Y &&
            Pilot.GetMuzzleLocation(2).Z < Pilot.GetMuzzleLocation(0).Z, TEXT("separate left/right and upper/lower laser sockets"));
        Tap(EKeys::RightMouseButton);
        Tap(EKeys::ThumbMouseButton);
        Input(EKeys::Four, IE_Pressed, 1.f);
        Tap(EKeys::Five);
        After(0.22f, &FRangeSmokeCheck::CheckGroups);
    }

    void CheckGroups()
    {
        Check(Target.GetImpactEffects()->GetActiveBallisticCount() > 0 && Pilot.GetTracersInFlight() > 0,
            TEXT("MG rounds land on armor while their travelling tracers are visible"));
        MGAfterBurst = Pilot.GetWeaponGroupStatus(4).Ammo;
        Check(MGAfterBurst < 2200 && MGAfterBurst >= 2192 && Pilot.GetWeaponGroupStatus(2).bFiring &&
            Pilot.GetWeaponGroupStatus(3).bFiring && Pilot.GetHeatFraction() > .18f && Pilot.GetHeatFraction() < .40f,
            TEXT("simultaneous arm lasers, torso pulse, hold-fired MGs and heat"));
        Check(!Pilot.HasSelectedTarget() && Pilot.GetWeaponGroupStatus(5).Ammo == 440 &&
            Pilot.GetWeaponGroupStatus(5).bFiring, TEXT("dumb-fired shoulder streams spend shared ammo"));
        Capture(TEXT("HUD-Weapons.png"));
        Input(EKeys::Four, IE_Released, 0.f);
        After(0.35f, &FRangeSmokeCheck::LongLane);
    }

    void LongLane()
    {
        Check(Pilot.GetWeaponGroupStatus(4).Ammo == MGAfterBurst, TEXT("MG stops on release"));
        Tap(EKeys::F2);
        After(0.12f, &FRangeSmokeCheck::SelectLongTarget);
    }

    void SelectLongTarget()
    {
        Check(FVector::Dist2D(Pilot.GetActorLocation(), Target.GetActorLocation()) > 29000., TEXT("F2 deploys 300 m target"));
        Check(Pilot.GetWeaponGroupStatus(5).Ammo == 480 && Pilot.GetMissilesInFlight() == 0, TEXT("range change clears outgoing fire and rearms"));
        const auto* FX = Target.GetImpactEffects();
        Check(!FX->GetActiveScorchCount() && !FX->GetActiveBallisticCount() && !FX->GetActiveMissileCount() &&
            !Pilot.GetTracersInFlight(), TEXT("redeploy clears projected damage marks and tracers"));
        FreshHealth = TargetHealth();
        ScoreBeforeSalvo = Pilot.GetSystems().DamageDealt;
        Tap(EKeys::R);
        After(1.65f, &FRangeSmokeCheck::FireGuided);
    }

    void FireGuided()
    {
        Check(Pilot.HasSelectedTarget() && Pilot.GetMissileLockFraction() == 1.f, TEXT("R acquires a visible target and completes lock"));
        Capture(TEXT("HUD-LongLane.png"));
        Tap(EKeys::Five);
        After(0.82f, &FRangeSmokeCheck::CheckMissiles);
    }

    void CheckMissiles()
    {
        Check(Pilot.GetWeaponGroupStatus(5).Ammo == 440 && Pilot.GetMissilesInFlight() == 40 && TargetHealth() == FreshHealth,
            TEXT("two LRMs stream from physical racks and take time to arrive"));
        Capture(TEXT("HUD-Missiles.png"));
        // At 245 m/s the first round crosses 300 m in 1.22 s. Sample halfway through the 0.45 s stream.
        constexpr float MidArrival = 300.f / 245.f + .225f;
        After(MidArrival - .82f, &FRangeSmokeCheck::CheckFirstImpacts);
    }

    void CheckFirstImpacts()
    {
        const double Damage = FreshHealth - TargetHealth();
        Check(Target.GetImpactEffects()->GetActiveMissileCount() > 0, TEXT("an arriving missile bursts on the struck armor"));
        Check(Damage > 0. && Damage < 40. && Pilot.GetMissilesInFlight() > 0,
            TEXT("at 300 m the direct-fire stream has both impacts and airborne missiles at its midpoint"));
        After(1.05f, &FRangeSmokeCheck::CheckMissileHits);
    }

    void CheckMissileHits()
    {
        const double Damage = FreshHealth - TargetHealth();
        UE_LOG(LogTemp, Display, TEXT("Armament | nine mounts, 300 m locked salvo dealt %.2f damage, %d missiles left"),
            Damage, Pilot.GetWeaponGroupStatus(5).Ammo);
        // Each landed missile is 1 damage at 300 m. The stock spread permits misses and
        // shoulder hits absorb 0.1. At least half this centered volley must land.
        Check(Damage >= 20. && Damage <= 40.01 && Pilot.GetMissilesInFlight() == 0,
            TEXT("the paired 20-tube racks resolve their dispersed 300 m impacts"));
        int32 SectionsHit = 0;
        for (const auto& Def : MechChassis::DefaultChassis.Regions)
            if (Target.GetDamageModel().GetHealth(Def.Region).Armor < Def.MaxArmor) ++SectionsHit;
        Check(SectionsHit > 1 && FMath::Abs(Pilot.GetSystems().DamageDealt - ScoreBeforeSalvo - Damage) < .01,
            TEXT("missile spread damages distinct sections and the score credits only HP removed"));
        Pilot.ApplyWeaponDamage(ERegion::LeftTorso, 1000.f);
        Check(Pilot.GetWeaponGroupStatus(1).Online == 1 && Pilot.GetWeaponGroupStatus(3).Online == 0 &&
            Pilot.GetWeaponGroupStatus(4).Online == 2 && Pilot.GetWeaponGroupStatus(5).Online == 1,
            TEXT("destroyed left torso isolates its launcher, pulse and arm weapons"));
        Check(Pilot.GetWeaponGroupStatus(5).Ammo == 200,
            TEXT("after firing 40 missiles, losing the left bin leaves 200 in the right torso"));
        // Undirected so the excess stays in the right torso: directed overkill now carries 40% inward
        // and would destroy the target through its center torso.
        Target.ApplyWeaponDamage(ERegion::RightTorso, 1000.f, MechChassis::EArmorFacing::Undirected);
        UE_LOG(LogTemp, Display, TEXT("Armament | target after right torso loss: group 4 online %d ammo %d, group 5 online %d ammo %d"),
            Target.GetWeaponGroupStatus(4).Online, Target.GetWeaponGroupStatus(4).Ammo,
            Target.GetWeaponGroupStatus(5).Online, Target.GetWeaponGroupStatus(5).Ammo);
        Check(Target.GetWeaponGroupStatus(4).Online == 1 && Target.GetWeaponGroupStatus(4).Ammo == 0 &&
            Target.GetWeaponGroupStatus(5).Ammo == 240,
            TEXT("right torso loss empties the surviving center gun and leaves the target's left missile bin"));
        Tap(EKeys::F2);
        After(0.12f, &FRangeSmokeCheck::CoverOneMuzzle);
    }

    void CoverOneMuzzle()
    {
        Check(Target.GetWeaponGroupStatus(4).Ammo == 2200 && Target.GetWeaponGroupStatus(5).Ammo == 480,
            TEXT("lane repair restores the target's section-mounted ammunition"));
        FreshHealth = TargetHealth();
        const FVector Muzzle = Pilot.GetMuzzleLocation(1);
        const FVector Center = Target.GetRegionCenter(ERegion::Hull);
        TestCover = NewObject<UBoxComponent>(&Range);
        TestCover->SetBoxExtent(FVector(12., 28., 35.));
        TestCover->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        TestCover->SetCollisionResponseToAllChannels(ECR_Ignore);
        TestCover->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        TestCover->SetWorldLocation(Muzzle + (Center - Muzzle).GetSafeNormal() * 210.);
        TestCover->RegisterComponent();
        Tap(EKeys::One);
        After(1.36f, &FRangeSmokeCheck::CheckSplitCover);
    }

    void CheckSplitCover()
    {
        const double Damage = FreshHealth - TargetHealth();
        UE_LOG(LogTemp, Display, TEXT("Armament | right muzzle behind cover, paired ER large burn dealt %.2f of 22"), Damage);
        Check(FMath::Abs(Damage - 11.) < 0.15 && Pilot.GetLastShot().bHitWorld,
            TEXT("covered right emitter hits cover while the left emitter delivers one full burn"));
        Check(Pilot.GetHitConfirmation(true) > 0.f, TEXT("a blocked second emitter does not clear a confirmed first-emitter hit"));
        const auto& Cockpit = Target.GetDamageModel().GetHealth(ERegion::Cockpit);
        Check(FMath::IsNearlyEqual(Cockpit.FrontArmor, 7.f, .15f) && Cockpit.Structure == 15.f &&
            Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor == 72.f &&
            Pilot.GetImpactEffects()->GetActiveScorchCount() > 0,
            TEXT("one barrel burns eleven points off the canopy armor while its covered partner scorches the obstruction"));
        TestCover->DestroyComponent();
        Tap(EKeys::F6);
        After(0.1f, &FRangeSmokeCheck::StartDriveShot);
    }

    void StartDriveShot()
    {
        Tap(EKeys::LeftMouseButton);
        After(0.35f, &FRangeSmokeCheck::Drive);
    }

    void Drive()
    {
        const auto& Shot = Pilot.GetLastShot();
        Check(Shot.bHitChassis && Shot.Damage.Region == ERegion::Cockpit && Shot.Damage.ArmorDamage > 0,
            TEXT("group one strikes the exposed canopy at the spawn sightline"));
        const auto Frame = Target.GetChassisMesh()->GetComponentTransform();
        const auto LegHit = Range.TraceRange(Frame.TransformPosition(FVector(1000,-288,716)),
            Frame.TransformPosition(FVector(-1000,-288,716)), &Pilot);
        Check(LegHit.Walker == &Target && LegHit.Region == ERegion::LeftLeg && LegHit.Bone == TEXT("Thigh_L"),
            TEXT("fire through the exposed left thigh hits the left leg"));
        const auto Cover = Range.TraceRange(FVector(-650, 1260, 210), FVector(850, 1260, 210), &Pilot);
        Check(Cover.bWorld && !Cover.Walker && Cover.Point.X < 0., TEXT("solid cover occludes the firing line"));
        Input(EKeys::W, IE_Pressed, 1.f);
        Input(EKeys::D, IE_Pressed, 1.f);
        MouseDrag(.38f, 6200.f, 660.f);
        Tap(EKeys::F8);
        After(0.13f, &FRangeSmokeCheck::CheckAimLead);
    }

    void CheckAimLead()
    {
        const double Lead = FMath::FindDeltaAngleDegrees(Pilot.GetSightDirection().Rotation().Yaw,
            Pilot.GetWeaponAimDirection().Rotation().Yaw);
        UE_LOG(LogTemp, Display, TEXT("Piloting | torso %.1f deg, arm leads torso by %.1f deg"), Pilot.GetTorsoYaw(), Lead);
        Check(Pilot.ShowInspection(), TEXT("F8 inspection"));
        Check(Pilot.GetSightDirection().Rotation().Pitch > StartPitch && Pilot.GetTorsoYaw() > 0.f && Lead > 1.,
            TEXT("mouse elevates and twists the torso while the free arm leads"));
        const auto* Mesh = Pilot.FindComponentByClass<UTimberWolfMeshComponent>();
        if (Mesh && Mesh->GetSkinnedAsset())
        {
            auto Forward = [Mesh](FName Bone)
            {
                const FQuat Rest(Mesh->GetSkinnedAsset()->GetComposedRefPoseMatrix(Bone));
                return (Mesh->GetSocketQuaternion(Bone) * Rest.Inverse()).GetForwardVector();
            };
            Check(Forward(TEXT("Muzzle_LA_ERLarge")).Equals(Pilot.GetWeaponAimDirection(), .015),
                TEXT("the animated left barrel follows the independent arm sight"));
            Check(FMath::Abs(FMath::FindDeltaAngleDegrees(Forward(TEXT("Muzzle_LT_LRM20")).Rotation().Yaw,
                    Pilot.GetSightDirection().Rotation().Yaw)) < .25, TEXT("the shoulder rack follows torso yaw"));
            Check(Forward(TEXT("Pelvis")).Equals(Pilot.GetActorForwardVector(), .01),
                TEXT("the lower chassis keeps leg heading during torso twist"));
        }
        Capture(TEXT("HUD-ArmLead.png"));
        Tap(EKeys::F8);
        After(0.34f, &FRangeSmokeCheck::ReleaseThrottle);
    }

    void ReleaseThrottle()
    {
        ReleasedAt = Pilot.GetActorLocation();
        LegHeading = Pilot.GetActorRotation().Yaw;
        Check(Pilot.GetThrottle() > 0.f && Pilot.GetSpeed() > 0.f && FVector::Dist2D(StartPose.GetLocation(), ReleasedAt) > 5.,
            TEXT("W accelerates and moves the chassis"));
        Check(FMath::FindDeltaAngleDegrees(StartPose.Rotator().Yaw, LegHeading) > 3., TEXT("D steers the legs"));
        Input(EKeys::W, IE_Released, 0.f);
        Input(EKeys::D, IE_Released, 0.f);
        Tap(EKeys::NumPadFive);
        MouseDrag(.22f, 0.f, -1140.f);
        CruiseSettleDeadline = Range.GetWorld()->GetTimeSeconds() + 1.5;
        After(0.43f, &FRangeSmokeCheck::CheckCruise);
    }

    void CheckCruise()
    {
        const bool bCaughtArm = Pilot.GetSightDirection().Equals(Pilot.GetWeaponAimDirection(), .01);
        if (!bCaughtArm && Range.GetWorld()->GetTimeSeconds() < CruiseSettleDeadline)
        {
            After(.033f, &FRangeSmokeCheck::CheckCruise);
            return;
        }
        Check(FMath::Abs(FMath::FindDeltaAngleDegrees(LegHeading, Pilot.GetActorRotation().Yaw)) < 3., TEXT("releasing D stops steering"));
        const FVector Travel = Pilot.GetActorLocation() - ReleasedAt;
        const FVector LegDirection = FRotator(0., LegHeading, 0.).Vector();
        Check(FMath::IsNearlyEqual(0.5f, Pilot.GetThrottle(), 0.001f) &&
            Travel.Size2D() > 5. && FVector::DotProduct(Travel.GetSafeNormal2D(), LegDirection) > 0.99,
            TEXT("numpad 5 holds half throttle along the legs while the torso looks elsewhere"));
        SightHeading = Pilot.GetSightDirection().Rotation().Yaw;
        Check(Pilot.GetTorsoYaw() > 15.f && bCaughtArm,
            TEXT("the torso catches the arm without new mouse input"));
        UE_LOG(LogTemp, Display, TEXT("Piloting | cruise %.1f km/h, throttle %.0f%%, legs %.1f deg, torso bearing %.1f deg"),
            Pilot.GetSpeed() * 0.036f, Pilot.GetThrottle() * 100.f, Pilot.GetActorRotation().Yaw, SightHeading);
        Capture(TEXT("HUD-Twist.png"));
        Tap(EKeys::X);
        Tap(EKeys::F);
        After(1.6f, &FRangeSmokeCheck::Reverse);
    }

    void Reverse()
    {
        Check(FMath::IsNearlyZero(Pilot.GetThrottle()) && FMath::IsNearlyZero(Pilot.GetSpeed()), TEXT("X cuts throttle and brakes to rest"));
        Check(FMath::Abs(Pilot.GetTorsoYaw()) < 1.f &&
            FMath::Abs(FMath::FindDeltaAngleDegrees(SightHeading, Pilot.GetActorRotation().Yaw)) < 1. &&
            FMath::Abs(FMath::FindDeltaAngleDegrees(SightHeading, Pilot.GetSightDirection().Rotation().Yaw)) < 1.,
            TEXT("F brings legs under the existing world sightline"));
        ReverseStart = Pilot.GetActorLocation();
        LegHeading = Pilot.GetActorRotation().Yaw;
        Input(EKeys::S, IE_Pressed, 1.f);
        Tap(EKeys::G);
        MouseDrag(.36f, -6400.f);
        After(0.48f, &FRangeSmokeCheck::Center);
    }

    void Center()
    {
        const double Travel = FVector::DotProduct(Pilot.GetActorLocation() - ReverseStart, Pilot.GetActorForwardVector());
        Check(Pilot.GetThrottle() < 0.f && Pilot.GetSpeed() < 0.f && Travel < -5., TEXT("S reverses along the leg heading"));
        Check(Pilot.GetTorsoYaw() < -5.f && Pilot.IsArmLocked() && Pilot.GetWeaponAimDirection().Equals(Pilot.GetSightDirection(), 0.001),
            TEXT("left twist and locked arm sight"));
        Input(EKeys::S, IE_Released, 0.f);
        Tap(EKeys::C);
        Tap(EKeys::Z);
        After(0.9f, &FRangeSmokeCheck::CheckCenterAndZoom);
    }

    void CheckCenterAndZoom()
    {
        Check(Pilot.UsesThrottleDecay() ? FMath::IsNearlyZero(Pilot.GetThrottle()) : Pilot.GetThrottle() < 0.f,
            TEXT("releasing S obeys the pilot throttle-decay preference"));
        Tap(EKeys::X);
        Check(FMath::Abs(Pilot.GetTorsoYaw()) < 1.f && FMath::Abs(FMath::FindDeltaAngleDegrees(LegHeading, Pilot.GetActorRotation().Yaw)) < 1.,
            TEXT("C brings the torso back over stationary legs"));
        Check(CheckCockpitOptic(Controller, Pilot, 1.5f, true), TEXT("Z projects a ten-degree landmark at 1.5x"));
        Tap(EKeys::Z);
        Tap(EKeys::G);
        MouseDrag(1.55f, 18000.f);
        After(1.9f, &FRangeSmokeCheck::FireAtTwistLimit);
    }

    void FireAtTwistLimit()
    {
        const FVector Eye = Pilot.GetSightOrigin();
        const FVector Axis = Pilot.GetWeaponAimDirection();
        const auto Contact = Range.TraceRange(Eye, Eye + Axis * Pilot.GetSightRange(), &Pilot);
        ExpectedImpact = Contact.Point;
        const FVector Muzzle = Pilot.GetMuzzleLocation(1);
        const FVector ToPip = (ExpectedImpact - Muzzle).GetSafeNormal();
        ExpectedMuzzleImpact = Range.TraceRange(Muzzle, ExpectedImpact + ToPip * 2., &Pilot).Point;
        const double Lead = FMath::FindDeltaAngleDegrees(Pilot.GetSightDirection().Rotation().Yaw, Axis.Rotation().Yaw);
        Check(FMath::IsNearlyEqual(Pilot.GetTorsoYaw(), MechChassis::DefaultChassis.MaxTorsoYawDegrees, 0.5f) &&
            Lead > 1. && Lead < 45. && Contact.bWorld, TEXT("physical torso stop and separate bounded arm arc"));
        Check(CheckCockpitOptic(Controller, Pilot, 2.f, true), TEXT("the second optical step doubles a landmark's displacement"));
        FiredAt = Range.GetWorld()->GetTimeSeconds();
        Tap(EKeys::LeftMouseButton);
        Tap(EKeys::Z);
        After(0.15f, &FRangeSmokeCheck::CheckImpact);
    }

    void CheckImpact()
    {
        const auto& Shot = Pilot.GetLastShot();
        const double MissDistance = FVector::Distance(Shot.Impact, ExpectedImpact);
        const double MuzzleError = FVector::Distance(Shot.Impact, ExpectedMuzzleImpact);
        UE_LOG(LogTemp, Display, TEXT("Piloting | full-twist arm laser: %.1f cm from cockpit pip, %.1f cm from muzzle trace, mount %d world %d"),
            MissDistance, MuzzleError, Shot.Hardpoint, Shot.bHitWorld);
        Check(Shot.Time >= FiredAt && Shot.bHitWorld && Shot.Hardpoint == 1 && MuzzleError < 10.,
            TEXT("right arm laser follows its free-arm sightline up to the first physical obstruction"));
        Check(CheckCockpitOptic(Controller, Pilot, 1.f, true), TEXT("zoom cycles back to the configured base vertical field"));
        const FVector Eye = Pilot.GetSightOrigin();
        const auto TorsoHit = Range.TraceRange(Eye, Eye + Pilot.GetSightDirection() * Pilot.GetSightRange(), &Pilot);
        Check(FVector::Distance(TorsoHit.Point, ExpectedImpact) > 150., TEXT("torso and arm sights separated at full twist"));
        ExpectedImpact = TorsoHit.Point;
        const FVector Muzzle = Pilot.GetMuzzleLocation(4);
        ExpectedMuzzleImpact = Range.TraceRange(Muzzle, ExpectedImpact + (ExpectedImpact - Muzzle).GetSafeNormal() * 2., &Pilot).Point;
        FiredAt = Range.GetWorld()->GetTimeSeconds();
        Tap(EKeys::Three);
        After(0.12f, &FRangeSmokeCheck::CheckTorsoWeapon);
    }

    void CheckTorsoWeapon()
    {
        const auto& Shot = Pilot.GetLastShot();
        Check(Shot.Time >= FiredAt && Shot.Hardpoint == 4 && FVector::Distance(Shot.Impact, ExpectedMuzzleImpact) < 10.,
            TEXT("left torso pulse stays on the cross during independent free-arm fire"));
        SightHeading = Pilot.GetSightDirection().Rotation().Yaw;
        Input(EKeys::RightShift, IE_Pressed, 1.f);
        Input(EKeys::LeftControl, IE_Pressed, 1.f);
        Input(EKeys::MouseX, IE_Axis, -8000.f);
        Input(EKeys::MouseY, IE_Axis, 8000.f);
        After(0.15f, &FRangeSmokeCheck::CheckFreeLook);
    }

    void CheckFreeLook()
    {
        const FRotator Sight = Pilot.GetSightDirection().Rotation();
        const FRotator View = Controller.PlayerCameraManager->GetCameraRotation();
        Check(Pilot.IsFreeLooking() && Pilot.IsArmLocked() && Pilot.GetWeaponAimDirection().Equals(Pilot.GetSightDirection(), 0.001),
            TEXT("held Right Shift temporarily couples the sights"));
        Check(FMath::Abs(FMath::FindDeltaAngleDegrees(SightHeading, Sight.Yaw)) < 0.1 &&
            FMath::Abs(FMath::FindDeltaAngleDegrees(Sight.Yaw, View.Yaw) + TimberWolf::FreeLookYawLimit) < 0.2 &&
            FMath::Abs(View.Pitch - Sight.Pitch - TimberWolf::FreeLookPitchLimit) < 0.2,
            TEXT("free look reaches the stock yaw and pitch stops without moving the torso"));
        Input(EKeys::LeftControl, IE_Released, 0.f);
        Input(EKeys::RightShift, IE_Released, 0.f);
        Target.ApplyWeaponDamage(ERegion::Hull, 10000.f);
        Check(Target.GetDamageModel().IsDisabled(ERegion::Hull), TEXT("disabled target hull"));
        Tap(EKeys::F6);
        After(0.12f, &FRangeSmokeCheck::Finish);
    }

    void Finish()
    {
        Check(!Pilot.IsFreeLooking() && !Pilot.IsArmLocked() &&
            Pilot.GetSightDirection().Equals(Controller.PlayerCameraManager->GetCameraRotation().Vector(), 0.005),
            TEXT("releasing the temporary controls restores cockpit aim"));
        const auto& Hull = Target.GetDamageModel().GetHealth(ERegion::Hull);
        Check(Hull.Armor == MechChassis::GetRegionDefinition(MechChassis::DefaultChassis, ERegion::Hull).MaxArmor &&
            !Target.GetDamageModel().IsDisabled(ERegion::Hull), TEXT("F6 restores target and stock loadout"));
        UE_LOG(LogTemp, Display, TEXT("Range smoke | cockpit and armament stage %s"), bPassed ? TEXT("passed") : TEXT("FAILED"));
        StartControls(false);
    }

    void StartControls(bool bCanyonOnly, bool bParity = false, TFunction<bool(const Armory::FLoadout&)> LaserFixture = {})
    {
        Controls = MakeShared<FRangeControlSmoke>(Range, Controller, Pilot, Target, [this, bParity](bool bControlsPassed)
        {
            bPassed = bPassed && bControlsPassed;
            if (bParity)
            {
                UE_LOG(LogTemp, Display, TEXT("Range parity %s | %s"), bPassed ? TEXT("PASSED") : TEXT("FAILED"), *Range.GetBuildLabel());
            }
            else if (bPassed)
            {
                UE_LOG(LogTemp, Display, TEXT("Range smoke PASSED | %s"), *Range.GetBuildLabel());
            }
            FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
        });
        if (LaserFixture) Controls->StartApprovedLasers(MoveTemp(LaserFixture));
        else Controls->Start(bCanyonOnly, bParity);
    }
};

#include "RangeCockpitViewSmoke.inl"
#include "RangeBeamSidesSmoke.inl"
#include "RangeDragonSlayerSmoke.inl"
#include "RangeNativeTimberWolfHitsSmoke.inl"
#include "RangeStockPortSmoke.inl"
#include "RangeClassicAudioSmoke.inl"
#include "RangeActionAudioSmoke.inl"
#include "RangeSightSmoke.inl"
#include "RangeWeaponShowcase.inl"

void ARangeGameMode::RunSmokeCheck()
{
    auto* PC = GetWorld()->GetFirstPlayerController();
    auto* Pilot = PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
    auto* RangeTarget = GetRangeTarget();
    if (!Pilot || !RangeTarget)
    {
        UE_LOG(LogTemp, Error, TEXT("Range smoke failed at player possession or target spawn"));
        FPlatformMisc::RequestExitWithStatus(false, 1);
        return;
    }
    // Imported training layouts contain only enemies. Give this team-spotting drill an actual wingman.
    if (!RangeFriendly && FParse::Param(FCommandLine::Get(), TEXT("RangeSensorArc")))
        RangeFriendly = GetWorld()->SpawnActor<ARangeWalker>(Pilot->GetActorLocation() + FVector(0.,0.,3000.), FRotator::ZeroRotator);
    SmokeCheck = MakeShared<FRangeSmokeCheck>(*this, *PC, *Pilot, *RangeTarget);
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeApprovedLasers")))
    {
        SmokeCheck->Start([Pilot](const Armory::FLoadout& Fit)
        {
            if (!Pilot->Arsenal.SetLoadout(Fit)) return false;
            Pilot->RefreshFittedWeapons();
            return true;
        });
        return;
    }
    SmokeCheck->Start();
}
