// Packaged UI regression. Run twice with -RangeSmoke -RangeVideoSettings and an isolated userdir,
// adding -VideoReload on the second launch. Use an actual resizable window with no resolution overrides.
#include "RangeVideoSettings.h"
#include "RangeCanyonBenchmark.h"
#include "RHIStrings.h"
#include "GameFramework/GameUserSettings.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSpinBox.h"

namespace
{
TSharedPtr<STextBlock> VideoLabel(const TSharedPtr<SWidget>& Root, const FString& Label)
{
    if (!Root || !Root->GetVisibility().IsVisible()) return nullptr;
    if (Root->GetType() == TEXT("STextBlock"))
    {
        const auto Text = StaticCastSharedPtr<STextBlock>(Root);
        if (Text->GetText().ToString() == Label) return Text;
    }
    auto* Children = Root->GetChildren();
    for (int32 I = 0; I < Children->Num(); ++I)
        if (auto Found = VideoLabel(Children->GetChildAt(I), Label)) return Found;
    return nullptr;
}

bool ClickVideoText(const TSharedPtr<SWidget>& Root, const FString& Label)
{
    const auto Text = VideoLabel(Root, Label);
    if (!Text) return false;
    auto& Slate = FSlateApplication::Get();
    const auto Window = Slate.FindWidgetWindow(Text.ToSharedRef());
    if (!Window) return false;
    const FVector2D Point = Text->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(.5, .5));
    const auto Path = PaintedMenuPath(Window.ToSharedRef(), Point);
    const TSet<FKey> Pressed{EKeys::LeftMouseButton}, Released;
    Slate.RoutePointerMoveEvent(Path, MenuPointerEvent(Point, Slate.GetCursorPos(), Released, FKey()), false);
    Slate.RoutePointerDownEvent(Path, MenuPointerEvent(Point, Point, Pressed, EKeys::LeftMouseButton));
    Slate.RoutePointerUpEvent(Path, MenuPointerEvent(Point, Point, Released, EKeys::LeftMouseButton));
    return true;
}

struct FVideoRendererCase
{
    const TCHAR* Key;
    RangeVideoSettings::EBackend Backend;
    ERHIInterfaceType Interface;
    EShaderPlatform Shader;
    const TCHAR* RhiPreference;
    const TCHAR* FeaturePreference;
};
using EVideoBackend = RangeVideoSettings::EBackend;
constexpr FVideoRendererCase VideoRenderers[] = {
    {TEXT("DX11"), EVideoBackend::DX11, ERHIInterfaceType::D3D11, SP_PCD3D_SM5, TEXT("dx11"), TEXT("sm5")},
    {TEXT("DX12SM6"), EVideoBackend::DX12, ERHIInterfaceType::D3D12, SP_PCD3D_SM6, TEXT("dx12"), TEXT("sm6")},
    {TEXT("DX12SM5"), EVideoBackend::DX12SM5, ERHIInterfaceType::D3D12, SP_PCD3D_SM5, TEXT("dx12"), TEXT("sm5")},
    {TEXT("Vulkan"), EVideoBackend::Vulkan, ERHIInterfaceType::Vulkan, SP_VULKAN_SM5, TEXT("vulkan"), TEXT("sm5")}};
const FVideoRendererCase* VideoCase(const FString& Key)
{
    for (const auto& Entry : VideoRenderers)
        if (Key == Entry.Key) return &Entry;
    return nullptr;
}

// The renderer choice as GameUserSettings holds it for the engine to read at the next start; empty when unset.
FString SavedRenderer()
{
    FString Name;
    GConfig->GetString(TEXT("D3DRHIPreference"), TEXT("PreferredRHI"), Name, GGameUserSettingsIni);
    return Name;
}

bool LaunchNamesRenderer()
{
    for (const TCHAR* Flag : {TEXT("dx11"), TEXT("d3d11"), TEXT("dx12"), TEXT("d3d12"), TEXT("vulkan"), TEXT("opengl")})
        if (FParse::Param(FCommandLine::Get(), Flag)) return true;
    return false;
}

void ShownLabels(const TSharedPtr<SWidget>& Root, TArray<FString>& Labels)
{
    if (!Root || !Root->GetVisibility().IsVisible()) return;
    if (Root->GetType() == TEXT("STextBlock")) Labels.Add(StaticCastSharedPtr<STextBlock>(Root)->GetText().ToString());
    auto* Children = Root->GetChildren();
    for (int32 I = 0; I < Children->Num(); ++I) ShownLabels(Children->GetChildAt(I), Labels);
}

bool VideoPerformanceApplied()
{
    const auto Options = RangeVideoSettings::Read();
    return Options.Quality.ViewDistanceQuality == 1 && Options.Quality.ShadowQuality == 0 &&
        Options.Quality.TextureQuality == 1 && Options.Quality.ResolutionQuality == 75.f && RangeVideoSettings::Preset(Options) == -1 &&
        Options.FrameLimit == 75.f && Options.bVSync && IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"))->GetInt() == 1 &&
        FMath::IsNearlyEqual(IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"))->GetFloat(), 75.f);
}
}

void FRangeControlSmoke::ScriptVideoSettings()
{
    using namespace RangeVideoSettings;
    const FString Receipt = FPaths::ProjectSavedDir() / TEXT("KeptVideoSize.txt");
    const FString RendererReceipt = FPaths::ProjectSavedDir() / TEXT("KeptRenderer.txt");
    if (FParse::Param(FCommandLine::Get(), TEXT("VideoReload")))
    {
        Expect(TEXT("a normal fresh process opens at the confirmed window size"), [Receipt]
        {
            FString Size;
            const auto Active = Read();
            return FFileHelper::LoadFileToString(Size, *Receipt) && Active.Mode == EWindowMode::Windowed &&
                Size == Active.Resolution.ToString() && Active.Resolution == UGameUserSettings::GetGameUserSettings()->GetLastConfirmedScreenResolution();
        });
        Expect(TEXT("custom graphics, VSync and frame limit reach the renderer on restart"), VideoPerformanceApplied);
        Expect(TEXT("saved vertical FOV reaches the new pilot camera"), [this] { return Pilot.GetCockpitVerticalFov() == 74.f && CheckCockpitOptic(Controller, Pilot, 1.f, false); });
        Expect(TEXT("a normal start with no renderer flag draws with the renderer kept in the menu"), [RendererReceipt]
        {
            FString Kept;
            UE_LOG(LogTemp, Display, TEXT("Controls | renderer %s (%s), saved %s"), GDynamicRHI ? GDynamicRHI->GetName() : TEXT("none"),
                BackendLabel(ActiveBackend()), *SavedRenderer());
            return FFileHelper::LoadFileToString(Kept, *RendererReceipt) && !LaunchNamesRenderer() &&
                Kept == BackendLabel(ActiveBackend()) && PreferredBackend() == ActiveBackend();
        });
        return;
    }

    const auto Root = [this]() -> TSharedPtr<SWidget> { if (auto Menu = Pilot.GetPauseMenu()) return Menu; return Pilot.GetHangar(); };
    const auto Activate = [this, Root](const TCHAR* Label)
    {
        Do([Root, Label]
        {
            auto Button = FindMenuButton(Root(), Label);
            if (Button && (Button->HasKeyboardFocus() || FSlateApplication::Get().SetKeyboardFocus(Button))) TapHangarKey(EKeys::Enter);
        });
    };
    const auto Select = [this, Root](const TCHAR* Tag, TFunction<FString()> Value)
    {
        Do([Root, Tag]
        {
            if (auto Widget = FindLabControl(Root(), Tag); Widget && Widget->IsEnabled())
                StaticCastSharedPtr<SComboButton>(Widget)->SetIsOpen(true);
        });
        Do([Root, Tag, Value]
        {
            const auto Combo = StaticCastSharedPtr<SComboButton>(FindLabControl(Root(), Tag));
            const auto Window = Combo ? Combo->GetMenuWindow() : nullptr;
            auto Choices = FindLabControl(Window, TEXT("Video.Choices"));
            if (!Choices) Choices = FindLabControl(FSlateApplication::Get().GetActiveTopLevelRegularWindow(), TEXT("Video.Choices"));
            if (!ClickVideoText(Choices, Value()))
                UE_LOG(LogTemp, Warning, TEXT("Settings smoke could not choose %s in %s"), *Value(), Tag);
        });
    };
    const auto Set = [&Select](const TCHAR* Tag, const TCHAR* Value) { Select(Tag, [Value]() { return FString(Value); }); };
    FString Choice, Active, Unavailable, Next;
    FParse::Value(FCommandLine::Get(), TEXT("VideoChooseRenderer="), Choice);
    FParse::Value(FCommandLine::Get(), TEXT("VideoExpectRenderer="), Active);
    FParse::Value(FCommandLine::Get(), TEXT("VideoExpectUnavailable="), Unavailable);
    FParse::Value(FCommandLine::Get(), TEXT("VideoExpectNextRenderer="), Next);
    if (!Choice.IsEmpty() || !Active.IsEmpty() || !Unavailable.IsEmpty() || !Next.IsEmpty())
    {
        if (!Active.IsEmpty())
        {
            Expect(TEXT("actual RHI interface and shader platform match this launch"), [Active]
            {
                const auto* Test = VideoCase(Active);
                UE_LOG(LogTemp, Display, TEXT("Video renderer | active %s | shader %s"), GDynamicRHI->GetName(), *LexToString(GMaxRHIShaderPlatform));
                return Test && RHIGetInterfaceType() == Test->Interface && GMaxRHIShaderPlatform == Test->Shader;
            });
        }
        Do([this] { Pilot.OpenHangarHome(); });
        Activate(TEXT("SETTINGS"));
        Activate(TEXT("GRAPHICS"));
        if (!Next.IsEmpty())
        {
            Expect(TEXT("the next-launch renderer matches the expected settings label"), [Root, Next]
            {
                const auto* Test = VideoCase(Next);
                return Test && VideoLabel(FindLabControl(Root(), TEXT("Video.Backend")), BackendLabel(Test->Backend)).IsValid();
            });
        }
        if (!Unavailable.IsEmpty())
        {
            Do([Root] { if (auto Combo = FindLabControl(Root(), TEXT("Video.Backend"))) StaticCastSharedPtr<SComboButton>(Combo)->SetIsOpen(true); });
            Expect(TEXT("unavailable shader model is absent from the renderer choices"), [Root, Unavailable]
            {
                const auto* Test = VideoCase(Unavailable);
                const auto Combo = StaticCastSharedPtr<SComboButton>(FindLabControl(Root(), TEXT("Video.Backend")));
                auto Choices = FindLabControl(Combo ? Combo->GetMenuWindow() : nullptr, TEXT("Video.Choices"));
                if (!Choices) Choices = FindLabControl(FSlateApplication::Get().GetActiveTopLevelRegularWindow(), TEXT("Video.Choices"));
                return Test && Choices && !BackendAvailable(Test->Backend) && !VideoLabel(Choices, BackendLabel(Test->Backend)).IsValid();
            });
            Do([Root] { if (auto Combo = FindLabControl(Root(), TEXT("Video.Backend"))) StaticCastSharedPtr<SComboButton>(Combo)->SetIsOpen(false); });
        }
        if (!Choice.IsEmpty())
        {
            const auto* Test = VideoCase(Choice);
            if (!Test)
            {
                Expect(TEXT("valid renderer choice in the test command"), [] { return false; }, 0.f);
                return;
            }
            Select(TEXT("Video.Backend"), [Test] { return FString(BackendLabel(Test->Backend)); });
            Expect(TEXT("requested renderer was selected through the graphics menu"), [Root, Test]
            {
                return BackendAvailable(Test->Backend) &&
                    VideoLabel(FindLabControl(Root(), TEXT("Video.Backend")), BackendLabel(Test->Backend)).IsValid();
            });
        }
        // Also apply when only checking the running API: unrelated Apply must preserve the next-start preference.
        Activate(TEXT("APPLY"));
        Expect(TEXT("Apply returns to the hangar"), [this, Root] { return Pilot.GetHangar() &&
            Pilot.GetHangar()->GetPage() == EHangarPage::Home && !FindLabControl(Root(), TEXT("Video.Backend")); });
        if (!Choice.IsEmpty())
        {
            Expect(TEXT("the graphics menu persists both the next API and its shader model"), [Choice]
            {
                const auto* Test = VideoCase(Choice);
                FString Level;
                GConfig->GetString(TEXT("D3DRHIPreference"), TEXT("PreferredFeatureLevel"), Level, GGameUserSettingsIni);
                return Test && SavedRenderer() == Test->RhiPreference && Level == Test->FeaturePreference;
            });
        }
        return;
    }
    const auto Photo = [this](const TCHAR* Name)
    {
        Do([Name] { FString Dir; if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Dir)) FScreenshotRequest::RequestScreenshot(FPaths::Combine(Dir, Name), true, false); });
        Wait(.25f);
    };
    const auto Original = MakeShared<FOptions>(Read());
    if (FParse::Param(FCommandLine::Get(), TEXT("VideoMenuBenchmark")))
    {
        const auto Flying = [this] { return IsValid(Controller.GetViewTarget()) && Controller.GetViewTarget()->IsA<ARangeCanyonBenchmark>(); };
        const auto HasLiveFps = []
        {
            if (!GEngine->GameViewport) return false;
            const auto Readout = FindLabControl(GEngine->GameViewport->GetWindow(), TEXT("Range.LiveFPS"));
            if (!Readout) return false;
            FString Value = StaticCastSharedPtr<STextBlock>(Readout)->GetText().ToString();
            return Value.RemoveFromEnd(TEXT(" FPS")) && Value.IsNumeric() && FCString::Atod(*Value) > 0.;
        };
        const auto Results = [Root] { return FindLabControl(Root(), TEXT("Video.BenchmarkResults")); };
        const auto Focused = [Root]
        {
            const auto Button = FindLabControl(Root(), TEXT("Video.RunBenchmark"));
            return Button && Button->HasKeyboardFocus();
        };
        const auto Renderer = ActiveBackend();
        const auto Chosen = [Renderer]
        {
            const auto Active = Read();
            return ActiveBackend() == Renderer && Preset(Active) == 1 && Active.Quality.ResolutionQuality == 75.f &&
                Active.FrameLimit == 45.f && Active.bVSync && IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"))->GetInt() == 1 &&
                FMath::IsNearlyEqual(IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"))->GetFloat(), 45.f) &&
                IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"))->GetFloat() == 75.f;
        };
        Expect(TEXT("ordinary cockpit play shows a positive live FPS value"), [this, HasLiveFps]
            { return !Pilot.GetHangar() && !Pilot.GetPauseMenu() && Controller.GetViewTarget() == &Pilot && HasLiveFps(); }, 10.f);
        Photo(TEXT("VideoBenchmarkCockpit.png"));
        if (FParse::Param(FCommandLine::Get(), TEXT("VideoBenchmarkFromPause"))) Tap(EKeys::Escape);
        else Do([this] { Pilot.OpenHangarHome(); });
        Activate(TEXT("SETTINGS"));
        const TCHAR* AlternateMode = Original->Mode == EWindowMode::Windowed ? TEXT("Borderless") : TEXT("Windowed");
        Set(TEXT("Video.Mode"), AlternateMode);
        Activate(TEXT("GRAPHICS"));
        Activate(TEXT("RUN BENCHMARK"));
        Expect(TEXT("a benchmark waits for confirmation of a changed display"), [Root] { return FindMenuButton(Root(), TEXT("KEEP")).IsValid(); });
        Activate(TEXT("REVERT"));
        Expect(TEXT("reverting the display leaves the benchmark in Settings"), [Root, Flying, Original]
            { return !Flying() && FindLabControl(Root(), TEXT("Video.RunBenchmark")) && !DisplayChanged(*Original, Read()); }, 5.f);
        Activate(TEXT("DISPLAY & VIEW"));
        Set(TEXT("Video.Mode"), AlternateMode);
        Set(TEXT("Video.FPS"), TEXT("45 fps"));
        Set(TEXT("Video.VSync"), TEXT("On"));
        Activate(TEXT("GRAPHICS"));
        Set(TEXT("Video.Preset"), TEXT("Medium"));
        Set(TEXT("Video.RenderScale"), TEXT("75%"));
        Activate(TEXT("RUN BENCHMARK"));
        Expect(TEXT("a requested benchmark can keep the draft display settings"), [Root] { return FindMenuButton(Root(), TEXT("KEEP")).IsValid(); });
        Activate(TEXT("KEEP"));
        Expect(TEXT("the flythrough measures the selected quality, render scale, renderer, VSync and frame cap"), [Flying, Chosen]
            { return Flying() && Chosen(); }, 15.f);
        Expect(TEXT("the benchmark camera shows a positive live FPS value"), HasLiveFps, 8.f);
        Photo(TEXT("VideoBenchmarkRunning.png"));
        Expect(TEXT("six areas and their overall FPS return to Graphics with focus on Run Benchmark"), [Results, Focused, Chosen]
        {
            const auto Panel = Results();
            if (!Panel || !Focused() || !Chosen()) return false;
            for (const TCHAR* Name : {TEXT("Western Bridge"), TEXT("Kappa Lake"), TEXT("Riverbank"), TEXT("Dry Wash"),
                    TEXT("Oil Pit"), TEXT("Theta Overlook"), TEXT("Overall")})
                if (!VideoLabel(Panel, Name)) return false;
            return true;
        }, 130.f);
        Photo(TEXT("VideoBenchmarkResults.png"));
        Activate(TEXT("RUN BENCHMARK"));
        Expect(TEXT("the same settings panel starts another benchmark"), Flying, 10.f);
        Tap(EKeys::Escape);
        Expect(TEXT("Escape returns focus, cancellation status and the previous completed results to Graphics"), [Root, Results, Focused, Flying]
        {
            const auto Status = FindLabControl(Root(), TEXT("Video.BenchmarkStatus"));
            return !Flying() && Focused() && Status && StaticCastSharedPtr<STextBlock>(Status)->GetText().ToString().Contains(TEXT("cancel")) &&
                VideoLabel(Results(), TEXT("Overall")).IsValid();
        }, 8.f);
        Photo(TEXT("VideoBenchmarkCanceled.png"));
        return;
    }
    const auto Size = MakeShared<FIntPoint>(FIntPoint::ZeroValue);
    const FIntPoint ActiveWindow = Original->Mode == EWindowMode::Windowed ? Original->Resolution : FIntPoint::ZeroValue;
    for (auto Candidate : Resolutions(EWindowMode::Windowed, ActiveWindow))
    {
        if (Candidate == Original->Resolution) continue;
        if (*Size == FIntPoint::ZeroValue) *Size = Candidate;
        if (Candidate.X >= 1000 && Candidate.Y >= 650) { *Size = Candidate; break; }
    }
    if (*Size == FIntPoint::ZeroValue)
    {
        Expect(TEXT("display verification has a second window size on a real monitor"), [] { return false; }, 0.f);
        return;
    }
    const auto StageResize = [Set, Select, Size]()
    {
        Set(TEXT("Video.Mode"), TEXT("Windowed"));
        Select(TEXT("Video.Resolution"), [Size]() { return FString::Printf(TEXT("%d × %d"), Size->X, Size->Y); });
    };

    Do([this] { Pilot.OpenHangarHome(); });
    Activate(TEXT("SETTINGS"));
    Expect(TEXT("the hangar opens the shared display panel"), [Root] { return FindLabControl(Root(), TEXT("Video.Mode")).IsValid(); });
    if (FParse::Param(FCommandLine::Get(), TEXT("CanyonMaxGraphics")))
    {
        Activate(TEXT("GRAPHICS"));
        Expect(TEXT("the launcher opens at Cinematic and native resolution on an existing profile"), [Root]
        {
            return VideoLabel(FindLabControl(Root(), TEXT("Video.Preset")), TEXT("Cinematic")).IsValid() &&
                VideoLabel(FindLabControl(Root(), TEXT("Video.RenderScale")), TEXT("100%")).IsValid() &&
                IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"))->GetFloat() == 100.f &&
                !GEngine->GetDynamicResolutionUserSetting();
        });
        Set(TEXT("Video.RenderScale"), TEXT("Engine default"));
        Activate(TEXT("APPLY"));
        Expect(TEXT("switching from native to Engine default restores automatic scaling immediately"), []
        {
            return Read().Quality.ResolutionQuality == 0.f &&
                IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"))->GetFloat() == 0.f;
        });
        Activate(TEXT("SETTINGS"));
    }
    Set(TEXT("Video.Mode"), TEXT("Borderless"));
    Expect(TEXT("borderless uses the desktop and disables its resolution selector"), [Root]
    {
        const auto Res = FindLabControl(Root(), TEXT("Video.Resolution"));
        const auto Desktop = DesktopResolution();
        return Res && !Res->IsEnabled() && VideoLabel(Res, FString::Printf(TEXT("%d × %d"), Desktop.X, Desktop.Y)).IsValid();
    });
    Activate(TEXT("BACK"));
    Expect(TEXT("Back preserves the hangar and the original live display"), [this, Original] { return Pilot.GetHangar() && Pilot.GetHangar()->GetPage() == EHangarPage::Home && !DisplayChanged(*Original, Read()); });
    Do([] { TapHangarKey(EKeys::Escape); });
    Tap(EKeys::Escape);
    Activate(TEXT("SETTINGS"));
    Photo(TEXT("VideoDisplay.png"));
    Set(TEXT("Video.FPS"), TEXT("75 fps"));
    Set(TEXT("Video.VSync"), TEXT("On"));
    Do([Root] { if (auto Spin = FindLabControl(Root(), TEXT("Video.Fov"))) StaticCastSharedPtr<SSpinBox<float>>(Spin)->SetValue(74.f, true); });
    Activate(TEXT("GRAPHICS"));
    Set(TEXT("Video.Preset"), TEXT("Medium"));
    Expect(TEXT("a real preset sets the draft shadow and texture tiers"), [Root] { return VideoLabel(FindLabControl(Root(), TEXT("Video.Shadows")), TEXT("Medium")).IsValid() && VideoLabel(FindLabControl(Root(), TEXT("Video.Textures")), TEXT("Medium")).IsValid(); });
    Set(TEXT("Video.Shadows"), TEXT("Low"));
    Set(TEXT("Video.RenderScale"), TEXT("75%"));
    Expect(TEXT("an individual override displays Custom"), [Root] { return VideoLabel(FindLabControl(Root(), TEXT("Video.Preset")), TEXT("Custom")).IsValid(); });
    Photo(TEXT("VideoGraphics.png"));
    Activate(TEXT("APPLY"));
    Expect(TEXT("Apply changes Unreal scalability, pacing and the current pilot FOV"), [this] { return VideoPerformanceApplied() && Pilot.GetCockpitVerticalFov() == 74.f; });
    Activate(TEXT("SETTINGS"));
    StageResize();
    Activate(TEXT("APPLY"));
    Expect(TEXT("the running game window takes the draft resolution before Keep"), [Size] { return Read().Mode == EWindowMode::Windowed && Read().Resolution == *Size; }, 4.f);
    Photo(TEXT("VideoConfirm.png"));
    Activate(TEXT("REVERT"));
    Expect(TEXT("Revert restores the original running window"), [Original] { return !DisplayChanged(*Original, Read()); }, 4.f);
    StageResize();
    Activate(TEXT("APPLY"));
    Expect(TEXT("a paused game restores an unanswered display change after 15 real seconds"), [Original, Root]
        { return FindLabControl(Root(), TEXT("Video.Resolution")).IsValid() && !DisplayChanged(*Original, Read()); }, 25.f);
    StageResize();
    Activate(TEXT("APPLY"));
    Expect(TEXT("second preview reaches the chosen physical size"), [Size] { return Read().Resolution == *Size; }, 4.f);
    Activate(TEXT("KEEP"));
    Expect(TEXT("Keep confirms the actual window and returns to the pause commands"), [Size, Root]
    {
        auto* User = UGameUserSettings::GetGameUserSettings();
        return FindMenuButton(Root(), TEXT("RESUME GAME")) && Read().Resolution == *Size && User->GetLastConfirmedScreenResolution() == *Size;
    });
    Do([Size, Receipt] { FFileHelper::SaveStringToFile(Size->ToString(), *Receipt); });
    Activate(TEXT("RESUME GAME"));

    // Renderer (next launch): only Apply or Keep saves the choice, and the running renderer never changes.
    const auto Running = MakeShared<EBackend>(EBackend::DX11);
    const auto Saved = MakeShared<FString>();
    const auto Pick = MakeShared<EBackend>(EBackend::DX12);
    Do([Running, Saved, Pick]
    {
        *Running = ActiveBackend();
        *Saved = SavedRenderer();
        *Pick = PreferredBackend();
        for (EBackend Candidate : {EBackend::DX12, EBackend::DX11, EBackend::DX12SM5, EBackend::Vulkan})
            if (Candidate != *Pick && BackendAvailable(Candidate)) { *Pick = Candidate; break; }
    });
    const auto Untouched = [Running, Saved] { return ActiveBackend() == *Running && SavedRenderer() == *Saved; };
    const auto PickRenderer = [Select, Pick]() { Select(TEXT("Video.Backend"), [Pick]() { return FString(BackendLabel(*Pick)); }); };
    const auto Shows = [Root](const TCHAR* Label) { return VideoLabel(FindLabControl(Root(), TEXT("Video.Backend")), Label).IsValid(); };
    Tap(EKeys::Escape);
    Activate(TEXT("SETTINGS"));
    Activate(TEXT("GRAPHICS"));
    Expect(TEXT("Renderer (next launch) shows the saved renderer"), [Root, Shows]
        { return VideoLabel(Root(), TEXT("Renderer (next launch)")).IsValid() && Shows(BackendLabel(PreferredBackend())); });
    Do([Root] { if (auto Widget = FindLabControl(Root(), TEXT("Video.Backend"))) StaticCastSharedPtr<SComboButton>(Widget)->SetIsOpen(true); });
    Expect(TEXT("the renderer list offers exactly this machine's available devices"), [Root]
    {
        const auto Combo = StaticCastSharedPtr<SComboButton>(FindLabControl(Root(), TEXT("Video.Backend")));
        auto Choices = FindLabControl(Combo ? Combo->GetMenuWindow() : nullptr, TEXT("Video.Choices"));
        if (!Choices) Choices = FindLabControl(FSlateApplication::Get().GetActiveTopLevelRegularWindow(), TEXT("Video.Choices"));
        TArray<FString> Offered, Expected;
        ShownLabels(Choices, Offered);
        for (EBackend Backend : RendererChoices)
            if (BackendAvailable(Backend)) Expected.Add(BackendLabel(Backend));
        UE_LOG(LogTemp, Display, TEXT("Controls | renderer choices %s"), *FString::Join(Offered, TEXT(", ")));
        return Offered == Expected;
    });
    Do([Root] { if (auto Widget = FindLabControl(Root(), TEXT("Video.Backend"))) StaticCastSharedPtr<SComboButton>(Widget)->SetIsOpen(false); });
    PickRenderer();
    Expect(TEXT("the draft shows the picked renderer"), [Shows, Pick] { return Shows(BackendLabel(*Pick)); });
    Activate(TEXT("BACK"));
    Expect(TEXT("Back leaves the saved and the running renderer alone"), [Root, Untouched]
        { return FindMenuButton(Root(), TEXT("RESUME GAME")) && Untouched(); });
    // A renderer change riding an unconfirmed display change is not saved by Revert either.
    Activate(TEXT("SETTINGS"));
    Activate(TEXT("GRAPHICS"));
    Expect(TEXT("reopening discards the abandoned renderer draft"), [Shows] { return Shows(BackendLabel(PreferredBackend())); });
    PickRenderer();
    Activate(TEXT("DISPLAY & VIEW"));
    Set(TEXT("Video.Mode"), TEXT("Windowed"));
    Select(TEXT("Video.Resolution"), [Original]() { return FString::Printf(TEXT("%d × %d"), Original->Resolution.X, Original->Resolution.Y); });
    Activate(TEXT("APPLY"));
    Expect(TEXT("the display preview runs with a renderer change pending"), [Original] { return Read().Resolution == Original->Resolution; }, 4.f);
    Activate(TEXT("REVERT"));
    Expect(TEXT("Revert keeps the display and leaves the renderer unsaved"), [Size, Untouched] { return Read().Resolution == *Size && Untouched(); }, 4.f);
    Activate(TEXT("BACK"));
    Expect(TEXT("Back after Revert still saves nothing"), [Root, Untouched] { return FindMenuButton(Root(), TEXT("RESUME GAME")) && Untouched(); });
    Activate(TEXT("SETTINGS"));
    Activate(TEXT("GRAPHICS"));
    PickRenderer();
    Activate(TEXT("APPLY"));
    Expect(TEXT("Apply saves the next-launch renderer and keeps this session's"), [Root, Running, Pick]
    {
        return FindMenuButton(Root(), TEXT("RESUME GAME")) && ActiveBackend() == *Running && PreferredBackend() == *Pick &&
            SavedRenderer() == (*Pick == EBackend::DX12 || *Pick == EBackend::DX12SM5 ? TEXT("dx12") : *Pick == EBackend::Vulkan ? TEXT("vulkan") : TEXT("dx11"));
    });
    Do([Pick, RendererReceipt] { FFileHelper::SaveStringToFile(BackendLabel(*Pick), *RendererReceipt); });
    Activate(TEXT("RESUME GAME"));
    Tap(EKeys::Nine);
    Expect(TEXT("2x cockpit optics still project correctly at the kept resolution and FOV"), [this] { return Pilot.GetZoom() == 2.f && CheckCockpitOptic(Controller, Pilot, 2.f, false); });
}

void FRangeControlSmoke::ScriptAudioTrackSettings()
{
    using RangeClassicAudio::ETrack;
    const auto Root = [this]() -> TSharedPtr<SWidget> { if (auto Menu = Pilot.GetPauseMenu()) return Menu; return Pilot.GetHangar(); };
    const auto Activate = [this, Root](const TCHAR* Label)
    {
        Do([Root, Label]
        {
            auto Button = FindMenuButton(Root(), Label);
            if (Button && (Button->HasKeyboardFocus() || FSlateApplication::Get().SetKeyboardFocus(Button))) TapHangarKey(EKeys::Enter);
        });
    };
    const auto SetTrack = [this, Root](const TCHAR* Value)
    {
        Do([Root]
        {
            if (auto Widget = FindLabControl(Root(), TEXT("Audio.Track")); Widget && Widget->IsEnabled())
                StaticCastSharedPtr<SComboButton>(Widget)->SetIsOpen(true);
        });
        Do([Root, Value]
        {
            const auto Combo = StaticCastSharedPtr<SComboButton>(FindLabControl(Root(), TEXT("Audio.Track")));
            auto Choices = FindLabControl(Combo ? Combo->GetMenuWindow() : nullptr, TEXT("Video.Choices"));
            if (!Choices) Choices = FindLabControl(FSlateApplication::Get().GetActiveTopLevelRegularWindow(), TEXT("Video.Choices"));
            if (!ClickVideoText(Choices, Value))
                UE_LOG(LogTemp, Warning, TEXT("Audio settings smoke could not choose %s"), Value);
        });
    };
    const auto PlayingTrack = [this](ETrack Track)
    {
        if (RangeClassicAudio::ActiveTrack() != Track) return false;
        int32 Mounted = 0;
        for (int32 Mount = 0; Mount < static_cast<int32>(TimberWolf::Hardpoints.size()); ++Mount)
        {
            if (!Pilot.GetArsenal().MountedWeapon(Mount)) continue;
            const auto* Gun = FindObject<UAudioComponent>(&Pilot, *(FString(TEXT("Fire_")) + UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket)));
            if (!Gun || !Gun->Sound || Gun->Sound->GetPathName().StartsWith(TEXT("/Game/Switchyard/Audio/Trump/")) !=
                (Track == ETrack::Trump)) return false;
            ++Mounted;
        }
        return Mounted > 0;
    };
    const auto SavedTrack = []
    {
        FString Saved;
        GConfig->GetString(TEXT("Switchyard.Audio"), TEXT("AlternateAudioTrack"), Saved, GGameUserSettingsIni);
        return Saved;
    };
    const bool ReloadStandard = FParse::Param(FCommandLine::Get(), TEXT("AudioTrackReload"));
    const bool ReloadTrump = FParse::Param(FCommandLine::Get(), TEXT("AudioTrackReloadTrump"));
    const ETrack Initial = ReloadStandard ? ETrack::Standard : ETrack::Trump;
    const FString InitialSetting = ReloadStandard ? TEXT("Standard") : ReloadTrump ? TEXT("Trump") : TEXT("");
    Expect(TEXT("startup loads the expected pack on every fitted weapon and preserves the profile"), [=]
    {
        return RangeClassicAudio::TrackAvailable(ETrack::Trump) && PlayingTrack(Initial) && SavedTrack() == InitialSetting;
    });
    Expect(TEXT("all eight voice cues honor the selected pack when Ella and Trump are both installed"), []
    {
        for (const TCHAR* Cue : {TEXT("TargetAcquired"), TEXT("NewTargetAcquired"), TEXT("GaussAmmoLow"),
            TEXT("GaussAmmoEmpty"), TEXT("HeatCritical"), TEXT("OverrideEngaged"), TEXT("SystemsOffline"), TEXT("ReactorOnline")})
        {
            const bool Target = FCString::Strcmp(Cue, TEXT("TargetAcquired")) == 0 || FCString::Strcmp(Cue, TEXT("NewTargetAcquired")) == 0;
            const TCHAR* Folder = Target ? TEXT("ClassicTargeting2017") : TEXT("ClassicCockpit2017");
            const auto* Trump = RangeClassicAudio::FindTrackWave(ETrack::Trump, Cue, Folder);
            if (!Trump || RangeClassicAudio::FindTrackVoice(ETrack::Trump, Cue, Folder) != Trump) return false;
            if (const auto* Ella = RangeClassicAudio::FindBettyWave(Cue))
                if (RangeClassicAudio::FindTrackVoice(ETrack::Standard, Cue, Folder) != Ella) return false;
        }
        return true;
    });
    Do([this] { Pilot.OpenHangarHome(); });
    Activate(TEXT("SETTINGS"));
    Activate(TEXT("AUDIO"));
    Expect(TEXT("the hangar displays the track heard on launch"), [Root, Initial]
    {
        return VideoLabel(Root(), TEXT("Alternate audio tracks")).IsValid() &&
            VideoLabel(FindLabControl(Root(), TEXT("Audio.Track")), RangeClassicAudio::TrackLabel(Initial)).IsValid();
    });
    if (ReloadTrump) return;

    const ETrack Next = ReloadStandard ? ETrack::Trump : ETrack::Standard;
    if (!ReloadStandard)
    {
        SetTrack(TEXT("Standard"));
        Activate(TEXT("BACK"));
        Expect(TEXT("Back leaves the new pilot on the default and creates no saved preference"), [=]
        {
            return PlayingTrack(ETrack::Trump) && SavedTrack().IsEmpty();
        });
        Activate(TEXT("SETTINGS"));
        Activate(TEXT("AUDIO"));
        SetTrack(TEXT("Donald Trump"));
        Activate(TEXT("APPLY"));
        Expect(TEXT("explicitly choosing the first-launch default also saves that choice"), [=]
        {
            return PlayingTrack(ETrack::Trump) && SavedTrack() == TEXT("Trump");
        });
        Do([] { TapHangarKey(EKeys::Escape); });
        Tap(EKeys::Escape);
        Activate(TEXT("SETTINGS"));
        Activate(TEXT("AUDIO"));
    }
    SetTrack(RangeClassicAudio::TrackLabel(Next));
    Activate(TEXT("PLAY SAMPLE"));
    Expect(TEXT("Play Sample auditions the pending track while the current track stays active"),
        [this, Initial, Next, PlayingTrack]
    {
        const TCHAR* Sample = Next == ETrack::Trump ? TEXT("/Trump/Reactions/Preview.Preview") :
            TEXT("/LocalPlaytests/ClassicCockpit2017/ReactorOnline.ReactorOnline");
        const auto* Ella = Next == ETrack::Standard ? RangeClassicAudio::FindBettyWave(TEXT("ReactorOnline")) : nullptr;
        return PlayingTrack(Initial) && Controller.ConsoleCommand(TEXT("au.Debug.ListWaves"), false).Contains(Ella ? Ella->GetPathName() : FString(Sample));
    });
    if (Next == ETrack::Trump)
    {
        // The first Trump sample is a reaction. Reach its actual cockpit voice to catch an Ella-first preview regression.
        for (int32 I = 0; I < 5; ++I) Activate(TEXT("PLAY SAMPLE"));
        Expect(TEXT("pending Trump reactor preview keeps Ella out while Standard remains applied"), [this, Initial, PlayingTrack]
        {
            return PlayingTrack(Initial) && Controller.ConsoleCommand(TEXT("au.Debug.ListWaves"), false)
                .Contains(TEXT("/Trump/ClassicCockpit2017/ReactorOnline.ReactorOnline"));
        });
        for (int32 I = 0; I < 2; ++I) Activate(TEXT("PLAY SAMPLE"));
    }
    else
        for (int32 I = 0; I < 3; ++I) Activate(TEXT("PLAY SAMPLE"));
    Expect(TEXT("target preview uses the pending pack without changing the applied pack"), [this, Initial, Next, PlayingTrack]
    {
        const auto* Ella = Next == ETrack::Standard ? RangeClassicAudio::FindBettyWave(TEXT("TargetAcquired")) : nullptr;
        const FString Expected = Ella ? Ella->GetPathName() : Next == ETrack::Trump
            ? TEXT("/Trump/ClassicTargeting2017/TargetAcquired.TargetAcquired")
            : TEXT("/LocalPlaytests/ClassicTargeting2017/TargetAcquired.TargetAcquired");
        return PlayingTrack(Initial) && Controller.ConsoleCommand(TEXT("au.Debug.ListWaves"), false).Contains(Expected);
    });
    Do([]
    {
        FString Dir;
        if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Dir))
            FScreenshotRequest::RequestScreenshot(FPaths::Combine(Dir, TEXT("AudioSettings.png")), true, false);
    });
    Wait(.25f);
    Activate(TEXT("APPLY"));
    if (!ReloadStandard) Activate(TEXT("RESUME GAME"));
    Expect(TEXT("Apply saves the chosen pack and switches all fitted weapons"), [=]
    {
        return PlayingTrack(Next) && SavedTrack() == (Next == ETrack::Trump ? TEXT("Trump") : TEXT("Standard"));
    });
}
