#include "Components/CapsuleComponent.h"
#include "CanyonRoster2017.h"

// Included by RangeSmokeCheck.cpp. A collision-only course above the playable map.
void FRangeControlSmoke::ScriptMovement()
{
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeCanyonGrasshopperEdge")))
    {
        // 12v12 seed 731109480, seat 22 at 220 s. The capsule touched the side of
        // a rock edge (normal Z 0.092) whose top triangle had normal Z 0.875.
        const FVector Edge(23017.3, -38801.3, 2862.5);
        Expect(TEXT("the recorded Grasshopper fit is available on October 2017 Canyon"), [this]
        {
            if (!Range.GetWorld()->GetMapName().EndsWith(TEXT("CanyonNetwork2017"))) return false;
            for (const auto& Build : CanyonAI2017::GetCurated2017Roster())
                if (FCStringAnsi::Strcmp(Build.Name, "GHR-5P 5xLL") == 0)
                    return Pilot.EquipBattleFit(Build.Loadout, Build.Groups);
            return false;
        });
        Do([this, Edge]
        {
            Pilot.SetActorLocationAndRotation(Edge, FRotator(0., 86.86, 0.), false, nullptr, ETeleportType::TeleportPhysics);
            Number = Pilot.GetSupportedSubstepSeconds();
        });
        ExpectMotion(TEXT("neutral gravity takes the Grasshopper off the rock edge or onto a lower foothold"), [this, Edge]
        {
            const double Drop = Edge.Z - Pilot.GetActorLocation().Z;
            return !Sys().bJets && (Drop > 100. ||
                (Drop > 10. && Sys().bGrounded && Pilot.GetSupportedSubstepSeconds() - Number >= .2));
        }, 3.f);
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeCanyonVictorSlide")))
    {
        // Recorded capsule center and leg yaw of seat 3 at 69.25 s, Canyon 2v2 seed 30175529.
        const FVector Start(-11359.8, 20234.5, 3903.6);
        Do([this, Start]
        {
            for (const auto& Build : CanyonAI2017::GetCurated2017Roster())
                if (FCStringAnsi::Strcmp(Build.Name, "VTR-DS 2xPPC + Gauss") == 0)
                {
                    Pilot.EquipBattleFit(Build.Loadout, Build.Groups);
                    break;
                }
            Pilot.SetActorLocationAndRotation(Start, FRotator(0., 27.24, 0.), false, nullptr, ETeleportType::TeleportPhysics);
            Mark = WorldTime();
        });
        Expect(TEXT("the Victor slope incident uses the surveyed Canyon map and the recorded fit"), [this]
        {
            return Range.GetWorld()->GetMapName().EndsWith(TEXT("CanyonNetwork2017")) &&
                   Pilot.IsDragonSlayer() && Pilot.HasJumpJets();
        });
        ExpectMotion(TEXT("without jets the Victor reaches lower support or slides two metres clear of the recorded steep face"), [this, Start]
        {
            const FVector At = Pilot.GetActorLocation();
            const double Drop = Start.Z - At.Z;
            return !Sys().bJets && FVector::DistSquared2D(At, Start) > FMath::Square(100.) &&
                (Drop > 200. || (Drop > 100. && Sys().bGrounded));
        }, 5.f);
        Do([this, Start]
        {
            const FVector At = Pilot.GetActorLocation();
            UE_LOG(LogTemp, Display, TEXT("Canyon slope recovery | elapsed %.3f | drop %.1f | planar %.1f | jets %d | grounded %d | vz %.1f | position %s"),
                WorldTime() - Mark, Start.Z - At.Z, FVector::Dist2D(Start, At), int32(Sys().bJets),
                int32(Sys().bGrounded), Sys().VerticalSpeed, *At.ToCompactString());
        });
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeCanyonLocustSpot")))
    {
        // Capsule center and leg heading recorded at 3 s in 8v8 seed 97261125, seat 12.
        const FVector Pocket(12141., -81429.6, 473.1);
        Do([this, Pocket]
        {
            for (const auto& Build : CanyonAI2017::GetCurated2017Roster())
            {
                if (FCStringAnsi::Strcmp(Build.Name, "LCT-1E 6xML Poker") != 0) continue;
                Pilot.EquipBattleFit(Build.Loadout, Build.Groups);
                break;
            }
            Pilot.SetActorLocationAndRotation(Pocket, FRotator(0., 70., 0.), false, nullptr, ETeleportType::TeleportPhysics);
            Mark = WorldTime();
        });
        Expect(TEXT("the original no-jet six-laser Locust is on October 2017 Canyon"), [this]
        {
            return Range.GetWorld()->GetMapName().EndsWith(TEXT("CanyonNetwork2017")) && !Pilot.HasJumpJets() &&
                Arms().GetLoadout().SameChassis(Armory::LocustStock) && Arms().GetLoadout().WeaponCount() == 6;
        });
        ExpectMotion(TEXT("the Locust finds support at the recorded canyon rock without jumping"), [this]
        {
            return WorldTime() - Mark > .3 && Sys().bGrounded && !Sys().bJets && FMath::Abs(Sys().VerticalSpeed) < 1.;
        }, 2.f);
        Do([this]{ Spot = Pilot.GetActorLocation(); Mark = WorldTime(); Count = 0; });
        Press(EKeys::W);
        ExpectMotion(TEXT("the Locust can drive clear of the recorded rock using only its legs"), [this]
        {
            const double Age = WorldTime() - Mark;
            // First try the recorded heading. If blocked, back out along the approach,
            // then turn away and drive forward as a player can do from rest.
            if (Age > 1.5 && Count == 0)
            {
                Input(EKeys::W, IE_Released, 0.f);
                Input(EKeys::X, IE_Pressed, 1.f); Input(EKeys::X, IE_Released, 0.f);
                Input(EKeys::S, IE_Pressed, 1.f);
                ++Count;
            }
            if (Age > 4.5 && Count == 1)
            {
                Input(EKeys::S, IE_Released, 0.f);
                Input(EKeys::X, IE_Pressed, 1.f); Input(EKeys::X, IE_Released, 0.f);
                Input(EKeys::A, IE_Pressed, 1.f);
                ++Count;
            }
            if (Age > 5.8 && Count == 2)
            {
                Input(EKeys::A, IE_Released, 0.f);
                Input(EKeys::W, IE_Pressed, 1.f);
                ++Count;
            }
            return Sys().bGrounded && !Sys().bJets && FMath::Abs(Pilot.GetSpeed()) > 30. &&
                FVector::Dist2D(Pilot.GetActorLocation(), Spot) > 1000.;
        }, 11.f);
        Do([this, Pocket]{ UE_LOG(LogTemp, Display, TEXT("Locust rock | escaped %.1f cm | grounded %d | jets %d | position %s"),
            FVector::Dist2D(Pilot.GetActorLocation(), Pocket), Sys().bGrounded, Sys().bJets, *Pilot.GetActorLocation().ToString()); });
        Lift(EKeys::W); Lift(EKeys::S); Lift(EKeys::A);
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeCanyonRoad")))
    {
        Expect(TEXT("the road drive runs on October 2017 Canyon"), [this]
        {
            return Range.GetWorld()->GetMapName().EndsWith(TEXT("CanyonNetwork2017")) &&
                Range.GetArena() && Range.GetArena()->HasSite(TEXT("ClassicSpanDeck"));
        });
        // The two tracks meet different rock facets along the actual western span.
        // Starting both on natural ground catches a change at the approach as well as the deck.
        for (bool bNorth : {true, false})
        {
            const FVector Start = bNorth ? FVector(27980.,-73380.,0.) : FVector(26050.,-90800.,0.);
            const double Heading = bNorth ? -95.7106 : 84.2894;
            Do([this, Start, Heading]
            {
                FHitResult Road;
                if (Range.GetWorld()->LineTraceSingleByObjectType(Road, Start+FVector(0,0,15000.),
                    Start-FVector(0,0,2000.), FCollisionObjectQueryParams(ECC_WorldStatic),
                    FCollisionQueryParams(SCENE_QUERY_STAT(CanyonRoadStart),false,&Pilot)))
                    Pilot.SetActorLocationAndRotation(Road.ImpactPoint+FVector(0,0,Pilot.ActualHalfHeight()+95.),
                        FRotator(0.,Heading,0.),false,nullptr,ETeleportType::TeleportPhysics);
            });
            ExpectMotion(TEXT("the pilot settles on the surveyed entrance"),[this,Start]
            {
                return Sys().bGrounded && FVector::DistSquared2D(Pilot.GetActorLocation(),Start)<100.;
            },2.f);
            Tap(EKeys::NumPadFour);
            struct FRoadTravel
            {
                bool bSawRock = false;
                double PeakRootRise = 0., PeakEyeRise = 0., PeakRootSpeed = 0., PeakEyeSpeed = 0.;
                double PreviousRoot = 0., PreviousEye = 0., PreviousTime = 0.;
            };
            auto Travel = MakeShared<FRoadTravel>();
            ExpectMotion(bNorth ? TEXT("leg power crosses the entire western bridge and returns to natural ground") :
                TEXT("leg power clears the southern rock seam"),[this,bNorth,Travel]
            {
                const FVector P=Pilot.GetActorLocation();
                const double Eye = Pilot.GetSightOrigin().Z;
                const double Now = WorldTime();
                const double Dt = Now - Travel->PreviousTime;
                if (Travel->PreviousTime > 0. && Dt > UE_SMALL_NUMBER)
                {
                    const double RootRise = P.Z - Travel->PreviousRoot;
                    const double EyeRise = Eye - Travel->PreviousEye;
                    Travel->PeakRootRise = FMath::Max(Travel->PeakRootRise, RootRise);
                    Travel->PeakEyeRise = FMath::Max(Travel->PeakEyeRise, EyeRise);
                    Travel->PeakRootSpeed = FMath::Max(Travel->PeakRootSpeed, RootRise / Dt);
                    Travel->PeakEyeSpeed = FMath::Max(Travel->PeakEyeSpeed, EyeRise / Dt);
                }
                Travel->PreviousRoot = P.Z;
                Travel->PreviousEye = Eye;
                Travel->PreviousTime = Now;
                const double Foot=P.Z-Pilot.ActualHalfHeight();
                FHitResult Support;
                if (!Range.GetWorld()->LineTraceSingleByObjectType(Support,FVector(P.X,P.Y,Foot+400.),
                    FVector(P.X,P.Y,Foot-650.),FCollisionObjectQueryParams(ECC_WorldStatic),
                    FCollisionQueryParams(SCENE_QUERY_STAT(CanyonRoadSupport),false,&Pilot)) || !Support.GetActor()) return false;
                if (Support.GetActor()->ActorHasTag(TEXT("CanyonScenery"))) Travel->bSawRock = true;
                return Travel->bSawRock && !Sys().bJets && (bNorth ?
                    P.Y < -90000. && Support.GetActor()->ActorHasTag(TEXT("CanyonGround")) :
                    P.Y > -84450. && Support.GetActor()->ActorHasTag(TEXT("CanyonScenery")));
            },bNorth?32.f:20.f);
            Expect(TEXT("the chassis and cockpit climb the rock without a single-frame step pop"), [this,bNorth,Travel]
            {
                UE_LOG(LogTemp, Display, TEXT("Road rise | %s %s | root %.2f cm, %.0f cm/s | cockpit %.2f cm, %.0f cm/s"),
                    Pilot.GetChassisLabel(), bNorth ? TEXT("whole bridge") : TEXT("south rocks"),
                    Travel->PeakRootRise, Travel->PeakRootSpeed, Travel->PeakEyeRise, Travel->PeakEyeSpeed);
                // At the 40% throttle detent this allows up to 33 cm of climb per 60 Hz frame.
                // Express the limit in cm/s so the same drive is checked at every frame rate.
                constexpr double MaxClimbSpeed = 2000.;
                return Travel->PeakRootSpeed > 0. && Travel->PeakEyeSpeed > 0. &&
                    Travel->PeakRootSpeed <= MaxClimbSpeed && Travel->PeakEyeSpeed <= MaxClimbSpeed;
            }, 0.f);
            Tap(EKeys::X);
            ExpectMotion(TEXT("the pilot stops before changing entrances"),[this]{return FMath::Abs(Pilot.GetSpeed())<1.f;},4.f);
        }
        return;
    }
    const FVector Origin = Pilot.GetActorLocation() + FVector(0., 0., 14000.);
    const double HalfHeight = Pilot.ActualHalfHeight();
    const auto Blocks = MakeShared<TArray<TWeakObjectPtr<UBoxComponent>>>();
    auto Box = [this, Origin, Blocks](FVector Center, FVector Extent, FRotator Rotation = FRotator::ZeroRotator)
    {
        auto* Part = NewObject<UBoxComponent>(&Range);
        Part->SetBoxExtent(Extent);
        Part->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Part->SetCollisionObjectType(ECC_WorldStatic);
        Part->SetCollisionResponseToAllChannels(ECR_Ignore);
        Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        Part->SetWorldLocationAndRotation(Origin + Center, Rotation);
        Part->RegisterComponent();
        Blocks->Add(Part);
        return Part;
    };
    auto Place = [this, Origin, HalfHeight](double X, double Y, double FootZ, double Yaw = 0.)
    {
        Pilot.SetActorLocationAndRotation(Origin + FVector(X, Y, FootZ + HalfHeight),
            FRotator(0., Yaw, 0.), false, nullptr, ETeleportType::TeleportPhysics);
    };
    auto Local = [this, Origin, HalfHeight]
    {
        return Pilot.GetActorLocation() - Origin - FVector(0., 0., HalfHeight);
    };
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeJetSlopeContact")))
    {
        // Flat approach, one 65-degree plane and a contiguous 15 m shelf.
        // Both runs start on the same line and use the same full-throttle approach and full tank.
        const double FaceAngle = FMath::DegreesToRadians(65.);
        const double Shelf = 1500., Run = Shelf / FMath::Tan(FaceAngle);
        auto Face = MakeShared<UBoxComponent*>(nullptr);
        Do([Box, FaceAngle, Shelf, Run, Face]
        {
            Box(FVector(6000., 0., -60.), FVector(17000., 3000., 60.));
            *Face = Box(FVector(Run * .5 + 30. * FMath::Sin(FaceAngle), 0., Shelf * .5 - 30. * FMath::Cos(FaceAngle)),
                FVector(Shelf * .5 / FMath::Sin(FaceAngle), 1400., 30.), FRotator(65., 0., 0.));
            Box(FVector(Run + 7500., 0., Shelf * .5), FVector(7500., 1400., Shelf * .5));
        });
        struct FContactRun
        {
            FVector Launch = FVector::ZeroVector;
            double LaunchTime = 0., LaunchSpeed = 0., LaunchFuel = 0., ApproachSpeed = 0., ContactSince = -1.;
            double Apex = 0., ApexTime = 0., MaxRange = 0., BurnTime = 0., BurnRange = 0.;
            double CrestTime = -1., CrestClearance = -1., EndTime = 0., EndRange = 0.;
            int32 PoweredNearFace = 0;
            bool SawThrust = false;
        };
        auto NearFace = [this, Face]
        {
            const auto* Body = CastChecked<UCapsuleComponent>(Pilot.GetRootComponent());
            const double Radius = Body->GetScaledCapsuleRadius();
            const FVector ToeCenter = Pilot.GetActorLocation() - FVector(0., 0., Pilot.ActualHalfHeight() - Radius);
            const FVector LocalToe = (*Face)->GetComponentTransform().InverseTransformPosition(ToeCenter);
            const FVector Ext = (*Face)->GetUnscaledBoxExtent();
            // Distance to the finite upper face from the sphere making up the rounded sole.
            return FMath::Abs(LocalToe.X) <= Ext.X && FMath::Abs(LocalToe.Y) <= Ext.Y &&
                FMath::Abs(LocalToe.Z - Ext.Z - Radius) < 6.;
        };
        const auto Pairs = MakeShared<TArray<TSharedRef<FContactRun>>>();
        for (bool Late : {false, true})
        {
            const auto R = MakeShared<FContactRun>();
            Pairs->Add(R);
            Do([Place]{ Place(-3800., 0., 8.); });
            ExpectMotion(TEXT("slope approach starts grounded and stationary with a full jet tank"), [this]
            {
                return Pilot.HasJumpJets() && Sys().bGrounded && FMath::Abs(Pilot.GetSpeed()) < 1. && Sys().Fuel > .995;
            }, 9.f);
            Press(EKeys::W);
            ExpectMotion(Late ? TEXT("late ignition follows a sustained stop against the face") :
                TEXT("early ignition begins at the first loaded contact with approach speed"), [this, R, NearFace, Late]
            {
                const double Speed = FMath::Abs(Pilot.GetSpeed());
                R->ApproachSpeed = FMath::Max(R->ApproachSpeed, Speed);
                if (!NearFace()) { R->ContactSince = -1.; return false; }
                if (R->ContactSince < 0.) R->ContactSince = WorldTime();
                if (Late && (WorldTime() - R->ContactSince < .65 || Speed > .2 * R->ApproachSpeed)) return false;
                if (!Late && (Speed < .75 * R->ApproachSpeed || Speed < 600.)) return false;
                R->Launch = Pilot.GetActorLocation();
                R->LaunchSpeed = Speed;
                R->LaunchFuel = Sys().Fuel;
                R->LaunchTime = WorldTime();
                Input(EKeys::SpaceBar, IE_Pressed, 1.f);
                return true;
            }, 12.f);
            ExpectMotion(TEXT("the powered slope pass ends in a landing after burnout"), [this, Local, NearFace, R, Shelf, Run]
            {
                const double T = WorldTime() - R->LaunchTime;
                const FVector Delta = Pilot.GetActorLocation() - R->Launch;
                R->MaxRange = FMath::Max(R->MaxRange, Delta.X);
                if (Delta.Z > R->Apex) { R->Apex = Delta.Z; R->ApexTime = T; }
                if (Sys().bJets)
                {
                    R->SawThrust = true;
                    if (NearFace()) ++R->PoweredNearFace;
                    R->BurnTime = T;
                    R->BurnRange = Delta.X;
                }
                if (R->CrestTime < 0. && Local().X >= Run && Local().Z >= Shelf)
                {
                    R->CrestTime = T;
                    R->CrestClearance = Local().Z - Shelf;
                }
                R->EndTime = T;
                R->EndRange = Delta.X;
                return R->SawThrust && !Sys().bJets && Sys().bGrounded;
            }, 7.f);
            Do([this, R, Late]
            {
                UE_LOG(LogTemp, Display, TEXT("JetSlopeRun | %s | launch t=%.3f xyz=(%.1f,%.1f,%.1f) fuel=%.3f speed=%.1f approach=%.1f contact_s=%.3f | powered_near_samples=%d burn_s=%.3f burn_dx_cm=%.1f | apex_cm=%.1f apex_s=%.3f crest_s=%.3f clearance_cm=%.1f max_dx_cm=%.1f landing_s=%.3f landing_dx_cm=%.1f"),
                    Late ? TEXT("late") : TEXT("early"), R->LaunchTime, R->Launch.X, R->Launch.Y, R->Launch.Z, R->LaunchFuel,
                    R->LaunchSpeed, R->ApproachSpeed, R->LaunchTime - R->ContactSince, R->PoweredNearFace, R->BurnTime, R->BurnRange,
                    R->Apex, R->ApexTime, R->CrestTime, R->CrestClearance, R->MaxRange, R->EndTime, R->EndRange);
            });
            Lift(EKeys::SpaceBar);
            Lift(EKeys::W);
            Tap(EKeys::X);
            ExpectMotion(TEXT("the pilot brakes before repositioning"), [this]{ return FMath::Abs(Pilot.GetSpeed()) < 1.; }, 6.f);
        }
        Expect(TEXT("earlier ignition carries more momentum over the same rock with equal vertical thrust"), [Pairs]
        {
            const auto& Early = *(*Pairs)[0];
            const auto& Late = *(*Pairs)[1];
            return Early.PoweredNearFace > 0 && Late.PoweredNearFace > 0 && Early.CrestTime > 0. && Late.CrestTime > 0. &&
                FMath::Abs(Early.LaunchFuel - Late.LaunchFuel) < .01 && FMath::Abs(Early.Apex - Late.Apex) < 30. &&
                Early.BurnRange > Late.BurnRange + 200. && Early.EndRange > Late.EndRange + 300.;
        });
        Do([Box, Place]
        {
            // The second lane uses a perpendicular, 60 m vertical wall: thrust cannot crest it.
            Box(FVector(100., 2050., 3000.), FVector(100., 650., 3000.));
            Place(-3800., 2050., 8.);
        });
        ExpectMotion(TEXT("the perpendicular wall approach starts at rest with full fuel"), [this]
        {
            return Sys().bGrounded && Sys().Fuel > .995 && FMath::Abs(Pilot.GetSpeed()) < 1.;
        }, 9.f);
        Press(EKeys::W);
        ExpectMotion(TEXT("the pilot ignites against the wall at running speed"), [this, Local]
        {
            const double Radius = CastChecked<UCapsuleComponent>(Pilot.GetRootComponent())->GetScaledCapsuleRadius();
            if (FMath::Abs(Local().X + Radius) > 6. || Pilot.GetSpeed() < 600.) return false;
            Number = Pilot.GetSpeed();
            Spot = Pilot.GetActorLocation();
            Mark = WorldTime();
            Input(EKeys::SpaceBar, IE_Pressed, 1.f);
            return true;
        }, 8.f);
        ExpectMotion(TEXT("the wall stops powered forward movement and bleeds the impact speed while the pilot rises"), [this]
        {
            const double T = WorldTime() - Mark;
            return T > .9 && T < 1.35 && Sys().bJets && !Sys().bGrounded &&
                FMath::Abs(Pilot.GetActorLocation().X - Spot.X) < 8. && Pilot.GetActorLocation().Z - Spot.Z > 300. &&
                FMath::Abs(Pilot.GetSpeed()) < Number * .25;
        }, 1.5f);
        Do([this]{ UE_LOG(LogTemp, Display, TEXT("JetSlopeWall | dt=%.3f | launch=%.1f | speed=%.1f | dx_cm=%.1f | dz_cm=%.1f"),
            WorldTime() - Mark, Number, Pilot.GetSpeed(), Pilot.GetActorLocation().X - Spot.X, Pilot.GetActorLocation().Z - Spot.Z); });
        Lift(EKeys::SpaceBar);
        Lift(EKeys::W);
        Tap(EKeys::X);
        Do([Blocks]{ for (const auto& Part : *Blocks) if (Part.IsValid()) Part->DestroyComponent(); });
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeTerrainPocket")))
    {
        // Two 72-degree Canyon-like faces meet along X. A stationary capsule spans both
        // faces above the floor, with a clear exit along the crease at X = 650 cm.
        const auto Stock = Pilot.GetArsenal().GetLoadout();
        const auto Groups = Pilot.GetArsenal().Groups;
        Do([Box]
        {
            Box(FVector(0., 0., -70.), FVector(6000., 3500., 50.));
            const double Height = -40. / FMath::Cos(FMath::DegreesToRadians(72.));
            for (double Roll : {-72., 72.})
                Box(FVector(0., 0., Height), FVector(650., 1800., 40.), FRotator(0., 0., Roll));
        });
        Do([this, Stock, Groups]
        {
            auto NoJets = Stock;
            if (NoJets.SetJumpJetLayout({})) Pilot.EquipBattleFit(NoJets, Groups);
        });
        Expect(TEXT("terrain pocket uses a pilot with no jump jets fitted"), [this]{ return !Pilot.HasJumpJets(); });
        Do([Place]{ Place(0., 0., 1600.); });
        ExpectMotion(TEXT("the jetless pilot free-falls toward the pocket"), [this]
        {
            return !Sys().bGrounded && Sys().VerticalSpeed < -150.f;
        });
        Wait(1.5f);
        Do([this, Local]{ UE_LOG(LogTemp, Display, TEXT("Terrain pocket | after settling | foot %.1f | grounded %d | vz %.1f"),
            Local().Z, Sys().bGrounded, Sys().VerticalSpeed); });
        ExpectMotion(TEXT("the jetless pilot settles on the two faces above the floor"), [this, Local]
        {
            return Sys().bGrounded && Local().Z > 45. && FMath::Abs(Sys().VerticalSpeed) < 1.f;
        }, 1.f);
        Press(EKeys::W);
        ExpectMotion(TEXT("throttle alone drives the jetless pilot out of the crease onto flat ground"), [this, Local]
        {
            return Local().X > 1000. && Local().Z < 10. && Sys().bGrounded && !Sys().bJets;
        }, 5.f);
        Lift(EKeys::W);
        Tap(EKeys::X);
        ExpectMotion(TEXT("the pilot stops before the jet recharge test"), [this]{ return FMath::Abs(Pilot.GetSpeed()) < 1.f; }, 4.f);
        Do([this, Stock, Groups]{ Pilot.EquipBattleFit(Stock, Groups); });
        Expect(TEXT("the second pilot has jump jets fitted"), [this]{ return Pilot.HasJumpJets(); });
        Do([Place]{ Place(0., 0., 1600.); });
        Press(EKeys::SpaceBar);
        ExpectMotion(TEXT("the jet pilot spends fuel above the crease"), [this]{ return Sys().bJets && Sys().Fuel < .8f; }, 2.f);
        Lift(EKeys::SpaceBar);
        ExpectMotion(TEXT("the jet pilot lands supported on the steep faces"), [this, Local]
        {
            return Sys().bGrounded && !Sys().bJets && Local().Z > 45. && FMath::Abs(Local().X) < 50.;
        }, 4.f);
        Do([this]{ Number = Sys().Fuel; });
        ExpectMotion(TEXT("the jet tank recharges on the steep pocket"), [this]
        {
            return Sys().bGrounded && Sys().Fuel > Number + .08f;
        }, 1.5f);
        Press(EKeys::SpaceBar);
        ExpectMotion(TEXT("the rested pilot can lift off the faces again"), [this]
        {
            return Sys().bJets && !Sys().bGrounded && Sys().VerticalSpeed > 150.f;
        });
        Lift(EKeys::SpaceBar);
        Do([Blocks]{ for (const auto& Part : *Blocks) if (Part.IsValid()) Part->DestroyComponent(); });
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeJetTraverse")))
    {
        Do([Box]
        {
            Box(FVector(2000., 0., -100.), FVector(8500., 3500., 100.));
            // A steep rock face leading to a 4.5 m shelf. Leg power stops below it.
            const double Angle = FMath::DegreesToRadians(65.);
            const double Run = 450. / FMath::Tan(Angle);
            Box(FVector(-Run / 2. + 30. * FMath::Sin(Angle), 0., 225. - 30. * FMath::Cos(Angle)),
                FVector(225. / FMath::Sin(Angle), 700., 30.), FRotator(65., 0., 0.));
            Box(FVector(2500., 0., 225.), FVector(2500., 700., 225.));
        });
        auto Ready = [this](const TCHAR* Label)
        {
            ExpectMotion(Label, [this]
            {
                return Pilot.HasJumpJets() && Sys().bGrounded && Sys().Fuel > .995f && FMath::Abs(Pilot.GetSpeed()) < 1.;
            }, 8.f);
        };
        Do([Place]{ Place(-480., 0., 15.); });
        Ready(TEXT("the pilot can start the rock jump from rest"));
        // Begin thrust before asking for throttle, so propulsion must work without takeoff momentum.
        Press(EKeys::SpaceBar);
        ExpectMotion(TEXT("the stationary pilot lifts vertically at the foot of the steep rock"), [this, Local]
        {
            return Sys().bJets && !Sys().bGrounded && Local().Z > 20. && FMath::Abs(Local().X + 480.) < 5.;
        });
        Press(EKeys::W);
        ExpectMotion(TEXT("forward throttle under thrust carries the pilot above the high shelf"), [this, Local]
        {
            return Sys().bJets && !Sys().bGrounded && Local().X > 80. && Local().Z > 455.;
        }, 2.8f);
        Do([this, Local]{ UE_LOG(LogTemp, Display, TEXT("Jet traverse | from rest | X %.1f | foot %.1f | speed %.1f | fuel %.2f"),
            Local().X, Local().Z, Pilot.GetSpeed(), Sys().Fuel); });
        Lift(EKeys::SpaceBar);
        Lift(EKeys::W);
        Tap(EKeys::X);
        ExpectMotion(TEXT("the pilot lands and refuels on the elevated shelf"), [this, Local]
        {
            return Sys().bGrounded && !Sys().bJets && FMath::Abs(Local().Z - 450.) < 6. && Sys().Fuel > .995f;
        }, 9.f);
        // A neutral burn from rest still rises vertically.
        Do([Place]{ Place(0., 2000., 12.); });
        Ready(TEXT("the pilot comes to rest on the flat lane for the neutral jump"));
        Press(EKeys::SpaceBar);
        ExpectMotion(TEXT("a neutral jump gains four metres without horizontal drift"), [this, Local]
        {
            return Sys().bJets && !Sys().bGrounded && Local().Z > 400. &&
                FVector::Dist2D(Local(), FVector(0., 2000., 0.)) < 15.;
        }, 1.5f);
        Lift(EKeys::SpaceBar);
        Ready(TEXT("the neutral jump lands and refuels"));
        Press(EKeys::W);
        ExpectMotion(TEXT("the pilot builds running speed before takeoff"), [this]{ return Pilot.GetSpeed() > 650.; }, 4.f);
        Do([this]{ Spot = Pilot.GetActorLocation(); Number = Pilot.GetSpeed(); Mark = WorldTime(); });
        Press(EKeys::SpaceBar);
        Lift(EKeys::W);
        Tap(EKeys::X);
        ExpectMotion(TEXT("a running jump carries its takeoff speed even after throttle is cut"), [this, Local]
        {
            const double Time = WorldTime() - Mark;
            return Time > .4 && Time < .65 && Sys().bJets && !Sys().bGrounded && Local().Z > 80. &&
                Pilot.GetActorLocation().X - Spot.X > .8 * Time * Number;
        }, .75f);
        Lift(EKeys::SpaceBar);
        Do([Blocks]{ for (const auto& Part : *Blocks) if (Part.IsValid()) Part->DestroyComponent(); });
        return;
    }
    Do([Box, HalfHeight]
    {
        Box(FVector(1000., 11500., -100.), FVector(5600., 13000., 100.));
        auto Ledge = [Box](double Y, double Height)
        {
            Box(FVector(1500., Y, Height * .5), FVector(1500., 600., Height * .5));
        };
        Ledge(0., 55.);
        Ledge(1600., 250.);
        Ledge(3200., 270.);
        Ledge(4800., 110.);
        Box(FVector(450., 4800., HalfHeight * 2. + 35. + 40.), FVector(1700., 600., 40.));
        Ledge(6400., 800.);
        auto* Scenery = Box(FVector(-1200., 10400., 1971.), FVector(950., 540., 10.));
        Scenery->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
        Scenery->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        Ledge(12800., 110.);
        Box(FVector(450., 12800., HalfHeight * 2. + 145. + 40.), FVector(1700., 600., 40.));
        const FRotator Oblique(0., 22.5, 0.);
        Box(FVector(0., 17600., 100.) + Oblique.Vector() * 1500., FVector(1500., 1100., 100.), Oblique);
        const double Pitch = 65.;
        Box(FVector(0., 14400., -60. / FMath::Cos(FMath::DegreesToRadians(Pitch))), FVector(1400., 600., 60.), FRotator(Pitch, 0., 0.));
        Box(FVector(0., 8400., 400.), FVector(3000., 700., 60.), FRotator(0., 0., 15.));
        // Small low faceted boulder (56-deg front face, ~134 cm crest) that a grounded walker should step over.
        Box(FVector(50., 20400., 25.), FVector(105., 600., 40.), FRotator(56., 0., 0.));
        // Feasible 46-deg uphill ramp (matching native Canyon's 45-47.2 deg walkable hillsides) to a 420 cm plateau.
        const double RampPitch = 46.;
        const double RampRad = FMath::DegreesToRadians(RampPitch);
        Box(FVector(165.5 + 60. * FMath::Sin(RampRad), 22400., 171.2 - 60. * FMath::Cos(RampRad)),
            FVector(346., 600., 60.), FRotator(RampPitch, 0., 0.));
        Box(FVector(1406., 22400., 210.), FVector(1000., 600., 210.));
    });
    auto Stop = [this]
    {
        Lift(EKeys::W);
        Tap(EKeys::X);
        ExpectMotion(TEXT("the pilot brakes before the next measurement"),
            [this]{ return FMath::Abs(Pilot.GetSpeed()) < 1.f; }, 4.f);
    };
    auto Approach = [this, Place, Local](double Y, double X = -1300., double FloorZ = 0., double Yaw = 0.)
    {
        Do([Place, Y, X, FloorZ, Yaw]{ Place(X, Y, FloorZ + 20., Yaw); });
        ExpectMotion(TEXT("the pilot stands on the approach without jet thrust"), [this, Local, FloorZ]
        {
            return Sys().bGrounded && !Sys().bJets && FMath::IsNearlyEqual(Local().Z, FloorZ, 20.);
        }, 2.f);
        Press(EKeys::W);
    };
    for (const auto& Lane : {FVector2D(0., 55.), FVector2D(1600., 250.)})
    {
        Approach(Lane.X);
        ExpectMotion(TEXT("the pilot drives past the lip onto the flat upper surface"), [this, Local, Lane]
        {
            return Local().X > 350. && Sys().bGrounded && !Sys().bJets && FMath::IsNearlyEqual(Local().Z, Lane.Y, 5.);
        }, 4.f);
        Do([this, Local, Lane]{ UE_LOG(LogTemp, Display, TEXT("Movement | %.0f cm ledge: foot %.2f cm, X %.1f, speed %.1f cm/s"),
            Lane.Y, Local().Z, Local().X, Pilot.GetSpeed()); });
        Stop();
    }
    Approach(1600., 1500., 250., 180.);
    ExpectMotion(TEXT("the pilot walks down off the ledge and regains the lower floor"), [this, Local]
    {
        return Local().X < -350. && Sys().bGrounded && !Sys().bJets && FMath::Abs(Local().Z) < 5.;
    }, 4.f);
    Stop();
    for (double Row : {3200., 4800., 14400.})
    {
        Approach(Row);
        ExpectMotion(TEXT("the pilot reaches the obstacle at driving speed"), [this, Local]
        {
            return Local().X > -500. && Pilot.GetSpeed() > 300.f;
        }, 3.f);
        Do([this]{ Mark = WorldTime(); });
        const auto MaxFoot = MakeShared<double>(0.);
        const auto SettledX = MakeShared<TOptional<double>>();
        ExpectMotion(TEXT("the tall riser, low ceiling or steep rock stops the full capsule"), [this, Local, MaxFoot, SettledX, Row]
        {
            const double Age = WorldTime() - Mark;
            *MaxFoot = FMath::Max(*MaxFoot, Local().Z);
            if (Age >= .5 && !SettledX->IsSet()) *SettledX = Local().X;
            return Age > 1. && Local().X < -10. && Sys().bGrounded &&
                *MaxFoot <= (Row == 4800. ? 35. : 8.) && FMath::Abs(Local().X - SettledX->GetValue()) < 3.;
        }, 1.5f);
        Do([this, Local, Row, MaxFoot, SettledX]{ UE_LOG(LogTemp, Display,
            TEXT("Movement | blocked row %.0f: X %.1f -> %.1f, peak foot %.2f cm, final foot %.2f, grounded %d"),
            Row, SettledX->Get(0.), Local().X, *MaxFoot, Local().Z, Sys().bGrounded); });
        Stop();
    }
    Approach(12800.);
    ExpectMotion(TEXT("the pilot clears a 110 cm step under a 145 cm headroom allowance"), [this, Local]
    {
        return Local().X > 350. && Sys().bGrounded && FMath::IsNearlyEqual(Local().Z, 110., 5.);
    }, 4.f);
    Stop();
    Approach(17600., -520.);
    Lift(EKeys::W);
    Tap(EKeys::NumPadOne);
    ExpectMotion(TEXT("a slow oblique approach plants a foot on a 200 cm rock"), [this, Local]
    {
        return Local().X > 350. && Sys().bGrounded && FMath::IsNearlyEqual(Local().Z, 200., 5.);
    }, 8.f);
    Stop();
    // Crossing the sloping face sideways must neither climb it nor drop off.
    const double BankFloor = 400. + 60. / FMath::Cos(FMath::DegreesToRadians(15.));
    Approach(8400., -1400., BankFloor);
    ExpectMotion(TEXT("the pilot traverses a 15-degree cross-slope at constant elevation"), [this, Local, BankFloor]
    {
        return Local().X > 600. && Sys().bGrounded && FMath::IsNearlyEqual(Local().Z, BankFloor, 17.);
    }, 4.f);
    Stop();
    Approach(20400.);
    ExpectMotion(TEXT("the pilot steps over a small low faceted boulder onto the floor beyond"), [this, Local]
    {
        return Local().X > 450. && Sys().bGrounded && !Sys().bJets && FMath::Abs(Local().Z) < 5.;
    }, 4.f);
    Do([this, Local]{ UE_LOG(LogTemp, Display, TEXT("Movement | low boulder: foot %.2f cm, X %.1f, speed %.1f cm/s"),
        Local().Z, Local().X, Pilot.GetSpeed()); });
    Stop();
    Approach(22400.);
    ExpectMotion(TEXT("leg power climbs a feasible 46-degree uphill ramp onto the plateau"), [this, Local]
    {
        return Local().X > 650. && Sys().bGrounded && !Sys().bJets && FMath::IsNearlyEqual(Local().Z, 420., 5.);
    }, 6.f);
    Do([this, Local]{ UE_LOG(LogTemp, Display, TEXT("Movement | 46 deg ramp: foot %.2f cm, X %.1f, speed %.1f cm/s"),
        Local().Z, Local().X, Pilot.GetSpeed()); });
    Stop();
    // Bring real forward speed into an ungrounded pass against a shelf taller than the start of the arc.
    Approach(6400., -2100.);
    ExpectMotion(TEXT("the pilot has built up speed for the airborne pass"), [this]{ return Pilot.GetSpeed() > 900.f; }, 3.f);
    Do([this, Place]{ Place(-400., 6400., 715.); Mark=WorldTime(); });
    ExpectMotion(TEXT("the pilot is falling on approach to the airborne shelf"), [this]{ return !Sys().bGrounded && Sys().VerticalSpeed < -15.f; });
    ExpectMotion(TEXT("a falling capsule cannot step up onto the nearby shelf"), [this, Local]
    {
        return !Sys().bJets && !Sys().bGrounded && Local().X > -360. && Local().X < 0. && Local().Z < 675. && Sys().VerticalSpeed < -150.f;
    }, 1.f);
    Do([this, Local]{ UE_LOG(LogTemp, Display, TEXT("Movement | airborne shelf %.3f s, X %.1f, foot %.1f, vertical %.0f, grounded %d"),
        WorldTime()-Mark, Local().X, Local().Z, Sys().VerticalSpeed, Sys().bGrounded); });
    Stop();
    Approach(10400., -1800.);
    ExpectMotion(TEXT("the pilot carries driving speed into a free fall"), [this]{ return Pilot.GetSpeed() > 650.f; }, 3.f);
    struct FFall
    {
        FVector Origin = FVector::ZeroVector;
        double Time = 0., Acceleration = 0., AirSample = 0., LandingTime = 0., Health = 0., Heading = 0., Speed = 0.;
        double Turn = 0., Drift = 0.;
    };
    const auto Fall = MakeShared<FFall>();
    Do([this, Fall]
    {
        Fall->Health = SectionHealth(Pilot);
        Fall->Heading = Pilot.GetActorRotation().Yaw;
        Fall->Speed = Pilot.GetSpeed();
        Input(EKeys::D, IE_Pressed, 1.f);
        Pilot.AddActorWorldOffset(FVector(0., 0., 3000.), false);
        Fall->Time = WorldTime();
        Fall->Origin = Pilot.GetActorLocation();
    });
    ExpectMotion(TEXT("W+D turns the legs in a fall while preserving horizontal momentum and gravity"), [this, Fall]
    {
        const double T = WorldTime() - Fall->Time;
        if (T < .5 || T > .65 || Sys().bGrounded) return false;
        const FVector Offset = Pilot.GetActorLocation() - Fall->Origin;
        const FVector Forward = FRotator(0., Fall->Heading, 0.).Vector();
        const FVector Right(-Forward.Y, Forward.X, 0.);
        Fall->Turn = FMath::FindDeltaAngleDegrees(Fall->Heading, Pilot.GetActorRotation().Yaw);
        Fall->Drift = FVector::DotProduct(Offset, Right);
        if (Fall->AirSample == 0.)
        {
            Fall->AirSample = T;
            Fall->Acceleration = -2. * Offset.Z / (T*T);
        }
        return FMath::IsNearlyEqual(Fall->Acceleration, 3630., 40.) &&
            FMath::Abs(Pilot.GetSpeed() - Fall->Speed) < .1 &&
            FMath::IsNearlyEqual(FVector::DotProduct(Offset, Forward), Fall->Speed * T, 25.) &&
            FMath::Abs(Fall->Drift) < 1. && Fall->Turn > 25.;
    }, .75f);
    Lift(EKeys::W);
    Lift(EKeys::D);
    ExpectMotion(TEXT("the thirty-metre drop lands at the expected time without losing health"), [this, Fall, Local]
    {
        if (!Sys().bGrounded) return false;
        if (Fall->LandingTime == 0.) Fall->LandingTime = WorldTime() - Fall->Time;
        return FMath::Abs(Local().Z) < 5. && SectionHealth(Pilot) == Fall->Health &&
            FMath::Abs(Fall->LandingTime - FMath::Sqrt(6000. / 3630.)) < .08;
    }, 2.7f);
    Do([this, Fall]
    {
        UE_LOG(LogTemp, Display, TEXT("Movement | %s, 30 m drop %.3f s, freefall at %.3f s = %.2f m/s2, health %.0f -> %.0f, leg turn %.2f deg, lateral drift %.2f cm"),
            Pilot.GetChassisLabel(), Fall->LandingTime, Fall->AirSample, Fall->Acceleration*.01, Fall->Health, SectionHealth(Pilot), Fall->Turn, Fall->Drift);
    });
    Stop();
    Do([this, Fall]
    {
        Fall->Heading = Pilot.GetActorRotation().Yaw;
        Mark = WorldTime();
    });
    Press(EKeys::SpaceBar);
    Press(EKeys::A);
    ExpectMotion(TEXT("powered jets lift the native chassis while A turns its legs left"), [this, Local, Fall]
    {
        return Sys().bJets && !Sys().bGrounded && Local().Z > 100. && Sys().VerticalSpeed > 500.f &&
            FMath::FindDeltaAngleDegrees(Fall->Heading, Pilot.GetActorRotation().Yaw) < -15.;
    }, 1.f);
    Lift(EKeys::A);
    ExpectMotion(TEXT("the equipped jet tank cuts off at its chassis burn duration"), [this]
    {
        const double Duration = Pilot.IsDragonSlayer() ? 5.06 : 1. / .34;
        return !Sys().bJets && !Sys().bGrounded && Sys().Fuel < .001f && FMath::Abs(WorldTime()-Mark-Duration) < .14;
    }, 5.5f);
    Lift(EKeys::SpaceBar);
    ExpectMotion(TEXT("the unpowered chassis falls back to the same surface with all section health"), [this, Local, Fall]
    {
        return Sys().bGrounded && FMath::Abs(Local().Z) < 5. && SectionHealth(Pilot) == Fall->Health;
    }, 3.f);
    Do([Blocks]
    {
        for (const auto& Part : *Blocks) if (Part.IsValid()) Part->DestroyComponent();
    });
}
