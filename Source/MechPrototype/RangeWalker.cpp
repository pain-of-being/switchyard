#include "RangeWalker.h"
#include "RangeStockPort.h"
#include "RangeMechInventory.h"
#include "RangeNativeHitModel.h"
#include "RangeNativeTimberWolf.h"
#include "RangeClassicAudio.h"
#include "TimberWolfMeshComponent.h"
#include "TimberWolfMounts.h"
#include "RangeImpactFXComponent.h"
#include "RangeWeaponPresentation.h"
#include "Engine/SkeletalMesh.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "InputCoreTypes.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Sound/SoundWave.h"
#include "RangeGameMode.h"
#include "RangeCanyonBattle.h"
#include "RangeBotController.h"
#include "SiltbreakArena.h"
#include "UObject/ConstructorHelpers.h"

using MechChassis::DefaultChassis;
using MechChassis::ERegion;
using MechChassis::GetRegionDefinition;

namespace
{
struct FCockpitZoom
{
    float Magnification;
    float AimScale;
};

// Stock Prime optics and slow horizontal sweeps measured in Canyon Testing Grounds.
constexpr FCockpitZoom ZoomLevels[] = {{1.f, 1.f}, {1.5f, .95f}, {2.f, .80f}};

FVector AsVector(const MechChassis::FVec3& Value)
{
    return FVector(Value.X, Value.Y, Value.Z);
}

MechChassis::FVec3 AsChassisPoint(const FVector& Point)
{
    return {static_cast<float>(Point.X), static_cast<float>(Point.Y), static_cast<float>(Point.Z)};
}

// Free arms answer the mouse at once. The torso closes a share of its gap to their goal, at most at its own rate, so
// it trails the arms through a sweep and eases onto them afterwards.
void AdvanceFreeAim(const TimberWolf::FAimAxis& Axis, float& Torso, float& Arm, float Goal, float Seconds,
    float TorsoScale, float Share)
{
    const float Gap = FMath::Clamp(Goal, -Axis.TorsoLimit, Axis.TorsoLimit) - Torso;
    float Follower = Torso;
    Axis.Advance(Torso, Follower, Torso + (FMath::Abs(Gap) < .001f ? Gap : Gap * Share), Seconds, true, TorsoScale);
    // Allowed no torso travel, the axis moves the arm alone and keeps it within its reach of the torso.
    Axis.Advance(Torso, Arm, Goal, Seconds, false, 0.f);
}

const FColor InspectionColors[] = {
    FColor(240, 190, 59), FColor(116, 242, 215), FColor(230, 112, 225),
    FColor(110, 170, 255), FColor(155, 215, 100), FColor(251, 139, 95),
    FColor(128, 185, 240), FColor(238, 163, 94)
};
}

float ARangeWalker::StandingHalfHeight()
{
    return MechChassis::BareShoulderHeight * .5f;
}

double ARangeWalker::ActualHalfHeight() const
{
    return CastChecked<UCapsuleComponent>(GetRootComponent())->GetScaledCapsuleHalfHeight();
}

ARangeWalker::ARangeWalker()
{
    PrimaryActorTick.bCanEverTick = true;
    AutoPossessAI = EAutoPossessAI::Disabled;

    auto* Body = CreateDefaultSubobject<UCapsuleComponent>(TEXT("MovementBody"));
    Body->InitCapsuleSize(MechChassis::MovementCapsuleRadius, StandingHalfHeight());
    Body->SetCollisionProfileName(TEXT("Pawn"));
    Body->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
    Body->SetGenerateOverlapEvents(false);
    SetRootComponent(Body);

    FootFrame = CreateDefaultSubobject<USceneComponent>(TEXT("Feet"));
    FootFrame->SetupAttachment(Body);
    FootFrame->SetRelativeLocation(FVector(0, 0, -StandingHalfHeight()));
    Torso = CreateDefaultSubobject<USceneComponent>(TEXT("YawJoint"));
    Torso->SetupAttachment(FootFrame);
    Torso->SetRelativeLocation(AsVector(DefaultChassis.TorsoPivot));

    ChassisMesh = CreateDefaultSubobject<UTimberWolfMeshComponent>(TEXT("TimberWolf"));
    ChassisMesh->SetupAttachment(FootFrame);
    // Import commandlets must not root the local asset graph before replacing its materials.
    static ConstructorHelpers::FObjectFinder<USkeletalMesh> Skin(
        IsRunningCommandlet() ? DragonSlayer::TimberSkin : DragonSlayer::TimberExterior());
    ChassisMesh->SetSkinnedAssetAndUpdate(Skin.Object);
    if (!IsRunningCommandlet() && Skin.Object && Skin.Object->GetOutermost()->GetName() == DragonSlayer::NativeTimberSkin())
        NativeHitModel = LoadObject<URangeNativeHitModel>(nullptr, DragonSlayer::NativeTimberHitModel());
    ChassisMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ChassisMesh->SetCanEverAffectNavigation(false);
    ChassisMesh->SetRenderCustomDepth(true);
    ChassisMesh->SetCustomDepthStencilValue(164);
    ImpactFX = CreateDefaultSubobject<URangeImpactFXComponent>(TEXT("ImpactEffects"));

    Sight = CreateDefaultSubobject<UCameraComponent>(TEXT("CockpitCamera"));
    Sight->SetupAttachment(Torso);
    Sight->SetConstraintAspectRatio(false);
    Sight->bOverrideAspectRatioAxisConstraint = true;
    Sight->SetAspectRatioAxisConstraint(AspectRatio_MaintainYFOV);
    SightMount = AsVector(MechChassis::InTorsoFrame(MechChassis::CockpitEye));
    Sight->SetRelativeLocation(SightMount);
    Sight->SetRelativeRotation(FRotator(Pitch, 0, 0));

    NativeInterior = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("NativePilotInterior"));
    NativeInterior->SetupAttachment(Torso);
    NativeInterior->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    NativeInterior->SetCanEverAffectNavigation(false);
    NativeInterior->SetCastShadow(false);
    NativeInterior->SetVisibility(false);
    SetupCockpitControls();

    SetupWeaponComponents();
    SetupPilotComponents();
    SetupJumpJets();
    SetupDriveAudio();
}

const TCHAR* ARangeWalker::GetChassisLabel() const
{
    if (const auto* Port = RangeStockPort::Find(Arsenal.GetLoadout())) return Port->PilotLabel;
    return IsDragonSlayer() ? TEXT("DRAGON SLAYER") : TEXT("TIMBER WOLF");
}

bool ARangeWalker::HasNativeCockpit() const
{
    return NativeInterior && NativeInterior->GetStaticMesh() != nullptr;
}

bool ARangeWalker::IsNativeCockpitVisible() const
{
    return HasNativeCockpit() && NativeInterior->IsVisible();
}

bool ARangeWalker::SetPilotChassis(const Armory::FLoadout& Fit)
{
    if (!RangeNativeTimberWolf::SupportsFit(Fit)) return false;
    const bool Victor = Fit.IsDragonSlayer();
    const auto* Port = RangeStockPort::Find(Fit);
    const bool Native = Victor || Port;
    const FName EyeBone = Victor ? FName(TEXT("VTR_Eye")) : RangeStockPort::Eye;
    const auto* ChassisType = RangeMechInventory::FindChassis(Fit);
    if (!ChassisType) return false;
    auto* Mesh = LoadObject<USkeletalMesh>(nullptr, ChassisType->ExteriorAsset);
    auto* Interior = FPackageName::DoesPackageExist(ChassisType->InteriorAsset)
        ? LoadObject<UStaticMesh>(nullptr, ChassisType->InteriorAsset) : nullptr;
    if (!Mesh || (Native && !Interior)) return false;
    const bool NativeTimber = Mesh->GetOutermost()->GetName() == DragonSlayer::NativeTimberSkin();
    auto* Hull = NativeTimber ? LoadObject<URangeNativeHitModel>(nullptr, DragonSlayer::NativeTimberHitModel()) :
        Native ? LoadObject<URangeNativeHitModel>(nullptr, Victor ? DragonSlayer::HitModel : Port->HitModel) : nullptr;
    if ((Native || NativeTimber) && (!Hull || Hull->TargetCenters.Num() != int32(MechChassis::RegionCount))) return false;
    if (Mesh == ChassisMesh->GetSkinnedAsset() && Fit.SameChassis(Arsenal.GetLoadout()))
    {
        NativeHitModel = Hull;
        InstallPilotInterior(Interior, Native);
        Damage.RefitProtection(Fit.FittedProtection());
        return true;
    }
    const auto& Rig = Mesh->GetRefSkeleton();
    if (Native)
    {
        if (Rig.FindBoneIndex(EyeBone) == INDEX_NONE || Rig.FindBoneIndex(TEXT("Torso")) == INDEX_NONE) return false;
        const auto& Stock = Armory::FactoryFit(Fit);
        for (int32 I = 0; I < Armory::SocketCount; ++I)
            if (Stock.WeaponAt(I) && Rig.FindBoneIndex(RangeStockPort::FittedSocket(Stock, I)) == INDEX_NONE) return false;
    }
    ResetImpactEffects();
    ResetWreckage();
    ChassisMesh->SetSkinnedAssetAndUpdate(Mesh);
    ChassisMesh->SetMountLayout(Fit);
    ChassisMesh->Pose(0, 0, 0, 0, 0, 0, false, false);
    const auto Rest = [Mesh, &Rig](FName Bone)
    {
        return Mesh->GetComposedRefPoseMatrix(Rig.FindBoneIndex(Bone)).GetOrigin();
    };
    auto Definition = Fit.FittedProtection();
    FVector Pivot = AsVector(Definition.TorsoPivot);
    FVector Eye = AsVector(MechChassis::CockpitEye);
    double HalfHeight = StandingHalfHeight();
    if (Native)
    {
        Pivot = Rest(TEXT("Torso"));
        Eye = Rest(EyeBone);
        TStaticArray<FBox, MechChassis::RegionCount> Boxes;
        ChassisMesh->GetRestRegionBounds(Boxes);
        for (const auto Region : MechChassis::AllRegions)
        {
            const auto I = MechChassis::ToIndex(Region);
            const FBox& Box = Boxes[I];
            const FVector Center = Box.IsValid ? Box.GetCenter() : Rest(RangeNativeHull::RegionBones[I]);
            const auto Frame = Definition.Regions[I].Frame;
            Definition.Regions[I] = MechChassis::DefineRegion(Region, Frame,
                AsChassisPoint(Frame == MechChassis::EFrame::Torso ? Center - Pivot : Center),
                AsChassisPoint(Box.IsValid ? Box.GetExtent() : FVector(1.)),
                Definition.Regions[I].MaxFrontArmor(), Definition.Regions[I].MaxRearArmor(), Definition.Regions[I].MaxStructure);
        }
        Definition.TorsoPivot = AsChassisPoint(Pivot);
        Definition.MaxTorsoYawDegrees = (Victor ? TimberWolf::VictorYaw : TimberWolf::PortAxis(Fit.Chassis().StockData->Yaw)).TorsoLimit;
        HalfHeight = Mesh->GetImportedBounds().GetBox().Max.Z * .5;
    }
    auto* Body = CastChecked<UCapsuleComponent>(GetRootComponent());
    const double HeightChange = HalfHeight - ActualHalfHeight();
    Body->SetCapsuleHalfHeight(HalfHeight);
    AddActorWorldOffset(FVector(0, 0, HeightChange));
    FootFrame->SetRelativeLocation(FVector(0, 0, -HalfHeight));
    Torso->SetRelativeLocation(Pivot);
    SightMount = Eye - Pivot;
    Sight->SetRelativeLocation(SightMount);
    NativeHitModel = Hull;
    InstallPilotInterior(Interior, Native);
    if (!Fit.JumpJetCount()) Systems.bJets = false;
    if (HasActorBegunPlay()) SetDriveAudioForChassis(Native);
    Damage = MechChassis::FChassisDamageModel(Definition);
    return true;
}

void ARangeWalker::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    // Set Redwater's bare-shouldered starter before possession restores any saved fit.
    const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    if (Range && Cast<ASiltbreakArena>(Range->GetArena()))
    {
        auto Fit = Arsenal.GetLoadout();
        for (const ERegion Side : {ERegion::LeftTorso, ERegion::RightTorso})
            Fit.SetWeapon(Armory::MountIndex(Side, 1), nullptr);
        Arsenal.SetLoadout(Fit);
    }
}

void ARangeWalker::BeginPlay()
{
    Super::BeginPlay();
    LoadClassicWeaponSounds();
    InitDriveAudio();
    ChassisMesh->LoadFootfallSounds();
    float SavedFov;
    if (GConfig && GConfig->GetFloat(TEXT("Switchyard.View"), TEXT("CockpitVerticalFov"), SavedFov, GGameUserSettingsIni) &&
        FMath::IsFinite(SavedFov))
        CockpitVerticalFov = FMath::Clamp(SavedFov, float(MinUserFov), float(MaxUserFov));
    SetZoomIndex(ZoomIndex);
    ChassisMesh->Pose(0, TorsoYaw, 0, bRangeTarget ? 0 : WeaponPitch, 0, 0, false, false);
    for (ERegion Region : MechChassis::AllRegions)
    {
        PaintRegion(Region);
    }
    RefreshFittedWeapons();
    InitPilotSystems();
}

void ARangeWalker::UpdatePilotCockpitView(const APlayerController* Viewer)
{
    const bool bAtPilotSeat = Viewer && Viewer->IsLocalPlayerController() &&
        (Viewer->GetPawn() == this || (SeatObserver.Get() == Viewer && Viewer->GetViewTarget() == this)) &&
        !Systems.bThirdPerson && !Systems.bSpectator && !InArtView();
    ChassisMesh->SetPilotCockpitView(bAtPilotSeat);
    bool ShowInterior = bAtPilotSeat && HasNativeCockpit();
    if (ShowInterior && InteriorGlassSlot != INDEX_NONE)
    {
        // The opaque default shader would put a solid pane directly in front of the eye.
        const auto* Glass = NativeInterior->GetMaterial(InteriorGlassSlot);
        ShowInterior = Glass && Glass->GetBlendMode() == BLEND_Translucent && !Glass->IsCompiling();
    }
    SetPilotInteriorVisible(ShowInterior);
}

void ARangeWalker::BecomeViewTarget(APlayerController* PC)
{
    Super::BecomeViewTarget(PC);
    UpdatePilotCockpitView(PC);
}

void ARangeWalker::EndViewTarget(APlayerController* PC)
{
    if (Systems.bAdvancedZoom) SetScope(false);
    ResetCockpitAlerts();
    Super::EndViewTarget(PC);
    ChassisMesh->SetPilotCockpitView(false);
    SetPilotInteriorVisible(false);
}

void ARangeWalker::PaintRegion(ERegion Region)
{
    const int32 Index = static_cast<int32>(Region);
    const auto& Health = Damage.GetHealth(Region);
    const float MaxArmor = GetRegionDefinition(Damage.Definition(), Region).MaxArmor;
    const float ArmorFraction = MaxArmor > 0.f ? Health.Armor / MaxArmor : 1.f;
    // UV1 selects one of the eight wear/offline pairs in M_TimberWolfFinish.
    ChassisMesh->SetCustomPrimitiveDataFloat(Index, 0.56f * (1.f - ArmorFraction));
    ChassisMesh->SetCustomPrimitiveDataFloat(8 + Index, Damage.IsDisabled(Region) ? 1.f : 0.f);
    ChassisMesh->SetCustomPrimitiveDataFloat(16, bRangeTarget ? 0.f : 1.f);
    for (int32 Mount = 0; Mount < FittedModels.Num(); ++Mount)
    {
        if (Arsenal.GetLoadout().RegionForMount(Mount) != Region) continue;
        // Reusable modules use damage UV row zero regardless of their fitted region.
        FittedModels[Mount]->SetCustomPrimitiveDataFloat(0, .56f * (1.f - ArmorFraction));
        FittedModels[Mount]->SetCustomPrimitiveDataFloat(8, Damage.IsDisabled(Region) ? 1.f : 0.f);
        FittedModels[Mount]->SetCustomPrimitiveDataFloat(16, bRangeTarget ? 0.f : 1.f);
    }
}

bool ARangeWalker::HasRangeArt() const
{
    if (!ChassisMesh->HasChassisBones()) return false;
    const TArray<FName> Slots = ChassisMesh->GetMaterialSlotNames();
    if (IsDragonSlayer() || Arsenal.GetLoadout().UsesStockPorts())
    {
        if (Slots.IsEmpty() || !HasNativeCockpit()) return false;
        const auto& Fit = Arsenal.GetLoadout();
        for (int32 I = 0; I < Armory::SocketCount; ++I)
        {
            if (!Arsenal.MountedWeapon(I)) continue;
            if (!ChassisMesh->DoesSocketExist(RangeStockPort::FittedSocket(Fit, I))) return false;
            if (DragonSlayer::AutoCannon5Seat(Fit, I) || DragonSlayer::ImportedStation(Fit, I))
            {
                const auto* Model = GetFittedModel(I);
                if (!Model || !Model->GetStaticMesh() || !Model->DoesSocketExist(RangeWeaponArt::Exit)) return false;
            }
        }
        return true;
    }
    if (Slots.Num() != 8 && !Slots.Contains(TEXT("Cabin_glass"))) return false;
    for (int32 I = 0; I < Slots.Num(); ++I)
    {
        auto* Finish = ChassisMesh->GetMaterial(I);
        if (!Finish) return false;
        const FString Slot = Slots[I].ToString();
        if (Slot.StartsWith(TEXT("Cabin_")))
        {
            const auto* Base = Finish->GetBaseMaterial();
            if (!Base || !Base->GetName().StartsWith(TEXT("M_TBR_"))) return false;
        }
        else if (Finish->GetName() != TEXT("MI_") + Slot) return false;
    }
    for (int32 Mount = 0; Mount < MuzzleSockets.Num(); ++Mount)
        if (Arsenal.GetLoadout().IsActive(Mount) && !ChassisMesh->DoesSocketExist(MuzzleSockets[Mount])) return false;
    if (WeaponModels.Num() != static_cast<int32>(Armory::FittableWeapons.size()) ||
        !AMSModel || !AMSModel->FindSocket(RangeWeaponArt::Exit)) return false;
    for (UStaticMesh* Model : WeaponModels)
        if (!Model || !Model->FindSocket(RangeWeaponArt::Exit)) return false;
    const auto HasTubes = [](const UStaticMesh* Rack, int32 Count)
    {
        if (!Rack || !Rack->FindSocket(RangeWeaponArt::Exit)) return false;
        for (int32 I = 0; I < Count; ++I) if (!Rack->FindSocket(RangeWeaponArt::Tube(I))) return false;
        return true;
    };
    for (const auto& Face : TimberWolf::RackFaces)
        for (const char* Name : {Face.Left, Face.Right})
            if (!HasTubes(RackModels.FindRef(FName(UTF8_TO_TCHAR(Name))), TimberWolf::TubeCount(Face.Port))) return false;
    const auto* Idle = Cast<USoundWave>(ReactorLoop->Sound);
    const auto* Load = Cast<USoundWave>(DriveLoop->Sound);
    return Idle && Idle->bLooping && Load && Load->bLooping &&
        FiringSounds.Num() == static_cast<int32>(TimberWolf::Weapons.size()) && !FiringSounds.Contains(nullptr);
}

void ARangeWalker::ConfigureTarget()
{
    bRangeTarget = true;
    ResetTarget();
}

const TCHAR* ARangeWalker::GetScanWeapon(int32 Index, bool& bOnline) const
{
    if (!Arsenal.MountedWeapon(Index)) return nullptr;
    bOnline = IsMountOnline(Index);
    return *GetMountedWeaponName(Index);
}

void ARangeWalker::ResetTarget()
{
    PreviousProjectilePose.Frame = MAX_uint64;
    ResetImpactEffects();
    ResetWreckage();
    Damage.Reset();
    Arsenal.Rearm();
    TargetPhase = 0.f;
    SetTorsoYaw(0.f);
    ChassisMesh->ResetGait();
    ChassisMesh->Pose(0, 0, 0, 0, 0, 0, false, false);
    for (ERegion Region : MechChassis::AllRegions)
    {
        PaintRegion(Region);
    }
    if (bBotPilot)
    {
        WeaponYaw = DesiredYaw = 0.f;
        WeaponPitch = DesiredPitch = Pitch = 0.f;
        DriveInput = SteerInput = Throttle = Speed = 0.f;
        BotTriggerMask = 0;
        ClearContact();
        ContactMemory.Reset();
        Systems.bJets = false;
        Systems.Fuel = 1.f;
        if (auto* Bot = Cast<ARangeBotController>(GetController())) Bot->ResetBrain();
    }
}

MechChassis::EArmorFacing ARangeWalker::GetImpactFacing(const FVector& WorldTravel) const
{
    const FVector Travel = FootFrame->GetComponentTransform().InverseTransformVectorNoScale(WorldTravel);
    return MechChassis::GetImpactFacing(AsChassisPoint(Travel), TorsoYaw);
}

void ARangeWalker::FHitPulse::Record(double Now)
{
    if (Start < 0. || Now - Start >= 47. / 30.) Start = Now;
}

float ARangeWalker::FHitPulse::Strength(double Now) const
{
    if (Start < 0. || Now < Start) return 0.f;
    const double Frame = 1. + (Now - Start) * 30.;
    if (Frame >= 48.) return 0.f;
    if (Frame <= 8.) return (Frame - 1.) / 7.;
    // Peak at frames 8, 24 and 40, with a transparent frame between each pair.
    return 1. - FMath::Abs(FMath::Fmod(Frame, 16.) - 8.) / 8.;
}

FRangeSectionHitFlash ARangeWalker::GetSectionHitFlash(ERegion Region, bool bRear, double AtGameTime) const
{
    if (bRear && !MechChassis::HasSeparateRearArmor(Region)) return {};
    const FSectionHits& Hits = SectionHits[MechChassis::ToIndex(Region)];
    return {Damage.GetArmorFraction(Region, bRear) > 0.f ? (bRear ? Hits.RearArmor : Hits.FrontArmor).Strength(AtGameTime) : 0.f,
        Damage.GetStructureFraction(Region) > 0.f ? Hits.Structure.Strength(AtGameTime) : 0.f};
}

MechChassis::FDamageResult ARangeWalker::ApplyWeaponDamage(ERegion Region, float Amount, MechChassis::EArmorFacing Facing, float SplashFraction)
{
    if (Damage.IsMechDestroyed())
    {
        MechChassis::FDamageResult WreckHit{};
        WreckHit.Region = Region;
        WreckHit.DiscardedDamage = FMath::IsFinite(Amount) ? FMath::Max(0.f, Amount) : 0.f;
        return WreckHit;
    }

    const auto Previous = Damage.GetAllHealth();
    const auto Result = Damage.ApplyWeaponImpact(Region, Amount, Facing, SplashFraction);
    UpdateDamagedSections(Result.ChangedRegions, Previous);

    const float DamageDealt = Result.ArmorDamage + Result.StructureDamage;
    SkinTemperature = FMath::Min(1.f, SkinTemperature + DamageDealt * .006f);
    if (!bBattleLoaner && (bRangeTarget || bBotPilot) && DamageDealt > 0.f && GetWorld()->GetFirstPlayerController())
    {
        if (auto* Pilot = Cast<ARangeWalker>(GetWorld()->GetFirstPlayerController()->GetPawn()))
        {
            Pilot->Systems.DamageDealt += DamageDealt;
            if (Damage.IsMechDestroyed()) ++Pilot->Systems.Kills;
        }
    }
    return Result;
}

MechChassis::FDamageResult ARangeWalker::ApplySurfaceDamage(const FRangeContact& Contact, float Amount, ARangeWalker* Attacker, float SplashFraction)
{
    if (Contact.bProtected || Contact.bWorld || Contact.Walker != this)
    {
        MechChassis::FDamageResult Result{};
        Result.Region = Contact.Region;
        Result.DiscardedDamage = FMath::Max(0.f, Amount);
        return Result;
    }
    const auto Before = Damage.GetHealth(Contact.Region);
    const bool bSectionIntact = Before.Structure > 0.f;
    WreckBlow = -Contact.Normal;
    const auto Result = ApplyWeaponDamage(Contact.Region, Amount, Contact.Facing, SplashFraction);
    if (Attacker)
    {
        const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
        auto* Battle = Range ? Range->GetCanyonBattle() : nullptr;
        const float AmountLost = Result.ArmorDamage + Result.StructureDamage;
        if (Battle && Battle->Opponents(Attacker,this) && AmountLost>0.f)
        {
            Battle->RecordEnemyDamage(*Attacker,AmountLost);
            Attacker->Systems.DamageDealt+=AmountLost;
            if (Damage.IsMechDestroyed()) ++Attacker->Systems.Kills;
        }
    }
    if (Result.bDisabledByThisHit && Attacker && Attacker->IsPlayerControlled() && Attacker->IsLocallyControlled())
    {
        const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
        if (Range && Range->GetHostiles().Contains(this))
        {
            for (const auto Arm : {ERegion::LeftArm, ERegion::RightArm})
            {
                if (!(Result.ChangedRegions & MechChassis::RegionBit(Arm)) || !Damage.IsDisabled(Arm)) continue;
                // The fitted inventory survives detachment. The changed bit also covers an arm lost with a side torso.
                for (int32 Port = 0; Port < Arsenal.GetLoadout().MountCount(Arm); ++Port)
                    if (Arsenal.MountedWeapon(Arsenal.GetLoadout().MountIndex(Arm, Port)))
                    {
                        RangeClassicAudio::PlayReaction(Attacker, TEXT("ArmedArmLost"));
                        break;
                    }
            }
        }
    }
    if (Result.bDisabledByThisHit && (bSectionIntact || Damage.IsMechDestroyed()))
        ImpactFX->RecordDestruction(Contact.Point, Contact.Normal, Damage.IsMechDestroyed());
    return Result;
}

void ARangeWalker::UpdateDamagedSections(uint8 ChangedRegions, const std::array<MechChassis::FRegionHealth, MechChassis::RegionCount>& Previous)
{
    const double Now = GetWorld()->GetTimeSeconds();
    for (const auto Region : MechChassis::AllRegions)
    {
        if (!(ChangedRegions & MechChassis::RegionBit(Region))) continue;
        const auto Index = MechChassis::ToIndex(Region);
        const auto& Before = Previous[Index];
        const auto& After = Damage.GetHealth(Region);
        auto& Hits = SectionHits[Index];
        if (After.FrontArmor < Before.FrontArmor) Hits.FrontArmor.Record(Now);
        if (After.RearArmor < Before.RearArmor) Hits.RearArmor.Record(Now);
        if (After.Structure < Before.Structure) Hits.Structure.Record(Now);
        if (Damage.IsDisabled(Region)) Arsenal.LoseSection(Region);
        PaintRegion(Region);
    }
    if (!Systems.bRig)
        Systems.AMSAmmo = CanUseMissileDefense() ? Arsenal.RemainingAmmo(Armory::EAmmo::AMS) : 0;
}

void ARangeWalker::SetupPlayerInputComponent(UInputComponent* Input)
{
    Super::SetupPlayerInputComponent(Input);
    if (FParse::Param(FCommandLine::Get(), TEXT("ClassicLaserMix"))) Input->BindAction(TEXT("ClassicLaserMix"), IE_Pressed, this, &ARangeWalker::ToggleClassicLaserLayer);
    Input->BindAxis(TEXT("Drive"), this, &ARangeWalker::Drive);
    Input->BindAxis(TEXT("Steer"), this, &ARangeWalker::Steer);
    Input->BindAxis(TEXT("AimYaw"), this, &ARangeWalker::AimYaw);
    Input->BindAxis(TEXT("AimPitch"), this, &ARangeWalker::AimPitch);
    for (int32 Step = 1; Step <= 10; ++Step)
    {
        const FName Action(*FString::Printf(TEXT("ThrottlePreset%d"), Step));
        FInputActionBinding Binding(Action, IE_Pressed);
        Binding.ActionDelegate = FInputActionHandlerSignature::CreateUObject(this, &ARangeWalker::SelectThrottlePreset, Step);
        Input->AddActionBinding(MoveTemp(Binding));
    }
    Input->BindAction(TEXT("ArmLockHold"), IE_Pressed, this, &ARangeWalker::HoldArmLock);
    Input->BindAction(TEXT("ArmLockHold"), IE_Released, this, &ARangeWalker::ReleaseArmLock);
    Input->BindAction(TEXT("FreeLook"), IE_Pressed, this, &ARangeWalker::StartFreeLook);
    Input->BindAction(TEXT("FreeLook"), IE_Released, this, &ARangeWalker::EndFreeLook);
    Input->BindAction(TEXT("FullStop"), IE_Pressed, this, &ARangeWalker::FullStop);
    Input->BindAction(TEXT("CenterTorso"), IE_Pressed, this, &ARangeWalker::CenterTorso);
    Input->BindAction(TEXT("AlignLegs"), IE_Pressed, this, &ARangeWalker::AlignLegs);
    Input->BindAction(TEXT("ArmLock"), IE_Pressed, this, &ARangeWalker::ToggleArmLock);
    Input->BindAction(TEXT("Zoom"), IE_Pressed, this, &ARangeWalker::CycleZoom);
    SetupWeaponInput(Input);
    SetupPilotInput(Input);
    LoadPilotFit();
    Input->BindAction(TEXT("ArtView"), IE_Pressed, this, &ARangeWalker::CycleArtView);
    Input->BindAction(TEXT("Inspect"), IE_Pressed, this, &ARangeWalker::ToggleInspection);
    Input->BindAction(TEXT("ResetDrill"), IE_Pressed, this, &ARangeWalker::ResetDrill);
}

void ARangeWalker::Drive(float Value) { DriveInput = FMath::Clamp(Value, -1.f, 1.f); }
void ARangeWalker::Steer(float Value) { SteerInput = FMath::Clamp(Value, -1.f, 1.f); }
void ARangeWalker::ToggleInspection() { bInspect = !bInspect; }

void ARangeWalker::SetTorsoYaw(float Value)
{
    TorsoYaw = FMath::Clamp(Value, -Damage.Definition().MaxTorsoYawDegrees, Damage.Definition().MaxTorsoYawDegrees);
    Torso->SetRelativeRotation(FRotator(0, TorsoYaw, 0));
}

void ARangeWalker::AimYaw(float Value)
{
    if (bFreeLook)
    {
        LookYaw = FMath::Clamp(LookYaw + Value * AimSensitivity / GetZoom(), -TimberWolf::FreeLookYawLimit, TimberWolf::FreeLookYawLimit);
        return;
    }
    if (!ReactorOnline() || IsStartupMovementLocked() || Value == 0.f) return;
    const float Displacement = Value * AimSensitivity * ZoomLevels[ZoomIndex].AimScale;
    PendingCockpitAim.X += Displacement;
    if (IsArmLocked())
    {
        PendingLockedMouse.X += Displacement;
        return;
    }
    DesiredYaw = GetYawAxis().MouseGoal(TorsoYaw, WeaponYaw, Displacement,
        GetWorld()->GetDeltaSeconds(), IsArmLocked(), EngineMobilityScale());
}

void ARangeWalker::AimPitch(float Value)
{
    if (bFreeLook)
    {
        LookPitch = FMath::Clamp(LookPitch + Value * AimSensitivity / GetZoom(), -TimberWolf::FreeLookPitchLimit, TimberWolf::FreeLookPitchLimit);
        return;
    }
    if (!ReactorOnline() || IsStartupMovementLocked() || Value == 0.f) return;
    const float Displacement = Value * AimSensitivity * ZoomLevels[ZoomIndex].AimScale;
    PendingCockpitAim.Y += Displacement;
    if (IsArmLocked())
    {
        PendingLockedMouse.Y += Displacement;
        return;
    }
    DesiredPitch = GetPitchAxis().MouseGoal(Pitch, WeaponPitch, Displacement,
        GetWorld()->GetDeltaSeconds(), IsArmLocked(), EngineMobilityScale());
}

void ARangeWalker::FullStop()
{
    Throttle = 0.f;
    bThrottlePreset = false;
    bWaitForThrottleRelease = true;
}

void ARangeWalker::SelectThrottlePreset(int32 Step)
{
    if (!ReactorOnline()) return;
    Throttle = Step * .1f;
    bThrottlePreset = true;
    bWaitForThrottleRelease = false;
}

void ARangeWalker::CenterTorso()
{
    bAligningLegs = false;
    DesiredYaw = 0.f;
    PendingLockedMouse.X = 0.;
}

void ARangeWalker::AlignLegs()
{
    LegGoalHeading = GetActorRotation().Yaw + TorsoYaw;
    DesiredYaw = TorsoYaw;
    PendingLockedMouse.X = 0.;
    bAligningLegs = true;
}

void ARangeWalker::ToggleArmLock()
{
    bArmLocked = !bArmLocked;
    SyncArmLock();
}

void ARangeWalker::HoldArmLock()
{
    if (bInvertArmLock) return;
    bInvertArmLock = true;
    SyncArmLock();
}

void ARangeWalker::ReleaseArmLock()
{
    if (!bInvertArmLock) return;
    bInvertArmLock = false;
    SyncArmLock();
}

void ARangeWalker::SyncArmLock()
{
    PendingLockedMouse = FVector2D::ZeroVector;
    if (!IsArmLocked()) return;
    WeaponYaw = DesiredYaw = TorsoYaw;
    WeaponPitch = DesiredPitch = Pitch;
}

void ARangeWalker::StartFreeLook() { bFreeLook = true; }
void ARangeWalker::EndFreeLook()
{
    bFreeLook = false;
    LookYaw = 0.f;
    LookPitch = 0.f;
}

float ARangeWalker::GetZoom() const { return ZoomLevels[ZoomIndex].Magnification; }

float ARangeWalker::GetCockpitVerticalFov() const
{
    return FMath::IsFinite(CockpitVerticalFov) ? FMath::Clamp(CockpitVerticalFov, 1.f, 179.f) : 60.f;
}

void ARangeWalker::SaveCockpitVerticalFov(float Degrees)
{
    if (!FMath::IsFinite(Degrees)) return;
    CockpitVerticalFov = FMath::Clamp(Degrees, float(MinUserFov), float(MaxUserFov));
    SetZoomIndex(ZoomIndex);
    if (Systems.bAdvancedZoom) UpdateScopeFov();
    if (GConfig)
    {
        GConfig->SetFloat(TEXT("Switchyard.View"), TEXT("CockpitVerticalFov"), CockpitVerticalFov, GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
}

void ARangeWalker::CycleZoom()
{
    if (!ReactorOnline()) return;
    SetZoomIndex((ZoomIndex + 1) % UE_ARRAY_COUNT(ZoomLevels));
}

void ARangeWalker::SetZoomIndex(int32 Index)
{
    ZoomIndex = FMath::Clamp(Index, 0, static_cast<int32>(UE_ARRAY_COUNT(ZoomLevels)) - 1);
    const float VerticalTangent = FMath::Tan(FMath::DegreesToRadians(GetCockpitVerticalFov() * 0.5f));
    // UE stores horizontal FOV at the camera's reference aspect, even when maintaining vertical FOV.
    const float HorizontalTangent = VerticalTangent * Sight->AspectRatio / GetZoom();
    Sight->SetFieldOfView(2.f * FMath::RadiansToDegrees(FMath::Atan(HorizontalTangent)));
}

float ARangeWalker::EngineMobilityScale() const
{
    return MechChassis::HasSideMountedEngine(Damage.Definition().Engine) &&
        (Damage.IsDisabled(ERegion::LeftTorso) || Damage.IsDisabled(ERegion::RightTorso)) ? .8f : 1.f;
}

void ARangeWalker::ConsumeLockedMouse(float StepSeconds, int32 StepsRemaining)
{
    if (PendingLockedMouse.IsZero()) return;
    const FVector2D Delta = PendingLockedMouse / StepsRemaining;
    PendingLockedMouse -= Delta;
    const bool Locked = IsArmLocked();
    const float Scale = EngineMobilityScale();
    if (Delta.X != 0.) DesiredYaw = GetYawAxis().MouseGoal(TorsoYaw, WeaponYaw, float(Delta.X), StepSeconds, Locked, Scale);
    if (Delta.Y != 0.) DesiredPitch = GetPitchAxis().MouseGoal(Pitch, WeaponPitch, float(Delta.Y), StepSeconds, Locked, Scale);
}

void ARangeWalker::UpdateAim(float DeltaSeconds)
{
    // The cold start holds the torso and arms until Ella finishes, as an offline reactor does.
    if (!ReactorOnline() || IsStartupMovementLocked())
    {
        PendingLockedMouse = FVector2D::ZeroVector;
        Sight->SetRelativeRotation(FRotator(Pitch + LookPitch + ShakeAngle.X, LookYaw + ShakeAngle.Y, ShakeAngle.Z));
        return;
    }
    const bool bLocked = IsArmLocked();
    const float TorsoScale = EngineMobilityScale();
    ConsumeLockedMouse(DeltaSeconds);
    if (bLocked)
    {
        GetYawAxis().Advance(TorsoYaw, WeaponYaw, DesiredYaw, DeltaSeconds, true, TorsoScale);
        GetPitchAxis().Advance(Pitch, WeaponPitch, DesiredPitch, DeltaSeconds, true, TorsoScale);
    }
    else
    {
        const float Share = AimLagSeconds > 0.f ? 1.f - FMath::Exp(-DeltaSeconds / AimLagSeconds) : 1.f;
        AdvanceFreeAim(GetYawAxis(), TorsoYaw, WeaponYaw, DesiredYaw, DeltaSeconds, TorsoScale, Share);
        AdvanceFreeAim(GetPitchAxis(), Pitch, WeaponPitch, DesiredPitch, DeltaSeconds, TorsoScale, Share);
    }
    SetTorsoYaw(TorsoYaw);
    // A shaken cockpit turns the view only. The sights hold their line, so the reticle wanders on the glass.
    Sight->SetRelativeRotation(FRotator(Pitch + LookPitch + ShakeAngle.X, LookYaw + ShakeAngle.Y, ShakeAngle.Z));
}

void ARangeWalker::UpdateDrive(float DeltaSeconds)
{
    if (IsStartupMovementLocked())
    {
        // The cold drop holds the legs through power-up and the report without waiting for a throttle
        // release, so a held W moves off as soon as the report ends.
        Throttle = 0.f;
        bThrottlePreset = bWaitForThrottleRelease = false;
        bAligningLegs = false;
    }
    else if (!ReactorOnline())
    {
        FullStop();
        bAligningLegs = false;
    }
    else if (bWaitForThrottleRelease)
    {
        bWaitForThrottleRelease = !FMath::IsNearlyZero(DriveInput);
    }
    else if (!bThrottlePreset || !FMath::IsNearlyZero(DriveInput))
    {
        bThrottlePreset = false;
        Throttle = bThrottleDecay ? DriveInput : FMath::Clamp(Throttle + DriveInput * ThrottleRate * DeltaSeconds, -1.f, 1.f);
    }
    const float Mobility = EngineMobilityScale();
    const auto& DriveCurve = GetDriveCalibration();
    const float Boost = Mobility * (Systems.bMasc && Systems.bRig && ReactorOnline() ? 1.4f : 1.f);
    float AvailableThrottle = static_cast<float>(TimberWolf::SpeedFractionForThrottle(Throttle));
    const bool bLimping = Damage.IsDisabled(ERegion::LeftLeg) || Damage.IsDisabled(ERegion::RightLeg);
    if (bLimping)
    {
        // PGI specifies the initial and recovered limp speeds. Use the slowest stock
        // acceleration curve rate during recovery; hits to the stump keep the existing limit.
        if (FMath::Abs(Speed) * .036f <= LimpSpeedLimitKph + .01f)
            LimpSpeedLimitKph = FMath::Min(40.f, LimpSpeedLimitKph + DeltaSeconds * static_cast<float>(DriveCurve.Accel.High));
        const double FullSpeed = (Throttle < 0.f ? DriveCurve.Reverse : DriveCurve.Forward) * Boost;
        AvailableThrottle *= FMath::Min(1., LimpSpeedLimitKph * TimberWolf::KmhToCmPerSec / FullSpeed);
    }
    const float Heading = FMath::Abs(Speed) > 1.f ? Speed : AvailableThrottle;
    if (Systems.bGrounded && Heading * AvailableThrottle > 0.f)
    {
        // A climb costs power above SlopeSlowDegrees (default 25 deg), keeping forgiving crawl
        // drive across feasible uphill ramps until CrawlDeg (StopDeg - 4, default 48 deg) before
        // tapering to zero at SlopeStopDegrees (default 52 deg). Honors valid configured angles.
        const FVector Ahead = GetActorForwardVector() * FMath::Sign(Heading);
        const double Climb = FMath::RadiansToDegrees(FMath::Atan2(-FVector::DotProduct(FloorNormal, Ahead), FloorNormal.Z));
        const double StopDeg = FMath::Max(static_cast<double>(SlopeStopDegrees), 0.);
        const double SlowDeg = FMath::Clamp(static_cast<double>(SlopeSlowDegrees), 0., StopDeg);
        const double CrawlDeg = FMath::Clamp(StopDeg - 4., SlowDeg, StopDeg);
        constexpr double MinCrawlPower = .28;
        double Power = 1.;
        if (Climb >= StopDeg) Power = 0.;
        else if (CrawlDeg <= SlowDeg) Power = Climb > SlowDeg ? (StopDeg - Climb) / (StopDeg - SlowDeg) : 1.;
        else if (Climb > CrawlDeg) Power = MinCrawlPower * (StopDeg - Climb) / (StopDeg - CrawlDeg);
        else if (Climb > SlowDeg) Power = 1. - (1. - MinCrawlPower) * (Climb - SlowDeg) / (CrawlDeg - SlowDeg);
        AvailableThrottle = FMath::Clamp(AvailableThrottle, static_cast<float>(-Power), static_cast<float>(Power));
    }
    const auto DriveStep = TimberWolf::AdvanceDrive(Speed / Boost, AvailableThrottle, DeltaSeconds, DriveCurve, Systems.bGrounded);
    Speed = static_cast<float>(DriveStep.Speed) * Boost;
    const double LegHeading = GetActorRotation().Yaw;
    // A coasting chassis keeps its launch velocity while the legs turn underneath it.
    if (Systems.bGrounded) AirTravelYaw.Reset();
    else if (!AirTravelYaw.IsSet()) AirTravelYaw = static_cast<float>(LegHeading);
    const double MaxTurn = DriveStep.MaxTurn * Mobility * (bLimping ? LimpTurnScale : 1.f);
    double Turn = !ReactorOnline() || IsStartupMovementLocked() ? 0. : SteerInput * MaxTurn;
    if (!FMath::IsNearlyZero(SteerInput))
    {
        bAligningLegs = false;
    }
    if (bAligningLegs)
    {
        const double Remaining = FMath::FindDeltaAngleDegrees(LegHeading, LegGoalHeading);
        Turn = FMath::Clamp(Remaining, -MaxTurn, MaxTurn);
        // Let the feet come around under the cockpit without dragging the sights off the bearing.
        SetTorsoYaw(TorsoYaw - static_cast<float>(Turn));
        DesiredYaw -= static_cast<float>(Turn);
        WeaponYaw -= static_cast<float>(Turn);
        bAligningLegs = FMath::Abs(Remaining) > MaxTurn;
    }
    else if (bBotPilot && bBotStabilizeAimYaw)
    {
        // Keep the target's world bearing. UpdateAim still applies the normal actuator limits.
        DesiredYaw -= static_cast<float>(Turn);
    }
    AddActorWorldRotation(FRotator(0., Turn, 0.));
    const double MidYaw = LegHeading + Turn * .5;
    float Travel = static_cast<float>(DriveStep.Travel) * Boost;
    FVector TravelDelta = FRotator(0., MidYaw, 0.).Vector() * Travel;
    const float IncomingSpeed = Speed;
    if (AirTravelYaw.IsSet())
    {
        const auto Air = TimberWolf::AdvanceJetTravel(Speed, *AirTravelYaw, MidYaw,
            Systems.bJets ? AvailableThrottle : 0.f, DriveCurve.Forward * Boost, DeltaSeconds);
        Speed = static_cast<float>(Air.Speed);
        AirTravelYaw = static_cast<float>(Air.Yaw);
        TravelDelta = FVector(Air.X, Air.Y, 0.);
        Travel = static_cast<float>(TravelDelta.Size2D()) * FMath::Sign(Speed);
    }
    bool bRisingAlongSlope = false;
    const float Moved = MoveChassis(TravelDelta, &bRisingAlongSlope);
    if (FMath::Abs(Travel) > 1.f && Moved < .85f * FMath::Abs(Travel) && DeltaSeconds > UE_SMALL_NUMBER)
    {
        // A blocker bleeds power off; it does not stop the chassis dead. Speed falls toward what the feet made
        // good, so a glancing scrape costs less than a wall met head on.
        const float Top = static_cast<float>(Speed < 0.f ? DriveCurve.Reverse : DriveCurve.Forward);
        float RetainedSpeed = FMath::Max(Moved / DeltaSeconds, FMath::Abs(Speed) - PowerFalloffPerSecond * Top * DeltaSeconds);
        // Keep incoming momentum while thrust lifts the capsule along an incline. Only
        // speed actually achieved this frame can add to it while the rock constrains travel.
        if (bRisingAlongSlope)
            RetainedSpeed = FMath::Max(RetainedSpeed, FMath::Min(FMath::Abs(IncomingSpeed), FMath::Abs(Speed)));
        Speed = FMath::Sign(Speed) * RetainedSpeed;
    }
    SignedStep = Moved * FMath::Sign(Travel);
    TurnStep = Turn;
}

void ARangeWalker::AdvanceRangeTarget(float DeltaSeconds)
{
    TargetPhase += DeltaSeconds * .50f;
    SetTorsoYaw(30.f * FMath::Sin(TargetPhase));
    ChassisMesh->Pose(DeltaSeconds, TorsoYaw, 0, 0, 0, 0, false, false);
}

void ARangeWalker::Tick(float DeltaSeconds)
{
    CaptureProjectilePose();
    Super::Tick(DeltaSeconds);
    UpdateThermalSignature(DeltaSeconds);
    UpdateWreckage(DeltaSeconds);
    if (bRangeTarget)
    {
        if (ReactorOnline()) AdvanceRangeTarget(DeltaSeconds);
        return;
    }
    const bool bPlayer = IsPlayerControlled();
    if (!bPlayer && !bBotPilot)
    {
        return;
    }

    if (bPlayer) UpdatePilotSystems(DeltaSeconds);
    UpdateJumpJets(DeltaSeconds);
    const bool bLocalPilot = bPlayer && IsLocallyControlled();
    const FRotator Before = bLocalPilot ? GetSightDirection().Rotation() : FRotator::ZeroRotator;
    UpdateDrive(DeltaSeconds);
    UpdateCockpitShake(DeltaSeconds);
    UpdateAim(DeltaSeconds);
    if (bLocalPilot)
    {
        UpdateCockpitTurn(DeltaSeconds, Before);
        UpdateCockpitControls(DeltaSeconds);
    }

    ChassisMesh->Pose(DeltaSeconds, TorsoYaw, WeaponYaw - TorsoYaw, WeaponPitch,
        SignedStep, TurnStep, !Systems.bGrounded, true);
    // Foot placement moves the cockpit in the leg frame, even when the torso looks sideways.
    const FVector GaitOffset = FRotator(0., -TorsoYaw, 0.).RotateVector(ChassisMesh->GetGaitCameraOffset());
    Sight->SetRelativeLocation(SightMount + GaitOffset);
    if (auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>())
    {
        UpdateWeapons(*Range, DeltaSeconds);
    }
    if (bPlayer) UpdateCockpitAlerts();
    UpdateDriveAudio(DeltaSeconds);
    if (ArtView == 1) UpdateArtCamera();
    if (bInspect && !InArtView())
    {
        const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
        const auto* Inspect = GetSelectedContact() ? GetSelectedContact() : (Range ? Range->GetRangeTarget() : nullptr);
        if (Inspect) Inspect->DrawHitVolumes();
    }
}

void ARangeWalker::TeleportSucceeded(bool bIsATest)
{
    Super::TeleportSucceeded(bIsATest);
    if (!bIsATest) PreviousProjectilePose.Frame = MAX_uint64;
}

void ARangeWalker::CaptureProjectilePose()
{
    auto& Previous = PreviousProjectilePose;
    Previous.Frame = GFrameCounter;
    Previous.ArmorHeading = FootFrame->GetComponentQuat() * FRotator(0., TorsoYaw, 0.).Quaternion();
    Previous.Rig = ChassisMesh->GetSkinnedAsset();
    const auto& Pose = ChassisMesh->GetComponentSpaceTransforms();
    Previous.Joints.SetNum(Pose.Num(), EAllowShrinking::No);
    for (int32 I = 0; I < Pose.Num(); ++I)
        Previous.Joints[I] = Pose[I] * ChassisMesh->GetComponentTransform();
    Previous.Mounts.SetNum(FittedModels.Num(), EAllowShrinking::No);
    for (int32 I = 0; I < FittedModels.Num(); ++I)
    {
        const auto* Model = FittedModels[I].Get();
        Previous.Mounts[I] = {Model->GetStaticMesh(), Model->GetComponentTransform()};
    }
}

bool ARangeWalker::HasProjectilePose() const
{
    const auto& Previous = PreviousProjectilePose;
    const auto& Bones = ChassisMesh->GetComponentSpaceTransforms();
    // Respawns, swaps and long teleports have no intervening physical surface.
    return Previous.Frame == GFrameCounter && Previous.Rig.Get() == ChassisMesh->GetSkinnedAsset() &&
        !Bones.IsEmpty() && Previous.Joints.Num() == Bones.Num() &&
        FVector::DistSquared(Previous.Joints[0].GetLocation(), (Bones[0] * ChassisMesh->GetComponentTransform()).GetLocation()) <= FMath::Square(2000.);
}

void ARangeWalker::GetCurrentImpact(const FRangeContact& Contact, double FlightTime, FVector& Point, FVector& Normal) const
{
    if (!HasProjectilePose()) return;
    const auto& Previous = PreviousProjectilePose;
    const FTransform* Earlier = nullptr;
    FTransform Now;
    if (Contact.Surface == ChassisMesh)
    {
        const int32 Bone = ChassisMesh->GetBoneIndex(Contact.Bone);
        if (!Previous.Joints.IsValidIndex(Bone)) return;
        Earlier = &Previous.Joints[Bone];
        Now = ChassisMesh->GetSocketTransform(Contact.Bone);
    }
    else
    {
        const int32 Index = FittedModels.IndexOfByPredicate([&](const auto& Model) { return Model.Get() == Contact.Surface; });
        if (!Previous.Mounts.IsValidIndex(Index) || Previous.Mounts[Index].Mesh.Get() != FittedModels[Index]->GetStaticMesh()) return;
        Earlier = &Previous.Mounts[Index].World;
        Now = Contact.Surface->GetComponentTransform();
    }
    // Place the decal at the same material point on the surface now displayed.
    // Damage, travel distance and the projectile endpoint remain at their actual impact time.
    FTransform AtImpact;
    AtImpact.Blend(*Earlier, Now, FlightTime);
    Point = Now.TransformPosition(AtImpact.InverseTransformPosition(Point));
    Normal = Now.TransformVectorNoScale(AtImpact.InverseTransformVectorNoScale(Normal));
}

bool ARangeWalker::IntersectBody(const FVector& Start, const FVector& End, FTimberWolfSurfaceHit& Hit) const
{
    return IntersectBody(Start, End, Hit, FVector2D(-1., -1.));
}

bool ARangeWalker::IntersectBody(const FVector& Start, const FVector& End, FTimberWolfSurfaceHit& Hit, FVector2D FrameRange) const
{
    Hit = {};
    const auto& Previous = PreviousProjectilePose;
    const bool Moving = FrameRange.X >= 0. && HasProjectilePose();
    bool bHit = Moving ? ChassisMesh->TraceMovingSurface(Start, End, Previous.Joints, FrameRange, Hit) : ChassisMesh->TraceSurface(Start, End, Hit);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(FittedWeaponSurface), true);
    for (int32 Index = 0; Index < FittedModels.Num(); ++Index)
    {
        auto* Model = FittedModels[Index].Get();
        if (!Model->GetStaticMesh() || IsSectionShed(Arsenal.GetLoadout().RegionForMount(Index))) continue;
        FHitResult Impact;
        if (Moving && Previous.Mounts.IsValidIndex(Index) && Previous.Mounts[Index].Mesh.Get() == Model->GetStaticMesh())
        {
            const FTransform& Current = Model->GetComponentTransform();
            const auto Bounds = Model->GetStaticMesh()->GetBounds();
            RangeSurfaceMotion::FHit MovingHit;
            const auto Trace = [&](const FVector& A, const FVector& B, double& Time)
            {
                if (!Model->LineTraceComponent(Impact, Current.TransformPosition(A), Current.TransformPosition(B), Query)) return false;
                Time = Impact.Time;
                return true;
            };
            if (!RangeSurfaceMotion::Trace(Start, End, Previous.Mounts[Index].World, Current, FrameRange, bHit ? Hit.Fraction : 1.,
                Bounds.Origin.Size() + Bounds.SphereRadius, Trace, MovingHit) || (bHit && MovingHit.Time >= Hit.Fraction)) continue;
            Impact.Time = float(MovingHit.Time);
            Impact.ImpactPoint = FMath::Lerp(Start, End, MovingHit.Time);
            Impact.ImpactNormal = MovingHit.Frame.TransformVectorNoScale(Current.InverseTransformVectorNoScale(Impact.ImpactNormal));
        }
        else
        {
            if (!FMath::LineBoxIntersection(Model->Bounds.GetBox(), Start, End, End - Start)) continue;
            if (!Model->LineTraceComponent(Impact, Start, End, Query) || (bHit && Impact.Time >= Hit.Fraction)) continue;
        }
        bHit = true;
        Hit.Fraction = Impact.Time;
        Hit.Point = Impact.ImpactPoint;
        Hit.Normal = Impact.ImpactNormal;
        Hit.Region = Arsenal.GetLoadout().RegionForMount(Index);
        Hit.Surface = Model;
        Hit.Facing = MechChassis::EArmorFacing::Undirected;
        Hit.Bone = ChassisMesh->GetMountPoseBone(MuzzleSockets[Index]);
    }
    if (Moving && bHit && Hit.Facing == MechChassis::EArmorFacing::Undirected)
    {
        const auto Now = FootFrame->GetComponentQuat() * FRotator(0., TorsoYaw, 0.).Quaternion();
        const double T = FMath::Lerp(FrameRange.X, FrameRange.Y, double(Hit.Fraction));
        const auto AtImpact = FQuat::Slerp(Previous.ArmorHeading, Now, T);
        Hit.Facing = MechChassis::GetImpactFacing(AsChassisPoint(AtImpact.UnrotateVector(End - Start)), 0.f);
    }
    return bHit;
}

void ARangeWalker::ResetImpactEffects()
{
    SectionHits = {};
    LaserContacts = {};
    ImpactFX->ClearEffects();
}

void ARangeWalker::PlayBlastImpact(const FRangeContact& Contact)
{
    auto* Receiver = Contact.Walker ? Contact.Walker : this;
    Receiver->ImpactFX->RecordImpact(Armory::LRM20, Contact.Point, Contact.Normal,
        Contact.Surface, Contact.Bone, this, INDEX_NONE);
}

FVector ARangeWalker::GetSightOrigin() const { return Sight->GetComponentLocation(); }
FVector ARangeWalker::GetSightDirection() const { return Torso->GetComponentQuat().RotateVector(FRotator(Pitch, 0., 0.).Vector()); }

FVector ARangeWalker::GetWeaponAimDirection() const
{
    return IsArmLocked() ? GetSightDirection() : GetActorQuat().RotateVector(FRotator(WeaponPitch, WeaponYaw, 0.).Vector());
}

FVector ARangeWalker::GetFiringSightDirection(bool bArm) const
{
    const FVector Axis = bArm ? GetWeaponAimDirection() : GetSightDirection();
    return FRangeJetAim::Direction(Axis, JetAim.Offset);
}

FRangeContact ARangeWalker::TraceSightRay(const ARangeGameMode& Range, const FVector& Axis) const
{
    const FVector Eye = GetSightOrigin();
    return Range.TraceRange(Eye, Eye + Axis * GetSightRange(), this);
}

FRangeContact ARangeWalker::GetAimContact(const ARangeGameMode& Range, bool bArm) const
{
    return TraceSightRay(Range, bArm ? GetWeaponAimDirection() : GetSightDirection());
}

FVector ARangeWalker::GetRegionCenter(ERegion Region) const
{
    // target01..07 follow the spine, forearms and calves in the client's compiled skeleton.
    static const FName Joint[] = {TEXT("Torso"), TEXT("Cockpit"), TEXT("Forearm_L"), TEXT("Forearm_R"),
        TEXT("Shin_L"), TEXT("Shin_R"), TEXT("Torso"), TEXT("Torso")};
    static_assert(UE_ARRAY_COUNT(Joint) == MechChassis::RegionCount);
    const auto Index = MechChassis::ToIndex(Region);
    if (NativeHitModel && NativeHitModel->TargetCenters.IsValidIndex(Index))
        return ChassisMesh->GetComponentTransform().TransformPosition(
            ChassisMesh->GetBindToPose(RangeNativeHull::RegionBones[Index]).TransformPosition(NativeHitModel->TargetCenters[Index]));
    const FVector Rest = AsVector(MechChassis::TargetPoints[Index]);
    return ChassisMesh->GetComponentTransform().TransformPosition(ChassisMesh->GetBindToPose(Joint[Index]).TransformPosition(Rest));
}

FColor ARangeWalker::GetInspectionColor(ERegion Region)
{
    return InspectionColors[static_cast<int32>(Region)];
}

void ARangeWalker::DrawHitVolumes() const
{
    ChassisMesh->DrawSurfaceBounds();
}
