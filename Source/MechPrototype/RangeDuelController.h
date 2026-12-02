#pragma once

#include "GameFramework/PlayerController.h"
#include "RangeDuelBookmarks.h"
#include "RangeDuelController.generated.h"

class SRangeDuelResults;

UCLASS()
class ARangeDuelController : public APlayerController
{
    GENERATED_BODY()
public:
    virtual void SetupInputComponent() override;
    virtual void PlayerTick(float DeltaTime) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    FString BookmarkNotice() const;
    // This pilot's rematch vote for the finished match Pairing. The host's mode counts one vote per pilot.
    UFUNCTION(Server, Reliable) void ServerRequestRematch(int32 Pairing);
    // The finished match the results screen shows, or 0 while it is closed.
    int32 GetResultsPairing() const { return ResultsPairing; }
private:
    // The local pilot's results screen follows the board's match result and yields to the cockpit's own pages.
    void UpdateResults();
    int32 FinishedPairing() const;
    void OpenResults(int32 Pairing);
    void CloseResults();
    void SetResultsInput(bool bActive);
    void RequestRematch();
    void ReturnToHangar();
    void ForwardMenuKey(const FKey& Key);
    void MarkExchange();
    void SavePilotView(FRangeDuelBookmark Mark);
    void ShowBookmarkNotice(const FString& Text, double Seconds);
    UFUNCTION(Server, Reliable) void ServerMarkExchange(double ViewedAt);
    UFUNCTION(Client, Reliable) void ClientSaveExchange(FRangeDuelBookmark Mark);
    UFUNCTION(Client, Reliable) void ClientBookmarkError(const FString& Reason);
    double LastRequest = -100., LastAccepted = -100., NoticeUntil = 0.;
    FString Notice;
    TSharedPtr<SRangeDuelResults> Results;
    int32 ResultsPairing = 0;
    double RematchSentAt = -100.;
    bool bResultsInput = false, bCursorBeforeResults = false, bRestoreCursor = false, bLeavingForHangar = false;
};
