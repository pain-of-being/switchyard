#include "RangePilotProfile.h"
#include "RangePilotBayCache.h"
#include "RangeMechInventory.h"

#include "Dom/JsonObject.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace RangePilotProfile
{
namespace
{
using FObject = TSharedPtr<FJsonObject>;
using FReplyHandler = TFunction<void(int32, const FObject&)>;

constexpr TCHAR Settings[] = TEXT("Switchyard.PilotAccounts");
struct FAccount
{
    FString AccessToken;
    FString RefreshToken;
    FString Name;
    FRangePilotBayCache Cache;
    FString LocalBayNames;
    FString LocalChassisUpgrades;
    bool bSupportsBayNames = false;
    bool bSupportsChassisUpgrades = false;
    bool bDirty = false;
    bool bSaving = false;
    bool bConflict = false;
};
TUniquePtr<FAccount> Account;
EPhase State = EPhase::Guest;
FString Status, Region, ClientId, ApiUrl;
const FString Empty;

FString Field(const FObject& Object, const TCHAR* Name)
{
    FString Value;
    if (Object) Object->TryGetStringField(Name, Value);
    return Value;
}

void Send(const FString& Url, const TCHAR* Verb, const FObject& Body, const FString& Target,
          const FString& Bearer, FReplyHandler Callback)
{
    // Some HTTP backends also complete a request that failed to start.
    auto Completion = MakeShared<FReplyHandler>(MoveTemp(Callback));
    const auto Finish = [Completion](int32 Code, const FObject& Reply)
    {
        if (*Completion)
        {
            FReplyHandler Once = MoveTemp(*Completion);
            *Completion = nullptr;
            Once(Code, Reply);
        }
    };
    auto Request = FHttpModule::Get().CreateRequest();
    Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
    Request->SetTimeout(15.f);
    Request->SetURL(Url);
    Request->SetVerb(Verb);
    if (!Bearer.IsEmpty()) Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Bearer);
    if (!Target.IsEmpty()) Request->SetHeader(TEXT("X-Amz-Target"), TEXT("AWSCognitoIdentityProviderService.") + Target);
    if (Body)
    {
        FString Text;
        FJsonSerializer::Serialize(Body.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
        Request->SetHeader(TEXT("Content-Type"), Target.IsEmpty() ? TEXT("application/json") : TEXT("application/x-amz-json-1.1"));
        Request->SetContentAsString(Text);
    }
    Request->OnProcessRequestComplete().BindLambda([Finish](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
    {
        FObject Reply;
        if (bConnected && Response)
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Reply);
        Finish(bConnected && Response ? Response->GetResponseCode() : 0, Reply);
    });
    if (!Request->ProcessRequest()) Finish(0, nullptr);
}

void Cognito(const TCHAR* Action, const FObject& Body, FReplyHandler Callback)
{
    Send(TEXT("https://cognito-idp.") + Region + TEXT(".amazonaws.com/"), TEXT("POST"), Body, Action, {}, MoveTemp(Callback));
}

bool Begin(const FString& Email)
{
    if (State == EPhase::Working || Account) return false;
    if (Email.TrimStartAndEnd().IsEmpty())
    {
        Status = TEXT("Enter the email address for this pilot.");
        return false;
    }
    if (!GConfig->GetString(Settings, TEXT("Region"), Region, GGameIni)
        || !GConfig->GetString(Settings, TEXT("ClientId"), ClientId, GGameIni)
        || !GConfig->GetString(Settings, TEXT("ApiUrl"), ApiUrl, GGameIni)
        || Region.IsEmpty() || ClientId.IsEmpty() || !ApiUrl.StartsWith(TEXT("https://")))
    {
        Status = TEXT("This build has no pilot account service configured.");
        return false;
    }
    ApiUrl.RemoveFromEnd(TEXT("/"));
    State = EPhase::Working;
    Status = TEXT("Contacting pilot accounts…");
    return true;
}

FObject UserRequest(const FString& Email)
{
    auto Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("ClientId"), ClientId);
    Body->SetStringField(TEXT("Username"), Email.TrimStartAndEnd().ToLower());
    return Body;
}

void AuthError(int32 Code, const FObject& Reply, EPhase Fallback = EPhase::Guest)
{
    State = Fallback;
    const FString Type = Field(Reply, TEXT("__type"));
    if (Type.EndsWith(TEXT("UserNotConfirmedException")))
    {
        State = EPhase::Confirmation;
        Status = TEXT("Enter the verification code sent to your email, or request a new one.");
    }
    else if (Type.EndsWith(TEXT("UsernameExistsException")))
        Status = TEXT("This email already has an account. Sign in to continue.");
    else if (Type.EndsWith(TEXT("NotAuthorizedException")) || Type.EndsWith(TEXT("UserNotFoundException")))
        Status = TEXT("Sign-in failed. Check the email and password.");
    else if (Type.EndsWith(TEXT("InvalidPasswordException")))
        Status = TEXT("Use at least eight characters, including an uppercase letter, a lowercase letter and a number.");
    else if (Type.EndsWith(TEXT("CodeMismatchException")) || Type.EndsWith(TEXT("ExpiredCodeException")))
        Status = TEXT("That verification code is incorrect or expired. Check your email or request a new code.");
    else if (Code == 429 || Type.EndsWith(TEXT("TooManyRequestsException")) || Type.EndsWith(TEXT("LimitExceededException")))
        Status = TEXT("Too many requests. Wait a moment and try again.");
    else if (Type.EndsWith(TEXT("InvalidParameterException")))
        Status = TEXT("Check your email address and the fields you entered.");
    else
        Status = Code == 0 ? TEXT("Could not reach pilot accounts. Check your connection and try again.")
                           : TEXT("Pilot accounts could not complete the request. Please try again.");
}

void Upload(bool bAllowRefresh = true);

void RefreshForSave()
{
    auto Params = MakeShared<FJsonObject>();
    Params->SetStringField(TEXT("REFRESH_TOKEN"), Account->RefreshToken);
    auto Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("ClientId"), ClientId);
    Body->SetStringField(TEXT("AuthFlow"), TEXT("REFRESH_TOKEN_AUTH"));
    Body->SetObjectField(TEXT("AuthParameters"), Params);
    Cognito(TEXT("InitiateAuth"), Body, [](int32 Code, const FObject& Reply)
    {
        const FObject* Tokens = nullptr;
        FString Access;
        if (Code == 200 && Reply && Reply->TryGetObjectField(TEXT("AuthenticationResult"), Tokens))
            Access = Field(*Tokens, TEXT("AccessToken"));
        Account->bSaving = false;
        if (Access.IsEmpty())
        {
            Status = Code == 0 ? TEXT("Bay saved locally. Reconnect and retry the upload.")
                               : TEXT("Bay saved locally. Sign out and sign back in to renew your session.");
            return;
        }
        Account->AccessToken = MoveTemp(Access);
        Upload(false);
    });
}

void Upload(bool bAllowRefresh)
{
    if (!Account || Account->bSaving || Account->bConflict) return;
    FString Local;
    if (!Account->Cache.ReadWorking(Local))
    {
        Account->bDirty = true;
        Status = TEXT("Could not read the local bay for upload.");
        return;
    }
    Account->bDirty = Local != Account->Cache.Acknowledged;
    if (!Account->bDirty) return;
    auto Body = MakeShared<FJsonObject>();
    Body->SetNumberField(TEXT("revision"), Account->Cache.Revision);
    Body->SetStringField(TEXT("bay"), Local);
    Account->bSaving = true;
    Status = TEXT("Saving pilot bay…");
    Send(ApiUrl + TEXT("/bay"), TEXT("PUT"), Body, {}, Account->AccessToken,
        [Local = MoveTemp(Local), bAllowRefresh](int32 Code, const FObject& Reply)
    {
        if (Code == 401 && bAllowRefresh && !Account->RefreshToken.IsEmpty())
        {
            RefreshForSave();
            return;
        }
        Account->bSaving = false;
        int32 Next = 0;
        if (Code == 200 && Reply && Reply->TryGetNumberField(TEXT("revision"), Next)
            && Next == Account->Cache.Revision + 1 && Account->Cache.Acknowledge(Next, Local))
        {
            Status = TEXT("Pilot bay is up to date.");
            Upload(); // An edit made in flight gets the just-acknowledged revision.
        }
        else if (Code == 409)
        {
            Account->bConflict = true;
            Status = TEXT("The online bay changed. Sign out and back in to load it and keep a copy of your local edits.");
        }
        else if (Code == 401 || Code == 403)
            Status = TEXT("Bay saved locally. Sign out and back in to renew your session.");
        else
            Status = TEXT("Bay saved locally. Retry the upload from Pilot Account.");
    });
}

void OpenBay(const FString& Access, const FString& Refresh, const FString& Id, const FString& Name, FSimpleDelegate Changed)
{
    Send(ApiUrl + TEXT("/bay?capabilities=1"), TEXT("GET"), nullptr, {}, Access,
        [Access, Refresh, Id, Name, Changed](int32 Code, const FObject& Reply)
    {
        State = EPhase::Guest;
        int32 Rev = 0;
        FString Bay;
        if (Code != 200 || !Reply || !Reply->TryGetNumberField(TEXT("revision"), Rev) || Rev < 0 ||
            !Reply->TryGetStringField(TEXT("bay"), Bay))
        {
            Status = TEXT("Signed in, but the pilot bay could not be downloaded. Your local pilot is still active.");
            return;
        }
        auto Next = MakeUnique<FAccount>();
        if (!Next->Cache.Open(ApiUrl + TEXT("/") + Id, Rev, Bay, Status)) return;
        Next->LocalBayNames = FConfigCacheIni::NormalizeConfigIniPath(
            FPaths::Combine(FPaths::GetPath(Next->Cache.Filename), TEXT("BayNames.ini")));
        Next->LocalChassisUpgrades = FConfigCacheIni::NormalizeConfigIniPath(
            FPaths::Combine(FPaths::GetPath(Next->Cache.Filename), TEXT("ChassisUpgrades.ini")));
        Reply->TryGetBoolField(TEXT("supportsBayNames"), Next->bSupportsBayNames);
        Reply->TryGetBoolField(TEXT("supportsChassisUpgrades"), Next->bSupportsChassisUpgrades);
        if (!Next->bSupportsBayNames)
        {
            GConfig->UnloadFile(Next->LocalBayNames);
            FConfigFile EmptyFile;
            GConfig->LoadFile(Next->LocalBayNames, &EmptyFile);
        }
        if (!Next->bSupportsChassisUpgrades)
        {
            GConfig->UnloadFile(Next->LocalChassisUpgrades);
            FConfigFile EmptyFile;
            GConfig->LoadFile(Next->LocalChassisUpgrades, &EmptyFile);
        }
        Next->AccessToken = Access;
        Next->RefreshToken = Refresh;
        Next->Name = Name;
        Account = MoveTemp(Next);
        State = EPhase::SignedIn;
        if (Account->bSupportsBayNames && FPaths::FileExists(Account->LocalBayNames))
            RangeMechInventory::ImportLocalCallNames(Account->LocalBayNames);
        if (Account->bSupportsChassisUpgrades)
            RangeMechInventory::ImportLocalChassisUpgrades(Account->LocalChassisUpgrades);
        Upload();
        Changed.ExecuteIfBound();
    });
}

void Renew(TFunction<void(bool)> Done)
{
    auto Params = MakeShared<FJsonObject>();
    Params->SetStringField(TEXT("REFRESH_TOKEN"), Account->RefreshToken);
    auto Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("ClientId"), ClientId);
    Body->SetStringField(TEXT("AuthFlow"), TEXT("REFRESH_TOKEN_AUTH"));
    Body->SetObjectField(TEXT("AuthParameters"), Params);
    Cognito(TEXT("InitiateAuth"), Body, [Done](int32 Code, const FObject& Reply)
    {
        const FObject* Tokens = nullptr;
        FString Access;
        if (Code == 200 && Reply && Reply->TryGetObjectField(TEXT("AuthenticationResult"), Tokens))
            Access = Field(*Tokens, TEXT("AccessToken"));
        if (Access.IsEmpty() || !Account)
        {
            Done(false);
            return;
        }
        Account->AccessToken = MoveTemp(Access);
        Done(true);
    });
}

void DuelTicket(TFunction<void(int32, const FObject&)> Done, bool bAllowRefresh)
{
    Send(ApiUrl + TEXT("/duel/ticket"), TEXT("POST"), MakeShared<FJsonObject>(), {}, Account->AccessToken,
        [Done, bAllowRefresh](int32 Code, const FObject& Reply)
    {
        if (Code == 401 && bAllowRefresh && Account && !Account->RefreshToken.IsEmpty())
        {
            Renew([Done](bool bRenewed)
            {
                if (bRenewed) DuelTicket(Done, false);
                else Done(401, nullptr);
            });
            return;
        }
        Done(Code, Reply);
    });
}
}

EPhase Phase() { return State; }
const FString& Message() { return Status; }
const FString& Callsign() { return Account ? Account->Name : Empty; }
const FString& InventoryIni() { return Account ? Account->Cache.Filename : GGameUserSettingsIni; }
const FString& BayNameIni() { return Account && !Account->bSupportsBayNames ? Account->LocalBayNames : InventoryIni(); }
const FString& ChassisUpgradeIni() { return Account && !Account->bSupportsChassisUpgrades ? Account->LocalChassisUpgrades : InventoryIni(); }
void InventorySaved()
{
    if (Account) Account->bDirty = true;
    Upload();
}
void RetrySave() { Upload(); }

void RequestDuelTicket(TFunction<void(int32, const TSharedPtr<FJsonObject>&)> Done)
{
    if (State != EPhase::SignedIn || !Account)
    {
        Done(0, nullptr);
        return;
    }
    DuelTicket(MoveTemp(Done), true);
}
bool IsSaving() { return Account && Account->bSaving; }

bool HasUnsavedChanges()
{
    return Account && Account->bDirty;
}

void Register(const FString& Email, const FString& Password, const FString& PilotName, FSimpleDelegate)
{
    const FString Name = PilotName.TrimStartAndEnd();
    if (Name.Len() < 2 || Name.Len() > 32 || Name.Contains(TEXT("\n")) || Name.Contains(TEXT("\r")) || Name.Contains(TEXT("\t")))
    {
        Status = TEXT("Use a callsign of 2–32 characters on one line.");
        return;
    }
    if (!Begin(Email)) return;
    auto Body = UserRequest(Email);
    Body->SetStringField(TEXT("Password"), Password);
    auto Attribute = [](const TCHAR* Key, const FString& Value)
    {
        auto Item = MakeShared<FJsonObject>();
        Item->SetStringField(TEXT("Name"), Key);
        Item->SetStringField(TEXT("Value"), Value);
        return MakeShared<FJsonValueObject>(Item);
    };
    Body->SetArrayField(TEXT("UserAttributes"), {Attribute(TEXT("email"), Email.TrimStartAndEnd().ToLower()),
                                                Attribute(TEXT("preferred_username"), Name)});
    Cognito(TEXT("SignUp"), Body, [](int32 Code, const FObject& Reply)
    {
        if (Code != 200 || !Reply) { AuthError(Code, Reply); return; }
        bool bConfirmed = false;
        Reply->TryGetBoolField(TEXT("UserConfirmed"), bConfirmed);
        State = bConfirmed ? EPhase::Guest : EPhase::Confirmation;
        Status = bConfirmed ? TEXT("Account created. Sign in to open your bay.")
                            : TEXT("Check your email for your pilot verification code.");
    });
}

void Confirm(const FString& Email, const FString& Code, FSimpleDelegate)
{
    if (!Begin(Email)) return;
    auto Body = UserRequest(Email);
    Body->SetStringField(TEXT("ConfirmationCode"), Code.TrimStartAndEnd());
    Cognito(TEXT("ConfirmSignUp"), Body, [](int32 HttpCode, const FObject& Reply)
    {
        if (HttpCode != 200) { AuthError(HttpCode, Reply, EPhase::Confirmation); return; }
        State = EPhase::Guest;
        Status = TEXT("Email verified. Sign in to open your pilot bay.");
    });
}

void ResendCode(const FString& Email)
{
    if (!Begin(Email)) return;
    Cognito(TEXT("ResendConfirmationCode"), UserRequest(Email), [](int32 Code, const FObject& Reply)
    {
        if (Code != 200) { AuthError(Code, Reply, EPhase::Confirmation); return; }
        State = EPhase::Confirmation;
        Status = TEXT("A new verification code was sent. Check your email.");
    });
}

void CancelConfirmation()
{
    if (State == EPhase::Confirmation) { State = EPhase::Guest; Status.Empty(); }
}

void SignIn(const FString& Email, const FString& Password, FSimpleDelegate Changed)
{
    if (!Begin(Email)) return;
    auto Params = MakeShared<FJsonObject>();
    Params->SetStringField(TEXT("USERNAME"), Email.TrimStartAndEnd().ToLower());
    Params->SetStringField(TEXT("PASSWORD"), Password);
    auto Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("ClientId"), ClientId);
    Body->SetStringField(TEXT("AuthFlow"), TEXT("USER_PASSWORD_AUTH"));
    Body->SetObjectField(TEXT("AuthParameters"), Params);
    Cognito(TEXT("InitiateAuth"), Body, [Changed](int32 Code, const FObject& Reply)
    {
        const FObject* Tokens = nullptr;
        if (Code != 200 || !Reply || !Reply->TryGetObjectField(TEXT("AuthenticationResult"), Tokens))
        { AuthError(Code, Reply); return; }
        const FString Access = Field(*Tokens, TEXT("AccessToken"));
        const FString Refresh = Field(*Tokens, TEXT("RefreshToken"));
        if (Access.IsEmpty()) { AuthError(Code, Reply); return; }
        auto Who = MakeShared<FJsonObject>();
        Who->SetStringField(TEXT("AccessToken"), Access);
        Cognito(TEXT("GetUser"), Who, [Access, Refresh, Changed](int32 WhoCode, const FObject& Info)
        {
            const TArray<TSharedPtr<FJsonValue>>* Attributes = nullptr;
            if (WhoCode != 200 || !Info || !Info->TryGetArrayField(TEXT("UserAttributes"), Attributes))
            { AuthError(WhoCode, Info); return; }
            FString Id, Name;
            for (const auto& Attribute : *Attributes)
            {
                const FObject* Item = nullptr;
                if (!Attribute || !Attribute->TryGetObject(Item)) continue;
                const auto Key = Field(*Item, TEXT("Name"));
                if (Key == TEXT("sub")) Id = Field(*Item, TEXT("Value"));
                else if (Key == TEXT("preferred_username")) Name = Field(*Item, TEXT("Value"));
            }
            if (Id.IsEmpty() || Name.IsEmpty()) { AuthError(WhoCode, Info); return; }
            OpenBay(Access, Refresh, Id, Name, Changed);
        });
    });
}

void SignOut(FSimpleDelegate OnChanged)
{
    if (!Account || Account->bSaving) return;
    const bool bPending = HasUnsavedChanges();
    GConfig->UnloadFile(Account->Cache.Filename);
    Account.Reset();
    State = EPhase::Guest;
    Status = bPending ? TEXT("Signed out. Your pending bay edits are saved on this computer.")
                      : TEXT("Signed out. The local pilot is active.");
    OnChanged.ExecuteIfBound();
}
}
