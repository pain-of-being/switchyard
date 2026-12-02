// -RangeSmoke -RangeCockpitView uses the active cockpit, including its actual fallback-material startup path.
void FRangeSmokeCheck::CheckCockpitView()
{
    auto* Skin = Pilot.GetChassisMesh();
    auto* Cabin = CastChecked<UStaticMeshComponent>(Pilot.GetDefaultSubobjectByName(TEXT("NativePilotInterior")));
    const int32 Glass = Cabin->GetStaticMesh() ? Cabin->GetMaterialIndex(TEXT("glass")) : INDEX_NONE;
    auto BoneVisible = [](const UTimberWolfMeshComponent* Mesh, FName Name)
    {
        const int32 Bone = Mesh->GetBoneIndex(Name);
        const auto& States = Mesh->GetBoneVisibilityStates();
        return States.IsValidIndex(Bone) && States[Bone] == BVS_Visible;
    };
    auto VerifyPilot = [&](bool bInside, bool bGlassReady = true)
    {
        Check(Pilot.IsNativeCockpitVisible() == (bInside && bGlassReady && Pilot.HasNativeCockpit()) &&
            !Target.IsNativeCockpitVisible(), TEXT("only the local seated pilot sees a cabin with usable glazing"));
        for (const FName Bone : {FName(TEXT("Cockpit")), FName(TEXT("CabFairing"))})
            Check(BoneVisible(Skin, Bone) == !bInside && BoneVisible(Target.GetChassisMesh(), Bone),
                TEXT("the pilot's cab is hidden only in the seat and the target's cab stays visible"));
        const FVector Eye = Pilot.GetSightOrigin();
        const FVector Ahead = Pilot.GetActorForwardVector();
        FTimberWolfSurfaceHit Hit;
        Check(Skin->TraceSurface(Eye + Ahead * 1200., Eye - Ahead * 30., Hit) && Hit.Region == ERegion::Cockpit,
            TEXT("the external cockpit remains hittable in every camera mode"));
        const FVector BelowSill = Eye - 100. * Pilot.GetActorUpVector();
        Check(Skin->TraceSurface(BelowSill + Ahead * 1200., BelowSill, Hit) &&
            Hit.Region == ERegion::Hull && Hit.Bone == TEXT("CabFairing"),
            TEXT("a hit below the windscreen strikes center torso armor in every camera mode"));
    };

    switch (CockpitViewStep++)
    {
    case 0:
        Tap(EKeys::Zero);
        break;
    case 1:
        Check(MatchesInstalledCockpit(Pilot), TEXT("the pilot has the cabin registered to the active chassis"));
        if (FParse::Param(FCommandLine::Get(), TEXT("RequireTimberWolfCockpit")) || Pilot.HasNativeCockpit())
        {
            const UStaticMesh* Interior = Cabin->GetStaticMesh();
            const bool bSplit = Interior && Interior->GetName() == TEXT("SM_TimberWolfCockpitShell");
            Check(!Pilot.IsDragonSlayer() && Interior && Interior->GetNumTriangles(0) == (bSplit ? 26095 : 26654) &&
                (bSplit || Cabin->GetNumMaterials() == 11) && Glass != INDEX_NONE && Cabin->DoesSocketExist(TEXT("PilotEye_1x")) &&
                Cabin->GetSocketLocation(TEXT("PilotEye_1x")).Equals(Pilot.GetSightOrigin(), .5),
                TEXT("the original Timber Wolf cabin seats the camera at its measured eye"));
        }
        VerifyPilot(true);
        Capture(TEXT("Cockpit-1x.png"));
        break;
    case 2:
        if (Glass != INDEX_NONE)
        {
            OriginalCockpitGlass = Cabin->GetMaterial(Glass);
            Cabin->SetMaterial(Glass, UMaterial::GetDefaultMaterial(MD_Surface));
        }
        for (int32 Slot = 0; Slot < Skin->GetNumMaterials(); ++Slot)
        {
            OriginalHullFinishes.Add(Skin->GetMaterial(Slot));
            Skin->SetMaterial(Slot, UMaterial::GetDefaultMaterial(MD_Surface));
        }
        break;
    case 3:
        VerifyPilot(true, false);
        Capture(TEXT("Cockpit-Cold-1x.png"));
        break;
    case 4:
        Tap(EKeys::Eight);
        break;
    case 5:
        VerifyPilot(true, false);
        Check(Pilot.GetZoom() == 2.f, TEXT("the cold-material windscreen is also tested at maximum zoom"));
        Capture(TEXT("Cockpit-Cold-2x.png"));
        break;
    case 6:
        if (Glass != INDEX_NONE) Cabin->SetMaterial(Glass, OriginalCockpitGlass.Get());
        for (int32 Slot = 0; Slot < OriginalHullFinishes.Num(); ++Slot)
            Skin->SetMaterial(Slot, OriginalHullFinishes[Slot].Get());
        break;
    case 7:
        VerifyPilot(true);
        Capture(TEXT("Cockpit-2x.png"));
        break;
    case 8:
        Tap(EKeys::Zero);
        Tap(EKeys::F3);
        break;
    case 9:
        VerifyPilot(false);
        Check(Pilot.GetSystems().bThirdPerson, TEXT("chase view restores the pilot's own exterior shell"));
        Capture(TEXT("Player-Chase.png"));
        break;
    case 10:
    {
        const FVector Eye = Pilot.GetSightOrigin();
        const FVector At = Eye + Pilot.GetActorQuat().RotateVector(FVector(2650., -1540., 250.));
        const FRotator Look = (Eye - FVector(0., 0., 275.) - At).Rotation();
        auto* Exterior = Range.GetWorld()->SpawnActor<ACameraActor>(At, Look);
        DemoCamera = Exterior;
        Check(Exterior != nullptr, TEXT("the exterior inspection camera spawned"));
        if (Exterior)
        {
            Exterior->GetCameraComponent()->SetFieldOfView(58.f);
            Controller.SetViewTarget(Exterior);
            if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = false;
        }
        break;
    }
    case 11:
        VerifyPilot(false);
        Capture(TEXT("Exterior-Canopy.png"));
        break;
    case 12:
        if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = true;
        Controller.SetViewTarget(&Pilot);
        Tap(EKeys::F3);
        break;
    case 13:
        VerifyPilot(true);
        Check(!Pilot.GetSystems().bThirdPerson && Pilot.GetZoom() == 1.f, TEXT("returning to the seat restores the normal optic"));
        Capture(TEXT("Cockpit-Return.png"));
        break;
    case 14:
    {
        const auto* Enemy = Target.GetChassisMesh();
        const bool bHasCanopy = Enemy->GetMaterialIndex(TEXT("Cabin_glass")) != INDEX_NONE;
        if (!bHasCanopy)
        {
            Check(!FParse::Param(FCommandLine::Get(), TEXT("RequireTimberWolfRangeTarget")),
                TEXT("the Canyon enemy has the detailed canopy installed"));
            ++CockpitViewStep;
            break;
        }
        for (const auto* RangeEnemy : Range.GetHostiles())
            Check(RangeEnemy && RangeEnemy->GetChassisMesh()->GetSkinnedAsset() == Enemy->GetSkinnedAsset(),
                TEXT("each Canyon enemy uses the fitted Timber Wolf canopy"));
        const FTransform Cab = Enemy->GetBindToPose(TEXT("Cockpit")) * Enemy->GetComponentTransform();
        const FVector Eye = Cab.TransformPosition(FVector(277.71, 0., 1229.17));
        FTimberWolfSurfaceHit Hit;
        Check(Target.IntersectBody(Eye + Cab.GetUnitAxis(EAxis::X) * 800., Eye, Hit) &&
            Hit.Region == ERegion::Cockpit && FMath::IsNearlyEqual(FVector::Distance(Eye, Hit.Point), 94.3, 2.),
            TEXT("a shot from outside strikes the visible forward windscreen as cockpit armor"));
        if (DemoCamera.IsValid())
            AimCamera(Cab.TransformPosition(FVector(1140., -585., 1495.)), Cab.TransformPosition(FVector(215., 0., 1215.)), 43.f);
        break;
    }
    case 15:
        Capture(TEXT("Enemy-Canopy.png"));
        break;
    default:
        UE_LOG(LogTemp, Display, TEXT("Cockpit visibility %s | %s | fallback material, two zooms, own exterior, head and torso hits"),
            bPassed ? TEXT("PASSED") : TEXT("FAILED"), *GetNameSafe(Cabin->GetStaticMesh()));
        FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
        return;
    }
    After(.45f, &FRangeSmokeCheck::CheckCockpitView);
}
