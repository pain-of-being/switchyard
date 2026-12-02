#pragma once

#include "CoreMinimal.h"

struct FRangeCockpitAlertState
{
    bool Listening = false;
    bool Critical = false;
    bool Overheated = false;
    bool Override = false;
    bool Offline = false;
    bool AwaitingRestart = false;
    double NextHeatVoice = 0.;
    double NextOverrideVoice = 0.;
    FName PendingGaussVoice;
    double NextGaussLowVoice = 0.;
    double NextGaussEmptyVoice = 0.;
    FName PendingVoice;
    double VoiceDeadline = 0.;
    // Power-on report after "reactor online": the index of the next line, or INDEX_NONE when idle.
    int32 StartupStep = INDEX_NONE;
    // Ella's status reports on the Standard track: section damage, ammunition, jump-jet fuel and a destroyed
    // target. They wait behind every other line and give way to it.
    struct FStatusLine
    {
        FName Line;
        int32 Priority = 0;
        double Deadline = 0.;
    };
    TArray<FStatusLine, TInlineAllocator<3>> StatusLines; // Most urgent first, then oldest.
    TMap<FName, double> NextStatusLine;                    // When each line may repeat.
    bool StatusVoicePlaying = false;
    bool StatusTracked = false;   // False until the current state has been recorded without a report.
    uint8 SectionCalls[8] = {};   // Per chassis region: 0 sound, 1 critical reported, 2 destroyed reported.
    // Per ammunition feed in the fit: rounds after the last rearm and at the last update, and the last report
    // (0 none, 1 low, 2 empty).
    struct FFeedWatch
    {
        const char* Feed = nullptr;
        int32 Full = 0;
        int32 Last = 0;
        uint8 Called = 0;
    };
    TArray<FFeedWatch, TInlineAllocator<8>> FeedWatches;
    float LastFuel = 1.f;
    double NextFuelVoice = 0.;
    TWeakObjectPtr<class ARangeWalker> LastContact;
    bool LastContactDestroyed = false;
};

// Ella's power-on report, played in order after "reactor online".
inline const TCHAR* const CockpitStartupLines[] = {TEXT("SensorsOnline"), TEXT("WeaponsOnline"), TEXT("AllSystemsNominal")};
