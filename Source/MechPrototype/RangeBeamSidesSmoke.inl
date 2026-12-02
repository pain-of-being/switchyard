// -RangeSmoke -RangeBeamSides fires each arm pair of lasers in the pilot's own first-person view: once as dropped,
// then legs turned toward the nearest training pilot in clear sight at practical range and selected with R. Both
// beams of each pair must leave their muzzles, stop where the beam trace stops, render, and carry a glow that runs
// from muzzle to impact without passing either and stays legible at range. Built for the 2017 Canyon drop.
// Captures Clear-<Scene>-<Pair>.png and Beams-<Scene>-<Pair>.png from the same pose for a pixel comparison.

#include "Components/InstancedStaticMeshComponent.h"

namespace RangeBeamSides
{
struct FPair
{
    const TCHAR* Name;
    const char* Id;
};
constexpr FPair Pairs[] = {{TEXT("ERLarge"), Armory::ERLargeLaser.Id}, {TEXT("ERMedium"), Armory::ERMediumLaser.Id}};
constexpr int32 PairCount = UE_ARRAY_COUNT(Pairs);
// Glow width on screen beyond 20 m from the eye, at 900 lines; the production slope gives about 12.
constexpr double MinGlowPixels = 9.;
constexpr double ReadyTimeout = 12.;
}

void FRangeSmokeCheck::StartBeamSides()
{
    const FIntPoint Size = Controller.GetLocalPlayer()->ViewportClient->Viewport->GetSizeXY();
    UE_LOG(LogTemp, Display, TEXT("Beam sides | map %s | pilot %s yaw %.1f | arm lock %d | zoom %.2f | viewport %dx%d"),
        *Range.GetWorld()->GetMapName(), *Pilot.GetActorLocation().ToCompactString(), Pilot.GetActorRotation().Yaw,
        Pilot.IsArmLocked(), Pilot.GetZoom(), Size.X, Size.Y);
    const FVector Eye = Pilot.GetSightOrigin();
    double Best = TNumericLimits<double>::Max();
    for (auto* Contact : Range.GetHostiles())
    {
        if (!Contact) continue;
        const FVector Hull = Contact->GetRegionCenter(ERegion::Hull);
        const double Meters = FVector::Distance(Eye, Hull) * .01;
        const bool bSeen = Range.TraceRange(Eye, Hull + (Hull - Eye).GetSafeNormal() * 500., &Pilot).Walker == Contact;
        UE_LOG(LogTemp, Display, TEXT("Beam sides | contact %s | %.0f m | in sight %d"), *Contact->GetName(), Meters, bSeen);
        if (bSeen && Meters > 120. && Meters < 650. && Meters < Best)
        {
            Best = Meters;
            BeamSidesTarget = Contact;
        }
    }
    Check(BeamSidesTarget.IsValid(), TEXT("a training pilot stands in clear sight at practical range from the drop"));
    BeamSidesStep = 0;
    StepBeamSides();
}

void FRangeSmokeCheck::StepBeamSides()
{
    using namespace RangeBeamSides;
    const int32 Scene = BeamSidesStep / (PairCount * 4), Pair = BeamSidesStep / 4 % PairCount, Phase = BeamSidesStep % 4;
    if (Scene > 1 || (Scene == 1 && !BeamSidesTarget.IsValid()))
    {
        UE_LOG(LogTemp, Display, TEXT("Range beam sides %s | %s"), bPassed ? TEXT("PASSED") : TEXT("FAILED"), *Range.GetBuildLabel());
        FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
        return;
    }
    if (Scene == 1 && Pair == 0 && Phase == 0 && BeamSidesAim == 0)
    {
        // Turn the legs toward the contact, then face it through the normal mouse path.
        const FVector Hull = BeamSidesTarget->GetRegionCenter(ERegion::Hull);
        Pilot.SetActorRotation(FRotator(0., (Hull - Pilot.GetActorLocation()).Rotation().Yaw, 0.));
        AimBeamSides();
        return;
    }
    // Both arms of the pair, and the one group that fires them together.
    const auto& Fit = Pilot.GetArsenal().GetLoadout();
    int32 Mounts[2] = {INDEX_NONE, INDEX_NONE};
    for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        const auto* Weapon = Fit.WeaponAt(Mount);
        const auto Region = TimberWolf::Hardpoints[Mount].Region;
        if (Weapon && Armory::SameId(Weapon->Id, Pairs[Pair].Id) && (Region == ERegion::LeftArm || Region == ERegion::RightArm))
            Mounts[Region == ERegion::RightArm] = Mount;
    }
    int32 Group = 0;
    for (int32 Candidate = TimberWolf::GroupCount; Candidate >= 1; --Candidate)
        if (Mounts[0] != INDEX_NONE && Mounts[1] != INDEX_NONE &&
            Pilot.GetArsenal().Groups.Has(Mounts[0], Candidate) && Pilot.GetArsenal().Groups.Has(Mounts[1], Candidate))
            Group = Candidate;
    const FString Name = FString::Printf(TEXT("%s-%s"), Scene ? TEXT("Target") : TEXT("Spawn"), Pairs[Pair].Name);
    if (Phase == 0)
    {
        Check(Group > 0, *FString::Printf(TEXT("one weapon group fires both arm %s lasers"), Pairs[Pair].Name));
        if (Group == 0)
        {
            BeamSidesStep += 4;
            After(.1f, &FRangeSmokeCheck::StepBeamSides);
            return;
        }
        // Wait out the previous volley's cooldown.
        const auto Readiness = Pilot.GetGroupReadiness(Group);
        if (Readiness.Ready < Readiness.Assigned && (BeamSidesWait += .25f) < ReadyTimeout)
        {
            After(.25f, &FRangeSmokeCheck::StepBeamSides);
            return;
        }
        Check(Readiness.Ready == Readiness.Assigned, *FString::Printf(TEXT("group %d recharges for %s"), Group, *Name));
        BeamSidesWait = 0.f;
        ++BeamSidesStep;
        After(.25f, &FRangeSmokeCheck::StepBeamSides);
        return;
    }
    ++BeamSidesStep;
    if (Phase == 1)
    {
        Capture(*(TEXT("Clear-") + Name + TEXT(".png")));
        After(.25f, &FRangeSmokeCheck::StepBeamSides);
        return;
    }
    if (Phase == 2)
    {
        static const FKey GroupKeys[] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six};
        Tap(GroupKeys[Group - 1]);
        After(.35f, &FRangeSmokeCheck::StepBeamSides);
        return;
    }
    CheckBeamPair(Name, Mounts, Scene == 1 ? BeamSidesTarget.Get() : nullptr);
    Capture(*(TEXT("Beams-") + Name + TEXT(".png")));
    After(.25f, &FRangeSmokeCheck::StepBeamSides);
}

void FRangeSmokeCheck::AimBeamSides()
{
    const FVector Point = BeamSidesTarget->GetRegionCenter(ERegion::Hull);
    const auto Error = ((Point - Pilot.GetSightOrigin()).Rotation() - Pilot.GetSightDirection().Rotation()).GetNormalized();
    if (++BeamSidesAim < 240 && (FMath::Abs(Error.Yaw) > .03 || FMath::Abs(Error.Pitch) > .03 || BeamSidesAim < 30))
    {
        AimPilot(Point);
        After(.05f, &FRangeSmokeCheck::AimBeamSides);
        return;
    }
    Check(FMath::Abs(Error.Yaw) <= .03 && FMath::Abs(Error.Pitch) <= .03, TEXT("the sight settles on the practical-range contact"));
    if (Pilot.GetSelectedContact() != BeamSidesTarget.Get()) Tap(EKeys::R);
    After(1.f, &FRangeSmokeCheck::StepBeamSides);
}

void FRangeSmokeCheck::CheckBeamPair(const FString& Name, const int32 (&Mounts)[2], const ARangeWalker* Contact)
{
    using namespace RangeBeamSides;
    if (Contact) Check(Pilot.GetSelectedContact() == Contact, *FString::Printf(TEXT("%s: R selects the practical-range contact"), *Name));
    const double Now = Range.GetWorld()->GetTimeSeconds();
    const FVector Camera = Controller.PlayerCameraManager->GetCameraLocation();
    const FIntPoint Size = Controller.GetLocalPlayer()->ViewportClient->Viewport->GetSizeXY();
    const auto* Sprites = FindObject<UInstancedStaticMeshComponent>(&Pilot, TEXT("WeaponFlightGlowAndSmoke"));
    const bool bFree = !Pilot.IsArmLocked();
    const auto Sight = Pilot.GetAimContact(Range, bFree);
    const FVector Axis = bFree ? Pilot.GetWeaponAimDirection() : Pilot.GetSightDirection();
    auto ToScreen = [&](const FVector& Point, FVector2D& Screen)
    {
        return Controller.ProjectWorldLocationToScreen(Point, Screen, true) && Screen.X >= 0. && Screen.Y >= 0. &&
            Screen.X < Size.X && Screen.Y < Size.Y;
    };
    double OnScreen[2] = {0., 0.}, Narrowest[2] = {0., 0.};
    for (int32 Side = 0; Side < 2; ++Side)
    {
        const int32 Mount = Mounts[Side];
        const TCHAR* Arm = Side ? TEXT("right") : TEXT("left");
        const FString Socket = UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket);
        const auto* Beam = FindObject<UStaticMeshComponent>(&Pilot, *(TEXT("Beam_") + Socket));
        FVector Start, End;
        const bool bBurning = Beam && Pilot.GetActiveBeamSegment(Mount, Start, End);
        Check(bBurning, *FString::Printf(TEXT("%s: the %s beam burns"), *Name, Arm));
        if (!bBurning) continue;
        const FVector Muzzle = Pilot.GetMuzzleLocation(Mount);
        const double Reach = TimberWolf::Weapons[static_cast<int32>(*Pilot.GetArsenal().MountedWeapon(Mount))].MaxMeters * 100.;
        const auto Impact = Range.TraceBeam(Muzzle, Axis, Reach, Sight, &Pilot);
        const double Length = FVector::Distance(Start, End);
        const FVector Unit = (End - Start).GetSafeNormal();
        Check(FVector::Distance(Start, Muzzle) < 1., *FString::Printf(TEXT("%s: the %s beam leaves its muzzle"), *Name, Arm));
        Check(FVector::Distance(End, Impact.Point) < 5., *FString::Printf(TEXT("%s: the %s beam stops where its trace stops"), *Name, Arm));
        if (Contact) Check(Impact.Walker == Contact, *FString::Printf(TEXT("%s: the %s beam reaches the contact"), *Name, Arm));
        Check(Now - Beam->GetLastRenderTimeOnScreen() < .1, *FString::Printf(TEXT("%s: the %s beam renders on screen"), *Name, Arm));

        // The glow quads laid along this beam.
        TArray<FVector2D> Spans;
        Narrowest[Side] = TNumericLimits<double>::Max();
        for (int32 Index = 0; Sprites && Index < Sprites->GetInstanceCount(); ++Index)
        {
            FTransform Quad;
            if (!Sprites->GetInstanceTransform(Index, Quad, true) || Sprites->PerInstanceSMCustomData[Index * 6 + 4] != 1.f) continue;
            const FVector Center = Quad.GetLocation();
            const double Along = FVector::DotProduct(Center - Start, Unit);
            if (FMath::Abs(FVector::DotProduct(Quad.GetUnitAxis(EAxis::X), Unit)) < .99999 ||
                FVector::Distance(Center, Start + Unit * Along) > 1.) continue;
            const double Half = 50. * Quad.GetScale3D().X;
            Spans.Emplace(Along - Half, Along + Half);
            const FVector Across = Quad.GetUnitAxis(EAxis::Y) * 50. * Quad.GetScale3D().Y;
            FVector2D A, B;
            if (FVector::Distance(Camera, Center) > 2000. && Controller.ProjectWorldLocationToScreen(Center - Across, A, true) &&
                Controller.ProjectWorldLocationToScreen(Center + Across, B, true))
                Narrowest[Side] = FMath::Min(Narrowest[Side], FVector2D::Distance(A, B) * 900. / Size.Y);
        }
        Spans.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
        double Reached = Spans.IsEmpty() ? -1. : Spans[0].Y, Furthest = Reached;
        bool bGap = false;
        for (const auto& Span : Spans)
        {
            bGap |= Span.X > Reached + 1.;
            Reached = FMath::Max(Reached, Span.Y);
            Furthest = FMath::Max(Furthest, Span.Y);
        }
        Check(!Spans.IsEmpty() && FMath::Abs(Spans[0].X) < 1. && FMath::Abs(Furthest - Length) < 1. && !bGap,
            *FString::Printf(TEXT("%s: the %s glow runs unbroken from muzzle to impact and passes neither"), *Name, Arm));
        Check(Narrowest[Side] >= MinGlowPixels && Narrowest[Side] < 1.e6, *FString::Printf(TEXT("%s: the %s glow stays legible at range"), *Name, Arm));

        // On-screen run of the beam, sampled from its muzzle out, and the path the image comparison follows.
        FString Path;
        FVector2D Last;
        bool bLast = false;
        for (double Meters = .5; ; Meters *= 1.08)
        {
            const double Cm = FMath::Min(Meters * 100., Length);
            FVector2D Screen;
            const bool bSeen = ToScreen(Start + Unit * Cm, Screen);
            if (bSeen && bLast) OnScreen[Side] += FVector2D::Distance(Last, Screen);
            if (bSeen) Path += FString::Printf(TEXT(" %.1f:%.1f,%.1f,0"), Cm * .01, Screen.X, Screen.Y);
            Last = Screen;
            bLast = bSeen;
            if (Cm >= Length) break;
        }
        UE_LOG(LogTemp, Display, TEXT("Beam sides | %s | mount %d %s | diameter %.1f cm | length %.1f m | rendered %.3f s ago | glow %d quads, narrowest %.1f px | on screen %.0f px | path%s"),
            *Name, Mount, *Socket, 100. * Beam->GetComponentScale().X, Length * .01, Now - Beam->GetLastRenderTimeOnScreen(),
            Spans.Num(), Narrowest[Side], OnScreen[Side], *Path);
    }
    Check(OnScreen[0] > 100. && OnScreen[1] > 100. && FMath::Abs(OnScreen[0] - OnScreen[1]) < .1 * FMath::Max(OnScreen[0], OnScreen[1]),
        *FString::Printf(TEXT("%s: both beams cross a like stretch of the screen"), *Name));
    Check(FMath::Abs(Narrowest[0] - Narrowest[1]) < .15 * FMath::Max(Narrowest[0], Narrowest[1]),
        *FString::Printf(TEXT("%s: both glows read alike"), *Name));
}
