#pragma once

#include "CoreMinimal.h"
#include "ChassisModel.h"
#include "TimberWolfArsenal.h"
#include "RangePilotSystems.h"
#include "RangeCockpitAlerts.h"
#include "MechBotBrain.h"
#include "GameFramework/Pawn.h"
#include "RangeJetAim.h"
#include "RangeSurfaceMotion.h"
#include "RangeWalker.generated.h"

class ARangeCanyonBattle;
class SRangeMechLab;
class SRangeHangar;
class SRangePauseMenu;
class UAudioComponent;
class UCameraComponent;
class USpotLightComponent;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class ACameraActor;
class USoundWave;
class USoundAttenuation;
class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;
class UTimberWolfMeshComponent;
class URangeImpactFXComponent;
class URangeNativeHitModel;
class UInstancedStaticMeshComponent;
class ARangeGameMode;
class ARangeWalker;
struct FRangeContact;
struct FTimberWolfSurfaceHit;

USTRUCT()
struct FRangeBurnTakes
{
    GENERATED_BODY()

    UPROPERTY(Transient) TArray<TObjectPtr<USoundWave>> Waves;
    int32 Next = INDEX_NONE;
    USoundWave* Draw(const FRandomStream& Shuffle);
};

struct FRangeSectionHitFlash
{
    float Armor = 0.f;
    float Structure = 0.f;
};

struct FRangeWeaponGroupStatus
{
    const TCHAR* Name = TEXT("");
    const TCHAR* Mounts = TEXT("");
    int32 Online = 0;
    int32 Installed = 0;
    int32 Ammo = -1;
    float CooldownFraction = 0.f;
    bool bFiring = false;
};

struct FRangeGroupReadiness
{
    int32 Assigned = 0;
    int32 Available = 0;
    int32 Ready = 0;
    float Recharge = 0.f;
};

struct FRangeShot
{
    TWeakObjectPtr<ARangeWalker> Victim;
    double Time = -100.0;
    FVector Impact = FVector::ZeroVector;
    FVector Normal = FVector::ZeroVector;
    FName Bone = NAME_None;
    bool bHitWorld = false;
    bool bHitChassis = false;
    MechChassis::FDamageResult Damage;
    MechChassis::EArmorFacing Facing = MechChassis::EArmorFacing::Undirected;
    int32 Hardpoint = INDEX_NONE;
};

struct FRangeMissile
{
    FVector Start;
    FVector Position;
    FVector Direction;
    FVector LaunchDirection;
    FVector TargetOffset;
    FVector LastWakePoint;
    double Distance = 0.;
    double NextWakeDistance = 0.;
    double LaunchDelay = 0.;
    double ArcHeight = 0.;
    double MetersPerSecond = 0.;
    int32 Hardpoint = INDEX_NONE;
    MechChassis::ERegion GuideRegion = MechChassis::ERegion::Hull;
    TWeakObjectPtr<ARangeWalker> Recipient;
    bool bGuided = false;
    bool bLaunchedGuided = false;
    // Diagnostics only: the tube and the duel host's accepted command and view at launch. Never read by guidance or damage.
    int32 Tube = INDEX_NONE;
    int32 ReleaseCommand = 0;
    double ReleaseView = -1.;
    // A missile may outlive the duel host's history for this particular pilot.
    FVector ReleaseJoint = FVector::ZeroVector;
    int32 ReleaseJointPilot = INDEX_NONE;
    bool bReleaseJoint = false;
};

struct FRangeBolt
{
    FVector Position, Direction;
    double Travel = 0.;
    int32 Mount = INDEX_NONE;
    double LaunchDelay = 0.;
    double NetworkCatchup = 0.;
    int32 ReleaseCommand = 0;
    double ReleaseView = -1.;
    float CanyonIntentDistanceCm = 0.f;
    int8 CanyonAccuracyCohort = -1;  // Weapon family and airborne state at release, for the local battle report.
};

struct FRangeTracer
{
    FVector Start;
    FVector Direction;
    double Reach;
    double Age;
};

struct FRangeMissileWake
{
    FVector Start;
    FVector End;
    double Age;
    float Seed;
};

UCLASS(Config=Game)
class ARangeWalker : public APawn
{
    GENERATED_BODY()
    friend class ARangeDuelWalker;
    friend class FRangeDuelHistory;

public:
    ARangeWalker();
    virtual void PostInitializeComponents() override;
    virtual void BeginPlay() override;
    virtual void BecomeViewTarget(APlayerController* PC) override;
    virtual void EndViewTarget(APlayerController* PC) override;
    virtual void UnPossessed() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    TSharedPtr<SRangeMechLab> GetMechLab() const;
    TSharedPtr<SRangeHangar> GetHangar() const { return Hangar; }
    TSharedPtr<SRangePauseMenu> GetPauseMenu() const { return PauseMenu; }
    bool SetMenuVisibleForBenchmark(bool bVisible);
    void OpenHangarHome();
    bool PrepareSelectedBattleFit();
    virtual void Tick(float DeltaSeconds) override;
    virtual void TeleportSucceeded(bool bIsATest) override;
    virtual void SetupPlayerInputComponent(UInputComponent* Input) override;

    virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
    const FRangePilotSystems& GetSystems() const { return Systems; }
    double GetSupportedSubstepSeconds() const { return SupportedSubstepSeconds; }
    double GetPoweredSubstepSeconds() const { return PoweredSubstepSeconds; }
    bool CanUseSensors() const;
    bool CanOperateWeapons() const;
    bool IsOverridingHeat() const { return bHeatOverride; }
    UTextureRenderTarget2D* GetScopeTexture() const { return ScopeTexture; }
    // Whether the HUD draws the advanced optics panel. The optic captures every frame only while it does.
    bool IsScopePanelShown() const;
    bool HasOpticsMaterial() const { return OpticsInstance != nullptr; }
    bool HasPersonalSensorContact(const ARangeGameMode& Range, const ARangeWalker& Target) const;
    bool IsSensorContact() const;
    bool IsSensorContact(const ARangeWalker* Contact) const;
    ARangeWalker* GetSelectedContact() const { return bTargetSelected ? SelectedContact.Get() : nullptr; }
    int GetContactInfoLevel() const { return TargetScan.ContactLevel; }
    float GetReadoutIntro() const { return TargetScan.IntroFraction(); }
    double GetTargetScanFraction() const { return TargetScan.Fraction; }
    // Target decay: the pilot's selected contact stays tracked, with its scan and readout, for
    // RangeSensors::TargetDecaySeconds after its last sensor return. The hold is personal and is never shared as a spot.
    bool IsContactHeld(const ARangeWalker* Contact) const { return bContactHeld && Contact && Contact == GetSelectedContact(); }
    bool TracksContact(const ARangeWalker* Contact) const { return IsContactHeld(Contact) || IsSensorContact(Contact); }
    void CycleContact(int32 Direction);
    void ClearContact();
    static float StandingHalfHeight();
    double ActualHalfHeight() const;
    // The optional native pilot reads the previous drive sweep, independent of telemetry capture.
    void ObservePilotDriveBlocks() { bObservePilotDriveBlocks = true; }
    const ARangeWalker* RecentPilotDriveBlocker() const;
    void SetSweepRecorder(ARangeCanyonBattle* Battle, int32 Seat);
    static FColor GetInspectionColor(MechChassis::ERegion Region);
    void ConfigureTarget();
    void ResetTarget();
    bool IntersectBody(const FVector& Start, const FVector& End, FTimberWolfSurfaceHit& Hit) const;
    MechChassis::EArmorFacing GetImpactFacing(const FVector& WorldTravel) const;
    MechChassis::FDamageResult ApplyWeaponDamage(MechChassis::ERegion Region, float Amount,
        MechChassis::EArmorFacing Facing = MechChassis::EArmorFacing::Undirected, float SplashFraction = 0.f);
    MechChassis::FDamageResult ApplySurfaceDamage(const FRangeContact& Contact, float Amount, ARangeWalker* Attacker = nullptr, float SplashFraction = 0.f);
    void NotifyWaterFootfall();
    bool HasRangeArt() const;
    const UTimberWolfMeshComponent* GetChassisMesh() const { return ChassisMesh; }
    UTimberWolfMeshComponent* GetChassisMesh() { return ChassisMesh; }
    const URangeImpactFXComponent* GetImpactEffects() const { return ImpactFX; }
    void DrawHitVolumes() const;
    // Wreckage (RangeWreckage.cpp): a lost arm or side torso falls away, and a destroyed chassis goes down.
    bool IsSectionShed(MechChassis::ERegion Region) const { return (ShedSections & MechChassis::RegionBit(Region)) != 0; }
    int32 GetWreckPieceCount() const { return WreckPieces.Num(); }
    int32 GetWreckPiecesAtRest() const;
    bool IsCollapsing() const { return Fall.bActive; }
    bool IsWreckAtRest() const { return Fall.bRest; }
    float GetCollapseAngle() const { return Fall.Angle; }

    bool IsDragonSlayer() const { return Arsenal.GetLoadout().IsDragonSlayer(); }
    bool IsStalker() const { return Arsenal.GetLoadout().IsStalker(); }
    bool HasJumpJets() const
    {
        return Arsenal.GetLoadout().JumpJetCount() > 0;
    }
    virtual const TCHAR* GetChassisLabel() const;
    virtual const TCHAR* GetScanWeapon(int32 Index, bool& bOnline) const;
    bool HasNativeCockpit() const;
    bool IsNativeCockpitVisible() const;
    const URangeNativeHitModel* GetNativeHull() const { return NativeHitModel; }
    const MechChassis::FChassisDamageModel& GetDamageModel() const { return Damage; }
    FRangeSectionHitFlash GetSectionHitFlash(MechChassis::ERegion Region, bool bRear, double AtGameTime) const;
    const FRangeShot& GetLastShot() const { return LastShot; }
    float GetHitConfirmation(bool bArm) const;
    // Incoming combat feedback (RangeIncomingHits.cpp), called where a hostile weapon's damage actually landed on this
    // mech. Only the pilot flying it feels, sees and hears the hit; a duel host forwards it to that pilot.
    void NoteIncomingHit(const Armory::FWeaponDefinition& Weapon, const FVector& Travel);
    // In this pilot's cockpit the impulse shakes the view, a red arc marks the shot's bearing and a hull cue sounds.
    void PresentIncomingHit(const Armory::FWeaponDefinition& Weapon, const FVector& Travel, float Impulse);
    struct FIncomingArc { FVector Travel = FVector::ZeroVector; double Time = 0.; };
    TConstArrayView<FIncomingArc> GetIncomingArcs() const { return IncomingArcs; }
    FRangeGroupReadiness GetGroupReadiness(int32 Group) const;
    float GetSightRange() const { return 600000.f; } // Beyond the diagonal of the canyon survey, in cm.
    FRangeWeaponGroupStatus GetWeaponGroupStatus(int32 Group) const;
    float GetHeatFraction() const { return static_cast<float>(Arsenal.Heat / TimberWolf::HeatSinksFor(Damage).Capacity); }
    bool IsHeatShutdown() const { return Arsenal.Shutdown; }
    float GetMissileRingProgress() const { return MissileRingProgress; }
    float GetMissileLockFraction() const { return LockFraction; }
    // While a complete lock outlasts cover, the sights know only where its contact was last confirmed.
    bool IsMissileLockHeld() const { return bLockHeld && LockFraction >= 1.f; }
    const FVector& GetHeldLockPosition() const { return LockLastSeen; }
    bool HasSelectedTarget() const { return bTargetSelected; }
    int32 GetMissilesInFlight() const { return Missiles.Num(); }
    TConstArrayView<FRangeMissile> GetMissileFlights() const { return Missiles; }
    int32 GetTracersInFlight() const { return Tracers.Num(); }
    bool GetActiveBeamSegment(int32 Mount, FVector& Start, FVector& End) const;
    FVector GetMuzzleLocation(int32 Index) const;
    TOptional<FTransform> GetWeaponSeatTransform(int32 Index, const UStaticMesh* Mesh, const char* ItemId) const;
    UStaticMeshComponent* GetFittedModel(int32 Index) const { return FittedModels.IsValidIndex(Index) ? FittedModels[Index].Get() : nullptr; }
    float GetSpeed() const { return Speed; }
    // True from a cold drop's power-up until Ella finishes "all systems nominal".
    bool IsStartupMovementLocked() const { return bColdStartActive; }
    // True while this pilot is still waiting to begin or finish its drop-in cold start.
    bool IsAwaitingColdStart() const;
    TimberWolf::FDriveCalibration GetDriveCalibration() const
    {
        const auto* Data = Arsenal.GetLoadout().Chassis().StockData;
        auto Drive = Data ? TimberWolf::PortDrive(*Data) : IsDragonSlayer() ? TimberWolf::VictorDrive : TimberWolf::PrimeDrive;
        const double Scale = Arsenal.GetLoadout().EngineSpeedScale();
        Drive.Forward *= Scale;
        Drive.Reverse *= Scale;
        return Drive;
    }
    float GetSpeedFraction() const { return Speed / (Speed < 0.f ? GetDriveCalibration().Reverse : GetDriveCalibration().Forward); }
    TimberWolf::FAimAxis GetYawAxis() const
    {
        const auto* Data = Arsenal.GetLoadout().Chassis().StockData;
        return Data ? TimberWolf::PortAxis(Data->Yaw) : IsDragonSlayer() ? TimberWolf::VictorYaw : TimberWolf::YawAxis;
    }
    TimberWolf::FAimAxis GetPitchAxis() const
    {
        const auto* Data = Arsenal.GetLoadout().Chassis().StockData;
        return Data ? TimberWolf::PortAxis(Data->Pitch) : IsDragonSlayer() ? TimberWolf::VictorPitch : TimberWolf::PitchAxis;
    }
    float GetThrottle() const { return Throttle; }
    bool UsesThrottleDecay() const { return bThrottleDecay; }
    float GetTorsoYaw() const { return TorsoYaw; }
    float GetZoom() const;
    float GetCockpitVerticalFov() const;
    void SaveCockpitVerticalFov(float Degrees);
    static constexpr int32 MinUserFov = 40, MaxUserFov = 100;
    float GetAimSensitivity() const { return AimSensitivity; }
    bool IsArmLocked() const { return bArmLocked != bInvertArmLock; }
    bool IsFreeLooking() const { return bFreeLook; }
    bool InArtView() const { return ArtView != 0; }
    bool IsPilotListenerInCockpit() const
    {
        return IsPlayerControlled() && IsLocallyControlled() && !Systems.bThirdPerson && !Systems.bSpectator && !InArtView();
    }
    bool ShowInspection() const { return bInspect; }
    // A local spectator may watch from this pilot's seat without possessing the walker (the Canyon battle's free camera). The
    // cockpit interior and the opened hull then follow that viewer as they follow a seated pilot.
    void SetSeatObserver(APlayerController* Viewer);
    FVector GetSightOrigin() const;
    FVector GetSightDirection() const;
    FVector GetWeaponAimDirection() const;
    FVector GetFiringSightDirection(bool bArm) const;
    FRangeContact TraceSightRay(const ARangeGameMode& Range, const FVector& Axis) const;
    FRangeContact GetAimContact(const ARangeGameMode& Range, bool bArm) const;
    FVector GetRegionCenter(MechChassis::ERegion Region) const;

private:
    FRangePilotSystems Systems;
    TSharedPtr<SRangeMechLab> MechLab;
    TSharedPtr<SRangeHangar> Hangar;
    TSharedPtr<SRangePauseMenu> PauseMenu;
    bool bCursorBeforeMenu = false;
    bool bWorldRenderingDisabledBeforeHangar = false;
    bool bWorldRenderingDisabledBeforeBenchmark = false;
    bool bUseSelectedMapOnApply = false;
    void DeployFromHangar();
    void EnterTrainingRange(FName Destination);
    bool EquipHangarFit(const Armory::FLoadout& Fit);
    void QuitTraining();
    void ExitFromPause();
    ERangePage PageBeforeLab = ERangePage::Cockpit;
    bool ShowMenu(APlayerController& PC, ERangePage Page);
    void HideMenu();
    void ApplyMechLab(const Armory::FLoadout& Fit);
    void CancelMechLab();
    void LoadPilotFit();
    bool bHeatOverride = false;
    bool bAnnouncedOverrideDamage = false;
    bool bEnteredWaterThisDrop = false;
    float SkinTemperature = .64f;
    int32 LastThermalStencil = -1;
    void UpdateThermalSignature(float Dt);
    UPROPERTY() TObjectPtr<USpotLightComponent> CockpitLight;
    UPROPERTY() TObjectPtr<USceneCaptureComponent2D> Scope;
    UPROPERTY() TObjectPtr<UTextureRenderTarget2D> ScopeTexture;
    UPROPERTY() TObjectPtr<UMaterialInterface> OpticsMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> OpticsInstance;
    UPROPERTY() TObjectPtr<UInputComponent> PageInput;
    UPROPERTY() TObjectPtr<UInputComponent> ObserverInput;
    TArray<FRangeStrike> Strikes;
    FVector ObserverPosition = FVector::ZeroVector;
    FRotator ObserverRotation = FRotator::ZeroRotator;
    float ObserverForward = 0.f, ObserverRight = 0.f, ObserverUp = 0.f;
    float ObserverRadius = 1800.f;
    bool bObserverBoost = false;
    bool bObserverRising = false, bObserverFalling = false;
    FVector FloorNormal = FVector::UpVector;
    FVector SteepSlideNormal = FVector::ZeroVector;
    FVector CreaseSlideVelocity = FVector::ZeroVector;
    double SupportedSubstepSeconds = 0., PoweredSubstepSeconds = 0.;
    UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> JetPlumes;
    UPROPERTY() TObjectPtr<UAudioComponent> JetLoop;
    UPROPERTY() TObjectPtr<UAudioComponent> JetValve;
    UPROPERTY(Transient) TObjectPtr<USoundWave> JetIgnition;
    UPROPERTY(Transient) TObjectPtr<USoundWave> JetCutoff;
    UPROPERTY() TObjectPtr<USoundAttenuation> EquipmentAttenuation;
    UPROPERTY(Transient) TObjectPtr<USoundWave> CoolantCockpitSound;
    UPROPERTY(Transient) TObjectPtr<USoundWave> CoolantExteriorSound;
    UPROPERTY(Transient) TObjectPtr<USoundWave> UavLaunchSound;
    bool bJetAudioActive = false;
    UPROPERTY() TObjectPtr<UAudioComponent> ReactorLoop;
    UPROPERTY() TObjectPtr<UAudioComponent> DriveLoop;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> ComputerLoop;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> YawMotor;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> PitchMotor;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> PowerMotor;
    UPROPERTY(Transient) TObjectPtr<USoundWave> PowerUpSound;
    UPROPERTY(Transient) TObjectPtr<USoundWave> PowerDownSound;
    ERangePower LastDrivePower = ERangePower::Online;
    float LastAudioYaw = 0.f, LastAudioPitch = 0.f;
    float DriveLoad = 0.f;
    void SetupDriveAudio();
    void InitDriveAudio();
    void SetDriveAudioForChassis(bool bVictor);
    void PlayContactVoice(bool bSwitch);
    void UpdateLockSound(float Previous);
    void PlayTargetCue(bool bVoice, FName Cue, float Gain);
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> TargetVoice;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> MissileTone;
    UPROPERTY(Transient) TMap<FName, TObjectPtr<USoundWave>> TargetSounds;
    FRangeCockpitAlertState CockpitAlerts;
    // The first time a pilot is seated after dropping in, the mech starts cold and Ella reads the full
    // startup report. The legs and jets stay locked until it ends; later restarts are silent.
    bool bColdStartDone = false;
    bool bColdStartActive = false;
    double ColdStartBegan = 0.;
    double ColdStartDeadline = 0.;
    bool WantsColdStart() const;
    void BeginColdStart();
    void ReleaseColdStart(const TCHAR* Reason);
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> CockpitAlertVoice;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> CockpitHeatWarning;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> CockpitOverheatVent;
    UPROPERTY(Transient) TMap<FName, TObjectPtr<USoundWave>> CockpitAlertSounds;
    void QueueGaussAmmoVoice(int32 RoundsFired);
    void UpdateCockpitAlerts();
    void ResetCockpitAlerts();
    void PlayCockpitAlert(FName Name, bool bVoice, float Gain);
    void UpdateCabinAudio(float Dt);
    void UpdateDriveAudio(float Dt);
    void SetMenuAudioPaused(bool bPaused);
    TArray<TWeakObjectPtr<UAudioComponent>> MenuPausedAudio;
    void SilenceDriveAudio();
    void SetupJumpJets();
    void UpdateJumpJets(float Dt);
    bool FindSupport(float Depth, FHitResult& Hit) const;
    // Non-owning, set only for seats selected by the optional match recorder.
    TWeakObjectPtr<ARangeCanyonBattle> SweepRecorder;
    int32 SweepSeat = INDEX_NONE;
    bool bObservePilotDriveBlocks = false;
    TWeakObjectPtr<ARangeWalker> PilotDriveBlocker;
    uint64 PilotDriveBlockFrame = 0;
    void SweepWalker(const TCHAR* Phase, const FVector& Delta, FHitResult* Hit = nullptr);
    float MoveChassis(const FVector& Delta, bool* bRisingAlongSlope = nullptr);
    bool SetPilotChassis(const Armory::FLoadout& Fit);
    void SetupPilotComponents();
    void InitPilotSystems();
    void SetupPilotInput(UInputComponent* Input);
    void BindPilotAction(UInputComponent* Input, const TCHAR* Name, EPilotAction Action, bool bRelease = false);
    void ExecutePilotAction(EPilotAction Action, bool bPressed);
    void ResetPilotSystems();
    void ClearPilotInput();
    void UpdatePilotSystems(float Dt);
    void UpdateTrainingEquipment(float Dt);
    void UpdateThreat(float Dt, ARangeWalker& Target);
    void RearmMissileDefense();
    bool TryInterceptMissile(const FVector& Position);
    void UseConsumable(int32 Slot);
    void UpdateStrikes(float Dt, const ARangeGameMode& Range);
    void SetPage(ERangePage Next);
    void SetOptic(ERangeOptic Next);
    void ToggleAdvancedZoom();
    void SetScope(bool bEnabled);
    // Follows IsScopePanelShown. Called on input and page changes and when updating the local camera.
    void SyncScopeCapture();
    bool bBenchmarkCamera = false; // The Canyon benchmark flythrough owns the camera and hides the HUD.
    void UpdateScopeFov();
    void SetZoomIndex(int32 Index);
    void SetSpectator(bool bEnabled);
    void ObserverYaw(float Value);
    void ObserverPitch(float Value);
    void MoveObserverForward(float Value) { ObserverForward = Value; }
    void MoveObserverRight(float Value) { ObserverRight = Value; }
    void Notice(const FString& Text);
    bool ReactorOnline() const;
    float InternalDamage(MechChassis::ERegion Region, float Amount);
    UPROPERTY() TObjectPtr<UStaticMeshComponent> NativeInterior;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> NativePilotStick;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> NativePilotThrottle;
    int32 InteriorGlassSlot = INDEX_NONE;
    FVector2D PendingCockpitAim = FVector2D::ZeroVector;
    FVector2D CockpitStickPosition = FVector2D::ZeroVector;
    float CockpitLeverPosition = 0.f;
    void SetupCockpitControls();
    void InstallPilotInterior(UStaticMesh* Interior, bool bVictor);
    void SetPilotInteriorVisible(bool bVisible);
    void UpdateCockpitControls(float DeltaSeconds);
    UPROPERTY() TObjectPtr<URangeNativeHitModel> NativeHitModel;
    UPROPERTY() TObjectPtr<USceneComponent> FootFrame;
    UPROPERTY() TObjectPtr<USceneComponent> Torso;
    UPROPERTY() TObjectPtr<UCameraComponent> Sight;
    UPROPERTY() TObjectPtr<ACameraActor> ArtCamera;
    UPROPERTY() TObjectPtr<UInputComponent> ArtInput;
    int32 ArtView = 0;
    float ArtAzimuth = 0.f;
    float ArtElevation = 0.f;
    float ArtRadius = 0.f;
    void CycleArtView();
    void UpdateArtCamera();
    void OrbitYaw(float Value);
    void OrbitPitch(float Value);
    void ArtCloser();
    void ArtFarther();
    UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> FittedModels;
    UPROPERTY() TArray<TObjectPtr<UStaticMesh>> WeaponModels;
    UPROPERTY() TMap<FName, TObjectPtr<UStaticMesh>> RackModels;
    UPROPERTY() TObjectPtr<UStaticMesh> AMSModel;
    UPROPERTY() TArray<TObjectPtr<USoundWave>> ChargeSounds;
    UPROPERTY() TArray<TObjectPtr<USoundWave>> HoldSounds;
    UPROPERTY() TArray<TObjectPtr<USoundWave>> CancelSounds;
    UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> WeaponBeams;
    UPROPERTY() TArray<TObjectPtr<UAudioComponent>> WeaponEmitters;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> MissileCasings;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> MissileNoses;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> MissileFins;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> TracerCores;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> FlightSprites;
    UPROPERTY() TObjectPtr<class UPointLightComponent> MuzzleFlashLight;

    // A short-lived afterimage of flight that actually occurred. The simulation has already retired the bolt.
    struct FCompletedWeaponTrail
    {
        FVector Start, End;
        TimberWolf::EWeapon Weapon;
        double EndTime;
    };
    TArray<FCompletedWeaponTrail> CompletedWeaponTrails;

    struct FMuzzleBlast
    {
        int32 Mount = INDEX_NONE;
        FVector Direction = FVector::ForwardVector;
        double StartTime = -10.;
        TimberWolf::EWeapon Weapon = TimberWolf::EWeapon::AC5;
        float Seed = 0.f;
    };
    TArray<FMuzzleBlast> MuzzleBlasts;
    void TriggerMuzzleBlast(int32 Mount, const FVector& Direction);

    UPROPERTY(VisibleAnywhere, Category="Chassis") TObjectPtr<UTimberWolfMeshComponent> ChassisMesh;
    UPROPERTY() TObjectPtr<URangeImpactFXComponent> ImpactFX;
    struct FLaserContact
    {
        TWeakObjectPtr<USceneComponent> Surface;
        FName Bone;
        double Burn = -1.;
        bool bHit = false;
    };
    std::array<FLaserContact, TimberWolf::Hardpoints.size()> LaserContacts{};
    void ResetImpactEffects();
    void PlayBlastImpact(const FRangeContact& Contact);
    float SignedStep = 0.f;
    float TurnStep = 0.f;
    UPROPERTY() TArray<TObjectPtr<USoundWave>> FiringSounds;
    UPROPERTY() TArray<TObjectPtr<USoundWave>> RightArmFiringSounds;
    UPROPERTY(Transient) TArray<TObjectPtr<USoundWave>> ClassicFiringSounds;
    UPROPERTY(Transient) TArray<TObjectPtr<USoundWave>> RightClassicFiringSounds;
    UPROPERTY(Transient) TArray<FRangeBurnTakes> AlternateBurnTakes;
    UPROPERTY(Transient) TArray<TObjectPtr<USoundWave>> LastRoundSounds;
    FRandomStream BurnShuffle;
    USoundWave* GetMountFiringSound(int32 Index, TimberWolf::EWeapon Weapon, bool bLastRound = false) const;
    void ConfigureMountFiringSound(int32 Index, TimberWolf::EWeapon Weapon);
    USoundWave* GetAMSFiringSound(int32 Index) const;
    USoundWave* StartBurnSound(int32 Index, TimberWolf::EWeapon Weapon);
    void RefreshBurnTakes();
    void LoadClassicWeaponSounds();
    void ToggleClassicLaserLayer();

    UPROPERTY(Config) float CockpitVerticalFov = 60.f;
    UPROPERTY(Config) float ThrottleRate = 0.95f;
    UPROPERTY(Config) bool bThrottleDecay = true;
    UPROPERTY(Config) float AimSensitivity = 0.03f;
    UPROPERTY(Config) bool bArmLocked = true;
    // Free-arm torso follower time constant in seconds. Locked aim uses actuator slew directly.
    UPROPERTY(Config) float AimLagSeconds = 0.14f;
    // Climbing: PGI's Large movement archetype loses no speed below 25 degrees and all of it at 45.
    UPROPERTY(Config) float SlopeSlowDegrees = 25.f;
    UPROPERTY(Config) float SlopeStopDegrees = 52.f;
    // The client names these settings without publishing their values. Both are provisional: the share of
    // top speed a blocker takes off each second, and the turn rate left on one leg.
    UPROPERTY(Config) float PowerFalloffPerSecond = 2.f;
    UPROPERTY(Config) float LimpTurnScale = .5f;
    // Degrees the view swings for one unit of weapon impulse. The impulses are the client's; this scale is authored.
    UPROPERTY(Config) float CockpitShakeDegrees = 4.5f;

    MechChassis::FChassisDamageModel Damage;
    struct FHitPulse
    {
        double Start = -1.;
        void Record(double Now);
        float Strength(double Now) const;
    };
    struct FSectionHits
    {
        FHitPulse FrontArmor;
        FHitPulse RearArmor;
        FHitPulse Structure;
    };
    std::array<FSectionHits, MechChassis::RegionCount> SectionHits{};
    FRangeJetAim JetAim;
    struct FBeamJetAim
    {
        uint32 Ascent = 0;
        FVector2D Offset = FVector2D::ZeroVector;
    };
    std::array<FBeamJetAim, TimberWolf::Hardpoints.size()> BeamJetAim{};
    FRangeShot LastShot;
    double LastArmConfirmation = -100.;
    double LastTorsoConfirmation = -100.;
    double HitFeedbackTimerStart = -100.;
    TimberWolf::FArsenal Arsenal;
    TArray<FName> MuzzleSockets;
    TArray<FString> WeaponNames;
    TArray<FRangeMissile> Missiles;
    TArray<FRangeBolt> Bolts;
    TArray<FRangeTracer> Tracers;
    TArray<FRangeMissileWake> MissileWakes;
    std::array<int32, TimberWolf::Hardpoints.size()> TubeIndexes{};
    std::array<TArray<FName>, Armory::SocketCount> MissileMouths;
public:
    // Six editable groups over the fitted mounts. The matrix cursor tracks their physical stations.
    const TimberWolf::FArsenal& GetArsenal() const { return Arsenal; }
    bool CanUseMissileDefense() const;
    void RefreshFittedWeapons();
    void RefreshAudioTrack();
    const FString& GetMountedWeaponName(int32 Mount) const
    {
        static const FString Empty;
        return WeaponNames.IsValidIndex(Mount) ? WeaponNames[Mount] : Empty;
    }
    bool IsMountOnline(int32 Mount) const { return MountOnline(Mount); }
    int32 GetGroupCursorMount() const { return GroupCursorMount; }
    int32 GetGroupCursorGroup() const { return GroupCursorGroup; }
    bool IsGroupTriggered(int32 Group) const;
    void ResetWeaponGroupsToFactory();
    void RestoreOwnedWeaponGroups(int32 OwnedId);

    // Bot pilot (RangeBot.cpp). A bot walker runs the same drive, aim, jet and weapon updates as
    // the player's; ApplyBotCommand only writes the inputs a pilot's controls would.
    bool EquipBattleFit(const Armory::FLoadout& Fit, const TimberWolf::FGroupSetup& Groups, bool bLoaner = true);
    void EnableBotPilot();
    bool IsBotPilot() const { return bBotPilot; }
    // Mirror a cold-starting pilot's startup lock and power state so bots power up alongside the player.
    void SyncBotStartup(bool bHold, ERangePower Power);
    void ApplyBotCommand(const MechBot::FCommand& Command);
    MechBot::FSelf GetBotInstruments() const;
    MechBot::FTargetView ObserveBotTarget(ARangeWalker* Enemy);

private:
    bool bBotPilot = false;
    bool bBattleLoaner = false;
    unsigned BotTriggerMask = 0;
    uint64 BotChargedReleaseMounts = 0;
    uint64 BotPrecisionVolleyMounts = 0;
    bool bBotReleasePrecisionVolley = false;
    double BotAimDistanceCm = 0.;
    bool bBotStabilizeAimYaw = false;
    uint16 HeldFireSlots = 0;
    int32 GroupCursorMount = 0;
    int32 GroupCursorGroup = 1;
    mutable FString GroupMountLabels[TimberWolf::GroupCount];
    unsigned SlotTrigger(int32 Slot) const;
    unsigned HeldTriggerMask() const;
    void MoveGroupCursor(int32 Mounts, int32 Groups);
    void AssignCursorMount();
    void ToggleCursorChain();
    void SavePilotWeaponGroups() const;
    bool bTargetSelected = false;
    double TagExpires = -1.;
    double NarcExpires = -1.;
    bool SharesDesignation(const ARangeWalker* Target) const;
    RangeSensors::FTargetScan TargetScan;
    float ContactLostSeconds = 0.f;
    bool bContactHeld = false;
    bool DecaysLostContact() const;
    mutable uint64 SensorSightFrame = MAX_uint64;
    mutable TMap<TWeakObjectPtr<const ARangeWalker>, bool> SensorSight;
    bool HasDirectSensorSight(const ARangeGameMode& Range, const ARangeWalker& Target) const;
    using FContactOrder = TArray<ARangeWalker*, TInlineAllocator<8>>;
    FContactOrder RankedSensorContacts() const;
    TWeakObjectPtr<ARangeWalker> LastManualPriority;
    struct FContactMemory { double Seconds; double LastSelected; };
    TMap<TWeakObjectPtr<ARangeWalker>, FContactMemory> ContactMemory;
    void SetContact(ARangeWalker* Contact);
    double SensorRangeCm() const;
    float MissileRingProgress = 0.f;
    float LockFraction = 0.f;
    // A complete missile lock outlasts cover for LockDecayLeft seconds. While it is held the sights show it
    // where the contact stood when a sensor last had it.
    float LockDecayLeft = 0.f;
    bool bLockHeld = false;
    FVector LockLastSeen = FVector::ZeroVector;
    void DropMissileLock();
    bool InDirectSensorRange(const FVector& Point) const;
    TimberWolf::FMountDispersion Dispersion;
    FVector SightMount = FVector::ZeroVector;
    void UpdatePilotCockpitView(const APlayerController* Viewer);
    TWeakObjectPtr<APlayerController> SeatObserver;
    UPROPERTY() TObjectPtr<UInputComponent> SeatOpticsInput;
    float DriveInput = 0.f;
    float SteerInput = 0.f;
    float Throttle = 0.f;
    float Speed = 0.f;
    TOptional<float> AirTravelYaw;
    float LimpSpeedLimitKph = 15.f;
    float TorsoYaw = 0.f;
    float Pitch = 0.f;
    float DesiredYaw = 0.f;
    float DesiredPitch = 0.f;
    float WeaponYaw = 0.f;
    float WeaponPitch = 0.f;
    double LegGoalHeading = 0.;
    bool bAligningLegs = false;
    bool bWaitForThrottleRelease = false;
    bool bThrottlePreset = false;
    bool bInvertArmLock = false;
    bool bFreeLook = false;
    float LookYaw = 0.f;
    float LookPitch = 0.f;
    int32 ZoomIndex = 0;
    float TargetPhase = 0.f;
    bool bRangeTarget = false;
    friend class ARangeCataphractTarget;
    virtual void AdvanceRangeTarget(float DeltaSeconds);
    bool bInspect = false;
    TWeakObjectPtr<ARangeWalker> SelectedContact;

    void Drive(float Value);
    void Steer(float Value);
    void AimYaw(float Value);
    void AimPitch(float Value);
    void SetTorsoYaw(float Value);
    void UpdateDrive(float DeltaSeconds);
    float EngineMobilityScale() const;
    void UpdateAim(float DeltaSeconds);
    FVector2D PendingLockedMouse = FVector2D::ZeroVector; // Mouse degrees accumulated between simulation steps.
    void ConsumeLockedMouse(float StepSeconds, int32 StepsRemaining = 1);
    // Cockpit shake (RangeCockpitShake.cpp): pitch, yaw and roll of the view about the sights, in degrees.
    FVector ShakeAngle = FVector::ZeroVector;
    FVector ShakeRate = FVector::ZeroVector;
    float ShakeFall = 0.f;
    FRandomStream ShakeStream{457};
    void ShakeCockpit(float Impulse, const FVector& WorldPush);
    TArray<FIncomingArc, TInlineAllocator<8>> IncomingArcs; // World travel and time of recent incoming hits.
    double LastHullCue = -100.;
    void UpdateCockpitShake(float Dt);
    FVector2D CockpitTurn = FVector2D::ZeroVector; // Yaw and pitch applied to the rendered view.
    void UpdateCockpitTurn(float Dt, const FRotator& Before);
    void FullStop();
    void SelectThrottlePreset(int32 Step);
    void CenterTorso();
    void AlignLegs();
    void ToggleArmLock();
    void SyncArmLock();
    void HoldArmLock();
    void ReleaseArmLock();
    void StartFreeLook();
    void EndFreeLook();
    void CycleZoom();
    void SetupWeaponComponents();
    void SetupWeaponInput(UInputComponent* Input);
    void PressGroup(int32 Slot);
    void ReleaseGroup(int32 Slot);
    bool MountOnline(int32 Index) const;
    void UpdateWeapons(ARangeGameMode& Range, float Seconds);
    void SelectTarget();
    void ChangeTargetRange();
    void LaunchMissile(const ARangeGameMode& Range, int32 Index,
        const FRangeContact& SightContact, const FVector& SightAxis, double Delay);
    friend class ARangeGameMode;
    void UpdateBolts(const ARangeGameMode& Range, float Seconds);
    void UpdateMissiles(const ARangeGameMode& Range, float Seconds);
    void UpdateWeaponVisuals(float Seconds);
    void ResetWeaponTravel();
    void RecordImpact(const FRangeContact& Contact, int32 Index, float Amount, double FlightTime = -1.);
    void ToggleInspection();
    void ResetDrill();
    void RestorePilotChassis();
    void UpdateDamagedSections(uint8 ChangedRegions, const std::array<MechChassis::FRegionHealth, MechChassis::RegionCount>& Previous);
    void PaintRegion(MechChassis::ERegion Region);

    // A piece that has left the chassis: a second skin drawing only that piece, thrown clear in the pose it
    // left in. It tumbles as a box about its centre, lands flat on its thinnest side and stays until repair.
    struct FWreckPiece
    {
        MechChassis::ERegion Region = MechChassis::ERegion::Hull;
        FQuat StartRotation = FQuat::Identity; // Of the skin when the piece broke away.
        FVector LocalCenter = FVector::ZeroVector;
        FVector Extent = FVector::ZeroVector;
        FVector Position = FVector::ZeroVector; // Of the centre, in the world.
        FVector Velocity = FVector::ZeroVector;
        FVector Spin = FVector::ZeroVector; // Radians a second about its own direction.
        FQuat Rotation = FQuat::Identity; // Turned through since it broke away.
        FQuat SettleFrom = FQuat::Identity;
        FQuat SettleTo = FQuat::Identity;
        double Floor = 0.;
        float Age = 0.f;
        float Settle = 0.f;
        float NextSmoke = 0.f;
        bool bBounced = false;
        bool bDown = false;
        bool bRest = false;
    };
    // A destroyed chassis buckles at the knees, tips over away from the blow and comes to rest on its hull.
    struct FWreckFall
    {
        FVector Toward = FVector::ForwardVector; // Level, in the legs' frame.
        float RestAngle = 84.f;
        float Angle = 0.f;
        float Age = 0.f;
        float FloorOffset = 0.f;
        float NextSmoke = 0.f;
        int32 Bursts = 0;
        int32 Lead = 0;
        bool bActive = false;
        bool bSeated = false;
        bool bLanded = false;
        bool bRest = false;
    };
    UPROPERTY(Transient) TArray<TObjectPtr<UTimberWolfMeshComponent>> WreckMeshes;
    TArray<FWreckPiece> WreckPieces;
    FWreckFall Fall;
    FVector WreckBlow = FVector::ZeroVector; // The way the last hit on the skin was travelling.
    uint8 ShedSections = 0;
    int32 WreckSerial = 0;
    void UpdateWreckage(float Dt);
    void ResetWreckage();
    void ShedSection(MechChassis::ERegion Region);
    void UpdateWreckPieces(float Dt);
    void BeginCollapse();
    void UpdateCollapse(float Dt);
    void PoseWreck();
    double FindWreckFloor(const FVector& Above, double Fallback) const;
    bool IntersectBody(const FVector& Start, const FVector& End, FTimberWolfSurfaceHit& Hit, FVector2D FrameRange) const;
    void CaptureProjectilePose();
    bool HasProjectilePose() const;
    void GetCurrentImpact(const FRangeContact& Contact, double FlightTime, FVector& Point, FVector& Normal) const;
    FRangeSurfacePose PreviousProjectilePose;
};
