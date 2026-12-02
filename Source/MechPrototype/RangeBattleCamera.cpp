#include "RangeBattleCamera.h"

#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageWriteQueue.h"
#include "ImageWriteTask.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RangeWalker.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "UnrealClient.h"

namespace
{
constexpr int32 MaxPendingImageWrites = 16;
constexpr double FloorClearanceCm = 300.;
constexpr double WallPullbackCm = 140.;
constexpr double MinCloseCameraDistCm = 1800.;
constexpr double HardCutDistanceCm = 4200.;
constexpr double DefaultMechHalfHeightCm = 720.;

FString StripOuterQuotes(FString Text)
{
    Text.TrimStartAndEndInline();
    if (Text.Len() >= 2 && Text[0] == TEXT('"') && Text[Text.Len() - 1] == TEXT('"'))
        return Text.Mid(1, Text.Len() - 2);
    return Text;
}
}

ARangeBattleCamera::ARangeBattleCamera()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    // Tick after walkers, weapon beams/bolts, and ARangeGameMode (TG_PostPhysics) update poses for this frame.
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;

    if (UCameraComponent* Cam = GetCameraComponent())
    {
        Cam->SetConstraintAspectRatio(false);
        Cam->SetFieldOfView(68.f);
    }
}

void ARangeBattleCamera::StartCoverage(const TArray<ARangeWalker*>& Walkers, int32 TeamSize)
{
    if (bCoverageActive && !bFinished)
        FinishCoverage();

    bFinished = false;
    bCoverageActive = true;
    bCameraPoseInitialized = false;
    bPendingHardCut = true;
    bMenuCollapsed = false;
    Tracked.Reset();
    FrameManifestLines.Reset();

    BattleTeamSize = TeamSize > 0 ? TeamSize : FMath::Max(1, Walkers.Num() / 2);

    const UWorld* World = GetWorld();
    const double Now = World ? World->GetTimeSeconds() : 0.;
    CoverageStartGameTime = Now;
    CoverageStartWallTime = FPlatformTime::Seconds();
    ShotStartedTime = Now;
    LastJumpCutTime = Now - 10.;
    LastCapturedGameTime = Now - 10.;
    OrbitPhaseRad = 0.;
    PreferredSideSign = 1.;
    FocalIndex = INDEX_NONE;
    LastHeroTeam = 0;

    CameraModeOverride.Reset();
    FParse::Value(FCommandLine::Get(), TEXT("CanyonBattleCameraMode="), CameraModeOverride);
    CameraModeOverride = StripOuterQuotes(CameraModeOverride).ToLower();

    FovOverride = 0.f;
    float ParsedFov = 0.f;
    if (FParse::Value(FCommandLine::Get(), TEXT("CanyonBattleFov="), ParsedFov) && ParsedFov >= 25.f && ParsedFov <= 115.f)
        FovOverride = ParsedFov;

    for (int32 Idx = 0; Idx < Walkers.Num(); ++Idx)
    {
        ARangeWalker* W = Walkers[Idx];
        if (!IsValid(W)) continue;
        FTrackedWalker Entry;
        Entry.Walker = W;
        Entry.OriginalSeat = Idx;
        Entry.Team = Idx < BattleTeamSize ? 0 : 1;
        Entry.bAlive = IsWalkerAlive(W);
        Entry.LastTotalHealth = ComputeTotalHealth(*W);
        Entry.CachedLocation = W->GetActorLocation();
        Entry.HalfHeight = FMath::Clamp(W->ActualHalfHeight(), 480., 950.);
        Entry.LastGroundZ = Entry.CachedLocation.Z - Entry.HalfHeight;
        Tracked.Add(Entry);
    }

    if (CameraModeOverride == TEXT("overview"))
        CurrentShotMode = EBattleShotMode::BattleGroupOverview;
    else if (CameraModeOverride == TEXT("action") || CameraModeOverride == TEXT("chase"))
        CurrentShotMode = EBattleShotMode::ActionOverShoulder;
    else
        CurrentShotMode = EBattleShotMode::OpeningEstablish;

    if (UCameraComponent* Cam = GetCameraComponent())
    {
        Cam->SetConstraintAspectRatio(false);
        Cam->SetFieldOfView(FovOverride > 0.f ? FovOverride : 68.f);
    }

    if (GEngine && World)
    {
        GEngine->Exec(GetWorld(), TEXT("DisableAllScreenMessages"));
        bDisabledScreenMessages = true;
    }

    EnsureCleanSpectatorView();
    SetupFrameCapture();

    // Place camera immediately so frame 0 has a valid battle composition.
    UpdateWalkerMetrics(0.f, Now);
    FocalIndex = FindBestActionWalker(0, INDEX_NONE);
    FVector InitialEye, InitialFocus;
    float InitialFov = 68.f;
    ComputeShotPose(Now, InitialEye, InitialFocus, InitialFov);
    ApplyCameraPose(0.f, InitialEye, InitialFocus, InitialFov, true);
    bPendingHardCut = false;

    SetActorTickEnabled(true);
    UE_LOG(LogTemp, Display, TEXT("CanyonBattleCamera | started | walkers=%d team_size=%d capture=%d fps=%.1f dir=%s"),
        Tracked.Num(), BattleTeamSize, bCaptureEnabled ? 1 : 0, CaptureFps, *CaptureDirectory);
}

void ARangeBattleCamera::FinishCoverage()
{
    if (bFinished) return;
    bFinished = true;
    bCoverageActive = false;
    SetActorTickEnabled(false);

    UWorld* World = GetWorld();

    if (bCaptureEnabled)
    {
        // Let any in-flight render-thread screenshot callback settle before finalizing.
        const bool bWasInFlight = bCaptureInFlight;
        if (bCaptureInFlight)
        {
            FlushRenderingCommands();
            if (bCaptureInFlight && FScreenshotRequest::IsScreenshotRequested())
                FScreenshotRequest::Reset();
        }

        // Unbind screenshot delegate before doing a synchronous final viewport readback.
        if (OnScreenshotHandle.IsValid())
        {
            UGameViewportClient::OnScreenshotCaptured().Remove(OnScreenshotHandle);
            OnScreenshotHandle.Reset();
        }

        // Capture a final closing frame if none was captured yet, a request was still pending,
        // or game time advanced since the last capture.
        const double Now = World ? World->GetTimeSeconds() : 0.;
        const bool bNeedFinalFrame = CapturedFrameCount == 0 || bWasInFlight || (Now - LastCapturedGameTime) >= (0.25 / CaptureFps);
        if (bNeedFinalFrame && World && FApp::CanEverRender() && !GUsingNullRHI && GDynamicRHI)
        {
            if (UGameViewportClient* GameViewport = World->GetGameViewport())
            {
                if (FViewport* Viewport = GameViewport->Viewport)
                {
                    const FIntPoint Size = Viewport->GetSizeXY();
                    if (Size.X > 0 && Size.Y > 0)
                    {
                        EnsureCleanSpectatorView();
                        TArray<FColor> FinalPixels;
                        if (Viewport->ReadPixels(FinalPixels) && FinalPixels.Num() == Size.X * Size.Y)
                        {
                            const FString FinalFilename = CaptureDirectory /
                                FString::Printf(TEXT("frame_%06d.%s"), RequestedFrameIndex, *CaptureExtension);
                            const FString FocusLabel = (Tracked.IsValidIndex(FocalIndex) && Tracked[FocalIndex].Walker.IsValid())
                                ? FString(Tracked[FocalIndex].Walker->GetChassisLabel())
                                : TEXT("Frontline");
                            const int32 FinalFocalSeat = (Tracked.IsValidIndex(FocalIndex) && Tracked[FocalIndex].Walker.IsValid())
                                ? Tracked[FocalIndex].OriginalSeat
                                : -1;
                            EnqueueFrameWrite(Size.X, Size.Y, FinalPixels, FinalFilename, Now,
                                ShotModeLabel(CurrentShotMode), FocusLabel, FinalFocalSeat);
                        }
                    }
                }
            }
        }

        bCaptureInFlight = false;
        PruneCompletedWrites(true);

        if (!CaptureDirectory.IsEmpty())
        {
            FString Manifest = TEXT("frame_index,filename,game_time_sec,wall_time_sec,shot_mode,focal_mech,focal_seat\n");
            for (const FString& Line : FrameManifestLines)
                Manifest += Line + TEXT("\n");
            FFileHelper::SaveStringToFile(Manifest, *(CaptureDirectory / TEXT("FrameManifest.csv")));
        }

        UE_LOG(LogTemp, Display, TEXT("CanyonBattleCamera | finished | captured=%d written=%d failed=%d fps=%.1f dir=%s"),
            CapturedFrameCount, WrittenFrameCount, FailedWriteCount, CaptureFps, *CaptureDirectory);
    }

    if (bDisabledScreenMessages && GEngine && World)
    {
        GEngine->Exec(World, TEXT("EnableAllScreenMessages"));
        bDisabledScreenMessages = false;
    }
}

void ARangeBattleCamera::EndPlay(const EEndPlayReason::Type Reason)
{
    if (!bFinished && (bCoverageActive || bCaptureEnabled || OnScreenshotHandle.IsValid()))
        FinishCoverage();
    else if (OnScreenshotHandle.IsValid())
    {
        UGameViewportClient::OnScreenshotCaptured().Remove(OnScreenshotHandle);
        OnScreenshotHandle.Reset();
    }
    Super::EndPlay(Reason);
}

void ARangeBattleCamera::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bCoverageActive || bFinished) return;

    const UWorld* World = GetWorld();
    if (!World) return;
    const double Now = World->GetTimeSeconds();

    EnsureCleanSpectatorView();
    UpdateWalkerMetrics(DeltaSeconds, Now);
    UpdateDirector(DeltaSeconds, Now);

    FVector DesiredEye = SmoothedEye;
    FVector DesiredFocus = SmoothedFocus;
    float DesiredFov = SmoothedFov;
    ComputeShotPose(Now, DesiredEye, DesiredFocus, DesiredFov);

    const bool bSnapCut = !bCameraPoseInitialized || bPendingHardCut || (FVector::Dist(SmoothedEye, DesiredEye) > HardCutDistanceCm);
    ApplyCameraPose(DeltaSeconds, DesiredEye, DesiredFocus, DesiredFov, bSnapCut);
    bPendingHardCut = false;

    TickFrameCapture(DeltaSeconds, Now);
}

void ARangeBattleCamera::EnsureCleanSpectatorView()
{
    UWorld* World = GetWorld();
    if (!World) return;

    UGameViewportClient* GameViewport = World->GetGameViewport();
    const bool bWorldWasDisabled = GameViewport && GameViewport->bDisableWorldRendering;
    if (bWorldWasDisabled)
    {
        // RangeWalker::OpenHangarHome() disables world rendering while the Hangar widget is shown.
        GameViewport->bDisableWorldRendering = false;
    }

    APlayerController* PC = World->GetFirstPlayerController();
    if (!PC) return;

    // Collapse any Hangar or Pause Slate menu opened on startup (e.g. if -SkipHangar was omitted).
    if (ARangeWalker* LocalPawn = Cast<ARangeWalker>(PC->GetPawn()))
    {
        const bool bHasMenu = static_cast<bool>(LocalPawn->GetHangar()) || static_cast<bool>(LocalPawn->GetPauseMenu());
        if (bHasMenu && (!bMenuCollapsed || bWorldWasDisabled))
        {
            if (LocalPawn->SetMenuVisibleForBenchmark(false))
                bMenuCollapsed = true;
        }
        else if (!bHasMenu)
        {
            bMenuCollapsed = false;
        }
    }

    PC->bAutoManageActiveCameraTarget = false;
    if (PC->GetViewTarget() != this)
    {
        PC->SetViewTarget(this);
        if (PC->PlayerCameraManager)
            PC->PlayerCameraManager->SetGameCameraCutThisFrame();
    }
    PC->bShowMouseCursor = false;

    if (AHUD* HUD = PC->GetHUD())
    {
        if (HUD->bShowHUD)
            HUD->bShowHUD = false;
    }
}

void ARangeBattleCamera::UpdateWalkerMetrics(float DeltaSeconds, double Now)
{
    const float Decay = DeltaSeconds > 0.f ? FMath::Exp(-DeltaSeconds / 1.6f) : 1.f;

    for (FTrackedWalker& Entry : Tracked)
    {
        ARangeWalker* W = Entry.Walker.Get();
        if (!IsValid(W))
        {
            Entry.bAlive = false;
            Entry.ActionScore = -1.f;
            continue;
        }

        const bool bNowAlive = IsWalkerAlive(W);
        if (Entry.bAlive && !bNowAlive)
            Entry.DeathTime = Now;
        Entry.bAlive = bNowAlive;
        Entry.CachedLocation = W->GetActorLocation();
        Entry.HalfHeight = FMath::Clamp(W->ActualHalfHeight(), 480., 950.);
        const double FeetZ = Entry.CachedLocation.Z - Entry.HalfHeight;

        const float CurHealth = ComputeTotalHealth(*W);
        const float HealthLost = FMath::Max(0.f, Entry.LastTotalHealth - CurHealth);
        Entry.LastTotalHealth = CurHealth;
        Entry.RecentDamageTaken = Entry.RecentDamageTaken * Decay + HealthLost;

        const FRangePilotSystems& Sys = W->GetSystems();
        if (Sys.bGrounded || FeetZ < Entry.LastGroundZ)
            Entry.LastGroundZ = FeetZ;
        const float CurDealt = Sys.DamageDealt;
        const float DeltaDealt = FMath::Max(0.f, CurDealt - Entry.RecentDamageDealt);
        Entry.RecentDamageDealt = CurDealt;

        Entry.bJetting = bNowAlive && Sys.bJets;
        Entry.bAirborne = bNowAlive && !Sys.bGrounded && (Sys.bJets || FMath::Abs(Sys.VerticalSpeed) > 65.f);
        if (Entry.bAirborne) Entry.LastAirborneTime = Now;

        const FRangeShot& Shot = W->GetLastShot();
        if (Shot.Time > Entry.LastShotSeenTime)
            Entry.LastShotSeenTime = Shot.Time;
        Entry.bFiringNow = bNowAlive && IsWalkerFiringNow(*W, Now);

        if (!bNowAlive)
        {
            Entry.ActionScore = -1.f;
            continue;
        }

        float Score = 1.0f;
        if (Entry.bFiringNow) Score += 4.5f;
        if (Now - Entry.LastShotSeenTime < 1.2) Score += 2.5f;
        if (W->GetMissilesInFlight() > 0) Score += 2.0f;
        if (W->GetTracersInFlight() > 0) Score += 1.5f;
        Score += FMath::Min(Entry.RecentDamageTaken * 0.12f, 5.0f);
        Score += FMath::Min(DeltaDealt * 0.25f, 4.0f);

        // Strong jump-drama priority (especially for 2v2 poptart / ridge-jump engagements).
        if (Entry.bJetting) Score += (BattleTeamSize <= 4 ? 9.5f : 5.5f);
        else if (Entry.bAirborne) Score += (BattleTeamSize <= 4 ? 6.5f : 3.5f);

        // Proximity to nearest live enemy gives priority to frontline brawlers over marching stragglers.
        double NearestEnemyCm = 1.e9;
        for (const FTrackedWalker& Other : Tracked)
        {
            if (Other.Team == Entry.Team || !Other.bAlive || !Other.Walker.IsValid()) continue;
            NearestEnemyCm = FMath::Min(NearestEnemyCm, FVector::Dist2D(Entry.CachedLocation, Other.CachedLocation));
        }
        if (NearestEnemyCm < 90000.)
            Score += static_cast<float>(FMath::Clamp((90000. - NearestEnemyCm) / 22000., 0., 4.0));

        if (ARangeWalker* Selected = W->GetSelectedContact(); IsWalkerAlive(Selected))
            Score += 1.2f;

        Entry.ActionScore = Score;
    }
}

void ARangeBattleCamera::UpdateDirector(float DeltaSeconds, double Now)
{
    OrbitPhaseRad += static_cast<double>(DeltaSeconds) * (BattleTeamSize > 4 ? 0.085 : 0.065);
    const double ShotElapsed = Now - ShotStartedTime;
    const double MatchElapsed = Now - CoverageStartGameTime;

    if (CameraModeOverride == TEXT("overview"))
    {
        CurrentShotMode = EBattleShotMode::BattleGroupOverview;
        return;
    }
    if (CameraModeOverride == TEXT("chase"))
    {
        CurrentShotMode = EBattleShotMode::ActionOverShoulder;
        if (!Tracked.IsValidIndex(FocalIndex) || !Tracked[FocalIndex].bAlive)
            FocalIndex = FindBestActionWalker(INDEX_NONE, INDEX_NONE);
        return;
    }

    const bool bLargeBattle = BattleTeamSize > 4;
    const double MinHoldSec = bLargeBattle ? 3.8 : 2.8;
    const double MaxHoldSec = bLargeBattle ? 6.8 : 6.0;

    // 1. Opening establishing sweep for the first ~2.8s (or break early if heavy firing/jumping starts).
    if (CurrentShotMode == EBattleShotMode::OpeningEstablish)
    {
        const int32 EarlyJumper = FindBestJumpWalker(Now);
        const bool bEarlyAction = EarlyJumper != INDEX_NONE && !bLargeBattle && MatchElapsed > 1.2;
        if (MatchElapsed >= (bLargeBattle ? 3.5 : 2.6) || bEarlyAction)
        {
            if (EarlyJumper != INDEX_NONE)
            {
                CurrentShotMode = EBattleShotMode::JumpDrama;
                FocalIndex = EarlyJumper;
                LastHeroTeam = Tracked[EarlyJumper].Team;
                LastJumpCutTime = Now;
            }
            else if (bLargeBattle)
            {
                CurrentShotMode = EBattleShotMode::BattleGroupOverview;
                FocalIndex = FindBestActionWalker(0, INDEX_NONE);
            }
            else
            {
                CurrentShotMode = EBattleShotMode::ActionOverShoulder;
                FocalIndex = FindBestActionWalker(0, INDEX_NONE);
                if (Tracked.IsValidIndex(FocalIndex)) LastHeroTeam = Tracked[FocalIndex].Team;
            }
            bPendingHardCut = true;
            ShotStartedTime = Now;
        }
        return;
    }

    // 2. Kill-cam hold: linger ~2.0s on a newly felled mech, then transition smoothly.
    if (CurrentShotMode == EBattleShotMode::KillHold)
    {
        if (ShotElapsed >= 2.1)
        {
            const int32 NextHero = FindBestActionWalker(1 - LastHeroTeam, FocalIndex);
            CurrentShotMode = (bLargeBattle && NextHero != INDEX_NONE) ? EBattleShotMode::BattleGroupOverview : EBattleShotMode::ActionOverShoulder;
            FocalIndex = NextHero != INDEX_NONE ? NextHero : FindBestActionWalker(INDEX_NONE, INDEX_NONE);
            if (Tracked.IsValidIndex(FocalIndex)) LastHeroTeam = Tracked[FocalIndex].Team;
            bPendingHardCut = true;
            ShotStartedTime = Now;
        }
        return;
    }

    // Trigger KillHold if the current focal mech just went down (or any mech in 2v2 went down!).
    if (Tracked.IsValidIndex(FocalIndex) && !Tracked[FocalIndex].bAlive && (Now - Tracked[FocalIndex].DeathTime) < 1.5)
    {
        CurrentShotMode = EBattleShotMode::KillHold;
        ShotStartedTime = Now;
        return;
    }
    if (!bLargeBattle && ShotElapsed > 1.0)
    {
        const int32 RecentKill = FindRecentKillWalker(Now);
        if (RecentKill != INDEX_NONE)
        {
            const bool bChangedFocal = RecentKill != FocalIndex;
            FocalIndex = RecentKill;
            CurrentShotMode = EBattleShotMode::KillHold;
            if (bChangedFocal) bPendingHardCut = true;
            ShotStartedTime = Now;
            return;
        }
    }

    // 3. Jump-Drama priority (especially responsive in 2v2, and also highlights ridge poptarts in 8v8).
    if (CurrentShotMode == EBattleShotMode::JumpDrama)
    {
        const bool bValidFocal = Tracked.IsValidIndex(FocalIndex) && Tracked[FocalIndex].bAlive;
        const bool bStillInJumpWindow = bValidFocal &&
            (Tracked[FocalIndex].bAirborne || Tracked[FocalIndex].bJetting || (Now - Tracked[FocalIndex].LastAirborneTime) < 1.25);
        if (!bValidFocal || (!bStillInJumpWindow && ShotElapsed >= 2.0) || ShotElapsed >= 6.5)
        {
            const int32 PrevFocal = FocalIndex;
            CurrentShotMode = bLargeBattle ? EBattleShotMode::BattleGroupOverview : EBattleShotMode::ActionOverShoulder;
            FocalIndex = FindBestActionWalker(bValidFocal ? Tracked[FocalIndex].Team : INDEX_NONE, INDEX_NONE);
            if (CurrentShotMode == EBattleShotMode::BattleGroupOverview || FocalIndex != PrevFocal)
                bPendingHardCut = true;
            ShotStartedTime = Now;
        }
        return;
    }

    const int32 JumperIdx = FindBestJumpWalker(Now);
    const double JumpCooldown = bLargeBattle ? 4.5 : 1.4;
    if (JumperIdx != INDEX_NONE && (Now - LastJumpCutTime) >= JumpCooldown && ShotElapsed >= 1.1)
    {
        const bool bChangedFocal = JumperIdx != FocalIndex;
        const bool bWasOverview = CurrentShotMode == EBattleShotMode::BattleGroupOverview;
        CurrentShotMode = EBattleShotMode::JumpDrama;
        FocalIndex = JumperIdx;
        LastHeroTeam = Tracked[JumperIdx].Team;
        LastJumpCutTime = Now;
        ShotStartedTime = Now;
        if (bChangedFocal || bWasOverview)
        {
            if (bChangedFocal) PreferredSideSign = -PreferredSideSign;
            bPendingHardCut = true;
        }
        return;
    }

    // 4. Regular pacing between BattleGroupOverview (8v8 frontline coverage) and ActionOverShoulder (hero close-ups).
    const bool bFocalAlive = Tracked.IsValidIndex(FocalIndex) && Tracked[FocalIndex].bAlive;
    if (CurrentShotMode == EBattleShotMode::BattleGroupOverview)
    {
        if (ShotElapsed >= (bLargeBattle ? 5.2 : 4.0) && CameraModeOverride != TEXT("overview"))
        {
            const int32 PreferredTeam = 1 - LastHeroTeam;
            const int32 Hero = FindBestActionWalker(PreferredTeam, FocalIndex);
            if (Hero != INDEX_NONE)
            {
                CurrentShotMode = EBattleShotMode::ActionOverShoulder;
                FocalIndex = Hero;
                LastHeroTeam = Tracked[Hero].Team;
                PreferredSideSign = -PreferredSideSign;
                bPendingHardCut = true;
                ShotStartedTime = Now;
            }
        }
        return;
    }

    // CurrentShotMode == ActionOverShoulder
    if (!bFocalAlive)
    {
        FocalIndex = FindBestActionWalker(INDEX_NONE, INDEX_NONE);
        bPendingHardCut = true;
        ShotStartedTime = Now;
        return;
    }

    if (ShotElapsed >= MaxHoldSec)
    {
        if (bLargeBattle && CameraModeOverride != TEXT("action"))
        {
            CurrentShotMode = EBattleShotMode::BattleGroupOverview;
            bPendingHardCut = true;
            ShotStartedTime = Now;
        }
        else
        {
            const int32 NextHero = FindBestActionWalker(1 - LastHeroTeam, FocalIndex);
            if (NextHero != INDEX_NONE && NextHero != FocalIndex)
            {
                FocalIndex = NextHero;
                LastHeroTeam = Tracked[NextHero].Team;
                PreferredSideSign = -PreferredSideSign;
                bPendingHardCut = true;
                ShotStartedTime = Now;
            }
        }
        return;
    }

    // Mid-hold switch only if another mech has dramatically higher active firefight score.
    if (ShotElapsed >= MinHoldSec)
    {
        const int32 Challenger = FindBestActionWalker(INDEX_NONE, FocalIndex);
        if (Challenger != INDEX_NONE && Tracked[Challenger].ActionScore > Tracked[FocalIndex].ActionScore + 4.0f)
        {
            FocalIndex = Challenger;
            LastHeroTeam = Tracked[Challenger].Team;
            PreferredSideSign = -PreferredSideSign;
            bPendingHardCut = true;
            ShotStartedTime = Now;
        }
    }
}

double ARangeBattleCamera::GetViewportAspect() const
{
    if (const UWorld* World = GetWorld())
    {
        if (const UGameViewportClient* GameViewport = World->GetGameViewport())
        {
            if (const FViewport* Viewport = GameViewport->Viewport)
            {
                const FIntPoint Size = Viewport->GetSizeXY();
                if (Size.X > 0 && Size.Y > 0)
                    return FMath::Clamp(static_cast<double>(Size.X) / static_cast<double>(Size.Y), 1.25, 2.4);
            }
        }
    }
    return 16.0 / 9.0;
}

double ARangeBattleCamera::MinDistanceForVerticalSpan(double SpanCm, float HorizontalFovDeg, double FillFraction) const
{
    const double Aspect = GetViewportAspect();
    const double TanHalfH = FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(static_cast<double>(HorizontalFovDeg), 30., 110.) * 0.5));
    const double TanHalfV = TanHalfH / Aspect;
    return SpanCm / FMath::Max(0.1, 2.0 * FMath::Clamp(FillFraction, 0.25, 0.90) * TanHalfV);
}

double ARangeBattleCamera::MinDistanceForHorizontalSpan(double SpanCm, float HorizontalFovDeg, double FillFraction) const
{
    const double TanHalfH = FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(static_cast<double>(HorizontalFovDeg), 30., 110.) * 0.5));
    return SpanCm / FMath::Max(0.1, 2.0 * FMath::Clamp(FillFraction, 0.25, 0.90) * TanHalfH);
}

bool ARangeBattleCamera::ComputeTeamFormation(int32 Team, FVector& OutCenter, double& OutRadius,
                                              double& OutAvgHalfHeight, double& OutActionWeight) const
{
    OutCenter = FVector::ZeroVector;
    OutRadius = 1500.;
    OutAvgHalfHeight = DefaultMechHalfHeightCm;
    OutActionWeight = 0.;

    TArray<FVector> Points;
    double SumHalfH = 0.;
    for (const FTrackedWalker& E : Tracked)
    {
        if (!E.bAlive || E.Team != Team) continue;
        Points.Add(E.CachedLocation);
        OutCenter += E.CachedLocation;
        SumHalfH += E.HalfHeight;
        OutActionWeight += FMath::Max(0.5, static_cast<double>(E.ActionScore));
    }
    if (Points.IsEmpty()) return false;

    OutCenter /= static_cast<double>(Points.Num());
    OutAvgHalfHeight = SumHalfH / static_cast<double>(Points.Num());

    TArray<double> Dists;
    Dists.Reserve(Points.Num());
    for (const FVector& P : Points)
        Dists.Add(FVector::Dist2D(OutCenter, P));
    Dists.Sort();
    // Use full spread for small lances (2v2), 90th percentile for 8v8 so one wide flanker doesn't blow out zoom.
    const int32 QuantIdx = Points.Num() <= 4
        ? (Dists.Num() - 1)
        : FMath::Clamp(FMath::FloorToInt(Dists.Num() * 0.88f), 0, Dists.Num() - 1);
    OutRadius = FMath::Max(1200., Dists[QuantIdx]);
    return true;
}

void ARangeBattleCamera::ComputeShotPose(double Now, FVector& OutEye, FVector& OutFocus, float& OutFov) const
{
    FVector ClusterCenter, Team0Center, Team1Center;
    double ClusterRadius = 2400.;
    int32 AliveCount = 0;
    ComputeFrontlineCluster(ClusterCenter, Team0Center, Team1Center, ClusterRadius, AliveCount);

    FVector FrontAxis = (Team1Center - Team0Center).GetSafeNormal2D();
    if (FrontAxis.IsNearlyZero()) FrontAxis = FVector::ForwardVector;
    const FVector FlankAxis = FVector::CrossProduct(FVector::UpVector, FrontAxis).GetSafeNormal();

    if (CurrentShotMode == EBattleShotMode::OpeningEstablish)
    {
        // Frame Team 0's live formation (rather than empty terrain between teams), sweeping gently from behind/flank
        // looking across the lance toward Team 1 downrange.
        FVector FormCenter = Team0Center;
        double FormRadius = 1500.;
        double AvgHalfH = DefaultMechHalfHeightCm;
        double UnusedWeight = 0.;
        int32 FormTeam = 0;
        if (!ComputeTeamFormation(0, FormCenter, FormRadius, AvgHalfH, UnusedWeight))
        {
            FormTeam = 1;
            if (!ComputeTeamFormation(1, FormCenter, FormRadius, AvgHalfH, UnusedWeight))
                FormCenter = ClusterCenter;
        }
        FVector LookAxis = (FormTeam == 0 ? (Team1Center - FormCenter) : (Team0Center - FormCenter)).GetSafeNormal2D();
        if (LookAxis.IsNearlyZero()) LookAxis = FrontAxis;

        const float Fov = FovOverride > 0.f ? FovOverride : (BattleTeamSize > 4 ? 70.f : 68.f);
        const double NeedHoriz = MinDistanceForHorizontalSpan(2.0 * FormRadius + 2000., Fov, 0.62);
        const double NeedVert = MinDistanceForVerticalSpan(2.0 * AvgHalfH + 900., Fov, 0.50);
        const double Dist = FMath::Clamp(FMath::Max(NeedHoriz, NeedVert),
            BattleTeamSize > 4 ? 5400. : 4200.,
            BattleTeamSize > 4 ? 10500. : 6800.);

        const double Duration = BattleTeamSize > 4 ? 3.5 : 2.6;
        const double Progress = FMath::Clamp((Now - CoverageStartGameTime) / Duration, 0., 1.);
        const double AzimuthDeg = FMath::Lerp(34.0, 16.0, Progress);
        const double AzimuthRad = FMath::DegreesToRadians(AzimuthDeg);
        const double BackDist = Dist * FMath::Cos(AzimuthRad);
        const double SideDist = Dist * FMath::Sin(AzimuthRad);
        const double UpDist = FMath::Clamp(FMath::Lerp(Dist * 0.30, Dist * 0.22, Progress), 950., 3200.);

        const FVector Anchor = FormCenter + FVector(0., 0., AvgHalfH * 0.14);
        OutEye = ChooseUnobstructedEye(Anchor, LookAxis, BackDist, SideDist, UpDist, PreferredSideSign);
        const double ActualDist = FVector::Dist2D(OutEye, Anchor);
        const double LeadHoriz = FMath::Min(ActualDist * 0.14, 650.);
        OutFocus = Anchor + LookAxis * LeadHoriz;
        OutFov = Fov;
        return;
    }

    if (CurrentShotMode == EBattleShotMode::BattleGroupOverview || !Tracked.IsValidIndex(FocalIndex) || !Tracked[FocalIndex].Walker.IsValid())
    {
        const double TeamSep = FVector::Dist2D(Team0Center, Team1Center);
        const float Fov = FovOverride > 0.f ? FovOverride : 68.f;

        if (TeamSep <= 18000. && ClusterRadius <= 11500.)
        {
            // Both teams are close enough for a true elevated frontline brawl shot showing both sides together.
            const double DriftDeg = FMath::Sin(OrbitPhaseRad) * 24.0;
            const FVector SideDir = FlankAxis.RotateAngleAxis(DriftDeg, FVector::UpVector) * PreferredSideSign;
            const double NeedHoriz = MinDistanceForHorizontalSpan(2.0 * ClusterRadius + 2400., Fov, 0.68);
            const double Dist = FMath::Clamp(NeedHoriz, 4400., 15500.);
            const double Height = FMath::Clamp(Dist * 0.38, 1500., 5200.);

            OutFocus = ClusterCenter + FVector(0., 0., 180.);
            const FVector Desired = OutFocus + SideDir * Dist + FVector(0., 0., Height);
            OutEye = ResolveCollisionSafeEye(OutFocus, Desired, {});
            OutFov = Fov;
            return;
        }

        // Teams are separated across canyon ridges: anchor on the more active team's formation looking toward the enemy
        // rather than staring at empty dirt at the midpoint.
        FVector Center0 = Team0Center, Center1 = Team1Center;
        double Rad0 = 1500., Rad1 = 1500., Half0 = DefaultMechHalfHeightCm, Half1 = DefaultMechHalfHeightCm;
        double Weight0 = 0., Weight1 = 0.;
        const bool bHas0 = ComputeTeamFormation(0, Center0, Rad0, Half0, Weight0);
        const bool bHas1 = ComputeTeamFormation(1, Center1, Rad1, Half1, Weight1);

        int32 ActiveTeam = 0;
        if (!bHas0 && bHas1) ActiveTeam = 1;
        else if (bHas0 && bHas1)
            ActiveTeam = (Weight1 > Weight0 + 1.5) ? 1 : (Weight0 > Weight1 + 1.5) ? 0 : (LastHeroTeam & 1);

        const FVector FormCenter = ActiveTeam == 0 ? Center0 : Center1;
        const FVector EnemyCenter = ActiveTeam == 0 ? Center1 : Center0;
        const double FormRadius = ActiveTeam == 0 ? Rad0 : Rad1;
        const double AvgHalfH = ActiveTeam == 0 ? Half0 : Half1;

        FVector LookAxis = (EnemyCenter - FormCenter).GetSafeNormal2D();
        if (LookAxis.IsNearlyZero()) LookAxis = ActiveTeam == 0 ? FrontAxis : -FrontAxis;

        const double NeedHoriz = MinDistanceForHorizontalSpan(2.0 * FormRadius + 2200., Fov, 0.62);
        const double NeedVert = MinDistanceForVerticalSpan(2.0 * AvgHalfH + 900., Fov, 0.48);
        const double Dist = FMath::Clamp(FMath::Max(NeedHoriz, NeedVert), 4600., 10500.);
        const double AzimuthDeg = 28.0 + FMath::Sin(OrbitPhaseRad) * 14.0;
        const double AzimuthRad = FMath::DegreesToRadians(AzimuthDeg);
        const double BackDist = Dist * FMath::Cos(AzimuthRad);
        const double SideDist = Dist * FMath::Sin(AzimuthRad);
        const double UpDist = FMath::Clamp(Dist * 0.34, 1450., 3500.);

        const FVector Anchor = FormCenter + FVector(0., 0., AvgHalfH * 0.14);
        OutEye = ChooseUnobstructedEye(Anchor, LookAxis, BackDist, SideDist, UpDist, PreferredSideSign);
        const double ActualDist = FVector::Dist2D(OutEye, Anchor);
        OutFocus = Anchor + LookAxis * FMath::Min(ActualDist * 0.16, 850.);
        OutFov = Fov;
        return;
    }

    const FTrackedWalker& FocalEntry = Tracked[FocalIndex];
    const ARangeWalker* Focal = FocalEntry.Walker.Get();
    const FVector FocalLoc = Focal->GetActorLocation(); // Vertical midpoint between feet and head/shoulders.
    const double HalfH = FocalEntry.HalfHeight;
    const ARangeWalker* Target = FindEngagementTarget(FocalIndex);

    FVector AimForward = Focal->GetSightDirection().GetSafeNormal2D();
    if (Target)
    {
        const FVector ToTarget = (Target->GetActorLocation() - FocalLoc).GetSafeNormal2D();
        if (!ToTarget.IsNearlyZero()) AimForward = ToTarget;
    }
    if (AimForward.IsNearlyZero()) AimForward = Focal->GetActorForwardVector().GetSafeNormal2D();
    if (AimForward.IsNearlyZero()) AimForward = FVector::ForwardVector;

    if (CurrentShotMode == EBattleShotMode::KillHold)
    {
        const float Fov = FovOverride > 0.f ? FovOverride : 62.f;
        const double Dist = FMath::Clamp(MinDistanceForVerticalSpan(2.0 * HalfH + 600., Fov, 0.56), 3000., 4800.);
        const double OrbitDeg = (Now - ShotStartedTime) * 22.0;
        const FVector OffsetDir = (-AimForward).RotateAngleAxis(35.0 + OrbitDeg, FVector::UpVector);
        OutFocus = FocalLoc + FVector(0., 0., HalfH * 0.05);
        const FVector Desired = OutFocus + OffsetDir * Dist + FVector(0., 0., HalfH * 0.95);
        OutEye = ResolveCollisionSafeEye(OutFocus, Desired, {Focal});
        OutFov = Fov;
        return;
    }

    const FVector TargetAnchor = Target
        ? Target->GetActorLocation()
        : (FocalLoc + AimForward * 3000.);
    const double EngageDist = FVector::Dist2D(FocalLoc, TargetAnchor);

    if (CurrentShotMode == EBattleShotMode::JumpDrama)
    {
        // Keep the entire 1200-1500+ cm focal mech, its full airborne jump arc, jet plumes, and the terrain/ridge
        // underneath inside the frame while showing the shot lane toward the target.
        const double FeetZ = FocalLoc.Z - HalfH;
        const double TopZ = FocalLoc.Z + HalfH;
        const double BottomFrameZ = FMath::Min(FocalEntry.LastGroundZ, FeetZ) - 240.;
        const double TopFrameZ = TopZ + 300.;
        const double ArcSpanZ = FMath::Max(2.0 * HalfH + 700., TopFrameZ - BottomFrameZ);
        const double ArcCenterZ = 0.5 * (BottomFrameZ + TopFrameZ);

        const float Fov = FovOverride > 0.f ? FovOverride : 70.f;
        const double Dist = FMath::Clamp(MinDistanceForVerticalSpan(ArcSpanZ, Fov, 0.62), 3800., 7600.);

        // Three-quarter side/rear flank angle shows full mech silhouette, jump height above ridge, and downrange fire.
        const double BackDist = Dist * 0.64;
        const double SideDist = Dist * 0.77;
        const double UpDist = FMath::Clamp(HalfH * 0.28, 180., 340.);

        const FVector Anchor(FocalLoc.X, FocalLoc.Y, ArcCenterZ);
        OutEye = ChooseUnobstructedEye(Anchor, AimForward, BackDist, SideDist, UpDist, PreferredSideSign);

        // Strictly cap target lead relative to actual camera distance so the focal mech stays cleanly in the inner third.
        const double ActualDist = FVector::Dist2D(OutEye, Anchor);
        const double MaxLead = FMath::Min(ActualDist * 0.20, 1000.);
        const double MinLead = FMath::Min(300., MaxLead);
        const double LeadHoriz = Target ? FMath::Clamp(EngageDist * 0.08, MinLead, MaxLead) : FMath::Min(420., MaxLead);
        const double LeadZ = Target ? FMath::Clamp((TargetAnchor.Z - ArcCenterZ) * 0.04, -120., 120.) : 0.;
        OutFocus = Anchor + AimForward * LeadHoriz + FVector(0., 0., LeadZ);
        OutFov = Fov;
        return;
    }

    // ActionOverShoulder: heroic third-person full-mech framing (feet to head in frame) + firing lane toward target.
    const float Fov = FovOverride > 0.f ? FovOverride : 68.f;
    const double Dist = FMath::Clamp(MinDistanceForVerticalSpan(2.0 * HalfH + 500., Fov, 0.60), 3400., 4900.);
    const double BackDist = Dist * 0.86;
    const double SideDist = Dist * 0.50;
    const double UpDist = FMath::Clamp(HalfH * 0.60, 360., 540.);

    const FVector Anchor = FocalLoc + FVector(0., 0., HalfH * 0.08);
    OutEye = ChooseUnobstructedEye(Anchor, AimForward, BackDist, SideDist, UpDist, PreferredSideSign);

    // Bounded target lead (never scales linearly to 360m target distance) keeps the whole mech comfortably framed.
    const double ActualDist = FVector::Dist2D(OutEye, Anchor);
    const double MaxLead = FMath::Min(ActualDist * 0.22, 1000.);
    const double MinLead = FMath::Min(320., MaxLead);
    const double LeadHoriz = Target ? FMath::Clamp(EngageDist * 0.08, MinLead, MaxLead) : FMath::Min(450., MaxLead);
    const double LeadZ = Target ? FMath::Clamp((TargetAnchor.Z - Anchor.Z) * 0.04, -120., 140.) : 0.;
    OutFocus = Anchor + AimForward * LeadHoriz + FVector(0., 0., LeadZ);
    OutFov = Fov;
}

FVector ARangeBattleCamera::ChooseUnobstructedEye(const FVector& FocusAnchor, const FVector& BaseForward,
                                                  double BackDist, double SideDist, double UpDist, double SideSign) const
{
    const UWorld* World = GetWorld();
    const FVector BaseRight = FVector::CrossProduct(FVector::UpVector, BaseForward).GetSafeNormal();
    const double DesiredDist = FMath::Sqrt(BackDist * BackDist + SideDist * SideDist + UpDist * UpDist);

    // Test preferred azimuth first, then opposite side, wider flank profiles, and higher ridge-clearing vantages.
    const double CandidateBackMults[] = { 1.0,       1.0,        0.72,             0.72,              1.05,             1.05,              0.90 };
    const double CandidateSideMults[] = { SideSign,  -SideSign,  SideSign * 1.35,  -SideSign * 1.35,  SideSign * 0.85,  -SideSign * 0.85,  0.0 };
    const double CandidateUpMults[]   = { 1.0,       1.0,        1.15,             1.15,              1.85,             1.85,              2.25 };

    FVector BestSafeEye = FocusAnchor - BaseForward * BackDist + BaseRight * (SideDist * SideSign) + FVector(0., 0., UpDist);
    if (!World) return BestSafeEye;

    double BestScore = -1.e9;

    FCollisionQueryParams Query(SCENE_QUERY_STAT(BattleCameraVantage), true);
    Query.AddIgnoredActor(this);
    for (const FTrackedWalker& Entry : Tracked)
        if (Entry.Walker.IsValid()) Query.AddIgnoredActor(Entry.Walker.Get());

    for (int32 C = 0; C < UE_ARRAY_COUNT(CandidateSideMults); ++C)
    {
        const FVector Candidate = FocusAnchor
            - BaseForward * (BackDist * CandidateBackMults[C])
            + BaseRight * (SideDist * CandidateSideMults[C])
            + FVector(0., 0., UpDist * CandidateUpMults[C]);

        const FVector SafeEye = ResolveCollisionSafeEye(FocusAnchor, Candidate, {});
        const double SafeDist = FVector::Dist(FocusAnchor, SafeEye);
        const bool bSafeClear = !World->LineTraceTestByObjectType(FocusAnchor, SafeEye,
            FCollisionObjectQueryParams(ECC_WorldStatic), Query);

        const double DistRatio = FMath::Clamp(SafeDist / FMath::Max(1., DesiredDist), 0., 1.25);
        // Strongly prefer clear sightlines that preserve at least 75% of the requested framing distance.
        double Score = (bSafeClear ? 100.0 : 0.0)
            + FMath::Min(DistRatio, 1.0) * 40.0
            - static_cast<double>(C) * 2.5;
        if (SafeDist < MinCloseCameraDistCm) Score -= 50.0;

        if (bSafeClear && DistRatio >= 0.88 && C == 0)
            return SafeEye;

        if (Score > BestScore)
        {
            BestScore = Score;
            BestSafeEye = SafeEye;
        }
    }

    return BestSafeEye;
}

FVector ARangeBattleCamera::ResolveCollisionSafeEye(const FVector& FocusAnchor, const FVector& DesiredEye,
                                                    const TArray<const AActor*>& IgnoreActors) const
{
    const UWorld* World = GetWorld();
    if (!World) return DesiredEye;

    FCollisionQueryParams Query(SCENE_QUERY_STAT(BattleCameraClip), true);
    Query.AddIgnoredActor(this);
    for (const AActor* Ign : IgnoreActors)
        if (Ign) Query.AddIgnoredActor(Ign);
    for (const FTrackedWalker& Entry : Tracked)
        if (Entry.Walker.IsValid()) Query.AddIgnoredActor(Entry.Walker.Get());

    FVector SafeEye = DesiredEye;
    FHitResult WallHit;
    if (World->LineTraceSingleByObjectType(WallHit, FocusAnchor, DesiredEye,
        FCollisionObjectQueryParams(ECC_WorldStatic), Query))
    {
        const FVector PullDir = (FocusAnchor - DesiredEye).GetSafeNormal();
        SafeEye = WallHit.ImpactPoint + WallHit.ImpactNormal * WallPullbackCm + PullDir * 60.;
        if (FVector::Dist(FocusAnchor, SafeEye) < MinCloseCameraDistCm)
        {
            // Never jam the camera into the focal mech's hull: lift above the obstruction at safe framing distance.
            const FVector OutDir = (DesiredEye - FocusAnchor).GetSafeNormal2D();
            const FVector FallbackDir = OutDir.IsNearlyZero() ? FVector::BackwardVector : OutDir;
            SafeEye = FocusAnchor + FallbackDir * MinCloseCameraDistCm + FVector(0., 0., 1350.);
        }
    }

    // Guarantee ground clearance above canyon rock/floor beneath SafeEye, including slopes rising behind the mech.
    FHitResult FloorHit;
    const FVector ProbeTop = SafeEye + FVector(0., 0., 1200.);
    const FVector ProbeBot = SafeEye - FVector(0., 0., 1400.);
    if (World->LineTraceSingleByObjectType(FloorHit, ProbeTop, ProbeBot,
        FCollisionObjectQueryParams(ECC_WorldStatic), Query))
    {
        const double MinZ = FloorHit.ImpactPoint.Z + FloorClearanceCm;
        if (SafeEye.Z < MinZ) SafeEye.Z = MinZ;
    }

    return SafeEye;
}

void ARangeBattleCamera::ApplyCameraPose(float DeltaSeconds, const FVector& DesiredEye, const FVector& DesiredFocus,
                                         float DesiredFov, bool bSnapCut)
{
    if (bSnapCut || !bCameraPoseInitialized || DeltaSeconds <= 0.f)
    {
        SmoothedEye = DesiredEye;
        SmoothedFocus = DesiredFocus;
        SmoothedFov = DesiredFov;
        bCameraPoseInitialized = true;
    }
    else
    {
        const float PosSpeed = CurrentShotMode == EBattleShotMode::JumpDrama ? 8.0f : 5.5f;
        const float FocusSpeed = CurrentShotMode == EBattleShotMode::JumpDrama ? 12.0f : 8.5f;
        SmoothedEye = FMath::VInterpTo(SmoothedEye, DesiredEye, DeltaSeconds, PosSpeed);
        SmoothedFocus = FMath::VInterpTo(SmoothedFocus, DesiredFocus, DeltaSeconds, FocusSpeed);
        SmoothedFov = FMath::FInterpTo(SmoothedFov, DesiredFov, DeltaSeconds, 5.0f);
    }

    const FRotator LookRot = (SmoothedFocus - SmoothedEye).Rotation();
    SetActorLocationAndRotation(SmoothedEye, LookRot);

    if (UCameraComponent* Cam = GetCameraComponent())
        Cam->SetFieldOfView(SmoothedFov);

    if (const UWorld* World = GetWorld())
    {
        if (APlayerController* PC = World->GetFirstPlayerController(); PC && PC->PlayerCameraManager)
        {
            if (bSnapCut)
                PC->PlayerCameraManager->SetGameCameraCutThisFrame();
            PC->PlayerCameraManager->UpdateCamera(0.f);
        }
    }
}

int32 ARangeBattleCamera::FindBestActionWalker(int32 PreferredTeam, int32 ExcludeIndex) const
{
    int32 BestIdx = INDEX_NONE;
    float BestScore = -1.e9f;

    for (int32 Idx = 0; Idx < Tracked.Num(); ++Idx)
    {
        if (Idx == ExcludeIndex || !Tracked[Idx].bAlive) continue;
        float Score = Tracked[Idx].ActionScore;
        if (PreferredTeam != INDEX_NONE && Tracked[Idx].Team == PreferredTeam) Score += 1.8f;
        if (Idx == FocalIndex) Score += 1.5f;
        if (Score > BestScore)
        {
            BestScore = Score;
            BestIdx = Idx;
        }
    }

    if (BestIdx == INDEX_NONE && ExcludeIndex != INDEX_NONE && Tracked.IsValidIndex(ExcludeIndex) && Tracked[ExcludeIndex].bAlive)
        return ExcludeIndex;
    return BestIdx;
}

int32 ARangeBattleCamera::FindBestJumpWalker(double Now) const
{
    int32 BestIdx = INDEX_NONE;
    float BestScore = -1.e9f;
    for (int32 Idx = 0; Idx < Tracked.Num(); ++Idx)
    {
        const FTrackedWalker& E = Tracked[Idx];
        if (!E.bAlive || !E.Walker.IsValid()) continue;
        if (!E.bJetting && !E.bAirborne) continue;
        // In 8v8, only cut to a jumper that is actively firing or near combat.
        if (BattleTeamSize > 4 && !E.bFiringNow && (Now - E.LastShotSeenTime) > 2.5 && E.ActionScore < 7.5f)
            continue;
        float Score = E.ActionScore + (E.bJetting ? 4.f : 1.f);
        if (Score > BestScore)
        {
            BestScore = Score;
            BestIdx = Idx;
        }
    }
    return BestIdx;
}

int32 ARangeBattleCamera::FindRecentKillWalker(double Now) const
{
    for (int32 Idx = 0; Idx < Tracked.Num(); ++Idx)
    {
        if (!Tracked[Idx].bAlive && Tracked[Idx].Walker.IsValid() && (Now - Tracked[Idx].DeathTime) < 0.8)
            return Idx;
    }
    return INDEX_NONE;
}

ARangeWalker* ARangeBattleCamera::FindEngagementTarget(int32 WalkerIndex) const
{
    if (!Tracked.IsValidIndex(WalkerIndex) || !Tracked[WalkerIndex].Walker.IsValid()) return nullptr;
    const ARangeWalker* Focal = Tracked[WalkerIndex].Walker.Get();
    const int32 FocalTeam = Tracked[WalkerIndex].Team;

    if (ARangeWalker* Selected = Focal->GetSelectedContact(); IsWalkerAlive(Selected))
        return Selected;

    if (ARangeWalker* Victim = Focal->GetLastShot().Victim.Get(); IsWalkerAlive(Victim))
        return Victim;

    ARangeWalker* Nearest = nullptr;
    double BestDist = 1.e12;
    const FVector FocalLoc = Focal->GetActorLocation();
    for (const FTrackedWalker& Other : Tracked)
    {
        if (Other.Team == FocalTeam || !Other.bAlive || !Other.Walker.IsValid()) continue;
        const double D = FVector::Dist2D(FocalLoc, Other.CachedLocation);
        if (D < BestDist)
        {
            BestDist = D;
            Nearest = Other.Walker.Get();
        }
    }
    return Nearest;
}

void ARangeBattleCamera::ComputeFrontlineCluster(FVector& OutCentroid, FVector& OutTeam0Center, FVector& OutTeam1Center,
                                                 double& OutRadius, int32& OutAliveCount) const
{
    OutCentroid = FVector::ZeroVector;
    OutTeam0Center = FVector::ZeroVector;
    OutTeam1Center = FVector::ZeroVector;
    OutRadius = 2400.;
    OutAliveCount = 0;

    // Weight by action score so the camera frames the active frontline clash rather than distant stragglers.
    double SumW = 0., SumW0 = 0., SumW1 = 0.;
    for (const FTrackedWalker& E : Tracked)
    {
        if (!E.bAlive) continue;
        ++OutAliveCount;
        const double W = FMath::Max(0.5, static_cast<double>(E.ActionScore));
        OutCentroid += E.CachedLocation * W;
        SumW += W;
        if (E.Team == 0) { OutTeam0Center += E.CachedLocation * W; SumW0 += W; }
        else { OutTeam1Center += E.CachedLocation * W; SumW1 += W; }
    }

    if (OutAliveCount == 0)
    {
        // All mechs destroyed: fall back to average wreck position.
        int32 Count = 0;
        for (const FTrackedWalker& E : Tracked)
        {
            if (!E.Walker.IsValid()) continue;
            OutCentroid += E.Walker->GetActorLocation();
            ++Count;
        }
        if (Count > 0) OutCentroid /= static_cast<double>(Count);
        OutTeam0Center = OutCentroid - FVector(1000., 0., 0.);
        OutTeam1Center = OutCentroid + FVector(1000., 0., 0.);
        return;
    }

    OutCentroid /= SumW;
    OutTeam0Center = SumW0 > 0. ? (OutTeam0Center / SumW0) : OutCentroid;
    OutTeam1Center = SumW1 > 0. ? (OutTeam1Center / SumW1) : OutCentroid;

    // Measure weighted 75th-percentile-like spread around the frontline centroid so one far flanker doesn't blow out zoom.
    TArray<double> Dists;
    Dists.Reserve(OutAliveCount);
    for (const FTrackedWalker& E : Tracked)
        if (E.bAlive) Dists.Add(FVector::Dist2D(OutCentroid, E.CachedLocation));
    Dists.Sort();
    const int32 QuantIdx = FMath::Clamp(FMath::FloorToInt(Dists.Num() * 0.75f), 0, Dists.Num() - 1);
    OutRadius = FMath::Max(1600., Dists[QuantIdx]);
}

float ARangeBattleCamera::ComputeTotalHealth(const ARangeWalker& Walker)
{
    const auto& Model = Walker.GetDamageModel();
    float Sum = 0.f;
    for (const auto& Part : Model.Definition().Regions)
    {
        const auto& H = Model.GetHealth(Part.Region);
        Sum += H.Armor + H.Structure;
    }
    return Sum;
}

bool ARangeBattleCamera::IsWalkerAlive(const ARangeWalker* Walker)
{
    return IsValid(Walker) && !Walker->GetDamageModel().IsMechDestroyed() && !Walker->IsCollapsing() && !Walker->IsWreckAtRest();
}

bool ARangeBattleCamera::IsWalkerFiringNow(const ARangeWalker& Walker, double Now)
{
    if (Now - Walker.GetLastShot().Time < 0.35) return true;
    for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
    {
        FVector Start, End;
        if (Walker.GetActiveBeamSegment(Mount, Start, End)) return true;
    }
    return false;
}

const TCHAR* ARangeBattleCamera::ShotModeLabel(EBattleShotMode Mode)
{
    switch (Mode)
    {
    case EBattleShotMode::OpeningEstablish: return TEXT("OpeningEstablish");
    case EBattleShotMode::ActionOverShoulder: return TEXT("ActionOverShoulder");
    case EBattleShotMode::JumpDrama: return TEXT("JumpDrama");
    case EBattleShotMode::BattleGroupOverview: return TEXT("BattleGroupOverview");
    case EBattleShotMode::KillHold: return TEXT("KillHold");
    }
    return TEXT("Unknown");
}

void ARangeBattleCamera::SetupFrameCapture()
{
    bCaptureEnabled = false;
    bCaptureInFlight = false;
    WarmupTicksRemaining = 1;
    CaptureDirectory.Reset();
    CaptureFps = 24.;
    CaptureAccumulator = 0.;
    RequestedFrameIndex = 0;
    CapturedFrameCount = 0;
    WrittenFrameCount = 0;
    FailedWriteCount = 0;
    PendingWrites.Reset();
    WriteQueue = nullptr;

    FString RawDir;
    if (!FParse::Value(FCommandLine::Get(), TEXT("CanyonBattleFrames="), RawDir))
        return;

    RawDir = StripOuterQuotes(RawDir);
    if (RawDir.IsEmpty()) return;

    if (!FApp::CanEverRender() || GUsingNullRHI || !GDynamicRHI)
    {
        UE_LOG(LogTemp, Warning, TEXT("CanyonBattleCamera | -CanyonBattleFrames requested but rendering is unavailable (NullRHI); skipping capture."));
        return;
    }

    double ParsedFps = 24.;
    if (FParse::Value(FCommandLine::Get(), TEXT("CanyonBattleFPS="), ParsedFps))
        CaptureFps = FMath::Clamp(ParsedFps, 1., 120.);

    FString FormatArg;
    CaptureFormat = EBattleCaptureFormat::PNG;
    CaptureExtension = TEXT("png");
    if (FParse::Value(FCommandLine::Get(), TEXT("CanyonBattleFormat="), FormatArg))
    {
        FormatArg = StripOuterQuotes(FormatArg).ToLower();
        if (FormatArg == TEXT("jpg") || FormatArg == TEXT("jpeg"))
        {
            CaptureFormat = EBattleCaptureFormat::JPEG;
            CaptureExtension = TEXT("jpg");
        }
        else if (FormatArg == TEXT("bmp"))
        {
            CaptureFormat = EBattleCaptureFormat::BMP;
            CaptureExtension = TEXT("bmp");
        }
    }

    CaptureDirectory = FPaths::ConvertRelativePathToFull(RawDir);
    if (!IFileManager::Get().MakeDirectory(*CaptureDirectory, true))
    {
        UE_LOG(LogTemp, Error, TEXT("CanyonBattleCamera | failed to create capture directory: %s"), *CaptureDirectory);
        return;
    }

    WriteQueue = &FModuleManager::LoadModuleChecked<IImageWriteQueueModule>(TEXT("ImageWriteQueue")).GetWriteQueue();
    OnScreenshotHandle = UGameViewportClient::OnScreenshotCaptured().AddUObject(
        this, &ARangeBattleCamera::HandleScreenshotCaptured);
    bCaptureEnabled = true;
}

void ARangeBattleCamera::TickFrameCapture(float DeltaSeconds, double Now)
{
    if (!bCaptureEnabled) return;

    PruneCompletedWrites(false);

    const UWorld* World = GetWorld();
    const UGameViewportClient* GameViewport = World ? World->GetGameViewport() : nullptr;
    const FViewport* Viewport = GameViewport ? GameViewport->Viewport : nullptr;
    if (!Viewport) return;
    const FIntPoint Size = Viewport->GetSizeXY();
    if (Size.X <= 0 || Size.Y <= 0) return;

    if (WarmupTicksRemaining > 0)
    {
        --WarmupTicksRemaining;
        return;
    }

    CaptureAccumulator += static_cast<double>(DeltaSeconds);
    const double Interval = 1. / CaptureFps;

    const bool bDue = (CapturedFrameCount == 0 && !bCaptureInFlight) || (CaptureAccumulator + 1.e-4 >= Interval);
    if (!bDue || bCaptureInFlight || FScreenshotRequest::IsScreenshotRequested())
        return;

    // Backpressure: prevent unbounded RAM growth if GPU rendering outpaces background PNG encoding.
    while (PendingWrites.Num() >= MaxPendingImageWrites)
    {
        if (PendingWrites[0].IsValid())
        {
            PendingWrites[0].Wait();
            if (PendingWrites[0].Get()) ++WrittenFrameCount;
            else ++FailedWriteCount;
        }
        PendingWrites.RemoveAt(0);
    }

    if (CapturedFrameCount > 0 || CaptureAccumulator >= Interval)
    {
        CaptureAccumulator = FMath::Max(0., CaptureAccumulator - Interval);
        if (CaptureAccumulator > Interval)
            CaptureAccumulator = FMath::Fmod(CaptureAccumulator, Interval);
    }

    PendingCaptureFilename = CaptureDirectory / FString::Printf(TEXT("frame_%06d.%s"), RequestedFrameIndex, *CaptureExtension);
    PendingCaptureGameTime = Now;
    PendingCaptureShotLabel = ShotModeLabel(CurrentShotMode);
    const bool bHasValidFocal = Tracked.IsValidIndex(FocalIndex) && Tracked[FocalIndex].Walker.IsValid();
    PendingCaptureFocusLabel = bHasValidFocal
        ? FString(Tracked[FocalIndex].Walker->GetChassisLabel())
        : TEXT("Frontline");
    PendingCaptureFocalSeat = bHasValidFocal ? Tracked[FocalIndex].OriginalSeat : -1;

    bCaptureInFlight = true;
    // bInShowUI=false captures the 3D scene backbuffer cleanly without Slate menu/HUD overlays.
    FScreenshotRequest::RequestScreenshot(PendingCaptureFilename, false, false);
}

void ARangeBattleCamera::HandleScreenshotCaptured(int32 Width, int32 Height, const TArray<FColor>& Pixels)
{
    if (!bCaptureEnabled || !bCaptureInFlight) return;

    bCaptureInFlight = false;
    EnqueueFrameWrite(Width, Height, Pixels, PendingCaptureFilename, PendingCaptureGameTime,
        PendingCaptureShotLabel, PendingCaptureFocusLabel, PendingCaptureFocalSeat);
}

void ARangeBattleCamera::EnqueueFrameWrite(int32 Width, int32 Height, const TArray<FColor>& Pixels,
                                           const FString& Filename, double GameTimeSec,
                                           const FString& ShotLabel, const FString& FocusLabel, int32 FocalSeat)
{
    if (!WriteQueue || Width <= 0 || Height <= 0 || Pixels.Num() != Width * Height)
        return;

    TUniquePtr<FImageWriteTask> Task = MakeUnique<FImageWriteTask>();
    Task->Filename = Filename;
    Task->bOverwriteFile = true;

    switch (CaptureFormat)
    {
    case EBattleCaptureFormat::JPEG:
        Task->Format = EImageFormat::JPEG;
        Task->CompressionQuality = 92;
        break;
    case EBattleCaptureFormat::BMP:
        Task->Format = EImageFormat::BMP;
        Task->CompressionQuality = 0;
        break;
    case EBattleCaptureFormat::PNG:
    default:
        Task->Format = EImageFormat::PNG;
        Task->CompressionQuality = -1;
        break;
    }

    TArray64<FColor> OpaqueCopy(Pixels.GetData(), Pixels.Num());
    for (FColor& Px : OpaqueCopy)
        Px.A = 255;
    Task->PixelData = MakeUnique<TImagePixelData<FColor>>(FIntPoint(Width, Height), MoveTemp(OpaqueCopy));

    PendingWrites.Add(WriteQueue->Enqueue(MoveTemp(Task)));

    const int32 FrameNum = RequestedFrameIndex;
    ++RequestedFrameIndex;
    ++CapturedFrameCount;
    LastCapturedGameTime = GameTimeSec;

    const double WallSec = FPlatformTime::Seconds() - CoverageStartWallTime;
    FrameManifestLines.Add(FString::Printf(TEXT("%d,%s,%.6f,%.6f,%s,\"%s\",%d"),
        FrameNum, *FPaths::GetCleanFilename(Filename), GameTimeSec - CoverageStartGameTime, WallSec,
        *ShotLabel, *FocusLabel.Replace(TEXT("\""), TEXT("'")), FocalSeat));
}

void ARangeBattleCamera::PruneCompletedWrites(bool bWaitAll)
{
    for (int32 I = 0; I < PendingWrites.Num();)
    {
        if (!PendingWrites[I].IsValid())
        {
            PendingWrites.RemoveAt(I);
            continue;
        }
        if (bWaitAll || PendingWrites[I].IsReady())
        {
            if (bWaitAll) PendingWrites[I].Wait();
            if (PendingWrites[I].Get()) ++WrittenFrameCount;
            else ++FailedWriteCount;
            PendingWrites.RemoveAt(I);
        }
        else
        {
            ++I;
        }
    }
}
