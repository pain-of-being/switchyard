// A repeatable take from the packaged range. The camera cuts are editorial; the trigger,
// Mech Lab, muzzle traces, projectile sweeps, surface effects and master mix are live.
void FRangeSmokeCheck::StartWeaponShowcase()
{
    bWeaponShowcase = true;
    FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), ShowcaseDir);
    bFilmFrames = FParse::Param(FCommandLine::Get(), TEXT("RangeWeaponFrames"));
    const auto Device = Range.GetWorld()->GetAudioDevice();
    if (!Device.IsValid())
    {
        UE_LOG(LogTemp, Error, TEXT("Weapon showcase requires the game's audio mixer"));
        FPlatformMisc::RequestExitWithStatus(false, 1);
        return;
    }
    if (auto* KeepMix = IConsoleManager::Get().FindConsoleVariable(TEXT("au.NeverDisableSubmixes")))
        KeepMix->Set(true, ECVF_SetByCode);
    FApp::SetUnfocusedVolumeMultiplier(1.f);
    NearTarget = Target.GetActorTransform();
    DemoCamera = Range.GetWorld()->SpawnActor<ACameraActor>();
    if (!DemoCamera.IsValid()) { FPlatformMisc::RequestExitWithStatus(false, 1); return; }
    DemoCamera->GetCameraComponent()->SetConstraintAspectRatio(false);
    // Keep the stereo perspective in the pilot seat during exterior detail shots.
    Controller.SetAudioListenerOverride(Pilot.FindComponentByClass<UCameraComponent>(), FVector::ZeroVector, FRotator::ZeroRotator);
    PrepareWallSweep();
    if (bFilmFrames && !ShowcaseDir.IsEmpty())
    {
        IFileManager::Get().MakeDirectory(*ShowcaseDir, true);
        auto& Queue = FModuleManager::LoadModuleChecked<IImageWriteQueueModule>(TEXT("ImageWriteQueue")).GetWriteQueue();
        OnPicture = UGameViewportClient::OnScreenshotCaptured().AddLambda([this, &Queue](int32 W, int32 H, const TArray<FColor>& Pixels)
        {
            auto Task = MakeUnique<FImageWriteTask>();
            Task->Filename = FScreenshotRequest::GetFilename();
            Task->Format = EImageFormat::PNG;
            Task->CompressionQuality = -1;
            TArray64<FColor> Copy(Pixels.GetData(), Pixels.Num());
            Task->PixelData = MakeUnique<TImagePixelData<FColor>>(FIntPoint(W, H), MoveTemp(Copy));
            PictureWrites.Add(Queue.Enqueue(MoveTemp(Task)));
        });
    }
    RecordingStarted = NextShowcaseFrame = FPlatformTime::Seconds();
    Device.GetAudioDevice()->StartRecording(nullptr, 32.f);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(AsShared(), &FRangeSmokeCheck::FilmWeapons));
}

void FRangeSmokeCheck::PrepareWallSweep()
{
    // Stage the moving 45 m dummy in front of a solid surface. Choose a steep face
    // with room for the target and a clear line from the pilot; the normal rules resolve every shot.
    const FVector Eye = Pilot.GetSightOrigin();
    double Nearest = 85000.;
    for (int32 Yaw = -175; Yaw <= 180; Yaw += 5)
        for (int32 Pitch : {-3, 0, 3, 6})
        {
            FHitResult Hit;
            const FVector End = Eye + FRotator(Pitch, Yaw, 0.).Vector() * Nearest;
            if (!Range.GetWorld()->LineTraceSingleByChannel(Hit, Eye, End, ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(ShowcaseCliff), true, &Pilot))) continue;
            const double Dist = FVector::Distance(Eye, Hit.ImpactPoint);
            const AActor* Surface = Hit.GetActor();
            const bool bScenery = Surface && (Surface == Range.GetArena() || Surface->ActorHasTag(TEXT("CanyonGround")) ||
                Surface->ActorHasTag(TEXT("CanyonScenery")));
            if (!bScenery || Dist < 5600. || FMath::Abs(Hit.ImpactNormal.Z) > .58) continue;
            Nearest = Dist;
            WallPoint = Hit.ImpactPoint;
            WallSurface = Hit.GetComponent();
        }
    Check(WallSurface.IsValid(), TEXT("a visible canyon wall backs the moving-target sweep"));
    if (!WallSurface.IsValid()) return;
    const FVector Forward = (WallPoint - Eye).GetSafeNormal2D();
    StageRight = FVector::CrossProduct(FVector::UpVector, Forward);
    FVector Spot = Pilot.GetActorLocation() + Forward * 4500. - StageRight * 430.;
    FHitResult Floor;
    if (Range.GetWorld()->LineTraceSingleByObjectType(Floor, Spot + FVector(0,0,2000), Spot - FVector(0,0,4000),
        FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(ShowcaseFloor), true)))
        Spot.Z = Floor.ImpactPoint.Z + ARangeWalker::StandingHalfHeight() + 1.;
    Pilot.SetActorRotation(Forward.Rotation());
    Target.SetActorLocationAndRotation(Spot, (-Forward).Rotation());
    SweepTarget = Target.GetActorTransform();
    UE_LOG(LogTemp, Display, TEXT("Weapon showcase | wall %s at %s | distance %.1f m"),
        *WallSurface->GetName(), *WallPoint.ToCompactString(), Nearest * .01);
}

void FRangeSmokeCheck::AimCamera(const FVector& Position, const FVector& Focus, float Fov)
{
    DemoCamera->SetActorLocationAndRotation(Position, (Focus - Position).Rotation());
    DemoCamera->GetCameraComponent()->SetFieldOfView(Fov);
    Controller.SetViewTarget(DemoCamera.Get());
    if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = false;
}

void FRangeSmokeCheck::AimPilot(const FVector& Point)
{
    const auto Error = ((Point - Pilot.GetSightOrigin()).Rotation() - Pilot.GetSightDirection().Rotation()).GetNormalized();
    Input(EKeys::MouseX, IE_Axis, FMath::Clamp(Error.Yaw * 9., -180., 180.));
    Input(EKeys::MouseY, IE_Axis, FMath::Clamp(Error.Pitch * 9., -180., 180.));
}

void FRangeSmokeCheck::FitShowcase(int32 Take)
{
    auto Lab = Pilot.GetMechLab();
    Check(Lab.IsValid(), TEXT("L opened the Mech Lab"));
    if (!Lab) return;
    Lab->RestoreStarterFit();
    bool Ok = true;
    if (Take == 0 || Take == 1)
    {
        Ok &= Lab->SetSocketWeapon(ERegion::RightArm, 0, nullptr);
        Ok &= Lab->SetSocketWeapon(ERegion::LeftArm, 0, Take == 0 ? Armory::ERLargeLaser.Id : nullptr);
        if (Take == 1)
        {
            Ok &= Lab->SetSectionVersion(ERegion::RightTorso, "EEE");
            Ok &= Lab->SetSocketWeapon(ERegion::RightTorso, 2, Armory::ERLargeLaser.Id);
        }
    }
    if (Take == 3)
    {
        Ok &= Lab->SetSectionVersion(ERegion::RightArm, "B");
        Ok &= Lab->SetSocketWeapon(ERegion::RightArm, 0, nullptr);
    }
    Check(Ok && Lab->ApplyDraft(), TEXT("the Mech Lab applied the requested compatible fit"));
}

void FRangeSmokeCheck::CheckShowcaseBeam(int32 Mount)
{
    FVector A, B;
    if (!Pilot.GetActiveBeamSegment(Mount, A, B)) return;
    const auto* Model = Pilot.GetFittedModel(Mount);
    const auto* Voice = FindObject<UAudioComponent>(&Pilot, *(TEXT("Fire_") + FString(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket))));
    const auto& Shot = Pilot.GetLastShot();
    // The display follows aim on subframes between fixed damage steps. Compare damage only
    // on a frame that issued a receipt, and the two physical origins on every visible frame.
    const bool bDamageFrame = Shot.Time == Range.GetWorld()->GetTimeSeconds() && Shot.Hardpoint == Mount;
    const int32 Take = Mount == 0 ? 0 : 1;
    if (bDamageFrame)
    {
        ++(Take == 0 ? ArmDamageSamples : PodDamageSamples);
        if (FirstReceipt[Take] < 0.) FirstReceipt[Take] = Shot.Time;
        LastReceipt[Take] = Shot.Time;
    }
    const bool Aligned = Model && Model->GetStaticMesh() && Model->DoesSocketExist(RangeWeaponArt::Exit) && Voice &&
        Voice->bOverrideAttenuation && Voice->AttenuationOverrides.bSpatialize &&
        A.Equals(Model->GetSocketLocation(RangeWeaponArt::Exit), .15) && A.Equals(Voice->GetComponentLocation(), .15) &&
        (!bDamageFrame || B.Equals(Shot.Impact, 1.));
    if (!Aligned && !bReportedBeamError[Take])
    {
        bReportedBeamError[Take] = true;
        UE_LOG(LogTemp, Error, TEXT("Weapon showcase | mount %d | lip delta %.2f | voice delta %.2f | hit delta %.2f | receipt %d"),
            Mount, Model ? FVector::Dist(A, Model->GetSocketLocation(RangeWeaponArt::Exit)) : -1.,
            Voice ? FVector::Dist(A, Voice->GetComponentLocation()) : -1., FVector::Dist(B, Shot.Impact), bDamageFrame);
        Check(false, TEXT("model lip, spatial voice, beam and damage endpoint agree"));
    }
    if (Mount == 0)
    {
        ++ArmSamples;
        bSawMovingArmor |= Shot.Victim.Get() == &Target && Target.GetImpactEffects()->GetActiveScorchCount() > 0;
        bSawWall |= Shot.bHitWorld && Pilot.GetImpactEffects()->GetActiveScorchCount() > 0 &&
            FVector::Distance(Shot.Impact, WallPoint) < 550. && FMath::Abs(Shot.Normal.Z) < .67;
    }
    else ++PodSamples;
}

bool FRangeSmokeCheck::FilmWeapons(float DeltaTime)
{
    const double Now = FPlatformTime::Seconds();
    if (Now < NextShowcaseFrame) return true;
    NextShowcaseFrame = FMath::Max(Now, NextShowcaseFrame + 1. / 30.);
    const int32 N = ShowcaseFrame++;
    const auto Cockpit = [&] {
        Controller.SetViewTarget(&Pilot);
        if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = true;
    };
    if (N == 0 || N == 86 || N == 155 || N == 404) Tap(EKeys::L);
    if (N == 2) FitShowcase(0);
    if (N == 88) FitShowcase(1);
    if (N == 157) FitShowcase(2);
    if (N == 406) FitShowcase(3);

    if (N >= 3 && N < 151 && WallSurface.IsValid())
    {
        Target.SetActorLocation(SweepTarget.GetLocation() + StageRight * (62. * FMath::Sin(N * .025)));
        const FVector Plate = Target.GetRegionCenter(ERegion::Hull) + FVector(0,0,63.);
        if (N < 65)
        {
            const FVector Across = Plate + StageRight * FMath::Clamp((N - 24.) * 2.5, -30., 75.);
            const float Sweep = FMath::SmoothStep(32.f, 47.f, float(N));
            const FVector OnWallRay = Pilot.GetSightOrigin() + (WallPoint - Pilot.GetSightOrigin()).GetSafeNormal() *
                FVector::Distance(Plate, Pilot.GetSightOrigin());
            AimPilot(FMath::Lerp(Across, OnWallRay, Sweep));
        }
        else AimPilot(Plate);
        if (N >= 4 && N < 18)
        {
            const auto* Model = Pilot.GetFittedModel(0);
            const FTransform F = Model->GetComponentTransform();
            const FVector Lip = Model->GetSocketLocation(RangeWeaponArt::Exit);
            AimCamera(Lip + F.TransformVectorNoScale(FVector(325., -537.5, 155.)),
                Lip - F.GetUnitAxis(EAxis::X) * 30., 41.f);
        }
        if (N == 18) Cockpit();
        if (N == 24) Tap(EKeys::One);
        if (N >= 25 && N < 63) CheckShowcaseBeam(0);
        if (N == 65)
        {
            const FVector Inward = (WallPoint - Pilot.GetSightOrigin()).GetSafeNormal();
            AimCamera(WallPoint - Inward * 780. + StageRight * 180., WallPoint, 48.f);
        }
        if (N == 82) Cockpit();
        if (N >= 92 && N < 149)
        {
            auto* Model = Pilot.GetFittedModel(11);
            const FVector Exit = Model->GetSocketLocation(RangeWeaponArt::Exit);
            const auto& F = Model->GetComponentTransform();
            AimCamera(Exit + F.TransformVectorNoScale(FVector(575, 825, 200)), Exit - F.GetUnitAxis(EAxis::X)*28., 48.f);
            if (N == 106) Tap(EKeys::One);
            if (N > 106 && N < 146) CheckShowcaseBeam(11);
        }
    }
    if (N == 151)
    {
        Target.SetActorTransform(NearTarget);
        Pilot.SetActorRotation(FRotator::ZeroRotator);
        Cockpit();
        Tap(EKeys::C);
    }
    // A concentrated alpha can strip the small cockpit before the missiles arrive.
    // Hold the near leg under the crosshair so the live target survives to guide the salvo.
    if (N >= 158 && N < 400)
        AimPilot(Target.GetRegionCenter(N < 304 ? ERegion::Hull : ERegion::LeftLeg));
    if (N == 162) Tap(EKeys::F6);
    if (N == 176) Tap(EKeys::Two);
    if (N == 214) Tap(EKeys::Three);
    if (N == 246) Input(EKeys::Four, IE_Pressed, 1.f);
    if (N == 270) Input(EKeys::Four, IE_Released, 0.f);
    if (N == 275) Tap(EKeys::F2);
    if (N == 283) Tap(EKeys::R);
    if (N == 337)
    {
        const auto Sight = Pilot.GetAimContact(Range, false);
        UE_LOG(LogTemp, Display, TEXT("Weapon showcase | alpha | lock %.2f | target %s | aim %s | sight %s | hull %s"),
            Pilot.GetMissileLockFraction(), *GetNameSafe(Pilot.GetSelectedContact()), *Pilot.GetSightDirection().ToCompactString(),
            *Sight.Point.ToCompactString(), *Target.GetRegionCenter(ERegion::Hull).ToCompactString());
        Input(EKeys::Backslash, IE_Pressed, 1.f);
    }
    if (N >= 342 && N < 352)
    {
        const auto* Rack = Pilot.GetFittedModel(8);
        const FTransform F = Rack->GetComponentTransform();
        const FVector Lip = Rack->GetSocketLocation(RangeWeaponArt::Exit);
        AimCamera(Lip + F.TransformVectorNoScale(FVector(550., 600., 225.)), Lip, 47.f);
    }
    if (N == 352) Cockpit();
    if (N == 370)
    {
        const FVector Center = Target.GetRegionCenter(ERegion::Hull);
        const FVector Axis = (Center - Pilot.GetSightOrigin()).GetSafeNormal2D();
        const FVector Side = FVector::CrossProduct(FVector::UpVector, Axis);
        AimCamera(Center - Axis * 1600. + Side * 540. + FVector(0, 0, 200), Center, 45.f);
    }
    if (N == 401) { Cockpit(); Tap(EKeys::F6); }
    if (N == 346)
    {
        Input(EKeys::Backslash, IE_Released, 0.f);
        const auto& Arms = Pilot.GetArsenal();
        bSawAlpha = Pilot.GetWeaponGroupStatus(1).bFiring && Pilot.GetWeaponGroupStatus(2).bFiring &&
            Pilot.GetWeaponGroupStatus(3).bFiring && Arms.RemainingAmmo(Armory::EAmmo::MachineGun) < TimberWolf::StockMGAmmo &&
            Arms.Ammo(TimberWolf::EWeapon::LRM20) == TimberWolf::StockLRMAmmo - 40 && Pilot.GetMissilesInFlight() > 0;
    }
    if (N == 376)
        UE_LOG(LogTemp, Display, TEXT("Weapon showcase | salvo %d | in flight %d | target %s | lock %.2f | armor %.2f | contacts %d | terrain %d"),
            N, Pilot.GetMissilesInFlight(), *GetNameSafe(Pilot.GetSelectedContact()), Pilot.GetMissileLockFraction(),
            TargetHealth(), Target.GetImpactEffects()->GetActiveMissileCount(), Pilot.GetImpactEffects()->GetActiveMissileCount());
    if (N == 398)
    {
        UE_LOG(LogTemp, Display, TEXT("Weapon showcase | long lane | armor arrivals %d | terrain arrivals %d | target %.1f m"),
            Target.GetImpactEffects()->GetActiveMissileCount(), Pilot.GetImpactEffects()->GetActiveMissileCount(),
            FVector::Dist2D(Pilot.GetActorLocation(), Target.GetActorLocation()) * .01);
        Check(Target.GetImpactEffects()->GetActiveMissileCount() > 0, TEXT("the long-lane salvo arrives on the target after the alpha strike"));
    }
    if (N == 409)
    {
        Gauss = Range.GetWorld()->SpawnActor<ARangeGaussPreview>();
        Check(Gauss.IsValid() && Gauss->MountAt(Pilot, 1), TEXT("the Gauss preview occupies an empty ballistic arm"));
    }
    if (Gauss.IsValid())
    {
        auto* Model = Gauss->GetRifle();
        const FVector Exit = Model->GetSocketLocation(RangeWeaponArt::Exit);
        const auto F = Model->GetComponentTransform();
        const FVector Aim = Target.GetChassisMesh()->GetComponentTransform().TransformPosition(FVector(100., 0., 1000.));
        if (N < 478 || (N >= 518 && N < 556))
        {
            AimPilot(Aim);
            AimCamera(Exit + F.TransformVectorNoScale(FVector(300., 412.5, 155.)), Exit - F.GetUnitAxis(EAxis::X) * 31., 38.f);
        }
        if (N == 422) Gauss->BeginCharge();
        if (N == 460 || N == 477) Check(Gauss->IsHolding(), TEXT("the Gauss sustains full charge across the PCM loop boundary"));
        if (N == 478)
        {
            Gauss->Release(Aim);
            bFollowingSlug = Gauss->IsFlying();
            if (bFollowingSlug) UGameplayStatics::SetGlobalTimeDilation(&Range, .25f);
        }
        if (bFollowingSlug)
        {
            const FVector Tip = Gauss->GetSlugTip();
            const FVector Axis = (Aim - Exit).GetSafeNormal();
            const FVector Side = FVector::CrossProduct(FVector::UpVector, Axis).GetSafeNormal();
            // Keep the tracking camera inside the canyon. Leave lead room for the next
            // real flight segment between the scene tick and screenshot readback.
            if (Gauss->IsFlying() && FVector::Distance(Tip, Aim) > 5200.)
            {
                const FVector Offset = Side * 2100. - Axis * 1050. + FVector(0, 0, 520.);
                FVector Eye = Tip + Offset;
                FHitResult Rock;
                if (Range.GetWorld()->LineTraceSingleByChannel(Rock, Tip, Eye, ECC_Visibility,
                    FCollisionQueryParams(SCENE_QUERY_STAT(ShowcaseFlightCamera), true, &Pilot)))
                    Eye = Rock.ImpactPoint - Offset.GetSafeNormal() * 55.;
                AimCamera(Eye, Tip + Axis * 480., 65.f);
            }
            else
                AimCamera(Aim - Axis * 820. + Side * 260. + FVector(0, 0, 115.), Aim, 43.f);
            if (!Gauss->IsFlying())
            {
                UGameplayStatics::SetGlobalTimeDilation(&Range, 1.f);
                bFollowingSlug = false;
            }
        }
        if (N == 556) Cockpit();
        if (N == 522) Gauss->BeginCharge();
        if (N == 532) Gauss->Cancel();
        if (N == 565 && WallSurface.IsValid()) Pilot.SetActorRotation(FRotator(0., (WallPoint - Pilot.GetSightOrigin()).Rotation().Yaw, 0.));
        if (N >= 566) AimPilot(WallPoint);
        if (N == 592) Gauss->BeginCharge();
        if (N == 629)
        {
            const FVector Inward = (WallPoint - Exit).GetSafeNormal();
            AimCamera(WallPoint - Inward * 850. + StageRight * 140., WallPoint, 43.f);
            Gauss->Release(WallPoint + Inward * 10.);
        }
    }
    if (bFilmFrames && !ShowcaseDir.IsEmpty())
    {
        FrameTimes.Add(N == 0 ? 0. : FPlatformTime::Seconds() - RecordingStarted);
        if (N < 675) Capture(*FString::Printf(TEXT("Frame-%04d.png"), N));
        else
        {
            FString Timing;
            for (double T : FrameTimes) Timing += FString::Printf(TEXT("%.6f\n"), T);
            Check(FFileHelper::SaveStringToFile(Timing, *(ShowcaseDir / TEXT("FrameTimes.txt"))),
                TEXT("saved the picture timestamps beside the live stereo mix"));
        }
    }
    if (N < 675) return true;
    const double HalfBurn = .5 * Armory::ERLargeLaser.Beam.Burn;
    Check(LastReceipt[0] - FirstReceipt[0] >= HalfBurn && LastReceipt[1] - FirstReceipt[1] >= HalfBurn &&
        bSawMovingArmor && bSawWall,
        TEXT("the same ER large made a moving armor cut, hit canyon rock, and fired from the right torso"));
    Check(bSawAlpha, TEXT("all five playable families fired on the alpha input"));
    Check(Gauss.IsValid() && Gauss->ArmorContacts == 1 && Gauss->TerrainContacts == 1 && Gauss->Cancellations == 1 &&
        Gauss->FlightFrames >= 4, TEXT("the live Gauss preview flew to distinct armor and terrain contacts and cancelled a charge"));
    UE_LOG(LogTemp, Display, TEXT("Weapon showcase | arm frames %d | torso frames %d | damage frames %d/%d | moving armor %d | cliff %d | alpha %d"),
        ArmSamples, PodSamples, ArmDamageSamples, PodDamageSamples, bSawMovingArmor, bSawWall, bSawAlpha);
    SaveAudioPreview();
    return false;
}
