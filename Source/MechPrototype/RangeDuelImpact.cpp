#include "RangeDuelWalker.h"
#include "RangeGameMode.h"
#include "RangeImpactFXComponent.h"
#include "TimberWolfMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"

void ARangeDuelWalker::BroadcastSurface(const FRangeContact& Hit, int32 Mount)
{
    const auto Item = Arsenal.MountedWeapon(Mount);
    if (!Item || Mount < 0 || Mount >= int(LastSurfaceTime.size())) return;
    const bool Beam = TimberWolf::WeaponDefinition(*Item).Delivery == Armory::EDelivery::Beam;
    const double Now = GetWorld()->GetTimeSeconds();
    const double Since = Now - LastSurfaceTime[Mount];
    if (Beam && Since < .065) return;
    LastSurfaceTime[Mount] = Now;
    FRangeDuelImpact Impact;
    Impact.Point = Hit.Point;
    Impact.Normal = Hit.Normal;
    Impact.Mount = uint8(Mount);
    Impact.Release = Hit.ReleaseCommand;
    Impact.ContinueBurn = Beam && Since < .18;
    auto* Victim = Cast<ARangeDuelWalker>(Hit.Walker);
    if (Victim)
    {
        Impact.OnArmor = true;
        Impact.Bone = Hit.Bone;
        if (Hit.Displayed.IsSet() && Hit.Displayed->HasAnchor)
        {
            Impact.Module = Hit.Displayed->Module;
            Impact.Point = Hit.Displayed->LocalPoint;
            Impact.Normal = Hit.Displayed->LocalNormal;
        }
        else
        {
            for (int32 I = 0; I < Victim->FittedModels.Num(); ++I)
                if (Victim->FittedModels[I].Get() == Hit.Surface) { Impact.Module = int8(I); break; }
            FTransform Anchor;
            if (!Victim->History.GetAnchor(*Victim,Hit.Bone,Impact.Module,Hit.DuelTime,Anchor)) return;
            Impact.Point = Anchor.InverseTransformPosition(Hit.Point);
            Impact.Normal = Anchor.InverseTransformVectorNoScale(Hit.Normal);
        }
    }
    MulticastSurface(Victim,Impact);
}

void ARangeDuelWalker::MulticastSurface_Implementation(ARangeDuelWalker* Victim, FRangeDuelImpact Impact)
{
    if (HasAuthority()) return;
    if (Impact.Release)
        PredictedBolts.RemoveAll([&](const FPredictedBolt& P){return P.Mount == Impact.Mount && FMath::Abs(P.Command-Impact.Release) <= 4;});
    const auto Item = Arsenal.MountedWeapon(Impact.Mount);
    if (!Item) return;
    USceneComponent* Surface = nullptr;
    FVector Point = Impact.Point, Normal = Impact.Normal;
    if (Impact.OnArmor)
    {
        if (!IsValid(Victim)) return;
        Surface = Impact.Module >= 0 ? static_cast<USceneComponent*>(Victim->GetFittedModel(Impact.Module)) : Victim->GetChassisMesh();
        if (!Surface) return;
        const auto Anchor = Impact.Module >= 0 ? Surface->GetComponentTransform() : Surface->GetSocketTransform(Impact.Bone);
        Point = Anchor.TransformPosition(Point);
        Normal = Anchor.TransformVectorNoScale(Normal);
    }
    auto* Receiver = Impact.OnArmor ? Victim : this;
    Receiver->ImpactFX->RecordImpact(TimberWolf::WeaponDefinition(*Item),Point,Normal,Surface,Impact.Bone,
        this,Impact.Mount,Impact.ContinueBurn);
}
