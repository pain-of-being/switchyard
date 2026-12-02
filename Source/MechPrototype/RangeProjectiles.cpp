#include "RangeWalker.h"
#include "RangeMissileLaunchAudit.h"
#include "RangeDuelWalker.h"
#include "RangeDuelTrace.h"
#include "RangeBoltFlight.h"
#include "RangeStockPort.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RangeClassicAudio.h"
#include "RangeGameMode.h"
#include "RangeCanyonBattle.h"
#include "RangeImpactFXComponent.h"
#include "RangeWeaponPresentation.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWave.h"
#include "TimberWolfMeshComponent.h"
#include "TimberWolfBallisticFits.h"
#include "UObject/ConstructorHelpers.h"

using MechChassis::ERegion;
using TimberWolf::EWeapon;
using TimberWolf::Hardpoints;
using TimberWolf::Weapons;

namespace
{
TAutoConsoleVariable<int32> ClassicLaserLayer(TEXT("sy.ClassicLaserLayer"), 1,
    TEXT("0 = authored lasers, 1 = blend with locally installed 2017 recordings."));
constexpr double TracerSpeed = 10000.; // Clan MG particle speed, cm/s. Damage is hitscan.
constexpr double TracerLength = 125.;
constexpr double WakeSpacing = 420.;
constexpr double WakeLife = .26;
// Away from the muzzle a beam's glow is at least this wide per unit of distance from the eye at a 90 degree field
// of view: about 12 px across at 900 lines, so a beam a few centimetres thick still reads at range.
constexpr double BeamGlowSlope = .015;

FLinearColor GlowColor(EWeapon Weapon)
{
    const auto& Tint = TimberWolf::WeaponDefinition(Weapon).Look.Glow;
    return FLinearColor(Tint.R, Tint.G, Tint.B);
}

const Armory::FWeaponLook* AlternateBurnVoice(EWeapon Weapon)
{
    switch (Weapon)
    {
    case EWeapon::ClanHeavyLarge:
    case EWeapon::ERLarge:
    case EWeapon::ISLarge:
    case EWeapon::ISERLarge: return &Armory::ERLargeLaser.Look;
    case EWeapon::ISERSmallLaser:
    case EWeapon::ClanERMicro:
    case EWeapon::ClanHeavySmall:
    case EWeapon::HeavyMediumLaser:
    case EWeapon::ERMedium:
    case EWeapon::ISMedium:
    case EWeapon::ISERMedium:
    case EWeapon::ClanERSmall:
    case EWeapon::ISSmall: return &Armory::ERMediumLaser.Look;
    default: return nullptr;
    }
}

constexpr double FlightAfterimageSeconds = .12;

void ConfigureMesh(UStaticMeshComponent& Mesh, USceneComponent* Root, UStaticMesh* Shape, UMaterialInterface* Material)
{
    Mesh.SetupAttachment(Root);
    Mesh.SetAbsolute(true, true, true);
    Mesh.SetStaticMesh(Shape);
    Mesh.SetMaterial(0, Material);
    Mesh.SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh.SetGenerateOverlapEvents(false);
    Mesh.SetCanEverAffectNavigation(false);
    Mesh.SetCastShadow(false);
    Mesh.bReceivesDecals = false;
}

void TintCore(UStaticMeshComponent& Mesh, const FLinearColor& Color, float Emission)
{
    if (auto* Tint = Mesh.CreateDynamicMaterialInstance(0))
    {
        Tint->SetVectorParameterValue(TEXT("Color"), Color);
        Tint->SetScalarParameterValue(TEXT("Emission"), Emission);
    }
}

// BasicShapes/Cylinder and Cone are 100 cm long along local Z, centered at the origin.
FTransform AxialSegment(const FVector& End, const FVector& Direction, double Length, double Diameter)
{
    return FTransform(FRotationMatrix::MakeFromZ(Direction).ToQuat(), End - Direction * (.5 * Length),
        FVector(Diameter, Diameter, Length) / 100.);
}

void SetInstances(UInstancedStaticMeshComponent& Mesh, const TArray<FTransform>& Transforms)
{
    if (Transforms.Num() == Mesh.GetInstanceCount())
    {
        if (!Transforms.IsEmpty()) Mesh.BatchUpdateInstancesTransforms(0, Transforms, true, true, true);
        return;
    }
    Mesh.ClearInstances();
    if (!Transforms.IsEmpty()) Mesh.AddInstances(Transforms, false, true, false);
}

struct FFlightSpriteBatch
{
    FVector Eye;
    TArray<FTransform> Transforms;
    TArray<float> Data;

    void Add(const FQuat& Rotation, const FVector& Center, double Length, double Width,
        const FLinearColor& Tint, float Opacity, float Profile, float Seed = 0.f)
    {
        Transforms.Emplace(Rotation, Center, FVector(Length, Width, 100.) / 100.);
        Data.Append({Tint.R, Tint.G, Tint.B, Opacity, Profile, Seed});
    }

    void Along(const FVector& Start, const FVector& End, double Width, const FLinearColor& Tint,
        float Opacity, float Profile = 0.f, float Seed = 0.f)
    {
        const FVector Axis = End - Start;
        const double Length = Axis.Size();
        if (Length <= UE_KINDA_SMALL_NUMBER) return;
        const FVector Center = (Start + End) * .5;
        Add(FRotationMatrix::MakeFromXZ(Axis, Eye - Center).ToQuat(), Center, Length, Width, Tint, Opacity, Profile, Seed);
    }

    // A glow from muzzle to impact, never narrower than Slope times its distance from the eye. Each quad tapers to
    // nothing at its neighbours' middles so the overlaps even out; steps shrink toward both ends, so the glow
    // starts at the muzzle and stops at the impact without a visible fade and never passes either.
    void Beam(const FVector& Start, const FVector& End, double Width, double Slope, const FLinearColor& Tint,
        float Opacity, double OptimalMeters, double MaxMeters)
    {
        const FVector Axis = End - Start;
        const double Length = Axis.Size();
        const FVector Unit = Axis.GetSafeNormal();
        TArray<double, TInlineAllocator<48>> Stops;
        Stops.Add(0.);
        while (Stops.Last() < Length)
        {
            const double At = Stops.Last(), Left = Length - At;
            const double Far = FVector::Distance(Eye, Start + Unit * At);
            double Step = FMath::Clamp(FMath::Min(.3 * Far, 2. * At), Width, .5 * Left);
            if (Left - Step < FMath::Max(Width, .02 * Far) || Stops.Num() == 47) Step = Left;
            Stops.Add(At + Step);
        }
        if (Stops.Num() < 3)
        {
            Along(Start, End, Width, Tint, Opacity * RangeWeaponArt::BeamTransmission(.005 * Length, OptimalMeters, MaxMeters));
            return;
        }
        for (int32 Stop = 1; Stop + 1 < Stops.Num(); ++Stop)
        {
            const FVector From = Start + Unit * Stops[Stop - 1], To = Start + Unit * Stops[Stop + 1];
            const float Light = RangeWeaponArt::BeamTransmission(Stops[Stop] * .01, OptimalMeters, MaxMeters);
            const double Halo = FMath::Max(Width, Slope * FVector::Distance(Eye, (From + To) * .5));
            Along(From, To, Halo * (.62 + .38 * Light), Tint, Opacity * Light, 1.f);
        }
    }

    void Glow(const FVector& Center, double Width, const FLinearColor& Tint, float Opacity, float Profile = 0.f, float Seed = 0.f)
    {
        Add(FRotationMatrix::MakeFromZ(Eye - Center).ToQuat(), Center, Width, Width, Tint, Opacity, Profile, Seed);
    }
};
}

void ARangeWalker::SetupWeaponComponents()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cone(TEXT("/Engine/BasicShapes/Cone.Cone"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Plane(TEXT("/Engine/BasicShapes/Plane.Plane"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Signal(TEXT("/Game/Switchyard/Materials/MI_Signal.MI_Signal"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> BeamCore(TEXT("/Game/Switchyard/Effects/M_BeamCore.M_BeamCore"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Steel(TEXT("/Game/Switchyard/Materials/MI_Steel.MI_Steel"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Nose(TEXT("/Game/Switchyard/Materials/MI_Ceramic.MI_Ceramic"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Sprite(TEXT("/Game/Switchyard/Effects/M_ImpactSprite.M_ImpactSprite"));
    for (const auto& Spec : Weapons)
    {
        const auto& Definition = TimberWolf::WeaponDefinition(Spec.Type);
        const auto& Look = Definition.Look;
        if (static_cast<std::size_t>(Spec.Type) < Armory::FittableWeapons.size())
            WeaponModels.Add(RangeWeaponArt::FindAsset<UStaticMesh>(TEXT("Weapons"), Look.Mesh));
        const char* StandardLaser = Armory::StandardLaserFireSound(Definition.ClientItemId);
        USoundWave* Sound = RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), StandardLaser ? StandardLaser : Look.FireSound);
        FiringSounds.Add(Sound);
        LastRoundSounds.Add(*Look.LastRoundSound ? RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Look.LastRoundSound) : nullptr);
        USoundWave* RightSound = !StandardLaser && *Look.PairedFireSound
            ? RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Look.PairedFireSound) : Sound;
        RightArmFiringSounds.Add(RightSound);
        const bool bCharged = Definition.Projectile.Charge > 0.;
        ChargeSounds.Add(bCharged ? RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Look.ChargeSound) : nullptr);
        HoldSounds.Add(bCharged ? RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Look.HoldSound) : nullptr);
        CancelSounds.Add(bCharged ? RangeWeaponArt::FindAsset<USoundWave>(TEXT("Audio"), Look.CancelSound) : nullptr);
    }
    for (const auto& Face : TimberWolf::RackFaces)
        for (const char* Name : {Face.Left, Face.Right})
            RackModels.Add(FName(UTF8_TO_TCHAR(Name)), RangeWeaponArt::FindAsset<UStaticMesh>(TEXT("Weapons"), Name));
    AMSModel = RangeWeaponArt::FindAsset<UStaticMesh>(TEXT("Weapons"), "SM_AMS");
    WeaponNames.SetNum(static_cast<int32>(Hardpoints.size()));
    for (const auto& Mount : Hardpoints)
    {
        const FString Socket = UTF8_TO_TCHAR(Mount.Socket);
        MuzzleSockets.Emplace(*Socket);
        auto* Model = CreateDefaultSubobject<UStaticMeshComponent>(FName(*(TEXT("Fitted_") + Socket)));
        Model->SetupAttachment(ChassisMesh);
        Model->SetMobility(EComponentMobility::Movable);
        Model->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Model->SetCollisionResponseToAllChannels(ECR_Ignore);
        Model->SetGenerateOverlapEvents(false);
        Model->SetCanEverAffectNavigation(false);
        Model->SetRenderCustomDepth(true);
        FittedModels.Add(Model);
        auto* Beam = CreateDefaultSubobject<UStaticMeshComponent>(FName(*(TEXT("Beam_") + Socket)));
        ConfigureMesh(*Beam, RootComponent, Cylinder.Object, BeamCore.Object);
        Beam->SetTranslucentSortPriority(1);
        Beam->SetVisibility(false);
        WeaponBeams.Add(Beam);
        auto* Emitter = CreateDefaultSubobject<UAudioComponent>(FName(*(TEXT("Fire_") + Socket)));
        Emitter->SetupAttachment(Model, RangeWeaponArt::Exit);
        Emitter->bAutoActivate = false;
        Emitter->bStopWhenOwnerDestroyed = true;
        Emitter->SetVolumeMultiplier(.48f);
        Emitter->bOverrideAttenuation = true;
        RangeWeaponArt::Spatialize(Emitter->AttenuationOverrides, 30000.f);
        WeaponEmitters.Add(Emitter);
    }
    auto Batch = [this](const TCHAR* Name, UStaticMesh* Shape, UMaterialInterface* Material)
    {
        auto* Mesh = CreateDefaultSubobject<UInstancedStaticMeshComponent>(FName(Name));
        ConfigureMesh(*Mesh, RootComponent, Shape, Material);
        return Mesh;
    };
    MissileCasings = Batch(TEXT("MissileCasings"), Cylinder.Object, Steel.Object);
    MissileNoses = Batch(TEXT("MissileNoses"), Cone.Object, Nose.Object);
    MissileFins = Batch(TEXT("MissileFins"), Cube.Object, Steel.Object);
    TracerCores = Batch(TEXT("MachineGunTracers"), Cylinder.Object, Signal.Object);
    FlightSprites = Batch(TEXT("WeaponFlightGlowAndSmoke"), Plane.Object, Sprite.Object);
    FlightSprites->SetNumCustomDataFloats(6);
    MuzzleFlashLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("MuzzleFlashLight"));
    MuzzleFlashLight->SetupAttachment(RootComponent);
    MuzzleFlashLight->SetAbsolute(true, true, true);
    MuzzleFlashLight->SetMobility(EComponentMobility::Movable);
    MuzzleFlashLight->bUseInverseSquaredFalloff = false;
    MuzzleFlashLight->SetLightFalloffExponent(2.0f);
    MuzzleFlashLight->SetAttenuationRadius(3400.f);
    MuzzleFlashLight->SetLightColor(FLinearColor(1.0f, 0.56f, 0.18f));
    MuzzleFlashLight->SetIntensity(0.f);
    MuzzleFlashLight->SetCastShadows(false);
    MuzzleFlashLight->SetVisibility(false);
}

TOptional<FTransform> RangeWeaponArt::SeatTransform(const UTimberWolfMeshComponent& Chassis, const Armory::FLoadout& Fit,
    int32 Index, const UStaticMesh* Mesh, const char* ItemId)
{
    if (!Mesh || Index < 0 || Index >= static_cast<int32>(Hardpoints.size())) return {};
    const auto* ExitSocket = Mesh->FindSocket(RangeWeaponArt::Exit);
    const auto Region = Fit.RegionForMount(Index);
    const bool Left = Region == ERegion::LeftArm || Region == ERegion::LeftTorso;
    if (Fit.UsesStockPorts() && ExitSocket)
    {
        const FQuat Basis = Chassis.GetMountBasisCorrection(RangeStockPort::Port(Index));
        return FTransform(Basis, Basis.RotateVector(-ExitSocket->RelativeLocation));
    }
    if (Chassis.GetBoneIndex(TEXT("TBR_ArmBlank_L")) != INDEX_NONE && ExitSocket)
        if (const auto* Origin = Mesh->FindSocket(TEXT("DonorOrigin")))
        {
            const auto Port = TimberWolf::PortExit(TimberWolf::PortForMount(Fit, Index), Left);
            const FQuat Basis = Chassis.GetMountBasisCorrection(FName(UTF8_TO_TCHAR(Hardpoints[Index].Socket)));
            const FVector Delta = Origin->RelativeLocation - FVector(Port.X, Port.Y, Port.Z) - ExitSocket->RelativeLocation;
            return FTransform(Basis, Basis.RotateVector(Delta));
        }
    const auto Offset = TimberWolf::WeaponTipOffset(TimberWolf::PortForMount(Fit, Index), Left, ItemId);
    if (!ExitSocket || !Offset) return {};
    const FQuat Basis = Chassis.GetMountBasisCorrection(FName(UTF8_TO_TCHAR(Hardpoints[Index].Socket)));
    const FVector TipDelta(Offset->X, Offset->Y, Offset->Z);
    return FTransform(Basis, Basis.RotateVector(TipDelta - ExitSocket->RelativeLocation));
}

TOptional<FTransform> ARangeWalker::GetWeaponSeatTransform(int32 Index, const UStaticMesh* Mesh, const char* ItemId) const
{
    return RangeWeaponArt::SeatTransform(*ChassisMesh, Arsenal.GetLoadout(), Index, Mesh, ItemId);
}

RangeWeaponArt::FFittedModel RangeWeaponArt::ResolveFittedModel(const UTimberWolfMeshComponent& Chassis,
    const Armory::FLoadout& Fit, int32 Mount)
{
    if (Mount < 0 || Mount >= Armory::SocketCount) return {};
    if (const auto* Donor = RangeLargePulseStudy::Station(Fit,Mount))
    {
        if (!RangeLargePulseStudy::Installed()) return {};
        const FString N(UTF8_TO_TCHAR(Donor->Model));
        auto* Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/LocalPlaytests/LargePulse2017/%s.%s"), *N, *N));
        const FName Socket(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket));
        return {Mesh, FTransform(Chassis.GetMountBasisCorrection(Socket))};
    }
    if (const auto* Station = DragonSlayer::ImportedStation(Fit, Mount))
    {
        const FString Path = FString::Printf(TEXT("/Game/LocalPlaytests/StockWeapons/%s.%s"), Station->Mesh, Station->Mesh);
        auto* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
        const auto* ExitSocket = Mesh ? Mesh->FindSocket(RangeWeaponArt::Exit) : nullptr;
        if (!ExitSocket) return {};
        const FName Socket(UTF8_TO_TCHAR(Hardpoints[Mount].Socket));
        const FQuat Basis = Chassis.GetMountBasisCorrection(Socket) * Station->Rotation;
        return {Mesh, FTransform(Basis, Basis.RotateVector(-ExitSocket->RelativeLocation))};
    }
    if (DragonSlayer::AutoCannon5Seat(Fit, Mount))
    {
        // The locator stands on the client's AC/5 fire helper; SM_AutoCannon's Exit lands on it and the barrel runs along the chassis +X.
        auto* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Switchyard/Weapons/SM_AutoCannon.SM_AutoCannon"));
        const auto* ExitSocket = Mesh ? Mesh->FindSocket(RangeWeaponArt::Exit) : nullptr;
        if (!ExitSocket) return {};
        const FQuat Basis = Chassis.GetMountBasisCorrection(FName(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket)));
        return {Mesh, FTransform(Basis, Basis.RotateVector(-ExitSocket->RelativeLocation))};
    }
    if (Fit.IsDragonSlayer() || (Fit.UsesStockPorts() && (RangeStockPort::UsesStockGun(Fit, Mount) || Armory::SameId(Fit.ItemIdAt(Mount), "AMS")))) return {};
    const auto* Weapon = Fit.WeaponAt(Mount);
    const char* ItemId = Fit.ItemIdAt(Mount);
    if (Chassis.GetBoneIndex(TEXT("TBR_ArmBlank_L")) != INDEX_NONE)
    {
        const TCHAR* Kind = Armory::SameId(ItemId, "AMS") ? TEXT("AMS") :
            Armory::SameId(ItemId, Armory::LRM20.Id) ? TEXT("LRM") :
            Armory::SameId(ItemId, Armory::MachineGun.Id) ? TEXT("MG") :
            Armory::SameId(ItemId, Armory::GaussRifle.Id) ? TEXT("Gauss") :
            Armory::SameId(ItemId, Armory::UltraAutoCannon10.Id) ? TEXT("UAC10") :
            Weapon && Weapon->Mount == Armory::EMount::Energy ? TEXT("Laser") : nullptr;
        if (Kind)
        {
            const auto Region = Hardpoints[Mount].Region;
            const bool Left = Region == ERegion::LeftArm || Region == ERegion::LeftTorso;
            const FString Path = FString::Printf(TEXT("%s/SM_TBR_%d_%s_%s"), DragonSlayer::NativeTimberFolder(),
                static_cast<int32>(TimberWolf::PortForMount(Fit, Mount)), Left ? TEXT("L") : TEXT("R"), Kind);
            if (FPackageName::DoesPackageExist(Path))
            {
                auto* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
                if (const auto Seat = SeatTransform(Chassis, Fit, Mount, Mesh, ItemId)) return {Mesh, *Seat};
            }
        }
    }
    const char* Name = Weapon ? Weapon->Look.Mesh : nullptr;
    if (Armory::SameId(ItemId, Armory::LRM20.Id))
    {
        Name = TimberWolf::RackMeshName(TimberWolf::PortForMount(Fit, Mount), Fit.RegionForMount(Mount) == ERegion::LeftTorso);
    }
    else if (Fit.UsesStockPorts() && Weapon && Weapon->Delivery == Armory::EDelivery::Missile && !Weapon->Look.bArchivedMesh)
        Name = Weapon->Missile.bGuided ? "SM_LRM20_15" : "SM_LRM20_6";
    else if (Fit.UsesStockPorts() && Weapon && Weapon->Mount == Armory::EMount::Energy && (!Name || !*Name))
        Name = "SM_ERLargeLaser";
    else if (Armory::SameId(ItemId, "AMS")) Name = "SM_AMS";

    if (Name && *Name)
    {
        // SetupWeaponComponents keeps these assets loaded on the walker class in the packaged game.
        const FString Asset = UTF8_TO_TCHAR(Name);
        UStaticMesh* Mesh = nullptr;
        if (Weapon && Weapon->Look.bArchivedMesh && Name == Weapon->Look.Mesh)
        {
            // Donor models converted from the client stay in the private local content. A right-side mount takes the
            // client's right-hand housing where one was converted.
            const auto Archived = [](const FString& N) { return FString::Printf(TEXT("/Game/LocalPlaytests/StockWeapons/%s.%s"), *N, *N); };
            if (Fit.RegionForMount(Mount) == ERegion::RightArm || Fit.RegionForMount(Mount) == ERegion::RightTorso)
                Mesh = LoadObject<UStaticMesh>(nullptr, *Archived(Asset + TEXT("_R")), nullptr, LOAD_NoWarn | LOAD_Quiet);
            if (!Mesh) Mesh = LoadObject<UStaticMesh>(nullptr, *Archived(Asset));
        }
        else Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Switchyard/Weapons/%s.%s"), *Asset, *Asset));
        if (const auto Seat = SeatTransform(Chassis, Fit, Mount, Mesh, ItemId)) return {Mesh, *Seat};
    }
    const FName Socket(UTF8_TO_TCHAR(Hardpoints[Mount].Socket));
    return {nullptr, FTransform(Chassis.GetMountBasisCorrection(Socket))};
}

void ARangeWalker::LoadClassicWeaponSounds()
{
    const auto* Defaults = GetDefault<ARangeWalker>();
    ChargeSounds = Defaults->ChargeSounds;
    HoldSounds = Defaults->HoldSounds;
    CancelSounds = Defaults->CancelSounds;
    ClassicFiringSounds.Reset();
    RightClassicFiringSounds.Reset();
    LastRoundSounds = Defaults->LastRoundSounds;
    if (!RangeClassicAudio::IsEnabled()) return;
    const bool bAlternate = RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump;
    const bool bLaserAudition = FParse::Param(FCommandLine::Get(), TEXT("ClassicLaserMix"));
    if (bAlternate) LastRoundSounds.Init(nullptr, FiringSounds.Num());
    ClassicFiringSounds.SetNum(FiringSounds.Num());
    RightClassicFiringSounds.SetNum(RightArmFiringSounds.Num());
    for (const auto& Spec : Weapons)
    {
        const auto& Definition = TimberWolf::WeaponDefinition(Spec.Type);
        if (!bAlternate && !bLaserAudition && Armory::StandardLaserFireSound(Definition.ClientItemId)) continue;
        const int32 Type = static_cast<int32>(Spec.Type);
        if (Spec.Type == EWeapon::AC5 && bAlternate)
        {
            ClassicFiringSounds[Type] = RangeClassicAudio::FindWave(TEXT("AC5Fire"), TEXT("Reactions"));
            RightClassicFiringSounds[Type] = ClassicFiringSounds[Type];
            LastRoundSounds[Type] = RangeClassicAudio::FindWave(TEXT("AC5LastRound"), TEXT("Reactions"));
            continue;
        }
        if (RangeLargePulseStudy::IsPulse(&Definition))
        {
            if (bAlternate || RangeLargePulseStudy::Installed())
            {
                const FString Name(UTF8_TO_TCHAR(Definition.Look.FireSound));
                ClassicFiringSounds[Type] = RangeClassicAudio::FindWave(Name, TEXT("LargePulse2017"));
                RightClassicFiringSounds[Type] = ClassicFiringSounds[Type];
            }
            continue;
        }
        const auto* Alternate = bAlternate ? AlternateBurnVoice(Spec.Type) : nullptr;
        if (Alternate || (Definition.Delivery == Armory::EDelivery::Beam && Definition.Faction == Armory::EFaction::Clan &&
            !(bAlternate && Definition.IsTAG())))
        {
            const auto& Look = Alternate ? *Alternate : Definition.Look;
            ClassicFiringSounds[Type] = RangeClassicAudio::FindWave(UTF8_TO_TCHAR(Look.FireSound), TEXT("ClassicLaserMix"));
            RightClassicFiringSounds[Type] = *Look.PairedFireSound
                ? RangeClassicAudio::FindWave(UTF8_TO_TCHAR(Look.PairedFireSound), TEXT("ClassicLaserMix"))
                : ClassicFiringSounds[Type].Get();
        }
        else
        {
            const TCHAR* Phase = Definition.Delivery == Armory::EDelivery::Missile ? TEXT("Launch") : TEXT("Fire");
            ClassicFiringSounds[Type] = RangeClassicAudio::WeaponWave(Definition, Phase);
            RightClassicFiringSounds[Type] = ClassicFiringSounds[Type];
        }
        if (Definition.Projectile.Charge > 0.)
        {
            ChargeSounds[Type] = RangeClassicAudio::WeaponWave(Definition, TEXT("Charge"), ChargeSounds[Type]);
            HoldSounds[Type] = RangeClassicAudio::WeaponWave(Definition, TEXT("Hold"), HoldSounds[Type]);
            CancelSounds[Type] = RangeClassicAudio::WeaponWave(Definition, TEXT("Fizzle"), CancelSounds[Type]);
        }
    }
}

void ARangeWalker::ToggleClassicLaserLayer()
{
    if (RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump)
    {
        Notice(TEXT("LASERS: DONALD TRUMP"));
        return;
    }
    const bool bEnable = ClassicLaserLayer.GetValueOnGameThread() == 0;
    ClassicLaserLayer.AsVariable()->Set(bEnable ? 1 : 0, ECVF_SetByConsole);
    Notice(bEnable ? TEXT("LASERS: SWITCHYARD + MWO 2017") : TEXT("LASERS: SWITCHYARD"));
    UE_LOG(LogTemp, Display, TEXT("Laser audition | %s"), bEnable ? TEXT("Switchyard + MWO 2017") : TEXT("Switchyard"));
}

USoundWave* ARangeWalker::GetMountFiringSound(int32 Index, EWeapon Weapon, bool bLastRound) const
{
    const int32 Type = static_cast<int32>(Weapon);
    if (bLastRound && LastRoundSounds.IsValidIndex(Type) && LastRoundSounds[Type]) return LastRoundSounds[Type];
    const ERegion Region = Arsenal.GetLoadout().RegionForMount(Index);
    const bool bRight = Region == ERegion::RightArm || Region == ERegion::RightTorso;
    const auto& Classic = bRight ? RightClassicFiringSounds : ClassicFiringSounds;
    const bool bBeam = TimberWolf::WeaponDefinition(Weapon).Delivery == Armory::EDelivery::Beam;
    if (RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump)
        return Classic.IsValidIndex(Type) ? Classic[Type].Get() : nullptr;
    const bool bUseLayer = !bBeam || ClassicLaserLayer.GetValueOnGameThread() != 0;
    if (Classic.IsValidIndex(Type) && Classic[Type] && bUseLayer)
        return Classic[Type];
    return bRight ? RightArmFiringSounds[Type].Get() : FiringSounds[Type].Get();
}

USoundWave* ARangeWalker::GetAMSFiringSound(int32 Index) const
{
    return RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump
        ? GetMountFiringSound(Index, EWeapon::MachineGun) : FiringSounds[static_cast<int32>(EWeapon::MachineGun)].Get();
}

void ARangeWalker::ConfigureMountFiringSound(int32 Index, EWeapon Weapon)
{
    const auto& Definition = TimberWolf::WeaponDefinition(Weapon);
    auto& Emitter = *WeaponEmitters[Index];
    // These one-shots include their release and room tail, which can cross the next trigger.
    Emitter.bCanPlayMultipleInstances = Definition.Delivery != Armory::EDelivery::Beam ||
        (Armory::StandardLaserFireSound(Definition.ClientItemId) && RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Standard);
    Emitter.SetSound(GetMountFiringSound(Index, Weapon));
}

USoundWave* FRangeBurnTakes::Draw(const FRandomStream& Shuffle)
{
    if (Waves.IsEmpty()) return nullptr;
    if (!Waves.IsValidIndex(Next))
    {
        const USoundWave* Previous = Next == Waves.Num() ? Waves.Last().Get() : nullptr;
        for (int32 End = Waves.Num() - 1; End > 0; --End)
            Waves.Swap(End, Shuffle.RandRange(0, End));
        if (Waves.Num() > 1 && Waves[0] == Previous)
            Waves.Swap(0, Shuffle.RandRange(1, Waves.Num() - 1));
        Next = 0;
    }
    return Waves[Next++];
}

void ARangeWalker::RefreshBurnTakes()
{
    AlternateBurnTakes.Reset();
    if (RangeClassicAudio::ActiveTrack() != RangeClassicAudio::ETrack::Trump) return;
    AlternateBurnTakes.SetNum(WeaponEmitters.Num());
    BurnShuffle.Initialize(static_cast<int32>(FPlatformTime::Cycles() ^ GetUniqueID()));
    for (int32 Index = 0; Index < AlternateBurnTakes.Num(); ++Index)
    {
        const auto Weapon = Arsenal.MountedWeapon(Index);
        const auto* Look = Weapon ? AlternateBurnVoice(*Weapon) : nullptr;
        if (!Look) continue;
        const ERegion Region = Arsenal.GetLoadout().RegionForMount(Index);
        const bool bRight = Region == ERegion::RightArm || Region == ERegion::RightTorso;
        const FString Stem = UTF8_TO_TCHAR(bRight ? Look->PairedFireSound : Look->FireSound);
        for (const TCHAR* Suffix : {TEXT(""), TEXT("_02"), TEXT("_03"), TEXT("_04")})
            if (auto* Wave = RangeClassicAudio::FindWave(Stem + Suffix, TEXT("ClassicLaserMix")))
                AlternateBurnTakes[Index].Waves.Add(Wave);
    }
}

USoundWave* ARangeWalker::StartBurnSound(int32 Index, EWeapon Weapon)
{
    // Only a new trigger pull draws a take. Reticle motion and subsequent damage ticks share the same voice.
    if (AlternateBurnTakes.IsValidIndex(Index))
        if (auto* Wave = AlternateBurnTakes[Index].Draw(BurnShuffle)) return Wave;
    return GetMountFiringSound(Index, Weapon);
}

void ARangeWalker::RefreshFittedWeapons()
{
    PreviousProjectilePose.Frame = MAX_uint64;
    RefreshBurnTakes();
    const auto& Fit = Arsenal.GetLoadout();
    ChassisMesh->SetMountLayout(Fit);
    ResetWeaponTravel();
    DropMissileLock();
    for (int32 Index = 0; Index < MuzzleSockets.Num(); ++Index)
    {
        const auto Weapon = Arsenal.MountedWeapon(Index);
        auto& Emitter = *WeaponEmitters[Index];
        auto& Model = *FittedModels[Index];
        const FName Station = Fit.IsActive(Index) ? RangeStockPort::FittedSocket(Fit, Index) : NAME_None;
        MuzzleSockets[Index] = Station;
        if (Model.GetAttachParent() == ChassisMesh && Model.GetAttachSocketName() != Station)
            Model.AttachToComponent(ChassisMesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale, Station);
        if (Fit.IsDragonSlayer() || Fit.UsesStockPorts())
            Emitter.AttachToComponent(ChassisMesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale, Station);
        else
            Emitter.AttachToComponent(&Model, FAttachmentTransformRules::SnapToTargetNotIncludingScale, RangeWeaponArt::Exit);
        const bool bAMS = Armory::SameId(Fit.ItemIdAt(Index), "AMS");
        const auto Fitted = RangeWeaponArt::ResolveFittedModel(*ChassisMesh, Fit, Index);
        if (Model.GetStaticMesh() != Fitted.Mesh) ImpactFX->ClearSurface(&Model);
        Model.SetStaticMesh(Fitted.Mesh);
        Model.SetRelativeTransform(Fitted.Seat);
        Model.SetVisibility(Fitted.Mesh != nullptr);
        MissileMouths[Index].Reset();
        if (!Weapon)
        {
            Emitter.SetSound(bAMS ? GetAMSFiringSound(Index) : nullptr);
            Emitter.SetVolumeMultiplier(.32f);
            Emitter.bCanPlayMultipleInstances = bAMS;
            WeaponNames[Index].Reset();
            continue;
        }
        const auto& Definition = TimberWolf::WeaponDefinition(*Weapon);
        if (Definition.Delivery == Armory::EDelivery::Missile)
        {
            // A rack can fire more missiles than it has visible tubes. Resolve its actual
            // geometry once per refit, including rack swaps on an existing station.
            const USceneComponent& RackComponent = Fitted.Mesh
                ? static_cast<const USceneComponent&>(Model) : static_cast<const USceneComponent&>(*ChassisMesh);
            for (int32 Tube = 0; ; ++Tube)
            {
                FName Mouth;
                if (Fitted.Mesh) Mouth = FName(*FString::Printf(TEXT("Tube_%02d"), Tube));
                else if (Fit.IsDragonSlayer()) Mouth = FName(*FString::Printf(TEXT("VTR_Tube%s%02d"), Index == 7 ? TEXT("B") : TEXT(""), Tube + 1));
                else Mouth = RangeStockPort::Tube(Index, Tube);
                if (!RackComponent.DoesSocketExist(Mouth)) break;
                MissileMouths[Index].Add(Mouth);
            }
        }
        const bool bBeam = Definition.Delivery == Armory::EDelivery::Beam;
        const bool bStandardCannon = (*Weapon == EWeapon::AC5 || *Weapon == EWeapon::AC10 || *Weapon == EWeapon::AC20) &&
            RangeClassicAudio::ActiveTrack() != RangeClassicAudio::ETrack::Trump;
        WeaponNames[Index] = UTF8_TO_TCHAR(Definition.Name);
        Emitter.SetVolumeMultiplier(bBeam ? .42f : (bStandardCannon ? .85f : .38f));
        Emitter.SetPitchMultiplier(*Weapon == EWeapon::ISMediumPulse
            ? .6f / FMath::Max(.01f, static_cast<float>(Weapons[static_cast<int32>(*Weapon)].Burn))
            : (bStandardCannon && Index == 3 ? .965f : 1.f));
        ConfigureMountFiringSound(Index, *Weapon);
        if (RangeLargePulseStudy::IsPulse(&Definition))
        {
            WeaponBeams[Index]->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Game/LocalPlaytests/LargePulse2017/SM_OctoberBeam.SM_OctoberBeam")));
            WeaponBeams[Index]->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr, Definition.ClientItemId == 1010
                ? TEXT("/Game/LocalPlaytests/LargePulse2017/M_LPLBeamIS.M_LPLBeamIS")
                : TEXT("/Game/LocalPlaytests/LargePulse2017/M_LPLBeamClan.M_LPLBeamClan")));
        }
        else if (bBeam)
        {
            if (WeaponBeams[Index]->GetStaticMesh() && WeaponBeams[Index]->GetStaticMesh()->GetFName()==TEXT("SM_OctoberBeam"))
            {
                WeaponBeams[Index]->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cylinder.Cylinder")));
                WeaponBeams[Index]->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Switchyard/Effects/M_BeamCore.M_BeamCore")));
            }
            TintCore(*WeaponBeams[Index], GlowColor(*Weapon) + FLinearColor(.45f, .45f, .45f), 3.5f);
        }
    }
    TintCore(*TracerCores, GlowColor(EWeapon::MachineGun), 3.f);
    if (!Arsenal.MountedWeapon(GroupCursorMount))
    {
        GroupCursorMount = INDEX_NONE;
        MoveGroupCursor(1, 0);
    }
}

bool ARangeWalker::GetActiveBeamSegment(int32 Mount, FVector& Start, FVector& End) const
{
    if (!WeaponBeams.IsValidIndex(Mount)) return false;
    const auto* Beam = WeaponBeams[Mount].Get();
    if (!Beam || !Beam->IsVisible() || !Beam->GetStaticMesh()) return false;
    const auto Bounds = Beam->GetStaticMesh()->GetBounds();
    const FVector Half = FVector::UpVector * Bounds.BoxExtent.Z;
    Start = Beam->GetComponentTransform().TransformPosition(Bounds.Origin - Half);
    End = Beam->GetComponentTransform().TransformPosition(Bounds.Origin + Half);
    return true;
}

void ARangeWalker::ResetWeaponTravel()
{
    HeldFireSlots = 0;
    LastShot = {};
    LastArmConfirmation = LastTorsoConfirmation = HitFeedbackTimerStart = -100.;
    LaserContacts = {};
    TubeIndexes.fill(0);
    Dispersion = {};
    Missiles.Reset();
    if (!Bolts.IsEmpty())
        if (const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>())
            if (auto* Battle = Range->GetCanyonBattle())
                for (const auto& Bolt : Bolts) Battle->RecordClearedBolt(*this, Bolt.CanyonAccuracyCohort);
    Bolts.Reset();
    CompletedWeaponTrails.Reset();
    MuzzleBlasts.Reset();
    if (MuzzleFlashLight)
    {
        MuzzleFlashLight->SetIntensity(0.f);
        MuzzleFlashLight->SetVisibility(false);
    }
    MissileWakes.Reset();
    Tracers.Reset();
    for (auto* Mesh : {MissileCasings.Get(), MissileNoses.Get(), MissileFins.Get(), TracerCores.Get(), FlightSprites.Get()})
        Mesh->ClearInstances();
    for (UStaticMeshComponent* Beam : WeaponBeams) if (Beam) Beam->SetVisibility(false);
    for (UAudioComponent* Emitter : WeaponEmitters)
        if (Emitter && Emitter->IsPlaying()) Emitter->Stop();
}

void ARangeWalker::LaunchMissile(const ARangeGameMode& Range, int32 Index,
    const FRangeContact& SightContact, const FVector& SightAxis, double Delay)
{
    auto& Shot = Missiles.AddDefaulted_GetRef();
    Shot.Hardpoint = Index;
    const int32 Tube = TubeIndexes[Index];
    const auto Weapon = *Arsenal.MountedWeapon(Index);
    const auto& Rack = TimberWolf::WeaponDefinition(Weapon).Missile;
    const auto& Mouths = MissileMouths[Index];
    if (Mouths.IsValidIndex(Tube))
    {
        TubeIndexes[Index] = (Tube + 1) % Mouths.Num();
        Shot.Start = FittedModels[Index]->GetStaticMesh()
            ? FittedModels[Index]->GetSocketLocation(Mouths[Tube])
            : ChassisMesh->GetSocketLocation(Mouths[Tube]);
    }
    else
    {
        // Some donor mounts expose only a single measured firing helper.
        Shot.Start = GetMuzzleLocation(Index);
    }
    Shot.Position = Shot.LastWakePoint = Shot.Start;
    Shot.Tube = Tube;
    if (RangeMissileLaunchAudit::ObservedPilot == this)
        RangeMissileLaunchAudit::Departures.Add({Index, Tube, Shot.Start});
    Shot.NextWakeDistance = WakeSpacing;
    Shot.LaunchDelay = Delay;
    const FVector Aim = SightContact.DirectionFrom(Shot.Start, SightAxis);
    Shot.Direction = Shot.LaunchDirection = Aim;
    Shot.bGuided = Rack.bGuided && GetSelectedContact() && LockFraction >= 1.f && CanUseSensors();
    if (Shot.bGuided) Shot.Recipient = GetSelectedContact();
    Shot.bLaunchedGuided = Shot.bGuided;
    if (const auto* Duel = Cast<ARangeDuelWalker>(this); Duel && HasAuthority())
    {
        Shot.ReleaseCommand = Duel->AcceptedCommand();
        Shot.ReleaseView = Duel->AcceptedView();
        RangeDuelTrace::MissileLaunch(*Duel,Shot,SightContact.Walker);
    }
    const double MaxRange = Weapons[static_cast<int32>(Weapon)].MaxMeters * 100.;
    const auto Sample = Dispersion.Next(Index);
    if (Rack.bNeedsLock)
    {
        const int32 RegionIndex = FMath::Min(int32(Sample.U * TimberWolf::StreakRegions.size()), int32(TimberWolf::StreakRegions.size()) - 1);
        Shot.GuideRegion = TimberWolf::StreakRegions[RegionIndex];
    }
    const FVector Center = Shot.bGuided ? Shot.Recipient->GetRegionCenter(Shot.GuideRegion) : Shot.Start + Aim * MaxRange;
    bool Direct = true;
    if (Shot.bGuided)
    {
        Direct = Range.TraceRange(GetSightOrigin(), Center, this).HasClearSightTo(Shot.Recipient.Get());
    }
    Shot.MetersPerSecond = Rack.MetersPerSecond * (Direct ? Rack.DirectSpeedScale : 1.);
    const auto* Marked = Shot.Recipient.Get();
    const double Now = GetWorld()->GetTimeSeconds();
    const bool Designated = SharesDesignation(Marked) && (Marked->NarcExpires > Now || Marked->TagExpires > Now);
    const double Spread = (Direct ? Rack.DirectSpreadDegrees : Rack.SpreadDegrees) * (Designated ? .75 : 1.);
    // A uniform sample within the installed fixed-diameter dispersion disk, in metres.
    const double Radius = FMath::Sqrt(Sample.U) * .5 * Spread * 100.;
    const double Angle = Sample.V * 2. * UE_PI;
    const FVector LocalOffset(0., FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius);
    const FVector ToCenter = Center - Shot.Start;
    Shot.TargetOffset = ToCenter.Rotation().RotateVector(LocalOffset);
    if (Shot.bGuided && Rack.bNeedsLock)
        Shot.Direction = (Center - Shot.Start).GetSafeNormal(UE_SMALL_NUMBER, Aim);
    else if (Shot.bGuided)
        Shot.ArcHeight = FMath::Clamp(ToCenter.Size() * (Direct ? .08 : .32), 90., Direct ? 1600. : 18500.);
    else
        Shot.Direction = (Aim + Shot.TargetOffset / 2500.).GetSafeNormal(UE_SMALL_NUMBER, Aim);
}

void ARangeWalker::UpdateBolts(const ARangeGameMode& Range, float Seconds)
{
    for (int32 I = Bolts.Num() - 1; I >= 0; --I)
    {
        auto& Bolt = Bolts[I];
        const auto Weapon = *Arsenal.MountedWeapon(Bolt.Mount);
        const auto& Spec = Weapons[static_cast<int32>(Weapon)];
        const double Reach = Spec.MaxMeters * 100.;
        const auto& Definition = TimberWolf::WeaponDefinition(Weapon);
        const auto& Round = Definition.Projectile;
        const double SpeedCm = Round.MetersPerSecond * 100.;
        const double Delay = FMath::Min(Bolt.LaunchDelay, double(Seconds));
        Bolt.LaunchDelay -= Delay;
        const double Catchup = Bolt.NetworkCatchup;
        Bolt.NetworkCatchup = 0.;
        const double From = Bolt.Travel;
        const double Until = FMath::Min(Reach, From + SpeedCm * (Seconds - Delay + Catchup));
        if (Until <= From || Seconds <= 0.f) continue;
        const FVector Muzzle = Bolt.Position - RangeBoltFlight::Offset(Round, Bolt.Direction, From);
        const auto FrameTime = [&](double Travel) { return (Delay - Catchup + (Travel - From) / SpeedCm) / Seconds; };
        auto Hit = RangeBoltFlight::Sweep(Round, Muzzle, Bolt.Direction, From, Until, Bolt.Travel,
            [&](const FVector& Start, const FVector& End, double A, double B)
            {
                return Range.TraceBolt(Start, End, this, {FrameTime(A), FrameTime(B)});
            });
        Hit.ReleaseCommand = Bolt.ReleaseCommand;
        Hit.ReleaseView = Bolt.ReleaseView;
        if (Bolt.ReleaseCommand) Hit.ReleaseMuzzle = Muzzle;
        Bolt.Position = Hit.Point;
        if (Hit.HasSurface() || Bolt.Travel + .01 >= Reach)
        {
            if (auto* Battle = Range.GetCanyonBattle())
                Battle->RecordBoltResolution(*this, Bolt.CanyonAccuracyCohort, Hit, Bolt.Travel, Bolt.CanyonIntentDistanceCm);
            const double TrailCap = Definition.IsPPC() ? 1900. : (Round.Charge > 0. ? 3600. : 2600.);
            const double Length = FMath::Min(Bolt.Travel, TrailCap);
            if (Length > UE_KINDA_SMALL_NUMBER)
                CompletedWeaponTrails.Add({Muzzle + RangeBoltFlight::Offset(Round, Bolt.Direction, Bolt.Travel - Length), Bolt.Position, Weapon, Arsenal.Time});
            RecordImpact(Hit, Bolt.Mount, static_cast<float>(Spec.Damage * TimberWolf::DamageFraction(Spec, Bolt.Travel * .01)),
                FrameTime(Bolt.Travel));
            if (Weapon == EWeapon::PPC && Bolt.Travel * .01 < Spec.MinFullDamageMeters && Hit.Walker &&
                !Hit.bProtected && IsPlayerControlled() && IsLocallyControlled() && Range.GetHostiles().Contains(Hit.Walker))
            {
                const auto& Victim = Hit.Walker->GetDamageModel();
                if (!Victim.IsMechDestroyed() && !Victim.IsDisabled(Hit.Region))
                    RangeClassicAudio::PlayReaction(this, TEXT("PPCTooClose"));
            }
            Bolts.RemoveAtSwap(I, 1, EAllowShrinking::No);
        }
    }
}

void ARangeWalker::UpdateMissiles(const ARangeGameMode& Range, float Seconds)
{
    for (int32 Index = MissileWakes.Num() - 1; Index >= 0; --Index)
    {
        auto& Wake = MissileWakes[Index];
        Wake.Age += Seconds;
        if (Wake.Age >= WakeLife) MissileWakes.RemoveAtSwap(Index, 1, EAllowShrinking::No);
    }
    const auto* Target = GetSelectedContact();
    auto* Pilot = Missiles.IsEmpty() ? nullptr : Cast<ARangeWalker>(UGameplayStatics::GetPlayerPawn(this, 0));
    for (int32 Index = Missiles.Num() - 1; Index >= 0; --Index)
    {
        auto& Shot = Missiles[Index];
        const auto& Spec = Weapons[static_cast<int32>(*Arsenal.MountedWeapon(Shot.Hardpoint))];
        const double RangeCm = Spec.MaxMeters * 100.;
        if (!Target || Target != Shot.Recipient.Get() || LockFraction < 1.f || !CanUseSensors()) Shot.bGuided = false;
        const double SpeedCm = Shot.MetersPerSecond * 100.;
        double Left = Seconds - Shot.LaunchDelay;
        Shot.LaunchDelay = 0.;
        while (Left > 1.e-8)
        {
            const double Step = FMath::Min(Left, 1. / 120.);
            double Travel = SpeedCm * Step;
            if (Shot.bGuided)
            {
                // Steer toward a point on the live lofted path. The missile travels from its
                // actual last position at stock speed even when the recipient changes position.
                const FVector Center = Target->GetRegionCenter(Shot.GuideRegion);
                const FVector FromStart = Center - Shot.Start;
                const double Span = FMath::Max(1., FromStart.Size());
                const FVector Axis = FromStart / Span;
                const double Ahead = FVector::DotProduct(Center + Shot.TargetOffset - Shot.Position, Axis);
                if (Ahead > 0.)
                {
                    const double T = FMath::Clamp((Span - Ahead + 650.) / Span, 0., 1.);
                    const FVector Guide = Shot.Start + FromStart * T + Shot.TargetOffset * FMath::Min(1., T * Span / 2500.)
                        + FVector::UpVector * (4. * Shot.ArcHeight * T * (1. - T));
                    const FVector ToGuide = Guide - Shot.Position;
                    Shot.Direction = ToGuide.GetSafeNormal(UE_SMALL_NUMBER, Shot.Direction);
                    // Crossing the guidance point ends steering, never flight. A missile that
                    // threads a gap can still hit a leg, another mech, or the ground beyond.
                    if (T >= 1. && ToGuide.SizeSquared() <= Travel * Travel) Shot.bGuided = false;
                }
                else Shot.bGuided = false;
            }
            else if (!Shot.bLaunchedGuided && Shot.Distance >= 2500.)
                Shot.Direction = Shot.LaunchDirection;

            const FVector FromMuzzle = Shot.Position - Shot.Start;
            const bool AtRange = (FromMuzzle + Shot.Direction * Travel).SizeSquared() >= RangeCm * RangeCm;
            if (AtRange)
            {
                // Clip the segment at the exact launch-range sphere before it can hit anything.
                const double Along = FVector::DotProduct(FromMuzzle, Shot.Direction);
                Travel = FMath::Max(0., FMath::Sqrt(FMath::Max(0., Along * Along + RangeCm * RangeCm - FromMuzzle.SizeSquared())) - Along);
            }
            const FVector End = Shot.Position + Shot.Direction * Travel;
            const auto Impact = IsA<ARangeDuelWalker>() ? Range.TraceBolt(Shot.Position,End,this,
                FVector2D((Seconds-Left)/Seconds,(Seconds-Left+Step)/Seconds)) : Range.TraceRange(Shot.Position,End,this,Pilot);
            if (!Impact.bWorld)
            {
                // An incoming guided round can be defended throughout its approach. A dumb-fired round
                // identifies its victim on the last clear segment, before it reaches the armor.
                auto* Defender = Impact.Walker ? Impact.Walker : Shot.Recipient.Get();
                if (Defender && Defender != this &&
                    (Impact.Walker || FVector::DotProduct(Shot.Direction,
                        Defender->GetRegionCenter(ERegion::Hull) - Shot.Position) > 0.) &&
                    Defender->TryInterceptMissile(Impact.Walker ? Shot.Position : Impact.Point))
                {
                    Missiles.RemoveAtSwap(Index, 1, EAllowShrinking::No);
                    break;
                }
            }
            const double Traveled = FVector::Distance(Shot.Position, Impact.Point);
            const double NewDistance = Shot.Distance + Traveled;
            while (Shot.NextWakeDistance <= NewDistance)
            {
                const double WithinStep = Shot.NextWakeDistance - Shot.Distance;
                const FVector Sample = Shot.Position + Shot.Direction * WithinStep;
                const double Age = Left - WithinStep / SpeedCm;
                if (Age < WakeLife)
                    MissileWakes.Add({Shot.LastWakePoint, Sample, FMath::Max(0., Age),
                        static_cast<float>(FMath::Fmod(Shot.NextWakeDistance / WakeSpacing * .137 + Shot.Hardpoint * .23, 1.))});
                Shot.LastWakePoint = Sample;
                Shot.NextWakeDistance += WakeSpacing;
            }
            Shot.Distance = NewDistance;
            Shot.Position = Impact.Point;
            if (Impact.Walker || Impact.bWorld || AtRange)
            {
                const double Meters = FVector::Distance(Shot.Start, Impact.Point) * .01;
                const double Amount = Spec.Damage * TimberWolf::DamageFraction(Spec, Meters);
                // Duel diagnostics ride on the contact's own origin fields; the replicated impact is unchanged.
                FRangeContact Arrival = Impact;
                Arrival.MissileTube = Shot.Tube;
                Arrival.MissileCommand = Shot.ReleaseCommand;
                Arrival.MissileView = Shot.ReleaseView;
                if (Shot.ReleaseCommand) Arrival.MissileMuzzle = Shot.Start;
                Arrival.MissileJoint = Shot.ReleaseJoint;
                Arrival.MissileJointPilot = Shot.ReleaseJointPilot;
                Arrival.bMissileJoint = Shot.bReleaseJoint;
                if (const auto* Duel = Cast<ARangeDuelWalker>(this); Duel && HasAuthority()) RangeDuelTrace::MissileArrival(*Duel, Shot, Arrival);
                RecordImpact(Arrival, Shot.Hardpoint, static_cast<float>(Amount));
                Missiles.RemoveAtSwap(Index, 1, EAllowShrinking::No);
                break;
            }
            Left -= Step;
        }
    }
}

void ARangeWalker::UpdateWeaponVisuals(float Seconds)
{
    const auto* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0);
    FFlightSpriteBatch Sprites;
    Sprites.Eye = Camera ? Camera->GetCameraLocation() : GetSightOrigin();
    TArray<FTransform> Casings, Noses, Fins, Rounds;
    Casings.Reserve(Missiles.Num());
    Noses.Reserve(Missiles.Num());
    Fins.Reserve(Missiles.Num() * 2);
    Rounds.Reserve(Tracers.Num());
    Sprites.Transforms.Reserve(MissileWakes.Num() + Missiles.Num() * 3 + Tracers.Num() + WeaponBeams.Num());
    Sprites.Data.Reserve(Sprites.Transforms.Max() * 6);
    // Beam glow keeps its on-screen width through zoom.
    const double GlowSlope = BeamGlowSlope * FMath::Tan(FMath::DegreesToRadians((Camera ? Camera->GetFOVAngle() : 90.f) * .5f));
    for (int32 Index = 0; Index < WeaponBeams.Num(); ++Index)
    {
        FVector Start, End;
        if (!GetActiveBeamSegment(Index, Start, End)) continue;
        const auto& CoreMesh = *WeaponBeams[Index];
        const float Diameter = static_cast<float>(2. * CoreMesh.GetStaticMesh()->GetBounds().BoxExtent.X * CoreMesh.GetComponentScale().X);
        const auto Weapon = Arsenal.MountedWeapon(Index);
        if (Weapon)
        {
            const FLinearColor Glow = GlowColor(*Weapon);
            const auto& Spec = Weapons[static_cast<int32>(*Weapon)];
            const bool bISPulse = *Weapon == EWeapon::ISMediumPulse;
            const float Beat = bISPulse ? RangeWeaponArt::ISPulseEnvelope(Spec.Burn - Arsenal.Cycles[Index].BurnLeft, Spec.Burn) : 1.f;
            const float Light = bISPulse ? .045f + .955f * Beat : 1.f;
            auto& Core = *WeaponBeams[Index];
            Core.SetCustomPrimitiveDataFloat(0, static_cast<float>(.01 * FVector::Distance(Start, End)));
            Core.SetCustomPrimitiveDataFloat(1, static_cast<float>(Spec.OptimalMeters));
            Core.SetCustomPrimitiveDataFloat(2, static_cast<float>(Spec.MaxMeters));
            Core.SetCustomPrimitiveDataFloat(3, Light);
            Sprites.Beam(Start, End, Diameter * 5.2, GlowSlope * (.5f + .5f * Beat), Glow, .70f * Light, Spec.OptimalMeters, Spec.MaxMeters);
            Sprites.Glow(Start, Diameter * 5.5, Glow, .78f * Light);
        }
    }
    for (const auto& Bolt : Bolts)
    {
        const auto Weapon = *Arsenal.MountedWeapon(Bolt.Mount);
        const auto& Definition = TimberWolf::WeaponDefinition(Weapon);
        const FVector FlightAxis = RangeBoltFlight::DirectionAt(Definition.Projectile, Bolt.Direction, Bolt.Travel);
        const bool bPlasma = Definition.IsPPC();
        const bool bSlug = Definition.Projectile.Charge > 0.;
        const double Width = Definition.Look.WidthCm;
        const double Distance = FVector::Distance(Sprites.Eye, Bolt.Position);
        const double Diameter = FMath::Max(Width * (bPlasma ? 7. : bSlug ? 4. : 5.2), GlowSlope * (bPlasma || bSlug ? 1. : .94) * Distance);
        const double Length = FMath::Min(Bolt.Travel, bPlasma ? 1900. : bSlug ? 3600. : 3100.);
        const FVector Back = Bolt.Position - FlightAxis * Length;
        if (bPlasma)
        {
            const FVector HaloCenter = Bolt.Position - FlightAxis * FMath::Min(.42 * Diameter, .5 * Length);
            Sprites.Along(Back, HaloCenter, Diameter * .82, FLinearColor(.12f, .68f, 4.6f), .83f, 1.f);
            Sprites.Glow(HaloCenter, Diameter * 2.3, FLinearColor(.22f, 2.3f, 6.6f), .96f, 3.f, static_cast<float>(Bolt.Travel * .00054));
            Sprites.Glow(HaloCenter, Diameter * .85, FLinearColor(5.2f, 8.f, 11.f), 1.f);
        }
        else if (bSlug)
        {
            const double BodyLength = FMath::Min(Length, FMath::Max(160., Diameter * 1.8));
            if (BodyLength > 0.) Casings.Add(AxialSegment(Bolt.Position, FlightAxis, BodyLength, Diameter * .40));
            Sprites.Along(Back, Bolt.Position, Diameter * .48, FLinearColor(.16f, 1.2f, 2.1f), .82f, 1.f);
            const FVector Base = Bolt.Position - FlightAxis * BodyLength;
            Sprites.Glow(Base, Diameter * 1.65, FLinearColor(.72f, 2.1f, 3.1f), .81f, 4.f);
            Sprites.Glow(Bolt.Position, Diameter * .65, FLinearColor(7.f, 6.8f, 4.f), .98f);
        }
        else
        {
            const double BodyLength = FMath::Min(Length, FMath::Max(155., Diameter * 1.55));
            const double ShellLength = FMath::Min(Length, 85.);
            const double HotLength = FMath::Min(Length, FMath::Max(520., Length * .52));
            if (ShellLength > 10.)
            {
                Casings.Add(AxialSegment(Bolt.Position, FlightAxis, ShellLength, FMath::Min(Width * 1.1, Diameter * .16)));
                Rounds.Add(AxialSegment(Bolt.Position - FlightAxis * (.5 * ShellLength), FlightAxis,
                    FMath::Min(Length, BodyLength * 2.1), FMath::Clamp(Diameter * .28, 7.5, 26.)));
            }
            const FVector TracerBase = Bolt.Position - FlightAxis * FMath::Min(Length, ShellLength + 12.);
            Sprites.Along(Back, TracerBase, Diameter * .78, GlowColor(Weapon), .90f, 1.f);
            Sprites.Along(Bolt.Position - FlightAxis * HotLength, TracerBase, Diameter * .42,
                FLinearColor(9.2f, 5.6f, 1.9f), .98f, 1.f);
            Sprites.Glow(TracerBase, Diameter * 1.35, FLinearColor(5.6f, 2.2f, .40f), .80f, 0.f);
            Sprites.Glow(TracerBase, Diameter * .88, FLinearColor(12.f, 7.6f, 2.7f), .99f, 0.f);
        }
    }
    constexpr double MuzzleBlastSeconds = .115;
    const double WorldNow = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.;
    MuzzleBlasts.RemoveAllSwap([WorldNow, MuzzleBlastSeconds](const FMuzzleBlast& B)
        { return WorldNow - B.StartTime >= MuzzleBlastSeconds || WorldNow < B.StartTime - .05; }, EAllowShrinking::No);
    float FlashLightPower = 0.f;
    FVector FlashLightOrigin = FVector::ZeroVector;
    FLinearColor FlashLightColor(1.f, .56f, .18f);
    for (const auto& Blast : MuzzleBlasts)
    {
        if (!MuzzleSockets.IsValidIndex(Blast.Mount)) continue;
        const float T = FMath::Clamp(static_cast<float>((WorldNow - Blast.StartTime) / MuzzleBlastSeconds), 0.f, 1.f);
        const float Envelope = FMath::Square(1.f - T);
        const float WashFade = (1.f - T) * (1.f - .45f * T);
        const FVector Muzzle = GetMuzzleLocation(Blast.Mount);
        const FVector Dir = Blast.Direction.GetSafeNormal(UE_SMALL_NUMBER, GetActorForwardVector());
        const FVector Side = FVector::CrossProduct(FVector::UpVector, Dir).GetSafeNormal(UE_SMALL_NUMBER, GetActorRightVector());
        const FVector Up = FVector::CrossProduct(Dir, Side).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
        const double Twist = (Blast.Seed - .5) * 1.1;
        if (TimberWolf::WeaponDefinition(Blast.Weapon).IsPPC())
        {
            // The coils discharge as the bolt leaves: a blue-white core, a crackling corona and an expanding shock ring at the
            // mouth, a short lance of plasma along the bore, and arc tongues that jump about the barrel.
            Sprites.Along(Muzzle - Dir * 20., Muzzle + Dir * FMath::Lerp(760., 1500., T), FMath::Lerp(95., 55., T),
                FLinearColor(.5f, 3.2f, 10.f), .92f * Envelope, 1.f, Blast.Seed);
            Sprites.Glow(Muzzle + Dir * 120., FMath::Lerp(430., 800., T), FLinearColor(.25f, 2.3f, 7.8f), .9f * WashFade, 3.f, Blast.Seed);
            Sprites.Glow(Muzzle + Dir * 170., FMath::Lerp(300., 1000., T), FLinearColor(.3f, 1.7f, 6.f), .6f * Envelope, 4.f, Blast.Seed);
            Sprites.Glow(Muzzle + Dir * 45., FMath::Lerp(330., 170., T), FLinearColor(6.f, 9.5f, 14.f), .98f * Envelope, 0.f, Blast.Seed);
            for (int32 Arc = 0; Arc < 5; ++Arc)
            {
                const double Phase = Blast.Seed * 17.3 + Arc * 1.91 + T * (31. + Arc * 7.);
                const double Roll = Twist * 3. + Arc * 1.26 + 2.1 * FMath::Sin(Phase);
                const FVector Splay = (Dir * (.55 + .25 * FMath::Cos(Phase * 1.3)) + Up * (.8 * FMath::Sin(Roll)) + Side * (.8 * FMath::Cos(Roll))).GetSafeNormal();
                const double Reach = (150. + 190. * FMath::Frac(Phase * .37)) * (1. - .4 * T);
                Sprites.Along(Muzzle + Dir * 50., Muzzle + Dir * 50. + Splay * Reach, 24. + 16. * FMath::Frac(Phase * .61),
                    FLinearColor(1.6f, 5.6f, 11.f), .9f * Envelope, 1.f, Blast.Seed + Arc * .23f);
            }
            const float BoltLight = 26.f * FMath::Exp(-T * 3.4f);
            if (BoltLight > FlashLightPower)
            {
                FlashLightPower = BoltLight;
                FlashLightColor = FLinearColor(.32f, .62f, 1.f);
                FlashLightOrigin = Muzzle + Dir * 260. + Up * 120.;
            }
            continue;
        }
        // 5-inch propellant lance, turbulent burning gas cloud and jagged star tongues extending 9-12 m ahead of the
        // bore so the blast clears the Victor's lower-right console sill as well as reading cleanly on exterior mounts.
        const FVector JetTip = Muzzle + Dir * FMath::Lerp(960., 1260., T) + Up * (34. + 56. * T);
        const FVector CoreTip = Muzzle + Dir * FMath::Lerp(760., 920., T) + Up * 26.;
        Sprites.Along(Muzzle - Dir * 35., JetTip, FMath::Lerp(310., 410., T),
            FLinearColor(7.8f, 2.45f, .32f), .90f * WashFade, 1.f, Blast.Seed);
        Sprites.Along(Muzzle + Dir * 60., CoreTip, FMath::Lerp(155., 100., T),
            FLinearColor(13.f, 8.5f, 3.0f), .98f * Envelope, 1.f, Blast.Seed);
        const FVector BrakeBase = Muzzle + Dir * 75.;
        for (const double Hand : {-1., 1.})
        {
            const FVector VentDir = (Side * Hand * .82 + Up * (Hand > 0. ? .48 : .32) + Dir * .44).GetSafeNormal();
            Sprites.Along(BrakeBase, BrakeBase + VentDir * FMath::Lerp(260., 380., T),
                FMath::Lerp(115., 150., T), FLinearColor(7.6f, 2.5f, .34f), .84f * Envelope, 1.f, Blast.Seed + .31f);
        }
        const FVector PlumeHub = Muzzle + Dir * FMath::Lerp(470., 680., T) + Up * (28. + 24. * T);
        for (int32 Spike = 0; Spike < 3; ++Spike)
        {
            const double Angle = Twist + (-.72 + .72 * Spike);
            const FVector Splay = (Dir * .62 + Up * (.58 + .18 * FMath::Cos(Angle * 2.3)) + Side * (.68 * FMath::Sin(Angle))).GetSafeNormal();
            const double Reach = FMath::Lerp(260., 390., T) * (Spike == 1 ? 1.18 : .94);
            Sprites.Along(PlumeHub - Splay * 95., PlumeHub + Splay * Reach, FMath::Lerp(130., 95., T),
                Spike == 1 ? FLinearColor(11.5f, 6.8f, 2.0f) : FLinearColor(8.4f, 3.1f, .44f),
                .88f * Envelope, 1.f, Blast.Seed + Spike * .19f);
        }
        Sprites.Glow(Muzzle + Dir * FMath::Lerp(560., 980., T) + Up * (38. + 58. * T), FMath::Lerp(330., 560., T),
            FLinearColor(5.8f, 1.95f, .30f), .76f * WashFade, 2.f, Blast.Seed);
        Sprites.Glow(Muzzle + Dir * FMath::Lerp(470., 670., T) + Up * 32., FMath::Lerp(255., 150., T),
            FLinearColor(12.5f, 8.0f, 2.7f), .95f * Envelope, 0.f, Blast.Seed);
        const float LightHere = 34.f * FMath::Exp(-T * 3.4f);
        if (LightHere > FlashLightPower)
        {
            FlashLightPower = LightHere;
            FlashLightColor = FLinearColor(1.f, .56f, .18f);
            FlashLightOrigin = Muzzle + Dir * 320. + Up * 160.;
        }
    }
    if (MuzzleFlashLight)
    {
        if (FlashLightPower > .15f)
        {
            MuzzleFlashLight->SetLightColor(FlashLightColor);
            MuzzleFlashLight->SetWorldLocation(FlashLightOrigin);
            MuzzleFlashLight->SetIntensity(FlashLightPower);
            MuzzleFlashLight->SetVisibility(true);
        }
        else if (MuzzleFlashLight->IsVisible())
        {
            MuzzleFlashLight->SetIntensity(0.f);
            MuzzleFlashLight->SetVisibility(false);
        }
    }
    CompletedWeaponTrails.RemoveAllSwap([this](const FCompletedWeaponTrail& Trail)
        { return Arsenal.Time - Trail.EndTime >= FlightAfterimageSeconds; }, EAllowShrinking::No);
    for (const auto& Trail : CompletedWeaponTrails)
    {
        const float Fade = static_cast<float>(1. - (Arsenal.Time - Trail.EndTime) / FlightAfterimageSeconds);
        const auto& TrailDef = TimberWolf::WeaponDefinition(Trail.Weapon);
        const bool bPlasma = TrailDef.IsPPC();
        const bool bSlug = TrailDef.Projectile.Charge > 0.;
        const double Width = FMath::Max(bPlasma ? 64. : (bSlug ? 36. : 42.), GlowSlope * .65 * FVector::Distance(Sprites.Eye, Trail.End));
        const FLinearColor TrailTint = bPlasma ? FLinearColor(.15f, 1.3f, 5.2f)
            : (bSlug ? FLinearColor(.48f, 1.2f, 1.7f) : FLinearColor(3.4f, 1.25f, .24f));
        Sprites.Along(Trail.Start, Trail.End, Width, TrailTint, .76f * Fade * Fade, 1.f);
    }
    for (int32 Index = Tracers.Num() - 1; Index >= 0; --Index)
    {
        auto& Tracer = Tracers[Index];
        Tracer.Age += Seconds;
        if (Tracer.Age >= 0. && Tracer.Age < .042)
            Sprites.Glow(Tracer.Start, 33. - 420. * Tracer.Age, GlowColor(EWeapon::MachineGun), .85f);
        const double Head = TracerSpeed * Tracer.Age;
        const double Back = FMath::Max(0., Head - TracerLength);
        if (Back >= Tracer.Reach)
        {
            Tracers.RemoveAtSwap(Index, 1, EAllowShrinking::No);
            continue;
        }
        const double Front = FMath::Min(Head, Tracer.Reach);
        if (Front <= Back) continue;
        const FVector End = Tracer.Start + Tracer.Direction * Front;
        const FVector Start = Tracer.Start + Tracer.Direction * Back;
        const double Diameter = FMath::Clamp(FVector::Distance(Sprites.Eye, End) * .00032, 2.3, 6.);
        Rounds.Add(AxialSegment(End, Tracer.Direction, Front - Back, Diameter));
        Sprites.Along(Start, End, Diameter * 5.5, FLinearColor(4.f, .86f, .10f), .9f);
    }

    for (const auto& Shot : Missiles)
    {
        // Position is the tip. Each part emerges from its own tube and the plume begins
        // behind the nozzle, including on the first frame of a newly emitted pair.
        if (Shot.Distance < 550.) Sprites.Glow(Shot.Start, 28., FLinearColor(3.4f, 1.15f, .29f), .77f);
        // Native lrm_missile.cga measures 161.89 cm from nozzle to nose, 22.18 cm across its fins.
        constexpr double NoseLength = 15.5, BodyLength = 146.39, Diameter = 12.6;
        const double VisibleNose = FMath::Min(NoseLength, Shot.Distance);
        if (VisibleNose > UE_KINDA_SMALL_NUMBER)
            Noses.Add(AxialSegment(Shot.Position, Shot.Direction, VisibleNose, Diameter));
        const double VisibleBody = FMath::Clamp(Shot.Distance - NoseLength, 0., BodyLength);
        const FVector BodyFront = Shot.Position - Shot.Direction * NoseLength;
        if (VisibleBody > UE_KINDA_SMALL_NUMBER)
            Casings.Add(AxialSegment(BodyFront, Shot.Direction, VisibleBody, Diameter));
        constexpr double FullFin = 26.;
        const double FinLength = FMath::Clamp(VisibleBody - (BodyLength - FullFin), 0., FullFin);
        if (FinLength > UE_KINDA_SMALL_NUMBER)
        {
            const FQuat Rotation = FRotationMatrix::MakeFromZ(Shot.Direction).ToQuat();
            const FVector Center = BodyFront - Shot.Direction * (BodyLength - FullFin + FinLength * .5);
            const double Open = FMath::Clamp((Shot.Distance - BodyLength - NoseLength) / FullFin, 0., 1.);
            const double Span = FMath::Lerp(Diameter, 22.18, Open);
            Fins.Emplace(Rotation, Center, FVector(Span, 1.8, FinLength) / 100.);
            Fins.Emplace(Rotation, Center, FVector(1.8, Span, FinLength) / 100.);
        }
        const double FlameLength = FMath::Clamp(Shot.Distance - (NoseLength + BodyLength), 0., 240.);
        if (FlameLength <= UE_KINDA_SMALL_NUMBER) continue;
        const FVector Nozzle = BodyFront - Shot.Direction * BodyLength;
        const double EyeDistance = FVector::Distance(Sprites.Eye, Nozzle);
        const double PlumeWidth = FMath::Clamp(EyeDistance * .0028, 25., 85.);
        Sprites.Along(Nozzle - Shot.Direction * FlameLength, Nozzle, PlumeWidth, FLinearColor(4.6f, .62f, .06f), .95f, 1.f);
        Sprites.Along(Nozzle - Shot.Direction * (.48 * FlameLength), Nozzle, .5 * PlumeWidth, FLinearColor(6.f, 2.8f, .62f), 1.f);
        // The camera can look straight up the exhaust; its end-on glow still has an area.
        Sprites.Glow(Nozzle, FMath::Clamp(EyeDistance * .006, 39., 150.), FLinearColor(8.f, 1.6f, .20f), .95f);
    }
    for (const auto& Wake : MissileWakes)
    {
        const double T = FMath::Clamp(Wake.Age / WakeLife, 0., 1.);
        const FVector Center = (Wake.Start + Wake.End) * .5 + FVector::UpVector * (T * T * 32.);
        const FVector ToEye = Sprites.Eye - Center;
        const double Width = FMath::Clamp(ToEye.Size() * .0018, 26., 68.) + T * 88.;
        // Vapor has a cross-section from behind as well as in profile. Project its real
        // segment onto the view plane and retain that width when looking down the trail.
        const FVector Normal = ToEye.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
        const FVector Projected = FVector::VectorPlaneProject(Wake.End - Wake.Start, Normal);
        const FQuat Facing = Projected.IsNearlyZero() ? FRotationMatrix::MakeFromZ(Normal).ToQuat() :
            FRotationMatrix::MakeFromXZ(Projected, Normal).ToQuat();
        const float Opacity = static_cast<float>(.62 * (1. - T) * (1. - .45 * T));
        Sprites.Add(Facing, Center, FMath::Max(Width, Projected.Size() + .4 * Width), Width,
            FLinearColor(.32f, .30f, .27f), Opacity, 2.f, Wake.Seed);
    }
    SetInstances(*MissileCasings, Casings);
    SetInstances(*MissileNoses, Noses);
    SetInstances(*MissileFins, Fins);
    SetInstances(*TracerCores, Rounds);
    SetInstances(*FlightSprites, Sprites.Transforms);
    if (!Sprites.Transforms.IsEmpty())
        FlightSprites->SetCustomData(0, Sprites.Transforms.Num() - 1, Sprites.Data, true);
}

void ARangeWalker::TriggerMuzzleBlast(int32 Mount, const FVector& Direction)
{
    if (!GetWorld() || GetWorld()->GetNetMode() == NM_DedicatedServer || !MuzzleSockets.IsValidIndex(Mount)) return;
    const auto Weapon = Arsenal.MountedWeapon(Mount);
    if (!Weapon) return;
    const auto& Definition = TimberWolf::WeaponDefinition(*Weapon);
    if (Definition.Projectile.Charge > 0.) return;

    const double Now = GetWorld()->GetTimeSeconds();
    const FVector Dir = Direction.GetSafeNormal(UE_SMALL_NUMBER, GetActorForwardVector());
    const float Seed = FMath::Frac(static_cast<float>(Now * 3.71 + Mount * .29));
    MuzzleBlasts.Add({Mount, Dir, Now, *Weapon, Seed});
    if (ImpactFX)
        ImpactFX->RecordMuzzleBlast(Definition, GetMuzzleLocation(Mount), Dir, GetActorForwardVector() * Speed);
    // A PPC's discharge has a flash but no kick.
    if (!Definition.IsPPC() && IsPlayerControlled() && IsLocallyControlled() && !bBotPilot &&
        !FParse::Param(FCommandLine::Get(), TEXT("RangeSmoke")) &&
        !FParse::Param(FCommandLine::Get(), TEXT("AirAimPhotos")))
    {
        // Every weapon gives the cockpit a small base kick; a cannon adds its shell's own impulse, the push it would give a pilot it hit.
        const float Kick = Definition.Delivery == Armory::EDelivery::Projectile ? .012f + static_cast<float>(Definition.Impulse) * .5f : .012f;
        ShakeCockpit(Kick, -Dir + GetActorRightVector() * .22f);
    }
}
