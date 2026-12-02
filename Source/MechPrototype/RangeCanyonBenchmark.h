#pragma once

#include "Camera/CameraActor.h"
#include "RangeCanyonBenchmark.generated.h"

class ARangeWalker;
class FViewport;
class FWorldSceneViewExtension;

struct FCanyonBenchmarkResult
{
    FString Message;
    FString ReportPath;
    TArray<TPair<FString, double>> AverageFps;
};
DECLARE_DELEGATE_OneParam(FOnCanyonBenchmarkFinished, const FCanyonBenchmarkResult&);

// Created only for a Canyon benchmark. Frame intervals come from draws of the player's game viewport.
UCLASS(Transient, NotPlaceable)
class ARangeCanyonBenchmark : public ACameraActor
{
    GENERATED_BODY()

public:
    static bool StartFromMenu(ARangeWalker& Pilot, FOnCanyonBenchmarkFinished OnFinished);

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    void OnFrameDrawn(FViewport* Viewport);
    void TakeCamera(APlayerController& Player);
    void PlaceCamera(const FTransform& Pose);
    void RestoreMenu();
    void CaptureSettings(FViewport& Viewport);
    void BeginPass(double Now);
    void ShowProgress() const;
    void Record(const TCHAR* Name, int32 Frames, double Seconds);
    void SaveResult();
    void Cancel();
    void Finish(uint8 Status, const FString& Message);

    bool bFromMenu = false;
    bool bMenuHidden = false;
    bool bFinished = false;
    bool bWasAutoManagingCamera = false;
    bool bWasCameraMovable = false;
    bool bWasShowingHUD = false;
    TWeakObjectPtr<ARangeWalker> MenuPilot;
    TWeakObjectPtr<AActor> PreviousViewTarget;
    TSharedPtr<FWorldSceneViewExtension, ESPMode::ThreadSafe> RenderClock;
    FOnCanyonBenchmarkFinished OnFinished;
    FCanyonBenchmarkResult Result;
    FString SettingsAtStart;
    FString OutputDirectory;
    FString Csv = TEXT("Section,Frames,Seconds,AverageFPS\n");
    int32 PassIndex = INDEX_NONE;
    int32 PassFrames = 0;
    int32 TotalFrames = 0;
    double PhaseStart = 0.;
    double TotalSeconds = 0.;
    bool bMeasuring = false;
    bool bEndPoseQueued = false;
};
