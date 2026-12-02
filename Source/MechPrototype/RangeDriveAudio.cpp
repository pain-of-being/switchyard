#include "RangeWalker.h"
#include "RangeFootstepSurface.h"
#include "RangeArena.h"
#include "RangeGameMode.h"
#include "RangeImpactFXComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "RangeClassicAudio.h"

#include "Components/AudioComponent.h"
#include "Components/SceneComponent.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWave.h"
#include "TimberWolfDrive.h"
#include "TimberWolfMeshComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/UObjectIterator.h"

void ARangeWalker::SetupDriveAudio()
{
    static ConstructorHelpers::FObjectFinderOptional<USoundWave> Idle(TEXT("/Game/Switchyard/Audio/ReactorIdle.ReactorIdle"));
    static ConstructorHelpers::FObjectFinderOptional<USoundWave> Load(TEXT("/Game/Switchyard/Audio/DriveLoad.DriveLoad"));
    ReactorLoop = CreateDefaultSubobject<UAudioComponent>(TEXT("ReactorIdleLoop"));
    DriveLoop = CreateDefaultSubobject<UAudioComponent>(TEXT("DrivetrainLoop"));
    for (UAudioComponent* Voice : {ReactorLoop.Get(), DriveLoop.Get()})
    {
        Voice->SetupAttachment(Torso);
        Voice->bAutoActivate = false;
        Voice->bStopWhenOwnerDestroyed = true;
        Voice->bOverrideAttenuation = true;
        auto& Distance = Voice->AttenuationOverrides;
        Distance.bAttenuate = true;
        Distance.bSpatialize = true;
        Distance.AttenuationShapeExtents = FVector(500.f, 0.f, 0.f);
        Distance.FalloffDistance = 3200.f;
        // The machinery surrounds the seated pilot. An exterior observer hears it at the hull.
        Distance.NonSpatializedRadiusStart = 600.f;
        Distance.NonSpatializedRadiusEnd = 320.f;
    }
    EquipmentAttenuation = CreateDefaultSubobject<USoundAttenuation>(TEXT("EquipmentAttenuation"));
    EquipmentAttenuation->Attenuation = ReactorLoop->AttenuationOverrides;
    ReactorLoop->SetSound(Idle.Get());
    ReactorLoop->SetVolumeMultiplier(.26f);
    DriveLoop->SetSound(Load.Get());
}

namespace
{
void SetMotorSound(UAudioComponent* Voice, USoundBase* Sound)
{
    if (!Voice || Voice->Sound == Sound) return;
    Voice->Stop();
    Voice->SetSound(Sound);
}

void SetMotor(UAudioComponent* Voice, bool bMoving, float Gain, float Pitch = 1.f)
{
    if (!Voice || !Voice->Sound) return;
    const auto State = Voice->GetPlayState();
    if (bMoving)
    {
        if (!FMath::IsNearlyEqual(Voice->VolumeMultiplier, Gain, .001f)) Voice->SetVolumeMultiplier(Gain);
        if (!FMath::IsNearlyEqual(Voice->PitchMultiplier, Pitch, .001f)) Voice->SetPitchMultiplier(Pitch);
        if (State == EAudioComponentPlayState::Stopped || State == EAudioComponentPlayState::FadingOut)
            Voice->FadeIn(.085f);
    }
    else if (State == EAudioComponentPlayState::Playing || State == EAudioComponentPlayState::FadingIn)
        Voice->FadeOut(.13f, 0.f);
}
}

void ARangeWalker::InitDriveAudio()
{
    JetLoop->bOverrideAttenuation = true;
    JetLoop->AttenuationOverrides = ReactorLoop->AttenuationOverrides;
    JetValve->bOverrideAttenuation = true;
    JetValve->AttenuationOverrides = JetLoop->AttenuationOverrides;
    const bool Alternate = RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump;
    USoundBase* Burn = RangeClassicAudio::FindWave(TEXT("JetBurn"));
    if (!Burn && !Alternate) Burn = GetDefault<ARangeWalker>()->JetLoop->Sound;
    SetMotorSound(JetLoop, Burn);
    if (bJetAudioActive && Systems.bJets && Burn && !JetLoop->IsPlaying()) JetLoop->Play();
    JetValve->Stop();
    JetValve->SetSound(nullptr);
    JetIgnition = RangeClassicAudio::FindWave(TEXT("JetIgnition"));
    JetCutoff = RangeClassicAudio::FindWave(TEXT("JetCutoff"));
    CoolantCockpitSound = RangeClassicAudio::FindWave(TEXT("CoolantCockpit"));
    CoolantExteriorSound = RangeClassicAudio::FindWave(TEXT("CoolantExterior"));
    UavLaunchSound = RangeClassicAudio::FindWave(TEXT("UAVLaunch"));
    auto Voice = [this](const TCHAR* Name, bool bInside) -> UAudioComponent*
    {
        auto* Audio = NewObject<UAudioComponent>(this, Name);
        Audio->bAutoActivate = false;
        Audio->bStopWhenOwnerDestroyed = true;
        Audio->SetupAttachment(Torso);
        Audio->bAllowSpatialization = !bInside;
        if (!bInside)
        {
            Audio->bOverrideAttenuation = true;
            Audio->AttenuationOverrides = ReactorLoop->AttenuationOverrides;
        }
        Audio->RegisterComponent();
        return Audio;
    };
    if (!ComputerLoop && RangeClassicAudio::IsEnabled())
    {
        ComputerLoop = Voice(TEXT("CabinElectronics"), true);
        YawMotor = Voice(TEXT("TorsoYawMotor"), false);
        PitchMotor = Voice(TEXT("TorsoPitchMotor"), false);
        PowerMotor = Voice(TEXT("ReactorIgnition"), false);
        PowerMotor->SetVolumeMultiplier(.28f);
    }
    SetMotorSound(ComputerLoop, RangeClassicAudio::FindWave(TEXT("CockpitHum")));
    SetDriveAudioForChassis(IsDragonSlayer() || Arsenal.GetLoadout().UsesStockPorts());
}

void ARangeWalker::SetDriveAudioForChassis(bool bVictor)
{
    const auto* Defaults = GetDefault<ARangeWalker>();
    const bool Alternate = RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump;
    const FString Prefix = bVictor ? TEXT("Victor") : TEXT("");
    auto SetVoice = [&Prefix, Alternate](UAudioComponent* Voice, const TCHAR* Name, USoundBase* Authored = nullptr)
    {
        USoundBase* Sound = RangeClassicAudio::FindWave(Prefix + Name);
        SetMotorSound(Voice, !Sound && !Alternate ? Authored : Sound);
    };
    SetVoice(ReactorLoop, TEXT("ReactorIdle"), Defaults->ReactorLoop->Sound);
    SetVoice(DriveLoop, TEXT("DriveLoad"), Defaults->DriveLoop->Sound);
    SetVoice(YawMotor, TEXT("TorsoYaw"));
    SetVoice(PitchMotor, TEXT("TorsoPitch"));
    PowerUpSound = RangeClassicAudio::FindWave(bVictor ? TEXT("VictorPowerUp") : TEXT("PowerUp"));
    PowerDownSound = RangeClassicAudio::FindWave(bVictor ? TEXT("VictorPowerDown") : TEXT("PowerDown"));
    if (PowerMotor)
    {
        USoundWave* Transition = Systems.Power == ERangePower::Starting ? PowerUpSound.Get() :
            Systems.Power == ERangePower::Stopping ? PowerDownSound.Get() : nullptr;
        SetMotorSound(PowerMotor, Transition);
        const float Offset = FRangePilotSystems::PowerTransitionSeconds - Systems.PowerSecondsLeft;
        if (Transition && !PowerMotor->IsPlaying() && Offset >= 0.f && Offset < Transition->GetDuration())
            PowerMotor->Play(Offset);
    }
}

void ARangeWalker::RefreshAudioTrack()
{
    CockpitAlertSounds.Empty();
    TargetSounds.Empty();
    for (UAudioComponent* Cue : {CockpitAlertVoice.Get(), CockpitHeatWarning.Get(), CockpitOverheatVent.Get(), TargetVoice.Get()})
        if (Cue && Cue->IsPlaying()) Cue->Stop();
    if (MissileTone) MissileTone->Stop();
    if (LockFraction > 0.f && LockFraction < 1.f) PlayTargetCue(false, TEXT("MissileAcquiring"), .03162f);
    InitDriveAudio();
    ChassisMesh->LoadFootfallSounds();
    LoadClassicWeaponSounds();
    RefreshBurnTakes();
    if (ImpactFX) ImpactFX->RefreshAudioTrack();
    for (int32 Index = 0; Index < WeaponEmitters.Num(); ++Index)
    {
        auto* Emitter = WeaponEmitters[Index].Get();
        if (!Emitter) continue;
        if (Emitter->IsPlaying()) Emitter->Stop();
        if (const auto Weapon = Arsenal.MountedWeapon(Index))
        {
            ConfigureMountFiringSound(Index, *Weapon);
            const auto& Cycle = Arsenal.Cycles[Index];
            if (Cycle.ChargeStart >= 0.)
            {
                const auto Type = static_cast<int32>(*Weapon);
                Emitter->SetSound(Cycle.bAtFullCharge ? HoldSounds[Type] : ChargeSounds[Type]);
                Emitter->Play(Cycle.bAtFullCharge ? 0.f : static_cast<float>(Arsenal.Time - Cycle.ChargeStart));
            }
            else if (Cycle.BurnLeft > 0.)
            {
                Emitter->SetSound(StartBurnSound(Index, *Weapon));
                Emitter->Play(static_cast<float>(Arsenal.Time - Cycle.LastStart));
            }
        }
        else if (Armory::SameId(Arsenal.GetLoadout().ItemIdAt(Index), "AMS"))
            Emitter->SetSound(GetAMSFiringSound(Index));
    }
}

void ARangeWalker::UpdateCabinAudio(float Dt)
{
    const bool bOnline = ReactorOnline();
    if (PowerMotor && LastDrivePower != Systems.Power)
    {
        USoundWave* Change = nullptr;
        if (Systems.Power == ERangePower::Starting) Change = PowerUpSound;
        if (Systems.Power == ERangePower::Stopping) Change = PowerDownSound;
        if (Change)
        {
            PowerMotor->Stop();
            PowerMotor->SetSound(Change);
            PowerMotor->Play();
        }
    }
    LastDrivePower = Systems.Power;
    SetMotor(ComputerLoop, bOnline && IsPilotListenerInCockpit(), .07f);
    const float YawRate = Dt > UE_SMALL_NUMBER ? FMath::Abs(TorsoYaw - LastAudioYaw) / (Dt * GetYawAxis().TorsoRate) : 0.f;
    const float PitchRate = Dt > UE_SMALL_NUMBER ? FMath::Abs(Pitch - LastAudioPitch) / (Dt * GetPitchAxis().TorsoRate) : 0.f;
    LastAudioYaw = TorsoYaw;
    LastAudioPitch = Pitch;
    auto Slew = [bOnline](UAudioComponent* Voice, float Rate)
    {
        const float Load = FMath::Clamp(Rate, 0.f, 1.f);
        SetMotor(Voice, bOnline && Load > .012f, .17f * FMath::Min(1.f, .52f + Load), .94f + .10f * Load);
    };
    Slew(YawMotor, YawRate);
    Slew(PitchMotor, PitchRate);
}

void ARangeWalker::SetMenuAudioPaused(bool bPaused)
{
    if (bPaused)
    {
        // Claim idle components too: the opening game tick can still start a reactor or a Canyon bed.
        for (TObjectIterator<UAudioComponent> It; It; ++It)
        {
            if (It->GetWorld() != GetWorld() || It->bIsMusic || It->bIsUISound || It->bIsPaused) continue;
            It->SetPaused(true);
            MenuPausedAudio.Add(*It);
        }
    }
    else
    {
        for (const auto& WeakVoice : MenuPausedAudio)
            if (UAudioComponent* Voice = WeakVoice.Get()) Voice->SetPaused(false);
        MenuPausedAudio.Reset();
    }
}

void ARangeWalker::SilenceDriveAudio()
{
    DriveLoad = 0.f;
    for (UAudioComponent* Voice : {ReactorLoop.Get(), DriveLoop.Get()})
    {
        const auto State = Voice->GetPlayState();
        if (State == EAudioComponentPlayState::Playing || State == EAudioComponentPlayState::FadingIn)
            Voice->FadeOut(.18f, 0.f);
    }
}

void ARangeWalker::UnPossessed()
{
    ResetCockpitAlerts();
    SetPilotInteriorVisible(false);
    if (Hangar || PauseMenu) SetPage(ERangePage::Cockpit);
    for (UAudioComponent* Voice : {ComputerLoop.Get(), YawMotor.Get(), PitchMotor.Get(), PowerMotor.Get()})
        if (Voice) Voice->Stop();
    JetLoop->Stop();
    JetValve->Stop();
    bJetAudioActive = false;
    SilenceDriveAudio();
    Super::UnPossessed();
}

void ARangeWalker::UpdateDriveAudio(float Dt)
{
    UpdateCabinAudio(Dt);
    if (!ReactorOnline())
    {
        SilenceDriveAudio();
        return;
    }
    const auto IdleState = ReactorLoop->GetPlayState();
    if (ReactorLoop->Sound && (IdleState == EAudioComponentPlayState::Stopped || IdleState == EAudioComponentPlayState::FadingOut))
        ReactorLoop->FadeIn(.28f);
    if (Dt <= 0.f) return;

    const double TopSpeed = SignedStep < 0.f ? GetDriveCalibration().Reverse : GetDriveCalibration().Forward;
    const float Travel = FMath::Abs(SignedStep) / static_cast<float>(Dt * TopSpeed);
    const float Turn = FMath::Abs(TurnStep) / static_cast<float>(Dt * GetDriveCalibration().Turn.Low * TimberWolf::DegPerRadian);
    const float Target = Systems.bGrounded ? FMath::Clamp(FMath::Max(Travel, .38f * Turn), 0.f, 1.f) : 0.f;
    const float TimeConstant = Target > DriveLoad ? .20f : .34f;
    DriveLoad += (Target - DriveLoad) * (1.f - FMath::Exp(-Dt / TimeConstant));
    if (DriveLoad < .012f && Target < .012f)
    {
        if (DriveLoop->IsPlaying()) DriveLoop->Stop();
        return;
    }

    const float Gain = .55f * DriveLoad;
    const float DrivePitch = .86f + .27f * DriveLoad;
    if (!FMath::IsNearlyEqual(DriveLoop->VolumeMultiplier, Gain, .0005f)) DriveLoop->SetVolumeMultiplier(Gain);
    if (!FMath::IsNearlyEqual(DriveLoop->PitchMultiplier, DrivePitch, .0005f)) DriveLoop->SetPitchMultiplier(DrivePitch);
    const auto State = DriveLoop->GetPlayState();
    if (DriveLoop->Sound && (State == EAudioComponentPlayState::Stopped || State == EAudioComponentPlayState::FadingOut))
        DriveLoop->FadeIn(.08f);
}

void ARangeWalker::NotifyWaterFootfall()
{
    if (bEnteredWaterThisDrop || !IsPlayerControlled() || !IsLocallyControlled()) return;
    bEnteredWaterThisDrop = true;
    RangeClassicAudio::PlayReaction(this, TEXT("WaterEntry"));
}

const TCHAR* RangeFootsteps::Voice(ESurface Surface)
{
    switch (Surface)
    {
        case ESurface::Sand: return TEXT("Sand");
        case ESurface::Rock: return TEXT("Rock");
        case ESurface::Water: return TEXT("Water");
        default: return TEXT("Ground");
    }
}

RangeFootsteps::ESurface RangeFootsteps::AtSole(const ARangeWalker& Walker, const FVector& Sole, FName& Material)
{
    static const FName ForestTag(TEXT("Native2017_ForestColony2017"));
    Material = NAME_None;
    const UWorld* World = Walker.GetWorld();
    if (!World) return ESurface::Dirt;
    const auto* Range = World->GetAuthGameMode<ARangeGameMode>();
    const ARangeArena* Arena = Range ? Range->GetArena() : nullptr;
    if (Arena && Arena->IsFootInWater(Sole))
    {
        Material = Arena->ActorHasTag(ForestTag) ? TEXT("ForestColonyWater") : TEXT("CanyonWater");
        return ESurface::Water;
    }
    FHitResult Hit;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(FootContactMaterial), true, &Walker);
    Query.bReturnFaceIndex = true;
    if (!World->LineTraceSingleByChannel(Hit, Sole + FVector(0,0,120), Sole - FVector(0,0,240), ECC_Visibility, Query))
        return ESurface::Dirt;
    auto* Component = Hit.GetComponent();
    if (!Component) return ESurface::Dirt;
    int32 Section = INDEX_NONE;
    const UMaterialInterface* Finish = Hit.FaceIndex != INDEX_NONE ? Component->GetMaterialFromCollisionFaceIndex(Hit.FaceIndex, Section) : nullptr;
    if (!Finish && Component->GetNumMaterials() == 1) Finish = Component->GetMaterial(0);
    if (Finish) Material = Finish->GetFName();
    const auto* MeshComponent = Cast<UStaticMeshComponent>(Component);
    const UStaticMesh* Mesh = MeshComponent ? MeshComponent->GetStaticMesh().Get() : nullptr;
    const FString Name = Material.ToString();
    if (Mesh && Hit.GetActor() && Hit.GetActor()->ActorHasTag(ForestTag))
    {
        // A remote pilot hears the water from the local level without an authoritative GameMode.
        if (!Arena && World->GetNetMode() == NM_Client)
            for (TActorIterator<ARangeArena> It(World); It; ++It)
                if (It->ActorHasTag(ForestTag) && It->IsFootInWater(Sole))
                {
                    Material = TEXT("ForestColonyWater");
                    return ESurface::Water;
                }
        if (Hit.GetActor()->ActorHasTag(TEXT("Native2017Ground")))
        {
            if (Material == TEXT("MI_Ground00") || Material == TEXT("MI_Ground06")) return ESurface::Sand;
            if (Material == TEXT("MI_Ground04") || Material == TEXT("MI_Ground05")) return ESurface::Rock;
            return ESurface::Dirt;
        }
        // The original solid proxies use a shared engine finish. Identify the placed rock or span itself.
        const FString Shape = Mesh->GetName();
        if (Shape.Contains(TEXT("boulder")) || Shape.Contains(TEXT("cliff")) || Shape.Contains(TEXT("rock")) ||
            Shape.Contains(TEXT("culvert")) || Shape.Contains(TEXT("bridge")))
        {
            Material = Mesh->GetFName();
            return ESurface::Rock;
        }
    }
    if (Mesh && Mesh->GetName().StartsWith(TEXT("CN_Ground_")) && Name.StartsWith(TEXT("MI_Layer")))
    {
        // The 2017 color/detail tiles distinguish fine beach gravel (00) and sand (13) from
        // the cliff (01), coarse beach rock (04), hard scrapyard (06–09) and exposed riverbed (11).
        // The remaining dry grass, cracked earth and soil retain the shipped dirt contact.
        const FString Number = Name.Mid(8);
        if (Number.IsNumeric())
        {
            const int32 Layer = FCString::Atoi(*Number);
            if (Layer == 0 || Layer == 13) return ESurface::Sand;
            if (Layer == 1 || Layer == 4 || Layer == 11 || (Layer >= 6 && Layer <= 9)) return ESurface::Rock;
            return ESurface::Dirt;
        }
    }
    if (Name.Contains(TEXT("Sand"))) return ESurface::Sand;
    if (Name.Contains(TEXT("Cliff")) || Name.Contains(TEXT("Stone")) || Name.Contains(TEXT("Rock")) ||
        Name.Contains(TEXT("Alloy")) || (Hit.GetActor() && Hit.GetActor()->ActorHasTag(TEXT("CanyonScenery"))))
        return ESurface::Rock;
    return ESurface::Dirt;
}
