#include "RangeCanyonBenchmark.h"
#include "RangeKeyBindings.h"

#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "RangeCanyonBenchmarkRoute.h"
#include "RangeGameMode.h"
#include "RangeMaps.h"
#include "RangeVideoSettings.h"
#include "RangeWalker.h"
#include "RHI.h"
#include "RHIStrings.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "UObject/Package.h"
#include "UnrealClient.h"

namespace
{
using RangeCanyonBenchmarkRoute::Passes;
constexpr int32 PassCount = UE_ARRAY_COUNT(Passes);
constexpr double WarmupSeconds = 5.;
constexpr double TravelSeconds = 10.;

bool IsCanyon(const UWorld& World)
{
    return FName(*UWorld::RemovePIEPrefix(World.GetPackage()->GetName())) == RangeMaps::DefaultPackage();
}

// Menu runs keep the match paused. Give water, wind and other time-driven materials a moving
// clock on the flythrough without advancing the player's drop or its gameplay timers.
class FCanyonRenderClock final : public FWorldSceneViewExtension
{
public:
    FCanyonRenderClock(const FAutoRegister& AutoRegister, UWorld* World)
        : FWorldSceneViewExtension(AutoRegister, World)
        , TimeOffset(World->GetTimeSeconds() - World->GetRealTimeSeconds())
    {}

    virtual void SetupViewFamily(FSceneViewFamily& Family) override
    {
        const auto& Time = Family.Time;
        Family.Time = FGameTime::CreateDilated(Time.GetRealTimeSeconds(), Time.GetDeltaRealTimeSeconds(),
            TimeOffset + Time.GetRealTimeSeconds(), Time.GetDeltaRealTimeSeconds());
    }

private:
    double TimeOffset;
};
}

bool ARangeCanyonBenchmark::StartFromMenu(ARangeWalker& Pilot, FOnCanyonBenchmarkFinished Callback)
{
    UWorld* World = Pilot.GetWorld();
    if (!World || !IsCanyon(*World) || !Pilot.IsLocallyControlled() || !Pilot.IsPlayerControlled() ||
        (!Pilot.GetHangar() && !Pilot.GetPauseMenu()) || !World->GetGameViewport()) return false;
    for (TActorIterator<ARangeCanyonBenchmark> It(World); It; ++It)
        if (!It->bFinished) return false;

    auto* Run = World->SpawnActorDeferred<ARangeCanyonBenchmark>(StaticClass(), FTransform::Identity, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Run) return false;
    Run->bFromMenu = true;
    Run->MenuPilot = &Pilot;
    Run->OnFinished = MoveTemp(Callback);
    Run->FinishSpawning(FTransform::Identity);
    return true;
}

void ARangeCanyonBenchmark::BeginPlay()
{
    Super::BeginPlay();
    if (!IsCanyon(*GetWorld()) ||
        !FApp::CanEverRender() || GUsingNullRHI || !GDynamicRHI)
    {
        Finish(1, TEXT("Canyon benchmark requires the October 2017 Canyon map and a rendering viewport."));
        return;
    }
    if (FApp::UseFixedTimeStep() || FApp::IsBenchmarking() || GEngine->bUseFixedFrameRate)
    {
        Finish(1, TEXT("Canyon benchmark requires real-time rendering. Remove the fixed timestep or fixed FPS option."));
        return;
    }
    if (bFromMenu || !FParse::Value(FCommandLine::Get(), TEXT("CanyonBenchmarkOutput="), OutputDirectory) || OutputDirectory.IsEmpty())
    {
        OutputDirectory = FPaths::ProjectSavedDir() / TEXT("CanyonBenchmarks") /
            (FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S-")) + FGuid::NewGuid().ToString());
    }
    OutputDirectory = FPaths::ConvertRelativePathToFull(OutputDirectory);
    if (bFromMenu)
    {
        auto* Pilot = MenuPilot.Get();
        auto* Player = Pilot ? Cast<APlayerController>(Pilot->GetController()) : nullptr;
        if (!Player || !Player->PlayerCameraManager || !Pilot->SetMenuVisibleForBenchmark(false))
        {
            Finish(1, TEXT("Could not open the Canyon benchmark camera."));
            return;
        }
        bMenuHidden = true;
        TakeCamera(*Player);
    }
    else
    {
        if (!IFileManager::Get().MakeDirectory(*OutputDirectory, true) || FPaths::FileExists(OutputDirectory / TEXT("Summary.csv")))
        {
            Finish(1, FString::Printf(TEXT("Canyon benchmark needs a writable run folder with no existing Summary.csv: %s"), *OutputDirectory));
            return;
        }
        GEngine->bSmoothFrameRate = false;
        GEngine->SetMaxFPS(0.f);
        IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"))->Set(0, ECVF_SetByCode);
    }
    GetCameraComponent()->SetFieldOfView(80.f);
    GetCameraComponent()->SetConstraintAspectRatio(false);
    UGameViewportClient::OnViewportRendered().AddUObject(this, &ARangeCanyonBenchmark::OnFrameDrawn);
}

void ARangeCanyonBenchmark::EndPlay(const EEndPlayReason::Type Reason)
{
    UGameViewportClient::OnViewportRendered().RemoveAll(this);
    RenderClock.Reset();
    if (bMenuHidden && Reason == EEndPlayReason::Destroyed)
    {
        RestoreMenu();
        Result.Message = TEXT("Canyon benchmark stopped.");
        Result.AverageFps.Reset();
        OnFinished.ExecuteIfBound(Result);
    }
    Super::EndPlay(Reason);
}

void ARangeCanyonBenchmark::TakeCamera(APlayerController& Player)
{
    if (bFromMenu)
    {
        PreviousViewTarget = Player.GetViewTarget();
        bWasAutoManagingCamera = Player.bAutoManageActiveCameraTarget;
        bWasCameraMovable = GetWorld()->bIsCameraMoveableWhenPaused;
        if (auto* HUD = Player.GetHUD())
        {
            bWasShowingHUD = HUD->bShowHUD;
            HUD->bShowHUD = false;
        }
        GetWorld()->bIsCameraMoveableWhenPaused = true;
        if (GetWorld()->IsPaused())
            RenderClock = FSceneViewExtensions::NewExtension<FCanyonRenderClock>(GetWorld());
    }
    else Player.SetCinematicMode(true, false, true, true, true);
    Player.bAutoManageActiveCameraTarget = false;
    Player.SetViewTarget(this);
    bBlockInput = true;
    InputPriority = MAX_int32;
    EnableInput(&Player);
    InputComponent->BindAction(TEXT("PauseRange"), IE_Pressed, this, &ARangeCanyonBenchmark::Cancel).bExecuteWhenPaused = true;
}

void ARangeCanyonBenchmark::RestoreMenu()
{
    bMenuHidden = false;
    RenderClock.Reset();
    GetWorld()->bIsCameraMoveableWhenPaused = bWasCameraMovable;
    auto* Pilot = MenuPilot.Get();
    auto* Player = Pilot ? Cast<APlayerController>(Pilot->GetController()) : nullptr;
    if (!Player) return;
    DisableInput(Player);
    Player->SetViewTarget(PreviousViewTarget.IsValid() ? PreviousViewTarget.Get() : Pilot);
    Player->PlayerCameraManager->UpdateCamera(0.f);
    Player->PlayerCameraManager->SetGameCameraCutThisFrame();
    Player->bAutoManageActiveCameraTarget = bWasAutoManagingCamera;
    if (auto* HUD = Player->GetHUD()) HUD->bShowHUD = bWasShowingHUD;
    Pilot->SetMenuVisibleForBenchmark(true);
}

void ARangeCanyonBenchmark::PlaceCamera(const FTransform& Pose)
{
    SetActorTransform(Pose);
    // Paused player controllers process Escape but skip the regular camera update.
    if (bFromMenu && GetWorld()->IsPaused())
        GetWorld()->GetFirstPlayerController()->PlayerCameraManager->UpdateCamera(0.f);
}

void ARangeCanyonBenchmark::CaptureSettings(FViewport& Viewport)
{
    const FIntPoint Size = Viewport.GetSizeXY();
    const auto& Console = IConsoleManager::Get();
    const auto* Game = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    const auto Options = RangeVideoSettings::Read();
    const auto& Q = Options.Quality;
    const TCHAR* Mode = Options.Mode == EWindowMode::Windowed ? TEXT("Windowed") :
        Options.Mode == EWindowMode::Fullscreen ? TEXT("Fullscreen") : TEXT("Borderless");
    SettingsAtStart = FString::Printf(TEXT("build %s | GPU %s | driver %s | %s / %s | viewport %dx%d | quality tier %d | render scale %.1f%% | dynamic resolution %d | VSync %d | max FPS %.1f"),
        Game ? *Game->GetBuildLabel() : TEXT("unknown"), *GRHIAdapterName, *GRHIAdapterUserDriverVersion,
        GDynamicRHI->GetName(), *LexToString(GMaxRHIShaderPlatform), Size.X, Size.Y, RangeVideoSettings::Preset(Options),
        Console.FindConsoleVariable(TEXT("r.ScreenPercentage"))->GetFloat(), GEngine->GetDynamicResolutionUserSetting(),
        Console.FindConsoleVariable(TEXT("r.VSync"))->GetInt(), GEngine->GetMaxFPS());
    UE_LOG(LogTemp, Display, TEXT("Canyon benchmark | %s"), *SettingsAtStart);
    SettingsAtStart += FString::Printf(TEXT("\nWindow mode: %s\nQuality groups (0 Low to 4 Cinematic)\n")
        TEXT("View distance=%d, Anti-aliasing=%d, Shadows=%d, Global illumination=%d, Reflections=%d, Post processing=%d, ")
        TEXT("Textures=%d, Effects=%d, Foliage=%d, Shading=%d, Landscape=%d\n"),
        Mode, Q.ViewDistanceQuality, Q.AntiAliasingQuality, Q.ShadowQuality, Q.GlobalIlluminationQuality, Q.ReflectionQuality,
        Q.PostProcessQuality, Q.TextureQuality, Q.EffectsQuality, Q.FoliageQuality, Q.ShadingQuality, Q.LandscapeQuality);
}

void ARangeCanyonBenchmark::OnFrameDrawn(FViewport* Viewport)
{
    const UGameViewportClient* GameViewport = GetWorld()->GetGameViewport();
    if (bFinished || !GameViewport || Viewport != GameViewport->Viewport || IsEngineExitRequested()) return;
    const double Now = FPlatformTime::Seconds();
    if (PassIndex == INDEX_NONE)
    {
        APlayerController* Player = GetWorld()->GetFirstPlayerController();
        if (!Player || !Player->GetPawn()) return;
        if (!bFromMenu) TakeCamera(*Player);
        CaptureSettings(*Viewport);
        PassIndex = 0;
        BeginPass(Now);
        return;
    }

    const double Elapsed = Now - PhaseStart;
    if (!bMeasuring)
    {
        if (Elapsed >= WarmupSeconds)
        {
            bMeasuring = true;
            PhaseStart = Now;
            ShowProgress();
        }
        return;
    }

    // Count one full wall-clock interval per draw, including slow frames. Each final pose is drawn before the cut.
    ++PassFrames;
    if (!bEndPoseQueued)
    {
        const double Alpha = FMath::Min(Elapsed / TravelSeconds, 1.);
        PlaceCamera(Passes[PassIndex].CameraAt(Alpha));
        bEndPoseQueued = Alpha >= 1.;
        return;
    }

    Record(Passes[PassIndex].Name, PassFrames, Elapsed);
    TotalFrames += PassFrames;
    TotalSeconds += Elapsed;
    if (++PassIndex < PassCount) BeginPass(Now);
    else SaveResult();
}

void ARangeCanyonBenchmark::BeginPass(double Now)
{
    bMeasuring = false;
    bEndPoseQueued = false;
    PassFrames = 0;
    PhaseStart = Now;
    const auto& Pass = Passes[PassIndex];
    PlaceCamera(Pass.CameraAt(0.));
    GetWorld()->GetFirstPlayerController()->PlayerCameraManager->SetGameCameraCutThisFrame();
    UE_LOG(LogTemp, Display, TEXT("Canyon benchmark | pass %d/%d | %s | from %s to %s"),
        PassIndex + 1, PassCount, Pass.Name,
        *GetActorLocation().ToCompactString(), *Pass.CameraAt(1.).GetLocation().ToCompactString());
    ShowProgress();
}

void ARangeCanyonBenchmark::ShowProgress() const
{
    const FString Status = FString::Printf(TEXT("Canyon benchmark  %d/%d    %s    %s    (%s to stop)"),
        PassIndex + 1, PassCount, Passes[PassIndex].Name,
        bMeasuring ? TEXT("Measuring") : TEXT("Warming up"), *RangeKeyBindings::ActionLabel(TEXT("PauseRange")));
    GEngine->AddOnScreenDebugMessage(static_cast<uint64>(GetUniqueID()), WarmupSeconds + TravelSeconds + 1.f, FColor::White, Status);
}

void ARangeCanyonBenchmark::Record(const TCHAR* Name, int32 Frames, double Seconds)
{
    const double Fps = Frames / Seconds;
    if (bFromMenu) Result.AverageFps.Emplace(FString(Name), Fps);
    const FString EscapedName = FString(Name).Replace(TEXT("\""), TEXT("\"\""));
    Csv += FString::Printf(TEXT("\"%s\",%d,%.6f,%.3f\n"), *EscapedName, Frames, Seconds, Fps);
    UE_LOG(LogTemp, Display, TEXT("Canyon benchmark | %s | %d frames | %.3f s | average %.2f FPS"), Name, Frames, Seconds, Fps);
}

void ARangeCanyonBenchmark::SaveResult()
{
    Record(TEXT("Overall"), TotalFrames, TotalSeconds);
    const FString Final = OutputDirectory / TEXT("Summary.csv");
    auto& Files = IFileManager::Get();
    if (bFromMenu && (!Files.MakeDirectory(*OutputDirectory, true) ||
        !FFileHelper::SaveStringToFile(SettingsAtStart, *(OutputDirectory / TEXT("Settings.txt")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)))
    {
        Finish(1, FString::Printf(TEXT("Could not save the Canyon benchmark settings in %s"), *OutputDirectory));
        return;
    }
    const FString Temp = FPaths::CreateTempFilename(*OutputDirectory, TEXT("Summary-"), TEXT(".tmp"));
    if (!FFileHelper::SaveStringToFile(Csv, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
        !Files.Move(*Final, *Temp, false))
    {
        Files.Delete(*Temp);
        Finish(1, FString::Printf(TEXT("Canyon benchmark failed to write %s"), *Final));
        return;
    }
    UE_LOG(LogTemp, Display, TEXT("Canyon benchmark complete | %s"), *Final);
    Result.ReportPath = Final;
    Finish(0, TEXT("Canyon benchmark complete."));
}

void ARangeCanyonBenchmark::Cancel()
{
    Finish(2, TEXT("Canyon benchmark canceled."));
}

void ARangeCanyonBenchmark::Finish(uint8 Status, const FString& Message)
{
    if (bFinished) return;
    bFinished = true;
    UGameViewportClient::OnViewportRendered().RemoveAll(this);
    if (GEngine) GEngine->RemoveOnScreenDebugMessage(static_cast<uint64>(GetUniqueID()));
    if (Status == 1)
    {
        UE_LOG(LogTemp, Error, TEXT("%s"), *Message);
    }
    if (Status == 2)
    {
        UE_LOG(LogTemp, Display, TEXT("%s"), *Message);
    }
    if (!bFromMenu)
    {
        FPlatformMisc::RequestExitWithStatus(false, Status);
        return;
    }
    if (bMenuHidden) RestoreMenu();
    Result.Message = Message;
    if (Status != 0) Result.AverageFps.Reset();
    OnFinished.ExecuteIfBound(Result);
    Destroy();
}
