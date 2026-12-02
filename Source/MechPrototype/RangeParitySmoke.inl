// Included by RangeSmokeCheck.cpp. All pixels and elapsed times come from the running game.
namespace
{
// The factory 375 XL caps and tape readings are scaled by the final pre-skill-tree Speed Tweak.
constexpr double ClassicSpeedScale = 1.075;
constexpr double ClassicForwardKph = 81. * ClassicSpeedScale;
constexpr double ClassicReverseKph = 53.946 * ClassicSpeedScale;

bool CheckCockpitOptic(APlayerController& Controller, const ARangeWalker& Pilot, float Zoom, bool bReport)
{
    if (!Controller.PlayerCameraManager || Pilot.GetZoom() != Zoom) return false;
    int32 W = 0, H = 0;
    Controller.GetViewportSize(W, H);
    if (W <= 0 || H <= 0) return false;
    const FVector Eye = Controller.PlayerCameraManager->GetCameraLocation();
    const FQuat Camera = Controller.PlayerCameraManager->GetCameraRotation().Quaternion();
    const double Tangent = FMath::Tan(FMath::DegreesToRadians(10.));
    auto Project = [&](const FVector& Ray, FVector2D& Pixel)
    {
        return Controller.ProjectWorldLocationToScreen(Eye + Camera.RotateVector(Ray)*100000., Pixel);
    };
    FVector2D Center, Right, Up;
    if (!Project(FVector::ForwardVector, Center) || !Project(FVector(1,Tangent,0), Right) ||
        !Project(FVector(1,0,Tangent), Up)) return false;
    const double DX = Right.X - Center.X, DY = Center.Y - Up.Y;
    const double Expected = (H * .5) * Tangent * Zoom / FMath::Tan(FMath::DegreesToRadians(Pilot.GetCockpitVerticalFov() * .5));
    if (bReport)
        UE_LOG(LogTemp, Display, TEXT("Parity optics | %dx%d %.2fx | 10-deg right %.2f px, up %.2f px, expected %.2f px | measured H %.3f V %.3f deg"),
            W,H,Zoom,DX,DY,Expected,FMath::RadiansToDegrees(2.*FMath::Atan2(W*.5*Tangent,DX)),
            FMath::RadiansToDegrees(2.*FMath::Atan2(H*.5*Tangent,DY)));
    return Center.Equals(FVector2D(W*.5,H*.5),1.) && FMath::Abs(DX-Expected) <= 1. &&
        FMath::Abs(DY-Expected) <= 1. && FMath::Abs(Right.Y-Center.Y) <= 1. && FMath::Abs(Up.X-Center.X) <= 1.;
}

bool CheckScopeOptic(APlayerController& Controller, ARangeWalker& Pilot, bool bReport)
{
    auto* Scope = Pilot.FindComponentByClass<USceneCaptureComponent2D>();
    const auto* Target = Pilot.GetScopeTexture();
    if (!Scope || !Target || Target != Scope->TextureTarget || Target->SizeX != 512 || Target->SizeY != 512 ||
        !Scope->bCaptureEveryFrame || !Controller.PlayerCameraManager) return false;
    int32 W = 0, H = 0;
    Controller.GetViewportSize(W,H);
    if (W <= 0 || H <= 0) return false;
    const FVector Eye = Controller.PlayerCameraManager->GetCameraLocation();
    auto ScopeToCockpit = [&](const FVector2D& UV, FVector2D& Pixel)
    {
        FVector Origin, Direction;
        return UGameplayStatics::DeprojectSceneCaptureComponentToWorld(Scope,UV,Origin,Direction) &&
            Controller.ProjectWorldLocationToScreen(Eye + Direction*100000.,Pixel);
    };
    FVector2D Center, Right, Up;
    if (!ScopeToCockpit({.5,.5},Center) || !ScopeToCockpit({.75,.5},Right) || !ScopeToCockpit({.5,.25},Up)) return false;
    const double PanelPixels = RangeScopeWidth * RangeHudScale(W,H);
    const double MainDX = FVector2D::Distance(Center,Right), MainDY = FVector2D::Distance(Center,Up);
    if (FMath::Min(MainDX,MainDY) <= 0.) return false;
    const double MagX = PanelPixels * .25 * Pilot.GetZoom() / MainDX;
    const double MagY = PanelPixels * .25 * Pilot.GetZoom() / MainDY;
    if (bReport)
        UE_LOG(LogTemp, Display, TEXT("Parity scope | %dx%d optic, %.2f displayed px, normal %.2fx | measured horizontal %.3fx vertical %.3fx vs unzoomed cockpit"),
            Target->SizeX,Target->SizeY,PanelPixels,Pilot.GetZoom(),MagX,MagY);
    return Center.Equals(FVector2D(W*.5,H*.5),1.) && FMath::Abs(MagX-RangeScopeMagnification) <= .035 && FMath::Abs(MagY-RangeScopeMagnification) <= .035;
}
}

void FRangeControlSmoke::ScriptParity()
{
    // A measured step sends the input in Act and samples the very next game frame in Until.
    auto Measure = [this](const TCHAR* Name, TFunction<void()> Begin, TFunction<bool()> Sample, float Timeout)
    {
        Steps.Add({Name,MoveTemp(Begin),MoveTemp(Sample),Timeout,true,true});
    };
    auto Verify = [this](bool bGood, const TCHAR* Label)
    {
        ++Checks;
        if (!bGood) { ++Failures; UE_LOG(LogTemp, Error, TEXT("Range parity failed at %s"),Label); }
    };
    auto PulseKey = [this](FKey Key) { Input(Key,IE_Pressed,1.f); Input(Key,IE_Released,0.f); };
    auto WorldStep = [this] { return double(Range.GetWorld()->GetDeltaSeconds()); };

    for (const auto& Setting : {TPair<FKey,float>{EKeys::Zero,1.f}, {EKeys::Seven,1.5f}, {EKeys::Eight,2.f}})
    {
        Tap(Setting.Key);
        const float Zoom = Setting.Value;
        ExpectMotion(TEXT("cockpit projects the ten-degree landmarks at the selected zoom"),
            [this,Zoom] { return CheckCockpitOptic(Controller,Pilot,Zoom,false); });
        Do([this,Zoom] { CheckCockpitOptic(Controller,Pilot,Zoom,true); });
    }
    Tap(EKeys::F10);
    Tap(EKeys::Zero);
    Tap(EKeys::V);
    for (int Zoom : {1,2})
    {
        if (Zoom == 2) Tap(EKeys::Eight);
        ExpectMotion(TEXT("the centered advanced sight holds 4.4x displayed magnification"),
            [this,Zoom] { return Pilot.GetZoom() == Zoom && CheckScopeOptic(Controller,Pilot,false); });
        Do([this] { CheckScopeOptic(Controller,Pilot,true); });
    }
    const auto ExpectScope = [this](const TCHAR* Name, ERangePage Page, bool bRendering)
    {
        Expect(Name, [this,Name,Page,bRendering]
        {
            const auto* Optic = Pilot.FindComponentByClass<USceneCaptureComponent2D>();
            if (!Optic || Sys().Page != Page || !Sys().bAdvancedZoom ||
                Pilot.IsScopePanelShown() != bRendering || Optic->bCaptureEveryFrame != bRendering ||
                Range.GetWorld()->IsPaused() != (Page == ERangePage::Pause)) return false;
            UE_LOG(LogTemp, Display, TEXT("Parity scope visibility | %s | capture %d"), Name, bRendering);
            return true;
        });
    };
    Tap(EKeys::F1);
    ExpectScope(TEXT("help hides the optic"), ERangePage::Controls, false);
    Tap(EKeys::F1);
    ExpectScope(TEXT("closing help restores the optic"), ERangePage::Cockpit, true);
    Tap(EKeys::B);
    ExpectScope(TEXT("battle grid hides the optic"), ERangePage::Grid, false);
    Tap(EKeys::B);
    ExpectScope(TEXT("closing battle grid restores the optic"), ERangePage::Cockpit, true);
    Shifted([this] { Tap(EKeys::F11); });
    ExpectScope(TEXT("hiding the HUD suspends the optic"), ERangePage::Cockpit, false);
    Shifted([this] { Tap(EKeys::F11); });
    ExpectScope(TEXT("restoring the HUD resumes the optic"), ERangePage::Cockpit, true);
    Tap(EKeys::Escape);
    ExpectScope(TEXT("pause keeps the visible optic"), ERangePage::Pause, true);
    Tap(EKeys::Escape);
    ExpectScope(TEXT("returning to the cockpit keeps the optic"), ERangePage::Cockpit, true);
    Tap(EKeys::V);
    Tap(EKeys::Zero);
    Tap(EKeys::F10);
    Tap(EKeys::F2); // The surveyed far lane is 300 m from the spawn; clearing the near dummy also opens the flat drive lane.
    Do([this,PulseKey] { if (!Pilot.IsArmLocked()) PulseKey(EKeys::G); });
    // The reference compass read 12, 11 and 9 degrees from 400 raw counts at 0.03 degrees/count base gain.
    struct FZoomReference { FKey Key; float Zoom; double Degrees; };
    const FZoomReference GainSettings[] = {{EKeys::Zero,1.f,12.}, {EKeys::Seven,1.5f,11.}, {EKeys::Eight,2.f,9.}};
    struct FGainSweep { int32 Sent = 0, Still = 0; double StartYaw = 0., LastYaw = 0., SentAt = 0., AtRelease = 0.; int32 LastBatch = 0; };
    const float ConfiguredGain = Pilot.GetAimSensitivity();
    const auto StartingYaw = MakeShared<double>(0.);
    Do([this,StartingYaw] { *StartingYaw = Pilot.GetSightDirection().Rotation().Yaw; });
    for (const auto& Setting : GainSettings)
    {
        Tap(Setting.Key);
        for (int32 Sign : {1,-1})
        {
            auto Sweep = MakeShared<FGainSweep>();
            Measure(TEXT("measure an unsaturated 400-count sweep at the selected zoom"),[this,Sweep]
            {
                Sweep->StartYaw = Pilot.GetSightDirection().Rotation().Yaw;
            },[this,Sweep,Sign,Setting,ConfiguredGain,Verify,WorldStep]
            {
                // Spread integer counts across one simulated second so the yaw actuator stays below its rate cap.
                const double Seconds = WorldTime()-StepWorldStart;
                const double Yaw = Pilot.GetSightDirection().Rotation().Yaw;
                const double Angle = FMath::FindDeltaAngleDegrees(Sweep->StartYaw,Yaw);
                if (Sweep->Sent < 400)
                {
                    const int32 Total = FMath::Min(400,FMath::FloorToInt32(400.*Seconds + .0001));
                    if (Total > Sweep->Sent) Input(EKeys::MouseX,IE_Axis,static_cast<float>(Sign*(Total-Sweep->Sent)));
                    Sweep->LastBatch = Total - Sweep->Sent;
                    Sweep->Sent = Total;
                    Sweep->SentAt = Seconds;
                    Sweep->AtRelease = Angle;
                    Sweep->LastYaw = Yaw;
                    return false;
                }
                // The last injected batch is processed on the following simulation step.
                Sweep->Still = FMath::Abs(FMath::FindDeltaAngleDegrees(Sweep->LastYaw,Yaw)) < 1.e-5 ? Sweep->Still+1 : 0;
                Sweep->LastYaw = Yaw;
                if (Sweep->Still < 3) return false;
                const double GainScale = ConfiguredGain/.03;
                const double Expected = Sign*Setting.Degrees*GainScale;
                const double Tolerance = Setting.Zoom == 1.f ? .03 : .65*FMath::Abs(GainScale);
                UE_LOG(LogTemp,Display,TEXT("Parity mouse gain | %+d raw counts in %.4f s at %.2fx | heading %+.4f deg at rest %.4f s later (%+.4f as the hand stopped), reference %+.3f +/- %.3f, %.5f deg/count, base %.5f"),
                    Sign*Sweep->Sent,Sweep->SentAt,Pilot.GetZoom(),Angle,Seconds-Sweep->SentAt,Sweep->AtRelease,Expected,Tolerance,
                    Angle/(Sign*Sweep->Sent),ConfiguredGain);
                Verify(Pilot.IsArmLocked() && Pilot.GetZoom() == Setting.Zoom && FMath::Abs(Angle-Expected) <= Tolerance,
                    TEXT("400-count mouse sweep matches reference compass movement at the selected zoom"));
                const double LastBatchDegrees = Sweep->LastBatch * FMath::Abs(ConfiguredGain);
                Verify(FMath::Abs(Angle - Sweep->AtRelease) <= LastBatchDegrees + .015 &&
                    Seconds - Sweep->SentAt <= 5. * WorldStep() + .002,
                    TEXT("locked sights finish the final input batch without a smoothing tail"));
                return true;
            },4.f);
        }
    }
    Tap(EKeys::Zero);
    ExpectMotion(TEXT("zero restores the unzoomed cockpit at the original heading"),[this,StartingYaw]
    {
        return Pilot.GetZoom() == 1.f && FMath::Abs(FMath::FindDeltaAngleDegrees(*StartingYaw,Pilot.GetSightDirection().Rotation().Yaw)) < .03;
    });
    Tap(EKeys::Down);
    Tap(EKeys::RightControl); // Remove the right-arm ER large from factory group 1.
    ExpectMotion(TEXT("one installed left-arm ER large on group 1"),[this]
    {
        return !Sys().bRig && Sys().bGrounded && Pilot.IsArmLocked() && Arms().Groups.Has(0,1) &&
            !Arms().Groups.Has(1,1) && Pilot.GetGroupReadiness(1).Assigned == 1;
    });
    ExpectMotion(TEXT("pilot centers the unmitigated front CT at 300 m"),[this]
    {
        // The center of the flat front CT plate is 171.04 cm ahead of the pelvis joint in the authored skin.
        const FVector Plate = Target.GetChassisMesh()->GetSocketLocation(TEXT("Pelvis")) + 171.04*Target.GetActorForwardVector();
        const FRotator Desired = (Plate - Pilot.GetSightOrigin()).Rotation();
        // The hand makes its correction once and waits for the sights to come to rest on the plate.
        if (SteerSight(Desired) > .015 || !Hand.IsSettled()) return false;
        const auto Contact = Pilot.GetAimContact(Range,true);
        return Contact.Walker == &Target && Contact.Region == ERegion::Hull &&
            Contact.Facing == MechChassis::EArmorFacing::Front &&
            FMath::Abs(FVector::Dist2D(Pilot.GetActorLocation(),Target.GetActorLocation()) - 30000.) < 10. &&
            FVector::Distance(Contact.Point,Plate) < 15.;
    },3.f);

    struct FLaserSample
    {
        double FirstBeam = -1., FirstDamage = -1., End = -1., FrontBefore = 0., Damage = 0., HeatBefore = 0., Peak = 0.;
        double CoolingStartHeat = 0., CoolingRate = -1., Capacity = 0.;
    };
    const auto Laser = MakeShared<FLaserSample>();
    Measure(TEXT("observe two starts of one installed ER large"),[this,Laser]
    {
        Laser->FrontBefore = Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor;
        Laser->HeatBefore = Arms().Heat;
        const auto Contact = Pilot.GetAimContact(Range,true);
        UE_LOG(LogTemp,Display,TEXT("Parity laser | lane centers %.2f m, optical range %.2f m, initial CT front %.2f HP, heat %.3f"),
            FVector::Dist2D(Pilot.GetActorLocation(),Target.GetActorLocation())*.01,
            FVector::Distance(Pilot.GetSightOrigin(),Contact.Point)*.01,Laser->FrontBefore,Laser->HeatBefore);
        Input(EKeys::One,IE_Pressed,1.f);
    },[this,Laser,Verify,WorldStep]
    {
        const double Age = WorldTime()-StepWorldStart;
        FVector A,B;
        const bool bBeam = Pilot.GetActiveBeamSegment(0,A,B);
        const double Damage = Laser->FrontBefore-Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor;
        if (Laser->FirstDamage < 0. && Damage > .001) Laser->FirstDamage = Age;
        if (Laser->FirstBeam < 0. && bBeam) Laser->FirstBeam = Age;
        if (Laser->End < 0.)
        {
            Laser->Peak = FMath::Max(Laser->Peak,Arms().Heat);
            if (Pilot.GetHeatFraction() > .01f) Laser->Capacity = Arms().Heat/Pilot.GetHeatFraction();
            if (!bBeam && Laser->FirstBeam >= 0.)
            {
                Laser->End = Age;
                Laser->Damage = Damage;
                Laser->CoolingStartHeat = Arms().Heat;
            }
            return false;
        }
        if (Laser->CoolingRate < 0. && Age-Laser->End >= .35)
            Laser->CoolingRate = (Laser->CoolingStartHeat-Arms().Heat)/(Age-Laser->End);
        if (!bBeam) return false;
        Input(EKeys::One,IE_Released,0.f);
        const double Burn = Laser->End-Laser->FirstBeam, Cycle = Age-Laser->FirstBeam;
        const double Error = 2.*WorldStep()+.002;
        UE_LOG(LogTemp,Display,TEXT("Parity laser | trigger to first beam %.4f s, first damage %.4f s | visible burn %.4f s | first burn CT damage %.3f HP, net peak heat +%.3f | next beam %.4f s after first"),
            Laser->FirstBeam,Laser->FirstDamage,Burn,Laser->Damage,Laser->Peak-Laser->HeatBefore,Cycle);
        UE_LOG(LogTemp,Display,TEXT("Parity thermal | stationary Canyon cooling %.4f heat/s, heat capacity %.4f"),Laser->CoolingRate,Laser->Capacity);
        Verify(Laser->FirstBeam <= Error && Laser->FirstDamage >= 0. && Laser->FirstDamage <= Error &&
            FMath::Abs(Burn-1.25) <= Error && FMath::Abs(Cycle-(1.25+4.25*.95)) <= Error &&
            FMath::Abs(Laser->Damage-11.) < .03 && Laser->Peak > Laser->HeatBefore && !Started(1),
            TEXT("an Elited ER large retains its burn and damage and repeats after the Fast Fire recycle"));
        // Seventeen double sinks dissipate 3.91/s with Cool Run on every map.
        // The first 120 Hz slice starts cold, so it incurs no passive cooling before its weapon heat.
        constexpr double StationaryCooling = 3.91;
        constexpr double ExpectedPeak = 9.5-StationaryCooling*(1.25-1./120.);
        Verify(FMath::Abs(Laser->Capacity-59.5) < .025 && FMath::Abs(Laser->CoolingRate-StationaryCooling) < .025 &&
            FMath::Abs(Laser->Peak-Laser->HeatBefore-ExpectedPeak) <= .04+StationaryCooling*WorldStep(),
            TEXT("the Elited heat pool, stationary dissipation and single-beam heat agree"));
        return true;
    },7.f);
    Lift(EKeys::One);

    Tap(EKeys::F2); // Rearm the same single-laser group and recall the intact target to the 45 m mark.
    Tap(EKeys::G);
    const auto& ERLarge = TimberWolf::Weapons[static_cast<int>(TimberWolf::EWeapon::ERLarge)];
    auto AimAtPod = [this](int32 Socket, double Height)
    {
        // The two broad upper rims sit 37 cm above their moving LRM sockets.
        const FVector Point = Target.GetMuzzleLocation(Socket) + FVector::UpVector*Height;
        const FRotator Desired = (Point-Pilot.GetSightOrigin()).Rotation();
        const FRotator Error = (Desired-Pilot.GetWeaponAimDirection().Rotation()).GetNormalized();
        const double Gain = FMath::Max(double(Pilot.GetAimSensitivity()),.0001);
        Input(EKeys::MouseX,IE_Axis,float(Error.Yaw/Gain));
        Input(EKeys::MouseY,IE_Axis,float(Error.Pitch/Gain));
        return FMath::Max(FMath::Abs(Error.Yaw),FMath::Abs(Error.Pitch));
    };
    ExpectMotion(TEXT("the free left gun and its optical sight acquire the near target's left pod"),[this,AimAtPod,ERLarge]
    {
        const double Error = AimAtPod(7,37.);
        const auto Sight = Pilot.GetAimContact(Range,true);
        const auto Muzzle = Range.TraceBeam(Pilot.GetMuzzleLocation(0),Pilot.GetWeaponAimDirection(),ERLarge.MaxMeters*100.,Sight,&Pilot);
        return !Pilot.IsArmLocked() && Error < .05 && Pilot.GetGroupReadiness(1).Ready == 1 &&
            Arms().Groups.Has(0,1) && !Arms().Groups.Has(1,1) && FVector::Dist2D(Pilot.GetActorLocation(),Target.GetActorLocation()) < 4600. &&
            Sight.Walker == &Target && Muzzle.Walker == &Target && Muzzle.Bone == TEXT("Pod_L") &&
            Muzzle.Region == ERegion::LeftTorso && Muzzle.Facing == MechChassis::EArmorFacing::Front;
    },2.f);
    struct FSweep
    {
        std::array<MechChassis::FRegionHealth,MechChassis::RegionCount> Before{};
        double FirstBeam = -1., ReadyAt = 0., LastReceipt = -100., BurnLeft = 0., Lead = 0.;
        double LeftRaw = 0., RightRaw = 0., Missed = 0.;
        uint8 SeenPodRims = 0;
        bool bValidReceipts = true;
    };
    const auto Sweep = MakeShared<FSweep>();
    Measure(TEXT("sweep one free-arm burn across both front launcher housings"),[this,Sweep,PulseKey,ERLarge]
    {
        for (const auto Region : MechChassis::AllRegions)
            Sweep->Before[MechChassis::ToIndex(Region)] = Target.GetDamageModel().GetHealth(Region);
        Sweep->BurnLeft = ERLarge.Burn;
        PulseKey(EKeys::One);
    },[this,Sweep,AimAtPod,ERLarge,WorldStep,Verify]
    {
        FVector Start,End;
        const bool bVisible = Pilot.GetActiveBeamSegment(0,Start,End);
        const auto& Cycle = Arms().Cycles[0];
        const double Now = WorldTime();
        if (Sweep->FirstBeam < 0.)
        {
            if (!bVisible) return false;
            Sweep->FirstBeam = Now;
            Sweep->ReadyAt = Cycle.ReadyAt;
        }
        const double Age = Now-Sweep->FirstBeam;
        // Read the actual emitted slice, including its fractional last tick. A world or sky hit spends it too.
        const double Raw = (Sweep->BurnLeft-Cycle.BurnLeft)*ERLarge.Damage/ERLarge.Burn;
        Sweep->BurnLeft = Cycle.BurnLeft;
        if (Raw > .00001)
        {
            const auto& Shot = Pilot.GetLastShot();
            Sweep->bValidReceipts &= Shot.Time > Sweep->LastReceipt && Shot.Hardpoint == 0 && bVisible &&
                Start.Equals(Pilot.GetMuzzleLocation(0),.5) && !Pilot.IsArmLocked() && !Started(1) && Cycle.ReadyAt == Sweep->ReadyAt;
            Sweep->LastReceipt = Shot.Time;
            if (!Shot.Victim.IsValid()) Sweep->Missed += Raw;
            else
            {
                const bool bLeft = Shot.Damage.Region == ERegion::LeftTorso;
                const bool bRight = Shot.Damage.Region == ERegion::RightTorso;
                Sweep->bValidReceipts &= Shot.Victim.Get() == &Target && (bLeft || bRight) &&
                    Shot.Facing == MechChassis::EArmorFacing::Front && Shot.Damage.StructureDamage == 0.f &&
                    End.Equals(Shot.Impact,.75) && FMath::Abs(Raw-Shot.Damage.ArmorDamage) < .002;
                if (bLeft) Sweep->LeftRaw += Raw;
                if (bRight) Sweep->RightRaw += Raw;
                if ((bLeft && Shot.Bone == TEXT("Pod_L")) || (bRight && Shot.Bone == TEXT("Pod_R")))
                    Sweep->SeenPodRims |= MechChassis::RegionBit(Shot.Damage.Region);
            }
        }
        if (bVisible)
        {
            const auto Offset = (Pilot.GetWeaponAimDirection().Rotation()-Pilot.GetSightDirection().Rotation()).GetNormalized();
            Sweep->Lead = FMath::Max3(Sweep->Lead,FMath::Abs(Offset.Yaw),FMath::Abs(Offset.Pitch));
            // Cross above the canopy and leave a short visible gap before catching the opposite hood.
            if (Age < .4) AimAtPod(7,37.);
            else AimAtPod(8,Age < .56 ? 317. : 37.);
            return false;
        }
        double LeftLoss = 0., RightLoss = 0.;
        bool bOtherPoolsIntact = true;
        for (const auto Region : MechChassis::AllRegions)
        {
            const auto& Before = Sweep->Before[MechChassis::ToIndex(Region)];
            const auto& After = Target.GetDamageModel().GetHealth(Region);
            bOtherPoolsIntact &= Before.RearArmor == After.RearArmor && Before.Structure == After.Structure;
            const double Loss = Before.FrontArmor-After.FrontArmor;
            if (Region == ERegion::LeftTorso) LeftLoss = Loss;
            else if (Region == ERegion::RightTorso) RightLoss = Loss;
            else bOtherPoolsIntact &= Loss == 0.;
        }
        const uint8 BothPods = MechChassis::RegionBit(ERegion::LeftTorso) | MechChassis::RegionBit(ERegion::RightTorso);
        UE_LOG(LogTemp,Display,TEXT("Parity swept ER large | %.4f s, free-arm lead %.2f deg | LT front %.3f, RT front %.3f HP | raw to LT/RT %.3f/%.3f, missed %.3f of %.3f | valid muzzle receipts %d, rims 0x%02x, other pools intact %d"),
            Age,Sweep->Lead,LeftLoss,RightLoss,Sweep->LeftRaw,Sweep->RightRaw,Sweep->Missed,ERLarge.Damage,
            Sweep->bValidReceipts,unsigned(Sweep->SeenPodRims),bOtherPoolsIntact);
        Verify(Sweep->bValidReceipts && Sweep->SeenPodRims == BothPods && Sweep->Lead > .5 && Sweep->Missed > .1 &&
            FMath::Abs(Age-ERLarge.Burn) <= 2.*WorldStep()+.002,TEXT("one muzzle sweeps two actual front pod surfaces during the stock free-arm burn"));
        Verify(bOtherPoolsIntact && LeftLoss > 1. && RightLoss > 1. &&
            FMath::Abs(LeftLoss-Sweep->LeftRaw) < .012 && FMath::Abs(RightLoss-Sweep->RightRaw) < .012 &&
            FMath::Abs(LeftLoss+RightLoss+Sweep->Missed-ERLarge.Damage) < .02,
            TEXT("one ER large budget accounts for both front plates and missed slices"));
        return true;
    },2.5f);
    Tap(EKeys::G);
    Tap(EKeys::F2); // Restore the clear drive lane and fresh target.
    Tap(EKeys::RightControl); // Restore the factory group.
    Tap(EKeys::Up);
    Tap(EKeys::F6);

    struct FFootfalls { int32 Left, Right, Sound; };
    auto Footfalls = [this]() -> FFootfalls
    {
        const auto* Mesh = Pilot.GetChassisMesh();
        return {Mesh->GetFootfallCount(0),Mesh->GetFootfallCount(1),Mesh->GetFootfallSoundCount()};
    };
    struct FDriveSample
    {
        double Crossing[4]{-1.,-1.,-1.,-1.};
        FVector Start, Brake;
        FFootfalls AtStart{}, AtRest{};
        double MaxHeightChange = 0.;

        // Reference ticks use the production 1/120 s substep with the independently fitted 1.25x raw curves.
        bool ReachedOnTime(const std::array<int,4>& Ticks,double Frame) const
        {
            for (int I=0; I<4; ++I)
                if (FMath::Abs(Crossing[I]-Ticks[I]/120.) > 2.*Frame+.009) return false;
            return true;
        }
    };
    const auto Drive = MakeShared<FDriveSample>();
    Measure(TEXT("flat lane reaches the Elited forward speed"),[this,Drive,PulseKey,Footfalls]
    {
        Drive->Start = Pilot.GetActorLocation();
        Drive->AtStart = Footfalls();
        if (Pilot.UsesThrottleDecay()) Input(EKeys::W,IE_Pressed,1.f);
        else PulseKey(EKeys::NumPadZero); // Instant full throttle with the persistent throttle preference.
    },[this,Drive,Verify,WorldStep]
    {
        const double Kph = Pilot.GetSpeed()*.036;
        Drive->MaxHeightChange = FMath::Max(Drive->MaxHeightChange,FMath::Abs(Pilot.GetActorLocation().Z - Drive->Start.Z));
        constexpr double Gates[] = {20.,40.,60.,ClassicForwardKph};
        for (int I=0; I<4; ++I)
            if (Drive->Crossing[I]<0. && Kph+.0001 >= Gates[I]) Drive->Crossing[I] = WorldTime()-StepWorldStart;
        if (Drive->Crossing[3]<0.) return false;
        const double Metres = FVector::Dist2D(Drive->Start,Pilot.GetActorLocation())*.01;
        UE_LOG(LogTemp,Display,TEXT("Parity acceleration | dt %.5f s | 20 %.4f, 40 %.4f, 60 %.4f, %.3f km/h %.4f s | travelled %.3f m"),
            WorldStep(),Drive->Crossing[0],Drive->Crossing[1],Drive->Crossing[2],Kph,Drive->Crossing[3],
            Metres);
        Verify(Sys().bGrounded && FMath::Abs(Kph-ClassicForwardKph) < .005 &&
            Drive->ReachedOnTime({19,47,97,224},WorldStep()) && FMath::Abs(Metres-30.4354) <= .05+ClassicForwardKph/3.6*WorldStep(),
            TEXT("the Elited forward speed, acceleration gates and travel agree on the flat lane"));
        return true;
    },4.f);
    Measure(TEXT("full forward holds the Elited speed cap"),[]{},[this,Verify]
    {
        if (WorldTime()-StepWorldStart < .15) return false;
        Verify(Sys().bGrounded && FMath::Abs(Pilot.GetSpeed()*.036-ClassicForwardKph) < .005,
            TEXT("sustained full throttle holds the 87.075 km/h Speed Tweak cap"));
        return true;
    },1.f);
    Measure(TEXT("flat lane brakes to rest"),[this,Drive,PulseKey]
    {
        Drive->Brake = Pilot.GetActorLocation();
        Input(EKeys::W,IE_Released,0.f);
        PulseKey(EKeys::X);
    },[this,Drive,Verify,WorldStep,Footfalls]
    {
        Drive->MaxHeightChange = FMath::Max(Drive->MaxHeightChange,FMath::Abs(Pilot.GetActorLocation().Z - Drive->Start.Z));
        if (FMath::Abs(Pilot.GetSpeed()) > .001f) return false;
        const double Seconds = WorldTime()-StepWorldStart;
        const double Metres = FVector::Dist2D(Drive->Brake,Pilot.GetActorLocation())*.01;
        UE_LOG(LogTemp,Display,TEXT("Parity braking | X to rest %.4f s over %.3f m | max elevation change across run %.3f m"),
            Seconds,Metres,Drive->MaxHeightChange*.01);
        Verify(Sys().bGrounded && Drive->MaxHeightChange < 3. && FMath::Abs(Seconds-174./120.) <= 2.*WorldStep()+.009 &&
            FMath::Abs(Metres-22.6121) <= .10, TEXT("Hard Brake stops the Elited forward chassis in the expected time and distance"));
        Drive->AtRest = Footfalls();
        const int32 Left = Drive->AtRest.Left-Drive->AtStart.Left, Right = Drive->AtRest.Right-Drive->AtStart.Right;
        const int32 Sound = Drive->AtRest.Sound-Drive->AtStart.Sound;
        UE_LOG(LogTemp,Display,TEXT("Parity gait | flat drive %d left landings, %d right, %d footfall sounds; both clips loaded %d"),
            Left,Right,Sound,Pilot.GetChassisMesh()->HasFootfallAudio());
        Verify(Left > 0 && Right > 0 && FMath::Abs(Left-Right) <= 1 && Sound == Left+Right && Pilot.GetChassisMesh()->HasFootfallAudio(),
            TEXT("left and right landings alternate and each plays its cooked footfall clip"));
        return true;
    },3.f);
    Measure(TEXT("one second of standing still"),[]{},[this,Drive,Footfalls,Verify]
    {
        const double Seconds = WorldTime()-StepWorldStart;
        if (Seconds < 1.) return false;
        const FFootfalls Idle = Footfalls();
        UE_LOG(LogTemp,Display,TEXT("Parity gait | %.3f s idle, %d new left, %d new right, %d new sounds"),
            Seconds,Idle.Left-Drive->AtRest.Left,Idle.Right-Drive->AtRest.Right,Idle.Sound-Drive->AtRest.Sound);
        Verify(FMath::IsNearlyZero(Pilot.GetSpeed()) && Idle.Left == Drive->AtRest.Left && Idle.Right == Drive->AtRest.Right &&
            Idle.Sound == Drive->AtRest.Sound,TEXT("the grounded stationary chassis produces no new footfalls"));
        return true;
    },2.f);
    const auto Reverse = MakeShared<FDriveSample>();
    Measure(TEXT("flat lane reaches the Elited reverse speed"),[this,Reverse,PulseKey]
    {
        Reverse->Start = Pilot.GetActorLocation();
        if (Pilot.UsesThrottleDecay()) Input(EKeys::S,IE_Pressed,1.f);
        else PulseKey(EKeys::Decimal); // The reverse-throttle binding selects -100% from standstill.
    },[this,Reverse,Verify,WorldStep]
    {
        const double Kph = -Pilot.GetSpeed()*.036, Seconds = WorldTime()-StepWorldStart;
        constexpr double Gates[] = {20.,40.,50.,ClassicReverseKph};
        for (int I=0; I<4; ++I)
            if (Reverse->Crossing[I]<0. && Kph+.0001 >= Gates[I]) Reverse->Crossing[I] = Seconds;
        Reverse->MaxHeightChange = FMath::Max(Reverse->MaxHeightChange,FMath::Abs(Pilot.GetActorLocation().Z-Reverse->Start.Z));
        if (Reverse->Crossing[3]<0.) return false;
        const double Backwards = -FVector::DotProduct(Pilot.GetActorLocation()-Reverse->Start,Pilot.GetActorForwardVector())*.01;
        UE_LOG(LogTemp,Display,TEXT("Parity reverse | 20 %.4f, 40 %.4f, 50 %.4f, %.3f km/h %.4f s | backwards %.3f m"),
            Reverse->Crossing[0],Reverse->Crossing[1],Reverse->Crossing[2],Kph,Reverse->Crossing[3],Backwards);
        Verify(Sys().bGrounded && FMath::Abs(Kph-ClassicReverseKph) < .005 &&
            Reverse->ReachedOnTime({31,98,160,224},WorldStep()) && FMath::Abs(Backwards-20.2700) <= .05+ClassicReverseKph/3.6*WorldStep(),
            TEXT("reverse crosses the indicated speeds and reaches the Elited cap over the expected distance"));
        return true;
    },4.f);
    Press(EKeys::D);
    Measure(TEXT("sample steady steering at full reverse"),[this]
    {
        Number = Pilot.GetActorRotation().Yaw;
        Mark = 0.; // Maximum speed deviation while the legs turn.
    },[this,Reverse,Verify]
    {
        const double Seconds = WorldTime()-StepWorldStart;
        Mark = FMath::Max(Mark,FMath::Abs(Pilot.GetSpeed()*.036 + ClassicReverseKph));
        Reverse->MaxHeightChange = FMath::Max(Reverse->MaxHeightChange,FMath::Abs(Pilot.GetActorLocation().Z-Reverse->Start.Z));
        if (Seconds < .4) return false;
        const double Angle = FMath::FindDeltaAngleDegrees(double(Number),Pilot.GetActorRotation().Yaw);
        const double Rate = Angle/Seconds;
        UE_LOG(LogTemp,Display,TEXT("Parity reverse steering | %.3f deg in %.4f s, %.3f deg/s (Elited 55.004), max reverse-speed error %.4f km/h"),
            Angle,Seconds,Rate,Mark);
        Verify(Sys().bGrounded && Mark < .005 && FMath::Abs(Rate-55.003948) < .3,
            TEXT("the legs reach the Elited turn rate while holding full reverse"));
        return true;
    },1.f);
    Lift(EKeys::D); // Run one full frame with straight steering before measuring the X stop.
    Measure(TEXT("brake straight from full reverse"),[this,Reverse,PulseKey]
    {
        Reverse->Brake = Pilot.GetActorLocation();
        Number = Pilot.GetActorRotation().Yaw;
        Input(EKeys::S,IE_Released,0.f);
        PulseKey(EKeys::X);
    },[this,Reverse,Verify,WorldStep]
    {
        Reverse->MaxHeightChange = FMath::Max(Reverse->MaxHeightChange,FMath::Abs(Pilot.GetActorLocation().Z-Reverse->Start.Z));
        if (FMath::Abs(Pilot.GetSpeed()) > .001f) return false;
        const FVector Travel = Pilot.GetActorLocation()-Reverse->Brake;
        const double Backwards = -FVector::DotProduct(Travel,FRotator(0.,Number,0.).Vector())*.01;
        const double Seconds = WorldTime()-StepWorldStart;
        const double HeadingDrift = FMath::FindDeltaAngleDegrees(double(Number),Pilot.GetActorRotation().Yaw);
        UE_LOG(LogTemp,Display,TEXT("Parity reverse braking | X to rest %.4f s, %.3f m backwards, heading drift %.3f deg, max elevation change %.3f m"),
            Seconds,Backwards,HeadingDrift,Reverse->MaxHeightChange*.01);
        Verify(Sys().bGrounded && Reverse->MaxHeightChange < 3. && FMath::Abs(HeadingDrift) < .02 &&
            FMath::Abs(Seconds-174./120.) <= 2.*WorldStep()+.009 && FMath::Abs(Backwards-15.0597) <= .10,
            TEXT("Hard Brake stops the Elited reversing chassis in the expected time and distance"));
        return true;
    },3.f);
    Measure(TEXT("stationary leg turn passes 90 degrees"),[this]
    {
        Number = Pilot.GetActorRotation().Yaw;
        Input(EKeys::D,IE_Pressed,1.f);
    },[this,WorldStep,Verify]
    {
        const double Angle = FMath::FindDeltaAngleDegrees(double(Number),Pilot.GetActorRotation().Yaw);
        if (Angle < 90.) return false;
        Input(EKeys::D,IE_Released,0.f);
        const double Seconds = WorldTime()-StepWorldStart;
        const double Rate = FMath::RadiansToDegrees(1.5)*1.20; // Executable-era double-Basic Anchor Turn.
        UE_LOG(LogTemp,Display,TEXT("Parity legs | at rest passed 90 deg after %.4f s, sampled angle %.3f deg"),Seconds,Angle);
        Verify(FMath::IsNearlyZero(Pilot.GetSpeed()) && FMath::Abs(Angle/Seconds-Rate) < .65 &&
            FMath::Abs(Seconds-90./Rate) <= 2.*WorldStep()+.002 && Angle <= 90.+Rate*WorldStep()+.05,
            TEXT("stationary steering reaches the Elited leg rate within a sampled frame"));
        return true;
    },2.f);
    Lift(EKeys::D);

    ExpectMotion(TEXT("the pilot levels the locked sights before the free-arm drag"),[this]
    {
        // The diagonal lifts the free arms some 25 degrees. From level they stay under the torso's pitch stop.
        FRotator Level = Pilot.GetSightDirection().Rotation();
        Level.Pitch = 0.;
        return SteerSight(Level) < .02 && Hand.IsSettled();
    },3.f);
    Tap(EKeys::G);
    struct FArmSample
    {
        FRotator Torso, Arm, ReleaseArm, PitchTorso, YawTorso;
        double SampleStart = -1., PitchStart = -1., YawStart = -1., LeadYaw = 0., LeadPitch = 0.;
        double ArmYawRate = 0., ArmPitchRate = 0., TorsoPitchRate = 0., EasingYawRate = 0.;
    };
    const auto Aim = MakeShared<FArmSample>();
    auto Drag = [this,WorldStep]
    {
        const float Counts = float(14000.*WorldStep());
        Input(EKeys::MouseX,IE_Axis,Counts);
        Input(EKeys::MouseY,IE_Axis,Counts);
    };
    auto DragYaw = [this,WorldStep] { Input(EKeys::MouseX,IE_Axis,float(14000.*WorldStep())); };
    Measure(TEXT("measure both axes during independent arm aim"),Drag,[this,Aim,Drag,DragYaw,Verify]
    {
        if (Aim->SampleStart < 0.)
        {
            // Sample after the first input reached the pawn so a frame of queueing cannot mask a 5% rate change.
            Aim->SampleStart = WorldTime();
            Aim->Torso = Pilot.GetSightDirection().Rotation();
            Aim->Arm = Pilot.GetWeaponAimDirection().Rotation();
            Drag();
            return false;
        }
        const double Now = WorldTime(), Held = Now-StepWorldStart;
        const FRotator Sight = Pilot.GetSightDirection().Rotation();
        // The free arms answer the mouse at once. The torso eases up to its own rates behind them and is timed
        // once it is there: in pitch over the last frames of the diagonal, in yaw over a drag that runs on alone.
        if (Aim->PitchStart < 0. && Held >= .08)
        {
            Aim->PitchStart = Now;
            Aim->PitchTorso = Sight;
        }
        if (Aim->YawStart < 0.)
        {
            // Leave the released free-arm pitch within the torso's 31.5-degree stop, including at 30 Hz.
            if (Held < .115) { Drag(); return false; }
            const double Seconds = Now-Aim->SampleStart, Sustained = Now-Aim->PitchStart;
            const FRotator Arm = (Pilot.GetWeaponAimDirection().Rotation()-Aim->Arm).GetNormalized();
            Aim->ArmYawRate = Arm.Yaw/Seconds;
            Aim->ArmPitchRate = Arm.Pitch/Seconds;
            Aim->TorsoPitchRate = Sustained > 0. ? (Sight-Aim->PitchTorso).GetNormalized().Pitch/Sustained : 0.;
            Aim->EasingYawRate = (Sight-Aim->Torso).GetNormalized().Yaw/Seconds;
            Aim->YawStart = Now;
            Aim->YawTorso = Sight;
            DragYaw();
            return false;
        }
        // The twist takes longer to reach its rate than the pitch. Stop before the arms reach the end of their arc.
        if (Held < .195) { DragYaw(); return false; }
        const double Diagonal = Aim->YawStart-Aim->SampleStart, Sustained = Now-Aim->YawStart;
        const double TorsoYawRate = (Sight-Aim->YawTorso).GetNormalized().Yaw/Sustained;
        Aim->ReleaseArm = Pilot.GetWeaponAimDirection().Rotation();
        const FRotator Lead = (Aim->ReleaseArm-Sight).GetNormalized();
        Aim->LeadYaw = Lead.Yaw;
        Aim->LeadPitch = Lead.Pitch;
        UE_LOG(LogTemp,Display,TEXT("Parity free arms | %.4f s diagonal from pitch %+.2f | arm yaw %.2f pitch %.2f deg/s | torso sustained yaw %.2f deg/s over %.4f s, pitch %.2f deg/s over %.4f s, yaw %.2f from rest | lead %.2f / %.2f deg"),
            Diagonal,Aim->Torso.Pitch,Aim->ArmYawRate,Aim->ArmPitchRate,TorsoYawRate,Sustained,Aim->TorsoPitchRate,Aim->YawStart-Aim->PitchStart,
            Aim->EasingYawRate,Lead.Yaw,Lead.Pitch);
        auto Matches = [](double Measured,double Rate) { return FMath::Abs(Measured-Rate) < .65; };
        Verify(!Pilot.IsArmLocked() && Lead.Yaw>0. && Lead.Pitch>0. &&
            FMath::Abs(Aim->ReleaseArm.Pitch) < TimberWolf::PitchAxis.TorsoLimit &&
            Matches(TorsoYawRate,103.95) && Matches(Aim->TorsoPitchRate,76.7865) &&
            Matches(Aim->ArmYawRate,200.8125) && Matches(Aim->ArmPitchRate,200.8125),
            TEXT("free arms and torso reach each Elited diagonal slew rate"));
        Verify(Aim->EasingYawRate > 0. && Aim->EasingYawRate < 103.95-5.,
            TEXT("the torso eases up to its slew rate behind the free arms"));
        return true;
    },1.f);
    Measure(TEXT("torso settles on the free arms after mouse release"),[]{},[this,Aim,WorldStep,Verify]
    {
        if (!Pilot.GetWeaponAimDirection().Equals(Pilot.GetSightDirection(),.0001)) return false;
        const double Catchup = WorldTime()-StepWorldStart;
        // The torso closes on the held arm sight at its rate, then eases onto it: each frame it covers the
        // share of the remaining gap that the 0.14 s aim lag fitted to the live game allows.
        constexpr double ReferenceAimLag = .14;
        const double Step = WorldStep(), Share = 1.-FMath::Exp(-Step/ReferenceAimLag);
        FRotator Follower(Aim->ReleaseArm.Pitch-Aim->LeadPitch,Aim->ReleaseArm.Yaw-Aim->LeadYaw,0.);
        double Expected = 0.;
        for (int32 Frames = 0; Frames < 600 && !Follower.Vector().Equals(Aim->ReleaseArm.Vector(),.0001); ++Frames)
        {
            const FRotator Gap = (Aim->ReleaseArm-Follower).GetNormalized();
            auto Close = [Share,Step](double Remaining,double Rate)
            {
                return FMath::Clamp(FMath::Abs(Remaining) < .001 ? Remaining : Remaining*Share,-Rate*Step,Rate*Step);
            };
            Follower.Yaw += Close(Gap.Yaw,103.95);
            Follower.Pitch += Close(Gap.Pitch,76.7865);
            Expected += Step;
        }
        UE_LOG(LogTemp,Display,TEXT("Parity aim release | torso catches stationary arms in %.4f s, %.4f s expected from a lead of %.2f / %.2f deg"),
            Catchup,Expected,Aim->LeadYaw,Aim->LeadPitch);
        Verify(Pilot.GetWeaponAimDirection().Rotation().Equals(Aim->ReleaseArm,.02) &&
            FMath::Abs(Catchup-Expected)<=2.*WorldStep()+.002,TEXT("free arms hold the last point as the torso catches up"));
        return true;
    },2.5f);

    Tap(EKeys::G);
    const auto BeforeStops = MakeShared<FRotator>(FRotator::ZeroRotator);
    struct FLockedSlew { double From = -1., Until = -1., FromYaw = 0., UntilYaw = 0.; };
    const auto LockedSlew = MakeShared<FLockedSlew>();
    Measure(TEXT("drive the locked sight into both Elited torso stops"),[this,BeforeStops,Drag]
    {
        *BeforeStops = Pilot.GetSightDirection().Rotation();
        Drag();
    },[this,Drag,LockedSlew,Verify]
    {
        const double Held = WorldTime()-StepWorldStart;
        // A mouse that outruns the locked torso holds it at its rate. Time the yaw well clear of both the
        // start of the drag and the stop; the pitch stop is only a few degrees above the released arms.
        if (LockedSlew->From < 0. && Held >= .1) { LockedSlew->From = WorldTime(); LockedSlew->FromYaw = Pilot.GetTorsoYaw(); }
        if (LockedSlew->Until < 0. && Held >= .35) { LockedSlew->Until = WorldTime(); LockedSlew->UntilYaw = Pilot.GetTorsoYaw(); }
        if (Held < 2.) { Drag(); return false; }
        const double Yaw = Pilot.GetTorsoYaw(), Pitch = Pilot.GetSightDirection().Rotation().Pitch;
        const double Sustained = LockedSlew->Until-LockedSlew->From;
        const double Rate = Sustained > 0. ? (LockedSlew->UntilYaw-LockedSlew->FromYaw)/Sustained : 0.;
        UE_LOG(LogTemp,Display,TEXT("Parity torso stops | locked yaw %.3f, pitch %.3f deg | sustained locked yaw %.2f deg/s over %.4f s from %.2f deg"),
            Yaw,Pitch,Rate,Sustained,LockedSlew->FromYaw);
        Verify(Pilot.IsArmLocked() && FMath::Abs(Yaw-99.75) < .03 && FMath::Abs(Pitch-31.5) < .03,
            TEXT("Twist X extends both positive torso stops on the Timber Wolf"));
        Verify(LockedSlew->UntilYaw < 99.75-1. && FMath::Abs(Rate-103.95) < .65,
            TEXT("a saturated drag holds the locked torso at its Elited twist rate"));
        return true;
    },3.f);
    ExpectMotion(TEXT("the last of the drag runs out against the stops"),[this]
    {
        return WorldTime()-StepWorldStart >= 1.;
    },2.f);
    ExpectMotion(TEXT("restore the cockpit sight after the stop measurements"),[this,BeforeStops]
    {
        return SteerSight(*BeforeStops) < .03 && Hand.IsSettled(.03);
    },4.f);
    Tap(EKeys::G);

    Do([this,Verify]
    {
        const FVector SpawnPosition = Range.GetArena()->GetSite(TEXT("PilotStart")) + FVector(0.,0.,ARangeWalker::StandingHalfHeight()+2.);
        Verify(Pilot.TeleportTo(SpawnPosition, FRotator::ZeroRotator), TEXT("cruise comparison starts in the clear Canyon lane"));
    });
    struct FCruiseReading { FKey Key; double Throttle; double RoadKph; };
    for (const FCruiseReading Reading : {FCruiseReading{EKeys::NumPadOne,.1,15.},
            FCruiseReading{EKeys::NumPadFive,.5,44.3}, FCruiseReading{EKeys::NumPadNine,.9,73.5},
            FCruiseReading{EKeys::NumPadFive,-.5,-32.6}})
    {
        if (Reading.Throttle < 0.)
        {
            Tap(EKeys::X);
            Wait(1.7f);
        }
        Tap(Reading.Key);
        if (Reading.Throttle < 0.) Tap(EKeys::Decimal);
        if (Reading.Throttle == .5)
        {
            Wait(.13f);
            Capture(TEXT("HUD-ThrottleChange.png"));
        }
        Wait(1.3f);
        Do([this,Reading,Verify]
        {
            const double Kph = Pilot.GetSpeed() * .036;
            const double Pointer = TimberWolf::ThrottleForSpeedFraction(Pilot.GetSpeedFraction());
            const double ElitedKph = Reading.RoadKph*ClassicSpeedScale;
            UE_LOG(LogTemp,Display,TEXT("Parity cruise | command %.0f%% | %.2f km/h (factory %.1f, Elited %.2f), pointer %.3f"),
                Reading.Throttle*100.,Kph,Reading.RoadKph,ElitedKph,Pointer);
            Verify(FMath::Abs(Pilot.GetThrottle()-Reading.Throttle) < .001 && FMath::Abs(Kph-ElitedKph) < .45*ClassicSpeedScale &&
                FMath::Abs(Pointer-Reading.Throttle) < .002,TEXT("the Elited cruise speed and the two tape markers agree"));
        });
        if (Reading.Throttle == .5) Capture(TEXT("HUD-ThrottleSettled.png"));
    }
    Tap(EKeys::X);
}
