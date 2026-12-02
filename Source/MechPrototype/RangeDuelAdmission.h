#pragma once

#include "CoreMinimal.h"

// Admission to the cloud Canyon duel. A signed-in pilot's game asks the duel API for a short-lived, one-use ticket and
// joins with ?DuelTicket=<ticket>. The server checks the ticket against a private verifier key that only the cloud
// launcher provides, through the environment (never the command line, config or binary). Anything else is refused.
namespace RangeDuelAdmission
{
// For PreLogin: true when Options carries a valid, unexpired, unused ticket issued for this server. On false, Error
// says what the pilot can do about it.
bool Accept(const FString& Options, const FString& Address, FString& Error);

// The verified Cognito subject and callsign of a ticket that Accept admitted. It does not use the ticket up again.
bool VerifiedPilot(const FString& Options, FString& Sub, FString& Callsign);
}
