#include "RangeHangarEnvironment.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureCube.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace RangeHangarEnvironment
{
namespace
{
template<class T>
T* StageComponent(AActor& Stage, FName Name = NAME_None)
{
    T* Component = NewObject<T>(&Stage, Name, RF_Transient);
    Stage.AddInstanceComponent(Component);
    Component->SetMobility(EComponentMobility::Movable);
    Component->SetupAttachment(Stage.GetRootComponent());
    return Component;
}

struct FBayFixture
{
    const TCHAR* Name;
    FVector Location, Target;
    float Lumens, Width, Height;
    FLinearColor Color;
    float Radius;
    bool bShadow = false;

    void Size(URectLightComponent& Light, float Scale) const
    {
        // A fixture twice as far away needs four times the flux to give the same illuminance.
        Light.SetIntensity(Lumens * Scale * Scale);
        Light.SetAttenuationRadius(Radius * Scale);
        Light.SetSourceWidth(Width * Scale);
        Light.SetSourceHeight(Height * Scale);
    }
};

const FBayFixture Fixtures[] = {
    {TEXT("Key"), {700,-430,891}, {0,0,313}, 450,325,195, {.81f,.90f,1.f}, 2600,true},
    {TEXT("Fill"), {300,720,735}, {-70,0,362}, 180,285,160, {1.f,.70f,.43f}, 1900},
    {TEXT("Rim"), {-520,54,955}, {0,0,367}, 500,295,155, {.66f,.82f,1.f}, 1750},
    {TEXT("ShutterLeft"), {-825,-1190,820}, {-1130,-1190,286}, 90,155,44, {1.f,.64f,.37f}, 1050},
    {TEXT("ShutterCenter"), {-825,0,820}, {-1130,0,286}, 90,155,44, {1.f,.64f,.37f}, 1050},
    {TEXT("ShutterRight"), {-825,1190,820}, {-1130,1190,286}, 90,155,44, {1.f,.64f,.37f}, 1050},
    {TEXT("GalleryLeft"), {250,-1100,987}, {-545,-1100,233}, 210,190,83, {.94f,.77f,.54f}, 1650},
    {TEXT("GalleryRight"), {250,1100,987}, {-545,1100,233}, 210,190,83, {.94f,.77f,.54f}, 1650},
};

// The mech stands between two boarding galleries, with shutter bays behind it and crane rails overhead.
// Repeat each structural section as a mesh instance to keep it in the same batch as pieces with the same finish.
class FServiceBay
{
public:
    explicit FServiceBay(AActor& InStage) : Stage(InStage)
    {
        Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        Tube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
        Wall = Finish(TEXT("YardSteel"), FLinearColor(.18f,.135f,.089f), .24f);
        Shutter = Finish(TEXT("YardSteel"), FLinearColor(.24f,.19f,.125f), .34f);
        Steel = Finish(TEXT("YardSteel"), FLinearColor(.075f,.086f,.096f), .42f);
        Frame = Finish(TEXT("YardRubber"), FLinearColor(.042f,.049f,.057f), .48f);
        Alloy = Finish(TEXT("YardAlloy"), FLinearColor(.40f,.43f,.43f), .54f);
        Rail = Finish(TEXT("YardOchre"), FLinearColor(.69f,.20f,.034f), .42f);
        Paint = Finish(TEXT("HazardPaint"), FLinearColor(.88f,.47f,.075f), .48f);
        Slab = Finish(TEXT("Concrete"), FLinearColor(.25f,.23f,.205f), .30f);
        Lamp = Finish(TEXT("YardLamp"), FLinearColor(1.f,.81f,.60f), .35f);
        Signal = Finish(TEXT("YardLamp"), FLinearColor(.05f,.68f,.74f), .35f);
    }

    void Construct()
    {
        Deck();
        WallsAndShutters();
        Overhead();
        Gallery(-1);
        Gallery(1);
        Install(Cube, Boxes);
        Install(Tube, Pipes);
        Lighting();
    }

private:
    using FBatches = TMap<UMaterialInterface*, TArray<FTransform>>;
    AActor& Stage;
    UStaticMesh *Cube = nullptr, *Tube = nullptr;
    UMaterialInterface *Wall, *Shutter, *Steel, *Frame, *Alloy, *Rail, *Paint, *Slab, *Lamp, *Signal;
    FBatches Boxes, Pipes;

    UMaterialInterface* Finish(const TCHAR* Name, const FLinearColor& Tint, float Tile)
    {
        const FString Path = FString::Printf(TEXT("/Game/Switchyard/Range/Materials/MI_%s.MI_%s"), Name, Name);
        UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, *Path);
        if (!Parent) return nullptr;
        auto* Material = UMaterialInstanceDynamic::Create(Parent, &Stage);
        Material->SetVectorParameterValue(TEXT("Tint"), Tint);
        Material->SetScalarParameterValue(TEXT("WorldUV"), 1.f);
        Material->SetScalarParameterValue(TEXT("Tile"), Tile);
        return Material;
    }

    void Box(UMaterialInterface* Material, FVector Center, FVector Size, double Yaw = 0.)
    {
        Boxes.FindOrAdd(Material).Emplace(FRotator(0.,Yaw,0.).Quaternion(), Center, Size * .01);
    }

    void Span(UMaterialInterface* Material, FVector A, FVector B, double Width, double Depth, bool bPipe = false)
    {
        const FVector Axis = B - A;
        auto& Instances = bPipe ? Pipes : Boxes;
        Instances.FindOrAdd(Material).Emplace(FRotationMatrix::MakeFromZ(Axis).ToQuat(), (A + B) * .5,
            FVector(Width, Depth, Axis.Size()) * .01);
    }

    void Pipe(UMaterialInterface* Material, FVector A, FVector B, double Diameter)
    {
        Span(Material, A, B, Diameter, Diameter, true);
    }

    void Install(UStaticMesh* Mesh, const FBatches& Batches)
    {
        if (!Mesh) return;
        for (const auto& Batch : Batches)
        {
            auto* Parts = StageComponent<UInstancedStaticMeshComponent>(Stage);
            Parts->SetStaticMesh(Mesh);
            if (Batch.Key) Parts->SetMaterial(0, Batch.Key);
            Parts->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Parts->SetGenerateOverlapEvents(false);
            Parts->SetCanEverAffectNavigation(false);
            Parts->bReceivesDecals = false;
            Parts->AddInstances(Batch.Value, false, false, false);
            Parts->RegisterComponent();
        }
    }

    void Deck()
    {
        Box(Frame, {450,0,-27}, {4200,3400,42});
        for (int X = -1200; X <= 2400; X += 300)
            for (int Y = -1500; Y <= 1500; Y += 300)
                Box(Slab, {double(X),double(Y),-5.4}, {298.,298.,10.});
        for (const double Side : {-1., 1.})
        {
            const double Y = Side * 470.;
            Box(Frame, {0,Y,.3}, {1600,33,1.1});
            for (int I = -17; I <= 17; ++I)
                Box(Paint, {I*45.,Y,1.25}, {18,36,.8}, -31.);
            const double Drain = Side * 558.;
            Box(Frame, {0,Drain,.4}, {1510,33,1.1});
            for (int I = -35; I <= 35; ++I)
                Box(Steel, {I*21.,Drain,1.45}, {7,32,1.2});
            for (const double X : {-520., 520.})
            {
                Box(Paint, {X,Side*370.,.4}, {12,148,.9});
                Box(Paint, {X*.91,Side*438.,.4}, {105,12,.9});
            }
        }
        for (const double X : {-685., -85., 515.})
            for (const double Y : {-430., -130., 170., 470.})
                for (const double Offset : {0., 25.})
                    Box(Frame, {X+Offset,Y,.35}, {12,4,1.});
    }

    void Stencil(int Number, FVector Location)
    {
        auto* Text = StageComponent<UTextRenderComponent>(Stage);
        Text->SetRelativeLocation(Location);
        Text->SetHorizontalAlignment(EHTA_Center);
        Text->SetVerticalAlignment(EVRTA_TextCenter);
        Text->SetWorldSize(130.f);
        Text->SetTextRenderColor(FColor(187,180,153));
        Text->SetText(FText::FromString(FString::Printf(TEXT("%02d"), Number)));
        Text->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Text->SetGenerateOverlapEvents(false);
        Text->SetCanEverAffectNavigation(false);
        Text->SetCastShadow(false);
        Text->RegisterComponent();
    }

    void WallsAndShutters()
    {
        Box(Wall, {-1200,0,660}, {64,3400,1320});
        Box(Wall, {2540,0,660}, {60,3400,1320});
        Box(Frame, {670,0,1330}, {3800,3400,40});
        for (const double Side : {-1.,1.})
        {
            Box(Wall, {660,Side*1620.,660}, {3800,50,1320});
            for (int I = 0; I < 9; ++I)
            {
                const double X = -1080 + I*420, Y = Side * 1570.;
                Box(Steel, {X,Y,650}, {42,58,1300});
                Span(Rail, {X,Y,820}, {X,Side*1260.,1210}, 37,32);
                Box(Frame, {X+200,Y,400}, {315,19,610});
                for (int J = 0; J < 6; ++J)
                    Box(Steel, {X+200,Side*1548.,260.+J*23}, {254,20,10});
            }
        }
        for (int I = 0; I < 5; ++I)
        {
            const double Y = (2-I)*600.;
            Box(Frame, {-1140,Y,325}, {44,566,650});
            for (int Slat = 0; Slat < 17; ++Slat)
                Box(Shutter, {-1115,Y,19.+Slat*33}, {9,502,30});
            Box(Wall, {-1152,Y,712}, {22,552,153});
            Stencil(I+2, {-1138,Y,712});
            Box(Rail, {-1134,Y,866}, {38,565,24});
            Box(Frame, {-1112,Y,809}, {35,132,20});
            Box(Lamp, {-1092,Y,806}, {6,111,9});
        }
        for (const double Y : {-897.,-298.,302.,900.})
        {
            Box(Frame, {-1096,Y,437}, {46,36,874});
            for (const double Z : {155.,591.})
            {
                Box(Steel, {-1068,Y,Z}, {26,78,66});
                Box(Frame, {-1053,Y,Z+7}, {3,65,34});
                for (int I = 0; I < 4; ++I)
                    Box(I == 1 ? Signal : Rail, {-1050.,Y-22.+I*14.,Z+8}, {3,7,4});
            }
            for (int J = 0; J < 3; ++J)
                Pipe(Alloy, {-1062,Y+28.+J*9.,18}, {-1062,Y+28.+J*9.,675}, 5);
        }
        for (const double Z : {566.,590.,614.})
        {
            Pipe(Frame, {-1082,-1565,Z}, {-1082,1565,Z}, 13);
            for (int I = -7; I < 8; ++I)
                Pipe(Alloy, {-1082,I*205.,Z}, {-1082,I*205.+7,Z}, 15.5);
        }
    }

    void Overhead()
    {
        for (int I = 0; I < 7; ++I)
        {
            const double X = -1000. + I*515.;
            for (const double Z : {1003.,1130.})
                Box(Rail, {X,0,Z}, {30,3190,25});
            for (int J = -8; J < 8; ++J)
            {
                const double Y = J * 197.;
                Span(Rail, {X,Y,1012}, {X,Y+98.5,1122}, 14,14);
                Span(Rail, {X,Y+98.5,1122}, {X,Y+197.,1012}, 14,14);
            }
            for (const double Y : {-680.,680.})
            {
                Box(Frame, {X,Y,980}, {56,286,17});
                Box(Lamp, {X,Y,970}, {39,268,5});
            }
        }
        for (const double Side : {-1.,1.})
        {
            for (const double Offset : {1010.,1080.})
            {
                const double Y = Side * Offset;
                Pipe(Steel, {-1140,Y,927}, {2440,Y,927}, 31);
                for (int I = -3; I < 8; ++I)
                    Pipe(Alloy, {I*315.,Y,927}, {I*315.+9.,Y,927}, 37);
            }
            const double Y = Side * 1230.;
            Box(Frame, {75,Y,848}, {2300,54,58});
            Box(Rail, {75,Y,814}, {2300,80,10});
            Box(Steel, {-405,Y,781}, {158,87,46});
            for (const double Off : {-22.,22.})
                Pipe(Frame, {-405+Off,Y,766}, {-405+Off,Y,577}, 4);
            Box(Rail, {-405,Y,560}, {67,32,39});
        }
    }

    void Gallery(double Side)
    {
        // Two levels of service access, with enough open floor to see the chassis feet and the painted envelope.
        for (const double Level : {270.,421.})
        {
            const bool bBoarding = Level < 300.;
            const double Y = Side * (bBoarding ? 730. : 1300.);
            const double End = bBoarding ? 180. : 660.;
            Box(Steel, {(End-930.)*.5,Y,Level}, {End+930.,113,28});
            const double Edge = Y + Side*55.;
            for (double X = -930.; X < End; X += 185.)
            {
                Span(Rail, {X,Edge,Level+15}, {X,Edge,Level+115}, 6,6);
                const double Next = FMath::Min(X+185., End);
                if (!bBoarding) Span(Rail, {X,Edge,Level+16}, {Next,Edge,Level+108}, 5,5);
            }
            for (const double H : {61.,115.})
                Pipe(Rail, {-930,Edge,Level+H}, {End,Edge,Level+H}, 7);
            for (const double X : {-830.,120.})
            {
                Box(Frame, {X,Y,12}, {55,70,24});
                Box(Steel, {X,Y,Level*.5}, {22,27,Level});
            }
        }
        const double Y = Side*730.;
        for (int I = 0; I < 12; ++I)
        {
            const double X = 193. + I*27., Z = 270. - I*23.;
            Box(Steel, {X,Y,Z}, {31,110,7});
            Box(Rail, {X+13.,Y,Z+2.}, {4,110,5});
        }
        for (const double Offset : {-56.,56.})
        {
            const double Edge = Y + Offset;
            Span(Frame, {179,Edge,260}, {507,Edge,-9}, 12,13);
            Pipe(Rail, {179,Edge,378}, {507,Edge,99}, 7);
            for (int I = 0; I < 3; ++I)
                Pipe(Rail, {180.+I*162.,Edge,274.-I*139.}, {180.+I*162.,Edge,378.-I*139.}, 5);
        }
        for (const double X : {-590.,-415.})
        {
            const double CaseY = Side * 628.;
            Box(Frame, {X,CaseY,51}, {139,86,102});
            for (const double Z : {12.,87.}) Box(Alloy, {X,CaseY,Z}, {142,89,6});
            Box(Signal, {X+70,CaseY,64}, {3,19,3});
        }
    }

    void Lighting()
    {
        auto* Sky = StageComponent<USkyLightComponent>(Stage);
        Sky->SourceType = SLS_SpecifiedCubemap;
        Sky->Cubemap = LoadObject<UTextureCube>(nullptr, TEXT("/Game/Switchyard/Range/Textures/T_QuarrySky.T_QuarrySky"));
        Sky->SetIntensity(.045f);
        Sky->SetLightColor(FLinearColor(.67f,.78f,1.f));
        Sky->bLowerHemisphereIsBlack = false;
        Sky->RegisterComponent();

        for (const FBayFixture& Fixture : Fixtures)
        {
            auto* Light = StageComponent<URectLightComponent>(Stage, FName(Fixture.Name));
            Light->SetAbsolute(false, false, true);
            Light->SetRelativeLocation(Fixture.Location);
            Light->SetRelativeRotation((Fixture.Target - Fixture.Location).Rotation());
            Light->SetIntensityUnits(ELightUnits::Lumens);
            Light->SetLightColor(Fixture.Color);
            Light->SetCastShadows(Fixture.bShadow);
            Fixture.Size(*Light, 1.f);
            Light->RegisterComponent();
        }
    }
};
}

void Build(AActor& Stage)
{
    if (Stage.GetRootComponent()) FServiceBay(Stage).Construct();
}

void SetClearance(AActor& Stage, const FBox& Bounds, const FVector& CameraLocation)
{
    // These clearances sit inside the front/side walls and below the crane rails.
    double Scale = FMath::Max3(1., CameraLocation.X / 2300., FMath::Abs(CameraLocation.Y) / 1450.);
    Scale = FMath::Max3(Scale, -CameraLocation.X / 990., CameraLocation.Z / 915.);
    if (Bounds.IsValid)
    {
        // The nearest service cases sit 585 cm from the centerline, the first shutter 1110 cm aft.
        const double HalfWidth = FMath::Max(-Bounds.Min.Y, Bounds.Max.Y);
        Scale = FMath::Max3(Scale, Bounds.Max.Z / 890., HalfWidth / 535.);
        Scale = FMath::Max3(Scale, -Bounds.Min.X / 980., Bounds.Max.X / 2300.);
    }
    if (FMath::IsNearlyEqual(Stage.GetActorScale3D().X, Scale, 1.e-5)) return;
    Stage.SetActorScale3D(FVector(Scale));
    for (const FBayFixture& Fixture : Fixtures)
        if (auto* Light = FindObjectFast<URectLightComponent>(&Stage, FName(Fixture.Name)))
            Fixture.Size(*Light, static_cast<float>(Scale));
}
}
