#include "SiltbreakArena.h"

#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "TimberWolfMounts.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/HUD.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Components/CapsuleComponent.h"
#include "RangeGameMode.h"
#include "RangeWalker.h"
#include "TimerManager.h"
#include "TimberWolfMeshComponent.h"
#include "UnrealClient.h"
#include "Materials/MaterialInterface.h"

#if WITH_EDITOR
#include "Landscape.h"
#include "LandscapeInfo.h"
#include "Misc/FileHelper.h"
#endif

ASiltbreakArena::ASiltbreakArena() : ARangeArena(false) {}

FVector ASiltbreakArena::GetSite(FName Site) const
{
    if (const FVector* Position = Sites.Find(Site)) return *Position;
    return FVector::ZeroVector;
}

FRotator ASiltbreakArena::GetSiteRotation(FName Site) const
{
    if (Site == TEXT("PilotStart") && HasSite(TEXT("PilotForward")))
        return (GetSite(TEXT("PilotForward")) - GetSite(Site)).GetSafeNormal2D().Rotation();
    return FRotator::ZeroRotator;
}

FVector ASiltbreakArena::GroundedDeployment(FVector TerrainPoint) const
{
    const double Half=MechChassis::BareShoulderHeight*.5;
    const double Radius=MechChassis::MovementCapsuleRadius;
    const FVector Nominal=TerrainPoint+FVector(0,0,Half);
    FHitResult Floor;
    const FVector Span(0,0,Radius+50.);
    if (GetWorld() && GetWorld()->SweepSingleByObjectType(Floor,Nominal+Span,Nominal-Span,
        FQuat::Identity,FCollisionObjectQueryParams(ECC_WorldStatic),
        FCollisionShape::MakeCapsule(Radius,Half),FCollisionQueryParams(SCENE_QUERY_STAT(SiltbreakDeployment),false))
        && Floor.IsValidBlockingHit())
        return Floor.Location+FVector(0,0,2.);
    return Nominal+FVector(0,0,2.);
}

FBox ASiltbreakArena::GetSurveyBounds() const
{
    return FBox(FVector(-100800., -100800., 0.), FVector(100800., 100800., 15000.));
}

bool ASiltbreakArena::BakeLandscape(const FString& HeightFile, UMaterialInterface* Surface, float MinimumMeters, float MaximumMeters)
{
#if WITH_EDITOR
    constexpr int32 Side = 2017;
    TArray<uint8> Raw;
    if (!GetWorld() || GetWorld()->IsGameWorld() || !Surface || MaximumMeters <= MinimumMeters ||
        !FFileHelper::LoadFileToArray(Raw, *HeightFile) || Raw.Num() != 2 * Side * Side)
        return false;

    TMap<FGuid,TArray<uint16>> Heights;
    TArray<uint16>& Grid = Heights.Add(FGuid());
    Grid.SetNumUninitialized(Side * Side);
    for (int32 East = 0; East < Side; ++East)
    {
        for (int32 North = 0; North < Side; ++North)
        {
            const int32 At = 2 * ((Side - 1 - North) * Side + East);
            Grid[East * Side + North] = static_cast<uint16>(Raw[At]) | (static_cast<uint16>(Raw[At+1]) << 8);
        }
    }

    // Packed 32768 is local z=0, and each step is 1/128 landscape unit.
    const double ScaleZ = (MaximumMeters-MinimumMeters) * 100. / 512.;
    const FVector Corner(-100800., -100800., MinimumMeters * 100. + 256. * ScaleZ);
    ALandscape* Land = GetWorld()->SpawnActor<ALandscape>(Corner, FRotator::ZeroRotator);
    if (!Land) return false;
    Land->SetActorLabel(TEXT("Siltbreak Canyon / surveyed landscape"));
    Land->SetActorScale3D(FVector(100., 100., ScaleZ));
    Land->LandscapeMaterial = Surface;
    Land->CollisionMipLevel = 0;
    Land->SimpleCollisionMipLevel = 0;
    TMap<FGuid,TArray<FLandscapeImportLayerInfo>> MaterialLayers;
    MaterialLayers.Add(FGuid());
    Land->Import(FGuid::NewGuid(), 0, 0, Side-1, Side-1, 2, 63, Heights, nullptr, MaterialLayers,
                 ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());
    if (Land->LandscapeComponents.Num() != 256 || !Land->GetLandscapeInfo()) return false;
    Land->GetLandscapeInfo()->UpdateLayerInfoMap(Land);
    Land->RegisterAllComponents();
    Land->MarkPackageDirty();
    return true;
#else
    return false;
#endif
}

void ASiltbreakArena::BeginPlay()
{
    Super::BeginPlay();
    FString AuditDirectory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("SiltbreakAudit="), AuditDirectory)) return;
    AuditDirectory = FPaths::ConvertRelativePathToFull(AuditDirectory);
    IFileManager::Get().MakeDirectory(*AuditDirectory, true);
    FTimerHandle AuditTimer;
    GetWorldTimerManager().SetTimer(AuditTimer, FTimerDelegate::CreateWeakLambda(this, [this, AuditDirectory]
    {
        const ARangeGameMode* Mode = GetWorld()->GetAuthGameMode<ARangeGameMode>();
        APlayerController* PC = GetWorld()->GetFirstPlayerController();
        const auto* Pilot = PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
        const bool HasTargets = Mode && IsValid(Mode->GetRangeTarget()) && IsValid(Mode->GetFlankTarget());
        int32 Count = 0;
        double WorstCM = 0.;
        for (const auto& Entry : Sites)
        {
            if (!Entry.Key.ToString().StartsWith(TEXT("Spawn")) && Entry.Key != TEXT("Theta")) continue;
            const FVector At = Entry.Value;
            FHitResult Hit;
            FCollisionObjectQueryParams Objects(ECC_WorldStatic);
            if (GetWorld()->LineTraceSingleByObjectType(Hit, At + FVector(0,0,2400), At - FVector(0,0,400),
                Objects, FCollisionQueryParams(SCENE_QUERY_STAT(SiltbreakGround), true)))
            {
                WorstCM = FMath::Max(WorstCM, FMath::Abs(Hit.ImpactPoint.Z - At.Z));
                ++Count;
            }
        }
        const double Feet = Pilot ? Pilot->GetActorLocation().Z-Pilot->ActualHalfHeight() : 0.;
        const double Eye = Pilot ? Pilot->GetSightOrigin().Z-Feet : 0.;
        const double Upper = Pilot ? Pilot->GetMuzzleLocation(0).Z-Feet : 0.;
        const double Lower = Pilot ? Pilot->GetMuzzleLocation(2).Z-Feet : 0.;
        FBox ArmorBounds(ForceInit), ShoulderBounds(ForceInit);
        if (Pilot)
        {
            const FVector FeetOrigin(Pilot->GetActorLocation().X, Pilot->GetActorLocation().Y, Feet);
            const FTransform ChassisFrame(Pilot->GetActorRotation(), FeetOrigin);
            ArmorBounds = Pilot->GetChassisMesh()->GetPosedArmorBounds(ChassisFrame);
            ShoulderBounds = Pilot->GetChassisMesh()->GetPosedArmorBounds(ChassisFrame, TEXT("Side_L"));
        }
        const double Armor = ArmorBounds.Max.Z;
        const double Width = ArmorBounds.GetSize().Y;
        const auto* Body = Pilot ? Cast<UCapsuleComponent>(Pilot->GetRootComponent()) : nullptr;
        const bool Fit = Body && FMath::Abs(Body->GetScaledCapsuleRadius() - MechChassis::MovementCapsuleRadius) < .1 &&
            FMath::IsNearlyEqual(2. * Pilot->ActualHalfHeight(), MechChassis::BareShoulderHeight, .1) &&
            ArmorBounds.IsValid && ShoulderBounds.IsValid && FMath::Abs(ShoulderBounds.Max.Z-MechChassis::BareShoulderHeight)<3. &&
            FMath::Abs(Armor-MechChassis::AntennaHeight)<3. &&
            FMath::Abs(Width-MechChassis::StockWidth)<3. && FMath::Abs(Eye-MechChassis::CockpitEye.Z)<3. &&
            FMath::Abs(Upper-TimberWolf::PortExit(TimberWolf::EPort::ArmUpper, true).Z)<3. && FMath::Abs(Lower-TimberWolf::PortExit(TimberWolf::EPort::ArmLower, true).Z)<3.;
        UE_LOG(LogTemp,Display,TEXT("Siltbreak chassis fit | movement hull %.3f m, uppermost posed armor %.3f m, armor width %.3f m, eye %.3f m upper bore %.3f m lower bore %.3f m"),
            Pilot ? .02*Pilot->ActualHalfHeight() : 0.,.01*Armor,.01*Width,.01*Eye,.01*Upper,.01*Lower);
        const bool GeometryOK=CheckTraverseAndPassageCollision();
        const bool StartsOK=CheckTeamStarts();
        const bool Ok = Pilot && HasTargets && Fit && GeometryOK && StartsOK && Count == 17 && WorstCM < 8.;
        UE_LOG(LogTemp,Display,TEXT("Siltbreak runtime audit | %s | pilot %d, range targets %d, "
            "17 ground probes: %d hits, maximum error %.2f cm"),
            Ok ? TEXT("PASS") : TEXT("FAIL"), Pilot != nullptr, HasTargets, Count, WorstCM);
        FScreenshotRequest::RequestScreenshot(AuditDirectory / TEXT("Siltbreak-Cockpit.png"), false, false);
        FTimerHandle CameraTimer;
        GetWorldTimerManager().SetTimer(CameraTimer,FTimerDelegate::CreateWeakLambda(this,[this,AuditDirectory,Ok]
        {
            auto* Camera=GetWorld()->SpawnActor<ACameraActor>();
            if (!Camera)
            {
                UE_LOG(LogTemp, Error, TEXT("Siltbreak audit could not create the survey camera"));
                FPlatformMisc::RequestExitWithStatus(false,1);
                return;
            }
            if (auto* Controller=GetWorld()->GetFirstPlayerController())
            {
                Controller->SetViewTarget(Camera);
                if (AHUD* Hud=Controller->GetHUD()) Hud->bShowHUD=false;
            }
            CaptureAuditView(Camera,AuditDirectory,0,Ok);
        }),2.f,false);
    }),8.f,false);
}

bool ASiltbreakArena::CheckTeamStarts() const
{
    TMap<FName,const APlayerStart*> Markers;
    int32 NumStarts=0;
    for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
    {
        Markers.Add(It->PlayerStartTag,*It);
        ++NumStarts;
    }
    int32 Verified[2]={0,0};
    for (int32 Team=0; Team<2; ++Team)
    {
        const TCHAR* Label=Team==0 ? TEXT("A") : TEXT("B");
        const FName TeamTag(*FString::Printf(TEXT("Team_%s"),Label));
        const FVector OpposingFan=GetSite(Team==0 ? TEXT("PilotStart") : TEXT("Flank"));
        for (int32 Slot=1; Slot<=8; ++Slot)
        {
            const FString SlotTag=FString::Printf(TEXT("Slot_%02d"),Slot);
            const FName Id(*(TeamTag.ToString()+TEXT("_")+SlotTag));
            const APlayerStart* const* Found=Markers.Find(Id);
            if (!Found) continue;
            const APlayerStart& Marker=**Found;
            const FVector Foot=GetSite(FName(*FString::Printf(TEXT("Spawn%s%d"),Label,Slot)));
            const FVector Grounded=GroundedDeployment(Foot);
            const FVector TowardOtherTeam=(OpposingFan-Foot).GetSafeNormal2D();
            if (Marker.ActorHasTag(TeamTag) && Marker.ActorHasTag(FName(*SlotTag)) &&
                Marker.GetActorLocation().Equals(Grounded,1.) &&
                FVector::DotProduct(TowardOtherTeam,Marker.GetActorForwardVector())>.999)
                ++Verified[Team];
        }
    }
    UE_LOG(LogTemp,Display,TEXT("Siltbreak deployment audit | %d/8 North fan and %d/8 South fan "
        "team-tagged PlayerStart actors in position facing their opponents (%d total)"),Verified[0],Verified[1],NumStarts);
    return NumStarts==16 && Verified[0]==8 && Verified[1]==8;
}

bool ASiltbreakArena::CheckTraverseAndPassageCollision() const
{
    const FCollisionObjectQueryParams Static(ECC_WorldStatic);
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(SiltbreakSurvey),true);
    const auto Trace = [&](const FVector& A,const FVector& B,FHitResult& Hit)
    {
        return GetWorld()->LineTraceSingleByObjectType(Hit,A,B,Static,Query);
    };
    const FVector Up=FVector::UpVector;
    constexpr double Hull=MechChassis::BareShoulderHeight;
    const double MinNormalZ=FMath::Cos(FMath::DegreesToRadians(47.9));
    const FVector Feet[]={{0.,0.,0.},{250.,0.,0.},{-250.,0.,0.},{0.,250.,0.},{0.,-250.,0.}};
    int32 Stances=0;
    double Steepest=0.;
    FVector FirstFailed=FVector::ZeroVector;
    for (const FVector& At : TraverseSamples)
    {
        bool CanStand=true;
        for (const FVector& Foot : Feet)
        {
            FHitResult Ground;
            const FVector Support=At+Foot;
            if (!Trace(Support+Up*300.,Support-Up*300.,Ground))
            {
                CanStand=false;
                break;
            }
            const double Grade=FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Ground.ImpactNormal.Z,-1.,1.)));
            Steepest=FMath::Max(Steepest,Grade);
            FHitResult Ceiling;
            if (Ground.ImpactNormal.Z<MinNormalZ || (Foot.IsNearlyZero() && FMath::Abs(At.Z-Ground.ImpactPoint.Z)>20.) ||
                Trace(Ground.ImpactPoint+Up*5.,Ground.ImpactPoint+Up*Hull,Ceiling))
            {
                CanStand=false;
                break;
            }
        }
        if (CanStand) ++Stances;
        else if (FirstFailed.IsZero()) FirstFailed=At;
    }

    int32 Passages=0;
    double LeastHeadroom=DBL_MAX;
    if (PassageSoffits.Num()!=PassageDecks.Num()) return false;
    for (int32 I=0; I<PassageDecks.Num(); ++I)
    {
        const FVector Bottom=PassageSoffits[I], Top=PassageDecks[I];
        FHitResult Floor,Soffit,Deck;
        if (!Trace(Bottom-Up*5.,Bottom-Up*18000.,Floor) ||
            !Trace(Floor.ImpactPoint+Up*5.,Bottom+Up*50.,Soffit) ||
            !Trace(Top+Up*50.,Top-Up*50.,Deck)) continue;
        const double Room=Soffit.ImpactPoint.Z-Floor.ImpactPoint.Z;
        LeastHeadroom=FMath::Min(LeastHeadroom,Room);
        if (Soffit.GetComponent()==Deck.GetComponent() && FMath::Abs(Soffit.ImpactPoint.Z-Bottom.Z)<3. &&
            FMath::Abs(Deck.ImpactPoint.Z-Top.Z)<3. && Room>=Hull && Deck.ImpactNormal.Z>.95) ++Passages;
    }
    UE_LOG(LogTemp,Display,TEXT("Siltbreak traversal audit | %d/%d chassis-width terrain/deck samples, maximum grade %.1f deg, first failed north/east (%.1f, %.1f) m | %d/%d physical over-under crossings, minimum headroom %.2f m"),
        Stances,TraverseSamples.Num(),Steepest,FirstFailed.X*.01,FirstFailed.Y*.01,Passages,PassageDecks.Num(),
        LeastHeadroom==DBL_MAX ? 0. : LeastHeadroom*.01);
    return !TraverseSamples.IsEmpty() && Stances==TraverseSamples.Num() && Passages==4 && PassageDecks.Num()==4;
}

void ASiltbreakArena::CaptureAuditView(ACameraActor* Camera,const FString& Directory,int32 ViewIndex,bool bAuditPassed)
{
    static const TCHAR* Keys[]={TEXT("overview"),TEXT("riverbank"),TEXT("upland"),TEXT("crossing"),TEXT("riverpilot"),TEXT("arch")};
    static const TCHAR* Files[]={TEXT("Siltbreak-Overview.png"),TEXT("Siltbreak-Riverbank.png"),TEXT("Siltbreak-Upland.png"),TEXT("Siltbreak-Crossing.png"),TEXT("Siltbreak-RiverPilot.png"),TEXT("Siltbreak-Arch.png")};
    static const float Fovs[]={66.f,74.f,74.f,74.f,74.f,73.f};
    if (ViewIndex==UE_ARRAY_COUNT(Keys))
    {
        FPlatformMisc::RequestExitWithStatus(false,bAuditPassed ? 0 : 1);
        return;
    }
    const FString Key(Keys[ViewIndex]);
    const FName EyeSite(*(FString(TEXT("Camera_"))+Key));
    const FName AimSite(*(FString(TEXT("Aim_"))+Key));
    if (!Sites.Contains(EyeSite) || !Sites.Contains(AimSite))
    {
        UE_LOG(LogTemp,Error,TEXT("Missing Redwater survey camera or aim point for %s"), *Key);
        CaptureAuditView(Camera,Directory,ViewIndex+1,false);
        return;
    }
    const FVector From=GetSite(EyeSite);
    const FVector To=GetSite(AimSite);
    Camera->SetActorLocationAndRotation(From,(To-From).Rotation());
    Camera->GetCameraComponent()->SetFieldOfView(Fovs[ViewIndex]);
    FTimerHandle ShotTimer;
    GetWorldTimerManager().SetTimer(ShotTimer,FTimerDelegate::CreateWeakLambda(this,[this,Camera,Directory,ViewIndex,bAuditPassed]
    {
        FScreenshotRequest::RequestScreenshot(Directory/Files[ViewIndex],false,false);
        FTimerHandle ChangeTimer;
        GetWorldTimerManager().SetTimer(ChangeTimer,FTimerDelegate::CreateWeakLambda(this,[this,Camera,Directory,ViewIndex,bAuditPassed]
        {
            CaptureAuditView(Camera,Directory,ViewIndex+1,bAuditPassed);
        }),1.5f,false);
    }),1.5f,false);
}
