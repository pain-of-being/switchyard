#include "Components/StaticMeshComponent.h"

void FRangeControlSmoke::ScriptSensorCover()
{
    struct FDrill
    {
        FTransform Original;
        TArray<TPair<ARangeWalker*, FVector>> OtherTargets;
        UStaticMeshComponent* Ridge = nullptr;
        FVector Forward = FVector::ForwardVector;
        double Slope = .35;
        double TriggerAt = 0.;
        bool HadTick = false;
        bool ClearLane = false;
        bool LostDetails = false;
    };
    const auto Drill = MakeShared<FDrill>();
    const auto Place = [this, Drill](double Meters)
    {
        const FVector Offset = (Drill->Forward + FVector::UpVector * Drill->Slope) * (100. * Meters);
        Target.SetActorLocationAndRotation(Pilot.GetActorLocation() + Offset, (-Drill->Forward).Rotation(),
            false, nullptr, ETeleportType::TeleportPhysics);
    };
    const auto OnSkin = [this](ERegion Region)
    {
        const FVector Eye = Pilot.GetSightOrigin(), Point = Target.GetRegionCenter(Region);
        return Range.TraceRange(Eye, Point + (Point - Eye).GetSafeNormal() * 150., &Pilot);
    };
    const auto PutRidge = [this, Drill](bool Full)
    {
        const FVector Eye = Pilot.GetSightOrigin();
        const FVector Hull = Target.GetRegionCenter(ERegion::Hull) - Eye;
        const FVector Head = Target.GetRegionCenter(ERegion::Cockpit) - Eye;
        const double Depth = FVector::DotProduct(Hull, Drill->Forward) * .65;
        const double HullHeight = Eye.Z + Depth * Hull.Z / FVector::DotProduct(Hull, Drill->Forward);
        const double HeadHeight = Eye.Z + Depth * Head.Z / FVector::DotProduct(Head, Drill->Forward);
        const double Top = (HullHeight + HeadHeight) * .5 + (Full ? 1500. : 0.);
        const FVector Plane = Eye + Drill->Forward * Depth;
        // This rendered 50 m-wide crest uses the same visibility channel as map cover.
        Drill->Ridge->SetWorldTransform(FTransform(Drill->Forward.Rotation(), FVector(Plane.X, Plane.Y, Top - 15000.),
            FVector(.12, 50., 300.)), false, nullptr, ETeleportType::TeleportPhysics);
        Drill->Ridge->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Drill->Ridge->SetVisibility(true);
    };
    const auto ClearRidge = [Drill]
    {
        Drill->Ridge->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Drill->Ridge->SetVisibility(false);
    };
    const auto AimUpper = [this]
    {
        const FRotator Aim = (Target.GetRegionCenter(ERegion::Cockpit) - Pilot.GetSightOrigin()).Rotation();
        const double Error = SteerSight(Aim);
        const FRangeContact Hit = Pilot.GetAimContact(Range, false);
        return Error < .04 && Hand.IsSettled(.025) && Hit.Walker == &Target && Hit.Region == ERegion::Cockpit;
    };
    const auto PressTarget = [this, Drill]
    {
        Drill->TriggerAt = WorldTime();
        Input(EKeys::R, IE_Pressed, 1.f);
        Input(EKeys::R, IE_Released, 0.f);
    };
    const auto Readout = [this]
    {
        return Pilot.GetSelectedContact() == &Target && Pilot.IsSensorContact(&Target) &&
            Pilot.GetTargetScanFraction() == 1. && Pilot.GetContactInfoLevel() == 5;
    };
    const auto CheckTiming = [this, Drill, Readout](double Duration, bool CaptureProgress)
    {
        ExpectMotion(TEXT("an active sensor return advances at its range-band rate before revealing the paper doll"),
            [this, Drill, Duration]
            {
                const double Age = WorldTime() - Drill->TriggerAt;
                const double Progress = Pilot.GetTargetScanFraction();
                return Age >= .45 && Age < .65 && Pilot.GetSelectedContact() == &Target && Progress > 0. &&
                    Progress < 1. && FMath::Abs(Progress * Duration - Age) < .07 && Pilot.GetReadoutIntro() == 0.f;
            }, .75f);
        if (CaptureProgress) Capture(TEXT("SensorCover-Scanning.png"));
        ExpectMotion(TEXT("the complete scan starts the readout animation at the measured time"), [this, Drill, Duration, Readout]
        {
            if (!Readout()) return false;
            const double Age = WorldTime() - Drill->TriggerAt;
            const float Intro = Pilot.GetReadoutIntro();
            if (FMath::Abs(Age - Duration) > .08 || Intro >= .8f) return false;
            UE_LOG(LogTemp, Display, TEXT("Sensor cover | scan complete %.3f s (%.1f expected), intro %.3f"), Age, Duration, Intro);
            return true;
        }, static_cast<float>(Duration + .15));
        ExpectMotion(TEXT("the four-frame target readout finishes appearing"), [this, Readout]
        {
            return Readout() && Pilot.GetReadoutIntro() == 1.f;
        }, .35f);
    };

    Tap(EKeys::Comma);
    Tap(EKeys::Eight);
    Do([this, Drill, Place, OnSkin, PutRidge]
    {
        Drill->Original = Target.GetActorTransform();
        Drill->HadTick = Target.IsActorTickEnabled();
        Target.SetActorTickEnabled(false);
        Target.ResetTarget();
        for (auto* Other : Range.GetHostiles())
            if (Other && Other != &Target)
            {
                Drill->OtherTargets.Emplace(Other, Other->GetActorLocation());
                Other->SetActorLocation(Pilot.GetActorLocation() + FVector(0., 180000., 0.));
            }
        const FVector Facing = Pilot.GetSightDirection().GetSafeNormal2D();
        for (double Yaw : {0., 25., -25., 50., -50.})
        {
            Drill->Forward = Facing.RotateAngleAxis(Yaw, FVector::UpVector);
            for (double Slope : {.25, .4, .6})
            {
                Drill->Slope = Slope;
                Drill->ClearLane = true;
                for (double Distance : {200., 520., 400.})
                {
                    Place(Distance);
                    const auto Hit = OnSkin(ERegion::Cockpit);
                    if (Hit.Walker != &Target || Hit.Region != ERegion::Cockpit) Drill->ClearLane = false;
                }
                if (Drill->ClearLane) break;
            }
            if (Drill->ClearLane) break;
        }
        // Game modes are hidden actors. Give the crest a visible actor so pixels and sensor rays agree.
        AActor* Crest = Range.GetWorld()->SpawnActor<AActor>();
        Drill->Ridge = NewObject<UStaticMeshComponent>(Crest, TEXT("SensorDrillRidge"));
        Crest->SetRootComponent(Drill->Ridge);
        Crest->AddInstanceComponent(Drill->Ridge);
        Drill->Ridge->SetMobility(EComponentMobility::Movable);
        Drill->Ridge->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
        if (auto* Stone = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/LocalPlaytests/ClassicCanyon2017/Materials/MI_RC_forestcolony_cliff_strata_b.MI_RC_forestcolony_cliff_strata_b")))
            Drill->Ridge->SetMaterial(0, Stone);
        Drill->Ridge->SetCollisionResponseToAllChannels(ECR_Ignore);
        Drill->Ridge->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        Drill->Ridge->RegisterComponent();
        PutRidge(false);
    });
    ExpectMotion(TEXT("the imported Canyon and native head are present at a 400 m ridge peek"), [this, Drill, OnSkin]
    {
        const auto Hull = OnSkin(ERegion::Hull), Upper = OnSkin(ERegion::Cockpit);
        return Drill->ClearLane && Range.GetWorld()->GetMapName().Contains(TEXT("CanyonNetwork2017")) &&
            Target.GetChassisMesh()->GetSkinnedAsset() && Drill->Ridge->IsVisible() && !Drill->Ridge->GetOwner()->IsHidden() &&
            FMath::Abs(FVector::Dist2D(Pilot.GetActorLocation(), Target.GetActorLocation()) - 40000.) < 2. &&
            Hull.bWorld && Hull.Surface == Drill->Ridge && Upper.Walker == &Target && Upper.Region == ERegion::Cockpit;
    }, .4f);
    ExpectMotion(TEXT("the live sight ray hits the exposed native cockpit above the ridge"), AimUpper, 3.f);
    Do(PressTarget);
    ExpectMotion(TEXT("R acquires the upper armor while the hull ray ends on map collision"), [this]
    {
        return Pilot.GetSelectedContact() == &Target && Pilot.IsSensorContact(&Target);
    }, .2f);
    CheckTiming(4.5, true);
    Capture(TEXT("SensorCover-Partial.png"));

    // Separately exercise the band transition even if a regression prevented acquisition over cover.
    Do(ClearRidge);
    Do([this, PressTarget] { if (Pilot.GetSelectedContact() != &Target) PressTarget(); });
    ExpectMotion(TEXT("the visible contact has a fully open readout before crossing 500 m"), [this, Readout]
    {
        return Readout() && Pilot.GetReadoutIntro() == 1.f;
    }, 5.1f);
    Do([Drill, Place] { Place(520.); Drill->LostDetails = false; });
    ExpectMotion(TEXT("continuous observation keeps the paper doll through every frame at 520 m"), [this, Drill, Readout]
    {
        if (!Readout() || Pilot.GetReadoutIntro() != 1.f) Drill->LostDetails = true;
        return !Drill->LostDetails && WorldTime() - StepWorldStart >= .30;
    }, .45f);
    Do([PutRidge] { PutRidge(true); });
    ExpectMotion(TEXT("target decay holds the selected contact and its open readout through a brief break in sight"), [this]
    {
        return Pilot.GetSelectedContact() == &Target && !Pilot.IsSensorContact(&Target) && Pilot.IsContactHeld(&Target) &&
            Pilot.TracksContact(&Target) && Pilot.GetTargetScanFraction() == 1. && Pilot.GetReadoutIntro() == 1.f;
    }, .16f);
    Do([ClearRidge, Drill] { ClearRidge(); Drill->LostDetails = false; });
    ExpectMotion(TEXT("the paper doll is fully open on the first return after a brief break"), [this, Readout, Drill]
    {
        if (!Pilot.IsSensorContact(&Target) || Pilot.GetTargetScanFraction() == 0.) return false;
        Drill->LostDetails |= !Readout() || Pilot.GetReadoutIntro() != 1.f;
        return !Drill->LostDetails;
    }, .18f);
    Do([this, Drill, PutRidge] { PutRidge(true); Drill->TriggerAt = WorldTime(); Drill->LostDetails = false; });
    ExpectMotion(TEXT("solid cover blocks every native section, and the target is lost with its scan, marker detail and armor readout when the target decay runs out"), [this, Drill]
    {
        for (auto Region : MechChassis::AllRegions)
        {
            const auto Hit = Range.TraceRange(Pilot.GetSightOrigin(), Target.GetRegionCenter(Region), &Pilot);
            if (!Hit.bWorld || Hit.Surface != Drill->Ridge) return false;
        }
        const double Age = WorldTime() - Drill->TriggerAt;
        if (Pilot.GetSelectedContact() == &Target)
        {
            // The held target keeps its readout. It may not outlast the decay.
            Drill->LostDetails |= Age > RangeSensors::TargetDecaySeconds + .2 || Pilot.IsSensorContact(&Target) ||
                (Pilot.IsContactHeld(&Target) && Pilot.GetTargetScanFraction() != 1.);
            return false;
        }
        Drill->LostDetails |= Age < RangeSensors::TargetDecaySeconds - .1;
        if (Drill->LostDetails) return false;
        UE_LOG(LogTemp, Display, TEXT("Sensor cover | target decay %.3f s (%.1f expected)"), Age, RangeSensors::TargetDecaySeconds);
        return !Pilot.HasSelectedTarget() && !Pilot.TracksContact(&Target) && Pilot.GetTargetScanFraction() == 0. &&
            Pilot.GetReadoutIntro() == 0.f && Pilot.GetContactInfoLevel() == 1;
    }, static_cast<float>(RangeSensors::TargetDecaySeconds + .5));
    Capture(TEXT("SensorCover-Hidden.png"));
    Tap(EKeys::Comma);
    Do(PressTarget);
    ExpectMotion(TEXT("R cannot select through the solid ridge"), [this]
    {
        return !Pilot.GetSelectedContact() && !Pilot.HasSelectedTarget() && Pilot.GetTargetScanFraction() == 0.;
    }, .25f);
    ExpectMotion(TEXT("the hidden observation fully ages out with no paper doll"), [this, Drill]
    {
        return WorldTime() - Drill->TriggerAt >= 7.15 && !Pilot.GetSelectedContact() && !Pilot.IsSensorContact(&Target) &&
            Pilot.GetTargetScanFraction() == 0. && Pilot.GetReadoutIntro() == 0.f;
    }, 7.4f);
    Do([Place, ClearRidge] { ClearRidge(); Place(200.); });
    ExpectMotion(TEXT("the pilot reacquires the native cockpit sightline at 200 m"), AimUpper, 3.f);
    Do(PressTarget);
    CheckTiming(2., false);
    Do([this, Drill]
    {
        Drill->Ridge->GetOwner()->Destroy();
        Target.SetActorTransform(Drill->Original, false, nullptr, ETeleportType::TeleportPhysics);
        Target.SetActorTickEnabled(Drill->HadTick);
        for (const auto& Other : Drill->OtherTargets) Other.Key->SetActorLocation(Other.Value);
    });
}
