#include "RangeWalker.h"
#include "RangeClassicAudio.h"

#include "Components/AudioComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "RangeGameMode.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWave.h"

using MechChassis::ERegion;

namespace
{
const FColor SensorTeal(86,231,206);
const FColor ThreatAmber(255,136,68);

void DrawUav(UWorld* World, const FVector& P, float Time)
{
    DrawDebugSolidBox(World,P,FVector(38,20,9),SensorTeal);
    for (int X : {-1,1}) for (int Y : {-1,1})
    {
        const FVector Rotor = P + FVector(X*63,Y*48,5);
        DrawDebugLine(World,P,Rotor,SensorTeal,false,-1,0,5.f);
        const FVector Blade = FVector(FMath::Cos(Time*37.f), FMath::Sin(Time*37.f),0)*32;
        DrawDebugLine(World,Rotor-Blade,Rotor+Blade,FColor::Silver,false,-1,0,4.f);
    }
}
}

void ARangeWalker::UseConsumable(int32 Slot)
{
    auto& S = Systems;
    if (Slot < 0 || Slot >= 5) return;
    if (S.Charges[Slot] == 0) { Notice(TEXT("Consumable slot empty")); return; }
    if (Slot == 0)
    {
        S.CoolLeft = 3.f;
        const bool bInside = IsPilotListenerInCockpit();
        if (bInside && CoolantCockpitSound) UGameplayStatics::PlaySound2D(this, CoolantCockpitSound, .32f, 1.f, 0.f, nullptr, nullptr, /*bIsUISound=*/false);
        else if (CoolantExteriorSound && (!bInside || RangeClassicAudio::ActiveTrack() != RangeClassicAudio::ETrack::Trump))
            UGameplayStatics::PlaySoundAtLocation(this, CoolantExteriorSound, Torso->GetComponentLocation(), .38f, 1.f, 0.f, EquipmentAttenuation);
        Notice(TEXT("Cool shot injecting"));
    }
    else if (Slot == 1)
    {
        S.UavOrigin = GetActorLocation();
        S.UavLeft = RangeSensors::UavSeconds;
        if (UavLaunchSound)
            UGameplayStatics::PlaySoundAtLocation(this, UavLaunchSound, S.UavOrigin + FVector(200,180,450), .38f, 1.f, 0.f, EquipmentAttenuation);
        Notice(TEXT("UAV deployed   /   radar sweep active"));
    }
    else
    {
        const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
        if (!Range) return;
        const auto Hit = Range->TraceRange(GetSightOrigin(), GetSightOrigin()+GetSightDirection()*90000.f,this);
        if (!Hit.bWorld && !Hit.Walker) { Notice(TEXT("Aim at a surface to designate the strike")); return; }
        Strikes.Add({Hit.Point, GetSightDirection().GetSafeNormal2D(), 0.f, 0, Slot == 3});
        Notice(Slot == 3 ? TEXT("Air strike designated") : TEXT("Artillery strike designated"));
    }
    --S.Charges[Slot];
}

void ARangeWalker::UpdateStrikes(float Dt, const ARangeGameMode& Range)
{
    for (int32 Index = Strikes.Num()-1; Index >= 0; --Index)
    {
        auto& Strike = Strikes[Index];
        Strike.Age += Dt;
        const FVector Mark = Strike.Point + FVector(0,0,20);
        DrawDebugCircle(GetWorld(),Mark,Strike.bAir ? 180.f : 430.f,48,ThreatAmber,false,-1,0,4.f,FVector::ForwardVector,FVector::RightVector);
        constexpr float Delay = 2.f;
        constexpr float Interval = .22f;
        constexpr int Bursts = 5;
        while (Strike.Bursts < Bursts && Strike.Age >= Delay + Strike.Bursts * Interval)
        {
            const int32 N = Strike.Bursts++;
            const float Angle = N * 2.39996f;
            const FVector Offset = Strike.bAir ? Strike.Heading * ((N-2)*230.f) :
                FVector(FMath::Cos(Angle),FMath::Sin(Angle),0) * (N ? 300.f : 0.f);
            const FVector Point = Strike.Point + Offset;
            DrawDebugLine(GetWorld(),Point+FVector(Strike.bAir?-1100:120,0,2100),Point,ThreatAmber,false,.16f,0,8.f);
            DrawDebugSphere(GetWorld(),Point,230.f,12,FColor(255,190,99),false,.25f,0,4.f);
            for (auto* Target : Range.GetHostiles())
            {
                if (!Target || Target->GetDamageModel().IsMechDestroyed()) continue;
                const FVector Hull = Target->GetRegionCenter(ERegion::Hull);
                const double Separation = FVector::Distance(Point,Hull);
                if (Separation >= 950.) continue;
                // Cover is checked separately for each descending burst and each potential hit.
                const auto Contact = Range.TraceRange(Point + FVector(0,0,1000),Hull,this);
                if (Contact.Walker == Target)
                {
                    Target->ApplySurfaceDamage(Contact, static_cast<float>(11.*(1.-Separation/950.)), this);
                    PlayBlastImpact(Contact);
                }
            }
        }
        if (Strike.Bursts == Bursts) Strikes.RemoveAtSwap(Index);
    }
}

bool ARangeWalker::CanUseMissileDefense() const
{
    const int32 Mount = Arsenal.GetLoadout().AMSMount();
    return Systems.bRig || (Mount >= 0 && !Damage.IsDisabled(Arsenal.GetLoadout().RegionForMount(Mount)));
}

void ARangeWalker::RearmMissileDefense()
{
    Systems.bAMS = true;
    // The equipment drill supplies its own simulator magazine. A fitted AMS draws from installed bins.
    Systems.AMSAmmo = Systems.bRig ? Armory::RoundsPerBin(Armory::EAmmo::AMS) :
        CanUseMissileDefense() ? Arsenal.RemainingAmmo(Armory::EAmmo::AMS) : 0;
}

bool ARangeWalker::TryInterceptMissile(const FVector& Position)
{
    if (!CanUseMissileDefense() || !Systems.bAMS || !ReactorOnline() || Systems.AMSAmmo <= 0) return false;
    const int32 Mount = Arsenal.GetLoadout().AMSMount();
    const FVector Defense = Mount >= 0 ? GetMuzzleLocation(Mount) :
        GetRegionCenter(MechChassis::ERegion::Hull) + GetActorRightVector() * 120.f;
    if (FVector::DistSquared(Position, Defense) >= FMath::Square(1900.)) return false;
    const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    if (!Range || Range->TraceRange(Defense, Position, this).HasSurface()) return false;
    if (Systems.bRig) --Systems.AMSAmmo;
    else
    {
        if (!Arsenal.AMSRounds.Take(1)) return false;
        Systems.AMSAmmo = Arsenal.RemainingAmmo(Armory::EAmmo::AMS);
    }
    ++Systems.Interceptions;
    if (Mount >= 0) WeaponEmitters[Mount]->Play();
    DrawDebugLine(GetWorld(), Defense, Position, SensorTeal, false, .22f, 0, 5.f);
    return true;
}

void ARangeWalker::UpdateThreat(float Dt, ARangeWalker& Target)
{
    auto& S = Systems;
    const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    if (!Range) return;
    const FVector Hull = GetRegionCenter(ERegion::Hull);
    const FVector Host = Target.GetRegionCenter(ERegion::Hull);
    if (S.IncomingTime >= 0.f)
    {
        S.IncomingTime += Dt;
        const float Progress = FMath::Min(1.1f, S.IncomingTime/1.65f);
        const FVector Previous = S.IncomingPosition;
        if (!S.bStealth) S.IncomingGoal = Hull;
        S.IncomingPosition = FMath::Lerp(S.IncomingStart,S.IncomingGoal,Progress)
            + FVector(0,0,FMath::Sin(Progress*PI)*700.f);
        const auto Contact = Range->TraceRange(Previous, S.IncomingPosition, &Target, this);
        if (Contact.Walker || Contact.bWorld) S.IncomingPosition = Contact.Point;
        DrawDebugLine(GetWorld(),Previous,S.IncomingPosition,ThreatAmber,false,.12f,0,5.f);
        if (Contact.Walker || Contact.bWorld)
        {
            Target.PlayBlastImpact(Contact);
            if (Contact.Walker == this)
            {
                const auto Applied = ApplySurfaceDamage(Contact, 4.f);
                // Four points of missile damage at the client's 0.08 impulse for each point of an LRM. A hit that lands
                // also gets the ordinary incoming feedback, sounding like the LRM it stands in for.
                const FVector Travel = S.IncomingPosition - Previous;
                if (Applied.ArmorDamage + Applied.StructureDamage > 0.f && IsLocallyControlled())
                    PresentIncomingHit(Armory::LRM20, Travel, 4.f * .08f);
                ++S.IncomingHits;
            }
            S.IncomingTime = -1.f;
        }
        else if (TryInterceptMissile(S.IncomingPosition))
        {
            S.IncomingTime = -1.f;
        }
        else if (Progress >= 1.1f)
        {
            S.IncomingTime = -1.f;
        }
        else DrawDebugSphere(GetWorld(),S.IncomingPosition,14.f,7,FColor::Orange,false,-1,0,3.f);
        return;
    }
    const bool bTrack = ReactorOnline() && !S.bStealth && !Target.GetDamageModel().IsMechDestroyed() &&
        Range->TraceRange(Hull,Host,this).HasClearSightTo(&Target);
    S.EnemyLock = FMath::Clamp(S.EnemyLock + Dt * (bTrack ? (S.bCounter ? .5f : .23f) : -.75f), 0.f, 1.f);
    if (S.EnemyLock >= 1.f)
    {
        S.IncomingTime = S.EnemyLock = 0.f;
        S.IncomingStart = S.IncomingPosition = Host + FVector(0,0,200);
        S.IncomingGoal = Hull;
    }
}

void ARangeWalker::UpdateTrainingEquipment(float Dt)
{
    auto& S = Systems;
    if (S.CoolLeft > 0.f)
    {
        Arsenal.Heat = FMath::Max(0., Arsenal.Heat - 6.*FMath::Min(Dt,S.CoolLeft));
        S.CoolLeft = FMath::Max(0.f,S.CoolLeft-Dt);
    }
    if (S.bStealth) Arsenal.Heat += Dt*(TimberWolf::HeatSinksFor(Damage).CoolingPerSecond+1.0);
    if (S.bMasc)
    {
        S.Stress = FMath::Min(1.f,S.Stress+Dt*.2f);
        if (S.Stress >= .85f)
        {
            InternalDamage(ERegion::LeftLeg, Dt*4.f);
            InternalDamage(ERegion::RightLeg, Dt*4.f);
            if (Damage.IsDisabled(ERegion::LeftLeg) || Damage.IsDisabled(ERegion::RightLeg))
                S.bMasc = false;
        }
    }
    else S.Stress = FMath::Max(0.f,S.Stress-Dt*.12f);
    if (!S.bRig) return;
    if (S.UavLeft > 0.f)
    {
        S.UavLeft = FMath::Max(0.f,S.UavLeft-Dt);
        const float Up = FMath::Min(1.f,(RangeSensors::UavSeconds-S.UavLeft)*.55f);
        DrawUav(GetWorld(),S.UavOrigin+FVector(0.,0.,FMath::Lerp(450.f,15000.f,Up)),S.Elapsed);
    }
    if (auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>())
    {
        if (auto* Target = Range->GetRangeTarget()) UpdateThreat(Dt,*Target);
        UpdateStrikes(Dt,*Range);
    }
}
