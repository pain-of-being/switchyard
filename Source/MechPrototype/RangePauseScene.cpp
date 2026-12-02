#include "RangePauseScene.h"

#include "Components/PostProcessComponent.h"
#include "RangeWalker.h"

void RangePauseScene::SetEnabled(ARangeWalker& Pilot, bool bEnabled)
{
    static const FName PauseTag(TEXT("RangePauseScene"));
    auto* Effect = Pilot.FindComponentByTag<UPostProcessComponent>(PauseTag);
    if (!bEnabled)
    {
        if (Effect) Effect->DestroyComponent();
        return;
    }
    if (Effect || !Pilot.IsPlayerControlled() || !Pilot.IsLocallyControlled()) return;

    Effect = NewObject<UPostProcessComponent>(&Pilot, NAME_None, RF_Transient);
    Effect->ComponentTags.Add(PauseTag);
    Effect->bUnbound = true; // Observer and art cameras may be far from the walker.
    Effect->Priority = 100.f;
    auto& Settings = Effect->Settings;
    Settings.bOverride_SceneColorTint = true;
    Settings.SceneColorTint = FLinearColor(.48f, .48f, .50f);
    Settings.bOverride_DepthOfFieldEnabled = true;
    Settings.DepthOfFieldEnabled = true;
    Settings.bOverride_DepthOfFieldFocalDistance = true;
    Settings.DepthOfFieldFocalDistance = 25.f;
    Settings.bOverride_DepthOfFieldFstop = true;
    Settings.DepthOfFieldFstop = 1.4f;
    // Depth blur reaches half strength at 3 cm. Both the cockpit frame and canyon
    // receive the same soft focus, independent of zoom or the art camera's lens.
    Settings.bOverride_DepthOfFieldDepthBlurAmount = true;
    Settings.DepthOfFieldDepthBlurAmount = .00003f;
    Settings.bOverride_DepthOfFieldDepthBlurRadius = true;
    Settings.DepthOfFieldDepthBlurRadius = 7.f;

    Pilot.AddInstanceComponent(Effect);
    Effect->SetupAttachment(Pilot.GetRootComponent());
    Effect->RegisterComponent();
}
