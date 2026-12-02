#include "RangeFrameRate.h"

#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "RHI.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSafeZone.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

bool URangeFrameRate::ShouldCreateSubsystem(UObject* Outer) const
{
    return FApp::CanEverRender() && !GUsingNullRHI && !IsRunningCommandlet() &&
        !CastChecked<UGameInstance>(Outer)->IsDedicatedServerInstance();
}

void URangeFrameRate::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    UGameViewportClient::OnViewportRendered().AddUObject(this, &URangeFrameRate::OnViewportRendered);
}

void URangeFrameRate::Detach()
{
    if (UGameViewportClient* View = AttachedViewport.Get(); View && Overlay)
        View->RemoveViewportWidgetContent(Overlay.ToSharedRef());
    AttachedViewport.Reset();
    Overlay.Reset();
    Readout.Reset();
}

void URangeFrameRate::Deinitialize()
{
    UGameViewportClient::OnViewportRendered().RemoveAll(this);
    Detach();
    Super::Deinitialize();
}

void URangeFrameRate::OnViewportRendered(FViewport* Rendered)
{
    UGameViewportClient* View = GetGameInstance()->GetGameViewportClient();
    if (!View || View->Viewport != Rendered || IsEngineExitRequested()) return;

    const double Now = FPlatformTime::Seconds();
    if (!Overlay || AttachedViewport.Get() != View || !Overlay->GetParentWidget())
    {
        if (!View->GetGameLayerManager()) return;
        Detach();
        AttachedViewport = View;
        Overlay = SNew(SSafeZone).IsTitleSafe(true).VAlign(VAlign_Bottom)
            .Visibility(EVisibility::HitTestInvisible).Padding(FMargin(4, 0, 4, 3))
            [
                // The bottom edge is clear of the cockpit instruments. Leave the hangar's corner prompt visible.
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(7.f).HAlign(HAlign_Right)
                [
                    SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                    .BorderBackgroundColor(FLinearColor(.01f, .025f, .03f, .78f)).Padding(FMargin(4, 1))
                    [
                        SAssignNew(Readout, STextBlock).Tag(TEXT("Range.LiveFPS"))
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
                        .ColorAndOpacity(FLinearColor(.78f, .94f, .89f))
                        .Text(FText::FromString(TEXT("— FPS")))
                    ]
                ]
                + SHorizontalBox::Slot().FillWidth(1.f)[SNullWidget::NullWidget]
            ];
        View->AddViewportWidgetContent(Overlay.ToSharedRef(), 100);
        WindowStart = Now;
        FrameIntervals = 0;
        return;
    }

    ++FrameIntervals;
    const double Seconds = Now - WindowStart;
    if (Seconds >= .5)
    {
        const double FPS = FrameIntervals / Seconds;
        Readout->SetText(FText::FromString(FString::Printf(TEXT("%.*f FPS"), FPS < 10. ? 1 : 0, FPS)));
        WindowStart = Now;
        FrameIntervals = 0;
    }
}
