#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Scalability.h"
#include "RangeGraphicsFixture.generated.h"

class ACameraActor;

// -RangeGraphics: films fixed cockpit, close-terrain and medium-terrain poses at every scalability preset and logs
// what each preset changed. Graphics-only; it never saves settings. Shots go to -RangeShots=<folder>.
UCLASS()
class URangeGraphicsFixture : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;

private:
    void Step();
    void Audit() const;
    void Measure();
    bool SetPose(int32 Pose);

    FTimerHandle Timer;
    int32 StepIndex = 0;
    FString PendingShot;
    double ShotDeadline = 0.;
    FTransform Drop;
    TWeakObjectPtr<ACameraActor> Camera;
    Scalability::FQualityLevels Original;
    FTSTicker::FDelegateHandle Sampler;
    TArray<float> GpuMs, FrameMs;
};
