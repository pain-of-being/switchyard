#pragma once

#include "Widgets/SCompoundWidget.h"

class SEditableTextBox;

class SRangePilotAccount final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SRangePilotAccount) : _HasLabDraft(false) {}
        SLATE_ATTRIBUTE(bool, HasLabDraft)
        SLATE_EVENT(FSimpleDelegate, OnProfileChanged)
        SLATE_EVENT(FSimpleDelegate, OnClose)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    bool SupportsKeyboardFocus() const override { return true; }

private:
    bool ShowingAccount() const;
    bool ShowingConfirmation() const;
    bool CanSwitch() const;
    FText Status() const;
    FReply Submit(bool bRegister);
    FReply SignOut();
    FReply Confirm(bool bResend);

    TAttribute<bool> HasLabDraft;
    FSimpleDelegate ProfileChanged;
    TSharedPtr<SEditableTextBox> Email, Password, NewCallsign, VerificationCode;
    FString InputError;
    bool bOpenedSignedIn = false;
    bool bConfirmingRequest = false;
};
