#pragma once

#include "RangeCanyonBenchmark.h"
#include "RangeClassicAudio.h"
#include "RangeVideoSettings.h"
#include "RangeMenuInput.h"

class ARangeWalker;
class SBox;
class SButton;
class SRangeKeyBindings;
class UAudioComponent;
class URangeMenuMusic;

class SRangeSettings final : public SRangeShortcutMenu
{
public:
    SLATE_BEGIN_ARGS(SRangeSettings) {}
        SLATE_ARGUMENT(TWeakObjectPtr<ARangeWalker>, Pilot)
        SLATE_EVENT(FSimpleDelegate, OnClose)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    ~SRangeSettings() override;
    bool SupportsKeyboardFocus() const override { return true; }
    FReply OnFocusReceived(const FGeometry&, const FFocusEvent& Event) override;
    FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
    FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event) override { return PreviewKey(Event); }
    FReply PreviewKey(const FKeyEvent& Event);

private:
    enum class ETab { Display, Graphics, Audio, Controls };
    void BuildPage();
    TSharedRef<SWidget> DisplaySettings();
    TSharedRef<SWidget> GraphicsSettings();
    TSharedRef<SWidget> AudioSettings();
    TSharedRef<SWidget> Confirmation();
    void ChangeMode(EWindowMode::Type Mode);
    FReply PlayAudioSample();
    FReply Apply();
    FReply Keep();
    FReply RunBenchmark();
    void BenchmarkFinished(const FCanyonBenchmarkResult& Result);
    FReply Back();
    void Revert();
    EActiveTimerReturnType CheckDeadline(double, float);

    TSharedPtr<SBox> Page;
    TSharedPtr<SRangeKeyBindings> ControlsPage;
    TSharedPtr<SButton> First;
    TSharedPtr<SButton> BenchmarkButton;
    FCanyonBenchmarkResult LastBenchmark;
    TWeakObjectPtr<ARangeWalker> Pilot;
    TWeakObjectPtr<UAudioComponent> PreviewSound;
    TWeakObjectPtr<URangeMenuMusic> MenuMusic;
    int32 OriginalMusicVolume = 0;
    bool bOriginalMusicEnabled = true;
    FSimpleDelegate OnClose;
    RangeVideoSettings::FOptions Original, Draft;
    RangeVideoSettings::EBackend DraftBackend = RangeVideoSettings::EBackend::DX11;
    RangeClassicAudio::ETrack DraftAudioTrack = RangeClassicAudio::ETrack::Standard;
    bool bAudioTrackPicked = false;
    bool bRendererPicked = false;
    int32 SampleIndex = 0;
    FIntPoint PreferredSize;
    int32 AppliedScale = 100, DraftScale = 100;
    float DraftFov = 60.f;
    ETab Tab = ETab::Display;
    bool bPreview = false;
    bool bBenchmarkRequested = false;
    double Deadline = 0.;
    TWeakPtr<FActiveTimerHandle> PreviewTimer;
};
