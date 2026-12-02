#include "RangeDuelJoin.h"
#include "RangePilotProfile.h"
#include "RangeMechInventory.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "HAL/PlatformTime.h"

namespace RangeDuelJoin
{
namespace
{
// A stopped server takes a few minutes to boot and load Canyon.
constexpr double GiveUpSeconds = 8. * 60.;

struct FAttempt
{
    TWeakObjectPtr<APlayerController> Player;
    FString Extra;
    double Started = 0.;
    FTSTicker::FDelegateHandle Retry;
    bool bActive = false;
};
FAttempt Attempt;
FString Line;

void Finish(const FString& Message)
{
    Attempt.bActive = false;
    if (Attempt.Retry.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Attempt.Retry);
    Attempt.Retry.Reset();
    Line = Message;
}

FString Text(const TSharedPtr<FJsonObject>& Reply, const TCHAR* Field)
{
    FString Value;
    if (Reply) Reply->TryGetStringField(Field, Value);
    return Value;
}

void Ask();

void Later(double Seconds)
{
    Attempt.Retry = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
    {
        Attempt.Retry.Reset();
        Ask();
        return false;
    }), static_cast<float>(Seconds));
}

void Ask()
{
    if (!Attempt.bActive) return;
    if (FPlatformTime::Seconds() - Attempt.Started > GiveUpSeconds)
    {
        Finish(TEXT("The duel server did not come up in time. Press Join Playtest to try again."));
        return;
    }
    RangePilotProfile::RequestDuelTicket([](int32 Code, const TSharedPtr<FJsonObject>& Reply)
    {
        if (!Attempt.bActive) return;
        const FString State = Text(Reply, TEXT("status")), Message = Text(Reply, TEXT("message"));
        const FString Address = Text(Reply, TEXT("address")), Ticket = Text(Reply, TEXT("ticket"));
        if (Code == 200 && State == TEXT("ready") && !Address.IsEmpty() && !Ticket.IsEmpty())
        {
            APlayerController* Player = Attempt.Player.Get();
            if (!Player)
            {
                Finish(TEXT("Join stopped because the hangar closed."));
                return;
            }
            Finish(FString::Printf(TEXT("Joining the Canyon duel at %s…"), *Address));
            Player->ClientTravel(Address + TEXT("?DuelTicket=") + Ticket + Attempt.Extra, TRAVEL_Absolute);
            return;
        }
        if (Code == 202)
        {
            double RetryAfter = 15.;
            if (Reply) Reply->TryGetNumberField(TEXT("retryAfter"), RetryAfter);
            Line = Message.IsEmpty() ? TEXT("Waking the duel server…") : Message;
            Later(FMath::Clamp(RetryAfter, 5., 60.));
            return;
        }
        if (Code == 0)
            Finish(TEXT("Could not reach the duel service. Check your connection and press Join Playtest again."));
        else if (Code == 401 || Code == 403)
            Finish(TEXT("Your sign-in has expired. Sign out and back in from Pilot Account, then press Join Playtest."));
        else if (!Message.IsEmpty())
            Finish(Message);
        else
            Finish(FString::Printf(TEXT("The duel service could not seat you (HTTP %d). Press Join Playtest again."), Code));
    });
}
}

void Start(APlayerController* Player, const FString& ExtraOptions)
{
    if (Attempt.bActive) return;
    if (RangeMechInventory::Load().Active().Fit.Chassis().TrainingOnly)
    {
        Line = TEXT("The Atlas escort is a training chassis. Select another mech to join a duel.");
        return;
    }
    if (RangePilotProfile::Phase() != RangePilotProfile::EPhase::SignedIn)
    {
        Line = TEXT("Sign in from Pilot Account to join a playtest.");
        return;
    }
    Attempt.Player = Player;
    Attempt.Extra = ExtraOptions;
    Attempt.Started = FPlatformTime::Seconds();
    Attempt.bActive = true;
    Line = TEXT("Asking for a seat in the Canyon duel…");
    Ask();
}

void ReturnWithFitError(UWorld* World, const FString& Reason)
{
    if (!World || World->GetNetMode() != NM_Client) return;
    static TWeakObjectPtr<UWorld> Leaving;
    if (Leaving.Get() == World) return;
    Leaving = World;
    Finish(Reason);
    UE_LOG(LogTemp, Warning, TEXT("Canyon duel: %s"), *Reason);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(World, [World]()
    {
        UGameplayStatics::OpenLevel(World, FName(*UWorld::RemovePIEPrefix(World->GetPackage()->GetName())), true, TEXT("Hangar"));
    }));
}

void Cancel()
{
    if (Attempt.bActive) Finish(TEXT("Join cancelled."));
}

bool IsBusy() { return Attempt.bActive; }
const FString& Status() { return Line; }
}
