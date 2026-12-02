// Run -RangeSmoke -RangeClanGauss on CanyonNetwork2017 with an isolated profile, then repeat with -RangeClanGaussReload.
void FRangeControlSmoke::ScriptClanGauss()
{
    constexpr auto Rifle = TimberWolf::EWeapon::ClanGauss;
    constexpr auto Bin = Armory::EAmmo::ClanGauss;
    const auto CorrectFit = [this]
    {
        const auto& Fit = Arms().GetLoadout();
        const auto Saved = RangeMechInventory::Load().Active().Fit;
        const auto Mesh = Pilot.GetFittedModel(0);
        for (const auto Region : MechChassis::AllRegions) if (Armory::SectionDiffers(Fit, Saved, Region)) return false;
        return !Pilot.IsDragonSlayer() && Fit.IsDeployable() && Fit.GetPreset(ERegion::LeftArm) == Armory::EPreset::B &&
            Fit.WeaponIndex(0) == 11 && Saved.WeaponIndex(0) == 11 && Saved.IsDeployable() &&
            !Fit.AmmoIsAutomatic(Bin) && Fit.AmmoBins(ERegion::LeftLeg, Bin) == 1 && Fit.AmmoBins(ERegion::RightTorso, Bin) == 1 &&
            Arms().Ammo(Rifle) == 20 && Mesh && Mesh->IsVisible() && Mesh->GetStaticMesh() &&
            Mesh->GetStaticMesh()->GetFName() == TEXT("SM_GaussRifle") && Mesh->DoesSocketExist(RangeWeaponArt::Exit) &&
            FVector::Dist(Mesh->GetSocketLocation(RangeWeaponArt::Exit), Pilot.GetMuzzleLocation(0)) < .05;
    };
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeClanGaussReload")))
    {
        Expect(TEXT("fresh process restores the manually fitted rifle, native tip, two bins and edited firing groups"),
            [this, CorrectFit]{ return CorrectFit() && Arms().Groups.Has(0, 1) && Arms().Groups.Has(0, 4); });
        return;
    }
    Expect(TEXT("all seven physical Clan ballistic stations seat the rifle at their archival helpers"), [this]
    {
        auto* Skin = Pilot.GetChassisMesh();
        const auto Base = Arms().GetLoadout();
        TSet<int> Seen;
        double Worst = 0.;
        bool Valid = true;
        for (const auto& Pod : Armory::PodLayouts)
        {
            auto Trial = Base;
            if (!Trial.SetPreset(Pod.Section, Pod.Preset)) continue;
            for (int Local = 0; Local < Armory::MountCount(Pod.Section); ++Local)
            {
                const int Mount = Armory::MountIndex(Pod.Section, Local);
                if (!Trial.SetWeapon(Mount, Armory::GaussRifle.Id)) continue;
                const bool Left = Pod.Section == ERegion::LeftArm || Pod.Section == ERegion::LeftTorso;
                const auto Port = TimberWolf::PortForMount(Trial, Mount);
                const int Key = static_cast<int>(Port) * 2 + Left;
                if (Seen.Contains(Key)) continue;
                Skin->SetMountLayout(Trial);
                const auto Fitted = RangeWeaponArt::ResolveFittedModel(*Skin, Trial, Mount);
                const auto* Exit = Fitted.Mesh ? Fitted.Mesh->FindSocket(RangeWeaponArt::Exit) : nullptr;
                const auto Extra = TimberWolf::WeaponTipOffset(Port, Left, Armory::GaussRifle.Id);
                if (!Exit || !Extra || Fitted.Mesh->GetFName() != TEXT("SM_GaussRifle")) { Valid = false; continue; }
                const FName Socket(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket));
                const auto Point = TimberWolf::PortExit(Port, Left);
                const FVector Expected(Point.X + Extra->X, Point.Y + Extra->Y, Point.Z + Extra->Z);
                const FTransform Posed = Skin->GetBindToPose(Socket) * Skin->GetComponentTransform();
                const FTransform Attached = Fitted.Seat * Skin->GetSocketTransform(Socket);
                const FVector Actual = Posed.InverseTransformPosition(Attached.TransformPosition(Exit->RelativeLocation));
                Worst = FMath::Max(Worst, FVector::Dist(Expected, Actual));
                Seen.Add(Key);
            }
        }
        Skin->SetMountLayout(Base);
        UE_LOG(LogTemp, Display, TEXT("Clan Gauss | native seats %d | maximum exit error %.6f cm"), Seen.Num(), Worst);
        return Valid && Seen.Num() == 7 && Worst < .05;
    });
    const auto Pointer = [this](const TCHAR* From, const TCHAR* To = nullptr)
    {
        Wait(.25f);
        Do([this, From, To] { Count = UseLabPointer(Pilot.GetMechLab(), From, To); });
    };
    Tap(EKeys::L);
    Expect(TEXT("the pilot opens the actual Mech Lab"), [this]{ return Pilot.GetMechLab().IsValid(); });
    // Give this range trial a light platform. All installation, ammunition, Apply and grouping use actual controls.
    Do([this]
    {
        if (const auto Lab = Pilot.GetMechLab())
            for (const auto Region : Armory::FittingSections)
                for (int Local = 0; Local < Armory::MountCount(Region); ++Local) Lab->SetSocketWeapon(Region, Local, nullptr);
    });
    Pointer(TEXT("Lab.Pod.LeftArm"));
    Pointer(TEXT("Lab.Warehouse.Pod.LeftArm.B"));
    Expect(TEXT("the WAR ballistic forearm replaces the energy arm"), [this]
        { const auto Lab = Pilot.GetMechLab(); return Count && Lab && Lab->GetDraft().GetPreset(ERegion::LeftArm) == Armory::EPreset::B; });
    Pointer(TEXT("Lab.Tab.Equipment"));
    Pointer(TEXT("Lab.Warehouse.Weapon.GaussRifle"), TEXT("Lab.Socket.LeftArm.0"));
    Expect(TEXT("dragging the Clan rifle installs the real barrel in the bay and adds its first ten rounds"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        const auto View = LiveHangarView(Pilot);
        const auto* Model = View ? View->GetFittedModel(0) : nullptr;
        return Count && Lab && Lab->GetDraft().WeaponIndex(0) == 11 && Lab->GetDraft().AmmoBins(ERegion::RightTorso, Bin) == 1 &&
            Model && Model->IsVisible() && Model->GetStaticMesh() && Model->GetStaticMesh()->GetFName() == TEXT("SM_GaussRifle");
    });
    Pointer(TEXT("Lab.Tab.Ammo"));
    Pointer(TEXT("Lab.Warehouse.Ammo.Clan Gauss"), TEXT("Lab.Region.LeftLeg"));
    Expect(TEXT("a second Clan bin is installed by dragging it to the leg"), [this]
    {
        const auto Lab = Pilot.GetMechLab();
        return Count && Lab && Lab->GetDraft().AmmoBins(ERegion::LeftLeg, Bin) == 1 && Lab->GetDraft().IsDeployable();
    });
    Do([]
    {
        FString Directory;
        if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
            FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, TEXT("ClanGauss-Bay.png")), true, false);
    });
    Pointer(TEXT("Lab.Apply"));
    Expect(TEXT("Apply deploys and persists the bay fit, both bins and the native muzzle"), [this, CorrectFit]
        { return Count && CorrectFit() && Arms().Groups.Has(0, 4); });
    const auto Pulse = [this](FKey Key){ Input(Key, IE_Pressed, 1.f); Input(Key, IE_Released, 0.f); };
    ExpectMotion(TEXT("the pilot assigns its primary trigger and retains group four"), [this, Pulse]
    {
        if (Pilot.GetGroupCursorGroup() != 1) { Pulse(EKeys::Right); return false; }
        if (Pilot.GetGroupCursorMount() != 0) { Pulse(EKeys::Down); return false; }
        if (!Arms().Groups.Has(0, 1)) { Pulse(EKeys::RightControl); return false; }
        return Arms().Groups.Has(0, 4) && Pilot.GetGroupReadiness(1).Assigned == 1;
    }, 2.f);
    const bool Dry = FParse::Param(FCommandLine::Get(), TEXT("AuthoredAudio"));
    const auto Sound = [this, Dry](const TCHAR* Phase)
    {
        const auto* Emitter = FindObject<UAudioComponent>(&Pilot, *(FString(TEXT("Fire_")) + UTF8_TO_TCHAR(TimberWolf::Hardpoints[0].Socket)));
        const auto* Wave = Emitter ? Cast<USoundWave>(Emitter->Sound) : nullptr;
        return Wave && Wave->GetName() == (FString(Dry ? TEXT("Gauss") : TEXT("ClanGauss")) + Phase) &&
            Wave->GetPathName().StartsWith(Dry ? TEXT("/Game/Switchyard/Audio/") : TEXT("/Game/LocalPlaytests/ClassicAudio2017/"));
    };
    Press(EKeys::One);
    ExpectMotion(TEXT("holding the real group starts its faction-specific charge sound"), [this, Sound]
        { return Arms().Cycles[0].ChargeStart >= 0. && Sound(TEXT("Charge")); });
    Lift(EKeys::One);
    ExpectMotion(TEXT("release before 0.75 seconds fizzles without spending a slug"), [this, Sound]
        { return Sound(TEXT("Fizzle")) && Arms().Cycles[0].ChargeStart < 0. && Arms().Ammo(Rifle) == 20; });
    Press(EKeys::One);
    ExpectMotion(TEXT("charge sustains in the correct full-charge loop"), [this, Sound]
        { return Arms().Cycles[0].bAtFullCharge && Sound(TEXT("Hold")); }, 1.5f);
    ExpectMotion(TEXT("holding the charged rifle for over two seconds fizzles without firing"), [this, Sound]
        { return Arms().Cycles[0].bWaitForRelease && Sound(TEXT("Fizzle")) && Arms().Ammo(Rifle) == 20; }, 2.5f);
    Lift(EKeys::One);
    struct FLane
    {
        FTransform Original;
        FRotator Aim = FRotator::ZeroRotator;
        bool WasTicking = false, Clear = false;
    };
    const auto Lane = MakeShared<FLane>();
    Do([this, Lane, Pulse]
    {
        Lane->Original = Target.GetActorTransform();
        Lane->WasTicking = Target.IsActorTickEnabled();
        Target.SetActorTickEnabled(false);
        Target.SetActorLocation(Pilot.GetActorLocation() + FVector(0., 200000., 0.));
        if (!Pilot.IsArmLocked()) Pulse(EKeys::G);
    });
    for (int Case = 0; Case < 3; ++Case)
    {
        const bool Terrain = Case == 2;
        const double Meters = Case == 0 ? 400. : 990.;
        Do([this, Lane, Meters, Terrain]
        {
            Target.SetActorLocation(Pilot.GetActorLocation() + FVector(0., 200000., 0.));
            Lane->Clear = false;
            for (double Yaw : {0., 25., -25., 50., -50.})
                for (double Pitch : {8., 16., 24., 32.})
                {
                    const FRotator Aim(Terrain ? -Pitch : Pitch, Pilot.GetActorRotation().Yaw + Yaw, 0.);
                    const FVector Eye = Pilot.GetSightOrigin(), Muzzle = Pilot.GetMuzzleLocation(0);
                    const FVector End = Eye + Aim.Vector() * (Terrain ? 120000. : (Meters + 10.) * 100.);
                    const auto Hit = Range.TraceRange(Eye, End, &Pilot);
                    if (Terrain ? (!Hit.bWorld || FVector::Dist(Eye, Hit.Point) < 3000.) :
                        (Hit.HasSurface() || Range.TraceRange(Muzzle, End, &Pilot).HasSurface())) continue;
                    Lane->Aim = Aim;
                    Lane->Clear = true;
                    return;
                }
        });
        ExpectMotion(TEXT("the cockpit and native arm settle on surveyed Canyon geometry"), [this, Lane]
            { return Lane->Clear && SteerSight(Lane->Aim) < .015 && Hand.IsSettled(); }, 3.f);
        if (!Terrain)
            Do([this, Meters]
            {
                Target.ResetTarget();
                const FVector Eye = Pilot.GetSightOrigin(), Axis = Pilot.GetSightDirection(), Muzzle = Pilot.GetMuzzleLocation(0);
                Target.SetActorRotation(FRotator(0., Axis.Rotation().Yaw + 180., 0.), ETeleportType::TeleportPhysics);
                const FVector Plate = Target.GetChassisMesh()->GetSocketLocation(TEXT("Pelvis")) + Target.GetActorForwardVector() * 171.04;
                Target.AddActorWorldOffset(Eye + Axis * Meters * 100. - Plate, false, nullptr, ETeleportType::TeleportPhysics);
                for (int Pass = 0; Pass < 3; ++Pass)
                {
                    const auto End = Pilot.GetAimContact(Range, false);
                    const auto Hit = Range.TraceBeam(Muzzle, Axis, 132000., End, &Pilot);
                    if (Hit.Walker != &Target) break;
                    Target.AddActorWorldOffset(Axis * (Meters * 100. - FVector::Dist(Muzzle, Hit.Point)), false, nullptr, ETeleportType::TeleportPhysics);
                }
            });
        ExpectMotion(TEXT("the rifle is ready and has the intended native contact under its reticle"), [this, Meters, Terrain]
        {
            const auto Aim = Pilot.GetAimContact(Range, false);
            const auto Muzzle = Pilot.GetMuzzleLocation(0);
            const auto Hit = Range.TraceBeam(Muzzle, Pilot.GetSightDirection(), 132000., Aim, &Pilot);
            return Pilot.GetGroupReadiness(1).Ready == 1 && (Terrain ? Hit.bWorld :
                Hit.Walker == &Target && Hit.Region == ERegion::Hull && Hit.Facing == MechChassis::EArmorFacing::Front &&
                !Hit.bProtected && !Hit.Bone.IsNone() && FMath::Abs(FVector::Dist(Muzzle, Hit.Point) * .01 - Meters) <= .25);
        }, 6.f);
        struct FShot
        {
            double Front = 0., Previous = 0., PreviousCycle = 0., LaunchedAt = -1., HeatBefore = 0.;
            int RoundsBefore = 0;
            FVector Muzzle = FVector::ZeroVector;
        };
        const auto Sample = MakeShared<FShot>();
        Press(EKeys::One);
        ExpectMotion(TEXT("the full charge is visible in the cockpit firing channel"), [this, Sound]
            { return Arms().Cycles[0].bAtFullCharge && Sound(TEXT("Hold")); }, 1.5f);
        if (Case == 0) Capture(TEXT("ClanGauss-Charged.png"));
        Do([this, Sample]
        {
            Sample->Front = Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor;
            Sample->Previous = Pilot.GetLastShot().Time;
            Sample->PreviousCycle = Arms().Cycles[0].LastStart;
            Sample->RoundsBefore = Arms().Ammo(Rifle);
            Sample->HeatBefore = Arms().Heat;
            Sample->Muzzle = Pilot.GetMuzzleLocation(0);
            Input(EKeys::One, IE_Released, 0.f);
        });
        ExpectMotion(TEXT("releasing the group fires one physical slug with the installed recycle"), [this, Sample, Sound]
        {
            if (Arms().Cycles[0].LastStart <= Sample->PreviousCycle) return false;
            Sample->LaunchedAt = WorldTime();
            return Arms().Ammo(Rifle) == Sample->RoundsBefore - 1 && Arms().Heat > Sample->HeatBefore &&
                FMath::Abs(Arms().Cycles[0].CycleLength - 4.75) < .001 && Sound(TEXT("Fire"));
        });
        ExpectMotion(TEXT("the actual slug arrives, damages the surveyed armor or hits the Canyon surface"), [this, Sample, Terrain, Meters, Case]
        {
            const auto& Shot = Pilot.GetLastShot();
            if (Shot.Time <= Sample->Previous) return false;
            const double RangeM = FVector::Dist(Sample->Muzzle, Shot.Impact) * .01;
            const double Sec = Shot.Time - Sample->LaunchedAt;
            const double Damage = Sample->Front - Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor;
            const double Expected = Terrain ? 0. : Case == 1 ? 7.5 : 15.;
            const bool Contact = Terrain ? Shot.bHitWorld && !Shot.bHitChassis :
                Shot.bHitChassis && Shot.Victim.Get() == &Target && Shot.Damage.Region == ERegion::Hull &&
                Shot.Facing == MechChassis::EArmorFacing::Front && !Shot.Bone.IsNone() && FMath::Abs(RangeM - Meters) <= .25 &&
                Pilot.GetHitConfirmation(true) > 0.f;
            UE_LOG(LogTemp, Display, TEXT("Clan Gauss | %s %.3f m, flight %.4f s | armor %.3f -> %.3f | magazine %d -> %d | recycle %.4f s"),
                Terrain ? TEXT("terrain") : TEXT("front CT"), RangeM, Sec, Sample->Front, Sample->Front - Damage,
                Sample->RoundsBefore, Arms().Ammo(Rifle), Arms().Cycles[0].CycleLength);
            return Contact && Shot.Hardpoint == 0 && FMath::Abs(Damage - Expected) < .025 &&
                FMath::Abs(Sec - RangeM / 2000.) <= 2.1 * Range.GetWorld()->GetDeltaSeconds();
        }, 1.f);
        // The 990 m plate is beyond the ordinary 720 m impact-audio attenuation distance.
        if (Case != 1)
            ExpectMotion(TEXT("the running Windows mixer plays the selected armor or terrain impact"), [this, Terrain, Dry]
            {
                const FString Base = Dry ? TEXT("/Game/Switchyard/Audio/Gauss") : TEXT("/Game/LocalPlaytests/ClassicAudio2017/ClanGauss");
                const FString Voice = Base + (Terrain ? TEXT("Terrain") : TEXT("Armor"));
                const bool Playing = Controller.ConsoleCommand(TEXT("au.Debug.ListWaves"), false).Contains(Voice + TEXT("."));
                if (Playing) UE_LOG(LogTemp, Display, TEXT("Clan Gauss | impact mixer %s"), *Voice);
                return Playing;
            }, 1.f);
    }
    Do([this, Lane]
    {
        Target.SetActorTransform(Lane->Original, false, nullptr, ETeleportType::TeleportPhysics);
        Target.SetActorTickEnabled(Lane->WasTicking);
    });
}
