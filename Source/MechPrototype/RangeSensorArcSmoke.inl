// Exercise the normal pilot input on an elevated Canyon sight line, clear of map cover.
void FRangeControlSmoke::ScriptSensorArc()
{
    auto* Flank = Range.GetFlankTarget();
    auto* Wing = Range.GetRangeFriendly();
    if (!Flank || !Wing)
    {
        Expect(TEXT("Canyon has a second hostile and an allied spotter"), [] { return false; });
        return;
    }

    const auto Place = [this](ARangeWalker& Other, double Degrees, double Meters)
    {
        const FVector Axis = Pilot.GetWeaponAimDirection();
        const FVector Right = FVector::CrossProduct(FVector::UpVector, Axis).GetSafeNormal();
        const double Angle = FMath::DegreesToRadians(Degrees);
        const FVector Offset = (Axis * FMath::Cos(Angle) + Right * FMath::Sin(Angle)) * (100. * Meters);
        const FVector Shift = Pilot.GetSightOrigin() + Offset - Other.GetRegionCenter(ERegion::Hull);
        Other.SetActorLocation(Other.GetActorLocation() + Shift, false, nullptr, ETeleportType::TeleportPhysics);
    };

    Do([this, Wing, Place]
    {
        Pilot.ClearContact();
        Pilot.SetActorTickEnabled(false);
        Pilot.AddActorWorldOffset(FVector::UpVector * 100000., false, nullptr, ETeleportType::TeleportPhysics);
        for (auto* Other : Range.GetHostiles())
        {
            Other->SetActorTickEnabled(false);
            Place(*Other, 90., 1600.);
        }
        Wing->SetActorTickEnabled(false);
        Wing->ClearContact();
        Place(*Wing, -90., 1600.);
        Place(Target, 59., 300.);
    });
    Tap(EKeys::R);
    // With the pilot tick disabled, this checks the state set by the first R itself.
    Expect(TEXT("one R starts acquiring a direct return at 59 degrees"), [this]
    {
        return Pilot.IsSensorContact(&Target) && Pilot.GetSelectedContact() == &Target &&
            Pilot.GetContactInfoLevel() == 2 && Pilot.GetTargetScanFraction() == 0.;
    });
    Tap(EKeys::Comma);
    Do([this, Place] { Place(Target, 61., 300.); });
    Tap(EKeys::R);
    Expect(TEXT("a target at 61 degrees is outside the direct sensor cone"), [this]
    {
        return !Pilot.IsSensorContact(&Target) && !Pilot.GetSelectedContact();
    });

    Do([this, Place] { Place(Target, -35., 300.); });
    Tap(EKeys::Eight);
    Tap(EKeys::R);
    Expect(TEXT("2x zoom retains the 35-degree contact beyond the cockpit view"), [this]
    {
        return Pilot.GetZoom() == 2.f && Pilot.GetSelectedContact() == &Target;
    });
    Tap(EKeys::Zero);
    Tap(EKeys::Comma);
    Do([this, Flank, Place] { Place(Target, 22., 100.); Place(*Flank, -12., 320.); });
    Tap(EKeys::R);
    Expect(TEXT("the smaller world-space lateral offset takes priority"), [this] { return Pilot.GetSelectedContact() == &Target; });
    Tap(EKeys::R);
    Expect(TEXT("R advances to the second contact"), [this, Flank] { return Pilot.GetSelectedContact() == Flank; });
    Tap(EKeys::R);
    Expect(TEXT("the next R wraps to the first contact and never leaves the scope untargeted"), [this]
    {
        return Pilot.GetSelectedContact() == &Target;
    });
    Do([this, Flank, Place] { Place(*Flank, 90., 1600.); });
    Tap(EKeys::R);
    Expect(TEXT("R keeps the only contact on the scope"), [this] { return Pilot.GetSelectedContact() == &Target; });
    Do([this, Flank, Place] { Place(*Flank, -12., 320.); });
    Tap(EKeys::Hyphen);
    Expect(TEXT("minus cycles backward from the first contact to the last"), [this, Flank] { return Pilot.GetSelectedContact() == Flank; });
    Tap(EKeys::Equals);
    Expect(TEXT("equals cycles forward from the last contact to the first"), [this] { return Pilot.GetSelectedContact() == &Target; });
    Tap(EKeys::Comma);

    // A held-overlay comparison at the same camera pose exercises the hidden-friendly override
    // alongside an enemy that the pilot has never scanned.
    FString ShotDirectoryForOverlay;
    if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), ShotDirectoryForOverlay))
    {
        Do([this, Wing, Flank, Place]
        {
            Place(Target, -12., 180.);
            Place(*Wing, 12., 180.);
            Place(*Flank, 90., 1600.);
        });
        Tap(EKeys::Semicolon);
        Capture(TEXT("Contacts-Ordinary.png"));
        Press(EKeys::Q);
        Capture(TEXT("Contacts-Held.png"));
        Lift(EKeys::Q);
        Capture(TEXT("Contacts-Released.png"));
        Tap(EKeys::Semicolon);
    }

    Do([this, Wing, Flank, Place]
    {
        Place(*Flank, -90., 1600.);
        Place(Target, 105., 260.);
        Place(*Wing, 95., 140.);
        const FRotator Facing = (Target.GetRegionCenter(ERegion::Hull) - Wing->GetSightOrigin()).Rotation();
        Wing->SetActorRotation(FRotator(0., Facing.Yaw, 0.), ETeleportType::TeleportPhysics);
    });
    Expect(TEXT("only the wingman has a personal return outside the pilot's forward arc"), [this, Wing]
    {
        return !Pilot.IsSensorContact(&Target) && Wing->IsSensorContact(&Target);
    });
    Do([Wing] { Wing->CycleContact(1); });
    Tap(EKeys::R);
    Expect(TEXT("the pilot can select the wingman's reported enemy at 105 degrees"), [this, Wing]
    {
        return Wing->GetSelectedContact() == &Target && Pilot.GetSelectedContact() == &Target && Pilot.IsSensorContact(&Target);
    });
    Do([Wing] { Wing->AddActorWorldRotation(FRotator(0., 180., 0.), false, nullptr, ETeleportType::TeleportPhysics); });
    Expect(TEXT("two acquired pilots cannot echo an expired personal return"), [this, Wing]
    {
        return !Pilot.IsSensorContact(&Target) && !Wing->IsSensorContact(&Target);
    });
}
