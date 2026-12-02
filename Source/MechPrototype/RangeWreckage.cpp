#include "RangeWalker.h"
#include "RangeImpactFXComponent.h"
#include "TimberWolfMeshComponent.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"

using MechChassis::ERegion;

namespace
{
constexpr float WreckGravity = 980.f;
// The knees give way as fast as the hull can drop. It starts to tip before they finish, gathers speed all the
// way over and rocks once where it lands. These are authored timings, not measurements.
constexpr float WreckBuckleTime = .55f;
constexpr float WreckTipStart = .30f;
constexpr float WreckTipTime = 1.6f;
constexpr float WreckRockTime = 1.f;
constexpr float WreckSecondaries[] = {.15f, .55f, 1.f};

// The joint that leaves the chassis with a lost section. A side torso takes its missile pod and lower gun; the
// arm beyond it is lost with it and falls as a piece of its own. A leg stays, because the chassis still stands
// on it, and losing the cockpit or the hull brings the whole chassis down instead.
FName WreckShedRoot(ERegion Region)
{
    switch (Region)
    {
        case ERegion::LeftArm: return TEXT("UpperArm_L");
        case ERegion::RightArm: return TEXT("UpperArm_R");
        case ERegion::LeftTorso: return TEXT("Side_L");
        case ERegion::RightTorso: return TEXT("Side_R");
        default: return NAME_None;
    }
}

// How far a box reaches below its centre in a given attitude.
double WreckBoxReach(const FQuat& Attitude, const FVector& Extent)
{
    return FMath::Abs(Attitude.GetAxisX().Z) * Extent.X + FMath::Abs(Attitude.GetAxisY().Z) * Extent.Y +
        FMath::Abs(Attitude.GetAxisZ().Z) * Extent.Z;
}
}

int32 ARangeWalker::GetWreckPiecesAtRest() const
{
    int32 Count = 0;
    for (const FWreckPiece& Piece : WreckPieces) Count += Piece.bRest;
    return Count;
}

void ARangeWalker::UpdateWreckage(float Dt)
{
    // Follow the damage model, however a section came to be lost or repaired.
    bool bRepaired = Fall.bActive && !Damage.IsMechDestroyed();
    for (ERegion Region : MechChassis::AllRegions)
        bRepaired |= IsSectionShed(Region) && !Damage.IsDisabled(Region);
    if (bRepaired) ResetWreckage();
    for (ERegion Region : MechChassis::AllRegions)
        if (Damage.IsDisabled(Region) && !IsSectionShed(Region) && !WreckShedRoot(Region).IsNone()) ShedSection(Region);
    if (Damage.IsMechDestroyed() && !Fall.bActive) BeginCollapse();
    UpdateWreckPieces(Dt);
    if (Fall.bActive) UpdateCollapse(Dt);
}

void ARangeWalker::ResetWreckage()
{
    for (int32 I = 0; I < FittedModels.Num(); ++I)
        if (FittedModels[I]->GetAttachParent() != ChassisMesh)
        {
            FittedModels[I]->AttachToComponent(ChassisMesh, FAttachmentTransformRules::KeepRelativeTransform, MuzzleSockets[I]);
            FittedModels[I]->SetCustomDepthStencilValue(ChassisMesh->CustomDepthStencilValue);
        }
    for (UTimberWolfMeshComponent* Skin : WreckMeshes)
        if (Skin) Skin->DestroyComponent();
    WreckMeshes.Reset();
    WreckPieces.Reset();
    const bool bStanding = !Fall.bActive && !ShedSections;
    ShedSections = 0;
    Fall = {};
    WreckBlow = FVector::ZeroVector;
    if (bStanding) return;
    ChassisMesh->SetCollapse(0.f, 0.f, FRotator::ZeroRotator, 0.f);
    ChassisMesh->DrawBones({});
    FootFrame->SetRelativeLocationAndRotation(FVector(0., 0., -ActualHalfHeight()), FQuat::Identity);
}

double ARangeWalker::FindWreckFloor(const FVector& Above, double Fallback) const
{
    FHitResult Hit;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(RangeWreckFloor), false, this);
    return GetWorld()->LineTraceSingleByObjectType(Hit, Above, Above - FVector(0, 0, 6000),
        FCollisionObjectQueryParams(ECC_WorldStatic), Query) && Hit.ImpactNormal.Z >= .67 ? Hit.ImpactPoint.Z : Fallback;
}

void ARangeWalker::ShedSection(ERegion Region)
{
    ShedSections |= MechChassis::RegionBit(Region);
    const FName Root = WreckShedRoot(Region);
    const FTransform Frame = ChassisMesh->GetComponentTransform();

    // The piece is a second skin of the same chassis that draws only what broke away, in the pose it left in.
    auto* Skin = NewObject<UTimberWolfMeshComponent>(this);
    Skin->SetSkinnedAssetAndUpdate(ChassisMesh->GetSkinnedAsset());
    Skin->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Skin->SetGenerateOverlapEvents(false);
    Skin->SetCanEverAffectNavigation(false);
    // It reads cold on thermal, and its finish is the worn, dead one whichever section it shows.
    Skin->SetRenderCustomDepth(true);
    Skin->SetCustomDepthStencilValue(13);
    for (int32 Index = 0; Index < static_cast<int32>(MechChassis::RegionCount); ++Index)
    {
        Skin->SetCustomPrimitiveDataFloat(Index, .56f);
        Skin->SetCustomPrimitiveDataFloat(8 + Index, 1.f);
    }
    Skin->SetCustomPrimitiveDataFloat(16, 0.f);
    Skin->SetWorldTransform(Frame);
    Skin->RegisterComponent();
    Skin->SetMountLayout(Arsenal.GetLoadout());
    Skin->DrawBones(MakeArrayView(&Root, 1), true);
    Skin->CopyPose(*ChassisMesh);
    for (int32 I = 0; I < FittedModels.Num(); ++I)
        if (Arsenal.GetLoadout().RegionForMount(I) == Region)
        {
            FittedModels[I]->AttachToComponent(Skin, FAttachmentTransformRules::KeepRelativeTransform, MuzzleSockets[I]);
            FittedModels[I]->SetCustomDepthStencilValue(13);
        }

    TArray<FName> Gone;
    for (ERegion Lost : MechChassis::AllRegions)
        if (IsSectionShed(Lost)) Gone.Add(WreckShedRoot(Lost));
    ChassisMesh->DrawBones(Gone);

    TArray<FVector> Corners;
    Skin->GetDrawnCorners(Corners);
    FBox Box(ForceInit);
    for (const FVector& Corner : Corners) Box += Corner;
    if (!Box.IsValid)
        Box = FBox::BuildAABB(ChassisMesh->GetSocketTransform(Root, RTS_Component).GetLocation(), FVector(40.));

    FWreckPiece& Piece = WreckPieces.AddDefaulted_GetRef();
    WreckMeshes.Add(Skin);
    Piece.Region = Region;
    Piece.StartRotation = Frame.GetRotation();
    Piece.LocalCenter = Box.GetCenter();
    Piece.Extent = Box.GetExtent();
    Piece.Position = Frame.TransformPosition(Piece.LocalCenter);
    Piece.Floor = FootFrame->GetComponentLocation().Z;

    // Thrown outward from the hull and up, shoved along by the blow, carrying the chassis's own speed, and
    // turning so that its top leads the way out.
    FRandomStream Random(7919 * (static_cast<int32>(Region) + 1) + 104729 * ++WreckSerial);
    FVector Out = (Piece.Position - Frame.GetLocation()).GetSafeNormal2D();
    if (Out.IsNearlyZero()) Out = GetActorRightVector();
    Piece.Velocity = Out * Random.FRandRange(190.f, 270.f) + WreckBlow.GetSafeNormal2D() * Random.FRandRange(60.f, 140.f) +
        FVector(0., 0., Random.FRandRange(170.f, 260.f)) + GetActorForwardVector() * Speed;
    Piece.Spin = FVector::CrossProduct(FVector::UpVector, Out) * Random.FRandRange(1.6f, 3.2f) + Random.VRand() * .9;
    ImpactFX->RecordWreckBurn(Piece.Position, .3 * Piece.Velocity, 1.4f, true);
}

void ARangeWalker::UpdateWreckPieces(float Dt)
{
    for (int32 Index = 0; Index < WreckPieces.Num(); ++Index)
    {
        FWreckPiece& Piece = WreckPieces[Index];
        UTimberWolfMeshComponent* Skin = WreckMeshes[Index];
        if (Piece.bRest || !Skin) continue;
        Piece.Age += Dt;
        if (Piece.bDown)
        {
            // On the ground it turns onto its flat side and slides to a stop.
            Piece.Settle = FMath::Min(1.f, Piece.Settle + Dt / .28f);
            Piece.Rotation = FQuat::Slerp(Piece.SettleFrom, Piece.SettleTo, FMath::SmoothStep(0.f, 1.f, Piece.Settle));
            Piece.Velocity *= FMath::Exp(-6.f * Dt);
        }
        else
        {
            Piece.Velocity.Z -= WreckGravity * Dt;
            const double Rate = Piece.Spin.Size();
            if (Rate > UE_SMALL_NUMBER)
                Piece.Rotation = (FQuat(Piece.Spin / Rate, Rate * Dt) * Piece.Rotation).GetNormalized();
        }
        Piece.Position += Piece.Velocity * Dt;

        const FQuat Attitude = Piece.Rotation * Piece.StartRotation;
        const double Under = WreckBoxReach(Attitude, Piece.Extent);
        Piece.Floor = FindWreckFloor(Piece.Position + FVector(0., 0., Under + 150.), Piece.Floor);
        if (Piece.bDown)
        {
            Piece.Position.Z = Piece.Floor + Under;
            Piece.bRest = Piece.Settle >= 1.f && Piece.Velocity.SizeSquared() < 25.;
        }
        else if (Piece.Velocity.Z < 0. && Piece.Position.Z - Under <= Piece.Floor)
        {
            Piece.Position.Z = Piece.Floor + Under;
            ImpactFX->RecordWreckDust(FVector(Piece.Position.X, Piece.Position.Y, Piece.Floor + 6.),
                Piece.bBounced ? .9f : .6f);
            if (!Piece.bBounced && Piece.Velocity.Z < -320.)
            {
                // A hard first landing throws it up again with most of its spin and speed spent.
                Piece.bBounced = true;
                Piece.Velocity = FVector(.55 * Piece.Velocity.X, .55 * Piece.Velocity.Y, -.24 * Piece.Velocity.Z);
                Piece.Spin *= .45;
            }
            else
            {
                const FVector& Extent = Piece.Extent;
                const int32 Thin = Extent.X <= Extent.Y && Extent.X <= Extent.Z ? 0 : Extent.Y <= Extent.Z ? 1 : 2;
                FVector Axis = FVector::ZeroVector;
                Axis[Thin] = 1.;
                const FVector Flat = Attitude.RotateVector(Axis);
                Piece.SettleFrom = Piece.Rotation;
                Piece.SettleTo = (FQuat::FindBetweenNormals(Flat, Flat.Z < 0. ? FVector::DownVector : FVector::UpVector) *
                    Piece.Rotation).GetNormalized();
                Piece.Velocity.Z = 0.;
                Piece.bDown = true;
            }
        }
        // It trails soot while it is in the air.
        if (!Piece.bDown && Piece.Age < 1.8f && Piece.Age >= Piece.NextSmoke)
        {
            Piece.NextSmoke = Piece.Age + .07f;
            ImpactFX->RecordWreckBurn(Piece.Position, .2 * Piece.Velocity, .7f, false);
        }
        Skin->SetWorldLocationAndRotation(Piece.Position - Attitude.RotateVector(Piece.LocalCenter), Attitude);
    }
}

void ARangeWalker::PoseWreck()
{
    // Re-pose where it stands. No time passes, so the gait stays as the living chassis left it.
    const bool bPilot = !bRangeTarget && IsPlayerControlled();
    ChassisMesh->Pose(0.f, TorsoYaw, bPilot ? WeaponYaw - TorsoYaw : 0.f, bPilot ? WeaponPitch : 0.f, 0.f, 0.f,
        bPilot && !Systems.bGrounded, false);
}

void ARangeWalker::BeginCollapse()
{
    Fall = {};
    Fall.bActive = true;
    // It goes down away from the blow that killed it. With nothing to go by it falls on its face.
    FVector Toward = GetActorTransform().InverseTransformVectorNoScale(WreckBlow);
    Toward.Z = 0.;
    Fall.Toward = Toward.Normalize() ? Toward : FVector::ForwardVector;
    Fall.Lead = Fall.Toward.Y < 0. ? 0 : 1;

    // It comes to rest at the angle that lays its centre lowest. Fold it up as it will lie and measure that.
    ChassisMesh->SetCollapse(Fall.Lead == 0 ? 1.f : .7f, Fall.Lead == 1 ? 1.f : .7f, FRotator::ZeroRotator, 26.f);
    PoseWreck();
    TArray<FVector> Corners;
    ChassisMesh->GetDrawnCorners(Corners);
    if (Corners.IsEmpty()) return;
    const FTransform ToFeet = ChassisMesh->GetRelativeTransform();
    FBox Box(ForceInit);
    for (FVector& Corner : Corners)
    {
        Corner = ToFeet.TransformPosition(Corner);
        Box += Corner;
    }
    const FVector Axis = FVector::CrossProduct(FVector::UpVector, Fall.Toward);
    double Least = UE_BIG_NUMBER;
    for (int32 Degrees = 55; Degrees <= 120; ++Degrees)
    {
        const FQuat Tilt(Axis, FMath::DegreesToRadians(static_cast<double>(Degrees)));
        double Lowest = UE_BIG_NUMBER;
        for (const FVector& Corner : Corners) Lowest = FMath::Min(Lowest, Tilt.RotateVector(Corner).Z);
        const double Height = Tilt.RotateVector(Box.GetCenter()).Z - Lowest;
        if (Height < Least)
        {
            Least = Height;
            Fall.RestAngle = static_cast<float>(Degrees);
        }
    }
}

void ARangeWalker::UpdateCollapse(float Dt)
{
    Fall.Age += Dt;
    // Fires inside go off as it falls, and what is left keeps smouldering.
    for (; Fall.Bursts < UE_ARRAY_COUNT(WreckSecondaries) && Fall.Age >= WreckSecondaries[Fall.Bursts]; ++Fall.Bursts)
    {
        const ERegion Seat = Fall.Bursts == 1 ? ERegion::Cockpit : ERegion::Hull;
        ImpactFX->RecordWreckBurn(GetRegionCenter(Seat), FVector::ZeroVector, 1.5f, true);
    }
    if (Fall.Age >= Fall.NextSmoke)
    {
        Fall.NextSmoke = Fall.Age + .2f;
        ImpactFX->RecordWreckBurn(GetRegionCenter(ERegion::Hull), FVector(0., 0., 60.), 1.3f, false);
    }
    if (Fall.bRest) return;

    const float Drop = FMath::Square(FMath::Min(1.f, Fall.Age / WreckBuckleTime));
    const float Tip = FMath::Clamp((Fall.Age - WreckTipStart) / WreckTipTime, 0.f, 1.f);
    const float Landed = Fall.Age - WreckTipStart - WreckTipTime;
    Fall.Angle = Fall.RestAngle * FMath::Pow(Tip, 2.4f);
    if (Landed > 0.f) Fall.Angle -= 3.f * FMath::Exp(-Landed / .16f) * FMath::Abs(FMath::Sin(17.5f * Landed));

    // Both knees go together; the leg away from the fall is dragged straighter as the hull goes over. The hull
    // sags on its waist toward the fall and the arms hang.
    float Buckle[2] = {Drop, Drop};
    Buckle[1 - Fall.Lead] *= 1.f - .3f * Tip;
    const float Sag = FMath::SmoothStep(0.f, .5f, Fall.Age);
    const FVector Lean = Fall.Toward.RotateAngleAxis(-TorsoYaw, FVector::UpVector);
    ChassisMesh->SetCollapse(Buckle[0], Buckle[1], FRotator(-9. * Lean.X * Sag, 0., 7. * Lean.Y * Sag), 26.f * Sag);
    PoseWreck();

    // Tip the whole chassis about its feet, then set it down so that its lowest plate rests on the ground.
    const FQuat Tilt(FVector::CrossProduct(FVector::UpVector, Fall.Toward), FMath::DegreesToRadians(Fall.Angle));
    const FTransform ToFeet = ChassisMesh->GetRelativeTransform();
    TArray<FVector> Corners;
    ChassisMesh->GetDrawnCorners(Corners);
    FVector Lowest = FVector::ZeroVector;
    for (int32 Index = 0; Index < Corners.Num(); ++Index)
    {
        const FVector Tipped = Tilt.RotateVector(ToFeet.TransformPosition(Corners[Index]));
        if (Index == 0 || Tipped.Z < Lowest.Z) Lowest = Tipped;
    }
    // The feet stood on level ground as far as the chassis knows. Where the lowest plate comes down the ground
    // may be a little higher or lower; a floor far below means it died in the air and falls with its body.
    const FVector Base = GetActorTransform().TransformPosition(FVector(Lowest.X, Lowest.Y, -ActualHalfHeight()));
    const double Ground = FindWreckFloor(Base + FVector(0., 0., 140.), Base.Z);
    const float Step = FMath::Abs(Ground - Base.Z) <= 120. ? static_cast<float>(Ground - Base.Z) : 0.f;
    if (!Fall.bSeated)
    {
        // Feet that had found uneven ground start from where they stood, so the chassis does not jump.
        Fall.bSeated = true;
        Fall.FloorOffset = static_cast<float>(Lowest.Z);
    }
    Fall.FloorOffset = FMath::FInterpTo(Fall.FloorOffset, Step, Dt, 10.f);
    FootFrame->SetRelativeLocationAndRotation(FVector(0., 0., Fall.FloorOffset - ActualHalfHeight() - Lowest.Z), Tilt);

    if (Landed > 0.f && !Fall.bLanded)
    {
        Fall.bLanded = true;
        const FVector Hull = GetRegionCenter(ERegion::Hull);
        const double Feet = GetActorLocation().Z - ActualHalfHeight() + Fall.FloorOffset;
        ImpactFX->RecordWreckDust(FVector(Hull.X, Hull.Y, Feet + 8.), 2.4f);
    }
    Fall.bRest = Landed >= WreckRockTime;
}
