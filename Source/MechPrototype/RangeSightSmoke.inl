// The flank fixture recreates a 52 m pelvis shot at 2x. All shots use the gameplay input bindings.
namespace { constexpr int32 SightBeforeFrame = 24; }

void FRangeSmokeCheck::StartSightSmoke()
{
    Check(CheckCockpitOptic(Controller, Pilot, 1.f, true), TEXT("the unzoomed live sight projects the configured vertical field at this aspect"));
    CheckOpticalDepth();
    bFilmFrames = FParse::Param(FCommandLine::Get(), TEXT("RangeSightFrames"));
    auto* Flank = Range.GetFlankTarget();
    if (!Flank)
    {
        UE_LOG(LogTemp, Error, TEXT("Range sight smoke requires the flank target"));
        FPlatformMisc::RequestExitWithStatus(false, 1);
        return;
    }
    Tap(EKeys::F2);
    Flank->SetActorLocationAndRotation(Pilot.GetActorLocation() + Pilot.GetActorForwardVector()*5200.,
        FRotator(0, 161, 0), false, nullptr, ETeleportType::TeleportPhysics);
    if (!Pilot.IsArmLocked()) Tap(EKeys::G);
    Tap(EKeys::Nine);
    const auto Sample = FTimerDelegate::CreateSPLambda(AsShared(), [this, Flank, ScanWaitStart = -1., SettleStart = -1.]() mutable
    {
        if (SightFrame == SightBeforeFrame)
        {
            const double Now = Range.GetWorld()->GetTimeSeconds();
            if (ScanWaitStart < 0.) ScanWaitStart = Now;
            const bool Visible = Pilot.IsSensorContact(Flank);
            const double Scan = Pilot.GetTargetScanFraction();
            if (Pilot.GetSelectedContact() != Flank || !Visible || Scan < 1. || Pilot.GetReadoutIntro() < 1.f)
            {
                // Hold the input and camera sequence while world ticks continue acquiring the 52 m contact.
                if (Now - ScanWaitStart < 3.) return;
                UE_LOG(LogTemp, Error, TEXT("Range sights FAILED | flank acquisition timed out after %.2f game seconds | selected %s | visible %d | scan %.3f"),
                    Now - ScanWaitStart, *GetNameSafe(Pilot.GetSelectedContact()), Visible, Scan);
                Range.GetWorldTimerManager().ClearTimer(Timer);
                FPlatformMisc::RequestExitWithStatus(false, 1);
                return;
            }
            UE_LOG(LogTemp, Display, TEXT("Sight capture | flank scan complete after waiting %.2f game seconds"), Now - ScanWaitStart);
        }
        // Keep both plates in the same frame until the last of the three hit pulses has settled.
        if (SightFrame == 81)
        {
            const double Now = Range.GetWorld()->GetTimeSeconds();
            if (SettleStart < 0.) SettleStart = Now;
            if (Now - SettleStart < 1.6) return;
        }
        SampleSights();
    });
    Range.GetWorldTimerManager().SetTimer(Timer, Sample, 1.f/30.f, true);
}

void FRangeSmokeCheck::CheckOpticalDepth()
{
    const FVector Eye(0, 0, 160000);
    const FVector Axis = FRotator(-12., 22., 0.).Vector();
    const FQuat Rotation = Axis.Rotation().Quaternion();
    auto* Plate = NewObject<UBoxComponent>(&Range);
    Plate->SetBoxExtent(FVector(2,450,450));
    Plate->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Plate->SetCollisionResponseToAllChannels(ECR_Ignore);
    Plate->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Plate->RegisterComponent();
    for (double Depth : {800., 5200., 30000., 220000.})
    {
        Plate->SetWorldLocationAndRotation(Eye + Axis*(Depth+2.), Rotation);
        const auto Aim = Range.TraceRange(Eye, Eye + Axis*Pilot.GetSightRange(), &Pilot);
        Check(Aim.Surface == Plate && Aim.Point.Equals(Eye + Axis*Depth, .3), TEXT("optical trace measures the aimed surface depth"));
        for (double Side : {-175., 175.})
        {
            const FVector Muzzle = Eye + Rotation.RotateVector(FVector(30,Side,-180));
            const auto Full = Range.TraceBeam(Muzzle, Axis, Depth+1000., Aim, &Pilot);
            const double MaxReach = .65 * Depth;
            const auto Short = Range.TraceBeam(Muzzle, Axis, MaxReach, Aim, &Pilot);
            Check(Full.Surface == Plate && Full.Point.Equals(Aim.Point, .35),
                TEXT("separated barrels converge on the same elevated or depressed surface at its actual range"));
            Check(!Short.HasSurface() && Short.Point.Equals(Muzzle + (Aim.Point-Muzzle).GetSafeNormal()*MaxReach, .1),
                TEXT("a short-range gun follows the same convergence line and stops at its own maximum range"));
        }
    }
    Plate->DestroyComponent();
    const auto Sky = Range.TraceRange(Eye, Eye + Axis*Pilot.GetSightRange(), &Pilot);
    const FVector Muzzle = Eye + FVector(20,175,-180);
    const auto Empty = Range.TraceBeam(Muzzle, Axis, 75000., Sky, &Pilot);
    Check(!Sky.HasSurface() && !Empty.HasSurface() && Empty.Point.Equals(Muzzle + Axis*75000., .1),
        TEXT("a clear sky sightline leaves both muzzle rays parallel"));
}

void FRangeSmokeCheck::CheckConvergedBeams(const FRangeContact& Aim)
{
    FVector2D Reticle;
    if (!Aim.HasSurface() || !Controller.ProjectWorldLocationToScreen(Aim.Point, Reticle, true)) return;
    for (int32 Index = 0; Index < 4; ++Index)
    {
        FVector Start, End;
        if (!Pilot.GetActiveBeamSegment(Index, Start, End)) continue;
        FVector2D Tip;
        if (!Controller.ProjectWorldLocationToScreen(End, Tip, true)) continue;
        const double Error = FVector2D::Distance(Reticle, Tip);
        LargestBeamError = FMath::Max(LargestBeamError, Error);
        if (Error < 1. && End.Equals(Aim.Point, .75) && Start.Equals(Pilot.GetMuzzleLocation(Index), .25))
            ConvergedMounts |= 1u << Index;
        ++MeasuredBeams;
    }
}

void FRangeSmokeCheck::SampleSights()
{
    auto& Flank = *Range.GetFlankTarget();
    const int32 N = SightFrame++;
    const FVector Pelvis = Flank.GetChassisMesh()->GetSocketLocation(TEXT("Pelvis"));
    if (N < 84 || (N > 116 && N < 165))
    {
        const auto Desired = (Pelvis - Pilot.GetSightOrigin()).Rotation();
        const auto Current = Pilot.GetSightDirection().Rotation();
        Input(EKeys::MouseX, IE_Axis, FMath::Clamp(FMath::FindDeltaAngleDegrees(Current.Yaw, Desired.Yaw)*32., -96., 96.));
        Input(EKeys::MouseY, IE_Axis, FMath::Clamp((Desired.Pitch - Current.Pitch)*32., -96., 96.));
    }
    if (N == 17) Tap(EKeys::R);
    const auto Aim = Pilot.GetAimContact(Range, true);
    const double Now = Range.GetWorld()->GetTimeSeconds();
    if (N == SightBeforeFrame)
    {
        Check(CheckCockpitOptic(Controller, Pilot, 2.f, true), TEXT("2x doubles the projected landmark offsets at this aspect"));
        Check(Pilot.GetZoom() == 2.f && Pilot.GetSelectedContact() == &Flank && Aim.Walker == &Flank &&
            Aim.Region == ERegion::Hull && Aim.Bone == TEXT("Pelvis"),
            TEXT("the 2x optical reticle sees the posed pelvis of the 52 m flank contact"));
        Check(Pilot.GetGroupReadiness(1).Ready == 2 && Pilot.GetGroupReadiness(6).Assigned == 0,
            TEXT("the group pips distinguish two ready arm lasers and an empty group"));
        Capture(TEXT("Sight-Before.png"));
    }
    if (N == 29) { Tap(EKeys::One); Tap(EKeys::Two); }
    if (N >= 32 && N <= 57)
    {
        CheckConvergedBeams(Aim);
        const auto Front = Flank.GetSectionHitFlash(ERegion::Hull, false, Now);
        if (!bSawHitFlash && Pilot.GetHitConfirmation(true) > .8f && Front.Armor > .82f)
        {
            const auto Rear = Flank.GetSectionHitFlash(ERegion::Hull, true, Now);
            Check(Front.Structure == 0.f && Rear.Armor == 0.f && Rear.Structure == 0.f,
                TEXT("a front armor burn highlights only the struck layer and facing"));
            Check(Pilot.GetGroupReadiness(1).Ready == 0 && Pilot.GetGroupReadiness(2).Ready == 0 &&
                Pilot.GetGroupReadiness(3).Ready == 1, TEXT("each group pip follows the mounts actually fired"));
            bSawHitFlash = true;
            Capture(TEXT("Sight-Hit.png"));
        }
    }
    if (N == 81)
    {
        Check(MeasuredBeams >= 75 && ConvergedMounts == 0x0f && LargestBeamError < 1.,
            TEXT("all four live laser endpoints stay within one rendered pixel of the optical reticle"));
        Check(bSawHitFlash && Pilot.GetHitConfirmation(true) == 0.f &&
            Flank.GetSectionHitFlash(ERegion::Hull, false, Now).Armor == 0.f,
            TEXT("the red confirmation clears and the enemy plate animation finishes after its three pulses"));
        Capture(TEXT("Sight-Settled.png"));
    }
    if (N == 87) { Tap(EKeys::G); MouseDrag(.23f, 18000.f); }
    if (N == 92)
    {
        FVector2D Arm = FVector2D::ZeroVector, Torso = FVector2D::ZeroVector;
        const auto TorsoHit = Pilot.GetAimContact(Range, false);
        const bool bVisible = Controller.ProjectWorldLocationToScreen(Aim.Point, Arm, true) &&
            Controller.ProjectWorldLocationToScreen(TorsoHit.Point, Torso, true);
        Check(!Pilot.IsArmLocked() && bVisible && Arm.X - Torso.X > 35.,
            TEXT("unlocking separates the inner arm reticle from the torso group indicators"));
        UE_LOG(LogTemp, Display, TEXT("Sight layout | arm %.2f %.2f torso %.2f %.2f"), Arm.X, Arm.Y, Torso.X, Torso.Y);
        Capture(TEXT("Sight-FreeArm.png"));
    }
    if (N == 99) { Input(EKeys::Four, IE_Pressed, 1.f); }
    if (N == 107)
    {
        Input(EKeys::Four, IE_Released, 0.f);
        Check(Pilot.GetHitConfirmation(false) == 0.f && Pilot.GetHitConfirmation(true) == 0.f,
            TEXT("rounds away from the hostile produce no red hit confirmation"));
    }
    if (N == 115) { Tap(EKeys::G); Tap(EKeys::C); Tap(EKeys::F6); }
    if (N == 150) { Tap(EKeys::F3); Tap(EKeys::One); }
    if (N == 158)
    {
        const int32 Before = MeasuredBeams;
        CheckConvergedBeams(Aim);
        Check(Pilot.GetSystems().bThirdPerson && MeasuredBeams == Before+2 && LargestBeamError < 1.,
            TEXT("chase view projects both beam tips onto the same reticle depth"));
        Capture(TEXT("Sight-Chase.png"));
    }
    if (bFilmFrames && N < 165) Capture(*FString::Printf(TEXT("Frame-%04d.png"), N));
    if (N == 166) { Tap(EKeys::F3); Tap(EKeys::G); }
    if (N == 170) MouseDrag(.29f, 28000.f, 28000.f);
    // The free arms move at their rate from the first frame. The torso eases up to its own behind them, so the
    // window opens once it is there and closes before the arms reach the end of their arc ahead of it.
    if (N == 173)
    {
        RateStartTime = Now;
        RateStartTorso = Pilot.GetSightDirection().Rotation();
        RateStartArm = Pilot.GetWeaponAimDirection().Rotation();
    }
    if (N == 176)
    {
        const double Dt = Now - RateStartTime;
        const auto Torso = (Pilot.GetSightDirection().Rotation() - RateStartTorso).GetNormalized();
        const auto Arm = (Pilot.GetWeaponAimDirection().Rotation() - RateStartArm).GetNormalized();
        UE_LOG(LogTemp, Display, TEXT("Classic actuator rates | torso yaw %.2f pitch %.2f | arm yaw %.2f pitch %.2f deg/s"),
            Torso.Yaw/Dt, Torso.Pitch/Dt, Arm.Yaw/Dt, Arm.Pitch/Dt);
        Check(FMath::IsNearlyEqual(Torso.Yaw/Dt, double(TimberWolf::YawAxis.TorsoRate), .75) &&
            FMath::IsNearlyEqual(Torso.Pitch/Dt, double(TimberWolf::PitchAxis.TorsoRate), .75) &&
            FMath::IsNearlyEqual(Arm.Yaw/Dt, double(TimberWolf::YawAxis.ArmRate), .75) &&
            FMath::IsNearlyEqual(Arm.Pitch/Dt, double(TimberWolf::PitchAxis.ArmRate), .75),
            TEXT("a saturated diagonal mouse drag reaches each installed yaw and pitch rate in the running game"));
    }
    if (N == 181)
    {
        Range.GetWorldTimerManager().ClearTimer(Timer);
        UE_LOG(LogTemp, Display, TEXT("Range sights %s | %d projected beam samples, maximum error %.4f pixels | %s"),
            bPassed ? TEXT("PASSED") : TEXT("FAILED"), MeasuredBeams, LargestBeamError, *Range.GetBuildLabel());
        FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
    }
}
