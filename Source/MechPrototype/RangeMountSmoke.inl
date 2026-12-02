// Photograph both loadouts from the same position relative to the player's torso.
void FRangeControlSmoke::CaptureMountFit(const TCHAR* Filename, bool FullBody)
{
    FString Directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory)) return;
    Do([this, FullBody]
    {
        MountPhoto = Range.GetWorld()->SpawnActor<ACameraActor>();
        if (!MountPhoto.IsValid()) return;
        const FTransform Frame = Pilot.GetChassisMesh()->GetComponentTransform();
        const FVector Focus = Frame.TransformPosition(FullBody ? FVector(0, 0, 790) : FVector(0, 0, 1194));
        const FVector Eye = Frame.TransformPosition(FullBody ? FVector(3700, -1120, 1500) : FVector(2400, -300, 1530));
        MountPhoto->SetActorLocationAndRotation(Eye, (Focus-Eye).Rotation());
        MountPhoto->GetCameraComponent()->SetConstraintAspectRatio(false);
        MountPhoto->GetCameraComponent()->SetFieldOfView(43.f);
        Controller.SetViewTarget(MountPhoto.Get());
        if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = false;
    });
    Wait(.15f);
    Capture(Filename);
    Do([this]
    {
        if (!MountPhoto.IsValid()) return;
        Controller.SetViewTarget(&Pilot);
        if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = true;
        MountPhoto->Destroy();
        MountPhoto.Reset();
    });
}

// Fit the same ER medium laser above and below the eye, then fire both at one sighted surface.
void FRangeControlSmoke::ScriptMountClearance()
{
    using MechChassis::ERegion;
    CaptureMountFit(TEXT("Mounts-Prime.png"));
    Tap(EKeys::L);
    Do([this]
    {
        if (auto Lab = Pilot.GetMechLab())
        {
            Lab->SetSectionVersion(ERegion::LeftTorso, "EEE");
            for (int Local = 0; Local < 3; ++Local)
                Lab->SetSocketWeapon(ERegion::LeftTorso, Local, Armory::ERMediumLaser.Id);
            Lab->SetSectionVersion(ERegion::RightTorso, "E");
            Lab->SetSocketWeapon(ERegion::RightTorso, 0, Armory::ERMediumLaser.Id);
            Lab->ApplyDraft();
        }
    });
    Expect(TEXT("three high shoulder exits are level and spread sideways above the cockpit; cheek and arms sit below"), [this]
    {
        const auto* Skin = Pilot.GetChassisMesh();
        const FTransform Frame = Skin->GetComponentTransform();
        const auto Tip = [&](int Mount) { return Frame.InverseTransformPosition(Pilot.GetMuzzleLocation(Mount)); };
        const double EyeZ = Frame.InverseTransformPosition(Pilot.GetSightOrigin()).Z;
        const FVector Inner = Tip(4), Middle = Tip(7), Outer = Tip(9);
        return Arms().MountedWeapon(9) == TimberWolf::EWeapon::ERMedium &&
            Inner.Z > EyeZ + 65. && FMath::Abs(Inner.Z-Middle.Z) < .3 && FMath::Abs(Inner.Z-Outer.Z) < .3 &&
            Inner.Y-Middle.Y > 35. && Middle.Y-Outer.Y > 35. && Tip(6).Z < EyeZ-50. && Tip(2).Z < Tip(6).Z-80. &&
            Skin->IsBoneDrawn(Skin->GetBoneIndex(TEXT("Pod_L"))) && !Skin->IsBoneDrawn(Skin->GetBoneIndex(TEXT("Pod_R")));
    });

    Expect(TEXT("a ray clips the loaded shoulder roof and passes through the empty bay on the opposite side"), [this]
    {
        const auto* Skin = Pilot.GetChassisMesh();
        const FTransform Frame = Skin->GetComponentTransform();
        const auto ClipRoof = [&](double Side, FTimberWolfSurfaceHit& Hit)
        {
            return Pilot.IntersectBody(Frame.TransformPosition(FVector(-165, Side*330, 1610)),
                Frame.TransformPosition(FVector(-165, Side*330, 1465)), Hit);
        };
        FTimberWolfSurfaceHit Hit;
        return ClipRoof(-1., Hit) && Hit.Bone == TEXT("Pod_L") && Hit.Region == ERegion::LeftTorso && !ClipRoof(1., Hit);
    });
    CaptureMountFit(TEXT("Mounts-HighShoulder.png"));
    Do([this]
    {
        const FVector Eye = Pilot.GetSightOrigin(), Axis = Pilot.GetSightDirection();
        const FRotator Yaw(0., Axis.Rotation().Yaw, 0.);
        auto MakePlate = [this, Yaw](FVector Center, FVector Half)
        {
            auto* Plate = NewObject<UBoxComponent>(&Range);
            Plate->SetBoxExtent(Half);
            Plate->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Plate->SetCollisionResponseToAllChannels(ECR_Ignore);
            Plate->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
            Plate->SetWorldLocationAndRotation(Center, Yaw);
            Plate->RegisterComponent();
            return Plate;
        };
        // At the ridge the optical ray passes 25 cm above its crest. The plate is ahead of the range dummy.
        LockCover = MakePlate(Eye + Axis*360. - FVector(0, 0, 225.), FVector(5, 550, 200));
        MountAimPlate = MakePlate(Eye + Axis*1700., FVector(5, 280, 220));
    });
    Expect(TEXT("the cockpit sight sees the target above the test ridge"), [this]
    {
        return MountAimPlate && Pilot.GetAimContact(Range, false).Surface == MountAimPlate;
    });
    Tap(EKeys::Two);
    Expect(TEXT("actual ER medium beams from the high bank clear the ridge while cheek and both arm beams hit its face"), [this]
    {
        if (!LockCover || !MountAimPlate) return false;
        const auto Reaches = [&](int Mount, const UBoxComponent& Surface)
        {
            FVector Start, End;
            const auto* Model = Pilot.GetFittedModel(Mount);
            if (!Model || !Model->GetStaticMesh() || !Pilot.GetActiveBeamSegment(Mount, Start, End)) return false;
            const FVector Local = Surface.GetComponentTransform().InverseTransformPosition(End).GetAbs();
            const FVector Half = Surface.GetUnscaledBoxExtent();
            return Start.Equals(Model->GetSocketLocation(TEXT("Exit")), .2) && FMath::Abs(Local.X-Half.X) < .5 &&
                Local.Y <= Half.Y+.5 && Local.Z <= Half.Z+.5;
        };
        return Reaches(4, *MountAimPlate) && Reaches(7, *MountAimPlate) && Reaches(9, *MountAimPlate) &&
            Reaches(2, *LockCover) && Reaches(3, *LockCover) && Reaches(6, *LockCover);
    }, .7f);
    Do([this]
    {
        if (LockCover) LockCover->DestroyComponent();
        if (MountAimPlate) MountAimPlate->DestroyComponent();
        LockCover = MountAimPlate = nullptr;
    });
    Tap(EKeys::L);
    Do([this]
    {
        if (auto Lab = Pilot.GetMechLab())
        {
            Lab->SetSectionVersion(ERegion::LeftArm, "B");
            Lab->SetSocketWeapon(ERegion::LeftArm, 0, Armory::MachineGun.Id);
            Lab->ApplyDraft();
        }
    });
    Expect(TEXT("the Warrant arm seats its machine gun at the forward forearm tip and removes the second emitter"), [this]
    {
        const auto* Gun = Pilot.GetFittedModel(0);
        const auto* Vacant = Pilot.GetFittedModel(2);
        const auto* Skin = Pilot.GetChassisMesh();
        if (!Gun || !Gun->GetStaticMesh() || !Vacant || Vacant->GetStaticMesh()) return false;
        FVector Start, End;
        if (IsNativeTimberBody(Skin))
        {
            // The donor's own machine-gun housing for this port, with its exit on the donor origin.
            const FString Housing = FString::Printf(TEXT("SM_TBR_%d_L_MG"), int32(TimberWolf::PortForMount(Arms().GetLoadout(), 0)));
            const auto* Origin = Gun->GetStaticMesh()->FindSocket(TEXT("DonorOrigin"));
            const auto Frame = Skin->GetBindToPose(Gun->GetAttachSocketName()) * Skin->GetComponentTransform();
            if (Gun->GetStaticMesh()->GetName() != Housing || !Origin ||
                !Gun->GetSocketLocation(TEXT("Exit")).Equals(Frame.TransformPosition(Origin->RelativeLocation), .2)) return false;
            // Probe the housing from above through its bounds.
            const FVector Up = Gun->GetUpVector(), Center = Gun->Bounds.Origin;
            Start = Center + Up * (Gun->Bounds.BoxExtent.GetMax() + 50.);
            End = Center;
        }
        else
        {
            if (Gun->GetStaticMesh()->GetFName() != TEXT("SM_MachineGun") ||
                !Gun->GetSocketLocation(TEXT("Exit")).Equals(Skin->GetSocketLocation(TEXT("Muzzle_LA_ERLarge")), .2)) return false;
            // Probe the cap on the upper barrel.
            const auto Exit = Gun->GetSocketTransform(TEXT("Exit"));
            Start = Exit.TransformPosition(FVector(10, 0, 8.5));
            End = Exit.TransformPosition(FVector(-7.5, 0, 8.5));
        }
        // Remember the actual contact in forearm space for the empty refit.
        FTimberWolfSurfaceHit Hit;
        if (!Pilot.IntersectBody(Start, End, Hit) ||
            Hit.Surface != Gun || Hit.Bone != TEXT("Forearm_L") || Hit.Region != ERegion::LeftArm) return false;
        Spot = Pilot.GetChassisMesh()->GetSocketTransform(Hit.Bone).InverseTransformPosition(Hit.Point);
        return true;
    });
    Tap(EKeys::L);
    Do([this]
    {
        if (auto Lab = Pilot.GetMechLab())
        {
            Lab->SetSocketWeapon(ERegion::LeftArm, 0, nullptr);
            Lab->ApplyDraft();
        }
    });
    Expect(TEXT("emptying the forearm removes the visible gun and its firing path"), [this]
    {
        const auto* Model = Pilot.GetFittedModel(0);
        const auto* Skin = Pilot.GetChassisMesh();
        const FVector OldTip = Skin->GetSocketTransform(TEXT("Forearm_L")).TransformPosition(Spot);
        const FVector Along = Pilot.GetWeaponAimDirection() * 2.;
        FTimberWolfSurfaceHit Hit;
        return Model && !Model->GetStaticMesh() && !Arms().MountedWeapon(0) &&
            !Pilot.IntersectBody(OldTip + Along, OldTip - Along, Hit);
    });
    Tap(EKeys::L);
    Do([this] { if (auto Lab = Pilot.GetMechLab()) { Lab->RestoreStarterFit(); Lab->ApplyDraft(); } });
}

// Exercise both fits through the lab, measuring the posed render triangles and live weapon exits.
void FRangeControlSmoke::ScriptNativeScale()
{
    using MechChassis::ERegion;
    for (const bool Loaded : {true, false})
    {
        Tap(EKeys::L);
        Do([this, Loaded]
        {
            if (auto Lab = Pilot.GetMechLab())
            {
                Lab->RestoreStarterFit();
                if (!Loaded)
                    for (const ERegion Side : {ERegion::LeftTorso, ERegion::RightTorso})
                        Lab->SetSocketWeapon(Side, 1, nullptr);
                Lab->ApplyDraft();
            }
        });
        Expect(Loaded ? TEXT("native Prime dimensions and nine fitted weapon exits") : TEXT("bare shoulders expose the native antenna"),
            [this, Loaded]
        {
            auto* Skin = Pilot.GetChassisMesh();
            Skin->ResetGait();
            Skin->Pose(0, 0, 0, 0, 0, 0, false, false);
            const FTransform Feet(Pilot.GetActorQuat(), Pilot.GetActorLocation() - Pilot.GetActorUpVector()*Pilot.ActualHalfHeight());
            const FBox Body = Skin->GetPosedArmorBounds(Feet);
            const FBox Left = Skin->GetPosedArmorBounds(Feet, TEXT("Side_L"));
            const FBox Right = Skin->GetPosedArmorBounds(Feet, TEXT("Side_R"));
            if (!Body.IsValid || !Left.IsValid || !Right.IsValid) return false;
            const FVector Eye = Feet.InverseTransformPosition(Pilot.GetSightOrigin());
            int32 Fitted = 0;
            double Worst = 0.;
            for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
            {
                if (!Arms().MountedWeapon(Mount)) continue;
                const auto* Model = Pilot.GetFittedModel(Mount);
                if (!Model || !Model->GetStaticMesh()) return false;
                const ERegion Region = TimberWolf::Hardpoints[Mount].Region;
                const auto Point = TimberWolf::PortExit(TimberWolf::PortForMount(Arms().GetLoadout(), Mount),
                    Region == ERegion::LeftArm || Region == ERegion::LeftTorso);
                const FVector Measured = Feet.InverseTransformPosition(Pilot.GetMuzzleLocation(Mount));
                Worst = FMath::Max(Worst, FVector::Dist(Measured, FVector(Point.X, Point.Y, Point.Z)));
                ++Fitted;
            }
            UE_LOG(LogTemp, Display, TEXT("Timber Wolf scale | %s | width %.2f, soles %.2f, shoulders %.2f/%.2f, top %.2f, eye %s, capsule %.2f, %d fitted exits max error %.3f cm"),
                Loaded ? TEXT("Prime") : TEXT("bare"), Body.GetSize().Y, Body.Min.Z, Left.Max.Z, Right.Max.Z, Body.Max.Z,
                *Eye.ToString(), 2.*Pilot.ActualHalfHeight(), Fitted, Worst);
            return Skin->GetComponentScale().Equals(FVector::OneVector, .001) && FMath::Abs(Body.Min.Z) < 1. &&
                FMath::Abs(Body.GetSize().Y - 1184.63) < 1. && FMath::Abs(Left.Max.Z - 1437.87) < 1. &&
                FMath::Abs(Right.Max.Z - 1437.87) < 1. && FMath::Abs(Body.Max.Z - (Loaded ? 1571.20 : 1558.16)) < 1. &&
                Eye.Equals(FVector(277.71, 0., 1229.17), .5) && FMath::Abs(2.*Pilot.ActualHalfHeight() - 1437.87) < .1 &&
                Fitted == (Loaded ? 9 : 7) && Worst < .5;
        }, 0.f);
        CaptureMountFit(Loaded ? TEXT("Scale-Prime.png") : TEXT("Scale-Bare.png"), true);
        if (Loaded) Capture(TEXT("Scale-Cockpit.png"));
    }
    Expect(TEXT("the neutral skinned joints match the native spine, arms and legs"), [this]
    {
        auto* Skin = Pilot.GetChassisMesh();
        Skin->ResetGait();
        Skin->Pose(0, 0, 0, 0, 0, 0, false, false);
        struct FJointCheck { FName Name; FVector Native; };
        const FJointCheck Joints[] = {
            {TEXT("Pelvis"), {0,0,834.686}}, {TEXT("Torso"), {-30.709,0,1095.776}},
            {TEXT("UpperArm_L"), {-170.072,-493.747,1125.166}}, {TEXT("UpperArm_R"), {-170.072,493.746,1125.164}},
            {TEXT("Forearm_L"), {-174.633,-493.747,854.398}}, {TEXT("Forearm_R"), {-174.632,493.746,854.396}},
            {TEXT("Thigh_L"), {0,-288.514,834.686}}, {TEXT("Thigh_R"), {0,288.514,834.686}},
            {TEXT("Shin_L"), {-227.175,-289.601,570.684}}, {TEXT("Shin_R"), {-227.175,287.428,570.684}},
            {TEXT("Foot_L"), {60,-288.515,140}}, {TEXT("Foot_R"), {60,288.514,140.001}}
        };
        double Worst = 0.;
        for (const auto& Joint : Joints)
            Worst = FMath::Max(Worst, FVector::Dist(Skin->GetSocketTransform(Joint.Name, RTS_Component).GetLocation(), Joint.Native));
        UE_LOG(LogTemp, Display, TEXT("Timber Wolf scale | %d native joints max error %.3f cm"), static_cast<int32>(UE_ARRAY_COUNT(Joints)), Worst);
        return Worst < .1;
    }, 0.f);
    Expect(TEXT("the pilot's exterior head still takes an eye-level shot at the front glass"), [this]
    {
        const auto Frame = Pilot.GetChassisMesh()->GetComponentTransform();
        const FVector Eye = Pilot.GetSightOrigin();
        const FVector Forward = Frame.GetUnitAxis(EAxis::X);
        FTimberWolfSurfaceHit Hit;
        if (!Pilot.IntersectBody(Eye + 2200.*Forward, Eye, Hit) ||
            Hit.Region != ERegion::Cockpit || Hit.Bone != TEXT("Cockpit")) return false;
        const double Depth = Frame.InverseTransformPosition(Hit.Point).X;
        return Depth > 420. && Depth < 446.;
    });
    Do([this] { Target.ApplyWeaponDamage(ERegion::Hull, 1000.f); });
    ExpectMotion(TEXT("destroyed target reaches the floor"), [this] { return Target.IsWreckAtRest(); }, 8.f);
    Tap(EKeys::F6);
    Expect(TEXT("F6 puts the repaired skin back at the bottom of its movement capsule"), [this]
    {
        const FVector Soles = Target.GetActorLocation() - Target.GetActorUpVector()*Target.ActualHalfHeight();
        return !Target.GetDamageModel().IsMechDestroyed() && !Target.IsCollapsing() &&
            Target.GetChassisMesh()->GetComponentLocation().Equals(Soles, .1);
    });
}
