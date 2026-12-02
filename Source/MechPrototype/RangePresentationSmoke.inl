// Included inside FRangeSmokeCheck. Real weapons, collision, foot contacts and stereo master output.
FString PresentationTake;
int32 PresentationStep = 0;
int32 PresentationMount = 0;
FVector PresentationStart{}, PresentationPoint{}, PresentationSide{}, PresentationNormal{}, PresentationHeading{}, PresentationContactEye{};
double PresentationTime = 0., PresentationDeadline = 0., PresentationHealth = 0.;
int32 PresentationFootCount = 0;

void StartPresentation()
{
    FParse::Value(FCommandLine::Get(), TEXT("FXTake="), PresentationTake);
    FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), ShowcaseDir);
    const auto Device = Range.GetWorld()->GetAudioDevice();
    if (!Device.IsValid()) { Check(false, TEXT("presentation requires a real audio mixer")); FPlatformMisc::RequestExitWithStatus(false,1); return; }
    bWeaponShowcase = true;
    Device.GetAudioDevice()->StartRecording(nullptr, 22.f);
    FApp::SetUnfocusedVolumeMultiplier(1.f);
    if (PresentationTake.StartsWith(TEXT("Step")))
    {
        PrepareSurfaceStride();
        return;
    }
    DemoCamera = Range.GetWorld()->SpawnActor<ACameraActor>();
    if (!DemoCamera.IsValid()) { Check(false, TEXT("presentation camera spawned")); SaveAudioPreview(); return; }
    DemoCamera->GetCameraComponent()->SetConstraintAspectRatio(false);
    Controller.SetAudioListenerOverride(Pilot.FindComponentByClass<UCameraComponent>(), FVector::ZeroVector, FRotator::ZeroRotator);
    const auto& Rack = Pilot.GetArsenal();
    const bool bRifle = PresentationTake.StartsWith(TEXT("Gauss")) || PresentationTake == TEXT("Charge");
    const bool bPulse = PresentationTake == TEXT("Pulse");
    const bool bFalloff = PresentationTake == TEXT("Falloff");
    const char* Item = bRifle ? Armory::ISGaussRifle.Id : bPulse ? Armory::ISMediumPulseLaser.Id :
        bFalloff ? Armory::ERMediumLaser.Id : Armory::PPC.Id;
    const int Group = bPulse ? 4 : (bRifle || bFalloff) ? 2 : 1;
    PresentationMount = INDEX_NONE;
    for (int Mount = 0; Mount < static_cast<int>(TimberWolf::Hardpoints.size()); ++Mount)
    {
        const auto* Fitted = Rack.GetLoadout().WeaponAt(Mount);
        if (Fitted && Armory::SameId(Fitted->Id, Item) && Rack.Groups.Has(Mount, Group)) { PresentationMount = Mount; break; }
    }
    if (PresentationMount == INDEX_NONE)
    {
        Check(false, TEXT("requested presentation weapon is fitted to the selected group"));
        SaveAudioPreview();
        return;
    }
    if (PresentationTake == TEXT("Charge"))
    {
        After(.35f, &FRangeSmokeCheck::FilmPresentationCharge);
        return;
    }
    const bool Beam = PresentationTake == TEXT("Pulse") || PresentationTake == TEXT("Falloff");
    const bool Armor = PresentationTake.EndsWith(TEXT("Armor"));
    Target.AddActorWorldOffset(FVector(0.,0.,-40000.));
    const FVector Eye = Pilot.GetSightOrigin();
    const double Reach = TimberWolf::Weapons[static_cast<int32>(*Pilot.GetArsenal().MountedWeapon(PresentationMount))].MaxMeters * 100.;
    double Best = -1.e9;
    for (int32 Yaw = -180; Yaw < 180; Yaw += 4)
    {
        const FVector Ray = FRotator(Beam ? 11. : Pilot.GetSightDirection().Rotation().Pitch,Yaw,0.).Vector();
        const auto Hit = Range.TraceRange(Eye, Eye + Ray * Reach, &Pilot);
        const double Distance = FVector::Distance(Eye, Hit.Point);
        if (!Beam && (!Hit.bWorld || Distance < (Armor ? 29000. : 17500.) || Distance > 96000.)) continue;
        const double Score = Beam ? Distance : -FMath::Abs(Distance - 49000.);
        if (Score > Best) { Best=Score; PresentationHeading=Ray; }
    }
    if (Best == -1.e9) { Check(false, TEXT("Canyon offers an unobstructed presentation lane")); SaveAudioPreview(); return; }
    Pilot.SetActorRotation(FRotator(0.,PresentationHeading.Rotation().Yaw,0.));
    PresentationDeadline = Rack.Time + 4.;
    After(.40f,&FRangeSmokeCheck::PreparePresentationCamera);
}

void PreparePresentationCamera()
{
    const bool Beam = PresentationTake == TEXT("Pulse") || PresentationTake == TEXT("Falloff");
    const bool Armor = PresentationTake.EndsWith(TEXT("Armor"));
    if (Beam && FMath::Abs(PresentationHeading.Rotation().Pitch - Pilot.GetSightDirection().Rotation().Pitch) > .22 &&
        Pilot.GetArsenal().Time < PresentationDeadline)
    {
        AimPilot(Pilot.GetSightOrigin() + PresentationHeading * 100000.);
        After(.04f, &FRangeSmokeCheck::PreparePresentationCamera);
        return;
    }
    const auto Region = TimberWolf::Hardpoints[PresentationMount].Region;
    const bool FreeArm = !Pilot.IsArmLocked() && (Region == ERegion::LeftArm || Region == ERegion::RightArm);
    const FVector Ray = FreeArm ? Pilot.GetWeaponAimDirection() : Pilot.GetSightDirection();
    PresentationStart = Pilot.GetMuzzleLocation(PresentationMount);
    const auto& Spec = TimberWolf::Weapons[static_cast<int32>(*Pilot.GetArsenal().MountedWeapon(PresentationMount))];
    const auto Sight = Pilot.GetAimContact(Range, FreeArm);
    if (Armor && PresentationStep == 0)
    {
        // Keep armor motion identical across the clear, contact and cooling photographs.
        Target.SetActorTickEnabled(false);
        // Sight may clear the ridge while the fitted forearm still strikes it. Leave space for both paths.
        const FVector OpenAxis = Sight.DirectionFrom(PresentationStart,Ray);
        const auto FirstCover = Range.TraceRange(PresentationStart,PresentationStart+OpenAxis*Spec.MaxMeters*100.,&Pilot);
        const double ClearRange = FMath::Min(FVector::Distance(Pilot.GetSightOrigin(), Sight.Point),
                                              FVector::Distance(PresentationStart, FirstCover.Point));
        bool Visible = false;
        for (double Desired : {25500., 20000., 15500., 12500., 10500.})
        {
            const double Distance = FMath::Min(Desired, ClearRange - 900.);
            if (Distance < 9700.) continue;
            const FVector Goal = Pilot.GetSightOrigin() + Ray * Distance;
            Target.AddActorWorldOffset(Goal - Target.GetRegionCenter(ERegion::Hull));
            const auto CheckSight = Pilot.GetAimContact(Range, FreeArm);
            const auto MuzzleDirection = CheckSight.DirectionFrom(PresentationStart,Ray);
            const auto CheckBarrel = Range.TraceRange(PresentationStart, PresentationStart + MuzzleDirection*Spec.MaxMeters*100., &Pilot);
            UE_LOG(LogTemp,Display,TEXT("FX target placement | %.1fm | sight %s | barrel %s | center %s | goal %s"),
                Distance*.01, *GetNameSafe(CheckSight.Walker), *GetNameSafe(CheckBarrel.Walker),
                *Target.GetRegionCenter(ERegion::Hull).ToCompactString(), *Goal.ToCompactString());
            if (CheckSight.Walker == &Target && CheckBarrel.Walker == &Target) { Visible = true; break; }
        }
        Check(Visible, TEXT("the optical sight and the live barrel both reach the armor target"));
        ++PresentationStep;
        After(.10f,&FRangeSmokeCheck::PreparePresentationCamera);
        return;
    }
    const FVector Axis = Sight.DirectionFrom(PresentationStart,Ray);
    const auto Hit = Range.TraceRange(PresentationStart,PresentationStart + Axis * Spec.MaxMeters*100.,&Pilot);
    PresentationPoint = Hit.Point;
    PresentationNormal = Hit.Normal.GetSafeNormal(UE_SMALL_NUMBER,-Axis);
    PresentationSide = FVector::CrossProduct(FVector::UpVector,Axis).GetSafeNormal();
    PresentationHealth=TargetHealth();
    UE_LOG(LogTemp,Display,TEXT("FX lane | %s | %s | length %.2fm | optimal %.2f | max %.2f | surface %s"),
        *PresentationTake, *GetNameSafe(Hit.Walker), .01*FVector::Distance(PresentationStart,Hit.Point), Spec.OptimalMeters,Spec.MaxMeters,*GetNameSafe(Hit.Surface));
    if (Beam)
    {
        const FVector Mid = .5*(PresentationStart+PresentationPoint);
        const double Span=FVector::Distance(PresentationStart,PresentationPoint);
        AimCamera(Mid + PresentationSide*.52*Span + FVector::UpVector*.40*Span, Mid, 82.f);
        Check(Span >= Spec.MaxMeters*85.,TEXT("third-person beam capture spans the fitted range falloff"));
    }
    else
    {
        Check(Armor ? Hit.Walker == &Target : Hit.bWorld,TEXT("trigger has the requested physical contact"));
        PresentationContactEye = PresentationPoint + PresentationNormal*1080. + PresentationSide*325. + FVector::UpVector*200.;
        if (Armor)
        {
            // The struck plate is visible from the incoming ray. Allow an oblique view only when the same plate stays visible.
            PresentationContactEye = PresentationPoint - Axis*1150.;
            for (double Side : { .32, -.32, .14, -.14 })
            {
                const FVector Eye = PresentationPoint + 1150.*(-Axis + Side*PresentationSide + .10*FVector::UpVector);
                const auto ViewHit = Range.TraceRange(Eye, PresentationPoint + (PresentationPoint-Eye).GetSafeNormal()*25., &Pilot);
                if (ViewHit.Walker == Hit.Walker && FVector::Distance(ViewHit.Point,PresentationPoint) < 18.)
                { PresentationContactEye=Eye;break; }
            }
        }
        AimCamera(PresentationContactEye,PresentationPoint,55.f);
    }
    PresentationStep=0;
    After(.23f,Beam ? &FRangeSmokeCheck::FilmPresentationBeam : &FRangeSmokeCheck::FilmPresentationBolt);
}

void PresentationProbe(const TCHAR* Name, FVector Point)
{
    FVector2D Pixel;
    if (Controller.ProjectWorldLocationToScreen(Point,Pixel,true))
        UE_LOG(LogTemp,Display,TEXT("FX pixel | %s | %s | %.2f %.2f"),*PresentationTake,Name,Pixel.X,Pixel.Y);
}

void FilmPresentationBeam()
{
    const bool Pulse = PresentationTake == TEXT("Pulse");
    const int32 Mount=PresentationMount;
    const auto& Rack=Pilot.GetArsenal();
    if (PresentationStep == 0)
    {
        Capture(TEXT("Beam-Before.png"));
        PresentationStep=1;
        After(.14f,&FRangeSmokeCheck::FilmPresentationBeam); return;
    }
    if (PresentationStep == 1)
    {
        Tap(Pulse ? EKeys::Four : EKeys::Two);
        PresentationStep=2;
        PresentationDeadline=Rack.Time+2.;
    }
    static constexpr double Samples[] = {.045,.165,.285,.405,.525};
    static const TCHAR* Names[] = {TEXT("Beam-Peak1.png"),TEXT("Beam-Trough1.png"),TEXT("Beam-Peak2.png"),TEXT("Beam-Trough2.png"),TEXT("Beam-Peak3.png")};
    const auto& Cycle=Rack.Cycles[Mount];
    const auto Weapon=Rack.MountedWeapon(Mount);
    const double Burn=TimberWolf::Weapons[static_cast<int32>(*Weapon)].Burn;
    const double Age=Burn-Cycle.BurnLeft;
    const int32 Index=PresentationStep-2;
    if (Cycle.BurnLeft>0. && Age+.00001 >= Samples[Index]*Burn/.6)
    {
        FVector Begin,End;
        Check(Pilot.GetActiveBeamSegment(Mount,Begin,End),TEXT("beam sampled during an actual fitted burn"));
        PresentationProbe(*FString::Printf(TEXT("Near%d"),Index), FMath::Lerp(Begin,End,.22));
        PresentationProbe(*FString::Printf(TEXT("Optimal%d"),Index), FMath::Lerp(Begin,End,.50));
        PresentationProbe(*FString::Printf(TEXT("Far%d"),Index), FMath::Lerp(Begin,End,.92));
        UE_LOG(LogTemp,Display,TEXT("FX beam | %s | sample %d | age %.3f | burn %.3f | length %.1fm"),*PresentationTake,Index,Age,Burn,.01*FVector::Distance(Begin,End));
        Capture(Names[Index]);
        if (!Pulse || ++PresentationStep==7) {After(.35f,&FRangeSmokeCheck::SaveAudioPreview); return;}
    }
    if (Rack.Time>PresentationDeadline) {Check(false,TEXT("beam emitted within the trigger window"));SaveAudioPreview();return;}
    After(.007f,&FRangeSmokeCheck::FilmPresentationBeam);
}

void FilmPresentationBolt()
{
    const bool bGaussShot = PresentationTake.StartsWith(TEXT("Gauss"));
    const FVector Axis=(PresentationPoint-PresentationStart).GetSafeNormal();
    const auto& Rack=Pilot.GetArsenal();
    switch (PresentationStep++)
    {
    case 0:
        Capture(TEXT("Contact-Before.png"));
        PresentationProbe(TEXT("Contact"),PresentationPoint);
        After(.10f,&FRangeSmokeCheck::FilmPresentationBolt); return;
    case 1:
    {
        const double Distance = FVector::Distance(PresentationStart, PresentationPoint);
        const FVector Focus=PresentationStart+Axis*Distance*.45;
        // The canyon has foreground spires on either side. The camera must see the bolt, just as the pilot must have a firing path.
        FCollisionQueryParams Visibility(SCENE_QUERY_STAT(ShowcaseBoltVisibility), true, &Pilot);
        bool Open = false;
        for (double Above : {.28,.5,.75})
        {
            for (double Side : {-.34,.34,0.})
            {
                const FVector CameraEye=Focus+Distance*(Side*PresentationSide+Above*FVector::UpVector);
                Open=true;
                for (double Fraction : {.23,.42,.61})
                    if (Range.GetWorld()->LineTraceTestByChannel(CameraEye,PresentationStart+Axis*Distance*Fraction,ECC_Visibility,Visibility)) {Open=false;break;}
                if (Open) {AimCamera(CameraEye,Focus,77.f);break;}
            }
            if (Open) break;
        }
        Check(Open,TEXT("the flight camera has clear sight to the ballistic span"));
        After(.17f,&FRangeSmokeCheck::FilmPresentationBolt); return;
    }
    case 2:
        Capture(TEXT("Flight-Before.png"));
        if (bGaussShot) Input(EKeys::Two,IE_Pressed,1.f);
        After(bGaussShot ? .92f : .16f,&FRangeSmokeCheck::FilmPresentationBolt); return;
    case 3:
        PresentationTime=Range.GetWorld()->GetTimeSeconds();
        if (bGaussShot) Input(EKeys::Two,IE_Released,0.f); else Tap(EKeys::One);
        {
            const auto& Def=TimberWolf::WeaponDefinition(*Rack.MountedWeapon(PresentationMount));
            const double Transit=FVector::Distance(PresentationStart,PresentationPoint)*.01/Def.Projectile.MetersPerSecond;
            After(static_cast<float>(FMath::Clamp(.35*Transit,.014,.065)),&FRangeSmokeCheck::FilmPresentationBolt); return;
        }
    case 4:
    {
        const auto& Def=TimberWolf::WeaponDefinition(*Rack.MountedWeapon(PresentationMount));
        const double Age=Rack.Time-Rack.Cycles[PresentationMount].LastStart;
        PresentationProbe(TEXT("Flight"),PresentationStart+Axis*(Age*Def.Projectile.MetersPerSecond*100.));
        const auto* Batch = FindObject<UInstancedStaticMeshComponent>(&Pilot,TEXT("WeaponFlightGlowAndSmoke"));
        bool bHead=false;
        if (Batch) for (int32 Instance=0; Instance<Batch->GetInstanceCount(); ++Instance)
        {
            const int32 ProfileSlot=Instance*Batch->NumCustomDataFloats+4;
            if (!Batch->PerInstanceSMCustomData.IsValidIndex(ProfileSlot) || Batch->PerInstanceSMCustomData[ProfileSlot]!=(bGaussShot ? 4.f : 3.f)) continue;
            FTransform Pose;
            if (Batch->GetInstanceTransform(Instance,Pose,true)) {PresentationProbe(TEXT("RenderedHead"),Pose.GetLocation());bHead=true;break;}
        }
        Check(bHead,TEXT("distinct projectile head is in the live render batch before arrival"));
        Capture(TEXT("Flight.png"));
        After(.008f,&FRangeSmokeCheck::FilmPresentationBolt); return;
    }
    case 5:
        AimCamera(PresentationContactEye,PresentationPoint,55.f);
        PresentationDeadline=Rack.Time+1.5;
        After(.010f,&FRangeSmokeCheck::FilmPresentationBolt);return;
    case 6:
    {
        const auto& Shot=Pilot.GetLastShot();
        if (Shot.Hardpoint!=PresentationMount || Shot.Time<PresentationTime-.05)
        {
            if (Rack.Time>PresentationDeadline) {Check(false,TEXT("projectile arrived at its contact"));SaveAudioPreview();return;}
            --PresentationStep;After(.008f,&FRangeSmokeCheck::FilmPresentationBolt);return;
        }
        const bool Armor=PresentationTake.EndsWith(TEXT("Armor"));
        const double Delta=PresentationHealth-TargetHealth();
        const auto& Spec=TimberWolf::Weapons[static_cast<int32>(*Rack.MountedWeapon(PresentationMount))];
        const double Meters=.01*FVector::Distance(PresentationStart,Shot.Impact);
        const double Expected=Armor ? Spec.Damage*TimberWolf::DamageFraction(Spec,Meters) : 0.;
        Check(Armor ? Shot.bHitChassis && Shot.Victim.Get()==&Target : Shot.bHitWorld,TEXT("receipt matches the photographed surface"));
        Check(FMath::IsNearlyEqual(Delta,Expected,.02),TEXT("presentation preserves the damage receipt from the installed range curve"));
        PresentationProbe(TEXT("Hit"),Shot.Impact);
        UE_LOG(LogTemp,Display,TEXT("FX receipt | %s | %.3f m | HP loss %.4f expected %.4f | contact age %.3f"),
            *PresentationTake,Meters,Delta,Expected,Range.GetWorld()->GetTimeSeconds()-PresentationTime);
        Capture(TEXT("Contact.png"));After(.16f,&FRangeSmokeCheck::FilmPresentationBolt);return;
    }
    case 7:
        Capture(TEXT("Impact.png"));After(.46f,&FRangeSmokeCheck::FilmPresentationBolt);return;
    default:
        Capture(TEXT("Cooling.png"));After(.26f,&FRangeSmokeCheck::SaveAudioPreview);return;
    }
}

void FilmPresentationCharge()
{
    const auto& Cell=Pilot.GetArsenal().Cycles[PresentationMount];
    switch(PresentationStep++)
    {
    case 0: Capture(TEXT("Charge-Idle.png"));After(.16f,&FRangeSmokeCheck::FilmPresentationCharge);return;
    case 1: Input(EKeys::Two,IE_Pressed,1.f);After(.37f,&FRangeSmokeCheck::FilmPresentationCharge);return;
    case 2: Check(Cell.ChargeStart>=0. && !Cell.bAtFullCharge,TEXT("charging shown during wind-up"));
        Capture(TEXT("Charge-Winding.png"));After(.50f,&FRangeSmokeCheck::FilmPresentationCharge);return;
    case 3: Check(Cell.bAtFullCharge,TEXT("full charge permits release"));
        Capture(TEXT("Charge-Ready.png"));After(2.07f,&FRangeSmokeCheck::FilmPresentationCharge);return;
    default: Check(Cell.ChargeStart<0. && Cell.bWaitForRelease,TEXT("holding past the window vents the charged shot"));
        Capture(TEXT("Charge-Vented.png"));Input(EKeys::Two,IE_Released,0.f);After(.25f,&FRangeSmokeCheck::SaveAudioPreview);return;
    }
}

void PrepareSurfaceStride()
{
    const FString Name=PresentationTake.Mid(4);
    const RangeFootsteps::ESurface Kind=Name==TEXT("Sand") ? RangeFootsteps::ESurface::Sand :
        Name==TEXT("Rock") ? RangeFootsteps::ESurface::Rock : Name==TEXT("Water") ? RangeFootsteps::ESurface::Water : RangeFootsteps::ESurface::Dirt;
    // Centers of actual patches in the 2017 layer survey. Check the triangle on either side of the walking strip.
    const FVector Seed=Kind==RangeFootsteps::ESurface::Sand ? FVector(-44800.,93200.,0.) :
        Kind==RangeFootsteps::ESurface::Rock ? FVector(55200.,71200.,0.) :
        Kind==RangeFootsteps::ESurface::Water ? Range.GetArena()->GetSite(TEXT("Drop_scouting_B_Alpha_3")) : FVector(-13800.,-26800.,0.);
    const auto Ground=[&](FVector P,FVector& At) {
        FHitResult H;
        const bool Found=Range.GetWorld()->LineTraceSingleByChannel(H,P+FVector(0,0,65000),P-FVector(0,0,65000),ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(PresentationSurvey),true,&Pilot));
        At=H.ImpactPoint;return Found && H.ImpactNormal.Z>.76;
    };
    int32 Best=-1;
    for (int32 DX=-4; DX<=4 && Best<8; ++DX)
        for(int32 DY=-4; DY<=4 && Best<8; ++DY)
        {
            FVector Floor;
            if (!Ground(Seed+FVector(DX*600,DY*600,0),Floor)) continue;
            FName Material;
            if (RangeFootsteps::AtSole(Pilot,Floor,Material)!=Kind) continue;
            for(int32 Angle=0;Angle<360 && Best<8;Angle+=45)
            {
                const FVector Dir=FRotator(0,Angle,0).Vector(),Side=FVector::CrossProduct(FVector::UpVector,Dir);
                int32 Match=0;
                for(int32 D=0; D<4; ++D) for(int32 L : {-1,1})
                {
                    FVector Sample;
                    if (Ground(Floor+Dir*(D*530.)+Side*(L*285.),Sample) && RangeFootsteps::AtSole(Pilot,Sample,Material)==Kind) ++Match;
                }
                if (Match>Best) {Best=Match;PresentationStart=Floor;PresentationHeading=Dir;}
            }
        }
    UE_LOG(LogTemp,Display,TEXT("FX stride | %s | %d/8 probes | %s | heading %.1f"),*Name,Best,*PresentationStart.ToCompactString(),PresentationHeading.Rotation().Yaw);
    if(Best<4) {Check(false,TEXT("a real walkable patch of requested material exists"));SaveAudioPreview();return;}
    PresentationStart.Z+=Pilot.ActualHalfHeight()+125.;
    Pilot.SetActorLocationAndRotation(PresentationStart,PresentationHeading.Rotation(),false,nullptr,ETeleportType::TeleportPhysics);
    After(1.15f,&FRangeSmokeCheck::FilmSurfaceStride);
}

void FilmSurfaceStride()
{
    switch(PresentationStep++)
    {
    case 0: case 3:
        PresentationFootCount=Pilot.GetChassisMesh()->GetFootfallSoundCount();
        Input(EKeys::W,IE_Pressed,1.f);After(3.1f,&FRangeSmokeCheck::FilmSurfaceStride);return;
    case 1: case 4:
        Input(EKeys::W,IE_Released,0.f);
        UE_LOG(LogTemp,Display,TEXT("FX walk | %s | position %s | throttle %.2f | speed %.1f | grounded %d | contacts %d"),
            *PresentationTake,*Pilot.GetActorLocation().ToCompactString(),Pilot.GetThrottle(),Pilot.GetSpeed(),
            Pilot.GetSystems().bGrounded,Pilot.GetChassisMesh()->GetFootfallSoundCount()-PresentationFootCount);
        Check(Pilot.GetChassisMesh()->GetFootfallSoundCount()>=PresentationFootCount+3,TEXT("stride emitted multiple actual foot contacts"));
        Capture(PresentationStep==2 ? TEXT("Stride-Cockpit.png") : TEXT("Stride-Exterior.png"));
        Tap(EKeys::X);After(1.65f,&FRangeSmokeCheck::FilmSurfaceStride);return;
    case 2: Tap(EKeys::F3);
        Pilot.SetActorLocationAndRotation(PresentationStart,PresentationHeading.Rotation(),false,nullptr,ETeleportType::TeleportPhysics);
        After(1.15f,&FRangeSmokeCheck::FilmSurfaceStride);return;
    default: After(.22f,&FRangeSmokeCheck::SaveAudioPreview);return;
    }
}
