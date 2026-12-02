#include "RangeVideoSettings.h"

#include "Containers/Ticker.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RHIStrings.h"
#include "UnrealClient.h"
#include "UnrealEngine.h"
#include "Widgets/SWindow.h"

#if PLATFORM_WINDOWS
namespace RangeVideoSettings
{
    bool WindowsDirect3DAvailable(EBackend Backend);
}
#endif

namespace RangeVideoSettings
{
namespace
{
// Smallest fullscreen mode offered.
constexpr int32 SmallestWidth = 1024;
constexpr int32 SmallestHeight = 720;
// Window sizes offered when windowed, where the framed window fits the monitor's work area.
constexpr int32 WindowedSizes[][2] = {{800, 450}, {960, 540}, {1024, 576}, {1024, 768}, {1152, 648}, {1280, 720},
    {1280, 800}, {1366, 768}, {1440, 900}, {1600, 900}, {1680, 1050}, {1920, 1080}, {1920, 1200}, {2560, 1080},
    {2560, 1440}, {2560, 1600}, {3440, 1440}, {3200, 1800}, {3840, 2160}};
// Height the title bar and borders take from the work area.
constexpr int32 WindowChrome = 64;

UGameUserSettings* Settings()
{
    return GEngine ? GEngine->GetGameUserSettings() : nullptr;
}

TSharedPtr<SWindow> GameWindow()
{
    return GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
}

// Monitor layout as Slate last measured it; none before Slate starts or when nothing renders.
bool ReadDisplays(FDisplayMetrics& Metrics)
{
    if (!FSlateApplication::IsInitialized() || !FApp::CanEverRender()) return false;
    FSlateApplication::Get().GetCachedDisplayMetrics(Metrics);
    return true;
}

// The monitor under the middle of the game window, else the saved display, else the primary.
int32 GameMonitor(const FDisplayMetrics& Metrics)
{
    if (const auto Window = GameWindow())
    {
        const FVector2D Middle = FVector2D(Window->GetPositionInScreen()) + FVector2D(Window->GetSizeInScreen()) * .5;
        for (int32 Index = 0; Index < Metrics.MonitorInfo.Num(); ++Index)
        {
            const FPlatformRect& Rect = Metrics.MonitorInfo[Index].DisplayRect;
            if (Middle.X >= Rect.Left && Middle.X < Rect.Right && Middle.Y >= Rect.Top && Middle.Y < Rect.Bottom) return Index;
        }
    }
    if (const auto* User = Settings())
    {
        // As the engine matches the saved display: identifier and index, then identifier, then index.
        const FString Saved = User->GetDisplayID();
        const int32 SavedIndex = User->GetDisplayIndex();
        if (Metrics.MonitorInfo.IsValidIndex(SavedIndex) && Metrics.MonitorInfo[SavedIndex].ID == Saved) return SavedIndex;
        for (int32 Index = 0; !Saved.IsEmpty() && Index < Metrics.MonitorInfo.Num(); ++Index)
            if (Metrics.MonitorInfo[Index].ID == Saved) return Index;
        if (Metrics.MonitorInfo.IsValidIndex(SavedIndex)) return SavedIndex;
    }
    for (int32 Index = 0; Index < Metrics.MonitorInfo.Num(); ++Index)
        if (Metrics.MonitorInfo[Index].bIsPrimary) return Index;
    return Metrics.MonitorInfo.IsEmpty() ? INDEX_NONE : 0;
}

// The size the display will actually take: borderless always covers the desktop.
FIntPoint Shown(const FOptions& Options)
{
    if (Options.Mode == EWindowMode::WindowedFullscreen || Options.Resolution.X <= 0 || Options.Resolution.Y <= 0)
        return Options.Mode == EWindowMode::Windowed && GSystemResolution.ResX > 0 ?
            FIntPoint(GSystemResolution.ResX, GSystemResolution.ResY) : DesktopResolution();
    return Options.Resolution;
}

// The display the pilot kept, as the settings object held it when a preview began.
struct FKept
{
    FIntPoint Resolution, ConfirmedResolution;
    EWindowMode::Type Mode, ConfirmedMode;
    FString Display, ConfirmedDisplay;
    int32 DisplayIndex, ConfirmedDisplayIndex;
    Scalability::FQualityLevels Quality;

    explicit FKept(const UGameUserSettings& User)
        : Resolution(User.GetScreenResolution()), ConfirmedResolution(User.GetLastConfirmedScreenResolution())
        , Mode(User.GetFullscreenMode()), ConfirmedMode(User.GetLastConfirmedFullscreenMode())
        , Display(User.GetDisplayID()), ConfirmedDisplay(User.GetLastConfirmedDisplayID())
        , DisplayIndex(User.GetDisplayIndex()), ConfirmedDisplayIndex(User.GetLastConfirmedDisplayIndex())
        , Quality(User.ScalabilityQuality)
    {
    }

    bool Holds(const UGameUserSettings& User) const
    {
        return User.GetScreenResolution() == Resolution && User.GetLastConfirmedScreenResolution() == ConfirmedResolution &&
            User.GetFullscreenMode() == Mode && User.GetLastConfirmedFullscreenMode() == ConfirmedMode &&
            User.GetDisplayID() == Display && User.GetLastConfirmedDisplayID() == ConfirmedDisplay &&
            User.GetDisplayIndex() == DisplayIndex && User.GetLastConfirmedDisplayIndex() == ConfirmedDisplayIndex &&
            User.ScalabilityQuality == Quality;
    }

    void Put(UGameUserSettings& User) const
    {
        // ConfirmVideoMode copies the current display into the confirmed one, so the confirmed values go first.
        User.SetFullscreenMode(ConfirmedMode);
        User.SetScreenResolution(ConfirmedResolution);
        User.SetDisplayProperties(ConfirmedDisplay, ConfirmedDisplayIndex);
        User.ConfirmVideoMode();
        User.SetFullscreenMode(Mode);
        User.SetScreenResolution(Resolution);
        User.SetDisplayProperties(Display, DisplayIndex);
        User.ScalabilityQuality = Quality;
    }
};

TOptional<FKept> Kept;

#if !PLATFORM_MAC
// The engine reads a game's backend choice from this GameUserSettings.ini section at startup.
const TCHAR* const BackendPreference = TEXT("D3DRHIPreference");
const TCHAR* const WindowsTarget = TEXT("/Script/WindowsTargetPlatform.WindowsTargetSettings");
#endif
struct FBackend
{
    const TCHAR* Label;
    const TCHAR* Preference;
    const TCHAR* Default;
    const TCHAR* Formats;
    ERHIInterfaceType Interface;
    EShaderPlatform Platform;
};
const FBackend Backends[] = {
    {TEXT("DirectX 11 (SM5)"), TEXT("dx11"), TEXT("DefaultGraphicsRHI_DX11"), TEXT("D3D11TargetedShaderFormats"), ERHIInterfaceType::D3D11, SP_PCD3D_SM5},
    {TEXT("DirectX 12 (SM6)"), TEXT("dx12"), TEXT("DefaultGraphicsRHI_DX12"), TEXT("D3D12TargetedShaderFormats"), ERHIInterfaceType::D3D12, SP_PCD3D_SM6},
    {TEXT("Vulkan (SM5)"), TEXT("vulkan"), TEXT("DefaultGraphicsRHI_Vulkan"), TEXT("VulkanTargetedShaderFormats"), ERHIInterfaceType::Vulkan, SP_VULKAN_SM5},
    {TEXT("DirectX 12 (SM5)"), TEXT("dx12"), TEXT("DefaultGraphicsRHI_DX12"), TEXT("D3D12TargetedShaderFormats"), ERHIInterfaceType::D3D12, SP_PCD3D_SM5},
#if PLATFORM_MAC
    // The engine targets Metal SM5 and SM6 and picks SM6 only where the OS and GPU support it.
    {TEXT("Metal"), TEXT("metal"), TEXT(""), TEXT("TargetedRHIs"), ERHIInterfaceType::Metal, SP_METAL_SM5},
#endif
};

#if !PLATFORM_MAC
bool HasShaderFormat(const FBackend& Info)
{
    if (!FPlatformProperties::RequiresCookedData()) return true;
    TArray<FString> Formats;
    GConfig->GetArray(WindowsTarget, Info.Formats, Formats, GEngineIni);
    const FString Cache = FPaths::EngineDir() / FString::Printf(TEXT("GlobalShaderCache-%s.bin"), *LexToString(Info.Platform));
    return Formats.Contains(LegacyShaderPlatformToShaderFormat(Info.Platform).ToString()) && FPaths::FileExists(Cache);
}
#endif

FTSTicker::FDelegateHandle KeepTicker;

void EndPreview()
{
    if (KeepTicker.IsValid()) FTSTicker::RemoveTicker(KeepTicker);
    KeepTicker.Reset();
    Kept.Reset();
}

void RequestDisplay(const FOptions& Options)
{
    if (FPlatformProperties::HasFixedResolution()) return;
    FDisplayMetrics Metrics;
    if (ReadDisplays(Metrics))
    {
        const int32 Monitor = GameMonitor(Metrics);
        if (Monitor != INDEX_NONE) FSystemResolution::SetMonitorIndex(Monitor);
    }
    const FIntPoint Size = Shown(Options);
    // Straight to the engine, without the launch line's -windowed/-ResX overrides and without the settings object.
    FSystemResolution::RequestResolutionChange(Size.X, Size.Y, Options.Mode);
    IConsoleManager::Get().CallAllConsoleVariableSinks();
}
}

FOptions Read()
{
    FOptions Options;
    const auto* User = Settings();
    const auto Window = GameWindow();
    const FViewport* Viewport = GEngine && GEngine->GameViewport ? GEngine->GameViewport->Viewport : nullptr;
    Options.Mode = Window ? Window->GetWindowMode() : User ? User->GetFullscreenMode() : GSystemResolution.WindowMode;
    if (Options.Mode == EWindowMode::WindowedFullscreen) Options.Resolution = DesktopResolution();
    else if (Viewport && Viewport->GetSizeXY().X > 0 && Viewport->GetSizeXY().Y > 0) Options.Resolution = Viewport->GetSizeXY();
    else if (GSystemResolution.ResX > 0) Options.Resolution = FIntPoint(GSystemResolution.ResX, GSystemResolution.ResY);
    else if (User) Options.Resolution = User->GetScreenResolution();
    Options.Quality = Scalability::GetQualityLevels();
    Options.FrameLimit = User ? User->GetFrameRateLimit() : 0.f;
    Options.bVSync = User && User->IsVSyncEnabled();
    return Options;
}

void ApplyLauncherQuality()
{
    auto* User = Settings();
    if (!User) return;
    User->SetOverallScalabilityLevel(4);
    User->SetResolutionScaleValueEx(100.f);
    User->SetDynamicResolutionEnabled(false);
    GEngine->SetDynamicResolutionUserSetting(false);
    Scalability::SetQualityLevels(User->ScalabilityQuality);
    IConsoleManager::Get().CallAllConsoleVariableSinks();

    const auto* ScreenPercentage = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"));
    UE_LOG(LogInit, Display, TEXT("Canyon launcher graphics | quality tier %d | r.ScreenPercentage %.1f | dynamic resolution %d"),
        Preset(Read()), ScreenPercentage ? ScreenPercentage->GetFloat() : -1.f, GEngine->GetDynamicResolutionUserSetting());
}

FIntPoint DesktopResolution()
{
    FDisplayMetrics Metrics;
    if (ReadDisplays(Metrics))
    {
        const int32 Monitor = GameMonitor(Metrics);
        if (Metrics.MonitorInfo.IsValidIndex(Monitor))
        {
            const FMonitorInfo& Info = Metrics.MonitorInfo[Monitor];
            // Exclusive fullscreen puts the monitor in its own mode; the desktop comes back at its native size.
            const auto Window = GameWindow();
            if (Window && Window->GetWindowMode() == EWindowMode::Fullscreen && Info.NativeWidth > 0 && Info.NativeHeight > 0)
                return FIntPoint(Info.NativeWidth, Info.NativeHeight);
            return FIntPoint(Info.DisplayRect.Right - Info.DisplayRect.Left, Info.DisplayRect.Bottom - Info.DisplayRect.Top);
        }
        if (Metrics.PrimaryDisplayWidth > 0 && Metrics.PrimaryDisplayHeight > 0)
            return FIntPoint(Metrics.PrimaryDisplayWidth, Metrics.PrimaryDisplayHeight);
    }
    const auto* User = Settings();
    return User ? User->GetDesktopResolution() : FIntPoint(GSystemResolution.ResX, GSystemResolution.ResY);
}

TArray<FIntPoint> Resolutions(EWindowMode::Type Mode, FIntPoint Current)
{
    TArray<FIntPoint> Sizes;
    const FIntPoint Desktop = DesktopResolution();
    if (Mode == EWindowMode::WindowedFullscreen)
    {
        Sizes.Add(Desktop);
        return Sizes;
    }
    FDisplayMetrics Metrics;
    const int32 Monitor = ReadDisplays(Metrics) ? GameMonitor(Metrics) : INDEX_NONE;
    const FMonitorInfo* Info = Metrics.MonitorInfo.IsValidIndex(Monitor) ? &Metrics.MonitorInfo[Monitor] : nullptr;
    if (Mode == EWindowMode::Fullscreen)
    {
        FScreenResolutionArray Modes;
        if (GDynamicRHI && (Info && Info->NativeHandle ? RHIGetAvailableResolutionsForDisplay(Modes, true, Info->NativeHandle) :
            RHIGetAvailableResolutions(Modes, true)))
        {
            for (const FScreenResolutionRHI& Each : Modes)
                if (static_cast<int32>(Each.Width) >= SmallestWidth && static_cast<int32>(Each.Height) >= SmallestHeight)
                    Sizes.AddUnique(FIntPoint(Each.Width, Each.Height));
        }
        // Without a mode list, the desktop mode is one the monitor certainly drives.
        if (Sizes.IsEmpty() && Desktop.X > 0) Sizes.Add(Desktop);
    }
    else
    {
        const FIntPoint Room = Info ? FIntPoint(Info->WorkArea.Right - Info->WorkArea.Left, Info->WorkArea.Bottom - Info->WorkArea.Top) : Desktop;
        for (const auto& Size : WindowedSizes)
            if (Size[0] < Desktop.X && Size[1] < Desktop.Y && Size[0] <= Room.X && Size[1] + WindowChrome <= Room.Y)
                Sizes.Add(FIntPoint(Size[0], Size[1]));
        // The window as it is now, including a size the pilot dragged it to.
        if (Current.X > 0 && Current.Y > 0) Sizes.AddUnique(Current);
        if (Sizes.IsEmpty() && Room.X > 0 && Room.Y > WindowChrome)
            Sizes.Add(FIntPoint(Room.X * 3 / 4, (Room.Y - WindowChrome) * 3 / 4));
    }
    Sizes.Sort([](const FIntPoint& A, const FIntPoint& B) { return A.X != B.X ? A.X < B.X : A.Y < B.Y; });
    return Sizes;
}

bool DisplayChanged(const FOptions& Original, const FOptions& Desired)
{
    // Borderless always covers the desktop, so only entering or leaving it changes the display there.
    return Original.Mode != Desired.Mode || (Desired.Mode != EWindowMode::WindowedFullscreen && Original.Resolution != Desired.Resolution);
}

void PreviewDisplay(const FOptions& Desired)
{
    auto* User = Settings();
    if (!User) return;
    if (!Kept.IsSet())
    {
        Kept.Emplace(*User);
        // The engine copies a windowed viewport's new size into the settings and saves them on exit, so the kept
        // display is held there until the preview ends: any save during it stores what the pilot kept.
        KeepTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
        {
            auto* Held = Settings();
            if (Held && Kept.IsSet() && !Kept->Holds(*Held)) Kept->Put(*Held);
            return true;
        }));
    }
    RequestDisplay(Desired);
}

void RestoreDisplay(const FOptions& Original)
{
    RequestDisplay(Original);
    auto* User = Settings();
    if (User && Kept.IsSet()) Kept->Put(*User);
    EndPreview();
}

void Commit(const FOptions& Desired)
{
    EndPreview();
    auto* User = Settings();
    if (!User) return;
    FDisplayMetrics Metrics;
    if (ReadDisplays(Metrics))
    {
        const int32 Monitor = GameMonitor(Metrics);
        if (Metrics.MonitorInfo.IsValidIndex(Monitor)) User->SetDisplayProperties(Metrics.MonitorInfo[Monitor].ID, Monitor);
    }
    User->SetFullscreenMode(Desired.Mode);
    User->SetScreenResolution(Shown(Desired));
    auto& Quality = User->ScalabilityQuality;
    Quality.ViewDistanceQuality = Desired.Quality.ViewDistanceQuality;
    Quality.AntiAliasingQuality = Desired.Quality.AntiAliasingQuality;
    Quality.ShadowQuality = Desired.Quality.ShadowQuality;
    Quality.GlobalIlluminationQuality = Desired.Quality.GlobalIlluminationQuality;
    Quality.ReflectionQuality = Desired.Quality.ReflectionQuality;
    Quality.PostProcessQuality = Desired.Quality.PostProcessQuality;
    Quality.TextureQuality = Desired.Quality.TextureQuality;
    Quality.EffectsQuality = Desired.Quality.EffectsQuality;
    Quality.FoliageQuality = Desired.Quality.FoliageQuality;
    Quality.ShadingQuality = Desired.Quality.ShadingQuality;
    Quality.LandscapeQuality = Desired.Quality.LandscapeQuality;
    // Through the engine, so its desired-screen-size bookkeeping follows the screen percentage.
    User->SetResolutionScaleValueEx(Desired.Quality.ResolutionQuality);
    User->SetFrameRateLimit(FMath::Max(0.f, Desired.FrameLimit));
    User->SetVSyncEnabled(Desired.bVSync);
    User->ConfirmVideoMode();
    // Applies without the launch line's -windowed/-ResX overrides, then saves GameUserSettings.ini; other sections
    // and the settings this backend does not own are written back as loaded.
    User->ApplySettings(false);
    if (Desired.Quality.ResolutionQuality == 0.f)
    {
        // UE ignores zero in the scaler callback. Release its previous value so the desktop policy takes effect now.
        if (auto* Scale = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage")))
            Scale->Unset(ECVF_SetByScalability);
    }
}

int32 Preset(const FOptions& Options)
{
    // Compared group by group against what each engine preset sets, so a group with fewer levels still matches
    // Cinematic, and without the screen percentage, which the presets leave alone here.
    const auto Counts = Scalability::GetQualityLevelCounts();
    const int32 Levels = FMath::Max3(Counts.ViewDistanceQuality, Counts.ShadowQuality, Counts.TextureQuality);
    for (int32 Level = 0; Level < Levels; ++Level)
    {
        Scalability::FQualityLevels Preset = Options.Quality;
        Preset.SetFromSingleQualityLevel(Level);
        Preset.ResolutionQuality = Options.Quality.ResolutionQuality;
        if (Preset == Options.Quality) return Level;
    }
    return -1;
}

const TCHAR* BackendLabel(EBackend Backend)
{
    return Backends[static_cast<int32>(Backend)].Label;
}

EBackend ActiveBackend()
{
    switch (GDynamicRHI ? RHIGetInterfaceType() : ERHIInterfaceType::D3D11)
    {
    case ERHIInterfaceType::D3D12: return GMaxRHIShaderPlatform == SP_PCD3D_SM6 ? EBackend::DX12 : EBackend::DX12SM5;
    case ERHIInterfaceType::Vulkan: return EBackend::Vulkan;
#if PLATFORM_MAC
    case ERHIInterfaceType::Metal: return EBackend::Metal;
#endif
    default: return EBackend::DX11;
    }
}

EBackend PreferredBackend()
{
#if PLATFORM_MAC
    // DefaultEngine.ini's DX12 default is a Windows setting; a Mac launch has only Metal.
    return EBackend::Metal;
#else
    FString Name, Default, Level;
    GConfig->GetString(BackendPreference, TEXT("PreferredRHI"), Name, GGameUserSettingsIni);
    GConfig->GetString(BackendPreference, TEXT("PreferredFeatureLevel"), Level, GGameUserSettingsIni);
    GConfig->GetString(WindowsTarget, TEXT("DefaultGraphicsRHI"), Default, GEngineIni);
    EBackend Preferred = EBackend::DX11;
    for (EBackend Choice : {EBackend::DX11, EBackend::DX12, EBackend::Vulkan})
        if (Default == Backends[static_cast<int32>(Choice)].Default) Preferred = Choice;
    for (EBackend Choice : {EBackend::DX11, EBackend::DX12, EBackend::Vulkan})
        if (Name == Backends[static_cast<int32>(Choice)].Preference) Preferred = Choice;
    if (Preferred == EBackend::DX12)
    {
        if (Level == TEXT("sm5")) return EBackend::DX12SM5;
        if (Level.IsEmpty() && !BackendAvailable(EBackend::DX12))
        {
            // Windows startup tries the lower D3D12 level before crossing over to D3D11.
            return BackendAvailable(EBackend::DX12SM5) ? EBackend::DX12SM5 : EBackend::DX11;
        }
    }
    return Preferred;
#endif
}

void SetPreferredBackend(EBackend Backend)
{
#if PLATFORM_MAC
    // Nothing to choose between on Mac, and D3DRHIPreference is read only by Windows startup.
    (void)Backend;
#else
    if (!BackendAvailable(Backend)) return;
    GConfig->SetString(BackendPreference, TEXT("PreferredRHI"), Backends[static_cast<int32>(Backend)].Preference, GGameUserSettingsIni);
    GConfig->SetString(BackendPreference, TEXT("PreferredFeatureLevel"), Backend == EBackend::DX12 ? TEXT("sm6") : TEXT("sm5"), GGameUserSettingsIni);
    GConfig->Flush(false, GGameUserSettingsIni);
#endif
}

bool BackendAvailable(EBackend Backend)
{
    check(IsInGameThread());
    if (!GDynamicRHI || !FApp::CanEverRender()) return false;
    static TOptional<bool> Known[UE_ARRAY_COUNT(Backends)];
    const auto& Info = Backends[static_cast<int32>(Backend)];
    auto& Answer = Known[static_cast<int32>(Backend)];
    if (Answer.IsSet()) return *Answer;
#if PLATFORM_MAC
    // Metal is the only RHI a Mac build carries; never probe VulkanRHI or the Windows shader-format lists here.
    const bool bSupported = Backend == EBackend::Metal && RHIGetInterfaceType() == Info.Interface;
#else
    bool bSupported = false;
    if (HasShaderFormat(Info))
    {
        const auto Level = Backend == EBackend::DX12 ? ERHIFeatureLevel::SM6 : ERHIFeatureLevel::SM5;
        if (RHIGetInterfaceType() == Info.Interface)
        {
            // D3D12 initializes this table from its chosen adapter even when this run was forced to SM5.
            bSupported = GMaxRHIShaderPlatform == Info.Platform || GShaderPlatformForFeatureLevel[Level] == Info.Platform;
        }
        else if (Backend == EBackend::Vulkan)
        {
            // UE checks the selected physical device using a temporary Vulkan instance. Never do this to live Vulkan.
            auto* Module = FModuleManager::LoadModulePtr<IDynamicRHIModule>(TEXT("VulkanRHI"));
            bSupported = Module && Module->IsSupported(Level);
        }
#if PLATFORM_WINDOWS
        else bSupported = WindowsDirect3DAvailable(Backend);
#endif
    }
#endif
    Answer = bSupported;
    return bSupported;
}

void SetPreset(FOptions& Options, int32 Level)
{
    // The engine presets would also drop the screen percentage to 50, 71 or 87; it stays where the pilot left it,
    // which on a fresh install is 0, the project default.
    const float ScreenPercentage = Options.Quality.ResolutionQuality;
    Options.Quality.SetFromSingleQualityLevel(FMath::Max(0, Level));
    Options.Quality.ResolutionQuality = ScreenPercentage;
}
}
