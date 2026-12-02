#include "RangeDuelAdmission.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Base64.h"
#include "Misc/DateTime.h"
#include "Misc/SecureHash.h"

namespace RangeDuelAdmission
{
namespace
{
// The API issues tickets that live 90 s. Allow for clock drift, and refuse anything claiming a longer life.
constexpr int64 ClockSkewSeconds = 30;
constexpr int64 LongestLifeSeconds = 120;
constexpr int32 SmallestKeyBytes = 32;

struct FTicket
{
    FString Sub, Audience, Nonce, Callsign;
    int64 Expires = 0;
};

struct FVerifier
{
    TArray<uint8> Key;
    FString Audience;
    TMap<FString, int64> Used;
};

FVerifier& Verifier()
{
    // Set only by the cloud launcher on the duel host. Without them every ticket is refused.
    static FVerifier Instance = []()
    {
        FVerifier Made;
        const FTCHARToUTF8 Secret(*FPlatformMisc::GetEnvironmentVariable(TEXT("SWITCHYARD_DUEL_VERIFIER")));
        Made.Key.Append(reinterpret_cast<const uint8*>(Secret.Get()), Secret.Length());
        Made.Audience = FPlatformMisc::GetEnvironmentVariable(TEXT("SWITCHYARD_DUEL_AUDIENCE"));
        return Made;
    }();
    return Instance;
}

FString UrlBase64(const uint8* Bytes, uint32 Length)
{
    FString Text = FBase64::Encode(Bytes, Length, EBase64Mode::UrlSafe);
    while (Text.EndsWith(TEXT("="))) Text.LeftChopInline(1);
    return Text;
}

bool IsTicketText(const FString& Part, const TCHAR* Extra)
{
    if (Part.IsEmpty() || Part.Len() > 128) return false;
    for (const TCHAR Character : Part)
        if (!FChar::IsAlnum(Character) && !FCString::Strchr(Extra, Character)) return false;
    return true;
}

bool SameText(const FString& A, const FString& B)
{
    // Constant time over the expected length, so a wrong MAC reveals nothing about where it differs.
    uint32 Difference = A.Len() ^ B.Len();
    for (int32 Index = 0; Index < B.Len(); ++Index)
        Difference |= static_cast<uint32>(B[Index]) ^ static_cast<uint32>(Index < A.Len() ? A[Index] : 0);
    return Difference == 0;
}

// v1.<sub>.<audience>.<expiresUnix>.<nonce>.<callsignB64url>.<macB64url>, the MAC being HMAC-SHA1 over everything
// before the last dot.
bool Read(const FString& Ticket, const FVerifier& Key, FTicket& Out, FString& Error)
{
    Error = TEXT("Join tickets come from the hangar. Sign in and press Join Playtest.");
    TArray<FString> Parts;
    if (Ticket.Len() > 512 || Ticket.ParseIntoArray(Parts, TEXT("."), false) != 7 || Parts[0] != TEXT("v1")) return false;
    if (!IsTicketText(Parts[1], TEXT("-")) || !IsTicketText(Parts[2], TEXT("-")) || !Parts[3].IsNumeric()
        || !IsTicketText(Parts[4], TEXT("-_")) || !IsTicketText(Parts[5], TEXT("-_")) || !IsTicketText(Parts[6], TEXT("-_")))
        return false;

    const int32 Signed = Ticket.Len() - Parts[6].Len() - 1;
    const FTCHARToUTF8 Payload(*Ticket.Left(Signed));
    uint8 Mac[FSHA1::DigestSize];
    FSHA1::HMACBuffer(Key.Key.GetData(), Key.Key.Num(), Payload.Get(), Payload.Length(), Mac);
    if (!SameText(Parts[6], UrlBase64(Mac, sizeof(Mac))))
    {
        Error = TEXT("This join ticket is not valid for the duel server. Press Join Playtest again.");
        return false;
    }
    Out.Sub = Parts[1];
    Out.Audience = Parts[2];
    Out.Expires = FCString::Atoi64(*Parts[3]);
    Out.Nonce = Parts[4];
    TArray<uint8> Name;
    if (!FBase64::Decode(Parts[5], Name, EBase64Mode::UrlSafe)) return false;
    Name.Add(0);
    Out.Callsign = UTF8_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(Name.GetData()));

    if (Out.Audience != Key.Audience)
    {
        Error = TEXT("This join ticket was issued for another server. Press Join Playtest again.");
        return false;
    }
    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    if (Now > Out.Expires + ClockSkewSeconds || Out.Expires - Now > LongestLifeSeconds + ClockSkewSeconds)
    {
        Error = TEXT("This join ticket has expired. Press Join Playtest again.");
        return false;
    }
    Error.Reset();
    return true;
}
}

bool Accept(const FString& Options, const FString& Address, FString& Error)
{
    FVerifier& Key = Verifier();
    if (Key.Key.Num() < SmallestKeyBytes || Key.Audience.IsEmpty())
    {
        Error = TEXT("The duel server is not ready to admit pilots. Please try again in a minute.");
        UE_LOG(LogTemp, Warning, TEXT("Duel admission | refused %s: this process has no verifier key"), *Address);
        return false;
    }
    FTicket Ticket;
    if (!Read(UGameplayStatics::ParseOption(Options, TEXT("DuelTicket")), Key, Ticket, Error))
    {
        UE_LOG(LogTemp, Warning, TEXT("Duel admission | refused %s: %s"), *Address, *Error);
        return false;
    }
    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    for (auto It = Key.Used.CreateIterator(); It; ++It)
        if (It->Value + ClockSkewSeconds < Now) It.RemoveCurrent();
    if (Key.Used.Contains(Ticket.Nonce))
    {
        Error = TEXT("This join ticket was already used. Press Join Playtest again.");
        UE_LOG(LogTemp, Warning, TEXT("Duel admission | refused %s: ticket reused for %s"), *Address, *Ticket.Callsign);
        return false;
    }
    Key.Used.Add(Ticket.Nonce, Ticket.Expires);
    UE_LOG(LogTemp, Display, TEXT("Duel admission | admitted %s (%s) from %s"), *Ticket.Callsign, *Ticket.Sub, *Address);
    return true;
}

bool VerifiedPilot(const FString& Options, FString& Sub, FString& Callsign)
{
    const FVerifier& Key = Verifier();
    FTicket Ticket;
    FString Error;
    if (Key.Key.Num() < SmallestKeyBytes || Key.Audience.IsEmpty()
        || !Read(UGameplayStatics::ParseOption(Options, TEXT("DuelTicket")), Key, Ticket, Error))
        return false;
    Sub = Ticket.Sub;
    Callsign = Ticket.Callsign;
    return true;
}
}
