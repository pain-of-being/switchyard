#include "RangeGaussPreview.h"
#include "RangeClassicAudio.h"

#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RangeGameMode.h"
#include "RangeImpactFXComponent.h"
#include "RangeWalker.h"
#include "RangeWeaponPresentation.h"
#include "TimberWolfMeshComponent.h"

namespace
{
void PlaceSlugPart(UStaticMeshComponent& Part, const FVector& Tip, const FVector& Axis, double Length, double Width)
{
    Part.SetWorldTransform(FTransform(FRotationMatrix::MakeFromZ(Axis).ToQuat(), Tip - Axis * (.5 * Length),
        FVector(Width, Width, Length) * .01));
    Part.SetVisibility(Length > .01);
}
}

ARangeGaussPreview::ARangeGaussPreview()
{
    PrimaryActorTick.bCanEverTick = true;
    Rifle = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("GaussRifle"));
    SetRootComponent(Rifle);
    const auto& Look = Armory::GaussRifle.Look;
    Rifle->SetStaticMesh(RangeWeaponArt::FindAsset<UStaticMesh>(TEXT("Weapons"), Look.Mesh));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Metal(TEXT("/Game/Switchyard/Materials/MI_Steel.MI_Steel"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Light(TEXT("/Game/Switchyard/Materials/MI_Signal.MI_Signal"));
    Slug = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Slug"));
    Trail = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("IonWake"));
    Aperture = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BoreLight"));
    for (auto* Part : {Slug.Get(), Trail.Get(), Aperture.Get()})
    {
        Part->SetupAttachment(Rifle, Part == Aperture ? RangeWeaponArt::Exit : NAME_None);
        if (Part != Aperture) Part->SetAbsolute(true, true, true);
        Part->SetStaticMesh(Part == Aperture ? Sphere.Object : Cylinder.Object);
        Part->SetMaterial(0, Part == Slug ? Metal.Object : Light.Object);
        Part->SetVisibility(false);
        Part->SetCastShadow(false);
        Part->bReceivesDecals = false;
    }
    for (auto* Part : {Rifle.Get(), Slug.Get(), Trail.Get(), Aperture.Get()})
    {
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        Part->SetGenerateOverlapEvents(false);
    }
    Switch = CreateDefaultSubobject<UAudioComponent>(TEXT("BankAndDischarge"));
    Hold = CreateDefaultSubobject<UAudioComponent>(TEXT("HeldCurrent"));
    for (auto* Voice : {Switch.Get(), Hold.Get()})
    {
        Voice->SetupAttachment(Rifle, RangeWeaponArt::Exit);
        Voice->bAutoActivate = false;
        Voice->bStopWhenOwnerDestroyed = true;
        Voice->bOverrideAttenuation = true;
        RangeWeaponArt::Spatialize(Voice->AttenuationOverrides, 45000.f);
    }
    ChargeWave = RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Look.ChargeSound);
    Hold->SetSound(RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Look.HoldSound));
    FireWave = RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Look.FireSound);
    CancelWave = RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Look.CancelSound);
    Switch->SetVolumeMultiplier(.74f);
}

void ARangeGaussPreview::BeginPlay()
{
    Super::BeginPlay();
    RefreshAudioTrack();
}

void ARangeGaussPreview::RefreshAudioTrack()
{
    const auto& RifleProfile = Armory::GaussRifle;
    const auto* Defaults = GetDefault<ARangeGaussPreview>();
    Switch->Stop();
    Hold->Stop();
    ChargeWave = RangeClassicAudio::WeaponWave(RifleProfile, TEXT("Charge"), Defaults->ChargeWave);
    FireWave = RangeClassicAudio::WeaponWave(RifleProfile, TEXT("Fire"), Defaults->FireWave);
    CancelWave = RangeClassicAudio::WeaponWave(RifleProfile, TEXT("Fizzle"), Defaults->CancelWave);
    Hold->SetSound(RangeClassicAudio::WeaponWave(RifleProfile, TEXT("Hold"), Cast<USoundWave>(Defaults->Hold->Sound)));
    if (State == EState::Holding) Hold->Play();
}

bool ARangeGaussPreview::MountAt(ARangeWalker& Walker, int32 Index)
{
    auto* Port = Walker.GetFittedModel(Index);
    if (!Port || *Walker.GetArsenal().GetLoadout().ItemIdAt(Index) || Port->GetStaticMesh() ||
        !Hold->Sound || !ChargeWave || !FireWave || !CancelWave) return false;
    const auto Seat = Walker.GetWeaponSeatTransform(Index, Rifle->GetStaticMesh(), Armory::GaussRifle.Id);
    if (!Seat || !Rifle->AttachToComponent(Walker.GetChassisMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale,
        Port->GetAttachSocketName())) return false;
    Rifle->SetRelativeTransform(*Seat);
    Shooter = &Walker;
    AddTickPrerequisiteActor(&Walker);
    const auto& Glow = Armory::GaussRifle.Look.Glow;
    const FLinearColor Color(Glow.R, Glow.G, Glow.B);
    for (int32 I = 0; I < Rifle->GetNumMaterials(); ++I)
        if (const auto* Mat = Rifle->GetMaterial(I); Mat && Mat->GetName() == TEXT("MI_Signal"))
        {
            Coil = Rifle->CreateDynamicMaterialInstance(I);
            Coil->SetVectorParameterValue(TEXT("Color"), Color);
        }
    for (auto* Part : {Trail.Get(), Aperture.Get()})
        if (auto* Mat = Part->CreateDynamicMaterialInstance(0))
        {
            Mat->SetVectorParameterValue(TEXT("Color"), Color);
            Mat->SetScalarParameterValue(TEXT("Emission"), 4.f);
        }
    Aperture->SetRelativeLocation(FVector(-1., 0., 0.));
    SetChargeLight(0.);
    return Coil != nullptr;
}

void ARangeGaussPreview::SetChargeLight(double Level)
{
    if (Coil) Coil->SetScalarParameterValue(TEXT("Emission"), .12 + 5.3 * Level);
    Aperture->SetRelativeScale3D(FVector(.028, .09 * Level, .09 * Level));
    Aperture->SetVisibility(Level > .03);
}

void ARangeGaussPreview::BeginCharge()
{
    if (!Shooter.IsValid() || State != EState::Ready) return;
    Age = 0.;
    State = EState::Charging;
    Switch->SetSound(ChargeWave);
    Switch->Play();
}

void ARangeGaussPreview::Cancel()
{
    if (State != EState::Charging && State != EState::Holding) return;
    Hold->FadeOut(.012f, 0.f);
    Switch->SetSound(CancelWave);
    Switch->Play();
    SetChargeLight(0.);
    State = EState::Ready;
    ++Cancellations;
}

void ARangeGaussPreview::Release(const FVector& AimPoint)
{
    if (State != EState::Holding) { Cancel(); return; }
    Hold->FadeOut(.009f, 0.f);
    Switch->SetSound(FireWave);
    Switch->Play();
    Start = Rifle->GetSocketLocation(RangeWeaponArt::Exit);
    Direction = (AimPoint - Start).GetSafeNormal(UE_SMALL_NUMBER, Rifle->GetForwardVector());
    Distance = Age = 0.;
    SetChargeLight(1.8);
    State = EState::Flying;
}

void ARangeGaussPreview::Tick(float Dt)
{
    Super::Tick(Dt);
    if (!Shooter.IsValid()) return;
    const auto& Definition = Armory::GaussRifle;
    Age += Dt;
    if (State == EState::Charging || State == EState::Holding)
    {
        const double Charge = Definition.Projectile.Charge;
        // Overlap the last mixer block of the upsweep with the native, sample-periodic PCM loop.
        if (State == EState::Charging && Age + .045 >= Charge && !Hold->IsPlaying())
            Hold->FadeIn(.045f, .74f);
        if (Age >= Charge) State = EState::Holding;
        SetChargeLight(State == EState::Holding ? .94 + .06 * FMath::Cos(Age * 25.) : FMath::Square(Age / Charge));
        if (Age >= Charge + Definition.Projectile.ChargeHold) Cancel();
    }
    if (State == EState::Flying)
    {
        SetChargeLight(FMath::Max(0., 1.8 - Age * 30.));
        const double Max = Definition.Range.Max() * 100.;
        const double Next = FMath::Min(Max, Distance + Dt * Definition.Projectile.MetersPerSecond * 100.);
        const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
        const auto Hit = Range->TraceRange(Start + Direction * Distance, Start + Direction * Next, Shooter.Get());
        Distance = FVector::Distance(Start, Hit.Point);
        // Retain the last shutter interval at the hit, including a contact in the very first frame.
        const double Body = FMath::Min(43., Distance);
        PlaceSlugPart(*Slug, Hit.Point, Direction, Body, Definition.Look.WidthCm);
        PlaceSlugPart(*Trail, Hit.Point - Direction * Body, Direction, FMath::Min(475., Distance - Body), 4.8);
        ++FlightFrames;
        if (Hit.HasSurface() || Next >= Max)
        {
            if (Hit.HasSurface())
            {
                auto* Receiver = Hit.Walker ? Hit.Walker : Shooter.Get();
                Receiver->FindComponentByClass<URangeImpactFXComponent>()->RecordImpact(Definition, Hit.Point, Hit.Normal,
                    Hit.Surface, Hit.Bone, Shooter.Get(), INDEX_NONE);
                if (Hit.Walker) ++ArmorContacts; else ++TerrainContacts;
                UE_LOG(LogTemp, Display, TEXT("Gauss preview | %s | flight %.3f s | %.1f m"), Hit.Walker ? TEXT("armor") : TEXT("terrain"),
                    Distance / (Definition.Projectile.MetersPerSecond * 100.), Distance * .01);
            }
            State = EState::Ready;
            Afterglow = .045;
            SetChargeLight(0.);
        }
    }
    else if (Afterglow > 0.)
    {
        Afterglow -= Dt;
        if (Afterglow <= 0.) { Slug->SetVisibility(false); Trail->SetVisibility(false); }
    }
}
