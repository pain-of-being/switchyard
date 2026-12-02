#include "RangeHangarViewport.h"
#include "RangeMechInventory.h"

#include "Components/StaticMeshComponent.h"
#include "Components/Viewport.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopedCVar.h"
#include "PreviewScene.h"
#include "RangeHangarCamera.h"
#include "RangeHangarEnvironment.h"
#include "RangeWeaponPresentation.h"
#include "RangeStockPort.h"
#include "Rendering/DrawElements.h"
#include "Scalability.h"
#include "Slate/SceneViewport.h"
#include "TimberWolfArsenal.h"
#include "TimberWolfMeshComponent.h"
#include "TimberWolfMounts.h"
#include "Widgets/SLeafWidget.h"

// Use the engine's runtime preview renderer and preserve a fixed vertical field of view
// as the window changes aspect. The asymmetric frustum leaves room for the fitting UI.
class FHangarViewportClient final : public FUMGViewportClient
{
public:
    explicit FHangarViewportClient(FPreviewScene& InScene) : FUMGViewportClient(&InScene)
    {
        ViewInfo.bConstrainAspectRatio = false;
        ViewInfo.AspectRatioAxisConstraint = AspectRatio_MaintainXFOV;
        EngineShowFlags.SetMotionBlur(false);
        EngineShowFlags.SetDepthOfField(false);
        // The inspection bay has its own key, fill, rim and sky lighting.
        EngineShowFlags.SetLumenGlobalIllumination(false);
        EngineShowFlags.SetLumenReflections(false);
        SetBackgroundColor(FLinearColor(.006f, .010f, .014f));
    }

    FVector Frame(bool bHome, float Azimuth, double Aspect, TConstArrayView<FVector> Corners)
    {
        const auto Fit = RangeHangarCamera::Frame(Corners, bHome, Azimuth, Aspect);
        const FVector Camera(Fit.Location.X, Fit.Location.Y, Fit.Location.Z);
        SetViewLocation(Camera);
        SetViewRotation(FVector(Fit.Forward.X, Fit.Forward.Y, Fit.Forward.Z).Rotation());
        ViewInfo.FOV = static_cast<float>(Fit.HorizontalFovDegrees);
        ViewInfo.OffCenterProjectionOffset = FVector2D(1. - 2. * Fit.CenterX, 2. * Fit.CenterY - 1.);
        return Camera;
    }

    bool Project(const FVector& Point, FVector2D& UV) const
    {
        if (!RenderCount) return false;
        const FVector4 Clip = CachedViewProjectionMatrix.TransformFVector4(FVector4(Point, 1.));
        if (Clip.W <= 0.) return false;
        UV = FVector2D(.5 + .5 * Clip.X / Clip.W, .5 - .5 * Clip.Y / Clip.W);
        return true;
    }

    void Draw(FViewport* InViewport, FCanvas* Canvas) override
    {
        FUMGViewportClient::Draw(InViewport, Canvas);
        ++RenderCount;
    }

    uint64 GetRenderCount() const { return RenderCount; }

    bool UpdateQuality()
    {
        const auto Quality = Scalability::GetQualityLevels();
        if (Quality == LastQuality) return false;
        LastQuality = Quality;
        return true;
    }

private:
    Scalability::FQualityLevels LastQuality = Scalability::GetQualityLevels();
    uint64 RenderCount = 0;
};

// Identical fitted silhouettes share one small render surface. Its world is created on first
// display and stops ticking as soon as the initial render and lighting history have settled.
class FRangeHangarPortraitCapture
{
public:
    explicit FRangeHangarPortraitCapture(const Armory::FLoadout& InFit) : Fit(InFit) {}

    bool Prepare(const FGeometry& Geometry, double Now, float DeltaTime)
    {
        LastVisible = Now;
        const FVector2D Pixels = Geometry.GetDrawSize();
        if (Pixels.X < 1. || Pixels.Y < 1. || LastFrame == GFrameCounter) return false;
        // Render enough pixels for the clipped upper-body crop while capping high-DPI allocations.
        const double Scale = FMath::Min(1.5, 512. / FMath::Max(Pixels.X, Pixels.Y));
        const FIntPoint Size(FMath::Clamp(FMath::CeilToInt(Pixels.X * Scale / 16.) * 16, 16, 512),
            FMath::Clamp(FMath::CeilToInt(Pixels.Y * Scale / 16.) * 16, 16, 512));
        if (!Preview)
        {
            Preview = SNew(SRangeHangarViewport).Loadout(Fit);
            Preview->Orbit(-28.f);
        }
        if (Preview->SceneViewport->GetSizeXY() != Size)
        {
            Preview->SceneViewport->UpdateViewportRHI(false, Size.X, Size.Y, EWindowMode::Windowed, PF_Unknown);
            FramesToDraw = 3;
        }
        if (!FramesToDraw) return false;
        LastFrame = GFrameCounter;
        Preview->Tick(FGeometry::MakeRoot(FVector2f(Size.X, Size.Y), FSlateLayoutTransform()), Now, DeltaTime);
        --FramesToDraw;
        return true;
    }

    void ReleaseIfOffscreen(double Now)
    {
        if (Preview && Now - LastVisible > 2.)
        {
            Preview.Reset();
            FramesToDraw = 3;
        }
    }

    const Armory::FLoadout Fit;
    TSharedPtr<SRangeHangarViewport> Preview;

private:
    double LastVisible = 0.;
    uint64 LastFrame = MAX_uint64;
    int32 FramesToDraw = 0;
};

namespace
{
bool SameVisibleFit(const Armory::FLoadout& A, const Armory::FLoadout& B)
{
    if (!A.SameChassis(B)) return false;
    for (const auto Section : Armory::FittingSections)
        if (A.GetPreset(Section) != B.GetPreset(Section)) return false;
    for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
        if (!Armory::SameId(A.ItemIdAt(Mount), B.ItemIdAt(Mount))) return false;
    return true;
}

class SHangarRosterPortrait final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SHangarRosterPortrait) {}
        SLATE_ARGUMENT(TWeakPtr<SRangeHangarViewport>, Preview)
        SLATE_ARGUMENT(TSharedPtr<FRangeHangarPortraitCapture>, Capture)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Preview = Args._Preview;
        Capture = Args._Capture;
        SetCanTick(Capture.IsValid());
        SetClipping(EWidgetClipping::ClipToBounds);
        SetVisibility(EVisibility::HitTestInvisible);
    }

    FVector2D ComputeDesiredSize(float) const override { return {192., 136.}; }

    void Tick(const FGeometry& Geometry, double Now, float DeltaTime) override
    {
        if (bWasPainted && Capture && Capture->Prepare(Geometry, Now, DeltaTime))
            Invalidate(EInvalidateWidgetReason::Paint);
        bWasPainted = false;
    }

    int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Out,
        int32 Layer, const FWidgetStyle& Style, bool) const override
    {
        bWasPainted = true;
        const auto Source = Capture ? Capture->Preview : Preview.Pin();
        if (!Source) return Layer;
        const auto Surface = Source->GetViewportInterface().Pin();
        if (!Surface || !Surface->GetViewportRenderTargetTexture()) return Layer;
        const FIntPoint Image = Surface->GetSize();
        const FVector2D Size = Geometry.GetLocalSize();
        FVector2D Center;
        if (Image.X <= 0 || Image.Y <= 0 || Size.X <= 0. || Size.Y <= 0. ||
            !Source->ProjectPortraitCenter(Center)) return Layer;
        // Paint the same render surface through a clipped window around the upper chassis.
        const double Scale = FMath::Max(Size.Y / (.68 * Image.Y), Size.X / Image.X);
        const FVector2D Full = FVector2D(Image) * Scale;
        const FVector2D Origin(FMath::Clamp(Size.X * .5 - Center.X * Full.X, Size.X - Full.X, 0.),
            FMath::Clamp(Size.Y * .5 - Center.Y * Full.Y, Size.Y - Full.Y, 0.));
        FSlateDrawElement::MakeViewport(Out, Layer, Geometry.ToPaintGeometry(FVector2f(Full), FSlateLayoutTransform(FVector2f(Origin))),
            Surface, ESlateDrawEffect::NoGamma | ESlateDrawEffect::NoBlending | ESlateDrawEffect::IgnoreTextureAlpha, Style.GetColorAndOpacityTint());
        return Layer;
    }

private:
    TWeakPtr<SRangeHangarViewport> Preview;
    TSharedPtr<FRangeHangarPortraitCapture> Capture;
    mutable bool bWasPainted = false;
};
}

void SRangeHangarViewport::Construct(const FArguments& Args)
{
    SViewport::Construct(SViewport::FArguments().IgnoreTextureAlpha(true).EnableBlending(false).EnableGammaCorrection(false)
        .RenderDirectlyToWindow(false).IsEnabled(true));
    SetTag(TEXT("Hangar.SceneView"));
    SetVisibility(EVisibility::HitTestInvisible);
    {
        // A silent preview must not take UE's batched game-thread audio callbacks from the play world.
        const TCHAR* BatchName = TEXT("AudioThread.BatchCommands");
        IConsoleVariable* const Batch = IConsoleManager::Get().FindConsoleVariable(BatchName);
        const bool bBatching = Batch && Batch->GetBool();
        const bool bConsoleOverride = bBatching && (Batch->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
        TOptional<FScopedCVar<bool>> TemporarilyUnbatched;
        // Interactive console priority is the single priority above the engine's scoped temporary layer.
        if (bConsoleOverride) Batch->Set(false, ECVF_SetByConsole);
        else if (bBatching) TemporarilyUnbatched.Emplace(BatchName, false, TEXT("SwitchyardHangarPreview"));
        StageScene = MakeShared<FPreviewScene>(FPreviewScene::ConstructionValues().SetEditor(false)
            .SetTransactional(false).SetCreateDefaultLighting(false).AllowAudioPlayback(false).ShouldSimulatePhysics(false));
        if (bConsoleOverride) Batch->Set(true, ECVF_SetByConsole);
    }
    UWorld* World = StageScene->GetWorld();
    AActor* Stage = World->SpawnActor<AActor>();
    if (Stage)
    {
        auto* Anchor = NewObject<USceneComponent>(Stage, TEXT("HangarStageRoot"));
        Anchor->SetMobility(EComponentMobility::Movable);
        Stage->SetRootComponent(Anchor);
        Stage->AddInstanceComponent(Anchor);
        Anchor->RegisterComponent();
        RangeHangarEnvironment::Build(*Stage);
        StageActor = Stage;
    }
    AActor* Stand = World->SpawnActor<AActor>();
    if (Stand)
    {
        auto* Skin = NewObject<UTimberWolfMeshComponent>(Stand, TEXT("HangarTimberWolf"));
        Stand->SetRootComponent(Skin);
        Stand->AddInstanceComponent(Skin);
        Skin->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Skin->SetGenerateOverlapEvents(false);
        Skin->SetCanEverAffectNavigation(false);
        Skin->SetCustomPrimitiveDataFloat(16, 1.f);
        Skin->RegisterComponent();
        Chassis = Skin;
        for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            auto* Model = NewObject<UStaticMeshComponent>(Stand);
            Stand->AddInstanceComponent(Model);
            Model->SetupAttachment(Skin);
            Model->SetMobility(EComponentMobility::Movable);
            Model->SetCanEverAffectNavigation(false);
            Model->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Model->SetGenerateOverlapEvents(false);
            Model->SetCustomPrimitiveDataFloat(16, 1.f);
            Model->RegisterComponent();
            Models.Add(Model);
        }
        SetLoadout(Args._Loadout);
    }
    StageScene->UpdateCaptureContents();
    SceneClient = MakeShared<FHangarViewportClient>(*StageScene);
    SceneViewport = FSceneViewport::Create(SceneClient, SharedThis(this));
}

void SRangeHangarViewport::Tick(const FGeometry& Geometry, double Now, float DeltaTime)
{
    if (!GetPreviewWorld() || !SceneViewport) return;
    // A long scroll through the roster must not keep a preview world and render target for every bay visited.
    if (PortraitCaptures.Num() && Now >= NextPortraitCleanup)
    {
        NextPortraitCleanup = Now + 1.;
        for (const auto& Weak : PortraitCaptures)
            if (const auto Capture = Weak.Pin()) Capture->ReleaseIfOffscreen(Now);
    }
    const FVector2D Size = Geometry.GetLocalSize();
    if (Size.X <= 0. || Size.Y <= 0.) return;
    SceneViewport->Tick(Geometry, Now, DeltaTime);
    const FIntPoint Pixels = SceneViewport->GetSizeXY();
    if (Pixels.GetMin() <= 0) return;
    const double Aspect = Size.X / Size.Y;
    constexpr int32 SettleFrames = 8;
    if (bFrameDirty || !FMath::IsNearlyEqual(LastAspect, Aspect))
    {
        const FVector Camera = SceneClient->Frame(bShowHome, OrbitDegrees, Aspect, DisplayCorners);
        if (AActor* Stage = StageActor.Get()) RangeHangarEnvironment::SetClearance(*Stage, DisplayBounds, Camera);
        LastAspect = Aspect;
        bFrameDirty = false;
        FramesToDraw = SettleFrames;
    }
    const bool bQualityChanged = SceneClient->UpdateQuality();
    if (bQualityChanged || Pixels != LastRenderedSize)
    {
        LastRenderedSize = Pixels;
        FramesToDraw = SettleFrames;
    }
    // Keep displaying the render target once temporal AA and exposure have settled.
    if (FramesToDraw == 0) return;
    --FramesToDraw;
    SceneClient->Tick(DeltaTime);
    SceneViewport->InvalidateDisplay();
}

void SRangeHangarViewport::SetPresentation(bool bHome)
{
    if (bHome == bShowHome) return;
    bShowHome = bHome;
    OrbitDegrees = bHome ? 0.f : -28.f;
    bFrameDirty = true;
}

void SRangeHangarViewport::Orbit(float DeltaDegrees)
{
    const float Azimuth = FMath::Clamp(OrbitDegrees + DeltaDegrees, -54.f, 54.f);
    if (Azimuth == OrbitDegrees && DeltaDegrees != 0.f) return;
    OrbitDegrees = Azimuth;
    bFrameDirty = true;
}

void SRangeHangarViewport::SetLoadout(const Armory::FLoadout& Loadout)
{
    auto* Skin = Chassis.Get();
    if (!Skin || !Loadout.IsValid()) return;
    if (bFitInitialized && SameVisibleFit(CurrentFit, Loadout)) return;
    if (!bFitInitialized || !CurrentFit.SameChassis(Loadout))
    {
        const auto* ChassisType = RangeMechInventory::FindChassis(Loadout);
        auto* Mesh = ChassisType ? LoadObject<USkeletalMesh>(nullptr, ChassisType->ExteriorAsset) : nullptr;
        if (!Mesh) return;
        Skin->SetSkinnedAssetAndUpdate(Mesh);
        Skin->Pose(0.f, 0.f, 0.f, 0.f, 0.f, 0.f, false, false);
    }
    CurrentFit = Loadout;
    bFitInitialized = true;
    Skin->SetMountLayout(Loadout);
    Skin->GetDrawnCorners(DisplayCorners);
    if (DisplayCorners.IsEmpty() && Skin->GetSkinnedAsset())
    {
        FVector Vertices[8];
        Skin->GetSkinnedAsset()->GetBounds().GetBox().GetVertices(Vertices);
        DisplayCorners.Append(Vertices, UE_ARRAY_COUNT(Vertices));
    }
    for (FVector& Corner : DisplayCorners) Corner = Skin->GetComponentTransform().TransformPosition(Corner);
    if (!DisplayCorners.IsEmpty())
    {
        const FBox Hull(DisplayCorners);
        PortraitAnchor = Hull.GetCenter();
        PortraitAnchor.Z = FMath::Lerp(Hull.Min.Z, Hull.Max.Z, .60);
    }
    for (int32 Mount = 0; Mount < Models.Num(); ++Mount)
    {
        auto* Model = Models[Mount].Get();
        const FName Station = Loadout.IsActive(Mount) ? RangeStockPort::FittedSocket(Loadout, Mount) : NAME_None;
        if (Model->GetAttachSocketName() != Station)
            Model->AttachToComponent(Skin, FAttachmentTransformRules::SnapToTargetNotIncludingScale, Station);
        const auto Fitted = RangeWeaponArt::ResolveFittedModel(*Skin, Loadout, Mount);
        Model->SetStaticMesh(Fitted.Mesh);
        Model->SetRelativeTransform(Fitted.Seat);
        Model->SetVisibility(Fitted.Mesh != nullptr);
        if (Fitted.Mesh)
        {
            FVector Vertices[8];
            Fitted.Mesh->GetBoundingBox().GetVertices(Vertices);
            for (const auto& Vertex : Vertices) DisplayCorners.Add(Model->GetComponentTransform().TransformPosition(Vertex));
        }
    }
    DisplayBounds = FBox(DisplayCorners);
    bFrameDirty = true;
}

TSharedRef<SWidget> SRangeHangarViewport::MakePortrait(const Armory::FLoadout& Fit)
{
    if (SameVisibleFit(CurrentFit, Fit))
        return SNew(SHangarRosterPortrait).Preview(SharedThis(this));
    PortraitCaptures.RemoveAll([](const auto& Weak) { return !Weak.IsValid(); });
    for (const auto& Weak : PortraitCaptures)
    {
        const auto Existing = Weak.Pin();
        if (Existing && SameVisibleFit(Existing->Fit, Fit))
            return SNew(SHangarRosterPortrait).Capture(Existing);
    }
    const auto Capture = MakeShared<FRangeHangarPortraitCapture>(Fit);
    PortraitCaptures.Add(Capture);
    return SNew(SHangarRosterPortrait).Capture(Capture);
}

UWorld* SRangeHangarViewport::GetPreviewWorld() const
{
    return StageScene ? StageScene->GetWorld() : nullptr;
}

UStaticMeshComponent* SRangeHangarViewport::GetFittedModel(int32 Mount) const
{
    return Models.IsValidIndex(Mount) ? Models[Mount].Get() : nullptr;
}

UTimberWolfMeshComponent* SRangeHangarViewport::GetChassis() const
{
    return Chassis.Get();
}

uint64 SRangeHangarViewport::GetRenderCount() const
{
    return SceneClient ? SceneClient->GetRenderCount() : 0;
}

bool SRangeHangarViewport::ProjectPreviewPoint(const FVector& Point, FVector2D& UV) const
{
    return SceneClient && SceneClient->Project(Point, UV);
}

bool SRangeHangarViewport::ProjectPortraitCenter(FVector2D& UV) const
{
    return ProjectPreviewPoint(PortraitAnchor, UV);
}
