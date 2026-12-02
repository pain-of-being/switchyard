#pragma once

#include "RangeMenuInput.h"

class ARangeWalker;
class SRangeSettings;
class SBox;
class SButton;

class SRangePauseMenu final : public SRangeShortcutMenu
{
public:
    SLATE_BEGIN_ARGS(SRangePauseMenu) : _CanRefit(true) {}
        SLATE_ARGUMENT(bool, CanRefit)
        SLATE_EVENT(FSimpleDelegate, OnResume)
        SLATE_EVENT(FSimpleDelegate, OnQuitMatch)
        SLATE_EVENT(FSimpleDelegate, OnExitGame)
        SLATE_EVENT(FSimpleDelegate, OnMechLab)
        SLATE_ARGUMENT(TWeakObjectPtr<ARangeWalker>, Pilot)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    bool SupportsKeyboardFocus() const override { return true; }
    FReply OnFocusReceived(const FGeometry& Geometry, const FFocusEvent& Event) override;
    FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;

private:
    enum class EView { Commands, Settings, QuitMatch, ExitGame };
    void Show(EView Next);
    TSharedRef<SWidget> MakeCommands();
    TSharedRef<SWidget> MakeConfirmation();
    FReply Back();

    EView View = EView::Commands;
    bool bCanRefit = true;
    int32 MenuScalePercent = 100;
    TWeakObjectPtr<ARangeWalker> Pilot;
    TSharedPtr<SRangeSettings> Settings;
    TSharedPtr<SBox> SettingsLayer;
    FSimpleDelegate Resume, Quit, Exit, MechLab;
    TSharedPtr<SBox> Panel;
    TSharedPtr<SButton> FirstButton;
};
