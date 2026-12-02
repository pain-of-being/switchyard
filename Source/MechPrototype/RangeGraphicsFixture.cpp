#include "RangeGraphicsFixture.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RangeVideoSettings.h"
#include "RHI.h"
#include "DynamicRHI.h"
#include "TimerManager.h"
#include "UnrealClient.h"

namespace
{
const TCHAR* const GraphicsCameraPoseNames[] = {TEXT("Cockpit"), TEXT("Close"), TEXT("Medium")};
constexpr int32 PresetCount = 5;
const TCHAR* const PresetNames[] = {TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Epic"), TEXT("Cinematic")};
constexpr float Settle = 2.5f;

// What each scalability group drives in the renderer, plus the project switches that decide whether it can.
const TCHAR* const Watched[] = {
    TEXT("r.ScreenPercentage"), TEXT("r.ViewDistanceScale"), TEXT("r.ShadowQuality"), TEXT("r.Shadow.MaxCSMResolution"),
    TEXT("r.Shadow.CSM.MaxCascades"), TEXT("r.Shadow.DistanceScale"), TEXT("r.Shadow.RadiusThreshold"), TEXT("r.Shadow.Virtual.Enable"),
    TEXT("r.ContactShadows"), TEXT("r.DistanceFieldAO"), TEXT("r.AOQuality"), TEXT("r.AmbientOcclusionLevels"),
    TEXT("r.DynamicGlobalIlluminationMethod"), TEXT("r.ReflectionMethod"), TEXT("r.Lumen.DiffuseIndirect.Allow"), TEXT("r.SSR.Quality"),
    TEXT("r.SSGI.Enable"), TEXT("r.Streaming.MipBias"), TEXT("r.MaxAnisotropy"), TEXT("r.Streaming.PoolSize"), TEXT("r.TextureStreaming"),
    TEXT("r.AntiAliasingMethod"), TEXT("r.PostProcessAAQuality"), TEXT("r.TemporalAA.Quality"), TEXT("r.TSR.History.ScreenPercentage"),
    TEXT("r.BloomQuality"), TEXT("r.DepthOfFieldQuality"), TEXT("r.MotionBlurQuality"), TEXT("r.LensFlareQuality"), TEXT("r.Tonemapper.Quality"),
    TEXT("r.SceneColorFormat"), TEXT("r.DetailMode"), TEXT("r.MaterialQualityLevel"), TEXT("r.RefractionQuality"), TEXT("r.VolumetricFog"),
    TEXT("r.LightFunctionQuality"), TEXT("r.SkyAtmosphere"), TEXT("foliage.DensityScale"), TEXT("grass.DensityScale"),
    TEXT("r.SkeletalMeshLODBias"), TEXT("r.StaticMeshLODDistanceScale"), TEXT("r.EmitterSpawnRateScale"), TEXT("r.ParticleLightQuality"),
    TEXT("r.Shadow.FilterMethod"), TEXT("r.DistanceFieldShadowing"), TEXT("r.AllowStaticLighting"), TEXT("r.Nanite")};

const TCHAR* SetBy(const IConsoleVariable& Var)
{
    switch (Var.GetFlags() & ECVF_SetByMask)
    {
    case ECVF_SetByConstructor: return TEXT("default");
    case ECVF_SetByScalability: return TEXT("scalability");
    case ECVF_SetByGameSetting: return TEXT("game");
    case ECVF_SetByProjectSetting: return TEXT("project");
    case ECVF_SetBySystemSettingsIni: return TEXT("systemini");
    case ECVF_SetByDeviceProfile: return TEXT("device");
    case ECVF_SetByConsoleVariablesIni: return TEXT("consoleini");
    case ECVF_SetByCommandline: return TEXT("commandline");
    case ECVF_SetByCode: return TEXT("code");
    case ECVF_SetByConsole: return TEXT("console");
    default: return TEXT("other");
    }
}

FString Dump()
{
    FString Out;
    for (const TCHAR* Name : Watched)
        if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
            Out += FString::Printf(TEXT(" %s=%s(%s)"), Name, *Var->GetString(), SetBy(*Var));
    return Out;
}

// -RangeGraphicsGroup=<name> steps one scalability group from Low to Cinematic and holds the others at Epic, so
// each group's effect can be seen on its own.
struct FGroup
{
    const TCHAR* Name;
    int32 Scalability::FQualityLevels::*Level;
};
const FGroup GraphicsQualityGroups[] = {
    {TEXT("ViewDistance"), &Scalability::FQualityLevels::ViewDistanceQuality},
    {TEXT("AntiAliasing"), &Scalability::FQualityLevels::AntiAliasingQuality},
    {TEXT("Shadows"), &Scalability::FQualityLevels::ShadowQuality},
    {TEXT("GlobalIllumination"), &Scalability::FQualityLevels::GlobalIlluminationQuality},
    {TEXT("Reflections"), &Scalability::FQualityLevels::ReflectionQuality},
    {TEXT("PostProcess"), &Scalability::FQualityLevels::PostProcessQuality},
    {TEXT("Textures"), &Scalability::FQualityLevels::TextureQuality},
    {TEXT("Effects"), &Scalability::FQualityLevels::EffectsQuality},
    {TEXT("Foliage"), &Scalability::FQualityLevels::FoliageQuality},
    {TEXT("Shading"), &Scalability::FQualityLevels::ShadingQuality},
    {TEXT("Landscape"), &Scalability::FQualityLevels::LandscapeQuality}};

const FGroup* SteppedGroup()
{
    FString Name;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RangeGraphicsGroup="), Name)) return nullptr;
    for (const FGroup& Group : GraphicsQualityGroups)
        if (Name == Group.Name) return &Group;
    return nullptr;
}

double Median(TArray<float> Values)
{
    if (Values.IsEmpty()) return 0.;
    Values.Sort();
    return Values[Values.Num() / 2];
}
}

bool URangeGraphicsFixture::ShouldCreateSubsystem(UObject* Outer) const
{
    const UWorld* World = Cast<UWorld>(Outer);
    return World && World->IsGameWorld() && FParse::Param(FCommandLine::Get(), TEXT("RangeGraphics"));
}

void URangeGraphicsFixture::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    Original = Scalability::GetQualityLevels();
    Sampler = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float Delta)
    {
        GpuMs.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)));
        FrameMs.Add(Delta * 1000.f);
        if (GpuMs.Num() > 240) { GpuMs.RemoveAt(0); FrameMs.RemoveAt(0); }
        return true;
    }));
    World.GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateUObject(this, &URangeGraphicsFixture::Step), 4.f, false);
}

void URangeGraphicsFixture::Audit() const
{
    UWorld* World = GetWorld();
    UE_LOG(LogTemp, Display, TEXT("Graphics | map %s | RHI %s | adapter %s | feature level %d | shader platform %s"),
        *World->GetMapName(), GDynamicRHI ? GDynamicRHI->GetName() : TEXT("none"), *GRHIAdapterName,
        static_cast<int32>(GMaxRHIFeatureLevel), *LexToString(GMaxRHIShaderPlatform));
    using RangeVideoSettings::EBackend;
#if PLATFORM_MAC
    const auto Name = [](EBackend Backend) { return Backend == EBackend::Metal ? TEXT("metal") : (Backend == EBackend::DX12 || Backend == EBackend::DX12SM5) ? TEXT("dx12") : Backend == EBackend::Vulkan ? TEXT("vulkan") : TEXT("dx11"); };
#else
    const auto Name = [](EBackend Backend) { return (Backend == EBackend::DX12 || Backend == EBackend::DX12SM5) ? TEXT("dx12") : Backend == EBackend::Vulkan ? TEXT("vulkan") : TEXT("dx11"); };
#endif
    UE_LOG(LogTemp, Display, TEXT("Graphics | backend active %s | preferred %s | available dx11 %d dx12 %d vulkan %d"),
        Name(RangeVideoSettings::ActiveBackend()), Name(RangeVideoSettings::PreferredBackend()),
        RangeVideoSettings::BackendAvailable(EBackend::DX11), RangeVideoSettings::BackendAvailable(EBackend::DX12),
        RangeVideoSettings::BackendAvailable(EBackend::Vulkan));
    for (TObjectIterator<UDirectionalLightComponent> It; It; ++It)
        if (It->GetWorld() == World)
            UE_LOG(LogTemp, Display, TEXT("Graphics | sun %s | mobility %d | intensity %.2f | casts %d dynamic %d | movable shadow distance %.0f m, %d cascades | contact %.3f | atmosphere %d"),
                *It->GetName(), static_cast<int32>(It->Mobility.GetValue()), It->Intensity, It->CastShadows, It->CastDynamicShadows,
                It->DynamicShadowDistanceMovableLight * .01f, It->DynamicShadowCascades, It->ContactShadowLength, It->IsUsedAsAtmosphereSunLight());
    for (TObjectIterator<USkyLightComponent> It; It; ++It)
        if (It->GetWorld() == World)
            UE_LOG(LogTemp, Display, TEXT("Graphics | sky light %s | source %d | intensity %.2f | real time %d | cubemap %s | casts %d"),
                *It->GetName(), static_cast<int32>(It->SourceType.GetValue()), It->Intensity, It->bRealTimeCapture, *GetNameSafe(It->Cubemap.Get()), It->CastShadows);
    for (TObjectIterator<UExponentialHeightFogComponent> It; It; ++It)
        if (It->GetWorld() == World)
            UE_LOG(LogTemp, Display, TEXT("Graphics | fog %s | density %.4f | volumetric %d"), *It->GetName(), It->FogDensity, It->bEnableVolumetricFog);
    int32 Volumes = 0;
    for (TActorIterator<APostProcessVolume> It(World); It; ++It)
    {
        const auto& S = It->Settings;
        ++Volumes;
        UE_LOG(LogTemp, Display, TEXT("Graphics | post volume %s | unbound %d | AO %d:%.2f | bloom %d:%.2f | exposure method %d:%d | GI %d | reflections %d"),
            *It->GetName(), It->bUnbound, S.bOverride_AmbientOcclusionIntensity, S.AmbientOcclusionIntensity, S.bOverride_BloomIntensity,
            S.BloomIntensity, S.bOverride_AutoExposureMethod, static_cast<int32>(S.AutoExposureMethod.GetValue()),
            S.bOverride_DynamicGlobalIlluminationMethod, S.bOverride_ReflectionMethod);
    }
    if (const auto* Player = World->GetFirstPlayerController(); Player && Player->PlayerCameraManager)
    {
        const auto& View = Player->PlayerCameraManager->GetCameraCacheView();
        const auto& S = View.PostProcessSettings;
        UE_LOG(LogTemp, Display, TEXT("Graphics | %d post volumes | camera post weight %.2f | AO %d:%.2f | bloom %d:%.2f | exposure %d:%d bias %d:%.2f | fov %.1f"),
            Volumes, View.PostProcessBlendWeight, S.bOverride_AmbientOcclusionIntensity, S.AmbientOcclusionIntensity, S.bOverride_BloomIntensity,
            S.BloomIntensity, S.bOverride_AutoExposureMethod, static_cast<int32>(S.AutoExposureMethod.GetValue()), S.bOverride_AutoExposureBias,
            S.AutoExposureBias, View.FOV);
    }
}

bool URangeGraphicsFixture::SetPose(int32 Pose)
{
    UWorld* World = GetWorld();
    APlayerController* Player = World->GetFirstPlayerController();
    if (!Player) return false;
    if (Camera.IsValid()) Camera->Destroy();
    if (AHUD* HUD = Player->GetHUD()) HUD->bShowHUD = Pose == 0;
    if (Pose == 0)
    {
        Player->SetViewTarget(Player->GetPawn());
        return true;
    }
    // Ahead of the pilot, facing away from it, at a fixed height over the ground.
    const FVector Ahead = Drop.GetRotation().GetForwardVector(), Side = Drop.GetRotation().GetRightVector();
    const FVector Over = Drop.GetLocation() + Ahead * (Pose == 1 ? 1800. : 900.) + Side * 400.;
    const double Height = Pose == 1 ? 320. : 1600., Reach = Pose == 1 ? 2400. : 14000.;
    FHitResult Ground;
    const auto Down = [&](const FVector& At)
    {
        return World->LineTraceSingleByChannel(Ground, At + FVector(0, 0, 50000.), At - FVector(0, 0, 50000.), ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(GraphicsPose), false, Player->GetPawn())) ? Ground.ImpactPoint : At;
    };
    const FVector Eye = Down(Over) + FVector(0, 0, Height);
    const FVector Target = Down(Over + Ahead * Reach);
    Camera = World->SpawnActor<ACameraActor>(Eye, (Target - Eye).Rotation());
    Camera->GetCameraComponent()->SetFieldOfView(80.f);
    Camera->GetCameraComponent()->SetConstraintAspectRatio(false);
    Player->SetViewTarget(Camera.Get());
    UE_LOG(LogTemp, Display, TEXT("Graphics | pose %s | eye %s | looking at %s, %.0f m away"), GraphicsCameraPoseNames[Pose], *Eye.ToCompactString(),
        *Target.ToCompactString(), FVector::Distance(Eye, Target) * .01);
    return true;
}

void URangeGraphicsFixture::Measure()
{
    const int32 Preset = StepIndex % PresetCount;
    const FGroup* Group = SteppedGroup();
    const FString Shot = FString::Printf(TEXT("Gfx-%s-%s%d%s"), GraphicsCameraPoseNames[StepIndex / PresetCount],
        Group ? Group->Name : TEXT(""), Preset, PresetNames[Preset]);
    UE_LOG(LogTemp, Display, TEXT("Graphics | %s | median gpu %.2f ms frame %.2f ms over %d frames |%s"), *Shot, Median(GpuMs), Median(FrameMs),
        GpuMs.Num(), *Dump());
    FString Directory;
    if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
    {
        PendingShot = FPaths::Combine(Directory, Shot + TEXT(".png"));
        ShotDeadline = FPlatformTime::Seconds() + 30.;
        FScreenshotRequest::RequestScreenshot(PendingShot, false, false);
    }
    ++StepIndex;
    GetWorld()->GetTimerManager().SetTimerForNextTick(this, &URangeGraphicsFixture::Step);
}

void URangeGraphicsFixture::Step()
{
    UWorld* World = GetWorld();
    // The viewport reads back at the end of the frame. Changing scalability sooner can rebuild
    // terrain render state during the capture, or record the next preset under the current name.
    if (!PendingShot.IsEmpty())
    {
        if (FScreenshotRequest::IsScreenshotRequested() || IFileManager::Get().FileSize(*PendingShot) <= 0)
        {
            if (FPlatformTime::Seconds() >= ShotDeadline)
            {
                UE_LOG(LogTemp, Error, TEXT("Graphics capture timed out: %s"), *PendingShot);
                FPlatformMisc::RequestExitWithStatus(false, 1);
            }
            else World->GetTimerManager().SetTimer(Timer, this, &URangeGraphicsFixture::Step, .05f, false);
            return;
        }
        PendingShot.Reset();
    }
    if (StepIndex == 0)
    {
        if (const APawn* Pilot = World->GetFirstPlayerController() ? World->GetFirstPlayerController()->GetPawn() : nullptr)
            Drop = Pilot->GetActorTransform();
        Audit();
    }
    const int32 Pose = StepIndex / PresetCount, Preset = StepIndex % PresetCount;
    if (Pose >= UE_ARRAY_COUNT(GraphicsCameraPoseNames))
    {
        Scalability::SetQualityLevels(Original, true);
        FTSTicker::RemoveTicker(Sampler);
        UE_LOG(LogTemp, Display, TEXT("Graphics fixture done"));
        FPlatformMisc::RequestExitWithStatus(false, 0);
        return;
    }
    if (Preset == 0 && !SetPose(Pose))
    {
        UE_LOG(LogTemp, Error, TEXT("Graphics fixture could not set camera pose %s"), GraphicsCameraPoseNames[Pose]);
        FPlatformMisc::RequestExitWithStatus(false, 1);
        return;
    }
    auto Levels = Original;
    const FGroup* Group = SteppedGroup();
    Levels.SetFromSingleQualityLevel(Group ? 3 : Preset);
    if (Group) Levels.*Group->Level = Preset;
    Levels.ResolutionQuality = Original.ResolutionQuality;
    Scalability::SetQualityLevels(Levels, true);
    GpuMs.Reset();
    FrameMs.Reset();
    World->GetTimerManager().SetTimer(Timer, this, &URangeGraphicsFixture::Measure, Settle, false);
}
