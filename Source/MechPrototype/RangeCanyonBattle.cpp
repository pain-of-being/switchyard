#include "RangeCanyonBattle.h"
#include "RangeMechInventory.h"

#include "Audio.h"
#include "Components/PrimitiveComponent.h"
#include "Components/InputComponent.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioMixerPlatformNonRealtime.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/OutputDeviceRedirector.h"
#include "HAL/FileManager.h"
#include "RangeArena.h"
#include "TimerManager.h"
#include "RangeBattleCamera.h"
#include "RangeBattleSpectator.h"
#include "RangeCanyonPilot.h"
#include "RangeGameMode.h"
#include "RangeWalker.h"
#include "CanyonRoster2017.h"
#include "CanyonSkirmishStart.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpectatorPawn.h"
#include "GameFramework/SpectatorPawnMovement.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RangeBattleFreeFlyCheck.inl"

FString ARangeCanyonBattle::RecordingsDirectory()
{
    FString UserOverride;
    if (FParse::Value(FCommandLine::Get(), TEXT("USERDIR="), UserOverride) || GIsEditor)
        return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("CanyonWingmate/Matches"));
    return FPaths::Combine(FPlatformProcess::UserSettingsDir(), FApp::GetProjectName(), TEXT("Saved/CanyonWingmate/Matches"));
}

// Preserve a separate recording across map travel, aborted games and engine log rotation.
class FCanyonMatchLog final : public FOutputDevice
{
public:
    bool Open(int32 Seed)
    {
        const FString Directory = ARangeCanyonBattle::RecordingsDirectory();
        IFileManager::Get().MakeDirectory(*Directory, true);
        const FString Path = Directory / FString::Printf(TEXT("%s-%d-%s.log"),
            *FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S")), Seed, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
        File.Reset(IFileManager::Get().CreateFileWriter(*Path, FILEWRITE_AllowRead));
        if (!File)
        {
            UE_LOG(LogTemp, Error, TEXT("Could not open Canyon wingmate match recording %s"), *Path);
            return false;
        }
        GLog->AddOutputDevice(this);
        UE_LOG(LogTemp, Display, TEXT("CanyonBattle recording path | %s"), *FPaths::ConvertRelativePathToFull(Path));
        FString Build;
        if (!FFileHelper::LoadFileToString(Build, *(FPaths::ProjectDir() / TEXT("BuildInfo.txt"))))
            Build = TEXT("local");
        UE_LOG(LogTemp, Display, TEXT("CanyonBattle recording build | %s"), *Build.TrimStartAndEnd());
        return true;
    }
    void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
    {
        if (Category != LogTemp.GetCategoryName() || FCString::Strnicmp(Message, TEXT("Canyon"), 6) != 0)
            return;
        const FString Line = FString::Printf(TEXT("LogTemp: %s: %s\n"), ToString(Verbosity), Message);
        FTCHARToUTF8 Utf8(*Line);
        File->Serialize(const_cast<ANSICHAR*>(Utf8.Get()), Utf8.Length());
        if (FCString::Strncmp(Message, TEXT("CanyonBattle bookmark"), 20) == 0)
            File->Flush();
    }
    ~FCanyonMatchLog()
    {
        if (File && GLog)
        {
            GLog->FlushThreadedLogs();
            GLog->RemoveOutputDevice(this);
        }
    }
private:
    TUniquePtr<FArchive> File;
};

namespace
{
bool SkirmishDrops(UWorld& World, const ARangeArena& Arena, int32 TeamSize, int32 Seed,
    TArray<FVector>& Drops, TArray<double>& Headings)
{
    static constexpr const TCHAR* LanceNames[] = {TEXT("Alpha"), TEXT("Bravo"), TEXT("Charlie")};
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(SurveyDrop), true);
    const FCollisionObjectQueryParams Statics(ECC_WorldStatic);
    const double Bottom = Arena.GetSurveyBounds().Min.Z - 100.;
    for (int32 I = 0; I < 2 * TeamSize; ++I)
    {
        const int32 Seat = I % TeamSize;
        const int32 Lance = CanyonAI2017::SkirmishLanceForSeat(TeamSize, Seat, static_cast<uint64_t>(Seed));
        const FString Name = FString::Printf(TEXT("Drop_Skirmish_%s_%s_%d"),
            I < TeamSize ? TEXT("A") : TEXT("B"), LanceNames[Lance], Seat % 4 + 1);
        const FName Site(*Name);
        if (!Arena.HasSite(Site))
        {
            UE_LOG(LogTemp, Error, TEXT("CanyonBattle missing Skirmish marker %s"), *Name);
            return false;
        }
        const FVector Marker = Arena.GetSite(Site);
        const FVector End(Marker.X, Marker.Y, FMath::Min(Marker.Z - 10000., Bottom));
        FHitResult Ground;
        if (!World.LineTraceSingleByObjectType(Ground, Marker + FVector(0., 0., 500.), End, Statics, Query))
        {
            UE_LOG(LogTemp, Error, TEXT("CanyonBattle found no ground at Skirmish marker %s"), *Name);
            return false;
        }
        const double Yaw = Arena.GetSiteRotation(Site).Yaw;
        Drops.Emplace(Marker.X, Marker.Y, Ground.ImpactPoint.Z);
        Headings.Add(Yaw);
        UE_LOG(LogTemp, Display, TEXT("CanyonBattle Skirmish spawn | seat %d | %s | x %.3f y %.3f yaw %.4f | markerZ %.2f groundZ %.2f"),
            I, *Name, Marker.X, Marker.Y, Yaw, Marker.Z, Ground.ImpactPoint.Z);
    }
    return true;
}

int32 NamedBuild(const std::vector<CanyonAI2017::FCuratedBuild>& Roster, const char* Name)
{
    for (int32 I=0; I<static_cast<int32>(Roster.size()); ++I)
        if (Armory::SameId(Roster[I].Name,Name)) return I;
    return INDEX_NONE;
}
}

ARangeCanyonBattle::ARangeCanyonBattle()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
}
int32 ARangeCanyonBattle::TeamOf(const ARangeWalker* Pilot) const
{
    const int32 Index = Pilots.IndexOfByKey(Pilot);
    return Index == INDEX_NONE || !TeamSize ? INDEX_NONE : Index / TeamSize;
}
bool ARangeCanyonBattle::Opponents(const ARangeWalker* A, const ARangeWalker* B) const
{
    const int32 TA=TeamOf(A), TB=TeamOf(B);
    return TA>=0 && TB>=0 && TA!=TB;
}

bool ARangeCanyonBattle::StartMatch(const ARangeArena& Arena, const FString& Format, const FString& Options)
{
    if (!GetWorld()->GetMapName().Contains(TEXT("CanyonNetwork2017")) ||
        (Format!=TEXT("1v1") && Format!=TEXT("2v2") && Format!=TEXT("8v8") && Format!=TEXT("12v12"))) return false;
    TeamSize = Format==TEXT("1v1") ? 1 : Format==TEXT("2v2") ? 2 : Format==TEXT("12v12") ? 12 : 8;
    Seed = FMath::RandHelper(MAX_int32-1)+1;
    const FString SeedOption = UGameplayStatics::ParseOption(Options,TEXT("CanyonBattleSeed"));
    if (!SeedOption.IsEmpty()) Seed=FCString::Atoi(*SeedOption);
    FParse::Value(FCommandLine::Get(),TEXT("CanyonBattleSeed="),Seed);
    const bool bMenuDrop = UGameplayStatics::HasOption(Options,TEXT("Deploy")) && UGameplayStatics::HasOption(Options,TEXT("CanyonBattle"));
    const bool bFreeFly = UGameplayStatics::HasOption(Options,TEXT("CanyonBattleFreeFly")) ||
        (!bMenuDrop && FParse::Param(FCommandLine::Get(),TEXT("CanyonBattleFreeFly")));
    bSpectate = bFreeFly || (!bMenuDrop && FParse::Param(FCommandLine::Get(),TEXT("CanyonBattleSpectate")));
    const bool bUnified = UGameplayStatics::HasOption(Options, TEXT("CanyonMatchAI"));
    const bool bVictorWatch = UGameplayStatics::HasOption(Options, TEXT("CanyonVictorRidgeChoice"));
    if (bVictorWatch && (TeamSize != 2 || !bFreeFly))
    {
        UE_LOG(LogTemp, Error, TEXT("CanyonVictorRidgeChoice requires a free-flight 2v2"));
        return false;
    }
    TimeLimit = (bUnified || bFreeFly) ? 600. : (TeamSize<=2 ? 90. : 150.);
    FParse::Value(FCommandLine::Get(),TEXT("CanyonBattleSeconds="),TimeLimit);
    TimeLimit = FMath::Clamp(TimeLimit,5.,900.);
    FString WingmateTeam;
    const bool bWingmateRecording = bUnified || (TeamSize == 2 && (bVictorWatch || UGameplayStatics::HasOption(Options, TEXT("CanyonWingmateTeam")) ||
        UGameplayStatics::HasOption(Options, TEXT("CanyonWingmateRecord")) || FParse::Param(FCommandLine::Get(), TEXT("CanyonWingmateRecord")) ||
        FParse::Value(FCommandLine::Get(), TEXT("-CanyonWingmateTeam="), WingmateTeam)));
    if (bWingmateRecording)
    {
        MatchLog = MakeShared<FCanyonMatchLog>();
        if (!MatchLog->Open(Seed)) MatchLog.Reset();
    }
    bLogCombat = bWingmateRecording || FParse::Param(FCommandLine::Get(), TEXT("CanyonBattleEventLog"));
    if (bLogCombat) UE_LOG(LogTemp, Display, TEXT("CanyonBattle event recording | enabled 1"));
    bLogMovement=bWingmateRecording || FParse::Param(FCommandLine::Get(),TEXT("CanyonBattleMoveLog"));
    const bool bCaptureSweeps = FParse::Param(FCommandLine::Get(), TEXT("CanyonSweepLog"));
    TArray<FString> SweepSeats;
    if (bCaptureSweeps)
    {
        FParse::Value(FCommandLine::Get(), TEXT("CanyonSweepFrom="), SweepFrom);
        FParse::Value(FCommandLine::Get(), TEXT("CanyonSweepTo="), SweepTo);
        FString SeatList;
        FParse::Value(FCommandLine::Get(), TEXT("CanyonSweepSeats="), SeatList, false);
        SeatList.ParseIntoArray(SweepSeats, TEXT(","), true);
        UE_LOG(LogTemp, Display, TEXT("CanyonBattle sweep recording | from %.4f | to %.4f | seats %s"),
            SweepFrom, SweepTo, SweepSeats.IsEmpty() ? TEXT("all") : *SeatList);
    }
    auto Roster=CanyonAI2017::GetCurated2017Roster();
    MechBot::FRandom Draw(static_cast<uint32>(Seed));
    if (TeamSize==1)
    {
        for (int32 Side=0; Side<2; ++Side)
        {
            FString Fit = TEXT("TBR 2xcLPL 4xcERML");
            FParse::Value(FCommandLine::Get(), *FString::Printf(TEXT("CanyonDuelFit%d="), Side), Fit, false);
            BuildIndices.Add(NamedBuild(Roster, TCHAR_TO_UTF8(*Fit)));
        }
    }
    else if (TeamSize==2)
    {
        const int32 Victor=NamedBuild(Roster,"VTR-DS 2xPPC + Gauss"), Timber=NamedBuild(Roster,"TBR Gauss + 2xcERPPC");
        const int32 Cat=NamedBuild(Roster,"CTF-3D Gauss + 2xERPPC");
        if (bUnified || bVictorWatch) BuildIndices.Init(Victor, 4);
        else BuildIndices={Victor,Cat,Timber,Victor};
    }
    else for (int32 Side=0; Side<2; ++Side)
    {
        for (const int Id : CanyonAI2017::DrawBalancedCanyonTeam(Roster,static_cast<int>(Roster.size()),TeamSize,Draw))
            BuildIndices.Add(Id);
    }
    if (BuildIndices.Num() != 2 * TeamSize || BuildIndices.Contains(INDEX_NONE))
    {
        UE_LOG(LogTemp, Error, TEXT("CanyonBattle could not select %d builds (seed %d)"), 2 * TeamSize, Seed);
        return false;
    }
    TArray<FVector> Drops;
    TArray<double> Headings;
    double FirstX = 0.;
    const bool bExplicitDuel = TeamSize==1 && FParse::Value(FCommandLine::Get(), TEXT("DuelX0="), FirstX);
    if (bExplicitDuel)
    {
        for (int32 Side=0; Side<2; ++Side)
        {
            FVector Point;
            double Yaw = 0.;
            if (!FParse::Value(FCommandLine::Get(), *FString::Printf(TEXT("DuelX%d="), Side), Point.X) ||
                !FParse::Value(FCommandLine::Get(), *FString::Printf(TEXT("DuelY%d="), Side), Point.Y) ||
                !FParse::Value(FCommandLine::Get(), *FString::Printf(TEXT("DuelZ%d="), Side), Point.Z) ||
                !FParse::Value(FCommandLine::Get(), *FString::Printf(TEXT("DuelYaw%d="), Side), Yaw) ||
                !FMath::IsFinite(Point.X) || !FMath::IsFinite(Point.Y) || !FMath::IsFinite(Point.Z) ||
                !FMath::IsFinite(Yaw) || !Arena.GetSurveyBounds().IsInsideXY(Point))
                return false;
            FHitResult Ground;
            const double SourceZ = Point.Z;
            const FCollisionObjectQueryParams Statics(ECC_WorldStatic);
            if (!GetWorld()->LineTraceSingleByObjectType(Ground, Point+FVector(0,0,200.), Point-FVector(0,0,3000.), Statics) &&
                !GetWorld()->LineTraceSingleByObjectType(Ground, Point+FVector(0,0,10000.), Point-FVector(0,0,10000.), Statics))
                return false;
            Point.Z = Ground.ImpactPoint.Z;
            Drops.Add(Point);
            Headings.Add(Yaw);
            UE_LOG(LogTemp, Display, TEXT("DuelSpawn | seat %d | x %.3f y %.3f yaw %.4f | sourceZ %.2f nativeZ %.2f"),
                Side, Point.X, Point.Y, Yaw, SourceZ, Point.Z);
        }
    }
    else if (!SkirmishDrops(*GetWorld(), Arena, TeamSize, Seed, Drops, Headings)) return false;
    APlayerController* PC=GetWorld()->GetFirstPlayerController();
    ARangeWalker* Player=PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
    if (!Player)
    {
        UE_LOG(LogTemp,Error,TEXT("CanyonBattle player walker unavailable at match start"));
        return false;
    }
    const bool bOwnedDrop = (bUnified || TeamSize == 8) && !bSpectate;
    if (bOwnedDrop)
    {
        const auto Inventory = RangeMechInventory::Load();
        const auto& Bay = Inventory.Active();
        CanyonAI2017::FCuratedBuild Owned;
        Owned.Loadout = Bay.Fit;
        Owned.Name = Owned.Loadout.Chassis().Id;
        Owned.WeightClass = CanyonAI2017::WeightClassForTons(Owned.Loadout.Chassis().MaxTons);
        Owned.Groups = RangeMechInventory::LoadGroups(Bay.Id, Owned.Loadout);

        // Replace a slot of the player's weight class to keep the balanced team draw.
        for (int32 I = 0; I < TeamSize; ++I)
            if (Roster[BuildIndices[I]].WeightClass == Owned.WeightClass) { BuildIndices.Swap(0, I); break; }
        BuildIndices[0] = static_cast<int32>(Roster.size());
        Roster.push_back(std::move(Owned));
        UE_LOG(LogTemp, Display, TEXT("CanyonBattle player bay | id %d | chassis %s"), Bay.Id, *Bay.ChassisId.ToString());
    }
    if (bSpectate) PC->UnPossess();
    for (int32 I=0; I<BuildIndices.Num(); ++I)
    {
        const FVector Pos=Drops[I]+FVector(0,0,ARangeWalker::StandingHalfHeight()+35.);
        const FRotator Facing(0., Headings[I], 0.);
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        ARangeWalker* Mech=I==0 ? Player : GetWorld()->SpawnActor<ARangeWalker>(Pos,Facing,Params);
        if (!Mech) return false;
        if (!I) Mech->SetActorLocationAndRotation(Pos,Facing,false,nullptr,ETeleportType::TeleportPhysics);
        if (I || bSpectate) Mech->EnableBotPilot();
        const auto& Fit=Roster[BuildIndices[I]];
        if (!Mech->EquipBattleFit(Fit.Loadout, Fit.Groups, !(bOwnedDrop && I == 0)))
        {
            UE_LOG(LogTemp,Error,TEXT("CanyonBattle failed to equip seat %d with %s"),I,UTF8_TO_TCHAR(Fit.Name));
            return false;
        }
        // The reused human pawn may arrive in a different chassis. Anchor the fitted capsule's soles to this drop.
        Mech->SetActorLocation(Drops[I]+FVector(0,0,Mech->ActualHalfHeight()+12.),false,nullptr,ETeleportType::TeleportPhysics);
        Pilots.Add(Mech);
        if (bCaptureSweeps && (SweepSeats.IsEmpty() || SweepSeats.Contains(FString::FromInt(I))))
            Mech->SetSweepRecorder(this, I);
        WasGrounded.Add(true);
        PreviousSupportIntegral.Add(Mech->GetSupportedSubstepSeconds());
        PreviousThrustIntegral.Add(Mech->GetPoweredSubstepSeconds());
        SupportedSeconds.Add(0.);
        PoweredSeconds.Add(0.);
        UsedThrust.Add(false);
        UsedJetAssist.Add(false);
        LastGround.Add(Drops[I].Z);
        Mech->AddTickPrerequisiteActor(this);
        UE_LOG(LogTemp,Display,TEXT("CanyonBattle seat %d | team %d | class %d | %s | %s"),I,I/TeamSize,
            int32(Fit.WeightClass),UTF8_TO_TCHAR(Fit.Name),*Pos.ToCompactString());
    }
    TArray<FString> BuildNames;
    if (bFreeFly)
        for (const int32 Build : BuildIndices) BuildNames.Add(UTF8_TO_TCHAR(Roster[Build].Name));
    Brains=MakeShared<FCanyonLivePilots>();
    if (!Brains->Initialize(GetWorld(),Pilots,BuildIndices,std::move(Roster),TeamSize,Seed,TimeLimit,Options)) return false;
    if (MatchLog && PC)
    {
        EnableInput(PC);
        InputComponent->BindAction(TEXT("MarkExchange"), IE_Pressed, this, &ARangeCanyonBattle::BookmarkMoment).bConsumeInput = false;
    }
    Alive[0]=Alive[1]=TeamSize;
    if (bFreeFly)
    {
        const FVector Eye = Drops[0] + FVector(0.,0.,4000.);
        const FRotator Look(-15., (Drops[TeamSize] - Drops[0]).Rotation().Yaw, 0.);
        FreeCamera = GetWorld()->SpawnActor<ASpectatorPawn>(Eye,Look);
        if (!FreeCamera) return false;
        FreeCamera->SetActorEnableCollision(false);
        auto* Movement = CastChecked<USpectatorPawnMovement>(FreeCamera->GetMovementComponent());
        Movement->MaxSpeed = 3000.f;
        Movement->Acceleration = 48000.f;
        Movement->Deceleration = 64000.f;
        PC->Possess(FreeCamera);
        PC->SetControlRotation(Look);
        PC->SetViewTarget(FreeCamera);
        PC->SetInputMode(FInputModeGameOnly());
        PC->bShowMouseCursor = false;
        if (auto* Viewport = GetWorld()->GetGameViewport())
            Viewport->bDisableWorldRendering = false;
        UE_LOG(LogTemp,Display,TEXT("CanyonBattle free flight | %d AI seats | WASD move, mouse look, E/Q rise/fall, Shift boost, Esc hangar"), Pilots.Num());
        CheckCanyonFreeFly(*PC);
        Spectator = MakeShared<FRangeBattleSpectator>(*this, *FreeCamera, MoveTemp(BuildNames));
    }
    else if (bSpectate)
    {
        Camera=GetWorld()->SpawnActor<ARangeBattleCamera>();
        if (!Camera) return false;
        Camera->StartCoverage(Pilots,TeamSize);
        if (FParse::Value(FCommandLine::Get(),TEXT("CanyonBattleFrames="),AudioDirectory))
            if (auto* Mixer=FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(this))
            {
                PreviousBackgroundVolume=FApp::GetUnfocusedVolumeMultiplier();
                FApp::SetUnfocusedVolumeMultiplier(1.f);
                if (auto* Platform=Mixer->GetAudioMixerPlatform(); Platform && Platform->IsNonRealtime())
                    if (auto* AutoTick=IConsoleManager::Get().FindConsoleVariable(TEXT("au.nrt.RenderEveryTick")))
                    {
                        AudioAutoTick=AutoTick->GetInt();
                        AutoTick->SetWithCurrentPriority(0);
                    }
                Mixer->StartRecording(nullptr,TimeLimit+1.);
            }
    }
    UE_LOG(LogTemp,Display,TEXT("CanyonBattle started | %s | seed %d | seconds %.0f | spectator %d"),*Format,Seed,TimeLimit,int32(bSpectate));
    return true;
}

void ARangeCanyonBattle::RecordBlockingSweep(int32 Seat, const TCHAR* Phase, const FVector& Delta, const FHitResult& Hit) const
{
    const auto* Component = Hit.GetComponent();
    const auto* Walker = Cast<ARangeWalker>(Hit.GetActor());
    const int32 Blocker = Walker ? Pilots.IndexOfByKey(Walker) : INDEX_NONE;
    const TCHAR* Category = Walker ? TEXT("walker") : !Component ? TEXT("unknown") :
        Component->GetCollisionObjectType() == ECC_WorldStatic ? TEXT("world_static") : TEXT("other_component");
    const FString Path = Component ? Component->GetPathName(GetWorld()) : FString(TEXT("none"));
    UE_LOG(LogTemp, Display, TEXT("CanyonBattle blocked sweep | t %.4f | seat %d | phase %s | category %s | blocker %d | component %s | delta %.5f,%.5f,%.5f | normal %.5f,%.5f,%.5f | surface %.5f,%.5f,%.5f | fraction %.6f | penetrating %d"),
        Elapsed, Seat, Phase, Category, Blocker, *Path, Delta.X, Delta.Y, Delta.Z,
        Hit.Normal.X, Hit.Normal.Y, Hit.Normal.Z, Hit.ImpactNormal.X, Hit.ImpactNormal.Y, Hit.ImpactNormal.Z, Hit.Time, int32(Hit.bStartPenetrating));
}

void ARangeCanyonBattle::RecordEnemyDamage(const ARangeWalker& Shooter, float Amount)
{
    const int32 Team=TeamOf(&Shooter);
    if (!bFinished && Team>=0)
    {
        TeamDamage[Team]+=Amount;
        if (Brains) Brains->NoteEnemyDamage(Shooter, Amount);
    }
}

int8 ARangeCanyonBattle::RecordBoltLaunch(const ARangeWalker& Pilot, const Armory::FWeaponDefinition& Weapon,
    int32 Projectiles)
{
    const int32 Team = TeamOf(&Pilot);
    if (bFinished || Team < 0 || Projectiles <= 0) return -1;
    const int32 Family = Weapon.IsPPC() ? 0 : Weapon.Projectile.Charge > 0. ? 1 : Weapon.Projectile.Pellets > 1 ? 2 : 3;
    const int8 Cohort = static_cast<int8>(Family * 2 + (Pilot.GetSystems().bGrounded ? 0 : 1));
    BoltCounts[Team][Cohort].Launched += Projectiles;
    return Cohort;
}

void ARangeCanyonBattle::RecordBoltResolution(const ARangeWalker& Pilot, int8 Cohort, const FRangeContact& Hit,
    double TravelCm, float IntentDistanceCm)
{
    const int32 Team = TeamOf(&Pilot);
    if (bFinished || Team < 0 || Cohort < 0 || Cohort >= BoltCohorts) return;
    auto& Counts = BoltCounts[Team][Cohort];
    if (!Hit.Walker)
    {
        if (Hit.bWorld)
        {
            ++Counts.World;
            if (IntentDistanceCm > 0.f)
            {
                ++Counts.WorldWithIntent;
                if (TravelCm + 400. < IntentDistanceCm) ++Counts.NearWorld;
            }
        }
        else ++Counts.RangeMiss;
    }
    else if (Hit.bProtected || TeamOf(Hit.Walker) < 0) ++Counts.Protected;
    else if (Hit.Walker->GetDamageModel().IsMechDestroyed()) ++Counts.Wreck;
    else if (TeamOf(Hit.Walker) == Team) ++Counts.Friendly;
    else ++Counts.Enemy;
}

void ARangeCanyonBattle::RecordClearedBolt(const ARangeWalker& Pilot, int8 Cohort)
{
    const int32 Team = TeamOf(&Pilot);
    if (!bFinished && Team >= 0 && Cohort >= 0 && Cohort < BoltCohorts) ++BoltCounts[Team][Cohort].Cleared;
}

void ARangeCanyonBattle::RecordBeamTick(const ARangeWalker& Pilot, const Armory::FWeaponDefinition& Weapon,
    const FRangeContact& Hit, double Nominal)
{
    const int32 Team = TeamOf(&Pilot);
    if (bFinished || Team < 0 || Weapon.IsTAG() || Nominal <= 0.) return;
    int32 Family = 0;
    if (FCStringAnsi::Strstr(Weapon.Id, "Pulse")) Family = 1;
    else if (FCStringAnsi::Strstr(Weapon.Id, "ER")) Family = 2;
    else if (FCStringAnsi::Strstr(Weapon.Id, "Heavy")) Family = 3;
    auto& B = BeamTracking[Team][Family];
    B.Emitted += Nominal;
    if (!Hit.Walker)
    {
        if (Hit.bWorld) B.World += Nominal;
        else B.Miss += Nominal;
    }
    else if (Hit.bProtected || TeamOf(Hit.Walker) < 0) B.Protected += Nominal;
    else if (Hit.Walker->GetDamageModel().IsMechDestroyed()) B.Wreck += Nominal;
    else if (TeamOf(Hit.Walker) == Team) B.Friendly += Nominal;
    else B.Enemy += Nominal;
}

void ARangeCanyonBattle::LogAccuracy() const
{
    const TCHAR* Families[] = {TEXT("PPC"), TEXT("Gauss"), TEXT("Pellet"), TEXT("OtherBolt")};
    static_assert(UE_ARRAY_COUNT(Families) * 2 == BoltCohorts);
    for (int32 Team = 0; Team < 2; ++Team)
        for (int32 I = 0; I < BoltCohorts; ++I)
        {
            const auto& C = BoltCounts[Team][I];
            if (C.Launched == 0) continue;
            const int32 Outstanding = C.Launched - C.Enemy - C.Friendly - C.Wreck - C.Protected - C.World - C.RangeMiss - C.Cleared;
            UE_LOG(LogTemp, Display, TEXT("CanyonBattle bolt accuracy | team %d | family %s | airborne %d | launched %d | enemy %d | ")
                TEXT("friendly %d | wreck %d | protected %d | world %d | range_miss %d | cleared %d | outstanding %d | world_with_intent %d | near_world %d"),
                Team, Families[I / 2], I % 2, C.Launched, C.Enemy, C.Friendly, C.Wreck, C.Protected, C.World, C.RangeMiss, C.Cleared, Outstanding, C.WorldWithIntent, C.NearWorld);
        }
    const TCHAR* BeamNames[] = {TEXT("Laser"), TEXT("PulseLaser"), TEXT("ERLaser"), TEXT("HeavyLaser")};
    static_assert(UE_ARRAY_COUNT(BeamNames) == BeamFamilies);
    for (int32 Team = 0; Team < 2; ++Team)
        for (int32 I = 0; I < BeamFamilies; ++I)
        {
            const auto& B = BeamTracking[Team][I];
            if (B.Emitted <= 0.) continue;
            UE_LOG(LogTemp, Display, TEXT("CanyonBattle beam tracking | team %d | family %s | emitted %.4f | enemy %.4f | ")
                TEXT("world %.4f | friendly %.4f | wreck %.4f | protected %.4f | miss %.4f"),
                Team, BeamNames[I], B.Emitted, B.Enemy, B.World, B.Friendly, B.Wreck, B.Protected, B.Miss);
        }
}

void ARangeCanyonBattle::RecordLandedHit(const ARangeWalker& Shooter, const ARangeWalker& Victim, int32 Mount,
    const TCHAR* Weapon, const TCHAR* Region, float Armor, float Structure)
{
    if (!bLogCombat || bFinished) return;
    const int32 From = Pilots.IndexOfByKey(&Shooter);
    const int32 To = Pilots.IndexOfByKey(&Victim);
    if (From == INDEX_NONE || To == INDEX_NONE) return;
    UE_LOG(LogTemp, Display, TEXT("CanyonBattle hit | t %.4f | seat %d | victim %d | mount %d | %s | region %s | ")
        TEXT("armor %.4f | structure %.4f | friendly %d | killed %d"), Elapsed, From, To, Mount, Weapon, Region,
        Armor, Structure, int32(From / TeamSize == To / TeamSize), int32(Victim.GetDamageModel().IsMechDestroyed()));
}

void ARangeCanyonBattle::RecordRelease(const ARangeWalker& Pilot,const TCHAR* Weapon,int32 Count,int32 Mount)
{
    if (!Brains || bFinished || Count<=0) return;
    Releases+=Count;
    const int32 I=Pilots.IndexOfByKey(&Pilot);
    if (I==INDEX_NONE) return;
    if (bLogCombat)
        UE_LOG(LogTemp, Display, TEXT("CanyonBattle fire | t %.4f | seat %d | mount %d | %s | count %d | airborne %d | designated %d"),
            Elapsed, I, Mount, Weapon, Count, int32(!Pilot.GetSystems().bGrounded), Pilots.IndexOfByKey(Pilot.GetSelectedContact()));
    if (Pilot.GetSystems().bGrounded) return;
    const double Height=Pilot.GetActorLocation().Z-Pilot.ActualHalfHeight()-LastGround[I];
    if (Height<130.) return;
    AirReleases+=Count;
    UE_LOG(LogTemp,Display,TEXT("CanyonBattle airborne release | t %.2f | seat %d | height %.1f cm | %s | count %d | assisted %d | jet flight %d"),
        Elapsed,I,Height,Weapon,Count,int32(UsedJetAssist[I] || Brains->IsJetAssisted(&Pilot)),
        int32(UsedThrust[I] || Pilot.GetSystems().bJets));
}

void ARangeCanyonBattle::Tick(float Dt)
{
    Super::Tick(Dt);
    if (FreeCamera)
    {
        if (auto* PC = Cast<APlayerController>(FreeCamera->GetController()))
        {
            if (PC->WasInputKeyJustPressed(EKeys::Escape))
            {
                UGameplayStatics::OpenLevel(this,TEXT("/Game/LocalPlaytests/CanyonNetwork2017"),true,TEXT("Hangar"));
                return;
            }
            if (Spectator) Spectator->Tick(*PC, Dt);
            const bool bBoost = PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift);
            CastChecked<USpectatorPawnMovement>(FreeCamera->GetMovementComponent())->MaxSpeed = bBoost ? 12000.f : 3000.f;
        }
    }
    if (!Brains || bFinished) return;
    // When a human pilot drops in cold, power up every bot alongside them and hold the match clock until startup finishes.
    const ARangeWalker* Human = !bSpectate && !Pilots.IsEmpty() ? Pilots[0] : nullptr;
    const bool bHold = IsValid(Human) && Human->IsAwaitingColdStart();
    if (bHold || bHoldingForColdStart)
    {
        const ERangePower Power = bHold
            ? (Human->IsStartupMovementLocked() ? Human->GetSystems().Power : ERangePower::Starting)
            : ERangePower::Online;
        for (ARangeWalker* M : Pilots)
            if (IsValid(M) && M->IsBotPilot()) M->SyncBotStartup(bHold, Power);
        bHoldingForColdStart = bHold;
        if (bHold)
        {
            Alive[0] = Alive[1] = 0;
            for (int32 I = 0; I < Pilots.Num(); ++I)
                if (IsValid(Pilots[I]) && !Pilots[I]->GetDamageModel().IsMechDestroyed()) ++Alive[I / TeamSize];
            return;
        }
    }
    Elapsed+=Dt;
    // Unreal's offline mixer otherwise advances by the delta cached at device creation.
    if (AudioAutoTick>=0)
        if (auto* Mixer=FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(this))
        {
            Mixer->Update(true);
            static_cast<Audio::FMixerPlatformNonRealtime*>(Mixer->GetAudioMixerPlatform())->RenderAudio(Dt);
        }
    const bool Sample=bLogMovement && Elapsed>=NextMovementSample;
    if (Sample) NextMovementSample+=.25;
    Alive[0]=Alive[1]=0;
    for (int32 I=0; I<Pilots.Num(); ++I)
    {
        const auto& M=*Pilots[I];
        if (bLogMovement)
        {
            SupportedSeconds[I] += M.GetSystems().bGrounded ? Dt : 0.;
            PoweredSeconds[I] += M.GetSystems().bJets ? Dt : 0.;
        }
        if (Sample)
        {
            const FVector Pos=M.GetActorLocation();
            UE_LOG(LogTemp,Display,TEXT("CanyonMovement,%.3f,%d,%.1f,%.1f,%.1f,%.2f,%.3f,%.1f,%d,%d,%.1f,%.4f,%.4f,%.4f,%.4f,%.4f"),
                Elapsed,I,Pos.X,Pos.Y,Pos.Z,M.GetActorRotation().Yaw,M.GetThrottle(),M.GetSpeed(),
                int32(M.GetSystems().bGrounded),int32(!M.GetDamageModel().IsMechDestroyed()),
                M.GetSystems().VerticalSpeed, M.GetSystems().Fuel, SupportedSeconds[I], PoweredSeconds[I],
                M.GetSupportedSubstepSeconds() - PreviousSupportIntegral[I],
                M.GetPoweredSubstepSeconds() - PreviousThrustIntegral[I]);
            PreviousSupportIntegral[I] = M.GetSupportedSubstepSeconds();
            PreviousThrustIntegral[I] = M.GetPoweredSubstepSeconds();
            SupportedSeconds[I] = PoweredSeconds[I] = 0.;
        }
        if (!M.GetDamageModel().IsMechDestroyed()) ++Alive[I/TeamSize];
        const bool Landed=M.GetSystems().bGrounded;
        if (Landed)
        {
            LastGround[I]=M.GetActorLocation().Z-M.ActualHalfHeight();
            if (TeamSize==2 && !WasGrounded[I] && UsedThrust[I])
                UE_LOG(LogTemp,Display,TEXT("CanyonBattle landing | t %.2f | seat %d"),Elapsed,I);
            UsedThrust[I]=false;
            UsedJetAssist[I]=false;
        }
        else if (M.GetSystems().bJets)
        {
            UsedThrust[I]=true;
            UsedJetAssist[I]=UsedJetAssist[I] || Brains->IsJetAssisted(&M);
        }
        if (TeamSize==2 && WasGrounded[I] && !Landed && M.GetSystems().bJets)
            UE_LOG(LogTemp,Display,TEXT("CanyonBattle takeoff | t %.2f | seat %d"),Elapsed,I);
        WasGrounded[I]=Landed;
    }
    if (Alive[0] && Alive[1] && Elapsed<TimeLimit) { Brains->Tick(Dt); return; }
    bFinished=true;
    for (auto* M:Pilots) if (M->IsBotPilot()) M->ApplyBotCommand({});
    const double Margin=Alive[0]!=Alive[1] ? Alive[0]-Alive[1] :
        FMath::Abs(TeamDamage[0]-TeamDamage[1])>15. ? TeamDamage[0]-TeamDamage[1] : 0.;
    Result=Margin==0. ? TEXT("Draw") : Margin>0. ? TEXT("Team A wins") : TEXT("Team B wins");
    UE_LOG(LogTemp,Display,TEXT("CanyonBattle complete | %s | seed %d | alive %d:%d | t %.2f | releases %d | airborne %d"),
        *Result,Seed,Alive[0],Alive[1],Elapsed,Releases,AirReleases);
    Brains->FinishWingmateTrace(Margin == 0. ? -1 : Margin > 0. ? 0 : 1, TEXT("finish"), Elapsed);
    LogAccuracy();
    UE_LOG(LogTemp,Display,TEXT("CanyonBattle enemy damage | A %.1f | B %.1f"),TeamDamage[0],TeamDamage[1]);
    for (int32 I=0; I<Pilots.Num(); ++I)
    {
        const auto Jets=Brains->GetJetStats(I);
        UE_LOG(LogTemp,Display,TEXT("CanyonBattle jets | seat %d | policy %d | assisted %d | search %d"),
            I,Jets.PolicyBurns,Jets.AssistBurns,Jets.SearchPeeks);
    }
    if (!AudioDirectory.IsEmpty())
    {
        if (auto* Mixer=FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(this))
        {
            float Channels=0.f, SampleRate=0.f;
            const auto& Audio=Mixer->StopRecording(nullptr,Channels,SampleRate);
            if (Audio.Num() && Channels>=1.f && SampleRate>0.f)
            {
                TArray<int16> Samples;
                Samples.Reserve(Audio.Num());
                for (float S:Audio) Samples.Add(static_cast<int16>(FMath::Clamp(S,-1.f,1.f)*32767.f));
                TArray<uint8> Wave;
                SerializeWaveFile(Wave,reinterpret_cast<const uint8*>(Samples.GetData()),Samples.Num()*sizeof(int16),
                    static_cast<int32>(Channels),static_cast<int32>(SampleRate));
                FFileHelper::SaveArrayToFile(Wave,*(AudioDirectory/TEXT("battle.wav")));
            }
        }
    }
    RestoreAudioSettings();
    MatchLog.Reset();
    if (Camera) Camera->FinishCoverage();
    if (FParse::Param(FCommandLine::Get(),TEXT("CanyonBattleExit")))
        FPlatformMisc::RequestExit(false);
    else if (!bSpectate)
    {
        FTimerHandle ReturnTimer;
        GetWorldTimerManager().SetTimer(ReturnTimer, FTimerDelegate::CreateWeakLambda(this,[this]()
        {
            UGameplayStatics::OpenLevel(this,TEXT("/Game/LocalPlaytests/CanyonNetwork2017"),true,TEXT("Hangar"));
        }), 6.f, false);
    }
}

void ARangeCanyonBattle::BookmarkMoment()
{
    if (!MatchLog || bFinished) return;
    const int32 Subject = Spectator ? Spectator->GetSelectedSeat() : bSpectate ? INDEX_NONE : 1;
    UE_LOG(LogTemp, Display, TEXT("CanyonBattle bookmark | t %.3f | seat %d"), Elapsed, Subject);
    if (GEngine)
        GEngine->AddOnScreenDebugMessage(INDEX_NONE, 2.f, FColor::White,
            FString::Printf(TEXT("Match bookmarked at %.1f s"), Elapsed));
}

void ARangeCanyonBattle::RestoreAudioSettings()
{
    if (PreviousBackgroundVolume>=0.f)
        FApp::SetUnfocusedVolumeMultiplier(PreviousBackgroundVolume);
    if (AudioAutoTick>=0)
        if (auto* AutoTick=IConsoleManager::Get().FindConsoleVariable(TEXT("au.nrt.RenderEveryTick")))
            AutoTick->SetWithCurrentPriority(AudioAutoTick);
    PreviousBackgroundVolume=-1.f;
    AudioAutoTick=-1;
}

void ARangeCanyonBattle::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    RestoreAudioSettings();
    if (MatchLog)
    {
        if (Brains) Brains->FinishWingmateTrace(-2, TEXT("shutdown"), Elapsed);
        UE_LOG(LogTemp, Display, TEXT("CanyonBattle recording interrupted | t %.2f"), Elapsed);
        MatchLog.Reset();
    }
    Super::EndPlay(EndPlayReason);
}
