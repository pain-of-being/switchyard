#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/GenericWindow.h"
#include "Scalability.h"

namespace RangeVideoSettings
{
    struct FOptions
    {
        // Physical pixels. In borderless desktop mode this is always the desktop of the game's monitor.
        FIntPoint Resolution = FIntPoint::ZeroValue;
        EWindowMode::Type Mode = EWindowMode::Windowed;
        // ResolutionQuality is the engine's screen percentage: 100 renders natively, 0 uses the project default.
        Scalability::FQualityLevels Quality;
        // Frames per second; 0 is unlimited.
        float FrameLimit = 0.f;
        bool bVSync = false;
    };

    // What is on screen now, which can differ from the saved resolution on a first run or after a window drag.
    FOptions Read();
    // Startup graphics for the local default launcher.
    void ApplyLauncherQuality();
    // The desktop size of the monitor the game window is on.
    FIntPoint DesktopResolution();
    // Fullscreen: the monitor's own modes. Borderless: the desktop. Windowed: common sizes that fit, plus Current.
    // Sorted by width, then height.
    TArray<FIntPoint> Resolutions(EWindowMode::Type Mode, FIntPoint Current);
    // Whether moving from Original to Desired changes the window mode or size, and so needs a confirmation.
    bool DisplayChanged(const FOptions& Original, const FOptions& Desired);
    // Shows Desired's resolution and mode without saving them; an exit during the preview keeps the old display.
    void PreviewDisplay(const FOptions& Desired);
    // Returns to Original's resolution and mode and ends any preview.
    void RestoreDisplay(const FOptions& Original);
    // Applies every option, ends any preview and saves it to GameUserSettings.ini for the next launch.
    void Commit(const FOptions& Desired);
    // The engine scalability preset whose group levels match (0 Low to 4 Cinematic), or -1 for a custom mix.
    // The screen percentage is not part of a preset.
    int32 Preset(const FOptions& Options);
    // Every group as the engine's preset at Level sets them; the screen percentage is kept.
    void SetPreset(FOptions& Options, int32 Level);

#if PLATFORM_MAC
    // A Mac game always starts on Metal. The Windows values keep their order so shared code compiles unchanged.
    enum class EBackend : uint8 { DX11, DX12, Vulkan, DX12SM5, Metal };
    inline constexpr EBackend RendererChoices[] = {EBackend::Metal};
#else
    // Graphics backends a Windows game can start on. The engine chooses one only at startup.
    enum class EBackend : uint8 { DX11, DX12, Vulkan, DX12SM5 };
    inline constexpr EBackend RendererChoices[] = {EBackend::DX11, EBackend::DX12, EBackend::DX12SM5, EBackend::Vulkan};
#endif
    const TCHAR* BackendLabel(EBackend Backend);
    // The backend this run draws with.
    EBackend ActiveBackend();
    // The backend the next launch starts on: the pilot's saved choice, else the project default.
    EBackend PreferredBackend();
    // Saves the API and shader model together for the next launch. A -dx11, -dx12 or -vulkan launch flag still wins.
    void SetPreferredBackend(EBackend Backend);
    // Whether this machine's driver supports the backend and this build carries its shaders.
    bool BackendAvailable(EBackend Backend);
}
