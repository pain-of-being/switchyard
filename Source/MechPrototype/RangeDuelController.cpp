#include "RangeDuelController.h"
#include "RangeDuelGameMode.h"
#include "RangeDuelGameState.h"
#include "RangeDuelResults.h"
#include "RangeWalker.h"
#include "Components/InputComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerState.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "RangeKeyBindings.h"
#include "TimerManager.h"
#include "Widgets/SViewport.h"

namespace
{
// A vote the host has not shown on the board by then may be sent again.
constexpr double RematchResendSeconds = 3.;
}

void ARangeDuelController::SetupInputComponent()
{
    Super::SetupInputComponent();
    if (IsLocalController() && PlayerInput) RangeKeyBindings::ApplyTo(*PlayerInput);
    InputComponent->BindAction(TEXT("MarkExchange"),IE_Pressed,this,&ARangeDuelController::MarkExchange);
}

FString ARangeDuelController::BookmarkNotice() const
{
    return FPlatformTime::Seconds() < NoticeUntil ? Notice : FString();
}

void ARangeDuelController::ShowBookmarkNotice(const FString& Text, double Seconds)
{
    Notice = Text;
    NoticeUntil = FPlatformTime::Seconds() + Seconds;
}

void ARangeDuelController::MarkExchange()
{
    const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
    if (GetNetMode() != NM_Client || !Board || !PlayerState) return;
    const double Now = FPlatformTime::Seconds();
    if (Now - LastRequest < 4.) return;
    LastRequest = Now;
    ShowBookmarkNotice(TEXT("Marking the last 6 seconds…"),4.);
    ServerMarkExchange(Board->GetServerWorldTimeSeconds());
}

void ARangeDuelController::ServerMarkExchange_Implementation(double ViewedAt)
{
    auto* Mode = GetWorld()->GetAuthGameMode<ARangeDuelGameMode>();
    auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
    if (!Mode || !Board || !PlayerState || !GetNetConnection()) return;
    const double Now = FPlatformTime::Seconds();
    if (Now - LastAccepted < 3.5) return;
    LastAccepted = Now;
    const double ServerTime = Mode->SimulationTime();
    FRangeDuelBookmark Mark;
    Mark.Id = FGuid::NewGuid();
    Mark.Utc = FDateTime::UtcNow();
    // A late keypress can identify the exchange the pilot just saw. Only the host assigns the window and its ID.
    Mark.Tick = FMath::IsFinite(ViewedAt) ? FMath::Clamp(ViewedAt,ServerTime-.5,ServerTime) : ServerTime;
    Mark.Pilot = PlayerState->GetPlayerId();
    Mark.Pair = Board->GetPairing();
    Mark.Round = Board->GetRound();
    GetWorld()->GetSubsystem<URangeDuelBookmarks>()->Save(Mark,INDEX_NONE,[Weak = TWeakObjectPtr<ARangeDuelController>(this)](bool bSaved)
    {
        if (!bSaved && Weak.IsValid()) Weak->ClientBookmarkError(TEXT("Host could not save the replay bookmark"));
    });
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
        if (auto* Peer = Cast<ARangeDuelController>(It->Get()); Peer && Peer->GetNetConnection())
            Peer->ClientSaveExchange(Mark);
}

void ARangeDuelController::ClientSaveExchange_Implementation(FRangeDuelBookmark Mark)
{
    // Remote armor is drawn from buffered snapshots. Let it reach the cutoff before copying the interval.
    FTimerHandle Timer;
    GetWorldTimerManager().SetTimer(Timer,FTimerDelegate::CreateUObject(this,&ARangeDuelController::SavePilotView,Mark),.25f,false);
}

void ARangeDuelController::SavePilotView(FRangeDuelBookmark Mark)
{
    const int32 Observer = PlayerState ? PlayerState->GetPlayerId() : INDEX_NONE;
    GetWorld()->GetSubsystem<URangeDuelBookmarks>()->Save(Mark,Observer,[Weak = TWeakObjectPtr<ARangeDuelController>(this),Mark,Observer](bool bSaved)
    {
        if (!Weak.IsValid()) return;
        if (!bSaved)
            Weak->ShowBookmarkNotice(TEXT("Could not save your replay bookmark"),5.);
        else
        {
            const FString Id = Mark.Id.ToString(EGuidFormats::Digits).Left(8).ToUpper();
            const TCHAR* Label = Observer == Mark.Pilot ? TEXT("Replay marked") : TEXT("Pilot marked this exchange");
            Weak->ShowBookmarkNotice(FString::Printf(TEXT("%s  ·  %s"),Label,*Id),4.);
        }
    });
}

void ARangeDuelController::ClientBookmarkError_Implementation(const FString& Reason)
{
    ShowBookmarkNotice(Reason,6.);
}

void ARangeDuelController::PlayerTick(float DeltaTime)
{
    Super::PlayerTick(DeltaTime);
    UpdateResults();
}

void ARangeDuelController::EndPlay(const EEndPlayReason::Type Reason)
{
    // Travel and disconnects end the controller's play; its screen must not outlive the world.
    if (Results)
        if (auto* View = GetWorld()->GetGameViewport()) View->RemoveViewportWidgetContent(Results.ToSharedRef());
    Results.Reset();
    Super::EndPlay(Reason);
}

int32 ARangeDuelController::FinishedPairing() const
{
    const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
    if (!Board || !PlayerState) return 0;
    const auto& Result = Board->GetMatchResult();
    // A new pairing supersedes the result. A departure alone does not, so the screen stays to return to the hangar.
    if (!Result.Pairing || (Board->IsPaired() && Board->GetPairing() != Result.Pairing)) return 0;
    const int32 Me = PlayerState->GetPlayerId();
    return Result.Pilots.ContainsByPredicate([Me](const FRangeDuelPilotResult& Pilot) { return Pilot.PlayerId == Me; }) ? Result.Pairing : 0;
}

void ARangeDuelController::UpdateResults()
{
    if (!IsLocalController() || bLeavingForHangar) return;
    const int32 Pairing = FinishedPairing();
    if (Pairing != ResultsPairing)
    {
        CloseResults();
        if (Pairing) OpenResults(Pairing);
    }
    // The pause menu and the Mech Lab own focus while open, and the help and grid pages own the view. The screen
    // waits behind them and returns with the cockpit.
    const auto* Pilot = Cast<ARangeWalker>(GetPawn());
    const bool bCockpit = !Pilot || Pilot->GetSystems().Page == ERangePage::Cockpit;
    if (!Results)
    {
        if (bRestoreCursor && bCockpit)
        {
            bShowMouseCursor = bCursorBeforeResults;
            bRestoreCursor = false;
        }
        return;
    }
    Results->SetVisibility(bCockpit ? EVisibility::Visible : EVisibility::Collapsed);
    if (!bCockpit)
    {
        // That page set its own input; closing it restores the cockpit's, and the screen then reclaims focus.
        bResultsInput = false;
        return;
    }
    SetResultsInput(true);
    // Clicking the window or switching back to it can hand focus to the game viewport.
    if (FSlateApplication::IsInitialized() && FSlateApplication::Get().IsActive())
    {
        const auto Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
        auto* View = GetWorld()->GetGameViewport();
        if (!Focused || !Focused->IsEnabled() || (View && Focused == View->GetGameViewportWidget()))
            FSlateApplication::Get().SetKeyboardFocus(Results->GetPreferredFocus(), EFocusCause::SetDirectly);
    }
}

void ARangeDuelController::OpenResults(int32 Pairing)
{
    auto* View = GetWorld()->GetGameViewport();
    const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
    if (!View || !Board) return;
    ResultsPairing = Pairing;
    RematchSentAt = -100.;
    if (!bRestoreCursor) bCursorBeforeResults = bShowMouseCursor;
    bRestoreCursor = false;
    const TWeakObjectPtr<ARangeDuelController> Self(this);
    Results = SNew(SRangeDuelResults).Tag(TEXT("DuelResults"))
        .Board(TWeakObjectPtr<const ARangeDuelGameState>(Board))
        .LocalPlayerId_Lambda([Self]() { return Self.IsValid() && Self->PlayerState ? Self->PlayerState->GetPlayerId() : INDEX_NONE; })
        .RematchRequested_Lambda([Self]() { return Self.IsValid() && FPlatformTime::Seconds() - Self->RematchSentAt < RematchResendSeconds; })
        .Leaving_Lambda([Self]() { return Self.IsValid() && Self->bLeavingForHangar; })
        .OnRematch_UObject(this, &ARangeDuelController::RequestRematch)
        .OnReturnToHangar_UObject(this, &ARangeDuelController::ReturnToHangar)
        .OnMenuKey_UObject(this, &ARangeDuelController::ForwardMenuKey);
    // Beneath the cockpit's pause menu and Mech Lab (50).
    View->AddViewportWidgetContent(Results.ToSharedRef(), 40);
    bResultsInput = false;
}

void ARangeDuelController::CloseResults()
{
    ResultsPairing = 0;
    if (!Results) return;
    if (auto* View = GetWorld()->GetGameViewport()) View->RemoveViewportWidgetContent(Results.ToSharedRef());
    Results.Reset();
    const auto* Pilot = Cast<ARangeWalker>(GetPawn());
    if (!Pilot || Pilot->GetSystems().Page == ERangePage::Cockpit)
    {
        if (bResultsInput) SetInputMode(FInputModeGameOnly());
        bShowMouseCursor = bCursorBeforeResults;
        FlushPressedKeys();
    }
    // An open cockpit menu restores the cursor it found, which was the screen's. Put the pilot's back afterwards.
    else bRestoreCursor = true;
    bResultsInput = false;
}

void ARangeDuelController::SetResultsInput(bool bActive)
{
    if (bActive == bResultsInput || !Results) return;
    bResultsInput = bActive;
    if (bActive)
    {
        FInputModeUIOnly Mode;
        Mode.SetWidgetToFocus(Results->GetPreferredFocus());
        Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        SetInputMode(Mode);
        bShowMouseCursor = true;
    }
    else
    {
        SetInputMode(FInputModeGameOnly());
        bShowMouseCursor = bCursorBeforeResults;
    }
    // Triggers or throttle held through the final round must not stay latched.
    FlushPressedKeys();
}

void ARangeDuelController::RequestRematch()
{
    const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
    if (!ResultsPairing || !Board || !PlayerState || Board->IsRematchReady(PlayerState->GetPlayerId()) ||
        FPlatformTime::Seconds() - RematchSentAt < RematchResendSeconds) return;
    RematchSentAt = FPlatformTime::Seconds();
    ServerRequestRematch(ResultsPairing);
}

void ARangeDuelController::ServerRequestRematch_Implementation(int32 Pairing)
{
    if (auto* Mode = GetWorld()->GetAuthGameMode<ARangeDuelGameMode>(); Mode && PlayerState)
        Mode->RequestRematch(PlayerState, Pairing);
}

void ARangeDuelController::ReturnToHangar()
{
    if (bLeavingForHangar) return;
    bLeavingForHangar = true;
    // The cockpit's Quit Match travel: this map on its own, opening at the hangar. It leaves the host as any
    // departure does, so it works whether or not the opponent is still connected.
    UGameplayStatics::OpenLevel(this, FName(*UWorld::RemovePIEPrefix(GetWorld()->GetPackage()->GetName())), true, TEXT("Hangar"));
}

void ARangeDuelController::ForwardMenuKey(const FKey& Key)
{
    // The screen holds the keyboard. Hand the pilot's pause key to the cockpit's own binding, which opens its menu.
    InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1.f));
    InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0.f));
}
