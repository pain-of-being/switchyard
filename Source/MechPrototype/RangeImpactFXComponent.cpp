#include "RangeImpactFXComponent.h"
#include "RangeClassicAudio.h"

#include "Algo/Count.h"
#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "WeaponDefinitions.h"
#include "RangeWeaponPresentation.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
using Armory::EDelivery;

constexpr int32 MaxMarks = 128;
constexpr int32 MaxMotes = 160;
constexpr int32 SpriteFloats = 6;

struct FImpactLook
{
    double Radius;
    float Life;
    FLinearColor Hot;
};

FImpactLook GetLook(const Armory::FWeaponLook& Look)
{
    return {Look.MarkRadiusCm, static_cast<float>(Look.MarkSeconds), {Look.MarkGlow.R, Look.MarkGlow.G, Look.MarkGlow.B}};
}

FTransform SurfaceTransform(const USceneComponent* Surface, FName Bone)
{
    if (!Surface) return FTransform::Identity;
    return Bone.IsNone() ? Surface->GetComponentTransform() : Surface->GetSocketTransform(Bone, RTS_World);
}
}

URangeImpactFXComponent::URangeImpactFXComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Mark(TEXT("/Game/Switchyard/Effects/M_ImpactMark.M_ImpactMark"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Sprite(TEXT("/Game/Switchyard/Effects/M_ImpactSprite.M_ImpactSprite"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Plane(TEXT("/Engine/BasicShapes/Plane.Plane"));
    OrdnanceAttenuation = CreateDefaultSubobject<USoundAttenuation>(TEXT("OrdnanceAttenuation"));
    RangeWeaponArt::Spatialize(OrdnanceAttenuation->Attenuation, 72000.f);
    for (const auto& Definition : Armory::Catalogue)
    {
        const FName Id(UTF8_TO_TCHAR(Definition.Id));
        if (*Definition.Look.ArmorSound)
            ArmorSounds.Add(Id, RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Definition.Look.ArmorSound));
        if (*Definition.Look.TerrainSound)
            TerrainSounds.Add(Id, RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Definition.Look.TerrainSound));
    }
    MarkMaterial = Mark.Object;
    SpriteMaterial = Sprite.Object;
    SpritePlane = Plane.Object;
}

void URangeImpactFXComponent::BeginPlay()
{
    Super::BeginPlay();
    RefreshAudioTrack();
}

void URangeImpactFXComponent::RefreshAudioTrack()
{
    const auto* Defaults = GetDefault<URangeImpactFXComponent>();
    ArmorSounds = Defaults->ArmorSounds;
    TerrainSounds = Defaults->TerrainSounds;
    if (!RangeClassicAudio::IsEnabled()) return;
    for (const auto& Weapon : Armory::Catalogue)
    {
        const FName Id(UTF8_TO_TCHAR(Weapon.Id));
        if (auto* Armor = ArmorSounds.Find(Id)) *Armor = RangeClassicAudio::WeaponWave(Weapon, TEXT("Armor"), Armor->Get());
        if (auto* Terrain = TerrainSounds.Find(Id)) *Terrain = RangeClassicAudio::WeaponWave(Weapon, TEXT("Terrain"), Terrain->Get());
    }
}

int32 URangeImpactFXComponent::AcquireMark()
{
    int32 Oldest = 0;
    for (int32 Index = 0; Index < Marks.Num(); ++Index)
    {
        if (!Marks[Index].bActive) return Index;
        if (Marks[Index].LastSample < Marks[Oldest].LastSample) Oldest = Index;
    }
    if (Marks.Num() == MaxMarks) return Oldest;
    UDecalComponent* Decal = NewObject<UDecalComponent>(GetOwner());
    UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(MarkMaterial, this);
    Decal->SetDecalMaterial(Material);
    Decal->SetFadeScreenSize(0.f);
    Decal->SetAbsolute(false, false, true);
    Decal->SetVisibility(false);
    Decal->RegisterComponentWithWorld(GetWorld());
    Projectors.Add(Decal);
    MarkInstances.Add(Material);
    return Marks.AddDefaulted();
}

void URangeImpactFXComponent::RecordImpact(const Armory::FWeaponDefinition& Weapon, const FVector& WorldPoint, const FVector& WorldNormal,
    USceneComponent* Surface, FName Bone, const AActor* Shooter, int32 Mount, bool bContinue)
{
    UWorld* World = GetWorld();
    if (!World || !GetOwner() || World->GetNetMode() == NM_DedicatedServer || !MarkMaterial ||
        WorldPoint.ContainsNaN() || WorldNormal.ContainsNaN() || WorldNormal.IsNearlyZero()) return;
    // A fitted static mesh carries its armor region's joint in the damage receipt, but its
    // own component transform already includes that pose. Attach its marks directly to it.
    if (Surface)
    {
        if (!IsValid(Surface) || !Surface->IsRegistered()) return;
        if (Surface->IsA<UStaticMeshComponent>()) Bone = NAME_None;
        if (!Bone.IsNone() && !Surface->DoesSocketExist(Bone)) return;
    }

    const double Now = World->GetTimeSeconds();
    const FVector Normal = WorldNormal.GetSafeNormal();
    const FTransform Frame = SurfaceTransform(Surface, Bone);
    const auto* Profile = Armory::Find(Weapon.Id);
    if (!Profile || Profile->Look.MarkRadiusCm <= 0.) return;
    FImpactLook Look = GetLook(Profile->Look);
    const bool bLaser = Weapon.Delivery == EDelivery::Beam;
    const bool bArmor = Shooter != GetOwner();
    const bool bPPC = Weapon.IsPPC();
    const bool bGauss = Weapon.Projectile.Charge > 0.;
    const bool bShell = Weapon.Delivery == EDelivery::Projectile && !bPPC && !bGauss;
    if (bPPC || bGauss) Look.Radius *= bArmor ? 1.42 : 1.92;
    else if (bShell) Look.Radius *= bArmor ? 1.35 : 1.72;
    if (bPPC) Look.Hot = bArmor ? FLinearColor(.55f, 3.1f, 7.5f) : FLinearColor(1.1f, 1.5f, 4.8f);
    FVector Start = WorldPoint;
    bool bLink = false;
    if (bLaser && bContinue && Shooter && Mount != INDEX_NONE)
    {
        int32 Latest = INDEX_NONE;
        for (int32 Index = 0; Index < Marks.Num(); ++Index)
        {
            const FMark& Mark = Marks[Index];
            if (Mark.bActive && Mark.Shooter.Get() == Shooter && Mark.Mount == Mount &&
                (Latest == INDEX_NONE || Mark.Order > Marks[Latest].Order)) Latest = Index;
        }
        if (Latest != INDEX_NONE)
        {
            FMark& Previous = Marks[Latest];
            if (Previous.Weapon == Profile && Previous.Surface.Get() == Surface && Previous.bAnchored == (Surface != nullptr) &&
                Previous.Bone == Bone && Now - Previous.LastSample <= .14)
            {
                const FVector Last = Frame.TransformPosition(Previous.LocalEnd);
                const FVector Delta = WorldPoint - Last;
                const double Distance = Delta.Size();
                const FVector LastNormal = Frame.TransformVectorNoScale(Previous.LocalNormal);
                // Accept overlapping surface samples with compatible tangents. The shallow
                // decal projection clips the cut against real triangles across panel seams.
                if (Distance <= Look.Radius * 3.0 && FMath::Abs(FVector::DotProduct(Delta, Normal)) <= 1.5 + .08 * Distance &&
                    FVector::DotProduct(LastNormal, Normal) > .84)
                {
                    if (Distance < Look.Radius * .62)
                    {
                        Previous.LastSample = Now;
                        MarkInstances[Latest]->SetScalarParameterValue(TEXT("Birth"), static_cast<float>(Now));
                        return;
                    }
                    Start = Last;
                    bLink = true;
                }
            }
        }
    }

    const int32 Index = AcquireMark();
    FMark& Mark = Marks[Index];
    Mark = {};
    Mark.Surface = Surface;
    Mark.bAnchored = Surface != nullptr;
    Mark.Bone = Bone;
    Mark.Shooter = Shooter;
    Mark.Mount = Mount;
    Mark.Weapon = Profile;
    Mark.LastSample = Now;
    Mark.Life = Look.Life;
    Mark.Order = ++NextOrder;
    Mark.bActive = true;
    Mark.bArmor = bArmor;
    Mark.bLink = bLink;
    Mark.LocalEnd = Frame.InverseTransformPosition(WorldPoint);
    Mark.LocalNormal = Frame.InverseTransformVectorNoScale(Normal);

    FVector Tangent = FVector::VectorPlaneProject(WorldPoint - Start, Normal);
    const double HalfLength = .5 * Tangent.Size() + Look.Radius;
    if (!Tangent.Normalize())
    {
        FVector Bitangent;
        Normal.FindBestAxisVectors(Tangent, Bitangent);
        Tangent = FQuat(Normal, static_cast<double>(Mark.Order % 31) * .61).RotateVector(Tangent);
    }
    UDecalComponent* Decal = Projectors[Index];
    Decal->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
    if (Surface) Decal->AttachToComponent(Surface, FAttachmentTransformRules::KeepWorldTransform, Bone);
    // UE's decal UVs are local Z/Y. The long axis follows the stroke, the shallow X box follows the normal.
    Decal->DecalSize = FVector(bArmor ? 5.0 : 9.0, Look.Radius, HalfLength);
    Decal->SetWorldLocationAndRotation(.5 * (Start + WorldPoint), FRotationMatrix::MakeFromXZ(Normal, Tangent).ToQuat());
    Decal->SetWorldScale3D(FVector::OneVector);
    UMaterialInstanceDynamic* Mat = MarkInstances[Index];
    const float Seed = static_cast<float>((Mark.Order * 101u) % 997u) / 997.f;
    const float Shape = bLaser ? (Weapon.Look.PulsePeriod > 0. ? 2.f : 0.f) : bPPC ? 4.f : bGauss ? 5.f : 3.f;
    Mat->SetScalarParameterValue(TEXT("Armor"), bArmor ? 1.f : 0.f);
    Mat->SetVectorParameterValue(TEXT("Shape"), FLinearColor(HalfLength / Look.Radius, Seed, Shape));
    Mat->SetVectorParameterValue(TEXT("HotTint"), Look.Hot);
    Mat->SetScalarParameterValue(TEXT("Birth"), static_cast<float>(Now));
    Mat->SetScalarParameterValue(TEXT("Life"), Look.Life);
    Decal->SetVisibility(true);
    Decal->MarkRenderStateDirty();

    if (!bLaser || !bContinue) EmitDebris(Weapon, bArmor, WorldPoint, Normal, Now);
    if (!bLaser)
    {
        const auto& Sounds = bArmor ? ArmorSounds : TerrainSounds;
        if (USoundWave* Sound = Sounds.FindRef(FName(UTF8_TO_TCHAR(Weapon.Id))))
        {
            UGameplayStatics::PlaySoundAtLocation(this, Sound, WorldPoint,
                Weapon.Delivery == EDelivery::Missile ? .27f : .78f, .96f + .08f * Seed, 0.f, OrdnanceAttenuation);
        }
    }
    SetComponentTickEnabled(true);
}

void URangeImpactFXComponent::AddMote(const FMote& Mote)
{
    if (Motes.Num() == MaxMotes) Motes.RemoveAt(0, 1, EAllowShrinking::No);
    Motes.Add(Mote);
}

void URangeImpactFXComponent::EmitDebris(const Armory::FWeaponDefinition& Weapon, bool bArmor, const FVector& Point, const FVector& Normal, double Now)
{
    FRandomStream Random(static_cast<int32>(NextOrder * 13807u + GetUniqueID()));
    const auto RandomFloat = [&](float Low, float High) { return FMath::Lerp(Low, High, Random.FRand()); };
    const auto Delivery = Weapon.Delivery;
    const bool bMissile = Delivery == EDelivery::Missile;
    if (Delivery == EDelivery::Beam)
    {
        for (int32 I = 0; I < (bArmor ? 5 : 3); ++I)
        {
            const FVector Axis = Random.VRandCone(Normal, bArmor ? .9 : 1.2);
            AddMote({Point + 3. * Normal, Axis * (bArmor ? RandomFloat(170, 410) : RandomFloat(40, 110)),
                FVector(0, 0, bArmor ? -380 : 65), bArmor ? FLinearColor(5.6f, 2.4f, .42f) : FLinearColor(.35f, .27f, .17f),
                Now, bArmor ? .24f : .52f, bArmor ? 4.f : 17.f, bArmor ? .9f : 74.f, .78f, Random.FRand(), bArmor ? 1 : 2});
        }
        return;
    }
    if (Weapon.IsPPC())
    {
        // The arc crawls across plate. Against terrain it briefly ionizes the contact above a cloud of grit.
        AddMote({Point + Normal * 9., Normal * 65., FVector::ZeroVector, FLinearColor(.42f, 3.2f, 7.1f),
            Now, .21f, 84.f, bArmor ? 215.f : 275.f, .96f, Random.FRand(), 3});
        for (int32 I = 0; I < (bArmor ? 11 : 5); ++I)
        {
            const FVector Arc = Random.VRandCone(Normal, 1.4f);
            AddMote({Point + 6. * Normal, Arc * RandomFloat(220, 740), FVector(0,0,-180),
                FLinearColor(1.6f, 4.3f, 8.f), Now, RandomFloat(.11f, .31f), RandomFloat(5, 10), 1.f, .94f, Random.FRand(), 1});
        }
        if (!bArmor) for (int32 I = 0; I < 8; ++I)
        {
            const FVector Out = Random.VRandCone(Normal, 1.25);
            AddMote({Point + Normal * 6., Out * RandomFloat(85, 205), FVector(4, -9, 54), FLinearColor(.37f, .24f, .15f),
                Now, RandomFloat(.48f, .94f), 25.f, RandomFloat(91, 164), .80f, Random.FRand(), 2});
        }
        return;
    }
    if (Delivery == EDelivery::Projectile)
    {
        // The slug peels a tight fan of bright spall from a plate. Loose canyon stone
        // throws a broad cloud of heavy chips and lingering ochre dust.
        const bool bGauss = Weapon.Projectile.Charge > 0.;
        if (bGauss)
            AddMote({Point + Normal * 11., Normal * 44., FVector::ZeroVector,
                bArmor ? FLinearColor(3.8f, 3.5f, 2.5f) : FLinearColor(.83f, .58f, .30f),
                Now, bArmor ? .17f : .31f, 76.f, bArmor ? 212.f : 364.f, .84f, Random.FRand(), 4});
        else
            AddMote({Point + Normal * 9., Normal * 38., FVector::ZeroVector,
                bArmor ? FLinearColor(5.4f, 2.8f, .95f) : FLinearColor(1.35f, .72f, .30f),
                Now, bArmor ? .19f : .30f, 64.f, bArmor ? 205.f : 310.f, .86f, Random.FRand(), 4});
        const FLinearColor Tint = bArmor
            ? (bGauss ? FLinearColor(6.2f, 4.0f, 1.6f) : FLinearColor(7.4f, 3.4f, .85f))
            : FLinearColor(.68f, .38f, .16f);
        AddMote({Point + Normal * 5., Normal * 16., FVector::ZeroVector,
            bArmor ? (bGauss ? FLinearColor(6.5f, 7.0f, 8.f) : FLinearColor(8.2f, 4.6f, 1.4f)) : FLinearColor(3.6f, 1.55f, .38f),
            Now, bGauss ? .09f : .14f, bGauss ? 49.f : 68.f, bGauss ? 91.f : 148.f, .96f, .3f, 0});
        for (int32 I = 0; I < (bArmor ? 15 : 10); ++I)
        {
            const FVector Out = Random.VRandCone(Normal, bArmor ? .86f : 1.32f);
            AddMote({Point + Normal * 3., Out * RandomFloat(290, 920), FVector(0, 0, -760), Tint, Now,
                RandomFloat(.20f, .52f), bArmor ? 5.5f : 8.5f, 1.f, .94f, Random.FRand(), 1});
        }
        const int32 SmokeCount = bArmor ? (bGauss ? 0 : 4) : 8;
        for (int32 I = 0; I < SmokeCount; ++I)
        {
            const FVector Out = Random.VRandCone(Normal, 1.30f);
            const FLinearColor Puff = bArmor ? FLinearColor(.11f, .098f, .088f) : FLinearColor(.27f, .16f, .087f);
            AddMote({Point + Normal * 7., Out * RandomFloat(75, 195), FVector(5, -8, 48),
                Puff, Now, RandomFloat(.65f, 1.35f), 24.f, RandomFloat(88, 168), .78f, Random.FRand(), 2});
        }
        return;
    }
    for (int32 I = 0; I < (bMissile ? 6 : 3); ++I)
    {
        const FVector Axis = Random.VRandCone(Normal, bMissile ? 1.28f : 1.1f);
        const double Speed = bMissile ? Random.FRandRange(260, 740) : Random.FRandRange(190, 460);
        AddMote({Point + Normal * 2., Axis * Speed, FVector(0, 0, -530),
            FLinearColor(5.2f, RandomFloat(1.3f, 2.8f), .26f), Now,
            RandomFloat(.13f, bMissile ? .48f : .29f), bMissile ? 5.0f : 3.2f, .6f, .92f, Random.FRand(), 1});
    }
    if (!bMissile) return;
    const FLinearColor Smoke = bArmor ? FLinearColor(.079f, .072f, .067f) : FLinearColor(.22f, .15f, .094f);
    for (int32 I = 0; I < 4; ++I)
    {
        const FVector Axis = Random.VRandCone(Normal, 1.35f);
        AddMote({Point + Axis * Random.FRandRange(2, 15), Axis * Random.FRandRange(25, 86) + FVector(0, 0, 20),
            FVector(8, -6, 58), Smoke, Now, RandomFloat(.85f, 1.75f),
            RandomFloat(24, 42), RandomFloat(78, 150), .67f, Random.FRand(), 2});
    }
}

void URangeImpactFXComponent::RecordMuzzleBlast(const Armory::FWeaponDefinition& Weapon, const FVector& Muzzle,
    const FVector& Direction, const FVector& InheritedVelocity)
{
    UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_DedicatedServer || !SpriteMaterial || !SpritePlane ||
        Muzzle.ContainsNaN() || Direction.ContainsNaN() || Direction.IsNearlyZero()) return;
    const bool bPPC = Weapon.IsPPC();
    const bool bGauss = Weapon.Projectile.Charge > 0.;
    if (bGauss) return;

    const double Now = World->GetTimeSeconds();
    const FVector Axis = Direction.GetSafeNormal();
    FRandomStream Random(static_cast<int32>(++NextOrder * 16807u + GetUniqueID()));
    const auto Sample = [&](float Low, float High) { return FMath::Lerp(Low, High, Random.FRand()); };

    if (bPPC)
    {
        // The coils discharge as the bolt leaves: ionized sparks thrown ahead of the barrel and out to its sides.
        for (int32 I = 0; I < 9; ++I)
        {
            const FVector Arc = Random.VRandCone(Axis, .55f);
            AddMote({Muzzle + Axis * Sample(30.f, 220.f), InheritedVelocity + Arc * Sample(700.f, 2100.f), FVector(0., 0., -260.),
                FLinearColor(1.1f, Sample(3.2f, 4.6f), 9.f), Now, Sample(.07f, .19f), Sample(7.f, 11.f), 1.f, .96f, Random.FRand(), 1});
        }
        SetComponentTickEnabled(true);
        return;
    }

    // Forward-blown burning propellant grains and billowing cordite smoke out past 11 m ahead of the 5-inch bore,
    // carrying clear of the lower-right instrument hood into the Victor pilot's window even when aiming level.
    for (int32 I = 0; I < 14; ++I)
    {
        const FVector Jet = Random.VRandCone(Axis, .30f);
        AddMote({Muzzle + Axis * Sample(180.f, 620.f) + FVector(0., 0., Sample(0.f, 45.f)),
            InheritedVelocity + Jet * Sample(1400.f, 3400.f),
            -Jet * 1650. + FVector(0., 0., -260.), FLinearColor(8.6f, Sample(2.5f, 4.8f), .52f),
            Now, Sample(.14f, .28f), Sample(7.5f, 13.f), 1.6f, .97f, Random.FRand(), 1});
    }
    for (int32 I = 0; I < 8; ++I)
    {
        const float Along = Sample(360.f, 1140.f);
        const FVector Spread = Random.VRandCone(Axis, .42f) * Sample(110.f, 290.f);
        const FLinearColor Cordite = I < 2 ? FLinearColor(1.9f, .82f, .24f)
            : (I < 4 ? FLinearColor(.44f, .36f, .28f) : FLinearColor(.28f, .26f, .23f));
        AddMote({Muzzle + Axis * Along + FVector(0., 0., Sample(18.f, 98.f)),
            InheritedVelocity * .65 + Spread + FVector(0., 0., Sample(85.f, 175.f)),
            -.85 * Spread + FVector(10., -7., 72.), Cordite,
            Now + I * .010, I < 2 ? Sample(.18f, .30f) : Sample(.58f, 1.05f),
            Sample(72.f, 120.f), Sample(230.f, 355.f), I < 2 ? .68f : .56f, Random.FRand(), 2});
    }
    SetComponentTickEnabled(true);
}

void URangeImpactFXComponent::RecordDestruction(const FVector& WorldPoint, const FVector& WorldNormal, bool bMechDestroyed)
{
    UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_DedicatedServer || !SpriteMaterial || !SpritePlane ||
        WorldPoint.ContainsNaN() || WorldNormal.ContainsNaN()) return;

    const double Now = World->GetTimeSeconds();
    const FVector Normal = WorldNormal.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    const FVector Vent = (Normal + 1.4 * FVector::UpVector).GetSafeNormal();
    const float Scale = bMechDestroyed ? 1.9f : 1.f;
    ++DestructionBursts;
    FRandomStream Random(static_cast<int32>(++NextOrder * 13807u + GetUniqueID()));
    const auto Sample = [&](float Low, float High) { return FMath::Lerp(Low, High, Random.FRand()); };

    // A vent opens once at the contact point. A lethal failure follows with a
    // second, broader ignition just above the first, then leaves only rising soot.
    const FVector Mouth = WorldPoint + 6. * Normal;
    AddMote({Mouth, Vent * 45., FVector::ZeroVector, FLinearColor(7.2f, 3.8f, 1.25f),
        Now, .22f, 48.f * Scale, 112.f * Scale, .98f, Random.FRand(), 0});
    if (bMechDestroyed)
    {
        AddMote({Mouth + Vent * 20., Vent * 92., FVector::ZeroVector, FLinearColor(5.9f, 1.75f, .26f),
            Now + .10, .41f, 95.f, 265.f, .91f, Random.FRand(), 0});
    }
    for (int32 I = 0; I < (bMechDestroyed ? 14 : 8); ++I)
    {
        const FVector Axis = Random.VRandCone(Vent, 1.24f);
        AddMote({Mouth, Axis * Sample(210, 510) * Scale, FVector(0, 0, -490),
            FLinearColor(5.6f, Sample(1.2f, 3.2f), .36f), Now, Sample(.28f, .78f),
            Sample(3.5f, 6.5f) * Scale, 1.0f, .95f, Random.FRand(), 1});
    }
    for (int32 I = 0; I < (bMechDestroyed ? 7 : 4); ++I)
    {
        const FVector Axis = Random.VRandCone(Vent, .60f);
        AddMote({Mouth + Axis * Sample(2, 13), Axis * Sample(70, 135) * Scale, FVector(14, -9, 88),
            FLinearColor(.103f,.091f,.082f), Now + I * .032, Sample(1.12f, 1.58f) * (bMechDestroyed ? 1.4f : 1.f),
            Sample(22, 37) * Scale, Sample(95, 145) * Scale, .86f, Random.FRand(), 2});
    }
    SetComponentTickEnabled(true);
}

void URangeImpactFXComponent::RecordWreckBurn(const FVector& WorldPoint, const FVector& Drift, float Scale, bool bFlash)
{
    UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_DedicatedServer || !SpriteMaterial || !SpritePlane ||
        WorldPoint.ContainsNaN() || Drift.ContainsNaN()) return;

    const double Now = World->GetTimeSeconds();
    FRandomStream Random(static_cast<int32>(++NextOrder * 13807u + GetUniqueID()));
    const auto Sample = [&](float Low, float High) { return FMath::Lerp(Low, High, Random.FRand()); };
    if (bFlash)
    {
        AddMote({WorldPoint, Drift + FVector(0, 0, 40), FVector::ZeroVector, FLinearColor(6.4f, 2.6f, .6f),
            Now, .26f, 55.f * Scale, 150.f * Scale, .95f, Random.FRand(), 0});
        for (int32 I = 0; I < 6; ++I)
        {
            const FVector Axis = Random.VRandCone(FVector::UpVector, 1.4f);
            AddMote({WorldPoint, Drift + Axis * Sample(180, 420) * Scale, FVector(0, 0, -490),
                FLinearColor(5.6f, Sample(1.2f, 3.2f), .36f), Now, Sample(.3f, .7f),
                Sample(3.5f, 6.f) * Scale, 1.f, .95f, Random.FRand(), 1});
        }
    }
    AddMote({WorldPoint + Random.VRand() * 8. * Scale, .25 * Drift + FVector(0, 0, Sample(40, 80)), FVector(14, -9, 60),
        FLinearColor(.103f,.091f,.082f), Now, Sample(1.1f, 1.7f), Sample(20, 32) * Scale, Sample(85, 130) * Scale,
        .8f, Random.FRand(), 2});
    SetComponentTickEnabled(true);
}

void URangeImpactFXComponent::RecordWreckDust(const FVector& WorldPoint, float Scale)
{
    UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_DedicatedServer || !SpriteMaterial || !SpritePlane ||
        WorldPoint.ContainsNaN()) return;

    const double Now = World->GetTimeSeconds();
    FRandomStream Random(static_cast<int32>(++NextOrder * 13807u + GetUniqueID()));
    const auto Sample = [&](float Low, float High) { return FMath::Lerp(Low, High, Random.FRand()); };
    // A low ring rolls outward along the ground and slows to a stop as it thins.
    for (int32 I = 0; I < 6; ++I)
    {
        const float Bearing = (I + Random.FRand()) * UE_TWO_PI / 6.f;
        const FVector Axis(FMath::Cos(Bearing), FMath::Sin(Bearing), .22);
        const FVector Roll = Axis * Sample(110, 230) * Scale;
        AddMote({WorldPoint + Axis * 18. * Scale, Roll, -.5 * Roll, FLinearColor(.22f, .15f, .094f), Now,
            Sample(1.2f, 1.9f), Sample(36, 60) * Scale, Sample(150, 230) * Scale, .62f, Random.FRand(), 2});
    }
    SetComponentTickEnabled(true);
}

void URangeImpactFXComponent::TickComponent(float Dt, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(Dt, TickType, ThisTickFunction);
    const double Now = GetWorld()->GetTimeSeconds();
    bool bHasMarks = false;
    for (int32 Index = 0; Index < Marks.Num(); ++Index)
    {
        FMark& Mark = Marks[Index];
        if (!Mark.bActive) continue;
        if (Now - Mark.LastSample >= Mark.Life || (Mark.bAnchored && !Mark.Surface.IsValid()))
        {
            Mark.bActive = false;
            Projectors[Index]->SetVisibility(false);
            Projectors[Index]->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
        }
        else bHasMarks = true;
    }
    Motes.RemoveAllSwap([Now](const FMote& M) { return Now - M.Birth >= M.Life; }, EAllowShrinking::No);
    UpdateBillboards(Now);
    if (!bHasMarks && Motes.IsEmpty()) SetComponentTickEnabled(false);
}

void URangeImpactFXComponent::UpdateBillboards(double Now)
{
    const APlayerController* PC = GetWorld()->GetFirstPlayerController();
    if (!PC || !SpritePlane || !SpriteMaterial) return;
    FVector Eye;
    FRotator View;
    PC->GetPlayerViewPoint(Eye, View);
    const FVector Forward = View.Vector();
    const FVector Right = FRotationMatrix(View).GetScaledAxis(EAxis::Y);
    TArray<FTransform> Poses;
    TArray<float> Values;
    const auto Sprite = [&](FVector P, FVector Axis, double Width, double Height, const FLinearColor& Color,
        float Opacity, int32 Profile, float Seed)
    {
        if (Opacity < .014f) return;
        Axis = FVector::VectorPlaneProject(Axis, Forward).GetSafeNormal();
        if (Axis.IsNearlyZero()) Axis = Right;
        const FQuat Rotation = FRotationMatrix::MakeFromXY(Axis, FVector::CrossProduct(Forward, Axis)).ToQuat();
        Poses.Emplace(Rotation, P, FVector(Width * .01, Height * .01, 1.));
        Values.Append({Color.R, Color.G, Color.B, Opacity, static_cast<float>(Profile), Seed});
    };
    // Smoke goes behind the hot elements in the same burst.
    for (int32 Profile : {2, 4, 3, 1, 0})
    {
        for (const FMote& M : Motes)
        {
            if (M.Profile != Profile) continue;
            const float Age = static_cast<float>(Now - M.Birth);
            if (Age < 0.f) continue;
            const float T = FMath::Clamp(Age / M.Life, 0.f, 1.f);
            const FVector Velocity = M.Velocity + M.Acceleration * Age;
            const FVector P = M.Origin + M.Velocity * Age + .5 * M.Acceleration * Age * Age;
            const float Size = FMath::Lerp(M.StartSize, M.EndSize, T);
            const bool bSmoke = Profile == 2;
            const float Alpha = M.Opacity * (1.f - T) * (bSmoke ? FMath::Min(1.f, Age * 15.f) : 1.f);
            const FVector Axis = bSmoke ? FQuat(Forward, M.Seed * 6.28f + Age * .45f).RotateVector(Right) : Velocity;
            Sprite(P, Axis, Profile == 1 ? Size * 4.8f : Size, Size, M.Color, Alpha, Profile, M.Seed);
        }
    }
    for (const FMark& Mark : Marks)
    {
        if (!Mark.bActive) continue;
        const bool bMissile = Mark.Weapon->Delivery == EDelivery::Missile;
        const bool bPulse = Mark.Weapon->Look.PulsePeriod > 0.;
        const float T = static_cast<float>(Now - Mark.LastSample) / (bMissile ? .22f : bPulse ? .09f : .13f);
        if (T >= 1.f) continue;
        const FTransform Frame = SurfaceTransform(Mark.Surface.Get(), Mark.Bone);
        const FVector Point = Frame.TransformPosition(Mark.LocalEnd) + 3. * Frame.TransformVectorNoScale(Mark.LocalNormal);
        const FImpactLook Look = GetLook(Mark.Weapon->Look);
        const double Size = Look.Radius * (bMissile ? 3.8 + 1.9 * T : bPulse ? 4.5 : 3.9);
        Sprite(Point, Right, Size, Size, Mark.bArmor ? Look.Hot : .76f * Look.Hot, .88f * FMath::Square(1.f - T), 0, .5f);
    }
    if (Poses.IsEmpty())
    {
        if (Billboards && Billboards->GetInstanceCount()) Billboards->ClearInstances();
        return;
    }
    if (!Billboards)
    {
        Billboards = NewObject<UInstancedStaticMeshComponent>(GetOwner());
        Billboards->SetStaticMesh(SpritePlane);
        Billboards->SetMaterial(0, SpriteMaterial);
        Billboards->SetNumCustomDataFloats(SpriteFloats);
        Billboards->SetMobility(EComponentMobility::Movable);
        Billboards->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Billboards->SetGenerateOverlapEvents(false);
        Billboards->SetCanEverAffectNavigation(false);
        Billboards->SetCastShadow(false);
        Billboards->bReceivesDecals = false;
        Billboards->RegisterComponentWithWorld(GetWorld());
    }
    const int32 Current = Billboards->GetInstanceCount();
    if (Current < Poses.Num())
    {
        TArray<FTransform> New;
        New.Append(Poses.GetData() + Current, Poses.Num() - Current);
        Billboards->AddInstances(New, false, false, false);
    }
    else if (Current > Poses.Num())
    {
        TArray<int32> Remove;
        for (int32 Index = Current - 1; Index >= Poses.Num(); --Index) Remove.Add(Index);
        Billboards->RemoveInstances(Remove, true);
    }
    Billboards->BatchUpdateInstancesTransforms(0, Poses, false, false, true);
    Billboards->SetCustomData(0, Poses.Num() - 1, Values, true);
}

void URangeImpactFXComponent::ClearSurface(const USceneComponent* Surface)
{
    for (int32 I = 0; I < Marks.Num(); ++I)
        if (Marks[I].bActive && Marks[I].Surface.Get() == Surface)
        {
            Marks[I] = {};
            Projectors[I]->SetVisibility(false);
            Projectors[I]->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
        }
}

void URangeImpactFXComponent::ClearEffects()
{
    for (int32 Index = 0; Index < Marks.Num(); ++Index)
    {
        Marks[Index] = {};
        Projectors[Index]->SetVisibility(false);
        Projectors[Index]->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
    }
    Motes.Reset();
    DestructionBursts = 0;
    if (Billboards) Billboards->ClearInstances();
    SetComponentTickEnabled(false);
}

void URangeImpactFXComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    ClearEffects();
    for (UDecalComponent* Projector : Projectors) Projector->DestroyComponent();
    if (Billboards) Billboards->DestroyComponent();
    Projectors.Reset();
    MarkInstances.Reset();
    Marks.Reset();
    Billboards = nullptr;
    Super::EndPlay(Reason);
}

int32 URangeImpactFXComponent::GetActiveScorchCount() const
{
    return static_cast<int32>(Algo::CountIf(Marks, [](const FMark& M) { return M.bActive && M.Weapon->Delivery == EDelivery::Beam; }));
}

int32 URangeImpactFXComponent::GetActiveLaserLinkCount() const
{
    return static_cast<int32>(Algo::CountIf(Marks, [](const FMark& M) { return M.bActive && M.bLink; }));
}

int32 URangeImpactFXComponent::GetActiveBallisticCount() const
{
    return static_cast<int32>(Algo::CountIf(Marks, [](const FMark& M) { return M.bActive && M.Weapon->Delivery == EDelivery::Stream; }));
}

int32 URangeImpactFXComponent::GetActiveMissileCount() const
{
    return static_cast<int32>(Algo::CountIf(Marks, [](const FMark& M) { return M.bActive && M.Weapon->Delivery == EDelivery::Missile; }));
}
