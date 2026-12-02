#include "RangeWalker.h"
#include "RangeDuelWalker.h"
#include "RangeHUD.h"
#include "RangeImpactFXComponent.h"
#include "WeaponDefinitions.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWave.h"
#include "TimerManager.h"

namespace
{
// October 2017 HUD: each damaging hit lights a red arc around the sight toward its source. The arc's 30-frame mask
// animation, at the HUD's 30 fps, fades it over one second.
constexpr double IncomingArcSeconds = 1.;
constexpr double IncomingArcMergeDegrees = 12.;
constexpr int32 IncomingArcLimit = 8;
constexpr double IncomingArcRadius = 128.;
constexpr double IncomingArcHalfSpan = 20.;
const FLinearColor IncomingRed(.99f, .05f, .07f);
// The hull cue is the weapon's own armor contact heard through the cockpit: quieter, lower and muffled. It sounds at
// most a few times a second, so a laser burn or a missile salvo stays one cue.
constexpr double HullCueSeconds = .22;
constexpr float HullCueVolume = .5f;
constexpr float HullCuePitch = .82f;
constexpr float HullCueLowPassHz = 1800.f;
// Beams and machine guns have no armor contact of their own. Their hits use the LRM's contact from the active audio
// pack, the most restrained armor cue there (0.35 s, -14 dBFS peak), quieter still.
constexpr float GenericHullCueVolume = .3f;
// A duel host sends each pilot's incoming hits at most ten times a second, merging shots from about the same bearing.
constexpr double IncomingSendSeconds = .1;
constexpr double IncomingMergeCos = .966; // 15 degrees
constexpr int32 IncomingBatchLimit = 4;
}

USoundWave* URangeImpactFXComponent::GetArmorSound(const Armory::FWeaponDefinition& Weapon) const
{
    return ArmorSounds.FindRef(FName(UTF8_TO_TCHAR(Weapon.Id)));
}

void ARangeWalker::NoteIncomingHit(const Armory::FWeaponDefinition& Weapon, const FVector& Travel)
{
    if (bRangeTarget || bBotPilot || !IsPlayerControlled()) return;
    if (IsLocallyControlled()) PresentIncomingHit(Weapon, Travel, static_cast<float>(Weapon.Impulse));
    else if (auto* Duel = Cast<ARangeDuelWalker>(this); Duel && HasAuthority()) Duel->QueueIncomingHit(Weapon, Travel);
}

void ARangeWalker::PresentIncomingHit(const Armory::FWeaponDefinition& Weapon, const FVector& Travel, float Impulse)
{
    if (!IsLocallyControlled() || !IsPlayerControlled() || Systems.bSpectator) return;
    const double Now = GetWorld()->GetTimeSeconds();
    // The blow swings the view only; the sights hold their line (UpdateAim).
    ShakeCockpit(Impulse, Travel);
    IncomingArcs.RemoveAll([Now](const FIncomingArc& Arc) { return Now - Arc.Time >= IncomingArcSeconds; });
    const double Yaw = Travel.Rotation().Yaw;
    if (auto* Same = IncomingArcs.FindByPredicate([Yaw](const FIncomingArc& Arc)
        { return FMath::Abs(FMath::FindDeltaAngleDegrees(Arc.Travel.Rotation().Yaw, Yaw)) < IncomingArcMergeDegrees; }))
        *Same = {Travel, Now};
    else
    {
        if (IncomingArcs.Num() >= IncomingArcLimit) IncomingArcs.RemoveAt(0);
        IncomingArcs.Add({Travel, Now});
    }
    if (!IsPilotListenerInCockpit() || Now - LastHullCue < HullCueSeconds || !ImpactFX) return;
    USoundWave* Sound = ImpactFX->GetArmorSound(Weapon);
    const float Volume = Sound ? HullCueVolume : GenericHullCueVolume;
    if (!Sound) Sound = ImpactFX->GetArmorSound(Armory::LRM20);
    if (Sound)
        if (UAudioComponent* Cue = UGameplayStatics::CreateSound2D(this, Sound, Volume, HullCuePitch))
        {
            Cue->SetLowPassFilterEnabled(true);
            Cue->SetLowPassFilterFrequency(HullCueLowPassHz);
            Cue->Play();
            LastHullCue = Now;
        }
}

void ARangeDuelWalker::QueueIncomingHit(const Armory::FWeaponDefinition& Weapon, const FVector& Travel)
{
    int32 Index = INDEX_NONE;
    for (int32 I = 0; I < static_cast<int32>(Armory::Catalogue.size()); ++I)
        if (Armory::SameId(Armory::Catalogue[I].Id, Weapon.Id)) { Index = I; break; }
    if (Index == INDEX_NONE) return;
    const FVector Direction = Travel.GetSafeNormal();
    if (auto* Same = PendingIncoming.FindByPredicate([&Direction](const FRangeIncomingHit& Hit)
        { return FVector::DotProduct(FVector(Hit.Travel), Direction) > IncomingMergeCos; }))
    {
        Same->Impulse += static_cast<float>(Weapon.Impulse);
        if (Weapon.Impulse > Armory::Catalogue[Same->Weapon].Impulse) Same->Weapon = static_cast<uint8>(Index);
    }
    else if (PendingIncoming.Num() < IncomingBatchLimit)
    {
        FRangeIncomingHit Hit;
        Hit.Travel = Direction;
        Hit.Impulse = static_cast<float>(Weapon.Impulse);
        Hit.Weapon = static_cast<uint8>(Index);
        PendingIncoming.Add(Hit);
    }
    if (bIncomingFlushQueued) return;
    bIncomingFlushQueued = true;
    // Hits that land together, such as a salvo or paired lasers, leave in one message.
    const double Wait = LastIncomingSent + IncomingSendSeconds - GetWorld()->GetTimeSeconds();
    if (Wait > 0.) GetWorldTimerManager().SetTimer(IncomingTimer, this, &ARangeDuelWalker::FlushIncomingHits, static_cast<float>(Wait), false);
    else GetWorldTimerManager().SetTimerForNextTick(this, &ARangeDuelWalker::FlushIncomingHits);
}

void ARangeDuelWalker::FlushIncomingHits()
{
    bIncomingFlushQueued = false;
    if (PendingIncoming.IsEmpty()) return;
    LastIncomingSent = GetWorld()->GetTimeSeconds();
    ClientIncomingHits(PendingIncoming);
    PendingIncoming.Reset();
}

void ARangeDuelWalker::ClientIncomingHits_Implementation(const TArray<FRangeIncomingHit>& Hits)
{
    for (const auto& Hit : Hits)
        if (static_cast<size_t>(Hit.Weapon) < Armory::Catalogue.size())
            PresentIncomingHit(Armory::Catalogue[Hit.Weapon], Hit.Travel, Hit.Impulse);
}

void ARangeHUD::DrawIncomingDamage(const APlayerController& PC, const ARangeWalker& Pilot, float X, float Y)
{
    // The arcs give bearings from the cockpit, so the free observer view leaves them out.
    const auto Arcs = Pilot.GetIncomingArcs();
    if (Arcs.IsEmpty() || Pilot.GetSystems().bSpectator) return;
    const double Now = GetWorld()->GetTimeSeconds();
    const double ViewYaw = PC.PlayerCameraManager ? PC.PlayerCameraManager->GetCameraRotation().Yaw : Pilot.GetSightDirection().Rotation().Yaw;
    constexpr int32 Steps = 8;
    for (const auto& Arc : Arcs)
    {
        const double Age = Now - Arc.Time;
        if (Age < 0. || Age >= IncomingArcSeconds) continue;
        const float Fade = static_cast<float>(1. - Age / IncomingArcSeconds);
        // Clockwise from straight ahead, toward where the shot came from. The arc keeps that world bearing as the
        // pilot turns.
        const double Bearing = FMath::FindDeltaAngleDegrees(ViewYaw, (-Arc.Travel).Rotation().Yaw);
        const auto Point = [X, Y](double Degrees, double Radius)
        {
            const double Angle = FMath::DegreesToRadians(Degrees);
            return FVector2D(X + Radius * FMath::Sin(Angle), Y - Radius * FMath::Cos(Angle));
        };
        for (int32 Step = 0; Step < Steps; ++Step)
        {
            const double From = Bearing - IncomingArcHalfSpan + 2. * IncomingArcHalfSpan * Step / Steps;
            const double To = From + 2. * IncomingArcHalfSpan / Steps;
            Line(Point(From, IncomingArcRadius), Point(To, IncomingArcRadius), IncomingRed.CopyWithNewOpacity(Fade), 3.f);
            Line(Point(From, IncomingArcRadius + 6.), Point(To, IncomingArcRadius + 6.), IncomingRed.CopyWithNewOpacity(.45f * Fade), 1.5f);
        }
    }
}
