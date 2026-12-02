#include "RangeCanyonBrush.h"

#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "RangeWalker.h"

namespace
{
constexpr double CellSize = 1200.;
constexpr float FallTime = .45f;
FIntPoint Cell(const FVector& Location)
{
    return FIntPoint(FMath::FloorToInt(Location.X/CellSize), FMath::FloorToInt(Location.Y/CellSize));
}
}

ARangeCanyonBrush::ARangeCanyonBrush()
{
    bReplicates=true;
    bAlwaysRelevant=true;
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.TickInterval=.05f;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("CanyonPlants")));
}

void ARangeCanyonBrush::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ARangeCanyonBrush,Fallen);
}

bool ARangeCanyonBrush::Install()
{
    TArray<FString> Lines;
    const FString File=FPaths::ProjectContentDir()/TEXT("CanyonAI/canyon_flora.csv");
    if (!FFileHelper::LoadFileToStringArray(Lines,*File) || Lines.Num()<2) return false;

    TArray<UStaticMeshComponent*> Merged;
    for (TActorIterator<AStaticMeshActor> It(GetWorld()); It; ++It)
    {
        auto* Part=It->GetStaticMeshComponent();
        const UStaticMesh* Mesh=Part->GetStaticMesh();
        if (!Mesh) continue;
        const FString Name=Mesh->GetName();
        if (Name.StartsWith(TEXT("SM_RM_FloraLite_")) || Name.StartsWith(TEXT("SM_RM_GroundcoverLite_")) ||
            Name.StartsWith(TEXT("SM_RM_Collision_Flora_"))) Merged.Add(Part);
    }
    if (Merged.IsEmpty()) return false;
    TMap<FString,int32> GroupIds;
    for (int32 I=1; I<Lines.Num(); ++I)
    {
        TArray<FString> Fields;
        Lines[I].ParseIntoArray(Fields,TEXT(","),false);
        if (Fields.Num()!=11 || !Fields[0].StartsWith(TEXT("SM_CF_"))) return false;
        double V[10];
        for (int32 J=0; J<10; ++J)
            if (!LexTryParseString(V[J],*Fields[J+1]) || !FMath::IsFinite(V[J])) return false;
        const FVector Origin(V[0],V[1],V[2]);
        const FTransform Transform(FQuat(V[3],V[4],V[5],V[6]).GetNormalized(),Origin,FVector(V[7],V[8],V[9]));
        int32* Known=GroupIds.Find(Fields[0]);
        int32 Group=Known ? *Known : INDEX_NONE;
        if (!Known)
        {
            const FString Path=TEXT("/Game/LocalPlaytests/CanyonBreakableFlora/")+Fields[0]+TEXT(".")+Fields[0];
            auto* Mesh=LoadObject<UStaticMesh>(nullptr,*Path);
            if (!Mesh) return false;
            auto* Comp=NewObject<UInstancedStaticMeshComponent>(this);
            Comp->SetupAttachment(GetRootComponent());
            Comp->SetStaticMesh(Mesh);
            Comp->SetMobility(EComponentMobility::Movable);
            Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Comp->SetGenerateOverlapEvents(false);
            Comp->SetCanEverAffectNavigation(false);
            UInstancedStaticMeshComponent* Trunks=nullptr;
            if (Fields[0].StartsWith(TEXT("SM_CF_cn_flora_")))
            {
                const FString Name=TEXT("SM_CFC_")+Fields[0].RightChop(6);
                const FString CollisionPath=TEXT("/Game/LocalPlaytests/CanyonBreakableFlora/")+Name+TEXT(".")+Name;
                auto* Hull=LoadObject<UStaticMesh>(nullptr,*CollisionPath);
                if (!Hull) return false;
                Trunks=NewObject<UInstancedStaticMeshComponent>(this);
                Trunks->SetupAttachment(GetRootComponent());
                Trunks->SetMobility(EComponentMobility::Movable);
                Trunks->SetStaticMesh(Hull);
                Trunks->SetVisibility(false);
                Trunks->SetHiddenInGame(true);
                Trunks->SetCastShadow(false);
                Trunks->SetCanEverAffectNavigation(false);
                Trunks->SetGenerateOverlapEvents(false);
                Trunks->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
                Trunks->SetCollisionObjectType(ECC_WorldDynamic);
                Trunks->SetCollisionResponseToAllChannels(ECR_Ignore);
                Trunks->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
                Trunks->SetCollisionResponseToChannel(ECC_Camera,ECR_Block);
            }
            StemCollision.Add(Trunks);
            Group=Groups.Add(Comp);
            GroupIds.Add(Fields[0],Group);
        }
        auto* Comp=Groups[Group].Get();
        const FBox Bounds=Comp->GetStaticMesh()->GetBoundingBox().TransformBy(Transform);
        const double Radius=FMath::Clamp(FMath::Min(Bounds.GetExtent().X,Bounds.GetExtent().Y)*.45,12.,140.);
        const int32 Instance=Comp->AddInstance(Transform);
        if (StemCollision[Group] && StemCollision[Group]->AddInstance(Transform)!=Instance) return false;
        const int32 Id=Plants.Add({Transform,Origin,Radius,Bounds.Min.Z,Bounds.Max.Z,Group,Instance});
        Grid.FindOrAdd(Cell(Origin)).Add(Id);
    }
    // The level import and this manifest describe the same donor placements. Never hide a whole
    // tile for a missing plant, or create collision holes if only part of the data was staged.
    if (Plants.Num()!=2255 || Groups.Num()!=7) return false;
    for (auto* Comp : Merged)
    {
        Comp->SetVisibility(false);
        Comp->SetHiddenInGame(true);
        Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    for (auto& Comp : Groups) Comp->RegisterComponent();
    for (auto& Comp : StemCollision) if (Comp) Comp->RegisterComponent();
    IsDown.Init(false,Plants.Num());
    return true;
}

void ARangeCanyonBrush::BeginPlay()
{
    Super::BeginPlay();
    bReady=Install();
    if (!bReady)
    {
        UE_LOG(LogTemp,Error,TEXT("Canyon brush import incomplete; using original scenery tiles"));
        SetActorTickEnabled(false);
        return;
    }
    ApplyNewFalls();
    // Join-in-progress clients receive the already flattened brush in its resting pose.
    for (const auto& Fall : Moving) Pose(Fall,1.);
    Moving.Reset();
    SetActorTickEnabled(HasAuthority());
    UE_LOG(LogTemp,Display,TEXT("Canyon brush ready | plants %d | meshes %d"),Plants.Num(),Groups.Num());
}

void ARangeCanyonBrush::Touch(const ARangeWalker& Mech)
{
    const auto* Body=Cast<UCapsuleComponent>(Mech.GetRootComponent());
    if (!Body || Mech.GetDamageModel().IsMechDestroyed()) return;
    const FVector Pos=Body->GetComponentLocation();
    const double Radius=Body->GetScaledCapsuleRadius(), Half=Body->GetScaledCapsuleHalfHeight();
    const FVector Reach(Radius+140.,Radius+140.,0.);
    const auto Lo=Cell(Pos-Reach), Hi=Cell(Pos+Reach);
    for (int32 X=Lo.X; X<=Hi.X; ++X) for (int32 Y=Lo.Y; Y<=Hi.Y; ++Y)
    {
        const auto* Bucket=Grid.Find(FIntPoint(X,Y));
        if (!Bucket) continue;
        for (const int32 Id : *Bucket)
        {
            if (IsDown[Id]) continue;
            const auto& Plant=Plants[Id];
            if (Pos.Z-Half>Plant.Top || Pos.Z+Half<Plant.Bottom ||
                FVector::DistSquared2D(Pos,Plant.Stem)>FMath::Square(Radius+Plant.Radius)) continue;
            FVector Dir=(Plant.Stem-Pos).GetSafeNormal2D();
            if (Dir.IsNearlyZero()) Dir=Mech.GetActorForwardVector();
            const int32 Angle=FMath::RoundToInt(FRotator::ClampAxis(Dir.Rotation().Yaw)*256./360.) & 255;
            Fallen.Add((Id<<8)|Angle);
            ApplyNewFalls();
            ForceNetUpdate();
        }
    }
}

void ARangeCanyonBrush::ApplyNewFalls()
{
    if (!bReady) return;
    while (Applied<Fallen.Num())
    {
        const int32 Code=Fallen[Applied++], Id=Code>>8;
        if (!Plants.IsValidIndex(Id) || IsDown[Id]) continue;
        IsDown[Id]=true;
        const FVector Direction=FRotator(0.,(Code&255)*360./256.,0.).Vector();
        Moving.Add({Id,FVector::CrossProduct(FVector::UpVector,Direction),0.f});
        UE_LOG(LogTemp,Verbose,TEXT("Canyon brush fell | plant %d"),Id);
    }
    if (!Moving.IsEmpty()) SetActorTickEnabled(true);
}

void ARangeCanyonBrush::Pose(const FFall& Fall, double Fraction)
{
    const auto& P=Plants[Fall.Plant];
    FTransform T=P.Upright;
    T.SetRotation(FQuat(Fall.Axis,FMath::DegreesToRadians(79.)*Fraction)*T.GetRotation());
    Groups[P.Group]->UpdateInstanceTransform(P.Instance,T,false,true,true);
    if (StemCollision[P.Group])
        StemCollision[P.Group]->UpdateInstanceTransform(P.Instance,T,false,false,true);
}

void ARangeCanyonBrush::Tick(float Dt)
{
    Super::Tick(Dt);
    if (HasAuthority()) for (TActorIterator<ARangeWalker> It(GetWorld()); It; ++It) Touch(**It);
    for (int32 I=Moving.Num()-1; I>=0; --I)
    {
        auto& Fall=Moving[I];
        Fall.Age+=Dt;
        const double Alpha=FMath::Min(1.,double(Fall.Age/FallTime));
        Pose(Fall,Alpha*Alpha*(3.-2.*Alpha));
        if (Alpha>=1.) Moving.RemoveAtSwap(I);
    }
    if (!HasAuthority() && Moving.IsEmpty()) SetActorTickEnabled(false);
}
