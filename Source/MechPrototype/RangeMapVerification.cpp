#include "RangeGameMode.h"
#include "RangeMaps.h"
#include "RangeArena.h"
#include "RangeWalker.h"
#include "Camera/CameraActor.h"
#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/HUD.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "UnrealClient.h"

// Standalone verification using the same pawn, map and collision queries as the playable drop.
void ARangeGameMode::VerifySurveyDrop()
{
    auto* PC = GetWorld()->GetFirstPlayerController();
    auto* Pilot = PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
    const bool bNativeMap = Arena && Arena->ActorHasTag(TEXT("Native2017Ground"));
    if (!Pilot || !Arena || (!bNativeMap && !Arena->HasSite(TEXT("BridgeGround"))))
    {
        UE_LOG(LogTemp, Error, TEXT("Map drop FAILED: missing pawn or imported survey"));
        FPlatformMisc::RequestExitWithStatus(false, 1);
        return;
    }
    const bool bClassic = Arena->HasSite(TEXT("ClassicSpanDeck"));
    const FString Drop = UGameplayStatics::ParseOption(OptionsString, TEXT("Drop"));
    const FName StartSite = Drop.IsEmpty() ? FName(TEXT("TrainingStart")) : FName(*(TEXT("Drop_") + Drop));
    const FName Landing(*(TEXT("Landing_") + StartSite.ToString()));
    const FVector Start = Arena->GetSite(Arena->HasSite(Landing) ? Landing : StartSite);
    const FVector Position = Pilot->GetActorLocation();
    const double HeadingError = FMath::Abs(FMath::FindDeltaAngleDegrees(
        Pilot->GetActorRotation().Yaw, Arena->GetSiteRotation(StartSite).Yaw));
    bool bGood = Arena->HasSite(StartSite) && FVector::Dist2D(Position, Start) < 20. && HeadingError < .5 && Pilot->GetSystems().bGrounded;
    UE_LOG(LogTemp, Display, TEXT("Map drop | grounded %d | heading %.2f | offset %.2f cm"), Pilot->GetSystems().bGrounded,
        Pilot->GetActorRotation().Yaw, FVector::Dist2D(Position, Start));
    const auto TraceFloor = [this](FVector At, FHitResult& Hit)
    {
        return GetWorld()->LineTraceSingleByObjectType(Hit, At + FVector(0,0,500), At - FVector(0,0,700),
            FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(MapSurvey), true));
    };
    bGood &= Hostiles.Num() == 8;
    for (int32 Index = 0; Index < Hostiles.Num(); ++Index)
    {
        const FName Site(*FString::Printf(TEXT("TrainingTarget%d"), Index+1));
        const auto* Mech = Hostiles[Index];
        const FVector At = Arena->GetSite(Site);
        FHitResult Ground;
        const bool bContact = TraceFloor(At, Ground) && Mech && FVector::Dist2D(Mech->GetActorLocation(), At) < 50.
            && FMath::Abs(Mech->GetActorLocation().Z - ARangeWalker::StandingHalfHeight() - Ground.ImpactPoint.Z) < 100.
            && (!bClassic || Index!=5 || (Ground.GetActor() && Ground.GetActor()->ActorHasTag(TEXT("CanyonGround"))));
        UE_LOG(LogTemp, Display, TEXT("Map drop | %s | supported %d | surface %s"), *Site.ToString(), bContact, *GetNameSafe(Ground.GetActor()));
        bGood &= bContact;
    }
    if (bNativeMap)
    {
        // The imported worlds have their own crossings and topography. Exercise the real
        // deployment, roster and input here; the native map survey checks each source surface.
        UWorld* World = GetWorld();
        const FName Map = World->GetOutermost()->GetFName();
        const bool bInHangar = RangeMaps::Installed().Contains(Map);
        if (Arena->ActorHasTag(TEXT("Native2017_ForestColony2017")))
        {
            // These two walkable points share XY at the original southeast river culvert.
            const bool bWetBed = Arena->IsFootInWater(FVector(-6900., 51200., 554.58));
            const bool bDryDeck = !Arena->IsFootInWater(FVector(-6900., 51200., 2550.76));
            UE_LOG(LogTemp, Display, TEXT("Forest Colony crossing | riverbed wet %d | deck dry %d"), bWetBed, bDryDeck);
            bGood &= bWetBed && bDryDeck;
            if (FParse::Param(FCommandLine::Get(), TEXT("VerifyTeamLandings")))
            {
                int32 Total = 0, Clear = 0;
                TInlineComponentArray<UStaticMeshComponent*> Parts(Arena);
                for (auto* Part : Parts)
                {
                    if (Part->GetFName() != TEXT("Bedrock")) continue;
                    for (FName Site : Part->GetAllSocketNames())
                    {
                        if (!Site.ToString().StartsWith(TEXT("Drop_"))) continue;
                        ++Total;
                        const FVector At = MechSpawn(Site);
                        const bool bClear = !World->EncroachingBlockingGeometry(Pilot, At, Arena->GetSiteRotation(Site));
                        if (bClear) ++Clear;
                        else UE_LOG(LogTemp, Warning, TEXT("Forest Colony | occupied landing %s at %s"), *Site.ToString(), *At.ToString());
                    }
                }
                UE_LOG(LogTemp, Display, TEXT("Forest Colony | clear team landings %d/%d"), Clear, Total);
                bGood &= Clear == 152 && Total == 152;
            }
        }
        FString Photos;
        if (!FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Photos))
            Photos = FPaths::ProjectSavedDir() / TEXT("MapProof2017") / FPackageName::GetShortName(Map);
        Photos = FPaths::ConvertRelativePathToFull(Photos);
        IFileManager::Get().MakeDirectory(*Photos, true);
        FScreenshotRequest::RequestScreenshot(Photos / TEXT("PilotDrop.png"), false, false);
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::NumPadZero, IE_Pressed, 1.f));
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::NumPadZero, IE_Released, 0.f));
        FTimerHandle Drive;
        World->GetTimerManager().SetTimer(Drive, [World, PC, Pilot, Position, bGood, bInHangar, Photos]
        {
            const double Metres = FVector::Dist2D(Pilot->GetActorLocation(), Position) * .01;
            const bool bPassed = bGood && bInHangar && Metres > 5. && Pilot->GetSystems().bGrounded;
            UE_LOG(LogTemp, Display, TEXT("Native map drop %s | hangar %d | %.2f m driven"),
                bPassed ? TEXT("PASSED") : TEXT("FAILED"), bInHangar, Metres);
            // Optional capture from a measured landmark, in Unreal centimetres and degrees.
            FString EyeText, ViewText;
            FVector Eye;
            FRotator View;
            if (FParse::Value(FCommandLine::Get(), TEXT("SurveyEye="), EyeText, false) && Eye.InitFromString(EyeText) &&
                FParse::Value(FCommandLine::Get(), TEXT("SurveyView="), ViewText, false) && View.InitFromString(ViewText))
            {
                if (auto* Camera = World->SpawnActor<ACameraActor>(Eye, View)) PC->SetViewTarget(Camera);
                if (auto* HUD = PC->GetHUD()) HUD->bShowHUD = false;
                FTimerHandle Shot;
                World->GetTimerManager().SetTimer(Shot, [Photos]
                {
                    FScreenshotRequest::RequestScreenshot(Photos / TEXT("SurveyView.png"), false, false);
                }, 3.f, false);
            }
            FTimerHandle Exit;
            World->GetTimerManager().SetTimer(Exit, [bPassed]
            {
                FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
            }, 4.5f, false);
        }, 2.f, false);
        return;
    }
    FHitResult Deck, Under;
    const FVector Upper = Arena->GetSite(bClassic ? TEXT("ClassicSpanDeck") : TEXT("TrainingTarget6"));
    const FVector Lower = Arena->GetSite(bClassic ? TEXT("ClassicSpanGround") : TEXT("BridgeGround"));
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(BridgeSurvey), true);
    const FCollisionObjectQueryParams Statics(ECC_WorldStatic);
    // Measure the terrain independently of the overlapping rock collision.
    bool bHeightfield = false;
    for (TActorIterator<AActor> It(GetWorld()); It && !bHeightfield; ++It)
    {
        if (!It->ActorHasTag(TEXT("CanyonGround"))) continue;
        TInlineComponentArray<UPrimitiveComponent*> Pieces(*It);
        for (auto* Piece : Pieces)
        {
            if (Piece->GetCollisionEnabled() != ECollisionEnabled::NoCollision
                && Piece->LineTraceComponent(Under, Lower+FVector(0,0,200), Lower-FVector(0,0,200), Query))
            {
                bHeightfield = true;
                break;
            }
        }
    }
    const bool bDeck = TraceFloor(Upper, Deck) && Deck.GetActor() && Deck.GetActor()->ActorHasTag(TEXT("CanyonScenery"));
    const double GroundError = FMath::Abs(Under.ImpactPoint.Z - Lower.Z);
    const double Separation = (Deck.ImpactPoint.Z - Under.ImpactPoint.Z)*.01;
    const bool bBridge = bHeightfield && bDeck && GroundError < 60. && Separation > 34.
        && (!bClassic || FMath::Abs(Deck.ImpactPoint.Z - Upper.Z) < 50.);
    UE_LOG(LogTemp, Display, TEXT("Map drop | bridge deck %s (%d), terrain %s (%d), height error %.1f cm, separation %.2f m | %d"),
        *GetNameSafe(Deck.GetActor()), bDeck, *GetNameSafe(Under.GetActor()), bHeightfield, GroundError, Separation, bBridge);
    bGood &= bBridge;
    const FVector Mid = bClassic ? Lower : Lower + FVector(2450.05,-1463.88,-580.);
    FHitResult MidFloor, Underside, Obstruction;
    bool bPassage = false;
    if (TraceFloor(Mid, MidFloor))
    {
        const FVector Floor = MidFloor.ImpactPoint;
        const FVector Center = Floor + FVector(0,0,ARangeWalker::StandingHalfHeight()+220.);
        const FVector Across = bClassic ? FVector(2900.,0,0) : FVector(0,2900.,0);
        const auto* Capsule = Cast<UCapsuleComponent>(Pilot->GetRootComponent());
        bPassage = MidFloor.GetActor() && MidFloor.GetActor()->ActorHasTag(TEXT("CanyonGround"))
            && GetWorld()->LineTraceSingleByObjectType(Underside, Floor+FVector(0,0,50), Floor+FVector(0,0,4900), Statics, Query)
            && Underside.GetActor() && Underside.GetActor()->ActorHasTag(TEXT("CanyonScenery"))
            && (!bClassic || FMath::Abs(Underside.ImpactPoint.Z - Arena->GetSite(TEXT("ClassicSpanUnderside")).Z) < 50.)
            && Underside.ImpactPoint.Z - Floor.Z > 3000. && Capsule
            && !GetWorld()->SweepSingleByObjectType(Obstruction, Center-Across, Center+Across, FQuat::Identity,
                Statics, Capsule->GetCollisionShape(), Query);
    }
    UE_LOG(LogTemp, Display, TEXT("Map drop | 58 m cross-canyon capsule sweep | midspan clearance %.2f m | obstruction %s | %d"),
        (Underside.ImpactPoint.Z-MidFloor.ImpactPoint.Z)*.01, *GetNameSafe(Obstruction.GetActor()), bPassage);
    bGood &= bPassage;
    if (bClassic)
    {
        const TArray<FName> Locations = RangeMaps::Installed();
        const bool bSelectable = Locations.Contains(RangeMaps::DefaultPackage()) && !Locations.Contains(RangeMaps::ControlCourse());
        UE_LOG(LogTemp, Display, TEXT("Map drop | 2017 available in hangar, control course hidden | %d"), bSelectable);
        const bool bRetired = !FPackageName::DoesPackageExist(TEXT("/Game/Switchyard/Maps/CanyonNetwork"));
        UE_LOG(LogTemp, Display, TEXT("Map drop | retired training Canyon absent from installed packages | %d"), bRetired);
        bGood &= bSelectable && bRetired;
        int32 Supported = 0;
        for (const TCHAR* Mode : {TEXT("Assault"),TEXT("Conquest"),TEXT("Domination"),TEXT("Incursion"),TEXT("Skirmish"),TEXT("Scouting")})
            for (const TCHAR Team : {TCHAR('A'),TCHAR('B')})
                for (const TCHAR* Lance : {TEXT("Alpha"),TEXT("Bravo"),TEXT("Charlie")})
                {
                    if (FCString::Strcmp(Mode,TEXT("Scouting"))==0 && FCString::Strcmp(Lance,TEXT("Alpha"))!=0) continue;
                    for (int32 Slot=1; Slot<=4; ++Slot)
                    {
                        const FName Site(*FString::Printf(TEXT("Drop_%s_%c_%s_%d"),Mode,Team,Lance,Slot));
                        FHitResult Hit;
                        const FVector Feet = MechSpawn(Site) - FVector(0,0,ARangeWalker::StandingHalfHeight());
                        if (Arena->HasSite(Site) && FVector::DistSquared2D(Feet,Arena->GetSite(Site)) < 1.
                            && TraceFloor(Feet,Hit) && FMath::Abs(Feet.Z-Hit.ImpactPoint.Z) < 5.) ++Supported;
                        else UE_LOG(LogTemp, Warning, TEXT("Map drop | unsupported team spawn %s"), *Site.ToString());
                    }
                }
        UE_LOG(LogTemp, Display, TEXT("Map drop | 2017 team spawns supported %d/128"), Supported);
        bGood &= Supported==128;
    }
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / (bClassic ? TEXT("ClassicCanyon2017") : TEXT("RetailCanyonPort")));
    FScreenshotRequest::RequestScreenshot(Folder / TEXT("TestingGrounds.png"), false, false);
    PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::NumPadZero, IE_Pressed, 1.f));
    PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::NumPadZero, IE_Released, 0.f));
    FTimerHandle DriveTimer;
    GetWorldTimerManager().SetTimer(DriveTimer, [this, PC, Pilot, Position, bGood, Folder]
    {
        const double Distance = FVector::Dist2D(Pilot->GetActorLocation(), Position) * .01;
        const bool bPassed = bGood && Distance > 5. && Pilot->GetSystems().bGrounded;
        UE_LOG(LogTemp, Display, TEXT("Map drop %s | %.1f m driven, %d targets"), bPassed ? TEXT("PASSED") : TEXT("FAILED"), Distance, Hostiles.Num());
        const bool bBridgeView = Arena->HasSite(TEXT("ClassicSpanDeck")) && FParse::Param(FCommandLine::Get(), TEXT("SurveyBridgeView"));
        const FVector Focus = bBridgeView ? Arena->GetSite(TEXT("ClassicSpanDeck")) - FVector(0,0,1100.) : Arena->GetSite(TEXT("Theta"));
        const FVector Eye = Focus + (bBridgeView ? FVector(9500.,2500.,-1900.) : FVector(-70500.,-57000.,49500.));
        auto* Camera = GetWorld()->SpawnActor<ACameraActor>(Eye, (Focus-Eye).Rotation());
        if (Camera) PC->SetViewTarget(Camera);
        if (auto* HUD = PC->GetHUD()) HUD->bShowHUD = false;
        FTimerHandle FrameTimer;
        GetWorldTimerManager().SetTimer(FrameTimer, [this, Folder, bPassed, bBridgeView]
        {
            FScreenshotRequest::RequestScreenshot(Folder / (bBridgeView ? TEXT("WesternBridge.png") : TEXT("Overlook.png")), false, false);
            FTimerHandle EndTimer;
            GetWorldTimerManager().SetTimer(EndTimer, [bPassed]{ FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1); }, 1.5f, false);
        }, 1.5f, false);
    }, 2.f, false);
}
