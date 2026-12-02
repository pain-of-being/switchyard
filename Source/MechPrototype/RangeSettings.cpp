#include "RangeSettings.h"
#include "SRangeKeyBindings.h"
#include "GameFramework/PlayerController.h"
#include "RangeKeyBindings.h"

#include "RangeMaps.h"
#include "RangeMenuLayout.h"
#include "RangeMenuMusic.h"
#include "RangeWalker.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/AudioComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"
#include "Sound/SoundWave.h"
#include "Styling/CoreStyle.h"
#include "Types/NavigationMetaData.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace RangeSettingsUI
{
const FLinearColor Ink(FColor(224, 238, 242));
const FLinearColor Muted(FColor(155, 181, 192));
const FLinearColor Accent(FColor(80, 218, 228));
const FLinearColor Fill(FColor(38, 64, 77));
const TCHAR* const Levels[] = {TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Epic"), TEXT("Cinematic")};
const TCHAR* const Modes[] = {TEXT("Windowed"), TEXT("Borderless"), TEXT("Fullscreen")};
constexpr EWindowMode::Type WindowModes[] = {EWindowMode::Windowed, EWindowMode::WindowedFullscreen, EWindowMode::Fullscreen};
constexpr int32 FrameLimits[] = {0, 30, 45, 60, 75, 90, 120, 144, 165, 240};
constexpr int32 RenderScales[] = {0, 50, 60, 67, 75, 85, 90, 100};

FString SizeText(FIntPoint Size) { return FString::Printf(TEXT("%d × %d"), Size.X, Size.Y); }
FString FrameText(float Fps) { return Fps > 0 ? FString::Printf(TEXT("%s fps"), *FText::AsNumber(Fps).ToString()) : FString(TEXT("Unlimited")); }
FString ScaleText(float Scale) { return Scale > 0 ? FText::AsNumber(Scale).ToString() + TEXT("%") : FString(TEXT("Engine default")); }
FString LevelText(int32 Level) { return Level >= 0 && Level < UE_ARRAY_COUNT(Levels) ? Levels[Level] : TEXT("Custom"); }
FString ModeText(EWindowMode::Type Mode)
{
    for (int32 I = 0; I < UE_ARRAY_COUNT(Modes); ++I) if (Mode == WindowModes[I]) return Modes[I];
    return TEXT("Windowed");
}
TArray<FString> QualityNames() { return {Levels[0], Levels[1], Levels[2], Levels[3], Levels[4]}; }

TSharedRef<STextBlock> Label(const FString& Value, int32 Size = 13, bool bBold = false, FLinearColor Color = Ink)
{
    return SNew(STextBlock).Text(FText::FromString(Value)).Font(FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size)).ColorAndOpacity(Color);
}

TSharedRef<SButton> Button(const FString& Name, FOnClicked Handler, FLinearColor Color = Fill)
{
    return SNew(SButton).ButtonColorAndOpacity(Color).ContentPadding(FMargin(12, 3)).HAlign(HAlign_Center)
        .OnClicked(Handler)[Label(Name, 11, true)];
}

void Row(const TSharedRef<SVerticalBox>& List, const TCHAR* Name, const TSharedRef<SWidget>& Value)
{
    List->AddSlot().AutoHeight().Padding(0, 2)[
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label(Name)]
        + SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(218).MinDesiredHeight(27)[Value]]
    ];
}

TSharedRef<SWidget> Choice(const TCHAR* Tag, TFunction<FString()> Current, TFunction<TArray<FString>()> Values,
    TFunction<void(int32)> Select)
{
    const auto Box = SNew(SComboButton).Method(EPopupMethod::UseCurrentWindow).ButtonColorAndOpacity(Fill).ContentPadding(FMargin(8, 2))
        .OnGetMenuContent_Lambda([Current, Values, Select]() -> TSharedRef<SWidget>
        {
            FMenuBuilder Menu(true, nullptr);
            const auto Choices = Values();
            for (int32 I = 0; I < Choices.Num(); ++I)
            {
                const FString Value = Choices[I];
                Menu.AddMenuEntry(FText::FromString(Value), FText(), FSlateIcon(),
                    FUIAction(FExecuteAction::CreateLambda([Select, I]() { Select(I); }), FCanExecuteAction(),
                        FIsActionChecked::CreateLambda([Current, Value]() { return Current() == Value; })),
                    NAME_None, EUserInterfaceActionType::RadioButton);
            }
            const auto Items = Menu.MakeWidget();
            Items->SetTag(TEXT("Video.Choices"));
            return Items;
        })
        .ButtonContent()[SNew(STextBlock).Text_Lambda([Current]() { return FText::FromString(Current()); })
            .Font(FCoreStyle::GetDefaultFontStyle("Regular", 12)).ColorAndOpacity(Ink)];
    Box->SetTag(Tag);
    return Box;
}
}

void SRangeSettings::Construct(const FArguments& Args)
{
    using namespace RangeSettingsUI;
    SetTag(TEXT("Video.Settings"));
    Pilot = Args._Pilot;
    OnClose = Args._OnClose;
    Original = Draft = RangeVideoSettings::Read();
#if PLATFORM_WINDOWS
    DraftBackend = RangeVideoSettings::PreferredBackend();
    if (!RangeVideoSettings::BackendAvailable(DraftBackend)) DraftBackend = RangeVideoSettings::ActiveBackend();
#endif
    DraftAudioTrack = RangeClassicAudio::ActiveTrack();
    if (Pilot.IsValid()) MenuMusic = UGameInstance::GetSubsystem<URangeMenuMusic>(Pilot->GetGameInstance());
    if (MenuMusic.IsValid())
    {
        OriginalMusicVolume = MenuMusic->GetVolumePercent();
        bOriginalMusicEnabled = MenuMusic->IsMusicEnabled();
    }
    PreferredSize = Original.Resolution;
    AppliedScale = DraftScale = RangeMenuLayout::LoadScalePercent();
    if (Pilot.IsValid()) DraftFov = Pilot->GetCockpitVerticalFov();
    static const FSlateRoundedBoxBrush Frame(FLinearColor(FColor(17, 30, 39)), 3.f, FLinearColor(FColor(72, 111, 128)), 1.f);
    ChildSlot[
        SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0.f, .006f, .012f, .58f))
        .HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(0)[
            SNew(SDPIScaler).DPIScale_Lambda([this]() { return RangeMenuLayout::Scale(GetCachedGeometry().GetLocalSize(), AppliedScale); })[
                SNew(SBox).WidthOverride(620)[SNew(SBorder).BorderImage(&Frame).Padding(FMargin(24, 18))[SAssignNew(Page, SBox)]]
            ]
        ]
    ];
    const auto Navigation = FindOrAddMetaData<FNavigationMetaData>();
    for (auto Direction : {EUINavigation::Next, EUINavigation::Previous}) Navigation->SetNavigationWrap(Direction);
    BuildPage();
}

SRangeSettings::~SRangeSettings()
{
    if (auto* Sample = PreviewSound.Get()) Sample->Stop();
    if (!IsEngineExitRequested() && MenuMusic.IsValid())
        MenuMusic->SetPlaybackSettings(bOriginalMusicEnabled, OriginalMusicVolume);
    if (bPreview && !IsEngineExitRequested()) RangeVideoSettings::RestoreDisplay(Original);
}

void SRangeSettings::BuildPage()
{
    using namespace RangeSettingsUI;
    if (bPreview) { Page->SetContent(Confirmation()); return; }
    const auto Tabs = SNew(SHorizontalBox);
    const auto AddTab = [this, &Tabs](const TCHAR* Name, ETab Target)
    {
        const auto Action = Button(Name, FOnClicked::CreateLambda([this, Target]()
        {
            if (ControlsPage) ControlsPage->CancelCapture();
            Tab = Target;
            BuildPage();
            FSlateApplication::Get().SetKeyboardFocus(First, EFocusCause::Navigation);
            return FReply::Handled();
        }), Tab == Target ? FLinearColor(FColor(24, 112, 133)) : Fill);
        if (Target == ETab::Controls) Action->SetTag(TEXT("Settings.Controls"));
        Tabs->AddSlot().AutoWidth().Padding(0, 0, 5, 0)[Action];
        if (Tab == Target) First = Action;
    };
    AddTab(TEXT("DISPLAY & VIEW"), ETab::Display);
    AddTab(TEXT("GRAPHICS"), ETab::Graphics);
    AddTab(TEXT("AUDIO"), ETab::Audio);
    AddTab(TEXT("CONTROLS"), ETab::Controls);
    if (Tab == ETab::Controls && !ControlsPage) ControlsPage = SNew(SRangeKeyBindings);
    const TSharedRef<SWidget> Body = Tab == ETab::Controls ? StaticCastSharedRef<SWidget>(ControlsPage.ToSharedRef())
        : StaticCastSharedRef<SWidget>(SNew(SScrollBox) + SScrollBox::Slot()[
            Tab == ETab::Display ? DisplaySettings() : Tab == ETab::Graphics ? GraphicsSettings() : AudioSettings()]);
    const auto BackButton = Button(TEXT("BACK"), FOnClicked::CreateSP(this, &SRangeSettings::Back));
    const auto ApplyButton = Button(TEXT("APPLY"), FOnClicked::CreateSP(this, &SRangeSettings::Apply), FLinearColor(FColor(22, 104, 127)));
    BackButton->SetTag(TEXT("Settings.Back"));
    ApplyButton->SetTag(TEXT("Settings.Apply"));
    Page->SetContent(SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[Label(TEXT("Settings"), 23, true)]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 10)[Tabs]
        + SVerticalBox::Slot().AutoHeight()[SNew(SBox).MaxDesiredHeight(376)[Body]]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 16, 0, 0).HAlign(HAlign_Right)[SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[BackButton]
            + SHorizontalBox::Slot().AutoWidth()[ApplyButton]]);
}

TSharedRef<SWidget> SRangeSettings::DisplaySettings()
{
    using namespace RangeSettingsUI;
    const auto List = SNew(SVerticalBox);
    Row(List, TEXT("Display mode"), Choice(TEXT("Video.Mode"), [this]() { return ModeText(Draft.Mode); },
        []() -> TArray<FString> { return {Modes[0], Modes[1], Modes[2]}; }, [this](int32 I) { ChangeMode(WindowModes[I]); }));
    const auto Sizes = MakeShared<TArray<FIntPoint>>();
    const auto Resolution = Choice(TEXT("Video.Resolution"), [this]() { return SizeText(Draft.Resolution); }, [this, Sizes]()
    {
        const FIntPoint ActiveWindow = Original.Mode == EWindowMode::Windowed ? Original.Resolution : FIntPoint::ZeroValue;
        *Sizes = RangeVideoSettings::Resolutions(Draft.Mode, ActiveWindow);
        TArray<FString> Names;
        for (FIntPoint Size : *Sizes) Names.Add(SizeText(Size));
        return Names;
    }, [this, Sizes](int32 I) { if (Sizes->IsValidIndex(I)) PreferredSize = Draft.Resolution = (*Sizes)[I]; });
    Resolution->SetEnabled(TAttribute<bool>::CreateLambda([this]() { return Draft.Mode != EWindowMode::WindowedFullscreen; }));
    Resolution->SetToolTipText(FText::FromString(TEXT("Borderless uses the monitor's desktop resolution.")));
    Row(List, TEXT("Display resolution"), Resolution);
    Row(List, TEXT("Vertical sync"), Choice(TEXT("Video.VSync"), [this]() { return Draft.bVSync ? TEXT("On") : TEXT("Off"); },
        []() -> TArray<FString> { return {TEXT("Off"), TEXT("On")}; }, [this](int32 I) { Draft.bVSync = I == 1; }));
    Row(List, TEXT("Frame rate limit"), Choice(TEXT("Video.FPS"), [this]() { return FrameText(Draft.FrameLimit); }, []()
    {
        TArray<FString> Names;
        for (int32 Limit : FrameLimits) Names.Add(FrameText(Limit));
        return Names;
    }, [this](int32 I) { Draft.FrameLimit = FrameLimits[I]; }));
    const auto Fov = SNew(SSpinBox<float>).Value_Lambda([this]() { return DraftFov; }).Delta(1.f)
        .MinValue(ARangeWalker::MinUserFov).MaxValue(ARangeWalker::MaxUserFov).MaxFractionalDigits(0)
        .IsEnabled(Pilot.IsValid()).OnValueChanged_Lambda([this](float Value) { DraftFov = FMath::RoundToFloat(Value); });
    Fov->SetTag(TEXT("Video.Fov"));
    Row(List, TEXT("Cockpit vertical FOV (degrees)"), Fov);
    const auto Scale = SNew(SButton).HAlign(HAlign_Center).ButtonColorAndOpacity(Fill).OnClicked_Lambda([this]()
    {
        for (int32 I = 0; I < UE_ARRAY_COUNT(RangeMenuLayout::ScalePresets); ++I)
            if (DraftScale == RangeMenuLayout::ScalePresets[I]) { DraftScale = RangeMenuLayout::ScalePresets[(I + 1) % UE_ARRAY_COUNT(RangeMenuLayout::ScalePresets)]; break; }
        return FReply::Handled();
    })[SNew(STextBlock).ColorAndOpacity(Ink).Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("%d%%"), DraftScale)); })];
    Row(List, TEXT("Menu scale"), Scale);
    return List;
}

TSharedRef<SWidget> SRangeSettings::GraphicsSettings()
{
    using namespace RangeSettingsUI;
    const auto List = SNew(SVerticalBox);
    const UWorld* World = Pilot.IsValid() ? Pilot->GetWorld() : nullptr;
    const bool bCanyon = World && FName(*UWorld::RemovePIEPrefix(World->GetPackage()->GetName())) == RangeMaps::DefaultPackage();
    BenchmarkButton = Button(TEXT("RUN BENCHMARK"), FOnClicked::CreateSP(this, &SRangeSettings::RunBenchmark), FLinearColor(FColor(22, 104, 127)));
    BenchmarkButton->SetTag(TEXT("Video.RunBenchmark"));
    BenchmarkButton->SetEnabled(bCanyon);
    Row(List, TEXT("Canyon benchmark"), BenchmarkButton.ToSharedRef());
    List->AddSlot().AutoHeight().Padding(0, 2, 0, 8)[SNew(STextBlock).AutoWrapText(true)
        .Font(FCoreStyle::GetDefaultFontStyle("Regular", 11)).ColorAndOpacity(Muted).Text_Lambda([this, bCanyon]()
        {
            if (!bCanyon) return FText::FromString(TEXT("Open October 2017 Canyon Network to run the six-view benchmark."));
            FString Info = FString::Printf(TEXT("Measures six views with these settings in about 90 seconds. %s cancels."),
                *RangeKeyBindings::ActionLabel(TEXT("PauseRange")));
            if (PLATFORM_WINDOWS && DraftBackend != RangeVideoSettings::ActiveBackend())
                Info += FString::Printf(TEXT(" This run uses %s. %s takes effect next launch."),
                    RangeVideoSettings::BackendLabel(RangeVideoSettings::ActiveBackend()), RangeVideoSettings::BackendLabel(DraftBackend));
            return FText::FromString(Info);
        })];
    if (!LastBenchmark.AverageFps.IsEmpty() || !LastBenchmark.Message.IsEmpty())
    {
        const auto Results = SNew(SVerticalBox);
        Results->SetTag(TEXT("Video.BenchmarkResults"));
        if (!LastBenchmark.Message.IsEmpty())
        {
            const auto Status = SNew(STextBlock).Text(FText::FromString(LastBenchmark.Message)).AutoWrapText(true).ColorAndOpacity(Ink);
            Status->SetTag(TEXT("Video.BenchmarkStatus"));
            Results->AddSlot().AutoHeight().Padding(0, 0, 0, 4)[Status];
        }
        if (!LastBenchmark.AverageFps.IsEmpty())
        {
            Results->AddSlot().AutoHeight().Padding(0, 0, 0, 4)[Label(TEXT("Last benchmark"), 14, true)];
            const auto AddScore = [&Results](const TPair<FString, double>& Score, bool bOverall)
            {
                const FLinearColor Color = bOverall ? Accent : Ink;
                Results->AddSlot().AutoHeight().Padding(0, 1)[SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1)[Label(Score.Key, 12, bOverall, Color)]
                    + SHorizontalBox::Slot().AutoWidth()[Label(FString::Printf(TEXT("%.1f FPS"), Score.Value), 12, bOverall, Color)]];
            };
            AddScore(LastBenchmark.AverageFps.Last(), true);
            for (int32 I = 0; I < LastBenchmark.AverageFps.Num() - 1; ++I) AddScore(LastBenchmark.AverageFps[I], false);
            if (!LastBenchmark.ReportPath.IsEmpty())
            {
                const auto OpenReport = Button(TEXT("OPEN REPORT FOLDER"), FOnClicked::CreateLambda([Path = LastBenchmark.ReportPath]()
                {
                    FPlatformProcess::ExploreFolder(*FPaths::GetPath(Path));
                    return FReply::Handled();
                }));
                OpenReport->SetToolTipText(FText::FromString(LastBenchmark.ReportPath));
                Results->AddSlot().AutoHeight().HAlign(HAlign_Right).Padding(0, 5, 0, 0)[OpenReport];
            }
        }
        List->AddSlot().AutoHeight().Padding(0, 0, 0, 8)[SNew(SBorder).Padding(FMargin(10, 7))
            .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(FColor(26, 45, 55)))[Results]];
    }
#if PLATFORM_WINDOWS
    using RangeVideoSettings::EBackend;
    TArray<EBackend> Supported;
    for (EBackend Backend : RangeVideoSettings::RendererChoices)
        if (RangeVideoSettings::BackendAvailable(Backend)) Supported.Add(Backend);
    const auto Renderer = Choice(TEXT("Video.Backend"), [this]() { return FString(RangeVideoSettings::BackendLabel(DraftBackend)); },
        [Supported]()
        {
            TArray<FString> Names;
            for (EBackend Backend : Supported) Names.Emplace(RangeVideoSettings::BackendLabel(Backend));
            return Names;
        },
        [this, Supported](int32 Index) { DraftBackend = Supported[Index]; bRendererPicked = true; });
    Row(List, TEXT("Active renderer"), Label(RangeVideoSettings::BackendLabel(RangeVideoSettings::ActiveBackend())));
    Row(List, TEXT("Renderer (next launch)"), Renderer);
#endif
    const auto Presets = Choice(TEXT("Video.Preset"), [this]() { return LevelText(RangeVideoSettings::Preset(Draft)); },
        QualityNames, [this](int32 I) { RangeVideoSettings::SetPreset(Draft, I); });
    Presets->SetToolTipText(FText::FromString(TEXT("Sets all graphics quality tiers. Render scale is controlled separately.")));
    Row(List, TEXT("Quality preset"), Presets);
    Row(List, TEXT("Render scale"), Choice(TEXT("Video.RenderScale"), [this]() { return ScaleText(Draft.Quality.ResolutionQuality); }, []()
    {
        TArray<FString> Names;
        for (int32 Percent : RenderScales) Names.Add(ScaleText(Percent));
        return Names;
    }, [this](int32 I) { Draft.Quality.ResolutionQuality = RenderScales[I]; }));
    using Q = Scalability::FQualityLevels;
    static constexpr struct { const TCHAR* Name; const TCHAR* Tag; int32 Q::*Member; } Groups[] = {
        {TEXT("View distance"), TEXT("Video.Distance"), &Q::ViewDistanceQuality}, {TEXT("Shadows"), TEXT("Video.Shadows"), &Q::ShadowQuality},
        {TEXT("Textures"), TEXT("Video.Textures"), &Q::TextureQuality}, {TEXT("Effects"), TEXT("Video.Effects"), &Q::EffectsQuality},
        {TEXT("Anti-aliasing"), TEXT("Video.AA"), &Q::AntiAliasingQuality}, {TEXT("Post processing"), TEXT("Video.Post"), &Q::PostProcessQuality},
        {TEXT("Foliage"), TEXT("Video.Foliage"), &Q::FoliageQuality}, {TEXT("Shading & materials"), TEXT("Video.Shading"), &Q::ShadingQuality},
        {TEXT("Landscape"), TEXT("Video.Landscape"), &Q::LandscapeQuality}
    };
    for (const auto& Group : Groups)
    {
        const auto Member = Group.Member;
        Row(List, Group.Name, Choice(Group.Tag, [this, Member]() { return LevelText(Draft.Quality.*Member); },
            QualityNames, [this, Member](int32 I) { Draft.Quality.*Member = I; }));
    }
    return List;
}

TSharedRef<SWidget> SRangeSettings::AudioSettings()
{
    using namespace RangeSettingsUI;
    using RangeClassicAudio::ETrack;
    const auto List = SNew(SVerticalBox);
    if (MenuMusic.IsValid())
    {
        const auto Enabled = SNew(SCheckBox)
            .IsChecked_Lambda([Music = MenuMusic]() { return Music.IsValid() && Music->IsMusicEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
            .OnCheckStateChanged_Lambda([Music = MenuMusic](ECheckBoxState State)
            {
                if (Music.IsValid()) Music->SetPlaybackSettings(State == ECheckBoxState::Checked, Music->GetVolumePercent());
            })[SNew(STextBlock).ColorAndOpacity(Ink).Text_Lambda([Music = MenuMusic]()
            {
                return FText::FromString(Music.IsValid() && Music->IsMusicEnabled() ? TEXT("On") : TEXT("Off"));
            })];
        Enabled->SetTag(TEXT("Audio.MenuMusicEnabled"));
        Row(List, TEXT("Music"), Enabled);
        const auto Volume = SNew(SSlider)
            .Value_Lambda([Music = MenuMusic]() { return Music.IsValid() ? Music->GetVolumePercent() / 100.f : 0.f; })
            .StepSize(.01f)
            .OnValueChanged_Lambda([Music = MenuMusic](float Value)
            {
                if (Music.IsValid()) Music->SetVolumePercent(FMath::RoundToInt(Value * 100.f));
            });
        Volume->SetTag(TEXT("Audio.MenuMusicVolume"));
        Row(List, TEXT("Music volume"), SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Volume]
            + SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0).VAlign(VAlign_Center)[
                SNew(SBox).WidthOverride(40).HAlign(HAlign_Right)[SNew(STextBlock).ColorAndOpacity(Ink)
                    .Text_Lambda([Music = MenuMusic]() { return FText::AsPercent(Music.IsValid() ? Music->GetVolumePercent() / 100. : 0.); })]]);
    }
    TArray<ETrack> Tracks{ETrack::Standard};
    if (RangeClassicAudio::TrackAvailable(ETrack::Trump)) Tracks.Add(ETrack::Trump);
    const auto TrackChoice = Choice(TEXT("Audio.Track"),
        [this]() { return FString(RangeClassicAudio::TrackLabel(DraftAudioTrack)); },
        [Tracks]()
        {
            TArray<FString> Names;
            for (ETrack Track : Tracks) Names.Emplace(RangeClassicAudio::TrackLabel(Track));
            return Names;
        },
        [this, Tracks](int32 Index)
        {
            if (Tracks.IsValidIndex(Index))
            {
                DraftAudioTrack = Tracks[Index];
                bAudioTrackPicked = true;
                SampleIndex = 0;
                if (auto* Sample = PreviewSound.Get()) Sample->Stop();
            }
        });
    Row(List, TEXT("Alternate audio tracks"), TrackChoice);
    const auto PreviewBtn = Button(TEXT("PLAY SAMPLE"), FOnClicked::CreateSP(this, &SRangeSettings::PlayAudioSample));
    PreviewBtn->SetTag(TEXT("Audio.Preview"));
    Row(List, TEXT("Track preview"), PreviewBtn);
    List->AddSlot().AutoHeight().Padding(0, 10, 0, 0)[
        SNew(STextBlock)
            .AutoWrapText(true)
            .Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
            .ColorAndOpacity(Muted)
            .Text_Lambda([this]()
            {
                if (DraftAudioTrack == ETrack::Standard && RangeClassicAudio::FindBettyWave(TEXT("ReactorOnline")))
                    return FText::FromString(TEXT("Ella cockpit voice with standard game audio."));
                return FText::FromString(DraftAudioTrack == ETrack::Trump
                    ? TEXT("Uses Donald Trump voice clips for weapons, cockpit warnings, footsteps and canyon ambience.")
                    : TEXT("Plays the standard Switchyard and October 2017 game audio."));
            })
    ];
    return List;
}

FReply SRangeSettings::PlayAudioSample()
{
    struct FSample { const TCHAR* Folder; const TCHAR* Name; };
    static constexpr FSample StandardSamples[] = {
        {TEXT("ClassicCockpit2017"), TEXT("ReactorOnline")},
        {TEXT("ClassicLaserMix"), TEXT("PulseFire")},
        {TEXT("ClassicAudio2017"), TEXT("ISGaussFire")},
        {TEXT("ClassicTargeting2017"), TEXT("TargetAcquired")},
    };
    static constexpr FSample TrumpSamples[] = {
        {TEXT("Reactions"), TEXT("Preview")},
        {TEXT("Reactions"), TEXT("AC5Fire")},
        {TEXT("Reactions"), TEXT("AC5LastRound")},
        {TEXT("ClassicLaserMix"), TEXT("ERMediumBurn")},
        {TEXT("ClassicLaserMix"), TEXT("PulseFire")},
        {TEXT("ClassicCockpit2017"), TEXT("ReactorOnline")},
        {TEXT("ClassicAudio2017"), TEXT("ISGaussFire")},
        {TEXT("ClassicTargeting2017"), TEXT("TargetAcquired")},
    };
    const TConstArrayView<FSample> Samples = DraftAudioTrack == RangeClassicAudio::ETrack::Trump
        ? MakeArrayView(TrumpSamples) : MakeArrayView(StandardSamples);
    const FSample& Pick = Samples[SampleIndex];
    SampleIndex = (SampleIndex + 1) % Samples.Num();
    const bool bVoice = FCString::Strcmp(Pick.Folder, TEXT("ClassicCockpit2017")) == 0 ||
        FCString::Strcmp(Pick.Folder, TEXT("ClassicTargeting2017")) == 0;
    USoundWave* Wave = bVoice ? RangeClassicAudio::FindTrackVoice(DraftAudioTrack, Pick.Name, Pick.Folder)
        : RangeClassicAudio::FindTrackWave(DraftAudioTrack, Pick.Name, Pick.Folder);
    if (!Wave && DraftAudioTrack == RangeClassicAudio::ETrack::Standard)
        Wave = LoadObject<USoundWave>(nullptr, *FString::Printf(TEXT("/Game/Switchyard/Audio/%s.%s"), Pick.Name, Pick.Name), nullptr, LOAD_NoWarn);
    if (auto* Sample = PreviewSound.Get()) Sample->Stop();
    if (Wave && Pilot.IsValid()) PreviewSound = UGameplayStatics::SpawnSound2D(Pilot.Get(), Wave);
    return FReply::Handled();
}

void SRangeSettings::ChangeMode(EWindowMode::Type Mode)
{
    if (Draft.Mode == Mode) return;
    if (Draft.Mode != EWindowMode::WindowedFullscreen) PreferredSize = Draft.Resolution;
    Draft.Mode = Mode;
    const FIntPoint Desktop = RangeVideoSettings::DesktopResolution();
    if (Mode == EWindowMode::WindowedFullscreen) { Draft.Resolution = Desktop; return; }
    const FIntPoint ActiveWindow = Original.Mode == EWindowMode::Windowed ? Original.Resolution : FIntPoint::ZeroValue;
    const auto Sizes = RangeVideoSettings::Resolutions(Mode, ActiveWindow);
    Draft.Resolution = PreferredSize;
    if (!Sizes.Contains(PreferredSize))
        Draft.Resolution = Sizes.Contains(Desktop) || Sizes.IsEmpty() ? Desktop : Sizes.Last();
}

TSharedRef<SWidget> SRangeSettings::Confirmation()
{
    using namespace RangeSettingsUI;
    First = Button(TEXT("REVERT"), FOnClicked::CreateSP(this, &SRangeSettings::Back));
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[Label(TEXT("Keep these display settings?"), 20, true)]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)[Label(ModeText(Draft.Mode) + TEXT("  ·  ") + SizeText(Draft.Resolution), 14, false, Accent)]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 20)[SNew(STextBlock).ColorAndOpacity(Muted).Text_Lambda([this]()
        {
            const int32 Seconds = FMath::Max(0, FMath::CeilToInt(Deadline - FPlatformTime::Seconds()));
            return FText::FromString(FString::Printf(TEXT("Restoring the previous display in %d s."), Seconds));
        })]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)[SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[First.ToSharedRef()]
            + SHorizontalBox::Slot().AutoWidth()[Button(TEXT("KEEP"), FOnClicked::CreateSP(this, &SRangeSettings::Keep))]];
}

FReply SRangeSettings::Apply()
{
    const bool bEditedDisplay = RangeVideoSettings::DisplayChanged(Original, Draft);
    const auto Active = RangeVideoSettings::Read();
    Original.Mode = Active.Mode;
    Original.Resolution = Active.Resolution;
    if (!bEditedDisplay) { Draft.Mode = Active.Mode; Draft.Resolution = Active.Resolution; }
    if (!RangeVideoSettings::DisplayChanged(Original, Draft)) return Keep();
    bPreview = true;
    Deadline = FPlatformTime::Seconds() + 15.;
    RangeVideoSettings::PreviewDisplay(Draft);
    BuildPage();
    PreviewTimer = RegisterActiveTimer(.1f, FWidgetActiveTimerDelegate::CreateSP(this, &SRangeSettings::CheckDeadline));
    return FReply::Handled().SetUserFocus(First.ToSharedRef(), EFocusCause::Navigation);
}

FReply SRangeSettings::RunBenchmark()
{
    if (bBenchmarkRequested) return FReply::Handled();
    bBenchmarkRequested = true;
    return Apply();
}

void SRangeSettings::BenchmarkFinished(const FCanyonBenchmarkResult& Result)
{
    bBenchmarkRequested = false;
    if (Result.AverageFps.IsEmpty()) LastBenchmark.Message = Result.Message;
    else
    {
        LastBenchmark = Result;
        LastBenchmark.Message.Reset();
    }
    Tab = ETab::Graphics;
    BuildPage();
    FSlateApplication::Get().SetKeyboardFocus(BenchmarkButton->IsEnabled() ? BenchmarkButton : First, EFocusCause::Navigation);
}

FReply SRangeSettings::Keep()
{
    if (auto Timer = PreviewTimer.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
    PreviewTimer.Reset();
    bPreview = false;
    if (ControlsPage)
    {
        const auto* Controller = Pilot.IsValid() ? Cast<APlayerController>(Pilot->GetController()) : nullptr;
        ControlsPage->Commit(Controller ? Controller->PlayerInput.Get() : nullptr);
    }
    RangeVideoSettings::Commit(Draft);
#if PLATFORM_WINDOWS
    if (bRendererPicked) RangeVideoSettings::SetPreferredBackend(DraftBackend);
#endif
    if (bAudioTrackPicked)
        RangeClassicAudio::SaveTrack(DraftAudioTrack, Pilot.IsValid() ? Pilot->GetWorld() : nullptr);
    if (MenuMusic.IsValid() && (MenuMusic->IsMusicEnabled() != bOriginalMusicEnabled || MenuMusic->GetVolumePercent() != OriginalMusicVolume))
    {
        MenuMusic->SaveSettings();
        OriginalMusicVolume = MenuMusic->GetVolumePercent();
        bOriginalMusicEnabled = MenuMusic->IsMusicEnabled();
    }
    if (Pilot.IsValid() && !FMath::IsNearlyEqual(Pilot->GetCockpitVerticalFov(), DraftFov)) Pilot->SaveCockpitVerticalFov(DraftFov);
    if (DraftScale != AppliedScale) RangeMenuLayout::SaveScalePercent(DraftScale);
    if (bBenchmarkRequested)
    {
        Original = Draft = RangeVideoSettings::Read();
        AppliedScale = DraftScale;
        bRendererPicked = false;
        bAudioTrackPicked = false;
        if (!Pilot.IsValid() || !ARangeCanyonBenchmark::StartFromMenu(*Pilot.Get(),
            FOnCanyonBenchmarkFinished::CreateSP(this, &SRangeSettings::BenchmarkFinished)))
        {
            FCanyonBenchmarkResult Result;
            Result.Message = TEXT("The benchmark is available in October 2017 Canyon Network when no other run is in progress.");
            BenchmarkFinished(Result);
        }
        return FReply::Handled();
    }
    const FSimpleDelegate Close = OnClose;
    Close.ExecuteIfBound();
    return FReply::Handled();
}

void SRangeSettings::Revert()
{
    bPreview = false;
    bBenchmarkRequested = false;
    RangeVideoSettings::RestoreDisplay(Original);
    Draft.Mode = Original.Mode;
    PreferredSize = Draft.Resolution = Original.Resolution;
    BuildPage();
    FSlateApplication::Get().SetKeyboardFocus(First, EFocusCause::Navigation);
}

EActiveTimerReturnType SRangeSettings::CheckDeadline(double, float)
{
    if (!bPreview) return EActiveTimerReturnType::Stop;
    if (FPlatformTime::Seconds() < Deadline) return EActiveTimerReturnType::Continue;
    Revert();
    return EActiveTimerReturnType::Stop;
}

FReply SRangeSettings::Back()
{
    if (bPreview)
    {
        if (auto Timer = PreviewTimer.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
        Revert();
    }
    else { const FSimpleDelegate Close = OnClose; Close.ExecuteIfBound(); }
    return FReply::Handled();
}

FReply SRangeSettings::PreviewKey(const FKeyEvent& Event)
{
    if (Tab == ETab::Controls && ControlsPage && (ControlsPage->IsListening() ||
        (ControlsPage->IsTypingSearch() && Event.GetKey() != EKeys::Escape))) return FReply::Unhandled();
    if (FSlateApplication::Get().AnyMenusVisible()) return FReply::Unhandled();
    if (Event.GetKey() != EKeys::Escape && IsTyping() && !Event.GetKey().IsMouseButton()) return FReply::Unhandled();
    if (RangeKeyBindings::MatchesAction(TEXT("PauseRange"), Event)) return Event.IsRepeat() ? FReply::Handled() : Back();
    if (RangeKeyBindings::MatchesAction(TEXT("MechLab"), Event)) return FReply::Handled();
    return FReply::Unhandled();
}

FReply SRangeSettings::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
    const FReply Reply = SRangeShortcutMenu::OnMouseButtonDown(Geometry, Event);
    return Reply.IsEventHandled() ? Reply : FReply::Handled();
}

FReply SRangeSettings::OnFocusReceived(const FGeometry&, const FFocusEvent& Event)
{
    return FReply::Handled().SetUserFocus(First.ToSharedRef(), Event.GetCause());
}
