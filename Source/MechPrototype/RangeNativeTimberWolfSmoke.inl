// -RangeSmoke -RangeNativeTimberWolf -SkipHangar -RangeShots=<directory>
// Exercise the installed original body, fitted weapons, movement, cockpit and live MechLab.
void FRangeControlSmoke::ScriptNativeTimberWolf()
{
    Wait(12.f); // Allow the first import's material and texture builds to finish before captures.
    const auto Native = [](const UTimberWolfMeshComponent* Mesh)
    {
        return Mesh && Mesh->GetSkinnedAsset() && Mesh->GetSkinnedAsset()->GetOutermost()->GetName() == DragonSlayer::NativeTimberSkin() &&
            Mesh->HasChassisBones();
    };
    Expect(TEXT("pilot and target load the original Timber Wolf body"), [this, Native]
    {
        return Native(Pilot.GetChassisMesh()) && Native(Target.GetChassisMesh());
    });
    Expect(TEXT("the stock fit seats nine original weapon housings with firing sockets"), [this]
    {
        int32 Count = 0;
        for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            if (!Arms().MountedWeapon(Mount)) continue;
            const auto* Model = Pilot.GetFittedModel(Mount);
            if (!Model || !Model->GetStaticMesh() || !Model->GetStaticMesh()->GetPathName().StartsWith(FString(DragonSlayer::NativeTimberFolder()) + TEXT("/")) ||
                !Model->DoesSocketExist(RangeWeaponArt::Exit)) return false;
            ++Count;
        }
        return Count == 9;
    });
    Expect(TEXT("original cockpit remains installed and visible"), [this] { return MatchesInstalledCockpit(Pilot) && Pilot.IsNativeCockpitVisible(); });
    Capture(TEXT("Native-Cockpit.png"));
    Tap(EKeys::One);
    Wait(.2f);
    Expect(TEXT("fitted lasers fire through the normal weapon controls"), [this] { return AnyStarted(); });
    Capture(TEXT("Native-Firing.png"));
    CaptureMountFit(TEXT("Native-Front.png"), true);

    Do([this]
    {
        MountPhoto = Range.GetWorld()->SpawnActor<ACameraActor>();
        Controller.SetViewTarget(MountPhoto.Get());
        if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = false;
    });
    const auto View = [this](FVector LocalEye)
    {
        const auto Frame = Pilot.GetChassisMesh()->GetComponentTransform();
        const FVector Eye = Frame.TransformPosition(LocalEye);
        const FVector Focus = Frame.TransformPosition(FVector(0, 0, 790));
        MountPhoto->SetActorLocationAndRotation(Eye, (Focus-Eye).Rotation());
        MountPhoto->GetCameraComponent()->SetFieldOfView(43.f);
        MountPhoto->GetCameraComponent()->SetConstraintAspectRatio(false);
    };
    Do([View] { View(FVector(-3400, -1400, 1400)); });
    Wait(.2f);
    Capture(TEXT("Native-Rear.png"));
    Tap(EKeys::NumPadFive);
    Wait(3.f);
    ExpectMotion(TEXT("the imported rig walks under normal throttle input"), [this] { return Pilot.GetSpeed() > 500.f; }, 4.f);
    for (int32 Frame = 0; Frame < 8; ++Frame)
    {
        Do([View] { View(FVector(1300, -3800, 1300)); });
        Wait(.05f);
        // Capture() includes a 0.3-second interval: samples more than one full stride.
        const FString Filename = FString::Printf(TEXT("Native-Walk-%02d.png"), Frame);
        Do([Filename]
        {
            FString Directory;
            if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
                FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, Filename), false, false);
        });
        Wait(.3f);
    }
    Tap(EKeys::X);
    Wait(2.f);
    Do([this]
    {
        Controller.SetViewTarget(&Pilot);
        MountPhoto->Destroy();
        MountPhoto.Reset();
        if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = true;
    });
    Tap(EKeys::L);
    Wait(2.f);
    Expect(TEXT("the live MechLab displays the original Timber Wolf"), [this, Native]
    {
        const auto View = LiveHangarView(Pilot);
        return Pilot.GetMechLab() && View && Native(View->GetChassis());
    });
    Do([]
    {
        FString Directory;
        if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
            FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, TEXT("Native-MechLab.png")), true, false);
    });
    Wait(.5f);
}

// Exercise each selectable OmniPod through the same draft/apply path used by the UI.
// A separate disposable profile prevents these fittings from changing the pilot's save.
void FRangeControlSmoke::ScriptNativeTimberWolfPods()
{
    Wait(12.f);
    const auto CheckModels = [](const Armory::FLoadout& Fit, const UTimberWolfMeshComponent* Skin,
        TFunctionRef<UStaticMeshComponent*(int32)> ModelAt)
    {
        if (!Skin || !Skin->GetSkinnedAsset() || Skin->GetSkinnedAsset()->GetOutermost()->GetName() != DragonSlayer::NativeTimberSkin()) { UE_LOG(LogTemp, Warning, TEXT("Native pod: unexpected chassis %s"), Skin && Skin->GetSkinnedAsset() ? *Skin->GetSkinnedAsset()->GetPathName() : TEXT("none")); return false; }
        for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto* Model = ModelAt(Mount);
            if (!Fit.ItemIdAt(Mount)[0])
            {
                if (Model && Model->IsVisible() && Model->GetStaticMesh()) return false;
                continue;
            }
            if (!Model || !Model->IsVisible() || !Model->GetStaticMesh() ||
                !Model->GetStaticMesh()->GetPathName().StartsWith(FString(DragonSlayer::NativeTimberFolder()) + TEXT("/")) ||
                !Model->DoesSocketExist(RangeWeaponArt::Exit)) { UE_LOG(LogTemp, Warning, TEXT("Native pod: mount %d item %s mesh %s visible %d"), Mount, UTF8_TO_TCHAR(Fit.ItemIdAt(Mount)), Model && Model->GetStaticMesh() ? *Model->GetStaticMesh()->GetPathName() : TEXT("none"), Model && Model->IsVisible()); return false; }
            if (Fit.MountKind(Mount) == Armory::ESocketKind::Missile)
                for (int32 Tube = 0; Tube < TimberWolf::TubeCount(TimberWolf::PortForMount(Fit, Mount)); ++Tube)
                    if (!Model->DoesSocketExist(RangeWeaponArt::Tube(Tube))) return false;
        }
        return true;
    };
    const auto EmptyDraft = [this]
    {
        if (auto Lab = Pilot.GetMechLab())
        {
            Lab->RestoreStarterFit();
            for (const auto Section : Armory::FittingSections)
                for (int32 Local = 0; Local < Armory::MountCount(Section); ++Local)
                    Lab->SetSocketWeapon(Section, Local, nullptr);
        }
    };
    for (const auto Pod : Armory::PodLayouts)
    {
        Tap(EKeys::L);
        Do(EmptyDraft);
        Do([this, Pod]
        {
            if (auto Lab = Pilot.GetMechLab())
            {
                Lab->SetSectionVersion(Pod.Section, Armory::PresetId(Pod.Preset));
                Lab->SelectSection(Pod.Section);
                for (int32 Local = 0; Local < Armory::MountCount(Pod.Section); ++Local)
                {
                    const auto Kind = Lab->GetDraft().MountKind(Armory::MountIndex(Pod.Section, Local));
                    const char* Id = Kind == Armory::ESocketKind::Energy ? Armory::ERMediumLaser.Id :
                        Kind == Armory::ESocketKind::Ballistic ? Armory::MachineGun.Id :
                        Kind == Armory::ESocketKind::Missile ? Armory::LRM20.Id :
                        Kind == Armory::ESocketKind::AMS ? "AMS" : nullptr;
                    Lab->SetSocketWeapon(Pod.Section, Local, Id);
                }
                BudgetRackFit(*Lab);
            }
        });
        Expect(*FString::Printf(TEXT("native pod %d/%s updates the live preview"), static_cast<int32>(Pod.Section), UTF8_TO_TCHAR(Armory::PresetId(Pod.Preset))), [this, Pod, CheckModels]
        {
            const auto Lab = Pilot.GetMechLab();
            const auto View = LiveHangarView(Pilot);
            if (!Lab || !View || Lab->GetDraft().GetPreset(Pod.Section) != Pod.Preset) return false;
            for (int32 Local = 0; Local < Armory::MountCount(Pod.Section); ++Local)
            {
                const int32 Mount = Armory::MountIndex(Pod.Section, Local);
                if (Lab->GetDraft().IsActive(Mount) && !Lab->GetDraft().ItemIdAt(Mount)[0]) return false;
            }
            return CheckModels(Lab->GetDraft(), View->GetChassis(), [&View](int32 I) { return View->GetFittedModel(I); });
        });
        if (Pod.Preset == Armory::EPreset::EEE || Pod.Preset == Armory::EPreset::EBMMM || Pod.Preset == Armory::EPreset::B)
        {
            Wait(.5f);
            Do([Pod]
            {
                FString Directory;
                if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
                    FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, FString::Printf(TEXT("Pod-%d-%s.png"),
                        static_cast<int32>(Pod.Section), UTF8_TO_TCHAR(Armory::PresetId(Pod.Preset)))), true, false);
            });
            Wait(.3f);
        }
        // All three original LRM20 housings can be previewed together. With the other
        // weapons and feed installed only two fit, so deploy two overlapping pairs.
        TArray<int32, TInlineAllocator<2>> Omitted;
        if (Pod.Preset == Armory::EPreset::BMMM || Pod.Preset == Armory::EPreset::EBMMM)
        {
            for (int32 Local = 0; Local < Armory::MountCount(Pod.Section) && Omitted.Num() < 2; ++Local)
                if (Pod.Kind(Local) == Armory::ESocketKind::Missile) Omitted.Add(Local);
        }
        else Omitted.Add(INDEX_NONE);
        for (int32 Pass = 0; Pass < Omitted.Num(); ++Pass)
        {
            const int32 LeaveEmpty = Omitted[Pass];
            const int32 Restore = Pass ? Omitted[Pass-1] : INDEX_NONE;
            if (Pass) Tap(EKeys::L);
            Do([this, Pod, Restore, LeaveEmpty]
            {
                if (auto Lab = Pilot.GetMechLab())
                {
                    if (LeaveEmpty != INDEX_NONE) Lab->SetSocketWeapon(Pod.Section, LeaveEmpty, nullptr);
                    if (Restore != INDEX_NONE) Lab->SetSocketWeapon(Pod.Section, Restore, Armory::LRM20.Id);
                    Lab->ApplyDraft();
                }
            });
            Expect(*FString::Printf(TEXT("native pod %d/%s fit %d deploys and saves"), static_cast<int32>(Pod.Section),
                UTF8_TO_TCHAR(Armory::PresetId(Pod.Preset)), Pass + 1), [this, Pod, LeaveEmpty, CheckModels]
            {
                const auto& Fit = Arms().GetLoadout();
                const auto Saved = RangeMechInventory::Load().Active().Fit;
                if (Pilot.GetMechLab() || Fit.GetPreset(Pod.Section) != Pod.Preset || Saved.GetPreset(Pod.Section) != Pod.Preset) return false;
                for (int32 Local = 0; Local < Armory::MountCount(Pod.Section); ++Local)
                {
                    const int32 Mount = Fit.MountIndex(Pod.Section, Local);
                    const bool Occupied = Fit.IsActive(Mount) && Local != LeaveEmpty;
                    if (Occupied != (Fit.ItemIdAt(Mount)[0] != 0) || !Armory::SameId(Fit.ItemIdAt(Mount), Saved.ItemIdAt(Mount))) return false;
                }
                return CheckModels(Fit, Pilot.GetChassisMesh(), [this](int32 I) { return Pilot.GetFittedModel(I); });
            });
        }
    }
    // The N donor's second ballistic station uses a different original housing.
    for (const auto Side : {ERegion::LeftTorso, ERegion::RightTorso})
    {
        Tap(EKeys::L);
        Do(EmptyDraft);
        Do([this, Side]
        {
            if (auto Lab = Pilot.GetMechLab())
            {
                Lab->SetSectionVersion(Side, "EBBM");
                for (int32 Local = 0; Local < Armory::MountCount(Side); ++Local)
                    if (Lab->GetDraft().MountKind(Armory::MountIndex(Side, Local)) == Armory::ESocketKind::Ballistic)
                        Lab->SetSocketWeapon(Side, Local, Armory::GaussRifle.Id);
                BudgetRackFit(*Lab);
            }
        });
        if (Side == ERegion::RightTorso)
        {
            // The two rifles fill the right torso. Move the stock feed to the leg before deployment.
            Do([this] { UseLabPointer(Pilot.GetMechLab(), TEXT("Lab.Bin.RightTorso.Clan Gauss"), TEXT("Lab.Region.LeftLeg")); });
            Expect(TEXT("stacked right Gauss has ammunition outside its weapon section"), [this]
            {
                const auto Lab = Pilot.GetMechLab();
                return Lab && Lab->GetDraft().AmmoBins(ERegion::RightTorso, Armory::EAmmo::ClanGauss) == 0 &&
                    Lab->GetDraft().AmmoBins(ERegion::LeftLeg, Armory::EAmmo::ClanGauss) > 0;
            });
        }
        Expect(TEXT("stacked Gauss uses both original torso housings"), [this, Side]
        {
            const auto View = LiveHangarView(Pilot);
            if (!View) return false;
            const bool Left = Side == ERegion::LeftTorso;
            const auto* Lower = View->GetFittedModel(Left ? 9 : 6);
            const auto* Upper = View->GetFittedModel(Left ? 10 : 11);
            return Lower && Upper && Lower->GetStaticMesh() && Upper->GetStaticMesh() &&
                Lower->GetStaticMesh()->GetName() == FString::Printf(TEXT("SM_TBR_7_%s_Gauss"), Left ? TEXT("L") : TEXT("R")) &&
                Upper->GetStaticMesh()->GetName() == FString::Printf(TEXT("SM_TBR_8_%s_Gauss"), Left ? TEXT("L") : TEXT("R"));
        });
        Wait(.5f);
        Do([Side]
        {
            FString Directory;
            if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
                FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, FString::Printf(TEXT("Pod-%d-Gauss.png"), static_cast<int32>(Side))), true, false);
        });
        Wait(.3f);
        Do([this] { if (auto Lab = Pilot.GetMechLab()) Lab->ApplyDraft(); });
        Expect(TEXT("stacked Gauss fit deploys with native meshes"), [this, CheckModels]
        {
            return !Pilot.GetMechLab() && CheckModels(Arms().GetLoadout(), Pilot.GetChassisMesh(), [this](int32 I) { return Pilot.GetFittedModel(I); });
        });
    }
}
