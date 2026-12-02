// -RangeSmoke -RangeCockpitControls. Optional -RangeControlFrames and -RangeShots record the actual pilot viewport.
void FRangeControlSmoke::ScriptCockpitControls()
{
    const auto Part = [](ARangeWalker& Walker, const TCHAR* Name)
        { return Cast<UStaticMeshComponent>(Walker.GetDefaultSubobjectByName(Name)); };
    auto* Shell = Part(Pilot, TEXT("NativePilotInterior"));
    auto* Stick = Part(Pilot, TEXT("NativePilotStick"));
    auto* Lever = Part(Pilot, TEXT("NativePilotThrottle"));
    auto* Seat = Cast<UCameraComponent>(Pilot.GetDefaultSubobjectByName(TEXT("CockpitCamera")));
    if (!Shell || !Stick || !Lever || !Seat)
    {
        Expect(TEXT("the pilot has the measured seat and both moving control components"), [] { return false; });
        return;
    }
    const auto Neutral = [](const USceneComponent& Component)
    {
        return Component.GetRelativeLocation().IsNearlyZero(.15) &&
            Component.GetRelativeRotation().IsNearlyZero(.2);
    };
    const auto Visible = [Stick, Lever] { return Stick->IsVisible() && Lever->IsVisible(); };
    FString Frames;
    FParse::Value(FCommandLine::Get(), TEXT("RangeControlFrames="), Frames);
    if (!Frames.IsEmpty()) IFileManager::Get().MakeDirectory(*Frames, true);
    const auto Take = [this, Frames](const TCHAR* Clip, int32 Count, TFunction<void()> Control = {})
    {
        for (int32 Index = 0; Index < Count; ++Index)
        {
            Do([Frames, Clip, Index, Control]
            {
                if (Control) Control();
                if (!Frames.IsEmpty()) FScreenshotRequest::RequestScreenshot(
                    Frames / FString::Printf(TEXT("%s-%03d.png"), Clip, Index), false, false);
            });
        }
    };
    const auto InSeat = [this]
    {
        return Controller.GetViewTarget() == &Pilot && !Pilot.GetSystems().bThirdPerson && !Pilot.IsFreeLooking() &&
            Camera().Equals(Pilot.GetSightOrigin(), 1.);
    };
    Tap(EKeys::X);
    Tap(EKeys::Zero);
    Expect(TEXT("all 26,654 original triangles belong to the shell, stick and throttle at their donor sockets"), [this, Shell, Stick, Lever, Part]
    {
        const auto* OtherStick = Part(Target, TEXT("NativePilotStick"));
        const auto* OtherLever = Part(Target, TEXT("NativePilotThrottle"));
        return !Pilot.IsDragonSlayer() && Shell->GetStaticMesh() && Shell->GetStaticMesh()->GetNumTriangles(0) == 26095 &&
            Stick->GetStaticMesh() && Stick->GetStaticMesh()->GetNumTriangles(0) == 424 &&
            Lever->GetStaticMesh() && Lever->GetStaticMesh()->GetNumTriangles(0) == 135 &&
            Stick->GetAttachParent() == Shell && Stick->GetAttachSocketName() == TEXT("Control_Joystick") &&
            Lever->GetAttachParent() == Shell && Lever->GetAttachSocketName() == TEXT("Control_Throttle") &&
            OtherStick && !OtherStick->IsVisible() && OtherLever && !OtherLever->IsVisible();
    }, 3.f);
    Expect(TEXT("at rest both controls occupy their neutral sockets and the camera is at the configured eye"),
        [this, InSeat, Visible, Neutral, Stick, Lever]
            { return InSeat() && Visible() && Neutral(*Stick) && Neutral(*Lever) && Pilot.GetThrottle() == 0.f; }, 3.f);
    Capture(TEXT("Controls-Pilot.png"));
    Take(TEXT("01-seat"), 18);

    const auto ViewLead = [this]
    {
        return (Controller.PlayerCameraManager->GetCameraRotation() - Pilot.GetSightDirection().Rotation()).GetNormalized();
    };
    const auto Sweep = [this](float Counts)
    {
        return [this, Counts]
        {
            Input(EKeys::MouseX, IE_Axis, Counts);
            Input(EKeys::MouseY, IE_Axis, Counts);
        };
    };
    Take(TEXT("01b-turn-locked"), 11, Sweep(90.f));
    Expect(TEXT("the seated camera leads a right turn in yaw and pitch while locked sights stay aligned"),
        [this, InSeat, ViewLead]
    {
        const FRotator Lead = ViewLead();
        if (!InSeat() || !Pilot.IsArmLocked() || Lead.Yaw < .25 || Lead.Yaw > .72 || Lead.Pitch < .15 || Lead.Pitch > .47 ||
            !Pilot.GetFiringSightDirection(true).Equals(Pilot.GetFiringSightDirection(false), 1.e-5)) return false;
        UE_LOG(LogTemp, Display, TEXT("Cockpit turn | locked right | view lead yaw %.3f pitch %.3f degrees"), Lead.Yaw, Lead.Pitch);
        return true;
    });
    ExpectMotion(TEXT("the camera returns to the sight after the turn"), [ViewLead] { return ViewLead().IsNearlyZero(.02); }, 1.5f);
    Tap(EKeys::G);
    Take(TEXT("01c-turn-free-arms"), 11, Sweep(-90.f));
    Expect(TEXT("during a left turn the camera leads the canopy and the unlocked arms lead the camera"),
        [this, InSeat, ViewLead]
    {
        const FRotator Lead = ViewLead();
        const double ArmLead = FMath::FindDeltaAngleDegrees(Controller.PlayerCameraManager->GetCameraRotation().Yaw,
            Pilot.GetWeaponAimDirection().Rotation().Yaw);
        if (!InSeat() || Pilot.IsArmLocked() || Lead.Yaw > -.25 || Lead.Yaw < -.72 || ArmLead > -.2) return false;
        UE_LOG(LogTemp, Display, TEXT("Cockpit turn | unlocked left | view lead yaw %.3f, arm lead over camera %.3f degrees"), Lead.Yaw, ArmLead);
        return true;
    });
    ExpectMotion(TEXT("the camera settles with the torso as the arms finish catching up"),
        [this, ViewLead] { return ViewLead().IsNearlyZero(.02) && Pilot.GetSightDirection().Equals(Pilot.GetWeaponAimDirection(), .005); }, 2.f);
    Tap(EKeys::G);

    // Hold the actual head-look binding while moving the throttle. Looking down alone must leave the stick neutral.
    Press(EKeys::LeftControl);
    Do([this] { Input(EKeys::MouseY, IE_Axis, -1700.f); Input(EKeys::MouseX, IE_Axis, -2400.f); });
    Expect(TEXT("looking down from the pilot eye does not steer the stick"), [this, Neutral, Stick]
        { return Pilot.IsFreeLooking() && Controller.PlayerCameraManager->GetCameraRotation().Pitch < -25.f && Neutral(*Stick); });
    Take(TEXT("02-throttle-idle"), 12);
    Tap(EKeys::NumPadZero);
    Take(TEXT("03-throttle-forward"), 20);
    Expect(TEXT("full commanded throttle moves the lever along its source travel"), [this, Lever]
        { return Pilot.GetThrottle() > .99f && Lever->GetRelativeLocation().X > 13.; }, 3.f);
    Capture(TEXT("Controls-Throttle-Forward.png"));
    Tap(EKeys::Decimal);
    Take(TEXT("04-throttle-reverse"), 26);
    Expect(TEXT("the reverse command slides the lever through neutral to its opposite endpoint"), [this, Lever]
        { return Pilot.GetThrottle() < -.99f && Lever->GetRelativeLocation().X < -13.; }, 3.f);
    Capture(TEXT("Controls-Throttle-Reverse.png"));
    Tap(EKeys::X);
    Take(TEXT("05-throttle-stop"), 14);
    Lift(EKeys::LeftControl);
    Expect(TEXT("stopping the drive returns the throttle to its measured rest pose"),
        [Neutral, Lever] { return Neutral(*Lever); }, 2.f);

    // The regular sight doubles as the mouse control. Rotate that same eye for the detail view so accepted
    // aiming input continues to reach the stick. These angles are inside the pilot's ordinary head-look limits.
    Do([Seat] { Seat->AddAdditiveOffset(FTransform(FRotator(-TimberWolf::FreeLookPitchLimit, TimberWolf::FreeLookYawLimit, 0.)), 0.f); });
    Expect(TEXT("the right-side inspection still uses the seated player camera"), InSeat);
    Take(TEXT("06-stick-idle"), 14);
    const auto Aim = [this](const FKey& Axis, float Count) { return [this, Axis, Count] { Input(Axis, IE_Axis, Count); }; };
    Take(TEXT("07-stick-left"), 13, Aim(EKeys::MouseX, -90.f));
    Expect(TEXT("accepted left aim banks the stick toward its negative roll endpoint"),
        [Stick] { return Stick->GetRelativeRotation().Roll < -3.; });
    Take(TEXT("08-stick-right"), 22, Aim(EKeys::MouseX, 90.f));
    Expect(TEXT("accepted right aim banks the stick in the opposite direction"),
        [Stick] { return Stick->GetRelativeRotation().Roll > 3.; });
    Take(TEXT("09-stick-up"), 12, Aim(EKeys::MouseY, 75.f));
    Expect(TEXT("accepted upward aim pitches the stick on its second axis"),
        [Stick] { return Stick->GetRelativeRotation().Pitch < -3.; });
    Take(TEXT("10-stick-rest"), 24);
    Expect(TEXT("the stick returns to center when aiming input stops"), [Neutral, Stick] { return Neutral(*Stick); }, 3.f);
    Do([Seat] { Seat->ClearAdditiveOffset(); });
    Tap(EKeys::C);
    Tap(EKeys::F3);
    Expect(TEXT("the chase camera hides both cockpit controls"), [this, Stick, Lever]
        { return Pilot.GetSystems().bThirdPerson && !Stick->IsVisible() && !Lever->IsVisible(); });
    Tap(EKeys::F3);
    Expect(TEXT("returning to the cockpit restores both controls at the pilot eye"), [Visible, InSeat] { return Visible() && InSeat(); });
}
