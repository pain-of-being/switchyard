// -RangeSmoke -RangeActionAudio [-DragonSlayer] [-AuthoredAudio] [-RangeShots=<capture directory>]
void FRangeSmokeCheck::StartActionAudio()
{
    const auto Device = Range.GetWorld()->GetAudioDevice();
    if (!Device.IsValid())
    {
        UE_LOG(LogTemp, Error, TEXT("Action audio needs the game audio mixer"));
        FPlatformMisc::RequestExitWithStatus(false, 1);
        return;
    }
    bActionAudio = true;
    FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), ShowcaseDir);
    if (auto* KeepMix = IConsoleManager::Get().FindConsoleVariable(TEXT("au.NeverDisableSubmixes")))
        KeepMix->Set(true, ECVF_SetByCode);
    FApp::SetUnfocusedVolumeMultiplier(1.f);
    Device.GetAudioDevice()->StartRecording(nullptr, 35.f);
    LaserPreviewMixerStart = Device.GetAudioDevice()->GetAudioClock();
    After(.75f, &FRangeSmokeCheck::StepActionAudio);
}

void FRangeSmokeCheck::StepActionAudio()
{
    const bool Victor = Pilot.IsDragonSlayer();
    const bool Mixed = !FParse::Param(FCommandLine::Get(), TEXT("AuthoredAudio"));
    const auto& S = Pilot.GetSystems();
    const auto& Arsenal = Pilot.GetArsenal();
    const FString Hull = Victor ? TEXT("Victor") : TEXT("");
    const auto Voice = [this](const TCHAR* Name) { return FindObject<UAudioComponent>(&Pilot, Name); };
    const auto Named = [Mixed](const UAudioComponent* Emitter, const FString& Classic, const TCHAR* Dry)
    {
        const auto* Sound = Emitter ? Cast<USoundWave>(Emitter->Sound) : nullptr;
        if (!Sound || (Mixed && (Sound->NumChannels != 1 || Sound->GetLoadingBehavior() != ESoundWaveLoadingBehavior::ForceInline))) return false;
        return Sound->GetName() == (Mixed ? Classic : FString(Dry)) &&
            Sound->GetPathName().StartsWith(Mixed ? TEXT("/Game/LocalPlaytests/ClassicAudio2017/") : TEXT("/Game/Switchyard/"));
    };
    const auto* Idle = Voice(TEXT("ReactorIdleLoop"));
    const auto* Load = Voice(TEXT("DrivetrainLoop"));
    const auto* Burn = Voice(TEXT("JetThrustLoop"));
    const auto* Valve = Voice(TEXT("JetValve"));
    auto Gun = [this](int32 Mount) {
        return FindObject<UAudioComponent>(&Pilot, *(FString(TEXT("Fire_")) + UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket)));
    };
    const auto Device = Range.GetWorld()->GetAudioDevice();
    UE_LOG(LogTemp, Display, TEXT("Action audio step %d | %s | mixer %.3f s"), PreviewStep, Pilot.GetChassisLabel(),
        Device.GetAudioDevice()->GetAudioClock() - LaserPreviewMixerStart);
    float Wait = .35f;
    switch (PreviewStep++)
    {
        case 0:
            Check(Victor == FParse::Param(FCommandLine::Get(), TEXT("DragonSlayer")), TEXT("the selected stock chassis is in the cockpit"));
            Check(Named(Idle, Hull + TEXT("ReactorIdle"), TEXT("ReactorIdle")) && Idle->IsPlaying() &&
                  Named(Load, Hull + TEXT("DriveLoad"), TEXT("DriveLoad")), TEXT("reactor and drivetrain belong to the selected chassis"));
            if (Victor)
                Check(Named(Gun(0), TEXT("ISPPCFire"), TEXT("PPCFire")) && Named(Gun(1), TEXT("ISGaussFire"), TEXT("GaussFire")) &&
                      Named(Gun(4), TEXT("ISSRMLaunch"), TEXT("RackLaunch")) && Named(Gun(6), TEXT("ISMediumPulseFire"), TEXT("ISPulseFire")) &&
                      Named(Gun(8), TEXT("ISMediumPulseFire"), TEXT("ISPulseFire")), TEXT("all five Victor muzzles resolve the right weapon and faction"));
            else
                for (int32 Mount = 0; Mount < static_cast<int32>(TimberWolf::Hardpoints.size()); ++Mount)
                {
                    const auto Weapon = Arsenal.MountedWeapon(Mount);
                    if (Weapon == TimberWolf::EWeapon::MachineGun) Check(Named(Gun(Mount), TEXT("ClanMGFire"), TEXT("MGTick")), TEXT("Clan machine gun round"));
                    if (Weapon == TimberWolf::EWeapon::LRM20) Check(Named(Gun(Mount), TEXT("ClanLRMLaunch"), TEXT("RackLaunch")), TEXT("Clan LRM individual launch"));
                }
            if (!Victor) Tap(EKeys::F3);
            Tap(EKeys::NumPadZero);
            Wait = 2.4f;
            break;
        case 1:
            Check(Load && Load->IsPlaying() && Pilot.GetChassisMesh()->GetFootfallSoundCount() > 0, TEXT("accelerating produces loaded drive and foot contacts"));
            Tap(EKeys::X);
            if (!Victor) Tap(EKeys::F3);
            Wait = 1.6f;
            break;
        case 2:
            Input(EKeys::SpaceBar, IE_Pressed, 1.f);
            Wait = .22f;
            break;
        case 3:
            Check(S.bJets && Named(Burn, TEXT("JetBurn"), TEXT("JetThrust")) && Burn->IsPlaying() && Burn->Sound->IsLooping() &&
                  Burn->bOverrideAttenuation && Valve && Valve->IsPlaying() == Mixed &&
                  (!Mixed || Named(Valve, TEXT("JetIgnition"), TEXT(""))), TEXT("jet ignition plays once with a spatial sustained plume"));
            Wait = 1.23f;
            break;
        case 4:
            Check(S.bJets && Burn && Burn->IsPlaying() && Valve && !Valve->IsPlaying(), TEXT("the burn sustains after the ignition transient ends"));
            Input(EKeys::SpaceBar, IE_Released, 0.f);
            Wait = .24f;
            break;
        case 5:
            Check(!S.bJets && Burn && !Burn->IsPlaying() && Valve && Valve->IsPlaying() == Mixed &&
                  (!Mixed || Named(Valve, TEXT("JetCutoff"), TEXT(""))), TEXT("releasing the jets cuts thrust and plays one shutdown transient"));
            Wait = 2.4f;
            break;
        case 6:
        {
            const FVector Goal = Pilot.GetSightOrigin() + Pilot.GetSightDirection() * 12000.;
            Target.AddActorWorldOffset(Goal - Target.GetRegionCenter(ERegion::Hull));
            if (Victor) Tap(EKeys::One);
            else Input(EKeys::Four, IE_Pressed, 1.f);
            Wait = .78f;
            break;
        }
        case 7:
            if (Victor)
            {
                Check(Pilot.GetLastShot().Hardpoint == 0 && Pilot.GetLastShot().bHitChassis, TEXT("PPC generated a real armor contact"));
                Input(EKeys::Two, IE_Pressed, 1.f);
            }
            else
            {
                Input(EKeys::Four, IE_Released, 0.f);
                Check(Arsenal.Ammo(TimberWolf::EWeapon::MachineGun) < TimberWolf::StockMGAmmo, TEXT("machine gun consumed rounds during the burst"));
                const FVector BeyondMinimum = Pilot.GetSightOrigin() + Pilot.GetSightDirection() * 21500.;
                Target.AddActorWorldOffset(BeyondMinimum - Target.GetRegionCenter(ERegion::Hull));
                Tap(EKeys::Five);
            }
            Wait = .24f;
            break;
        case 8:
            if (Victor) Check(Named(Gun(1), TEXT("ISGaussCharge"), TEXT("GaussCharge")), TEXT("the live rifle starts charging at the right arm"));
            Wait = .92f;
            break;
        case 9:
            if (Victor)
            {
                Check(Arsenal.Cycles[1].bAtFullCharge && Named(Gun(1), TEXT("ISGaussHold"), TEXT("GaussHold")) &&
                    Gun(1)->IsPlaying() && Gun(1)->Sound->IsLooping(), TEXT("Gauss holds at full charge on its loop"));
                Input(EKeys::Two, IE_Released, 0.f);
            }
            else Check(Arsenal.Ammo(TimberWolf::EWeapon::LRM20) < TimberWolf::StockLRMAmmo, TEXT("the Clan rack fired its missiles"));
            Wait = .65f;
            break;
        case 10:
            if (Victor)
            {
                Check(Arsenal.Ammo(TimberWolf::EWeapon::ISGauss) == 23 && Named(Gun(1), TEXT("ISGaussFire"), TEXT("GaussFire")),
                      TEXT("discharge replaces the hold and costs one round"));
                Tap(EKeys::Three);
            }
            else Tap(EKeys::One);
            Wait = 1.f;
            break;
        case 11:
            if (Victor)
            {
                Check(Arsenal.Ammo(TimberWolf::EWeapon::SRM6) == 294, TEXT("the Victor rack launched six individual missiles"));
                Tap(EKeys::Four);
            }
            Wait = 1.4f;
            break;
        case 12:
            Tap(EKeys::F10);
            if (!Victor) Tap(EKeys::F3);
            Wait = .2f;
            break;
        case 13:
            Tap(EKeys::Insert);
            Wait = 1.3f;
            break;
        case 14:
            Check(S.CoolLeft > 0.f && S.Charges[0] == 0, TEXT("cool shot is heard from the current camera on a successful injection"));
            Tap(EKeys::Home);
            Wait = 1.6f;
            break;
        case 15:
            Check(S.UavLeft > 0.f && S.Charges[1] == 0, TEXT("the UAV was deployed at its release point"));
            if (!Victor) Tap(EKeys::F3);
            Tap(EKeys::P);
            Wait = .35f;
            break;
        case 16:
            if (Mixed) Check(Named(Voice(TEXT("ReactorIgnition")), Hull + TEXT("PowerDown"), TEXT("")), TEXT("shutdown motor belongs to this chassis"));
            Wait = FRangePilotSystems::PowerTransitionSeconds + .8f;
            break;
        case 17:
            Check(S.Power == ERangePower::Offline && Idle && !Idle->IsPlaying(), TEXT("the parked reactor stopped at power-down"));
            Tap(EKeys::P);
            Wait = .4f;
            break;
        case 18:
            if (Mixed) Check(Named(Voice(TEXT("ReactorIgnition")), Hull + TEXT("PowerUp"), TEXT("")), TEXT("startup motor belongs to this chassis"));
            Wait = FRangePilotSystems::PowerTransitionSeconds + .8f;
            break;
        case 19:
            Check(S.Power == ERangePower::Online && Idle && Idle->IsPlaying(), TEXT("the chassis reactor is back online"));
            if (Victor)
            {
                ActionGaussAmmo = Arsenal.Ammo(TimberWolf::EWeapon::ISGauss);
                Input(EKeys::Two, IE_Pressed, 1.f);
                Wait = .24f;
            }
            else
            {
                Input(EKeys::SpaceBar, IE_Pressed, 1.f);
                Wait = 3.17f;
            }
            break;
        case 20:
            if (Victor) Input(EKeys::Two, IE_Released, 0.f);
            else Check(S.Fuel < .01f && !S.bJets && Burn && !Burn->IsPlaying() &&
                       Valve && Valve->IsPlaying() == Mixed && (!Mixed || Named(Valve, TEXT("JetCutoff"), TEXT(""))),
                       TEXT("empty fuel stops the loop and plays the cutoff with Space still down"));
            Wait = .24f;
            break;
        case 21:
            if (Victor)
                Check(Arsenal.Ammo(TimberWolf::EWeapon::ISGauss) == ActionGaussAmmo &&
                      Named(Gun(1), TEXT("ISGaussFizzle"), TEXT("GaussFizzle")), TEXT("releasing an early charge fizzles without spending a slug"));
            else Input(EKeys::SpaceBar, IE_Released, 0.f);
            Wait = 1.1f;
            break;
        default:
            SaveAudioPreview();
            return;
    }
    After(Wait, &FRangeSmokeCheck::StepActionAudio);
}
