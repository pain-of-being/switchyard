// Run on imported Canyon with -RangeSmoke -RangeWeaponFalloff. Add -DragonSlayer for the stock PPC,
// or -DragonSlayer -RangeERPPC with an IS ER PPC equipped in the saved Victor left arm.
void FRangeControlSmoke::ScriptWeaponFalloff()
{
    struct FFiringLane
    {
        FTransform Original;
        bool WasTicking = false;
        bool RightLaserAssigned = false;
        FRotator Aim = FRotator::ZeroRotator;
        bool Clear = false;
    };
    const bool Victor = FParse::Param(FCommandLine::Get(), TEXT("DragonSlayer"));
    const bool ERPPC = Victor && FParse::Param(FCommandLine::Get(), TEXT("RangeERPPC"));
    const auto ExpectedWeapon = ERPPC ? TimberWolf::EWeapon::ISERPPC : (Victor ? TimberWolf::EWeapon::PPC : TimberWolf::EWeapon::ERLarge);
    const auto Lane = MakeShared<FFiringLane>();
    const auto Pulse = [this](FKey Key)
    {
        Input(Key, IE_Pressed, 1.f);
        Input(Key, IE_Released, 0.f);
    };
    Do([this, Lane, Victor, ERPPC, Pulse]
    {
        Lane->Original = Target.GetActorTransform();
        Lane->WasTicking = Target.IsActorTickEnabled();
        Lane->RightLaserAssigned = !Victor && Arms().Groups.Has(1, 1);
        Target.SetActorTickEnabled(false);
        Target.SetActorLocation(Pilot.GetActorLocation() + FVector(0., 200000., 0.));
        if (!Pilot.IsArmLocked()) Pulse(EKeys::G);
        const FVector Eye = Pilot.GetSightOrigin();
        const double Length = ERPPC ? 123000. : (Victor ? 11000. : 113000.);
        for (double Yaw : {0., 25., -25., 50., -50.})
            for (double PitchAngle : {8., 16., 24.})
            {
                Lane->Aim = FRotator(PitchAngle, Pilot.GetActorRotation().Yaw + Yaw, 0.);
                const FVector End = Eye + Lane->Aim.Vector() * Length;
                if (!Range.TraceRange(Eye, End, &Pilot).HasSurface() &&
                    !Range.TraceRange(Pilot.GetMuzzleLocation(0), End, &Pilot).HasSurface())
                {
                    Lane->Clear = true;
                    return;
                }
            }
    });
    if (!Victor)
    {
        Tap(EKeys::Down);
        Do([this, Lane, Pulse]
        {
            if (Lane->RightLaserAssigned && Pilot.GetGroupCursorMount() == 1) Pulse(EKeys::RightControl);
        });
    }
    ExpectMotion(TEXT("a real single left-arm trigger and a clear Canyon lane are available"), [this, Lane, Victor, ExpectedWeapon]
    {
        const auto Weapon = Arms().MountedWeapon(0);
        return Range.GetWorld()->GetMapName().Contains(TEXT("CanyonNetwork2017")) && Lane->Clear &&
            Pilot.IsDragonSlayer() == Victor && Pilot.HasRangeArt() && Target.GetChassisMesh()->GetSkinnedAsset() &&
            Pilot.IsArmLocked() && Weapon && *Weapon == ExpectedWeapon &&
            Arms().Groups.Has(0, 1) && Pilot.GetGroupReadiness(1).Assigned == 1;
    });
    ExpectMotion(TEXT("the cockpit and its left arm settle on the firing lane"), [this, Lane]
    {
        return SteerSight(Lane->Aim) < .015 && Hand.IsSettled();
    }, 3.f);

    TArray<double> Distances = Victor ? TArray<double>{89., 91.} : TArray<double>{400., 1110.};
    if (ERPPC) Distances = {89., 1215.};
    else if (Victor && FParse::Param(FCommandLine::Get(), TEXT("RangeTrumpCombat"))) Distances.Add(89.);
    for (int32 Trial = 0; Trial < Distances.Num(); ++Trial)
    {
        const double Meters = Distances[Trial];
        const bool Exposed = Trial == 2;
        Do([this, Meters, Exposed]
        {
            Target.ResetTarget();
            if (Exposed) Target.ApplyWeaponDamage(ERegion::Hull, Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor,
                MechChassis::EArmorFacing::Front);
            const FVector Eye = Pilot.GetSightOrigin(), Axis = Pilot.GetSightDirection(), Muzzle = Pilot.GetMuzzleLocation(0);
            const FRotator Facing(0., Axis.Rotation().Yaw + 180., 0.);
            Target.SetActorRotation(Facing, ETeleportType::TeleportPhysics);
            const FVector Plate = Target.GetChassisMesh()->GetSocketLocation(TEXT("Pelvis")) + Target.GetActorForwardVector() * 171.04;
            const FVector Goal = Eye + Axis * Meters * 100.;
            Target.AddActorWorldOffset(Goal - Plate, false, nullptr, ETeleportType::TeleportPhysics);
            // Calibrate against the skin and muzzle. The pilot eye and the target origin both have different ranges.
            for (int32 Pass = 0; Pass < 3; ++Pass)
            {
                const auto Sight = Pilot.GetAimContact(Range, false);
                const auto Hit = Range.TraceBeam(Muzzle, Axis, 160000., Sight, &Pilot);
                if (Hit.Walker != &Target) break;
                const double Remaining = Meters * 100. - FVector::Distance(Muzzle, Hit.Point);
                if (FMath::Abs(Remaining) < .1) break;
                Target.AddActorWorldOffset(Axis * Remaining, false, nullptr, ETeleportType::TeleportPhysics);
            }
        });
        ExpectMotion(TEXT("the native front CT is at the surveyed muzzle distance with a ready weapon and clear reticle"), [this, Meters, Exposed]
        {
            const auto Sight = Pilot.GetAimContact(Range, false);
            const FVector Muzzle = Pilot.GetMuzzleLocation(0);
            const auto Hit = Range.TraceBeam(Muzzle, Pilot.GetSightDirection(), 160000., Sight, &Pilot);
            return Sight.Walker == &Target && Hit.Walker == &Target && Hit.Region == ERegion::Hull && !Hit.bProtected &&
                Hit.Facing == MechChassis::EArmorFacing::Front && !Hit.Bone.IsNone() &&
                (Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor == 0.f) == Exposed &&
                FMath::Abs(FVector::Dist(Muzzle, Hit.Point) * .01 - Meters) <= .25 &&
                Pilot.GetGroupReadiness(1).Ready == 1 && Pilot.GetHitConfirmation(true) == 0.f && Pilot.GetHitConfirmation(false) == 0.f;
        }, 7.f);
        struct FPull
        {
            double Front = 0., AllHealth = 0., Score = 0., BeforeCycle = 0., PreviousShot = 0.;
            double Nearest = 1.e9, Farthest = 0.;
            FVector Launch = FVector::ZeroVector;
            int32 Contacts = 0;
            bool Started = false, BeamSeen = false, Clean = true, ArmConfirmed = false, TorsoConfirmed = false;
        };
        const auto Pull = MakeShared<FPull>();
        Steps.Add({TEXT("observe a single physical firing-group tap through impact and reticle recovery"), [this, Pull, Pulse]
        {
            Pull->Front = Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor;
            Pull->AllHealth = SectionHealth(Target);
            Pull->Score = Sys().DamageDealt;
            Pull->BeforeCycle = Arms().Cycles[0].LastStart;
            Pull->PreviousShot = Pilot.GetLastShot().Time;
            Pull->Launch = Pilot.GetMuzzleLocation(0);
            Pulse(EKeys::One);
        }, [this, Pull, Victor]
        {
            if (!Pull->Started && Arms().Cycles[0].LastStart > Pull->BeforeCycle)
            {
                Pull->Started = true;
                Pull->Launch = Pilot.GetMuzzleLocation(0);
            }
            FVector From, To;
            Pull->BeamSeen |= Pilot.GetActiveBeamSegment(0, From, To);
            Pull->ArmConfirmed |= Pilot.GetHitConfirmation(true) > 0.f;
            Pull->TorsoConfirmed |= Pilot.GetHitConfirmation(false) > 0.f;
            const auto& Shot = Pilot.GetLastShot();
            if (Shot.Time > Pull->PreviousShot)
            {
                Pull->PreviousShot = Shot.Time;
                ++Pull->Contacts;
                Pull->Clean &= Shot.Hardpoint == 0 && Shot.Victim.Get() == &Target && Shot.bHitChassis && !Shot.bHitWorld &&
                    Shot.Damage.Region == ERegion::Hull && Shot.Facing == MechChassis::EArmorFacing::Front && !Shot.Bone.IsNone();
                const double Travel = FVector::Dist(Victor ? Pull->Launch : Pilot.GetMuzzleLocation(0), Shot.Impact) * .01;
                Pull->Nearest = FMath::Min(Pull->Nearest, Travel);
                Pull->Farthest = FMath::Max(Pull->Farthest, Travel);
            }
            return WorldTime() - StepWorldStart >= (Victor ? .8 : 1.8);
        }, 2.5f, true, true});
        ExpectMotion(TEXT("one weapon hits the native plate at the measured range and confirms only delivered armor damage"),
            [this, Pull, Meters, Victor, ERPPC]
        {
            // Independent October 2017 expectations: Clan ER large (0,1)-(740,1)-(1480,0); IS PPC arms at 90 m.
            const double Expected = ERPPC ? (Meters <= 810. ? 10. : 5.) : Victor ? (Meters < 90. ? 0. : 10.) : 11. * FMath::Min(1., (1480. - Meters) / 740.);
            const double Removed = Pull->Front - Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor;
            UE_LOG(LogTemp, Display, TEXT("Weapon falloff | %s %.0f m | muzzle to armor %.3f..%.3f m, %d contacts | CT front %.4f -> %.4f, delivered %.4f of %.4f expected | arm/torso confirm %d/%d"),
                ERPPC ? TEXT("IS ER PPC") : Victor ? TEXT("IS PPC") : TEXT("Clan ER large"), Meters, Pull->Nearest, Pull->Farthest, Pull->Contacts,
                Pull->Front, Pull->Front - Removed, Removed, Expected, Pull->ArmConfirmed, Pull->TorsoConfirmed);
            return Pull->Started && Pull->BeamSeen == !Victor && (Victor ? Pull->Contacts == 1 : Pull->Contacts >= 2) &&
                Pull->Clean && FMath::Abs(Pull->Nearest - Meters) <= .25 && FMath::Abs(Pull->Farthest - Meters) <= .25 &&
                FMath::Abs(Removed - Expected) < .015 && FMath::Abs(Pull->AllHealth - SectionHealth(Target) - Removed) < .002 &&
                FMath::Abs(Sys().DamageDealt - Pull->Score - Removed) < .002 && Pull->ArmConfirmed == (Expected > 0.) && !Pull->TorsoConfirmed;
        }, 0.f);
    }
    Do([this, Lane, Pulse]
    {
        Target.SetActorTransform(Lane->Original, false, nullptr, ETeleportType::TeleportPhysics);
        Target.SetActorTickEnabled(Lane->WasTicking);
        // Group assignments persist across launches; put the player's right laser back in its original group.
        if (Lane->RightLaserAssigned && Pilot.GetGroupCursorMount() == 1 && !Arms().Groups.Has(1, 1)) Pulse(EKeys::RightControl);
    });
    if (!Victor) ExpectMotion(TEXT("the run restores the right laser's original trigger assignment"), [this, Lane]
    {
        return Arms().Groups.Has(1, 1) == Lane->RightLaserAssigned;
    });
}
