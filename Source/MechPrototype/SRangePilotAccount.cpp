#include "SRangePilotAccount.h"
#include "RangeMenuLayout.h"
#include "RangePilotProfile.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/CoreStyle.h"
#include "Types/NavigationMetaData.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace PilotAccountUI
{
const FLinearColor Ink(FColor(231, 235, 238));
const FLinearColor Muted(FColor(181, 197, 206));
const FLinearColor ButtonColor(FColor(44, 64, 76));
const FLinearColor Accent(FColor(26, 111, 134));

TSharedRef<STextBlock> Label(const FString& Text, int32 Size, bool bBold = false)
{
    return SNew(STextBlock).Text(FText::FromString(Text)).ColorAndOpacity(Ink)
        .Font(FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size));
}

TSharedRef<SButton> Button(const TCHAR* Title, const TCHAR* Tag, FOnClicked Click, FLinearColor Color = ButtonColor)
{
    auto Result = SNew(SButton).ButtonColorAndOpacity(Color).ContentPadding(FMargin(12, 5)).HAlign(HAlign_Center)
        .OnClicked(Click)[Label(Title, 11, true)];
    Result->SetTag(Tag);
    return Result;
}

TSharedRef<SWidget> Field(const TCHAR* Title, const TSharedRef<SEditableTextBox>& Input, const TCHAR* Tag)
{
    Input->SetTag(Tag);
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 2)[Label(Title, 10, true)]
        + SVerticalBox::Slot().AutoHeight()[SNew(SBox).MinDesiredHeight(29)[Input]];
}
}

void SRangePilotAccount::Construct(const FArguments& Args)
{
    using namespace PilotAccountUI;
    namespace Profile = RangePilotProfile;
    HasLabDraft = Args._HasLabDraft;
    ProfileChanged = Args._OnProfileChanged;
    bOpenedSignedIn = Profile::Phase() == Profile::EPhase::SignedIn;
    bConfirmingRequest = Profile::Phase() == Profile::EPhase::Confirmation;
    SetTag(TEXT("Pilot.Account"));

    const auto Close = Button(TEXT("Close"), TEXT("Account.Close"), FOnClicked::CreateLambda([ClosePanel = Args._OnClose]()
    {
        ClosePanel.ExecuteIfBound();
        return FReply::Handled();
    }));
    auto Login = Button(TEXT("Sign in"), TEXT("Account.SignIn"), FOnClicked::CreateSP(this, &SRangePilotAccount::Submit, false), Accent);
    auto Register = Button(TEXT("Register"), TEXT("Account.Register"), FOnClicked::CreateSP(this, &SRangePilotAccount::Submit, true));
    Login->SetEnabled(TAttribute<bool>::CreateSP(this, &SRangePilotAccount::CanSwitch));
    auto Logout = Button(TEXT("Sign out"), TEXT("Account.SignOut"), FOnClicked::CreateSP(this, &SRangePilotAccount::SignOut));
    Logout->SetEnabled(TAttribute<bool>::CreateLambda([this]()
    {
        return CanSwitch() && !Profile::IsSaving();
    }));
    auto Retry = Button(TEXT("Retry save"), TEXT("Account.RetrySave"), FOnClicked::CreateLambda([]
    {
        Profile::RetrySave();
        return FReply::Handled();
    }));
    Retry->SetVisibility(TAttribute<EVisibility>::CreateLambda([]
    {
        return Profile::HasUnsavedChanges() && !Profile::IsSaving() ? EVisibility::Visible : EVisibility::Collapsed;
    }));
    auto StatusLine = SNew(STextBlock).Text(this, &SRangePilotAccount::Status).AutoWrapText(true)
        .ColorAndOpacity(Muted).Font(FCoreStyle::GetDefaultFontStyle("Regular", 11));
    StatusLine->SetTag(TEXT("Account.Status"));

    const auto Credentials = SNew(SVerticalBox)
        .Visibility_Lambda([this]() { return ShowingConfirmation() ? EVisibility::Collapsed : EVisibility::Visible; })
        + SVerticalBox::Slot().AutoHeight()[Field(TEXT("Password"), SAssignNew(Password, SEditableTextBox).IsPassword(true), TEXT("Account.Password"))]
        + SVerticalBox::Slot().AutoHeight()[Field(TEXT("Callsign for a new pilot"), SAssignNew(NewCallsign, SEditableTextBox), TEXT("Account.Callsign"))]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()[Login]
            + SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[Register]];
    const auto Verify = SNew(SVerticalBox)
        .Visibility_Lambda([this]() { return ShowingConfirmation() ? EVisibility::Visible : EVisibility::Collapsed; })
        + SVerticalBox::Slot().AutoHeight()[Field(TEXT("Verification code from your email"),
            SAssignNew(VerificationCode, SEditableTextBox), TEXT("Account.Code"))]
        + SVerticalBox::Slot().AutoHeight().Padding(0, 9, 0, 0)[SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Confirm email"), TEXT("Account.Confirm"),
                FOnClicked::CreateSP(this, &SRangePilotAccount::Confirm, false), Accent)]
            + SHorizontalBox::Slot().AutoWidth().Padding(6, 0)[Button(TEXT("Resend code"), TEXT("Account.Resend"),
                FOnClicked::CreateSP(this, &SRangePilotAccount::Confirm, true))]
            + SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Back to sign in"), TEXT("Account.Back"),
                FOnClicked::CreateLambda([this] {
                    InputError.Reset();
                    VerificationCode->SetText(FText::GetEmpty());
                    Profile::CancelConfirmation();
                    return FReply::Handled();
                }))]];
    const auto Form = SNew(SVerticalBox)
        .Visibility_Lambda([this]() { return ShowingAccount() ? EVisibility::Collapsed : EVisibility::Visible; })
        .IsEnabled_Lambda([] { return Profile::Phase() != Profile::EPhase::Working; })
        + SVerticalBox::Slot().AutoHeight()[Field(TEXT("Email"), SAssignNew(Email, SEditableTextBox), TEXT("Account.Email"))]
        + SVerticalBox::Slot().AutoHeight()[Credentials]
        + SVerticalBox::Slot().AutoHeight()[Verify];

    const int32 Scale = RangeMenuLayout::LoadScalePercent();
    static const FSlateRoundedBoxBrush Frame(FLinearColor(FColor(17, 30, 39)), 3.f, FLinearColor(FColor(72, 111, 128)), 1.f);
    ChildSlot[
        SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0.f, .006f, .012f, .65f))
        .HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(0)[
            SNew(SDPIScaler).DPIScale_Lambda([this, Scale] { return RangeMenuLayout::Scale(GetCachedGeometry().GetLocalSize(), Scale); })[
                SNew(SBox).WidthOverride(440)[SNew(SBorder).BorderImage(&Frame).Padding(FMargin(22, 17))[
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label(TEXT("Pilot account"), 19, true)]
                        + SHorizontalBox::Slot().AutoWidth()[Close]]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 4)[
                        SNew(STextBlock).Text_Lambda([this] { return ShowingAccount() ? FText::FromString(Profile::Callsign()) :
                            FText::FromString(TEXT("Offline guest")); }).ColorAndOpacity(Ink)
                            .Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))]
                    + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(TEXT("Changing pilots reloads the hangar with that pilot’s bays.")))
                        .AutoWrapText(true).ColorAndOpacity(Muted).Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 7, 0, 0)[Form]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)[SNew(SHorizontalBox)
                        .Visibility_Lambda([this] { return ShowingAccount() ? EVisibility::Visible : EVisibility::Collapsed; })
                        + SHorizontalBox::Slot().AutoWidth()[Logout]
                        + SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[Retry]]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)[StatusLine]
                ]]
            ]
        ]
    ];
    const auto Navigation = FindOrAddMetaData<FNavigationMetaData>();
    Navigation->SetNavigationWrap(EUINavigation::Next);
    Navigation->SetNavigationWrap(EUINavigation::Previous);
}

bool SRangePilotAccount::ShowingAccount() const
{
    using namespace RangePilotProfile;
    return Phase() == EPhase::SignedIn || (Phase() == EPhase::Working && bOpenedSignedIn);
}

bool SRangePilotAccount::CanSwitch() const
{
    return RangePilotProfile::Phase() != RangePilotProfile::EPhase::Working && !HasLabDraft.Get();
}

bool SRangePilotAccount::ShowingConfirmation() const
{
    using namespace RangePilotProfile;
    return Phase() == EPhase::Confirmation || (Phase() == EPhase::Working && bConfirmingRequest);
}

FText SRangePilotAccount::Status() const
{
    namespace Profile = RangePilotProfile;
    FString Status = Profile::Message();
    if (Profile::IsSaving()) Status = TEXT("Saving your bays…");
    else if (Profile::HasUnsavedChanges())
    {
        if (!Status.IsEmpty()) Status += TEXT("\n");
        Status += TEXT("Signing out keeps pending edits on this computer.");
    }
    if (!InputError.IsEmpty()) Status = InputError;
    if (HasLabDraft.Get())
    {
        if (!Status.IsEmpty()) Status += TEXT("\n");
        Status += TEXT("Apply or cancel the pending Mech Lab changes before switching pilots.");
    }
    return FText::FromString(Status);
}

FReply SRangePilotAccount::Submit(bool bRegister)
{
    if (RangePilotProfile::Phase() == RangePilotProfile::EPhase::Working || (!bRegister && !CanSwitch())) return FReply::Handled();
    const FString Address = Email->GetText().ToString().TrimStartAndEnd();
    const FString Name = NewCallsign->GetText().ToString().TrimStartAndEnd();
    if (Address.IsEmpty() || Password->GetText().IsEmpty() || (bRegister && Name.IsEmpty()))
    {
        InputError = bRegister ? TEXT("Enter your email, password and callsign to register.") :
            TEXT("Enter your email and password to sign in.");
        return FReply::Handled();
    }
    InputError.Reset();
    bConfirmingRequest = false;
    FString Secret = Password->GetText().ToString();
    Password->SetText(FText::GetEmpty());
    if (bRegister) RangePilotProfile::Register(Address, Secret, Name, FSimpleDelegate());
    else RangePilotProfile::SignIn(Address, Secret, ProfileChanged);
    FMemory::Memzero(Secret.GetCharArray().GetData(), Secret.GetCharArray().Num() * sizeof(TCHAR));
    return FReply::Handled();
}

FReply SRangePilotAccount::Confirm(bool bResend)
{
    if (RangePilotProfile::Phase() != RangePilotProfile::EPhase::Confirmation) return FReply::Handled();
    const FString Address = Email->GetText().ToString().TrimStartAndEnd();
    const FString Code = VerificationCode->GetText().ToString().TrimStartAndEnd();
    if (Address.IsEmpty() || (!bResend && Code.IsEmpty()))
    {
        InputError = bResend ? TEXT("Enter the email that needs a verification code.") : TEXT("Enter your email and verification code.");
        return FReply::Handled();
    }
    InputError.Reset();
    bConfirmingRequest = true;
    if (bResend) RangePilotProfile::ResendCode(Address);
    else
    {
        VerificationCode->SetText(FText::GetEmpty());
        RangePilotProfile::Confirm(Address, Code, FSimpleDelegate());
    }
    return FReply::Handled();
}

FReply SRangePilotAccount::SignOut()
{
    if (CanSwitch() && !RangePilotProfile::IsSaving())
        RangePilotProfile::SignOut(ProfileChanged);
    return FReply::Handled();
}
