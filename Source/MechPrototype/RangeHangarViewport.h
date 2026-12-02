#pragma once

#include "Math/Box.h"
#include "MechLoadout.h"
#include "Widgets/SViewport.h"

class FHangarViewportClient;
class FRangeHangarPortraitCapture;
class FPreviewScene;
class FSceneViewport;
class UStaticMeshComponent;
class UTimberWolfMeshComponent;

class SRangeHangarViewport final : public SViewport
{
public:
    SLATE_BEGIN_ARGS(SRangeHangarViewport) : _Loadout(Armory::TimberWolfStock) {}
        SLATE_ARGUMENT(Armory::FLoadout, Loadout)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    void Tick(const FGeometry& Geometry, double Now, float DeltaTime) override;
    void SetPresentation(bool bHome);
    void SetLoadout(const Armory::FLoadout& Loadout);
    void Orbit(float DeltaDegrees);
    TSharedRef<SWidget> MakePortrait(const Armory::FLoadout& Fit);

    UWorld* GetPreviewWorld() const;
    UTimberWolfMeshComponent* GetChassis() const;
    UStaticMeshComponent* GetFittedModel(int32 Mount) const;
    float GetOrbitDegrees() const { return OrbitDegrees; }
    uint64 GetRenderCount() const;
    bool ProjectPreviewPoint(const FVector& Point, FVector2D& UV) const;
    bool ProjectPortraitCenter(FVector2D& UV) const;

private:
    friend class FRangeHangarPortraitCapture;
    TArray<TWeakPtr<FRangeHangarPortraitCapture>> PortraitCaptures;
    double NextPortraitCleanup = 0.;
    // The viewport owns a client reference; the client's preview scene must outlive both.
    TSharedPtr<FPreviewScene> StageScene;
    TSharedPtr<FHangarViewportClient> SceneClient;
    TSharedPtr<FSceneViewport> SceneViewport;
    TWeakObjectPtr<AActor> StageActor;
    TWeakObjectPtr<UTimberWolfMeshComponent> Chassis;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Models;
    TArray<FVector> DisplayCorners;
    FBox DisplayBounds{ForceInit};
    FVector PortraitAnchor = FVector::ZeroVector;
    double LastAspect = 0.;
    FIntPoint LastRenderedSize = FIntPoint::ZeroValue;
    int32 FramesToDraw = 0;
    bool bFrameDirty = true;
    Armory::FLoadout CurrentFit;
    bool bFitInitialized = false;
    bool bShowHome = true;
    float OrbitDegrees = 0.f;
};
