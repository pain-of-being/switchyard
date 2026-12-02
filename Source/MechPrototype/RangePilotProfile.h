#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace RangePilotProfile
{
enum class EPhase : uint8 { Guest, Working, Confirmation, SignedIn };

EPhase Phase();
const FString& Message();
const FString& Callsign();
const FString& InventoryIni();
// Older pilot services accept loadouts but store display names only on this PC.
const FString& BayNameIni();
const FString& ChassisUpgradeIni();
void InventorySaved();
bool HasUnsavedChanges();
bool IsSaving();
void RetrySave();

void Register(const FString& Email, const FString& Password, const FString& PilotName, FSimpleDelegate OnChanged);
void SignIn(const FString& Email, const FString& Password, FSimpleDelegate OnChanged);
void Confirm(const FString& Email, const FString& Code, FSimpleDelegate OnChanged);
void ResendCode(const FString& Email);
void CancelConfirmation();
void SignOut(FSimpleDelegate OnChanged);

// POST /duel/ticket with the signed-in pilot's access token, renewed once if it has expired. Done receives the HTTP
// status (0 when offline or signed out) and the JSON reply.
void RequestDuelTicket(TFunction<void(int32 Code, const TSharedPtr<FJsonObject>& Reply)> Done);
}
