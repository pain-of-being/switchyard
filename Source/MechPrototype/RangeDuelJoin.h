#pragma once

#include "CoreMinimal.h"

class APlayerController;
class UWorld;

// The hangar's Join Playtest. It asks the signed-in duel API for a one-use ticket, keeps asking while the cloud server
// wakes, then travels there. Status() is the line the hangar shows.
namespace RangeDuelJoin
{
// ExtraOptions is appended to the travel URL, e.g. "?Loadout=...".
void Start(APlayerController* Player, const FString& ExtraOptions = FString());
void Cancel();
void ReturnWithFitError(UWorld* World, const FString& Reason);
bool IsBusy();
const FString& Status();
}
