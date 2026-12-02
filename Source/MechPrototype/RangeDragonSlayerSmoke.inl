// Run with -DragonSlayer -RangeSmoke -RangeDragonSlayerSmoke in an isolated profile.
void FRangeSmokeCheck::CheckDragonSlayer()
{
    const auto& Arsenal = Pilot.GetArsenal();
    auto* Skin = Pilot.GetChassisMesh();
    const auto& Frame = Skin->GetComponentTransform();
    const auto& Fit = Arsenal.GetLoadout();
    switch (VictorStep++)
    {
        case 0:
        {
            const auto* Stick = Cast<UStaticMeshComponent>(Pilot.GetDefaultSubobjectByName(TEXT("NativePilotStick")));
            const auto* Lever = Cast<UStaticMeshComponent>(Pilot.GetDefaultSubobjectByName(TEXT("NativePilotThrottle")));
            Check((!Stick || !Stick->IsVisible()) && (!Lever || !Lever->IsVisible()),
                TEXT("the Victor cabin does not draw the Timber Wolf stick or throttle"));
            Check(Pilot.IsDragonSlayer() && Pilot.HasNativeCockpit() && Pilot.HasRangeArt() &&
                Fit.WeaponCount() == 5 && Skin->GetSkinnedAsset() && Skin->GetSkinnedAsset()->GetName() == TEXT("SK_VictorDragonSlayer"),
                TEXT("possessed stock Victor has its native exterior, pilot interior and five fitted stations"));
            if (!bPassed) break;
            const auto* RenderData = Skin->GetSkinnedAsset()->GetResourceForRendering();
            const auto* Interior = Cast<UStaticMeshComponent>(Pilot.GetDefaultSubobjectByName(TEXT("NativePilotInterior")));
            const int32 ExteriorFaces = RenderData && !RenderData->LODRenderData.IsEmpty() ? RenderData->LODRenderData[0].GetTotalFaces() : 0;
            const int32 InteriorFaces = Interior && Interior->GetStaticMesh() ? Interior->GetStaticMesh()->GetNumTriangles(0) : 0;
            const int32 FittedFaces = Skin->GetDrawnTriangleCount();
            UE_LOG(LogTemp, Display, TEXT("Dragon Slayer LOD 0 | %d stock exterior, %d including alternate fittings, %d cockpit triangles"),
                FittedFaces, ExteriorFaces, InteriorFaces);
            Check(FittedFaces == 26353 && ExteriorFaces > FittedFaces && InteriorFaces == 19903 && Interior->GetNumMaterials() == 12,
                TEXT("the stock fit and interior retain the original D3D11 triangle counts with the alternate fittings hidden"));
            const auto& Visibility = Skin->GetBoneVisibilityStates();
            const auto Drawn = [&](FName Name) { return Visibility[Skin->GetBoneIndex(Name)] == BVS_Visible; };
            Check(!Drawn(TEXT("Cockpit")) && !Drawn(TEXT("Torso")) && Drawn(TEXT("Forearm_L")) && Drawn(TEXT("Forearm_R"))
                && Drawn(TEXT("Side_L")) && Drawn(TEXT("Side_R")), TEXT("the pilot sees the original interior and fitted limbs through the visor"));
            // Separate measurement of the original CDF attachment and CGA fire node matrices, in cm.
            const int32 Mounts[] = {0, 1, 4, 6, 8};
            const FVector Tips[] = {{518.07,-683.39,1185.32}, {762.43,597.95,1115.60},
                {208.31,-185.16,1443.31}, {265.96,180.90,1211.38}, {241.92,272.90,1164.17}};
            const auto* Mesh = Skin->GetSkinnedAsset();
            for (int32 I = 0; I < UE_ARRAY_COUNT(Mounts); ++I)
            {
                const int32 Mount = Mounts[I];
                const FName Joint = DragonSlayer::Muzzle(Mount);
                const FVector Rest = Mesh->GetComposedRefPoseMatrix(Mesh->GetRefSkeleton().FindBoneIndex(Joint)).GetOrigin();
                const FName EmitterName(*(FString(TEXT("Fire_")) + UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket)));
                const auto* Emitter = Cast<UAudioComponent>(Pilot.GetDefaultSubobjectByName(EmitterName));
                Check(Rest.Equals(Tips[I], 1.) && Emitter &&
                    Emitter->GetComponentLocation().Equals(Skin->GetSocketLocation(Joint), .1) &&
                    !Pilot.GetFittedModel(Mount)->GetStaticMesh(), TEXT("stock barrel, native fire helper and spatial emitter agree"));
            }
            const FVector Mouths[] = {{188.98,-205.05,1475.94}, {188.98,-165.25,1475.94}, {208.22,-165.26,1443.47},
                {208.22,-205.06,1443.47}, {227.74,-205.06,1410.51}, {227.74,-165.26,1410.51}};
            for (int32 I = 0; I < UE_ARRAY_COUNT(Mouths); ++I)
            {
                const FName Name(*FString::Printf(TEXT("VTR_Tube%02d"), I + 1));
                const int32 Joint = Mesh->GetRefSkeleton().FindBoneIndex(Name);
                Check(Joint != INDEX_NONE && Mesh->GetComposedRefPoseMatrix(Joint).GetOrigin().Equals(Mouths[I], 1.),
                    TEXT("individual SRM exit matches its CGA fire helper"));
            }
            Check(Mesh->GetComposedRefPoseMatrix(Mesh->GetRefSkeleton().FindBoneIndex(TEXT("VTR_Eye"))).GetOrigin().Equals(
                FVector(110.06,0,1539.91), .5), TEXT("Victor pilot uses COCKPIT_CAM with the MDF view offset"));
            FTimberWolfSurfaceHit Front, Rear;
            auto Ray = [&](double Sign, FTimberWolfSurfaceHit& Hit)
            {
                const FVector Center = Pilot.GetRegionCenter(ERegion::Hull);
                const FVector Axis = Frame.GetUnitAxis(EAxis::X) * 1600.;
                return Skin->TraceSurface(Center + Sign * Axis, Center - Sign * Axis, Hit);
            };
            Check(Ray(1., Front) && Ray(-1., Rear) && Front.Region == ERegion::Hull && Rear.Region == ERegion::Hull &&
                Front.Facing == MechChassis::EArmorFacing::Front && Rear.Facing == MechChassis::EArmorFacing::Rear,
                TEXT("front and rear native CT surfaces carry their client armor labels"));
            Check(Arsenal.Ammo(TimberWolf::EWeapon::ISGauss) == 24 && Arsenal.Ammo(TimberWolf::EWeapon::SRM6) == 300 &&
                Pilot.GetDamageModel().GetHealth(ERegion::Hull).RearArmor == 30., TEXT("original bins and rear CT armor are installed"));
            Capture(TEXT("DragonSlayer-Cockpit.png"));
            break;
        }
        case 1:
        {
            // Place the normal target on the optic. The projectiles still travel through the real range trace.
            const FVector Goal = Pilot.GetSightOrigin() + Pilot.GetSightDirection() * 11000.;
            Target.AddActorWorldOffset(Goal - Target.GetRegionCenter(ERegion::Hull));
            Tap(EKeys::One);
            break;
        }
        case 2:
            Check(Pilot.GetLastShot().Hardpoint == 0 && Pilot.GetLastShot().bHitChassis, TEXT("left arm PPC hits a mech on its flight path"));
            Input(EKeys::Two, IE_Pressed, 1.f);
            break;
        case 3:
            Check(Arsenal.Cycles[1].bAtFullCharge && Arsenal.Ammo(TimberWolf::EWeapon::ISGauss) == 24,
                TEXT("held Gauss reaches full charge without spending ammunition"));
            Input(EKeys::Two, IE_Released, 0.f);
            break;
        case 4:
            Check(Pilot.GetLastShot().Hardpoint == 1 && Pilot.GetLastShot().bHitChassis &&
                Arsenal.Ammo(TimberWolf::EWeapon::ISGauss) == 23, TEXT("released Gauss reaches armor and spends one round"));
            Tap(EKeys::Three);
            break;
        case 5:
            Check(Arsenal.Ammo(TimberWolf::EWeapon::SRM6) == 294 && Pilot.GetLastShot().Hardpoint == 4,
                TEXT("unguided six-round SRM salvo reaches the range"));
            Tap(EKeys::Four);
            break;
        case 6:
        {
            FVector Start, End;
            Check(Pilot.GetActiveBeamSegment(6, Start, End) && Pilot.GetActiveBeamSegment(8, Start, End),
                TEXT("both right torso pulse barrels fire together"));
            Capture(TEXT("DragonSlayer-Pulse.png"));
            break;
        }
        case 7:
            Tap(EKeys::F6);
            Tap(EKeys::F3);
            break;
        case 8:
        {
            Check(Pilot.GetSystems().bThirdPerson && Arsenal.Ammo(TimberWolf::EWeapon::ISGauss) == 24 &&
                Arsenal.Ammo(TimberWolf::EWeapon::SRM6) == 300, TEXT("chase and rearm retain the selected Victor"));
            const auto& Visibility = Skin->GetBoneVisibilityStates();
            Check(Visibility[Skin->GetBoneIndex(TEXT("Torso"))] == BVS_Visible && Visibility[Skin->GetBoneIndex(TEXT("Cockpit"))] == BVS_Visible,
                TEXT("the native exterior visor and center torso are visible in chase"));
            const FVector Focus = Frame.TransformPosition(FVector(0,0,950));
            const FVector At = Frame.TransformPosition(FVector(2900,2050,1440));
            ACameraActor* Exterior = Range.GetWorld()->SpawnActor<ACameraActor>(At, (Focus - At).Rotation());
            if (Exterior)
            {
                Exterior->GetCameraComponent()->SetFieldOfView(54.f);
                Controller.SetViewTarget(Exterior);
                if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = false;
            }
            break;
        }
        case 9:
            Capture(TEXT("DragonSlayer-Exterior.png"));
            break;
        case 10:
            Controller.SetViewTarget(&Pilot);
            if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = true;
            Tap(EKeys::F3);
            VictorMotionStart = Pilot.GetActorLocation();
            Input(EKeys::W, IE_Pressed, 1.f);
            break;
        case 11:
            Input(EKeys::W, IE_Released, 0.f);
            Tap(EKeys::X);
            Check(Pilot.GetSpeed() > 100.f && FVector::Dist2D(Pilot.GetActorLocation(), VictorMotionStart) > 100. &&
                Skin->GetGaitWeight() > .15f && Skin->GetFootfallCount(0) + Skin->GetFootfallCount(1) > 0,
                TEXT("the stock Victor walks on its two native leg chains and plants a foot"));
            VictorMotionStart = Pilot.GetActorLocation();
            Input(EKeys::SpaceBar, IE_Pressed, 1.f);
            break;
        case 12:
            Check(Pilot.GetSystems().bJets && !Pilot.GetSystems().bGrounded && Pilot.GetSystems().Fuel < .98f &&
                Pilot.GetActorLocation().Z > VictorMotionStart.Z + 25., TEXT("the stock jump fit lifts the Victor and consumes fuel"));
            Input(EKeys::SpaceBar, IE_Released, 0.f);
            break;
        default:
            UE_LOG(LogTemp, Display, TEXT("Dragon Slayer stock port %s"), bPassed ? TEXT("PASSED") : TEXT("FAILED"));
            FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
            return;
    }
    if (!bPassed && VictorStep == 1) VictorStep = 13;
    const float Delay = VictorStep == 11 ? 2.f : VictorStep == 3 ? .95f : VictorStep == 6 ? .12f : .52f;
    After(Delay, &FRangeSmokeCheck::CheckDragonSlayer);
}
