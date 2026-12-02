#include "RangeBotController.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RangeArena.h"
#include "RangeGameMode.h"
#include "RangeWalker.h"

ARangeBotController::ARangeBotController()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    bLog = FParse::Param(FCommandLine::Get(), TEXT("RangeBotLog"));
}

MechBot::FSkill ARangeBotController::SkillFromCommandLine(FString* OutName)
{
    FString Name = TEXT("Elite");
    FParse::Value(FCommandLine::Get(), TEXT("RangeBotSkill="), Name);
    if (OutName) *OutName = Name;
    if (Name.Equals(TEXT("Recruit"), ESearchCase::IgnoreCase)) return MechBot::FSkill::Recruit();
    if (Name.Equals(TEXT("Veteran"), ESearchCase::IgnoreCase)) return MechBot::FSkill::Veteran();
    if (Name.Equals(TEXT("Regular"), ESearchCase::IgnoreCase)) return MechBot::FSkill::Regular();
    if (OutName) *OutName = TEXT("Elite");
    return MechBot::FSkill::Elite();
}

void ARangeBotController::SetSkill(const MechBot::FSkill& Skill, uint64 Seed)
{
    Brain = MechBot::FBrain(Skill.WithEliteAim(), Seed);
    ResetBrain();
}

void ARangeBotController::ResetBrain()
{
    Brain.Reset();
    LastCommand = MechBot::FCommand{};
    const auto* Range = GetWorld() ? GetWorld()->GetAuthGameMode<ARangeGameMode>() : nullptr;
    if (const ARangeArena* Arena = Range ? Range->GetArena() : nullptr)
    {
        // Before first contact, search toward the pilot's starting wash.
        const FVector Start = Arena->GetSite(TEXT("PilotStart"));
        Brain.SetPatrolPoint({Start.X, Start.Y, Start.Z});
    }
}

void ARangeBotController::OnPossess(APawn* InPawn)
{
    Super::OnPossess(InPawn);
    ResetBrain();
}

void ARangeBotController::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    auto* Walker = Cast<ARangeWalker>(GetPawn());
    if (!Walker || !Walker->IsBotPilot()) return;

    const APlayerController* Pilot = GetWorld()->GetFirstPlayerController();
    auto* Enemy = Pilot ? Cast<ARangeWalker>(Pilot->GetPawn()) : nullptr;
    const bool bHold = IsValid(Enemy) && Enemy->IsAwaitingColdStart();
    if (bHold || bHoldingForColdStart)
    {
        const ERangePower Power = bHold
            ? (Enemy->IsStartupMovementLocked() ? Enemy->GetSystems().Power : ERangePower::Starting)
            : ERangePower::Online;
        Walker->SyncBotStartup(bHold, Power);
        bHoldingForColdStart = bHold;
        if (bHold) return;
    }
    const MechBot::FTargetView View = Walker->ObserveBotTarget(Enemy);

    LastCommand = Brain.Update(DeltaSeconds, Walker->GetBotInstruments(), View);
    Walker->ApplyBotCommand(LastCommand);

    if (bLog && GetWorld()->GetTimeSeconds() >= NextLog)
    {
        NextLog = GetWorld()->GetTimeSeconds() + 1.;
        const auto& Stats = Brain.GetStats();
        UE_LOG(LogTemp, Display, TEXT("RangeBot | %s | sees %d | aim %s | heat %.0f%% | volleys %d twists %d | scan %.0f%%"),
            UTF8_TO_TCHAR(MechBot::IntentName(LastCommand.Intent)), View.bVisible ? 1 : 0,
            UTF8_TO_TCHAR(MechChassis::GetRegionName(LastCommand.AimRegion)), 100.f * Walker->GetHeatFraction(),
            Stats.Volleys, Stats.Twists, 100. * Walker->GetTargetScanFraction());
    }
}
