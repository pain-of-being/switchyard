#include "RangeDuelGameMode.h"
#include "RangeDuelWalker.h"
#include "RangeDuelGameState.h"
#include "RangeDuelAdmission.h"
#include "RangeDuelController.h"
#include "RangeArena.h"
#include "TimberWolfMeshComponent.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

ARangeDuelGameMode::ARangeDuelGameMode()
{
    DefaultPawnClass = ARangeDuelWalker::StaticClass();
    GameStateClass = ARangeDuelGameState::StaticClass();
    PlayerControllerClass = ARangeDuelController::StaticClass();
    bPauseable = false;
}

void ARangeDuelGameMode::StartPlay()
{
    EnsureArena();
    AGameModeBase::StartPlay();
    SimTime = GetWorld()->GetTimeSeconds();
    if (auto* Board = GetGameState<ARangeDuelGameState>())
    {
        int32 Seconds;
        if (FParse::Value(FCommandLine::Get(), TEXT("DuelRoundSeconds="), Seconds)) Board->SetRoundLength(Seconds);
    }
    if (auto* Board = GetGameState<ARangeDuelGameState>(); Board && UsesTeams())
    {
        Board->BeginTeams();
        UE_LOG(LogTemp,Display,TEXT("Canyon duel teams | 2v2 | four seats on two teams"));
    }
    // Drill only: client-less pilots for the paired lethal trade fixture (-DuelTradeFixture=AB|BA).
    if (!ARangeDuelWalker::TradeFixtureOrder().IsEmpty())
    {
        if (!bSpawnsReady) ChooseSpawns();
        for (auto* Pilot : ARangeDuelWalker::SpawnTradeFixture(*GetWorld(),Spawns[0],Spawns[1])) Hostiles.Add(Pilot);
    }
    UE_LOG(LogTemp,Display,TEXT("Canyon duel host ready | 60 Hz | rewind 150 ms"));
}
void ARangeDuelGameMode::PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& Id, FString& Error)
{
    Super::PreLogin(Options,Address,Id,Error);
    if (!Error.IsEmpty()) return;
    if (UGameplayStatics::HasOption(Options,TEXT("SpectatorOnly")))
    { Error = UsesTeams() ? TEXT("This Canyon session seats four pilots.") : TEXT("This Canyon session seats two pilots."); return; }
    int32 Seats = 0;
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
        if (const auto* PC = It->Get(); PC && PC->GetNetConnection()) ++Seats;
    if (Seats >= (UsesTeams() ? ARangeDuelGameState::TeamSeats : 2))
    { Error = UsesTeams() ? TEXT("All four Canyon team seats are occupied.") : TEXT("Both Canyon duel seats are occupied."); return; }
    const bool Local = Address == TEXT("127.0.0.1") || Address.StartsWith(TEXT("127.0.0.1:")) ||
        Address == TEXT("::1") || Address.StartsWith(TEXT("[::1]:"));
    if (Local && FParse::Param(FCommandLine::Get(),TEXT("DuelLoopbackTest"))) return;
    if (!RangeDuelAdmission::Accept(Options,Address,Error) && Error.IsEmpty()) Error = TEXT("A new playtest ticket is required.");
}
void ARangeDuelGameMode::RestartPlayer(AController* Controller)
{
    const auto* PC = Cast<APlayerController>(Controller);
    if (!PC || PC->GetLocalPlayer() || PC->GetPawn()) return;
    EnsureArena();
    Hostiles.RemoveAll([](const ARangeWalker* Pawn){ return !IsValid(Pawn); });
    if (UsesTeams())
    {
        // A pilot keeps its seat, and so its team and spawn, for as long as it stays connected.
        auto* Board = GetGameState<ARangeDuelGameState>();
        const int32 Seat = Board ? Board->TakeSeat(Controller->PlayerState) : INDEX_NONE;
        if (Seat == INDEX_NONE) return;
        if (!bSpawnsReady) ChooseSpawns();
        const int32 Team = ARangeDuelGameState::TeamOfSeat(Seat);
        const FVector Enemy = (SeatSpawns[1-Team] + SeatSpawns[3-Team]) * .5;
        RestartPlayerAtTransform(Controller,FTransform(FRotator(0.,(Enemy-SeatSpawns[Seat]).Rotation().Yaw,0.),SeatSpawns[Seat]));
        if (auto* Pawn = Cast<ARangeDuelWalker>(Controller->GetPawn()))
        {
            Pawn->ServerSecondSeat = Team == 1;
            Hostiles.Add(Pawn);
            UE_LOG(LogTemp,Display,TEXT("Canyon duel seat %d occupied | team %d"),Seat+1,Team+1);
        }
        return;
    }
    bool Second = false;
    for (const auto* Pawn : Hostiles)
        if (const auto* Other = Cast<ARangeDuelWalker>(Pawn); Other && !Other->ServerSecondSeat) Second = true;
    if (!bSpawnsReady) ChooseSpawns();
    const FVector A = Spawns[0], B = Spawns[1];
    const FRotator Facing(0., (Second ? A-B : B-A).Rotation().Yaw, 0.);
    RestartPlayerAtTransform(Controller,FTransform(Facing,Second ? B : A));
    if (auto* Pawn = Cast<ARangeDuelWalker>(Controller->GetPawn()))
    {
        Pawn->ServerSecondSeat = Second;
        Hostiles.Add(Pawn);
        UE_LOG(LogTemp,Display,TEXT("Canyon duel seat %d occupied"),Second ? 2 : 1);
    }
}
FString ARangeDuelGameMode::InitNewPlayer(APlayerController* PC,const FUniqueNetIdRepl& Id,const FString& Options,const FString& Portal)
{
    FString Error = Super::InitNewPlayer(PC,Id,Options,Portal);
    FString Sub, Callsign;
    if (Error.IsEmpty() && PC && RangeDuelAdmission::VerifiedPilot(Options,Sub,Callsign))
    {
        if (PilotIds.FindKey(Sub)) return TEXT("This pilot already occupies a duel seat.");
        PilotIds.Add(PC,Sub);
        Callsigns.Add(PC,Callsign);
        ChangeName(PC,Callsign,false);
    }
    return Error;
}
void ARangeDuelGameMode::ChangeName(AController* Controller, const FString& NewName, bool NameChange)
{
    const auto* Verified = Callsigns.Find(Cast<APlayerController>(Controller));
    Super::ChangeName(Controller,Verified ? *Verified : NewName,NameChange);
}
void ARangeDuelGameMode::ReportSeats(const AController* Leaving) const
{
    int32 Count = 0;
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
        if (const auto* Pilot = It->Get(); Pilot && Pilot != Leaving && Pilot->GetNetConnection()) ++Count;
    UE_LOG(LogTemp,Display,TEXT("Duel players | %d"),Count);
}
void ARangeDuelGameMode::PostLogin(APlayerController* NewPlayer)
{
    Super::PostLogin(NewPlayer);
    ReportSeats();
}
void ARangeDuelGameMode::ChooseSpawns()
{
    const FName First = Arena->HasSite(TEXT("TrainingStart")) ? FName(TEXT("TrainingStart")) : FName(TEXT("PilotStart"));
    Spawns[0] = MechSpawn(First);
    Spawns[1] = MechSpawn(Arena->HasSite(TEXT("TrainingTarget1")) ? FName(TEXT("TrainingTarget1")) : FName(TEXT("TargetNear")));
    bSpawnsReady = true;
    const double Half = ARangeWalker::StandingHalfHeight();
    const FVector Eye(0.,0.,MechChassis::CockpitEye.Z - Half);
    const FCollisionQueryParams Queries(SCENE_QUERY_STAT(CanyonDuelDrop),true);
    const FCollisionObjectQueryParams Terrain(ECC_WorldStatic);
    // A stock Inner Sphere LRM needs more than 180 m between its muzzle and first armor.
    const bool bArmedLRMTrial = FParse::Param(FCommandLine::Get(),TEXT("DuelLoopbackTest")) &&
        FParse::Param(FCommandLine::Get(),TEXT("DuelArmedLRMLane"));
    constexpr double DuelDistances[] = {22000.,16500.,12000.,7500.};
    constexpr double ArmedLRMDistances[] = {32000.,28000.,25000.,22000.};
    const auto& Distances = bArmedLRMTrial ? ArmedLRMDistances : DuelDistances;
    const int32 Bearings = bArmedLRMTrial ? 64 : 16;
    double Best = TNumericLimits<double>::Max();
    for (double Distance : Distances)
        for (int32 I=0; I<Bearings; ++I)
        {
            const double Yaw = Arena->GetSiteRotation(First).Yaw + I*(360./Bearings);
            const auto Point = Spawns[0]+FRotator(0.,Yaw,0.).Vector()*Distance;
            FHitResult Floor, Block;
            if (!GetWorld()->LineTraceSingleByObjectType(Floor,Point+FVector::UpVector*8500.,Point-FVector::UpVector*18000.,Terrain,Queries) ||
                Floor.ImpactNormal.Z < .80) continue;
            const FVector Candidate = Floor.ImpactPoint+FVector::UpVector*(Half+4.);
            // The eyes sit above the arm mounts. A ridge can give both pilots a sightline
            // while hiding every barrel, so also require clearance at the lower gun height.
            if (GetWorld()->LineTraceSingleByObjectType(Block,Spawns[0]+Eye,Candidate+Eye,Terrain,Queries) ||
                GetWorld()->LineTraceSingleByObjectType(Block,Spawns[0],Candidate,Terrain,Queries)) continue;
            const double Grade = FMath::Abs(Candidate.Z-Spawns[0].Z)/Distance;
            const double Score = 4.*Grade + (Distances[0]-Distance)/55000. + (1.-Floor.ImpactNormal.Z);
            if (Score >= Best) continue;
            Best = Score;
            Spawns[1] = Candidate;
        }
    UE_LOG(LogTemp,Display,TEXT("Canyon duel lane | %.1f m | height change %.1f m"),FVector::Dist(Spawns[0],Spawns[1])*.01,(Spawns[1].Z-Spawns[0].Z)*.01);
    if (UsesTeams()) ChooseTeamSpawns();
}
void ARangeDuelGameMode::ChooseTeamSpawns()
{
    // Each lead holds its end of the duel lane; its wingman stands on open ground beside it, across the lane, with
    // its own sightline to the other end, so all four mechs start apart and in the fight.
    const double Half = ARangeWalker::StandingHalfHeight();
    const FVector Eye(0.,0.,MechChassis::CockpitEye.Z - Half);
    const FCollisionQueryParams Queries(SCENE_QUERY_STAT(CanyonTeamDrop),true);
    const FCollisionObjectQueryParams Terrain(ECC_WorldStatic);
    const FCollisionShape Body = FCollisionShape::MakeCapsule(MechChassis::MovementCapsuleRadius,Half);
    constexpr double Wanted = 3200.;
    for (int32 Team = 0; Team < 2; ++Team)
    {
        const FVector Lead = Spawns[Team], Other = Spawns[1-Team];
        const FVector Lane = (Other-Lead).GetSafeNormal2D();
        const FVector Across = FVector::CrossProduct(FVector::UpVector,Lane).GetSafeNormal();
        SeatSpawns[Team] = Lead;
        SeatSpawns[Team+2] = Lead + Across*Wanted;
        double Best = TNumericLimits<double>::Max();
        bool Clear = false;
        for (const double Side : {1.,-1.})
            for (const double Apart : {3200.,2600.,4000.,2000.,4800.})
                for (const double Back : {0.,-1200.,1200.})
                {
                    const FVector Point = Lead + Across*(Side*Apart) + Lane*Back;
                    FHitResult Floor, Block;
                    if (!GetWorld()->LineTraceSingleByObjectType(Floor,Point+FVector::UpVector*8500.,Point-FVector::UpVector*18000.,Terrain,Queries) ||
                        Floor.ImpactNormal.Z < .80) continue;
                    const FVector Candidate = Floor.ImpactPoint+FVector::UpVector*(Half+4.);
                    const double Grade = FMath::Abs(Candidate.Z-Lead.Z)/FVector::Dist2D(Candidate,Lead);
                    if (Grade > .35 || GetWorld()->OverlapAnyTestByObjectType(Candidate+FVector::UpVector*60.,FQuat::Identity,Terrain,Body,Queries) ||
                        GetWorld()->LineTraceSingleByObjectType(Block,Lead+Eye,Candidate+Eye,Terrain,Queries)) continue;
                    const bool Sight = !GetWorld()->LineTraceSingleByObjectType(Block,Candidate+Eye,Other+Eye,Terrain,Queries) &&
                        !GetWorld()->LineTraceSingleByObjectType(Block,Candidate,Other,Terrain,Queries);
                    const double Score = (Sight ? 0. : 10.) + 4.*Grade + FMath::Abs(Apart-Wanted)/4000. + FMath::Abs(Back)/6000. + (1.-Floor.ImpactNormal.Z);
                    if (Score >= Best) continue;
                    Best = Score;
                    Clear = Sight;
                    SeatSpawns[Team+2] = Candidate;
                }
        UE_LOG(LogTemp,Display,TEXT("Canyon duel team %d spawns | wingman %.1f m from lead | height change %.1f m | sightline=%d found=%d"),
            Team+1,FVector::Dist(Lead,SeatSpawns[Team+2])*.01,(SeatSpawns[Team+2].Z-Lead.Z)*.01,int(Clear),int(Best < TNumericLimits<double>::Max()));
    }
}
void ARangeDuelGameMode::Logout(AController* Exiting)
{
    if (Exiting) Hostiles.Remove(Cast<ARangeWalker>(Exiting->GetPawn()));
    if (auto* Board = GetGameState<ARangeDuelGameState>(); Board && Exiting && Exiting->PlayerState)
    {
        // A departure voids the undecided round; the next opponent starts a fresh pairing.
        Board->Depart(Exiting->PlayerState);
        RestartAt = DecideAt = -1.;
    }
    PilotIds.Remove(Cast<APlayerController>(Exiting));
    Callsigns.Remove(Cast<APlayerController>(Exiting));
    ReportSeats(Exiting);
    Super::Logout(Exiting);
}
void ARangeDuelGameMode::Tick(float Dt)
{
    AGameModeBase::Tick(Dt);
    Remainder += FMath::Min(double(Dt),.25);
    // Discard elapsed wall time beyond this hitch budget. No player can supply simulation time.
    if (Dt > .25f) SimTime = GetWorld()->GetTimeSeconds() - Remainder;
    while (Remainder + 1.e-9 >= Step)
    {
        SimTime += Step;
        Remainder -= Step;
        TArray<ARangeDuelWalker*,TInlineAllocator<2>> Walkers;
        const auto Gather = [this,&Walkers]()
        {
            Walkers.Reset();
            for (auto* Candidate : Hostiles)
                if (auto* Pawn = Cast<ARangeDuelWalker>(Candidate); IsValid(Pawn)) Walkers.Add(Pawn);
        };
        Gather();
        // A new pairing opens before anyone moves or fires, so nothing left from the last one can reach the arrival.
        if (OpenPairing(Walkers)) Gather();
        if (const auto* Board = GetGameState<ARangeDuelGameState>(); Board && Board->IsPaired() && Board->HasRoundDecision())
        {
            if (!Board->IsMatchFinished()) UpdateRound(Walkers);
            continue;
        }
        ARangeDuelWalker::TradeFixtureBeforeStep(SimTime);
        for (auto* Pawn : Walkers) Pawn->SimulateServerStep(SimTime);
        for (auto* Pawn : Walkers) Pawn->SaveServerPose(SimTime);
        // Two-phase fire: every pilot alive at the tick's start fires its accepted samples, then their contacts land.
        bFirePhase = true;
        for (auto* Pawn : Walkers) Pawn->FireServerStep(*this,SimTime);
        bFirePhase = false;
        LandDeferredContacts();
        // Each projectile uses time at arrival, irrespective of the firing pilot's current view.
        SetTraceTime(SimTime-Step,SimTime);
        for (auto* Pawn : Walkers) Pawn->ResolveFlight(*this,SimTime);
        BoltShooters.Reset();
        SetTraceTime(-1.,-1.);
        for (auto* Pawn : Walkers) Pawn->Publish();
        UpdateRound(Walkers);
        ARangeDuelWalker::TradeFixtureAfterStep(*this);
    }
}
bool ARangeDuelGameMode::OpenPairing(TArrayView<ARangeDuelWalker*> Walkers)
{
    auto* Board = GetGameState<ARangeDuelGameState>();
    if (Board && Walkers.Num() == (UsesTeams() ? ARangeDuelGameState::TeamSeats : 2) && Board->StartRematchIfReady())
    {
        RestartAt = DecideAt = -1.;
        Respawn(Walkers);
        return true;
    }
    if (Board && UsesTeams())
    {
        // The fourth pilot completes the lineup: a fresh match, with fresh mechs for the three who were waiting.
        if (Walkers.Num() != ARangeDuelGameState::TeamSeats || !Board->MusterTeams()) return false;
        const bool Counting = RestartAt >= 0.;
        RestartAt = DecideAt = -1.;
        ARangeDuelWalker* Newest = Walkers[0];
        for (auto* Pawn : Walkers) if (Pawn->GetGameTimeSinceCreation() < Newest->GetGameTimeSinceCreation()) Newest = Pawn;
        TArray<ARangeDuelWalker*,TInlineAllocator<4>> Waiting;
        int32 Wounded = 0;
        for (auto* Pawn : Walkers)
            if (Pawn != Newest) { Waiting.Add(Pawn); Wounded += IsDamaged(*Pawn) ? 1 : 0; }
        UE_LOG(LogTemp,Display,TEXT("Duel match %d opens fresh | countdown cleared=%d | wounded=%d | %s"),
            Board->GetPairing(),int(Counting),Wounded,*Board->Summary());
        Respawn(Waiting);
        return true;
    }
    if (!Board || Walkers.Num() != 2) return false;
    const int32 First = Walkers[0]->ServerSecondSeat ? 1 : 0;
    if (!Board->Pair(Walkers[First]->GetPlayerState(), Walkers[1-First]->GetPlayerState())) return false;
    // A new pairing opens whole: no countdown, wreck, wounds, heat or shots carry over. The newcomer has just
    // spawned; the pilot who was already here gets a fresh mech, which also retires anything it had in flight.
    const bool Counting = RestartAt >= 0.;
    RestartAt = DecideAt = -1.;
    ARangeDuelWalker* Earlier = Walkers[0]->GetGameTimeSinceCreation() > Walkers[1]->GetGameTimeSinceCreation() ? Walkers[0] : Walkers[1];
    UE_LOG(LogTemp,Display,TEXT("Duel pairing %d opens fresh | %s | countdown cleared=%d | wounded=%d destroyed=%d"),
        Board->GetPairing(),Earlier->GetPlayerState() ? *Earlier->GetPlayerState()->GetPlayerName() : TEXT("pilot"),int(Counting),
        int(IsDamaged(*Earlier)),int(Earlier->GetDamageModel().IsMechDestroyed()));
    Respawn(MakeArrayView(&Earlier,1));
    return true;
}
void ARangeDuelGameMode::UpdateRound(TArrayView<ARangeDuelWalker*> Walkers)
{
    auto* Board = GetGameState<ARangeDuelGameState>();
    if (!Board) return;
    if (Board->IsPaired() && Board->HasRoundDecision())
    {
        if (!Board->IsMatchFinished() && RestartAt >= 0. && SimTime >= RestartAt)
        {
            Respawn(Walkers);
            RestartAt = DecideAt = -1.;
            Board->SetDownSeats(0);
            Board->EndCountdown();
        }
        return;
    }
    if (UsesTeams()) { UpdateTeamRound(Walkers); return; }
    int32 Down = 0;
    for (const auto* Pawn : Walkers) Down += Pawn->GetDamageModel().IsMechDestroyed() ? 1 : 0;
    if (!Down)
    {
        RestartAt = DecideAt = -1.;
        CheckRoundDeadline(*Board, 1, 1);
        return;
    }
    if (RestartAt < 0.)
    {
        RestartAt = SimTime + RespawnDelay;
        // Only a paired round scores; a pilot left alone simply respawns.
        DecideAt = Walkers.Num() == 2 && Board->IsPaired() ? SimTime + TradeWindow : -1.;
        Board->BeginCountdown(GetWorld()->GetTimeSeconds() + RespawnDelay);
    }
    if (DecideAt >= 0. && Walkers.Num() == 2 && (Down == 2 || SimTime >= DecideAt))
    {
        const ARangeDuelWalker* Survivor = Walkers[0]->GetDamageModel().IsMechDestroyed() ? Walkers[1] : Walkers[0];
        Board->Decide(Down == 2 ? nullptr : Survivor->GetPlayerState());
        DecideAt = -1.;
    }
    if (Board->IsPaired() || SimTime < RestartAt) return;
    Respawn(Walkers);
    RestartAt = DecideAt = -1.;
    Board->EndCountdown();
}
void ARangeDuelGameMode::UpdateTeamRound(TArrayView<ARangeDuelWalker*> Walkers)
{
    auto* Board = GetGameState<ARangeDuelGameState>();
    uint8 Down = 0;
    int32 Standing[2] = {0,0};
    TArray<ARangeDuelWalker*,TInlineAllocator<4>> Wrecks;
    for (auto* Pawn : Walkers)
    {
        const int32 Seat = Board->SeatOf(Pawn->GetPlayerState());
        if (Seat == INDEX_NONE) continue;
        if (Pawn->GetDamageModel().IsMechDestroyed()) { Down |= 1u << Seat; Wrecks.Add(Pawn); }
        else ++Standing[ARangeDuelGameState::TeamOfSeat(Seat)];
    }
    Board->SetDownSeats(Down);
    if (!Board->IsPaired())
    {
        // Warm-up until four pilots are seated: nothing scores and each wreck returns after the respawn delay.
        if (!Down)
        {
            // A wreck whose pilot left takes its countdown with it.
            if (RestartAt >= 0.) Board->EndCountdown();
            RestartAt = DecideAt = -1.;
            return;
        }
        if (RestartAt < 0.)
        {
            RestartAt = SimTime + RespawnDelay;
            Board->BeginCountdown(GetWorld()->GetTimeSeconds() + RespawnDelay);
        }
        if (SimTime < RestartAt) return;
        Respawn(Wrecks);
        RestartAt = DecideAt = -1.;
        Board->EndCountdown();
        return;
    }
    // A wreck waits for its round while a teammate still stands. The round ends when a whole team is down; the
    // other team wins unless it also falls within the trade window, which draws.
    const bool Out[2] = {Standing[0] == 0, Standing[1] == 0};
    if (!Out[0] && !Out[1])
    {
        RestartAt = DecideAt = -1.;
        CheckRoundDeadline(*Board, Standing[0], Standing[1]);
        return;
    }
    if (RestartAt < 0.)
    {
        RestartAt = SimTime + RespawnDelay;
        DecideAt = SimTime + TradeWindow;
        Board->BeginCountdown(GetWorld()->GetTimeSeconds() + RespawnDelay);
        UE_LOG(LogTemp,Display,TEXT("Duel teams | round %d | team %d down | trade window %.1f s"),Board->GetRound(),Out[0] ? 1 : 2,TradeWindow);
    }
    if (DecideAt >= 0. && ((Out[0] && Out[1]) || SimTime >= DecideAt))
    {
        Board->DecideTeams(Out[0] && Out[1] ? -1 : Out[0] ? 1 : 0);
        DecideAt = -1.;
    }
}

void ARangeDuelGameMode::CheckRoundDeadline(ARangeDuelGameState& Board, int32 StandingA, int32 StandingB)
{
    if (!Board.IsPaired() || Board.SecondsRemaining() != 0) return;
    RestartAt = SimTime + RespawnDelay;
    Board.BeginCountdown(GetWorld()->GetTimeSeconds() + RespawnDelay);
    Board.DecideTimeout(StandingA, StandingB);
}

void ARangeDuelGameMode::RequestRematch(APlayerState* Pilot, int32 FinishedPairing)
{
    if (auto* Board = GetGameState<ARangeDuelGameState>()) Board->VoteRematch(Pilot, FinishedPairing);
}

bool ARangeDuelGameMode::UsesTeams()
{
    static const bool bTeams = FParse::Param(FCommandLine::Get(),TEXT("DuelTeams"));
    return bTeams;
}
bool ARangeDuelGameMode::IsDamaged(const ARangeWalker& Walker)
{
    const auto& Model = Walker.GetDamageModel();
    for (const auto Part : MechChassis::AllRegions)
    {
        const auto& Health = Model.GetHealth(Part);
        const auto& Full = Model.Definition().Regions[int(Part)];
        constexpr float Slack = .01f; // network rounding, far below any weapon's damage
        if (Health.FrontArmor < Full.MaxFrontArmor() - Slack || Health.RearArmor < Full.MaxRearArmor() - Slack ||
            Health.Structure < Full.MaxStructure - Slack) return true;
    }
    return false;
}
bool ARangeDuelGameMode::DeferContact(ARangeDuelWalker& Shooter,const FRangeContact& Contact,int32 Mount,float Amount,double FlightTime)
{
    if (!bFirePhase) return false;
    Deferred.Add({&Shooter,Contact,Mount,Amount,FlightTime});
    return true;
}
void ARangeDuelGameMode::LandDeferredContacts()
{
    // In firing order, each under its own shooter's view, exactly as when it was traced.
    for (const auto& Hit : Deferred)
        if (auto* Shooter = Hit.Shooter.Get(); IsValid(Shooter))
        {
            SetTraceTime(Shooter->LastView,Shooter->LastView);
            Shooter->LandContact(Hit.Contact,Hit.Mount,Hit.Amount,Hit.FlightTime);
        }
    Deferred.Reset();
}
void ARangeDuelGameMode::Respawn(TArrayView<ARangeDuelWalker* const> Pawns)
{
    struct FReturningPilot
    {
        AController* Controller;
        TArray<uint8> Fit;
    };
    TArray<FReturningPilot,TInlineAllocator<4>> Pilots;
    for (auto* Pawn : Pawns)
    {
        Pilots.Add({Pawn->GetController(), Pawn->InstalledFit});
        Hostiles.Remove(Pawn);
    }
    if (!UsesTeams() && Pawns.Num() == 2 && Pawns[0]->ServerSecondSeat) Pilots.Swap(0, 1);
    for (const auto& Pilot : Pilots) if (IsValid(Pilot.Controller)) Pilot.Controller->UnPossess();
    for (auto* Pawn : Pawns) Pawn->Destroy();
    for (const auto& Pilot : Pilots)
    {
        if (!IsValid(Pilot.Controller)) continue;
        RestartPlayer(Pilot.Controller);
        // Carry the accepted loadout and firing groups through respawn. A first-time arrival still submits its bay.
        if (auto* Walker = Cast<ARangeDuelWalker>(Pilot.Controller->GetPawn()); Walker && !Pilot.Fit.IsEmpty())
            Walker->ServerLoadout(Pilot.Fit);
    }
}
FRangeContact ARangeDuelGameMode::SceneTrace(UWorld* World, const FVector& Start, const FVector& End,
    const ARangeWalker* Shooter, double From, double To)
{
    FRangeContact Out;
    Out.Point = End;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(DuelCover),true,Shooter);
    FHitResult Cover;
    Out.bWorld = World->LineTraceSingleByChannel(Cover,Start,End,ECC_Visibility,Params);
    double First = 2.;
    if (Out.bWorld)
    {
        First = Cover.Time; Out.Point = Cover.ImpactPoint; Out.Normal = Cover.ImpactNormal; Out.Surface = Cover.GetComponent();
        Out.DuelTime = FMath::Lerp(From,To,First);
    }
    for (TActorIterator<ARangeDuelWalker> It(World); It; ++It)
    {
        auto* Other = *It;
        if (Other == Shooter || !IsValid(Other)) continue;
        FTimberWolfSurfaceHit Hit;
        const bool Found = From >= 0. ? Other->HistoricalTrace(Start,End,From,To,Hit) : Other->IntersectBody(Start,End,Hit);
        if (!Found || Hit.Fraction >= First) continue;
        First = Hit.Fraction;
        Out.Walker = Other;
        Out.Region = Hit.Region;
        Out.Facing = Hit.Facing == MechChassis::EArmorFacing::Undirected ? Other->GetImpactFacing(End-Start) : Hit.Facing;
        Out.Point = Hit.Point; Out.Normal = Hit.Normal; Out.Bone = Hit.Bone;
        Out.DuelTime = FMath::Lerp(From,To,double(Hit.Fraction));
        Out.Surface = Hit.Surface ? Hit.Surface : Other->GetChassisMesh();
        Out.bWorld = false;
    }
    return Out;
}
FRangeContact ARangeDuelGameMode::QueryDuel(const FVector& Start,const FVector& End,const ARangeWalker* Shooter,FVector2D FlightRange) const
{
    double From = TraceFrom, To = TraceTo;
    if (FlightRange.Y > FlightRange.X && TraceFrom >= 0.)
    {
        From = FMath::Lerp(TraceFrom,TraceTo,FlightRange.X);
        To = FMath::Lerp(TraceFrom,TraceTo,FlightRange.Y);
    }
    FRangeContact Contact = SceneTrace(GetWorld(),Start,End,Shooter,From,To);
    // Every authority hitscan, bolt and missile trace lands here. In a team match an allied hull still stops the
    // round, but the contact is protected, so ApplySurfaceDamage discards its damage and no hit is confirmed.
    if (Contact.Walker && UsesTeams())
        if (const auto* Board = GetGameState<ARangeDuelGameState>(); Board && Board->AreAllies(Shooter,Contact.Walker))
            Contact.bProtected = true;
    return Contact;
}
