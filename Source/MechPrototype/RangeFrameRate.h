#pragma once

#include "Subsystems/GameInstanceSubsystem.h"
#include "RangeFrameRate.generated.h"

class FViewport;
class STextBlock;
class SWidget;
class UGameViewportClient;

UCLASS()
class URangeFrameRate final : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    bool ShouldCreateSubsystem(UObject* Outer) const override;
    void Initialize(FSubsystemCollectionBase& Collection) override;
    void Deinitialize() override;

private:
    void OnViewportRendered(FViewport* Rendered);
    void Detach();

    TWeakObjectPtr<UGameViewportClient> AttachedViewport;
    TSharedPtr<SWidget> Overlay;
    TSharedPtr<STextBlock> Readout;
    double WindowStart = 0.;
    int32 FrameIntervals = 0;
};
