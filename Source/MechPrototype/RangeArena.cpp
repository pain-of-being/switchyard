#include "RangeArena.h"
#include "RangeMaps.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

ARangeArena::ARangeArena() : ARangeArena(true) {}

ARangeArena::ARangeArena(bool bCreateSurveyParts)
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickInterval = .10f;
    auto* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("CanyonOrigin"));
    Origin->SetMobility(EComponentMobility::Static);
    SetRootComponent(Origin);
    if (bCreateSurveyParts) CreateSurveyParts(Origin);
    Sun=CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("MorningSun"));
    Sun->SetupAttachment(Origin);
    Sun->SetMobility(EComponentMobility::Movable);
    Sun->SetRelativeRotation(FRotator(-32.,48.,0.));
    Sun->SetLightColor(FLinearColor(1.f,.87f,.73f));
    Sun->SetIntensity(2.8f);
    Sun->DynamicShadowDistanceMovableLight=86000.f;
    Sun->DynamicShadowCascades=4;
    Sun->ShadowBias=.30f;
    Sun->ContactShadowLength=.045f;

    Fill=CreateDefaultSubobject<USkyLightComponent>(TEXT("CanyonSkyFill"));
    Fill->SetupAttachment(Origin);
    Fill->SetMobility(EComponentMobility::Movable);
    static ConstructorHelpers::FObjectFinder<UTextureCube> Ambient(TEXT("/Game/Switchyard/Range/Textures/T_QuarrySky.T_QuarrySky"));
    Fill->SourceType=SLS_SpecifiedCubemap;
    Fill->Cubemap=Ambient.Object;
    Fill->SetIntensity(.40f);

    SkyDome=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CanyonSky"));
    SkyDome->SetupAttachment(Origin);
    SkyDome->SetMobility(EComponentMobility::Static);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Sky(TEXT("/Game/Switchyard/Canyon/M_CanyonSky.M_CanyonSky"));
    SkyDome->SetStaticMesh(Sphere.Object);
    SkyDome->SetMaterial(0,Sky.Object);
    SkyDome->SetRelativeScale3D(FVector(11000.));
    SkyDome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SkyDome->SetCastShadow(false);
    SkyDome->bReceivesDecals=false;

    Haze=CreateDefaultSubobject<UExponentialHeightFogComponent>(TEXT("MorningHaze"));
    Haze->SetupAttachment(Origin);
    Haze->SetFogDensity(.012f);
    Haze->SetStartDistance(12000.f);
    Haze->SetFogMaxOpacity(.42f);
    Haze->SetFogInscatteringColor(FLinearColor(.59f,.48f,.44f));
}

void ARangeArena::CreateSurveyParts(USceneComponent* Origin)
{
    // The placed arena owns its survey mesh and chart. Existing maps also serialize the
    // named scenery components, including maps that use separate actors for collision.
    auto SurveyPart = [this, Origin](const TCHAR* Name)
    {
        auto* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name);
        Part->SetupAttachment(Origin);
        Part->SetMobility(EComponentMobility::Static);
        Part->SetCollisionProfileName(TEXT("BlockAll"));
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
        return Part;
    };
    Terrain = SurveyPart(TEXT("Bedrock"));
    Crossings = SurveyPart(TEXT("Crossings"));
    Outcrops = SurveyPart(TEXT("Outcrops"));
    Relay = SurveyPart(TEXT("KappaRelay"));
}

TArray<FName> ARangeArena::SurveyLabels() const
{
    return {TEXT("Gamma"), TEXT("Theta"), TEXT("Epsilon"), TEXT("Kappa"), TEXT("Sigma")};
}

FString ARangeArena::SurveyName() const
{
    if (ActorHasTag(TEXT("Native2017Ground")) || ActorHasTag(TEXT("SwitchyardAuthoredMap")))
        return RangeMaps::DisplayName(FName(*UWorld::RemovePIEPrefix(GetOutermost()->GetName()))).ToUpper();
    return TEXT("CANYON NETWORK");
}

bool ARangeArena::HasRangeArt() const
{
    return Terrain->GetStaticMesh() && HasSite(TEXT("PilotStart")) && SkyDome->GetMaterial(0) &&
        (HasSite(TEXT("TrainingStart")) ? ReliefChart && HasSite(TEXT("TrainingTarget1")) : HasSite(TEXT("TargetNear")));
}

bool ARangeArena::HasSite(FName Site) const { return Terrain->DoesSocketExist(Site); }
FVector ARangeArena::GetSite(FName Site) const { return Terrain->GetSocketLocation(Site); }
FRotator ARangeArena::GetSiteRotation(FName Site) const { return Terrain->GetSocketRotation(Site); }

FBox ARangeArena::GetSurveyBounds() const
{
    if (HasSite(TEXT("ChartSW")) && HasSite(TEXT("ChartNE")))
        return FBox(GetSite(TEXT("ChartSW")), GetSite(TEXT("ChartNE")));
    return Terrain->Bounds.GetBox();
}
