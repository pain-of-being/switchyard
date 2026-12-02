#include "RangeWalker.h"
#include "RangeCanyonBattle.h"
#include "TimberWolfMeshComponent.h"

#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/ScopedMovementUpdate.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Sound/SoundWave.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
// Native Canyon walkable terrain reaches ~47.2 deg on the 4 m survey grid; 0.63 (~50.95 deg)
// forgives local triangle facets on feasible ramps while staying >14 deg below the 65 deg rock stop.
constexpr double WalkableZ = .63;
constexpr double GroundClearance = 2.0; // cm of separation to keep tangent sweeps off the floor
// October 2017 Objects/mechs/movement-archetypes.xml: both Large (TBR) and Huge (VTR)
// have 2.5 m between the ground and the bottom of their movement collider.
constexpr double MaxGroundStep = 250.;
// Small low boulders (rounded/faceted field rocks) can be stepped onto or over without climbing
// tall walls, cliffs, or continuous 65-degree ramps.
constexpr double MaxLowBoulderHeight = 165.;
constexpr double LowBoulderCrestZ = .50; // 60 deg crest tolerance, strictly above 65 deg (0.4226)
constexpr float FreeFallAcceleration = 3630.f; // cm/s², Config/CVarGroups_MWO/sys_spec_Physics.cfg

const FCollisionResponseParams TerrainOnly = []
{
    FCollisionResponseParams Responses(ECR_Ignore);
    Responses.CollisionResponse.SetResponse(ECC_WorldStatic, ECR_Block);
    return Responses;
}();

bool CanLandOnHit(const FHitResult& Hit)
{
    // A sweep against the side of a triangle edge can return the upward normal of
    // its top face. The capsule's contact normal tells us whether it bears weight.
    return Hit.ImpactNormal.Z >= WalkableZ && Hit.Normal.Z >= WalkableZ;
}

bool IsLowBoulderCrest(const ARangeWalker& Walker, const FHitResult& Contact)
{
    const UPrimitiveComponent* Face = Contact.GetComponent();
    if (!Face || Face->GetCollisionObjectType() != ECC_WorldStatic || Contact.ImpactNormal.Z < LowBoulderCrestZ)
        return false;
    const auto* Body = CastChecked<UCapsuleComponent>(Walker.GetRootComponent());
    const double Radius = Body->GetScaledCapsuleRadius();
    const ECollisionChannel Channel = Body->GetCollisionObjectType();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(CanyonBoulderCrest), false, &Walker);
    const double TopZ = Contact.ImpactPoint.Z;
    const FVector Center(Contact.ImpactPoint.X, Contact.ImpactPoint.Y, TopZ);

    // A true low boulder crests locally (no surrounding face rises sharply into a cliff/ramp)
    // and rests within MaxLowBoulderHeight above nearby walkable ground.
    static const FVector2D Offsets[] = {{1., 0.}, {-1., 0.}, {0., 1.}, {0., -1.}};
    bool bHasWalkableBase = false;
    for (const FVector2D& Dir : Offsets)
    {
        const double SampleX = Center.X + Dir.X * Radius * .9;
        const double SampleY = Center.Y + Dir.Y * Radius * .9;
        FHitResult Around;
        const bool bHit = Walker.GetWorld()->LineTraceSingleByChannel(Around,
            FVector(SampleX, SampleY, TopZ + 90.), FVector(SampleX, SampleY, TopZ - MaxLowBoulderHeight - 10.),
            Channel, Query, TerrainOnly);
        if (Around.bStartPenetrating) return false;
        if (bHit && Around.ImpactPoint.Z > TopZ + 45.) return false;
        if (bHit && Around.ImpactNormal.Z >= WalkableZ && TopZ - Around.ImpactPoint.Z <= MaxLowBoulderHeight + 5.)
            bHasWalkableBase = true;
    }
    return bHasWalkableBase;
}

bool MeasureGroundStep(const ARangeWalker& Walker, const FHitResult& Obstacle, const FVector& Remaining,
    double& Rise, FVector& Tread, FVector& TreadNormal)
{
    UPrimitiveComponent* Face = Obstacle.GetComponent();
    if (!Face || Face->GetCollisionObjectType() != ECC_WorldStatic || Remaining.IsNearlyZero()) return false;
    const auto* Body = CastChecked<UCapsuleComponent>(Walker.GetRootComponent());
    const double Foot = Walker.GetActorLocation().Z - Body->GetScaledCapsuleHalfHeight() - GroundClearance;
    const FVector MoveDir = Remaining.GetSafeNormal2D();
    if (MoveDir.IsNearlyZero()) return false;
    const FVector Across = MoveDir * 3.;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(CanyonStepTread), false, &Walker);
    const ECollisionChannel Channel = Body->GetCollisionObjectType();
    auto Probe = [&](const FVector& XY, FHitResult& Hit)
    {
        return Walker.GetWorld()->LineTraceSingleByChannel(Hit, FVector(XY.X, XY.Y, Foot + MaxGroundStep + 3.),
            FVector(XY.X, XY.Y, Foot - GroundClearance - 5.), Channel, Query, TerrainOnly) &&
            Hit.IsValidBlockingHit();
    };
    FHitResult Top, Approach;
    if (!Probe(Obstacle.ImpactPoint + Across, Top) || Top.ImpactNormal.Z < WalkableZ)
    {
        // A bevel or steep rock front can put the first probe on the side of a rock.
        // Reject downward-facing overhangs and contacts already above MaxGroundStep.
        if (Obstacle.ImpactNormal.Z < -.25 || Obstacle.ImpactPoint.Z > Foot + MaxGroundStep) return false;
        const FVector Into = -Obstacle.ImpactNormal.GetSafeNormal2D();
        const FVector Landing = Walker.GetActorLocation() + Remaining;
        const double Radius = Body->GetScaledCapsuleRadius();
        const FVector SearchDirs[2] = {Into, MoveDir};
        const int32 NumDirs = (!Into.IsNearlyZero() && FVector::DotProduct(Into, MoveDir) < .96) ? 2 : 1;

        // Pass 1: Look for a walkable tread on the same obstacle inside the planted footprint (<= MaxGroundStep).
        for (int32 D = 0; D < NumDirs; ++D)
        {
            const FVector Dir = SearchDirs[D].IsNearlyZero() ? MoveDir : SearchDirs[D];
            const FVector Offset = Obstacle.ImpactPoint - Landing;
            const double Along = FVector::DotProduct(Offset, Dir);
            const double SpanSquared = FMath::Square(Radius + 2.) - Offset.SizeSquared2D() + Along * Along;
            if (SpanSquared <= 0.) continue;
            const double Reach = FMath::Min(Radius, FMath::Sqrt(SpanSquared) - Along);
            if (Reach <= 0.) continue;
            for (double Fraction : {.08, .18, .36, .64, 1.})
            {
                const FVector At = Obstacle.ImpactPoint + Dir * (Reach * Fraction);
                if (FVector::DistSquared2D(At, Landing) > FMath::Square(Radius + 2.) || !Probe(At, Top) ||
                    Top.GetComponent() != Face || Top.ImpactNormal.Z < WalkableZ || Top.ImpactPoint.Z < Obstacle.ImpactPoint.Z - 2.) continue;
                Rise = Top.ImpactPoint.Z - Foot;
                if (Rise > 0. && Rise <= MaxGroundStep + .25)
                {
                    Tread = Top.ImpactPoint;
                    TreadNormal = Top.ImpactNormal;
                    return true;
                }
            }
        }

        // Pass 2: Small low boulders (<= MaxLowBoulderHeight) whose rounded/peaked tops lack a wide flat
        // walkable facet, or that are narrow enough to step directly over onto walkable ground behind them.
        if (Obstacle.ImpactPoint.Z > Foot + MaxLowBoulderHeight) return false;
        double PeakZ = -1.e9;
        FVector PeakPoint = FVector::ZeroVector;
        FVector LandingNormal = FVector::UpVector;
        bool bSawObstacleFace = false;
        bool bFoundLanding = false;
        for (double Ahead : {15., 35., 60., 85., 115., 150., 190., 235.})
        {
            const FVector At = Obstacle.ImpactPoint + MoveDir * Ahead;
            FHitResult Sample;
            const bool bHit = Walker.GetWorld()->LineTraceSingleByChannel(Sample,
                FVector(At.X, At.Y, Foot + MaxGroundStep + 3.), FVector(At.X, At.Y, Foot - GroundClearance - 5.),
                Channel, Query, TerrainOnly);
            // Any solid geometry reaching Foot + MaxGroundStep (tall wall, cliff, or continuous 65-deg ramp)
            // immediately disqualifies this obstacle as a small low boulder.
            if (Sample.bStartPenetrating) return false;
            if (!bHit) continue;
            const bool bWalkable = Sample.ImpactNormal.Z >= WalkableZ;
            if (!bWalkable && Sample.ImpactPoint.Z > Foot + MaxLowBoulderHeight) return false;
            if (bWalkable && Sample.ImpactPoint.Z > Foot + MaxGroundStep) return false;

            if (Sample.GetComponent() == Face)
            {
                bSawObstacleFace = true;
                if (Sample.ImpactPoint.Z > PeakZ && Sample.ImpactPoint.Z <= Foot + MaxLowBoulderHeight)
                {
                    PeakZ = Sample.ImpactPoint.Z;
                    PeakPoint = Sample.ImpactPoint;
                }
                if (Sample.ImpactNormal.Z >= LowBoulderCrestZ && Sample.ImpactPoint.Z <= Foot + MaxLowBoulderHeight)
                {
                    bFoundLanding = true;
                    if (bWalkable) LandingNormal = Sample.ImpactNormal;
                }
            }
            else if (bWalkable)
            {
                // Walkable ground/slope beyond a narrow low boulder.
                bFoundLanding = true;
                LandingNormal = Sample.ImpactNormal;
            }
        }
        if (!bSawObstacleFace || !bFoundLanding || PeakZ < Obstacle.ImpactPoint.Z - 2.) return false;
        const double BoulderRise = PeakZ - Foot;
        if (BoulderRise <= 0. || BoulderRise > MaxLowBoulderHeight + .25) return false;

        // Guard against hollow tall cliffs/overhangs: verify the obstacle mesh itself has no upper shell above PeakPoint.
        FHitResult SelfOverhead;
        if (Face->LineTraceComponent(SelfOverhead, PeakPoint + FVector(0., 0., 5.),
            PeakPoint + FVector(0., 0., 2. * Body->GetScaledCapsuleHalfHeight()), Query))
            return false;

        Rise = FMath::Min(MaxLowBoulderHeight, BoulderRise + 6.);
        Tread = PeakPoint;
        TreadNormal = LandingNormal.Z >= WalkableZ ? LandingNormal : FVector::UpVector;
        return true;
    }
    Tread = Top.ImpactPoint;
    TreadNormal = Top.ImpactNormal;
    Rise = Top.ImpactPoint.Z - Foot;
    if (Rise <= 0. || Rise > MaxGroundStep + .25) return false;
    if (!Probe(Obstacle.ImpactPoint - Across, Approach)) return true;

    // At a sharp edge Chaos can report the tread's normal instead of the riser's.
    // Compare the two sides to the same plane before treating the contact as a ramp.
    const double PlaneRise = -2. * FVector::DotProduct(Top.ImpactNormal, Across) / Top.ImpactNormal.Z;
    return Top.ImpactPoint.Z - Approach.ImpactPoint.Z > PlaneRise + 1.;
}
}

void ARangeWalker::SetupJumpJets()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cone(TEXT("/Engine/BasicShapes/Cone.Cone"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Flame(TEXT("/Game/Switchyard/Canyon/M_JetExhaust.M_JetExhaust"));
    static ConstructorHelpers::FObjectFinder<USoundWave> Sound(TEXT("/Game/Switchyard/Canyon/JetThrust.JetThrust"));
    for (int32 Side : {-1,1})
    {
        const FName Socket = Side < 0 ? TEXT("Exhaust_L") : TEXT("Exhaust_R");
        auto* Plume = CreateDefaultSubobject<UStaticMeshComponent>(
            Side < 0 ? TEXT("JetExhaustLeft") : TEXT("JetExhaustRight"));
        Plume->SetupAttachment(ChassisMesh, Socket);
        // Exhaust bones locate the nozzles. Component-space down keeps the exhaust vertical.
        Plume->SetAbsolute(false, true, false);
        Plume->SetStaticMesh(Cone.Object);
        Plume->SetMaterial(0, Flame.Object);
        Plume->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Plume->SetCanEverAffectNavigation(false);
        Plume->SetRelativeRotation(FRotator(180.,0.,0.));
        Plume->SetCastShadow(false);
        Plume->SetVisibility(false);
        JetPlumes.Add(Plume);
    }
    JetLoop = CreateDefaultSubobject<UAudioComponent>(TEXT("JetThrustLoop"));
    JetLoop->SetupAttachment(ChassisMesh);
    JetLoop->bStopWhenOwnerDestroyed = true;
    JetLoop->bAutoActivate = false;
    JetLoop->SetSound(Sound.Object);
    JetLoop->SetVolumeMultiplier(.50f);
    JetValve = CreateDefaultSubobject<UAudioComponent>(TEXT("JetValve"));
    JetValve->SetupAttachment(JetLoop);
    JetValve->bAutoActivate = false;
    JetValve->bStopWhenOwnerDestroyed = true;
    JetValve->SetVolumeMultiplier(.38f);
}

bool ARangeWalker::FindSupport(float Depth, FHitResult& Hit) const
{
    const auto* Body = CastChecked<UCapsuleComponent>(GetRootComponent());
    const auto Shape = FCollisionShape::MakeCapsule(Body->GetScaledCapsuleRadius() - 1.f,
        Body->GetScaledCapsuleHalfHeight() - 1.f);
    const FVector Center = GetActorLocation();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(CanyonSupport),false,this);
    const ECollisionChannel Channel = Body->GetCollisionObjectType();
    if (GetWorld()->SweepSingleByChannel(Hit, Center + FVector(0,0,5), Center - FVector(0,0,Depth + 2.),
        FQuat::Identity, Channel, Shape, Query, TerrainOnly) && Hit.IsValidBlockingHit())
    {
        if (Hit.ImpactNormal.Z >= WalkableZ) return true;
        // On a short bevel or low boulder the rounded toe bears weight before the center reaches
        // the upper face. Keep a walkable support normal so UpdateDrive does not stall on the lip.
        double Rise;
        FVector Tread, TreadNormal;
        if (Systems.bGrounded && Hit.Normal.Z > .1 &&
            MeasureGroundStep(*this, Hit, -Hit.ImpactNormal.GetSafeNormal2D(), Rise, Tread, TreadNormal))
        {
            Hit.ImpactNormal = Hit.Normal.Z >= WalkableZ
                ? Hit.Normal
                : (TreadNormal.Z >= WalkableZ ? TreadNormal : FVector::UpVector);
            return true;
        }
        if (Systems.bGrounded && Hit.ImpactNormal.Z >= LowBoulderCrestZ && IsLowBoulderCrest(*this, Hit))
        {
            Hit.ImpactNormal = FVector::UpVector;
            return true;
        }
    }
    const double Radius = Body->GetScaledCapsuleRadius();
    const double HalfHeight = Body->GetScaledCapsuleHalfHeight();
    const double Foot = Center.Z - HalfHeight;
    // A nearby steeper facet or rock lip can win the capsule sweep while a walkable slope
    // still supports the center. On a walkable slope of cosine Z, the floor directly under
    // Center sits Radius * (1/Z - 1) below Foot, so trace deep enough to reach it and then
    // verify the resulting capsule center stays within the requested Depth.
    const double MaxSlopeFootDrop = Radius * (1. / WalkableZ - 1.);
    if (GetWorld()->LineTraceSingleByChannel(Hit, FVector(Center.X, Center.Y, Foot + 5.),
        FVector(Center.X, Center.Y, Foot - Depth - 2. - MaxSlopeFootDrop), Channel, Query, TerrainOnly) &&
        Hit.IsValidBlockingHit() && Hit.ImpactNormal.Z >= WalkableZ)
    {
        const double Z = Hit.ImpactNormal.Z;
        const double ExpectedZ = Hit.ImpactPoint.Z + HalfHeight + Radius * (1./Z - 1.) - 1./Z;
        if (ExpectedZ >= Center.Z - Depth - 2. - GroundClearance && ExpectedZ <= Center.Z + 5.)
        {
            Hit.Location.Z = ExpectedZ;
            return true;
        }
    }
    // At a rock edge the normal of the face can be steep even though the round sole is
    // supported. In a groove, two individually unwalkable faces can support it together.
    // Probe the actual capsule so a thin contact with a steep face survives the 1 cm inset.
    FHitResult First;
    const FCollisionShape FullBody = Body->GetCollisionShape();
    if (GetWorld()->SweepSingleByChannel(First, Center + FVector(0.,0.,5.), Center - FVector(0.,0.,Depth + 2.),
        FQuat::Identity, Channel, FullBody, Query, TerrainOnly) && First.IsValidBlockingHit() && First.Normal.Z > 0.)
    {
        FVector Support = First.Normal;
        if (Support.Z < WalkableZ)
        {
            // A single cliff face leaves a downhill path. Test that path a few centimetres
            // from the contact and require a second, opposing face to bear the weight.
            const FVector Downhill = FVector::VectorPlaneProject(-FVector::UpVector, First.Normal).GetSafeNormal();
            const FVector From = First.Location + First.Normal * .25;
            FHitResult Second;
            if (GetWorld()->SweepSingleByChannel(Second, From, From + Downhill * 8.,
                FQuat::Identity, Channel, FullBody, Query, TerrainOnly) && Second.bBlockingHit && Second.Normal.Z > 0. &&
                FVector::DotProduct(First.Normal.GetSafeNormal2D(), Second.Normal.GetSafeNormal2D()) < 0.)
            {
                const FVector Crease = FVector::CrossProduct(First.Normal, Second.Normal).GetSafeNormal();
                if (!Crease.IsNearlyZero())
                    Support = FVector::VectorPlaneProject(FVector::UpVector, Crease).GetSafeNormal();
            }
        }
        if (Support.Z >= WalkableZ)
        {
            Hit = First;
            Hit.ImpactNormal = Support;
            // Callers add the inset compensation to recover the full capsule's landing height.
            Hit.Location.Z -= 1. / Support.Z;
            return true;
        }
    }

    if (!Systems.bGrounded && !First.bBlockingHit) return false;
    // The rounded root clears a riser before its center is over the tread.
    // Find the edge under its toe, then verify an upward-facing surface at sole height.
    FHitResult Edge;
    if (!GetWorld()->SweepSingleByChannel(Edge, Center + FVector(0.,0.,5.), Center - FVector(0.,0.,Depth + Radius + 3.),
        FQuat::Identity, Channel, Body->GetCollisionShape(), Query, TerrainOnly) || !Edge.IsValidBlockingHit()) return false;
    const FVector Toe = Edge.ImpactPoint - Edge.Normal.GetSafeNormal2D() * 1.;
    if (FVector::DistSquared2D(Toe, Center) > FMath::Square(Radius + 2.) ||
        !GetWorld()->LineTraceSingleByChannel(Hit, FVector(Toe.X,Toe.Y,Foot + 5.), FVector(Toe.X,Toe.Y,Foot - Depth - 2.),
            Channel, Query, TerrainOnly) || !Hit.IsValidBlockingHit() || Hit.ImpactNormal.Z < WalkableZ) return false;
    Hit.Location = FVector(Center.X, Center.Y, Hit.ImpactPoint.Z + HalfHeight - 1./Hit.ImpactNormal.Z);
    return true;
}

void ARangeWalker::UpdateJumpJets(float Dt)
{
    auto& S = Systems;
    const auto& Fit = Arsenal.GetLoadout();
    const int Count = Fit.JumpJetCount();
    if (!Count) S.bJets = false;
    const float FuelPerSecond = Fit.JetFuelRate();
    // Sweep each thrust/coast segment so a long frame still respects fuel cut-off, ceilings and landings.
    while (Dt > UE_SMALL_NUMBER)
    {
        float Step = FMath::Min(Dt, 1.f / 45.f);
        if (S.bJets) Step = FMath::Min(Step,S.Fuel / FuelPerSecond);
        if (Step <= UE_SMALL_NUMBER) { S.bJets = false; continue; }
        Dt -= Step;
        const FVector PreviousSlideNormal = SteepSlideNormal;
        SteepSlideNormal = FVector::ZeroVector;
        const FVector PreviousCreaseVelocity = CreaseSlideVelocity;
        CreaseSlideVelocity = FVector::ZeroVector;
        FHitResult Floor;
        S.bGrounded = !S.bJets && S.VerticalSpeed <= 0.f && FindSupport(4.f, Floor);
        if (S.bGrounded)
        {
            SupportedSubstepSeconds += Step;
            FloorNormal = Floor.ImpactNormal;
            const double Lift = Floor.Location.Z + 1. / FMath::Max(FloorNormal.Z, WalkableZ) + GroundClearance - GetActorLocation().Z;
            if (FMath::Abs(Lift) > .1) SweepWalker(TEXT("support_settle"), FVector(0,0,Lift));
            S.VerticalSpeed = 0.f;
            S.Fuel = FMath::Min(1.f,S.Fuel + Step*.16f);
            continue;
        }
        const float Previous = S.VerticalSpeed;
        if (S.bJets)
        {
            PoweredSubstepSeconds += Step;
            S.VerticalSpeed = FMath::Min(950.f, Previous + 1350.f * Step);
            S.Fuel = FMath::Max(0.f,S.Fuel - Step * FuelPerSecond);
            Arsenal.Heat += Step * (IsDragonSlayer() ? 2.25 + (Count - 1) * .125 : 1.7 + (Count - 1) * .09);
            if (S.Fuel <= UE_SMALL_NUMBER) { S.Fuel = 0.f; S.bJets = false; }
        }
        else S.VerticalSpeed = Previous - Step * FreeFallAcceleration;
        const float Travel = (Previous + S.VerticalSpeed)*.5f*Step;
        const double BeforeZ = GetActorLocation().Z;
        FHitResult Contact;
        const FVector VerticalMove(0., 0., Travel);
        SweepWalker(TEXT("vertical"), VerticalMove, &Contact);
        if (Contact.bStartPenetrating && Contact.PenetrationDepth > 0.f && Contact.Normal.Z > 0. &&
            Contact.GetComponent() && Contact.GetComponent()->GetCollisionObjectType() == ECC_WorldStatic)
        {
            // A capsule already inside the floor reports a blocking hit at time zero in every
            // drive direction. Move out along the physics solver's minimum separation vector,
            // sweeping the full chassis so a second wall or a low ceiling can still stop it.
            const double Distance = FMath::Min(MaxGroundStep, Contact.PenetrationDepth + GroundClearance);
            SweepWalker(TEXT("depenetrate"), Contact.Normal * Distance);
            SweepWalker(TEXT("vertical_retry"), VerticalMove, &Contact);
        }
        if (Contact.bBlockingHit)
        {
            if (Travel > 0.f) S.bJets = false;
            else if (CanLandOnHit(Contact))
            {
                S.bGrounded = true;
                FloorNormal = Contact.ImpactNormal;
            }
            else
            {
                // A falling mech glances down a steep face until it finds walkable ground or the wash.
                const float FractionLeft = 1.f - Contact.Time;
                FVector RemainingDown(0., 0., Travel * FractionLeft);
                const double TangentFraction = 1. - FMath::Square(Contact.Normal.Z);
                if (!S.bJets && Previous < 0.f &&
                    !PreviousSlideNormal.IsNearlyZero() && FVector::DotProduct(Contact.Normal, PreviousSlideNormal) > .94)
                {
                    // Previous already measures the vertical component of the slide. Projecting it
                    // again loses that same component every substep, even on a single clear plane.
                    const double PreviousFraction = FMath::Max(.12, 1. - FMath::Square(PreviousSlideNormal.Z));
                    RemainingDown.Z += Previous * (1. / PreviousFraction - 1.) * Step * FractionLeft;
                }
                const FVector Slide = FVector::VectorPlaneProject(RemainingDown, Contact.Normal);
                FHitResult SlideHit;
                SweepWalker(TEXT("slide"), Slide, &SlideHit);
                if (SlideHit.bBlockingHit && SlideHit.Time < .01f &&
                    Contact.Normal.Z > .05 && FVector::DotProduct(Contact.Normal, SlideHit.Normal) > .99)
                {
                    // Separate only if the tangent sweep was actually pinned to the same face.
                    SweepWalker(TEXT("slide_retry_separate"), Contact.Normal * .5);
                    SweepWalker(TEXT("slide_retry"), Slide * (1.f - SlideHit.Time), &SlideHit);
                }
                if (SlideHit.bBlockingHit)
                {
                    if (CanLandOnHit(SlideHit))
                    {
                        S.bGrounded = true;
                        FloorNormal = SlideHit.ImpactNormal;
                    }
                    else
                    {
                        // Wedged in a V-crease between two steep faces: slide downhill along their
                        // intersection so the capsule escapes toward open walkable ground.
                        FVector Crease = FVector::CrossProduct(Contact.Normal, SlideHit.Normal);
                        if (Crease.SizeSquared() > 1.e-4)
                        {
                            Crease.Normalize();
                            if (Crease.Z > 0.) Crease = -Crease;
                            const double FreeTime = Step * FractionLeft * (1. - SlideHit.Time);
                            double Along = FVector::DotProduct(Slide, Crease) * (1. - SlideHit.Time);
                            const bool bFallingInCrease = !S.bJets && Crease.Z < 0. && FreeTime > UE_SMALL_NUMBER;
                            const double Acceleration = -FreeFallAcceleration * Crease.Z;
                            if (bFallingInCrease && !PreviousCreaseVelocity.IsNearlyZero())
                            {
                                // Gravity acts along the intersection. Keep the component of last
                                // frame's actual slide still tangent to both current contacts.
                                const double SpeedAlong = FMath::Max(0., FVector::DotProduct(PreviousCreaseVelocity, Crease));
                                Along = (SpeedAlong + .5 * Acceleration * FreeTime) * FreeTime;
                            }
                            const FVector CreaseStart = GetActorLocation();
                            FHitResult CreaseHit;
                            SweepWalker(TEXT("crease"), Crease * Along, &CreaseHit);
                            if (bFallingInCrease && !CreaseHit.bBlockingHit && Along > 0.)
                            {
                                const double Moved = FVector::DotProduct(GetActorLocation() - CreaseStart, Crease);
                                if (Moved > 0.)
                                    CreaseSlideVelocity = Crease * (FMath::Min(Along, Moved) / FreeTime + .5 * Acceleration * FreeTime);
                            }
                            if (CreaseHit.bBlockingHit && CanLandOnHit(CreaseHit))
                            {
                                S.bGrounded = true;
                                FloorNormal = CreaseHit.ImpactNormal;
                            }
                        }
                        if (!S.bGrounded && CreaseSlideVelocity.IsNearlyZero())
                        {
                            const FVector Escape = (Contact.Normal + SlideHit.Normal).GetSafeNormal2D();
                            if (!Escape.IsNearlyZero())
                                SweepWalker(TEXT("crease_escape"), Escape * FMath::Min(8., FMath::Abs(Travel * (1.f - Contact.Time)) * .5));
                        }
                    }
                }
                if (!S.bGrounded)
                {
                    // Bound downward speed to actual vertical progress so VerticalSpeed never winds up
                    // unboundedly while sliding along steep rock.
                    const double ActualZ = GetActorLocation().Z - BeforeZ;
                    if (S.VerticalSpeed < 0.f)
                    {
                        double Rate = ActualZ / Step;
                        if (!SlideHit.bBlockingHit && ActualZ < 0. && TangentFraction >= .12)
                        {
                            SteepSlideNormal = Contact.Normal;
                            Rate -= .5 * FreeFallAcceleration * Step * TangentFraction;
                        }
                        if (CreaseSlideVelocity.Z < 0.) Rate = CreaseSlideVelocity.Z;
                        S.VerticalSpeed = static_cast<float>(FMath::Clamp(Rate, static_cast<double>(S.VerticalSpeed), 0.));
                    }
                    // Only if physically trapped in a dead-end solid V-pocket with negligible downward drop on
                    // two upward-facing steep faces, ground with the steep normal so uphill climbing stays
                    // blocked (Climb >= StopDeg) while reverse/turn recovery and jet recharge remain possible.
                    if (CreaseSlideVelocity.IsNearlyZero() && Travel < -.05f && ActualZ > -.1 && Contact.Normal.Z >= .35 &&
                        SlideHit.bBlockingHit && SlideHit.Normal.Z >= .35)
                    {
                        S.bGrounded = true;
                        FloorNormal = (Contact.Normal + SlideHit.Normal).GetSafeNormal();
                        if (FloorNormal.Z < .35) FloorNormal = Contact.Normal;
                        S.VerticalSpeed = 0.f;
                        SupportedSubstepSeconds += Step;
                        S.Fuel = FMath::Min(1.f, S.Fuel + Step * .16f);
                    }
                }
            }
            if (Travel > 0.f || S.bGrounded) S.VerticalSpeed = 0.f;
        }
    }
    for (int32 I = 0; I < JetPlumes.Num(); ++I)
    {
        auto* Plume = JetPlumes[I].Get();
        Plume->SetVisibility(S.bJets);
        if (S.bJets)
        {
            const float Length = 2.55f+.32f*FMath::Sin(S.Elapsed*32.f+I*2.4f);
            Plume->SetRelativeScale3D(FVector(.37,.37,Length));
            const FQuat Joint = ChassisMesh->GetSocketQuaternion(Plume->GetAttachSocketName());
            Plume->SetRelativeLocation(Joint.UnrotateVector(FVector(0,0,-50.f*Length)));
        }
    }
    if (S.bJets || bJetAudioActive)
    {
        const FVector Left = ChassisMesh->GetSocketLocation(TEXT("Exhaust_L"));
        const FVector Right = ChassisMesh->GetSocketLocation(TEXT("Exhaust_R"));
        JetLoop->SetWorldLocation((Left + Right) * .5);
    }
    if (S.bJets != bJetAudioActive)
    {
        bJetAudioActive = S.bJets;
        JetValve->Stop();
        if (USoundWave* Transition = S.bJets ? JetIgnition.Get() : JetCutoff.Get())
        {
            JetValve->SetSound(Transition);
            JetValve->Play();
        }
        if (S.bJets && JetLoop->Sound) JetLoop->FadeIn(.065f);
        else if (!S.bJets) JetLoop->FadeOut(.09f, 0.f);
    }
}

void ARangeWalker::SetSweepRecorder(ARangeCanyonBattle* Battle, int32 Seat)
{
    SweepRecorder = Battle;
    SweepSeat = Seat;
}

void ARangeWalker::SweepWalker(const TCHAR* Phase, const FVector& Delta, FHitResult* Hit)
{
    const auto* Recorder = SweepRecorder.Get();
    if (!Recorder || !Recorder->IsRecordingSweepNow())
    {
        AddActorWorldOffset(Delta, true, Hit);
        return;
    }
    FHitResult RecordedHit;
    FHitResult* Actual = Hit ? Hit : &RecordedHit;
    AddActorWorldOffset(Delta, true, Actual);
    if (Actual->bBlockingHit) Recorder->RecordBlockingSweep(SweepSeat, Phase, Delta, *Actual);
}

const ARangeWalker* ARangeWalker::RecentPilotDriveBlocker() const
{
    return GFrameCounter - PilotDriveBlockFrame <= 1 ? PilotDriveBlocker.Get() : nullptr;
}

float ARangeWalker::MoveChassis(const FVector& Delta, bool* bRisingAlongSlope)
{
    if (bRisingAlongSlope) *bRisingAlongSlope = false;
    if (Delta.IsNearlyZero()) return 0.f;
    FVector Start = GetActorLocation();
    FVector Along = Delta;
    if (Systems.bGrounded) Along.Z = -(FloorNormal.X*Delta.X + FloorNormal.Y*Delta.Y) / FMath::Max(FloorNormal.Z, WalkableZ);
    FHitResult Wall;
    SweepWalker(TEXT("chassis"), Along, &Wall);
    if (Systems.bGrounded && Wall.bStartPenetrating && Wall.GetComponent() &&
        Wall.GetComponent()->GetCollisionObjectType() == ECC_WorldStatic)
    {
        // A sweep that starts inside rock has no valid contact time for the normal
        // step or wall-slide path. Use the capsule's minimum separation and retry.
        const double Backoff = FMath::Min(MaxGroundStep, Wall.PenetrationDepth + GroundClearance);
        const FVector BeforeSeparation = GetActorLocation();
        SweepWalker(TEXT("drive_depenetrate"), Wall.Normal * Backoff);
        Start += GetActorLocation() - BeforeSeparation;
        SweepWalker(TEXT("chassis_retry"), Along, &Wall);
    }
    if (bObservePilotDriveBlocks)
    {
        PilotDriveBlocker = (Wall.bBlockingHit && Wall.Time <= 0.18f && Along.SizeSquared2D() >= 1.) ?
            Cast<ARangeWalker>(Wall.GetActor()) : nullptr;
        PilotDriveBlockFrame = GFrameCounter;
    }
    if (bRisingAlongSlope && Systems.bJets && !Systems.bGrounded && Systems.VerticalSpeed > 0.f &&
        Wall.IsValidBlockingHit() && Wall.GetComponent() && Wall.GetComponent()->GetCollisionObjectType() == ECC_WorldStatic)
    {
        // The lift sweep already opened a little forward room along this face. A vertical
        // wall, overhang, or chassis collision cannot supply this kind of uphill clearance.
        *bRisingAlongSlope = Wall.ImpactNormal.Z > UE_KINDA_SMALL_NUMBER &&
            FVector::DotProduct(Wall.ImpactNormal, Delta) < 0. && FVector::DistSquared2D(Start, GetActorLocation()) > UE_SMALL_NUMBER;
    }

    if (Systems.bGrounded && !Systems.bJets && Wall.IsValidBlockingHit())
    {
        const FVector Left = Delta * (1. - Wall.Time);
        const FVector N = Wall.ImpactNormal;
        double Rise;
        FVector Tread, TreadNormal;
        if (MeasureGroundStep(*this, Wall, Left, Rise, Tread, TreadNormal))
        {
            FHitResult Floor, Contact;
            bool bBlockedAbove = false;
            if (FindSupport(4.f, Floor))
            {
                // Restore the start of the step if the raised capsule hits a lintel
                // or second blocker, or if it cannot put a foot on the landing.
                FScopedMovementUpdate Step(GetRootComponent());
                SweepWalker(TEXT("step_lift"), FVector(0., 0., Rise), &Contact);
                bBlockedAbove = Contact.bBlockingHit;
                if (!bBlockedAbove) SweepWalker(TEXT("step_forward"), Left, &Contact);
                const auto* Root = CastChecked<UCapsuleComponent>(GetRootComponent());
                // A down-sweep of the rounded capsule can encounter the bevel before the walkable tread.
                const FVector Sole = GetActorLocation() - FVector(0., 0., Root->GetScaledCapsuleHalfHeight() + GroundClearance);
                const bool bToeOnTread = FVector::DistSquared2D(Sole, Tread) <= FMath::Square(Root->GetScaledCapsuleRadius() + 2.) &&
                    Tread.Z <= Sole.Z + 3. && Sole.Z - Tread.Z <= 10.;
                const float SupportDepth = static_cast<float>(FMath::Max(4., Rise + 8.));
                if (Contact.bBlockingHit || (!bToeOnTread && !FindSupport(SupportDepth, Floor))) Step.RevertMove();
                else
                {
                    // The full lift checked clearance. Settle the rounded sole onto the first
                    // surface beneath this frame's actual horizontal position.
                    SweepWalker(TEXT("step_settle"), FVector(0., 0., -Rise));
                }
            }
            // Leave the rounded toe clear of the edge when the roof prevents a step.
            // Otherwise repeated short sweeps can wedge it upward a few millimetres at a time.
            if (bBlockedAbove) SweepWalker(TEXT("step_escape"), Wall.Normal.GetSafeNormal2D() * (2. * GroundClearance));
        }
        else if (N.Z >= WalkableZ)
        {
            SweepWalker(TEXT("floor_clearance"), FVector(0,0,GroundClearance));
            FHitResult NextWall;
            SweepWalker(TEXT("floor_forward"), FVector(Left.X,Left.Y,-(N.X*Left.X+N.Y*Left.Y)/N.Z), &NextWall);
            if (NextWall.IsValidBlockingHit() && NextWall.ImpactNormal.Z >= WalkableZ)
            {
                const FVector Left2 = Left * (1. - NextWall.Time);
                const FVector N2 = NextWall.ImpactNormal;
                SweepWalker(TEXT("floor_retry_clearance"), FVector(0,0,GroundClearance));
                SweepWalker(TEXT("floor_retry"), FVector(Left2.X,Left2.Y,-(N2.X*Left2.X+N2.Y*Left2.Y)/N2.Z));
            }
        }
        else
        {
            // The part of a glancing movement along a steep face still clears the blocker.
            SweepWalker(TEXT("wall_tangent"), FVector::VectorPlaneProject(Left, Wall.Normal.GetSafeNormal2D()));
        }
    }
    if (Systems.bGrounded)
    {
        FHitResult Floor;
        const float Follow = FMath::Min(75.f,static_cast<float>(Delta.Size2D())*1.30f+6.f);
        if (FindSupport(Follow,Floor))
        {
            FloorNormal = Floor.ImpactNormal;
            const double Height = Floor.Location.Z + 1./FMath::Max(FloorNormal.Z, WalkableZ) + GroundClearance;
            SweepWalker(TEXT("floor_follow"), FVector(0,0,Height-GetActorLocation().Z));
        }
        else Systems.bGrounded = false;
    }
    return FVector::Dist2D(Start,GetActorLocation());
}
