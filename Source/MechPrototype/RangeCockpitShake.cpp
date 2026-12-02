#include "RangeWalker.h"

#include "Components/SceneComponent.h"

namespace
{
// A cockpit on its mounts: kicked, it swings back through centre once or twice and settles in about a third of
// a second. The client carries weapon impulses and a MASC shake intensity; how it turns them into motion is
// not in its data, so the response here is authored.
constexpr float CockpitShakeHz = 7.f;
constexpr float CockpitShakeDamping = .35f;
constexpr float JetShakeDegrees = .12f;
constexpr float MascShakeDegrees = .25f; // ClanMASCMkIII WeaponShake, read as degrees.
constexpr float CockpitShakeLimit = 6.f;
constexpr double TurnLeadSeconds = .015;
constexpr double TurnResponseSeconds = .065;
constexpr double TurnYawLimit = .70;
constexpr double TurnPitchLimit = .45;
}

void ARangeWalker::UpdateCockpitTurn(float Dt, const FRotator& Before)
{
    if (bFreeLook || Systems.bThirdPerson || Systems.bSpectator || InArtView() || !ReactorOnline())
    {
        CockpitTurn = FVector2D::ZeroVector;
        return;
    }
    if (Dt <= UE_SMALL_NUMBER) return;
    // Bias the pilot's view into the turn while the canopy and the sights follow the chassis.
    const FRotator Step = (GetSightDirection().Rotation() - Before).GetNormalized();
    const double Lead = TurnLeadSeconds / Dt;
    const FVector2D Target(FMath::Clamp(Step.Yaw * Lead, -TurnYawLimit, TurnYawLimit),
        FMath::Clamp(Step.Pitch * Lead, -TurnPitchLimit, TurnPitchLimit));
    const double Alpha = 1. - FMath::Exp(-Dt / TurnResponseSeconds);
    CockpitTurn += (Target - CockpitTurn) * Alpha;
    if (Target.IsNearlyZero() && CockpitTurn.IsNearlyZero(.001)) CockpitTurn = FVector2D::ZeroVector;
}

void ARangeWalker::ShakeCockpit(float Impulse, const FVector& WorldPush)
{
    if (bRangeTarget || !IsPlayerControlled() || Impulse <= 0.f) return;
    // The blow shoves the cockpit the way it was travelling. From the side it turns and rolls the view; head on
    // it tips the view back.
    const FVector Push = Torso->GetComponentTransform().InverseTransformVectorNoScale(WorldPush.GetSafeNormal());
    const FVector Swing(-.6 * Push.X - Push.Z, Push.Y, .5 * Push.Y + ShakeStream.FRandRange(-.3f, .3f));
    ShakeRate += Swing * (CockpitShakeDegrees * Impulse * UE_TWO_PI * CockpitShakeHz);
}

void ARangeWalker::UpdateCockpitShake(float Dt)
{
    if (Dt <= UE_SMALL_NUMBER) return;
    const float Swing = UE_TWO_PI * CockpitShakeHz;

    // Jets and MASC rattle the cockpit for as long as they run. The kicks are scaled by the frame's length so
    // the rattle is as strong at any frame rate.
    float Rattle = 0.f;
    if (Systems.bJets) Rattle += JetShakeDegrees;
    if (Systems.bMasc && Systems.bRig && ReactorOnline()) Rattle += MascShakeDegrees;
    if (Rattle > 0.f)
    {
        const float Kick = Rattle * FMath::Sqrt(12.f * CockpitShakeDamping * Swing * Swing * Swing * Dt);
        ShakeRate += FVector(ShakeStream.FRandRange(-1.f, 1.f), ShakeStream.FRandRange(-1.f, 1.f),
            ShakeStream.FRandRange(-1.f, 1.f)) * Kick;
    }

    // A landing drops the nose in proportion to how fast the chassis came down.
    if (!Systems.bGrounded) ShakeFall = FMath::Max(0.f, -Systems.VerticalSpeed);
    else if (ShakeFall > 0.f)
    {
        if (ShakeFall > 200.f) ShakeRate.X -= 2.5 * (ShakeFall / 1000.f) * Swing;
        ShakeFall = 0.f;
    }

    if (ShakeAngle.IsZero() && ShakeRate.IsZero()) return;
    for (float Left = Dt; Left > 0.f;)
    {
        const float Step = FMath::Min(Left, 1.f / 240.f);
        Left -= Step;
        ShakeRate += (ShakeAngle * (-Swing * Swing) - ShakeRate * (2.f * CockpitShakeDamping * Swing)) * Step;
        ShakeAngle += ShakeRate * Step;
    }
    ShakeAngle = ShakeAngle.GetClampedToMaxSize(CockpitShakeLimit);
    if (ShakeAngle.SizeSquared() < 1.e-8 && ShakeRate.SizeSquared() < 1.e-4)
        ShakeAngle = ShakeRate = FVector::ZeroVector;
}
