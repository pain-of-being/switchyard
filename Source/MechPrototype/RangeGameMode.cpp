#include "RangeGameMode.h"
#include "RangeDuelGameMode.h"
#include "RangeDuelGameState.h"
#include "RangeDuelDrill.h"
#include "RangeHangarSmoke.h"
#include "RangePilotCloudSmoke.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RangeArena.h"
#include "RangeBotController.h"
#include "RangeCanyonBenchmark.h"
#include "RangeCanyonBattle.h"
#include "RangeCataphractTarget.h"
#include "RangeHUD.h"
#include "RangeWalker.h"
#include "RangeDragonSlayer.h"
#include "SiltbreakArena.h"
#include "TimberWolfMeshComponent.h"
#include "TimerManager.h"

ARangeGameMode::ARangeGameMode()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    PrimaryActorTick.TickGroup = TG_PostPhysics;
    DefaultPawnClass = ARangeWalker::StaticClass();
    HUDClass = ARangeHUD::StaticClass();
}

void ARangeGameMode::QueueBoltFlight(ARangeWalker* Shooter, float Seconds)
{
    BoltShooters.Emplace(Shooter, Seconds);
}

TConstArrayView<ARangeWalker*> ARangeGameMode::GetHostilesFor(const ARangeWalker& Viewer) const
{
    if (!CanyonBattle) return Hostiles;
    const int32 Team = CanyonBattle->TeamOf(&Viewer);
    if (Team == INDEX_NONE) return {};
    const TConstArrayView<ARangeWalker*> Pilots = CanyonBattle->GetPilots();
    const int32 TeamSize = Pilots.Num() / 2;
    return Pilots.Slice((1 - Team) * TeamSize, TeamSize);
}

bool ARangeGameMode::HasAlliedSpot(const ARangeWalker& Viewer, const ARangeWalker& Target) const
{
    // Only a wingman's own live return can originate a spot. Two pilots cannot relay a lost contact back to one another.
    const auto Reports = [&](const ARangeWalker* Ally)
    {
        return IsValid(Ally) && Ally != &Viewer && Ally->GetSelectedContact() == &Target &&
            Ally->CanUseSensors() && Ally->HasPersonalSensorContact(*this, Target);
    };
    if (const auto* Board = GetGameState<ARangeDuelGameState>())
    {
        if (!Board->IsTeamMatch() || Board->AreAllies(&Viewer, &Target)) return false;
        for (const auto* Ally : Hostiles)
            if (Board->AreAllies(&Viewer, Ally) && Reports(Ally)) return true;
        return false;
    }
    if (CanyonBattle)
    {
        if (!CanyonBattle->Opponents(&Viewer, &Target)) return false;
        for (const auto* Ally : CanyonBattle->GetPilots())
            if (CanyonBattle->Opponents(Ally, &Target) && Reports(Ally)) return true;
        return false;
    }
    if (Hostiles.Contains(&Viewer))
    {
        if (Hostiles.Contains(&Target)) return false;
        for (const auto* Ally : Hostiles) if (Reports(Ally)) return true;
        return false;
    }
    if (!Hostiles.Contains(&Target)) return false;
    const auto* Pilot = GetWorld()->GetFirstPlayerController();
    return Reports(RangeFriendly) || (Pilot && Reports(Cast<ARangeWalker>(Pilot->GetPawn())));
}

void ARangeGameMode::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    // A bot can fire before the player's movement tick. Resolve both sides' finite flight after the poses exist.
    for (const auto& Flight : BoltShooters)
    {
        if (auto* Walker = Flight.Key.Get())
        {
            Walker->UpdateBolts(*this, Flight.Value);
            Walker->UpdateWeaponVisuals(Flight.Value);
        }
    }
    BoltShooters.Reset();
}

void ARangeGameMode::EnsureArena()
{
    if (Arena) return;
    if (TActorIterator<ARangeArena> It(GetWorld()); It) { Arena=*It; return; }
    Arena=GetWorld()->SpawnActor<ARangeArena>();
}

FVector ARangeGameMode::MechSpawn(FName Site) const
{
    FVector Floor = Arena->GetSite(Site);
    if (const auto* Redwater = Cast<ASiltbreakArena>(Arena)) return Redwater->GroundedDeployment(Floor);
    if (Arena->HasSite(TEXT("TrainingStart")))
    {
        FHitResult Hit;
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(SurveyDrop), true);
        const bool bNativeGround = Arena->ActorHasTag(TEXT("Native2017Ground"));
        if (bNativeGround)
        {
            // A few original team markers share a tree trunk with the larger movement capsule.
            const FName Landing(*(TEXT("Landing_") + Site.ToString()));
            if (Arena->HasSite(Landing)) Floor = Arena->GetSite(Landing);
        }
        FVector TraceEnd = Floor - FVector(0,0,10000.);
        // Some imported dropship markers sit over 100 m above the landing.
        if (bNativeGround)
            TraceEnd.Z = FMath::Min(TraceEnd.Z, Arena->GetSurveyBounds().Min.Z - 100.);
        const FCollisionObjectQueryParams Statics(ECC_WorldStatic);
        if (GetWorld()->LineTraceSingleByObjectType(Hit, Floor + FVector(0,0,500.), TraceEnd, Statics, Query))
        {
            Floor.Z = Hit.ImpactPoint.Z;
            if (bNativeGround)
            {
                // SpawnActor tests overlaps. A center trace or even a tangent sweep can leave the
                // uphill edge of the capsule inside the triangle mesh's contact margin.
                const float Radius = MechChassis::MovementCapsuleRadius;
                const float Half = ARangeWalker::StandingHalfHeight();
                const FCollisionShape Shape = FCollisionShape::MakeCapsule(Radius, Half);
                const FVector Center = Floor + FVector::UpVector * (Half + 1.);
                FCollisionResponseParams TerrainOnly(ECR_Ignore);
                TerrainOnly.CollisionResponse.SetResponse(ECC_WorldStatic, ECR_Block);
                const auto Encroaches = [&](double Lift)
                {
                    return GetWorld()->OverlapBlockingTestByChannel(Center + FVector::UpVector * Lift,
                        FQuat::Identity, ECC_Pawn, Shape, FCollisionQueryParams::DefaultQueryParam, TerrainOnly);
                };
                if (Encroaches(0.) && !Encroaches(Radius))
                {
                    double Low = 0., High = Radius;
                    while (High - Low > 1.)
                    {
                        const double Mid = (Low + High) * .5;
                        if (Encroaches(Mid)) Low = Mid;
                        else High = Mid;
                    }
                    Floor.Z += High;
                }
            }
        }
    }
    return Floor + FVector(0,0,ARangeWalker::StandingHalfHeight()+1.);
}

void ARangeGameMode::StartPlay()
{
    EnsureArena();
    FString BattleFormat = UGameplayStatics::ParseOption(OptionsString, TEXT("CanyonBattle"));
    if (BattleFormat.IsEmpty() && !UGameplayStatics::HasOption(OptionsString,TEXT("Hangar"))) FParse::Value(FCommandLine::Get(), TEXT("CanyonBattle="), BattleFormat);
    if (GetNetMode() == NM_Standalone && !BattleFormat.IsEmpty())
    {
        Super::StartPlay();
        CanyonBattle = GetWorld()->SpawnActor<ARangeCanyonBattle>();
        if (!CanyonBattle || !CanyonBattle->StartMatch(*Arena, BattleFormat, OptionsString))
        {
            UE_LOG(LogTemp, Error, TEXT("CanyonBattle could not start format %s"), *BattleFormat);
            if (FParse::Param(FCommandLine::Get(), TEXT("CanyonBattleSpectate")) || FParse::Param(FCommandLine::Get(),TEXT("CanyonBattleExit")))
                FPlatformMisc::RequestExitWithStatus(false, 1);
            else
                GetWorldTimerManager().SetTimerForNextTick([this]()
                {
                    UGameplayStatics::OpenLevel(this,TEXT("/Game/LocalPlaytests/CanyonNetwork2017"),true,TEXT("Hangar"));
                });
            return;
        }
        for (auto* Pilot : CanyonBattle->GetPilots())
            if (CanyonBattle->TeamOf(Pilot) == 1) Hostiles.Add(Pilot);
        return;
    }
    bRangeBot = FParse::Param(FCommandLine::Get(), TEXT("RangeBot"));
    // A partial install without donor hit data must keep the hittable cabin target.
    const TCHAR* CabinSkinPath = FCString::Strcmp(DragonSlayer::TimberExterior(), DragonSlayer::NativeTimberSkin()) == 0
        ? DragonSlayer::NativeTimberSkin() : TEXT("/Game/LocalPlaytests/TimberWolfCockpit/SK_TimberWolfRangeTarget");
    USkeletalMesh* TargetSkin = Arena->HasSite(TEXT("ClassicSpanDeck")) && FPackageName::DoesPackageExist(CabinSkinPath)
        ? LoadObject<USkeletalMesh>(nullptr, CabinSkinPath) : nullptr;
    auto SpawnTarget = [this, TargetSkin](FName Site, FRotator Facing)
    {
        auto* Target = GetWorld()->SpawnActor<ARangeWalker>(MechSpawn(Site), Facing);
        Hostiles.Add(Target);
        if (!Target) return;
        if (TargetSkin) Target->GetChassisMesh()->SetSkinnedAssetAndUpdate(TargetSkin);
        if (bRangeBot && Target == GetFlankTarget()) StartRangeBot(*Target);
        else Target->ConfigureTarget();
    };
    if (Arena->HasSite(TEXT("TrainingStart")))
    {
        for (int32 Index = 1; ; ++Index)
        {
            const FName Site(*FString::Printf(TEXT("TrainingTarget%d"), Index));
            if (!Arena->HasSite(Site)) break;
            SpawnTarget(Site, Arena->GetSiteRotation(Site));
        }
    }
    else
    {
        SpawnTarget(TEXT("TargetNear"), FRotator(0,180,0));
        SpawnTarget(TEXT("Flank"), FRotator(0,145,0));
        RangeFriendly = GetWorld()->SpawnActor<ARangeWalker>(MechSpawn(TEXT("Friendly")), FRotator(0,35,0));
    }
    FString Label;
    if (FFileHelper::LoadFileToString(Label, *(FPaths::ProjectDir() / TEXT("BuildInfo.txt"))))
    {
        BuildLabel = Label.TrimStartAndEnd();
    }
    else if (GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectVersion"), Label, GGameIni))
    {
        BuildLabel = Label + TEXT(" local");
    }
    Super::StartPlay();
    const bool bAtlasStudy = FParse::Param(FCommandLine::Get(), TEXT("AtlasStudy"));
    if ((bAtlasStudy || FParse::Param(FCommandLine::Get(), TEXT("CataphractStudy"))) && GetNetMode() == NM_Standalone)
    {
        if (auto* Study = ARangeCataphractTarget::SpawnInCanyon(*Arena, bAtlasStudy))
            Hostiles.Insert(Study, 0);
        else
        {
            UE_LOG(LogTemp, Error, TEXT("The %s trial could not start on this map with the installed study assets."),
                bAtlasStudy ? TEXT("Atlas") : TEXT("Cataphract"));
            FPlatformMisc::RequestExitWithStatus(false, 1);
            return;
        }
    }
    if (StartCanyonDuelSignInDrill(GetWorld())) return;
    if (StartPilotCloudSmokeFromCommandLine()) return;
    StartHangarSmokeFromCommandLine();
    OrderWeaponTraces(GetWorld()->GetFirstPlayerController());
    UE_LOG(LogTemp, Display, TEXT("Switchyard range started | %s"), *BuildLabel);
    if (FParse::Param(FCommandLine::Get(), TEXT("CanyonBenchmark")))
    {
        if (!GetWorld()->SpawnActor<ARangeCanyonBenchmark>())
        {
            UE_LOG(LogTemp, Error, TEXT("Could not start the Canyon benchmark camera."));
            FPlatformMisc::RequestExitWithStatus(false, 1);
        }
        return;
    }
    const bool bVerifyDrop = FParse::Param(FCommandLine::Get(), TEXT("VerifySurveyDrop"));
    FString SiltbreakAuditDirectory;
    if (bVerifyDrop)
    {
        FTimerHandle SurveyTimer;
        GetWorldTimerManager().SetTimer(SurveyTimer, this, &ARangeGameMode::VerifySurveyDrop, 4.f, false);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeWeaponShowcase")) || FParse::Param(FCommandLine::Get(), TEXT("RangeSmoke")) || FParse::Param(FCommandLine::Get(), TEXT("RangeCanyonSmoke")) ||
        FParse::Param(FCommandLine::Get(), TEXT("RangeImpactDemo")) || FParse::Param(FCommandLine::Get(), TEXT("RangeSightSmoke")) ||
        FParse::Param(FCommandLine::Get(), TEXT("RangeParitySmoke")) || FParse::Param(FCommandLine::Get(), TEXT("RangeLaserPreview")) ||
        FParse::Param(FCommandLine::Get(), TEXT("RangeDrivePreview")) || FParse::Param(FCommandLine::Get(), TEXT("RangeMechLabSmoke")) ||
        FParse::Param(FCommandLine::Get(), TEXT("RangeScaleSmoke")) || FParse::Param(FCommandLine::Get(), TEXT("RangeMechLabReload")))
    {
        FTimerHandle StartupTimer;
        GetWorldTimerManager().SetTimer(StartupTimer, this, &ARangeGameMode::RunSmokeCheck, 1.f, false);
    }
    else if (!bVerifyDrop && !FParse::Value(FCommandLine::Get(), TEXT("SiltbreakAudit="), SiltbreakAuditDirectory) &&
        (UGameplayStatics::HasOption(OptionsString, TEXT("Hangar")) ||
         (!UGameplayStatics::HasOption(OptionsString, TEXT("Deploy")) && !FParse::Param(FCommandLine::Get(), TEXT("SkipHangar")))))
    {
        // The local viewport and its input stack are ready on the first game tick.
        GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
        {
            const auto* PC = GetWorld()->GetFirstPlayerController();
            if (auto* Pilot = PC && PC->IsLocalController() ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr)
                Pilot->OpenHangarHome();
        }));
    }
}

void ARangeGameMode::StartRangeBot(ARangeWalker& Walker)
{
    Walker.EnableBotPilot();
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Bot = GetWorld()->SpawnActor<ARangeBotController>(Walker.GetActorLocation(), Walker.GetActorRotation(), Params);
    if (!Bot) return;
    FString SkillName;
    const MechBot::FSkill Skill = ARangeBotController::SkillFromCommandLine(&SkillName);
    int32 Seed = 1;
    FParse::Value(FCommandLine::Get(), TEXT("RangeBotSeed="), Seed);
    Bot->SetSkill(Skill, static_cast<uint64>(FMath::Max(Seed, 1)));
    Bot->Possess(&Walker);
    UE_LOG(LogTemp, Display, TEXT("Range bot piloting the flank Timber Wolf | tactics %s | aim Elite | seed %d"), *SkillName, Seed);
}

void ARangeGameMode::RestartPlayer(AController* NewPlayer)
{
    EnsureArena();
    FName Site(TEXT("PilotStart"));
    if (Arena->HasSite(TEXT("TrainingStart")))
    {
        Site = TEXT("TrainingStart");
        const FString Requested = UGameplayStatics::ParseOption(OptionsString, TEXT("Drop"));
        if (!Requested.IsEmpty())
        {
            const FName Drop(*FString::Printf(TEXT("Drop_%s"), *Requested));
            if (Arena->HasSite(Drop)) Site = Drop;
            else UE_LOG(LogTemp, Warning, TEXT("Unknown drop %s, using TrainingStart"), *Requested);
        }
    }
    const FTransform Spawn(Arena->GetSiteRotation(Site), MechSpawn(Site));
    RestartPlayerAtTransform(NewPlayer, Spawn);
    UE_LOG(LogTemp, Display, TEXT("Switchyard deployment | %s | %s | yaw %.2f"), *Site.ToString(),
        *Spawn.GetLocation().ToCompactString(), Spawn.Rotator().Yaw);
    OrderWeaponTraces(NewPlayer);
}

void ARangeGameMode::OrderWeaponTraces(AController* Controller) const
{
    // Weapon traces and the HUD must see the same pose, including the moving shoulders.
    if (APawn* Pilot = Controller ? Controller->GetPawn() : nullptr)
    {
        for (auto* Other : Hostiles)
            if (Other && Other != Pilot) Pilot->AddTickPrerequisiteActor(Other);
        if (RangeFriendly) Pilot->AddTickPrerequisiteActor(RangeFriendly);
    }
}

bool ARangeGameMode::CycleTargetDistance()
{
    auto* RangeTarget = GetRangeTarget();
    if (CanyonBattle || !RangeTarget || !Arena->HasSite(TEXT("TargetFar"))) return false;
    const FVector Position=MechSpawn(bLongLane ? TEXT("TargetNear") : TEXT("TargetFar"));
    if (!RangeTarget->TeleportTo(Position, FRotator(0., 180., 0.))) return false;
    bLongLane = !bLongLane;
    return true;
}

FRangeContact ARangeGameMode::TraceRange(const FVector& Start, const FVector& End, const ARangeWalker* Shooter,
    ARangeWalker* AdditionalTarget) const
{
    return TraceSurfaces(Start, End, Shooter, AdditionalTarget, FVector2D(-1., -1.));
}

FRangeContact ARangeGameMode::TraceBolt(const FVector& Start, const FVector& End, const ARangeWalker* Shooter, FVector2D FrameRange) const
{
    return TraceSurfaces(Start, End, Shooter, nullptr, FrameRange);
}

FRangeContact ARangeGameMode::TraceSurfaces(const FVector& Start, const FVector& End, const ARangeWalker* Shooter,
    ARangeWalker* AdditionalTarget, FVector2D FrameRange) const
{
    if (const auto* Duel = Cast<ARangeDuelGameMode>(this)) return Duel->QueryDuel(Start, End, Shooter, FrameRange);
    FRangeContact Contact;
    Contact.Point = End;
    FHitResult Cover;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RangeCover), true, Shooter);
    Contact.bWorld = GetWorld()->LineTraceSingleByChannel(Cover, Start, End, ECC_Visibility, Query);
    if (Contact.bWorld)
    {
        Contact.Point = Cover.ImpactPoint;
        Contact.Normal = Cover.ImpactNormal;
        Contact.Surface = Cover.GetComponent();
    }

    FTimberWolfSurfaceHit Body;
    double Nearest = Contact.bWorld ? Cover.Time : 2.;
    auto TraceWalker = [&](ARangeWalker* Candidate)
    {
        if (!Candidate || Candidate == Shooter || !Candidate->IntersectBody(Start, End, Body, FrameRange) || Body.Fraction >= Nearest) return;
        Nearest = Body.Fraction;
        Contact.Walker = Candidate;
        Contact.Region = Body.Region;
        Contact.Facing = Body.Facing;
        Contact.Point = Body.Point;
        Contact.Normal = Body.Normal;
        Contact.Bone = Body.Bone;
        Contact.Surface = Body.Surface ? Body.Surface : Candidate->GetChassisMesh();
        Contact.bProtected = Candidate == GetRangeFriendly();
        Contact.bWorld = false;
    };
    if (CanyonBattle)
    {
        for (auto* Candidate : CanyonBattle->GetPilots()) TraceWalker(Candidate);
    }
    else for (auto* Candidate : Hostiles) TraceWalker(Candidate);
    TraceWalker(GetRangeFriendly());
    if (const APlayerController* PC = bRangeBot ? GetWorld()->GetFirstPlayerController() : nullptr)
    {
        auto* Pilot = Cast<ARangeWalker>(PC->GetPawn());
        if (Pilot != AdditionalTarget) TraceWalker(Pilot);
    }
    TraceWalker(AdditionalTarget);
    if (Contact.Walker && Contact.Facing == MechChassis::EArmorFacing::Undirected)
        Contact.Facing = Contact.Walker->GetImpactFacing(End - Start);
    return Contact;
}

FRangeContact ARangeGameMode::TraceBeam(const FVector& Muzzle, const FVector& SightAxis, double Reach,
    const FRangeContact& Sight, const ARangeWalker* Shooter) const
{
    const FVector ToSurface = Sight.Point - Muzzle;
    if (!Sight.HasSurface() || FVector::DotProduct(ToSurface, SightAxis) <= 0. || ToSurface.SizeSquared() > FMath::Square(Reach))
        return TraceRange(Muzzle, Muzzle + Sight.DirectionFrom(Muzzle, SightAxis) * Reach, Shooter);

    // Converge on the known surface. A different plate or nearer cover may intercept this barrel.
    auto Impact = TraceRange(Muzzle, Sight.Point, Shooter);
    if (!Impact.HasSurface())
    {
        // The optical hit is the closed endpoint of this segment. Physics can omit a triangle
        // touched exactly at its endpoint, especially on thin or steeply angled surfaces.
        Impact = Sight;
        if (Impact.Walker && !Impact.Walker->GetNativeHull() && !IsA<ARangeDuelGameMode>())
            Impact.Facing = Impact.Walker->GetImpactFacing(ToSurface);
        if (FVector::DotProduct(Impact.Normal, ToSurface) > 0.) Impact.Normal *= -1.;
    }
    return Impact;
}
