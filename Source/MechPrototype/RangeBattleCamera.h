#pragma once

#include "Async/Future.h"
#include "Camera/CameraActor.h"
#include "RangeBattleCamera.generated.h"

class APlayerController;
class ARangeWalker;
class IImageWriteQueue;

enum class EBattleShotMode : uint8
{
    OpeningEstablish,
    ActionOverShoulder,
    JumpDrama,
    BattleGroupOverview,
    KillHold
};

enum class EBattleCaptureFormat : uint8
{
    PNG,
    JPEG,
    BMP
};

// Action-focused third-person spectator camera and deterministic viewport frame recorder
// for live Canyon AI battles (2v2 jump-drama & 8v8 group/closer coverage).
//
// Command-line options parsed in StartCoverage():
//   -CanyonBattleFrames=<abs directory>  Enable deterministic viewport frame capture
//   -CanyonBattleFPS=24                  Target capture cadence in game-time Hz (default 24)
//   -CanyonBattleFormat=png|jpg|bmp      Output image format (default png -> frame_000000.png)
//   -CanyonBattleCameraMode=auto|action|overview|chase  Director mode override (default auto)
//   -CanyonBattleFov=<degrees>           Optional fixed vertical/horizontal FOV override
UCLASS(Transient, NotPlaceable)
class ARangeBattleCamera : public ACameraActor
{
    GENERATED_BODY()

public:
    ARangeBattleCamera();

    // Begin spectator coverage for the spawned battle walkers.
    // Walkers [0 .. TeamSize-1] are treated as Team 0 and [TeamSize .. Num-1] as Team 1.
    void StartCoverage(const TArray<ARangeWalker*>& Walkers, int32 TeamSize);

    // Finalize the last frame, flush all queued image writes to disk, write FrameManifest.csv,
    // and cleanly unbind viewport screenshot delegates. Safe to call multiple times.
    void FinishCoverage();

    bool IsCovering() const { return bCoverageActive && !bFinished; }
    bool IsCapturingFrames() const { return bCaptureEnabled; }
    int32 GetCapturedFrameCount() const { return CapturedFrameCount; }
    int32 GetWrittenFrameCount() const { return WrittenFrameCount; }
    int32 GetFailedWriteCount() const { return FailedWriteCount; }
    const FString& GetCaptureDirectory() const { return CaptureDirectory; }
    double GetCaptureFps() const { return CaptureFps; }

    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    struct FTrackedWalker
    {
        TWeakObjectPtr<ARangeWalker> Walker;
        int32 OriginalSeat = INDEX_NONE;
        int32 Team = 0;
        float LastTotalHealth = 0.f;
        float RecentDamageTaken = 0.f;
        float RecentDamageDealt = 0.f;
        double LastShotSeenTime = -100.;
        double LastAirborneTime = -100.;
        double DeathTime = -100.;
        float ActionScore = 0.f;
        bool bAlive = false;
        bool bAirborne = false;
        bool bJetting = false;
        bool bFiringNow = false;
        FVector CachedLocation = FVector::ZeroVector;
        double LastGroundZ = 0.;
        double HalfHeight = 720.;
    };

    void EnsureCleanSpectatorView();
    void UpdateWalkerMetrics(float DeltaSeconds, double Now);
    void UpdateDirector(float DeltaSeconds, double Now);
    void ComputeShotPose(double Now, FVector& OutEye, FVector& OutFocus, float& OutFov) const;
    FVector ResolveCollisionSafeEye(const FVector& FocusAnchor, const FVector& DesiredEye, const TArray<const AActor*>& IgnoreActors) const;
    FVector ChooseUnobstructedEye(const FVector& FocusAnchor, const FVector& BaseForward, double BackDist, double SideDist, double UpDist, double SideSign) const;
    void ApplyCameraPose(float DeltaSeconds, const FVector& DesiredEye, const FVector& DesiredFocus, float DesiredFov, bool bSnapCut);

    double GetViewportAspect() const;
    double MinDistanceForVerticalSpan(double SpanCm, float HorizontalFovDeg, double FillFraction) const;
    double MinDistanceForHorizontalSpan(double SpanCm, float HorizontalFovDeg, double FillFraction) const;
    bool ComputeTeamFormation(int32 Team, FVector& OutCenter, double& OutRadius, double& OutAvgHalfHeight, double& OutActionWeight) const;
    int32 FindBestActionWalker(int32 PreferredTeam, int32 ExcludeIndex) const;
    int32 FindBestJumpWalker(double Now) const;
    int32 FindRecentKillWalker(double Now) const;
    ARangeWalker* FindEngagementTarget(int32 WalkerIndex) const;
    void ComputeFrontlineCluster(FVector& OutCentroid, FVector& OutTeam0Center, FVector& OutTeam1Center, double& OutRadius, int32& OutAliveCount) const;
    static float ComputeTotalHealth(const ARangeWalker& Walker);
    static bool IsWalkerAlive(const ARangeWalker* Walker);
    static bool IsWalkerFiringNow(const ARangeWalker& Walker, double Now);
    static const TCHAR* ShotModeLabel(EBattleShotMode Mode);

    void SetupFrameCapture();
    void TickFrameCapture(float DeltaSeconds, double Now);
    void HandleScreenshotCaptured(int32 Width, int32 Height, const TArray<FColor>& Pixels);
    void EnqueueFrameWrite(int32 Width, int32 Height, const TArray<FColor>& Pixels, const FString& Filename,
                           double GameTimeSec, const FString& ShotLabel, const FString& FocusLabel, int32 FocalSeat);
    void PruneCompletedWrites(bool bWaitAll);

    // Tracked battle state
    TArray<FTrackedWalker> Tracked;
    int32 BattleTeamSize = 2;
    bool bCoverageActive = false;
    bool bFinished = false;
    bool bCameraPoseInitialized = false;
    bool bPendingHardCut = false;
    bool bMenuCollapsed = false;
    bool bDisabledScreenMessages = false;
    double CoverageStartGameTime = 0.;
    double CoverageStartWallTime = 0.;

    // Director state
    EBattleShotMode CurrentShotMode = EBattleShotMode::OpeningEstablish;
    FString CameraModeOverride;
    float FovOverride = 0.f;
    int32 FocalIndex = INDEX_NONE;
    int32 LastHeroTeam = 0;
    double ShotStartedTime = 0.;
    double LastJumpCutTime = -100.;
    double OrbitPhaseRad = 0.;
    double PreferredSideSign = 1.;
    FVector SmoothedEye = FVector::ZeroVector;
    FVector SmoothedFocus = FVector::ZeroVector;
    float SmoothedFov = 68.f;

    // Viewport capture state
    bool bCaptureEnabled = false;
    bool bCaptureInFlight = false;
    int32 WarmupTicksRemaining = 0;
    FString CaptureDirectory;
    EBattleCaptureFormat CaptureFormat = EBattleCaptureFormat::PNG;
    FString CaptureExtension = TEXT("png");
    double CaptureFps = 24.;
    double CaptureAccumulator = 0.;
    double LastCapturedGameTime = -100.;
    int32 RequestedFrameIndex = 0;
    int32 CapturedFrameCount = 0;
    int32 WrittenFrameCount = 0;
    int32 FailedWriteCount = 0;
    FString PendingCaptureFilename;
    double PendingCaptureGameTime = 0.;
    FString PendingCaptureShotLabel;
    FString PendingCaptureFocusLabel;
    int32 PendingCaptureFocalSeat = INDEX_NONE;
    IImageWriteQueue* WriteQueue = nullptr;
    FDelegateHandle OnScreenshotHandle;
    TArray<TFuture<bool>> PendingWrites;
    TArray<FString> FrameManifestLines;
};
