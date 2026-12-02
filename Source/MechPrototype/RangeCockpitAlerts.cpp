#include "RangeCockpitAlerts.h"
#include "RangeWalker.h"
#include "RangeClassicAudio.h"
#include "RangeDuelWalker.h"
#include "RangeDuelGameState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Algo/Find.h"
#include "Components/AudioComponent.h"
#include "GameFramework/PlayerController.h"
#include "Sound/SoundWave.h"

DEFINE_LOG_CATEGORY_STATIC(LogCockpitAlerts, Log, All);

void ARangeWalker::ResetCockpitAlerts()
{
    if (CockpitAlertVoice) CockpitAlertVoice->Stop();
    if (CockpitHeatWarning) CockpitHeatWarning->Stop();
    if (CockpitOverheatVent) CockpitOverheatVent->Stop();
    CockpitAlerts.Listening = false;
    CockpitAlerts.PendingGaussVoice = NAME_None;
    CockpitAlerts.AwaitingRestart = false;
    CockpitAlerts.PendingVoice = NAME_None;
    CockpitAlerts.StartupStep = INDEX_NONE;
    CockpitAlerts.StatusLines.Reset();
    CockpitAlerts.StatusVoicePlaying = false;
    CockpitAlerts.StatusTracked = false;
}

void ARangeWalker::PlayCockpitAlert(FName Name, bool bVoice, float Gain)
{
    auto& Sound = CockpitAlertSounds.FindOrAdd(Name);
    if (!Sound)
    {
        const FString Key = Name.ToString();
        // The rest of the power-on report exists only as Ella's recordings.
        const bool bStartupLine = Algo::FindByPredicate(CockpitStartupLines, [&Key](const TCHAR* Line) { return Key == Line; }) != nullptr;
        if (bStartupLine) Sound = RangeClassicAudio::FindBettyWave(Key);
        else if (bVoice) Sound = RangeClassicAudio::FindTrackVoice(RangeClassicAudio::ActiveTrack(), Key, TEXT("ClassicCockpit2017"));
        if (!Sound && bStartupLine) return;
        if (!Sound) Sound = RangeClassicAudio::FindWave(Key, TEXT("ClassicCockpit2017"));
        if (!Sound && RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Standard)
            Sound = LoadObject<USoundWave>(nullptr, *FString::Printf(TEXT("/Game/Switchyard/Audio/%s.%s"), *Key, *Key));
        if (!Sound) return;
    }
    const bool bVent = Name == TEXT("OverheatVent");
    auto& Audio = bVoice ? CockpitAlertVoice : (bVent ? CockpitOverheatVent : CockpitHeatWarning);
    if (!Audio)
    {
        Audio = NewObject<UAudioComponent>(this, bVoice ? TEXT("CockpitComputer") : (bVent ? TEXT("CockpitVent") : TEXT("CockpitHeatWarning")));
        Audio->bAutoActivate = false;
        Audio->bStopWhenOwnerDestroyed = true;
        Audio->bAllowSpatialization = false;
        Audio->RegisterComponent();
    }
    if (Audio->IsPlaying()) Audio->Stop();
    Audio->SetSound(Sound);
    Audio->SetVolumeMultiplier(Gain);
    Audio->Play();
    UE_LOG(LogCockpitAlerts, Verbose, TEXT("Pilot cue %s on %s | heat %.4f override %d shutdown %d"),
        *Sound->GetPathName(), *GetName(), GetHeatFraction(), bHeatOverride, Arsenal.Shutdown);
}

void ARangeWalker::QueueGaussAmmoVoice(int32 RoundsFired)
{
    const auto& Fit = Arsenal.GetLoadout();
    const auto Feed = Fit.Chassis().Technology == Armory::EFaction::Clan ? Armory::EAmmo::ClanGauss : Armory::EAmmo::Gauss;
    const int32 Remaining = Arsenal.RemainingAmmo(Feed);
    if (Remaining > 0)
    {
        int32 Bins = 0;
        for (const auto Region : MechChassis::AllRegions) Bins += Fit.AmmoBins(Region, Feed);
        const int32 Capacity = Bins * Fit.BinCapacity(Feed);
        // Several rifles can spend rounds from the same reserve on one simulation tick.
        if (4 * Remaining > Capacity || 4 * (Remaining + RoundsFired) <= Capacity) return;
    }
    auto& A = CockpitAlerts;
    const double Now = GetWorld()->GetTimeSeconds();
    double& Next = Remaining ? A.NextGaussLowVoice : A.NextGaussEmptyVoice;
    if (!Remaining && A.PendingGaussVoice == TEXT("GaussAmmoLow")) A.PendingGaussVoice = NAME_None;
    if (Now < Next) return;
    Next = Now + 10.; // BitchinBetty-en.xml assigns each Gauss ammo line its own repeat delay.
    A.PendingGaussVoice = Remaining ? TEXT("GaussAmmoLow") : TEXT("GaussAmmoEmpty");
}

namespace
{
// A duel cold-starts only in the first round after joining a host: later rounds and rematches spawn a
// new mech in the same world, so remember the world rather than the mech.
TWeakObjectPtr<UWorld> GDuelColdStartWorld;

bool IsAutomatedDuel(const TCHAR* Args)
{
    for (const TCHAR* Flag : {TEXT("DuelPicture"), TEXT("DuelDrill"), TEXT("DuelTrace"), TEXT("DuelBookmarkTrial"),
        TEXT("DuelLoopbackTest"), TEXT("DuelTargetCheck"), TEXT("DuelTeamsCheck"), TEXT("DuelTradeFixture")})
        if (FParse::Param(Args, Flag)) return true;
    return false;
}

// Ella's status reports play only on the Standard track, with her recordings. Automated checks keep their
// existing voice timeline unless they pass -EllaStatus.
bool EllaStatusVoice()
{
    static const bool bAllowed = []
    {
        const TCHAR* Args = FCommandLine::Get();
        const bool bAutomated = FParse::Param(Args, TEXT("unattended")) || FParse::Param(Args, TEXT("RangeSmoke")) || IsAutomatedDuel(Args);
        return !FParse::Param(Args, TEXT("AuthoredAudio")) && (!bAutomated || FParse::Param(Args, TEXT("EllaStatus")));
    }();
    return bAllowed && RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Standard;
}

// Ella's report when a section passes half its structure (critical) or is lost. A lost centre torso or head ends the match.
const TCHAR* SectionLine(MechChassis::ERegion Region, bool bDestroyed)
{
    using MechChassis::ERegion;
    switch (Region)
    {
        case ERegion::Hull: return bDestroyed ? nullptr : TEXT("BB_Center_Torso_Critical");
        case ERegion::Cockpit: return bDestroyed ? nullptr : TEXT("BB_Head_Critical");
        case ERegion::LeftArm: return bDestroyed ? TEXT("BB_Left_Arm_Destroyed") : TEXT("BB_Left_Arm_Critical");
        case ERegion::RightArm: return bDestroyed ? TEXT("BB_Right_Arm_Destroyed") : TEXT("BB_Right_Arm_Critical");
        case ERegion::LeftLeg: return bDestroyed ? TEXT("BB_Left_Leg_Destroyed") : TEXT("BB_Left_Leg_Critical");
        case ERegion::RightLeg: return bDestroyed ? TEXT("BB_Right_Leg_Destroyed") : TEXT("BB_Right_Leg_Critical");
        case ERegion::LeftTorso: return bDestroyed ? TEXT("BB_Left_Torso_Destroyed") : TEXT("BB_Left_Torso_Critical");
        case ERegion::RightTorso: return bDestroyed ? TEXT("BB_Right_Torso_Destroyed") : TEXT("BB_Right_Torso_Critical");
        default: return nullptr;
    }
}

// The family in Ella's ammunition lines for a weapon's feed, or null for her general lines (NARC, ATM).
const TCHAR* AmmoFamily(const char* Feed)
{
    const auto Has = [Feed](const char* Part) { return FCStringAnsi::Strstr(Feed, Part) != nullptr; };
    if (Has("Gauss")) return TEXT("GaussRifle");
    if (Has("MachineGun")) return TEXT("MachineGun");
    if (Has("MRM")) return TEXT("MRM");
    if (Has("LRM")) return TEXT("LRM");
    if (Has("SRM")) return TEXT("SRM");
    if (Has("LB10")) return TEXT("LB10");
    if (Has("LB")) return TEXT("LBXAC");
    if (Has("Ultra")) return TEXT("UltraAutoCannon");
    if (Has("AC")) return TEXT("AutoCannon");
    return nullptr;
}
}

void ARangeWalker::BeginColdStart()
{
    // The first seat after a drop powers the mech up from cold.
    bColdStartDone = bColdStartActive = true;
    if (IsA<ARangeDuelWalker>()) GDuelColdStartWorld = GetWorld();
    Systems.Power = ERangePower::Starting;
    Systems.PowerSecondsLeft = FRangePilotSystems::PowerTransitionSeconds;
    ColdStartBegan = GetWorld()->GetTimeSeconds();
    ColdStartDeadline = ColdStartBegan + FRangePilotSystems::PowerTransitionSeconds + 12.;
    UE_LOG(LogTemp, Display, TEXT("Cold start | %s | powering up | duel %d"), *GetName(), IsA<ARangeDuelWalker>());
}

void ARangeWalker::ReleaseColdStart(const TCHAR* Reason)
{
    bColdStartActive = false;
    UE_LOG(LogTemp, Display, TEXT("Cold start | %s | legs released after %.2f s | %s | speed %.1f"),
        *GetName(), GetWorld()->GetTimeSeconds() - ColdStartBegan, Reason, GetSpeed());
}

bool ARangeWalker::WantsColdStart() const
{
    // Automated checks start warm unless they ask for a cold start. Every release and drill run passes
    // -unattended; a pilot's launch never does.
    const TCHAR* Args = FCommandLine::Get();
    if (bColdStartDone || bRangeTarget || !IsLocallyControlled() || !IsPlayerControlled()) return false;
    if (FParse::Param(Args, TEXT("WarmStart"))) return false;
    const bool bAutomated = FParse::Param(Args, TEXT("unattended")) || FParse::Param(Args, TEXT("RangeSmoke")) || IsAutomatedDuel(Args);
    if (bAutomated && !FParse::Param(Args, TEXT("ColdStart"))) return false;
    if (IsA<ARangeDuelWalker>())
    {
        // Wait for the pairing: the host replaces a mech that was seated before its opponent arrived.
        const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
        return Board && Board->IsPaired() && !Board->HasRoundDecision() && Board->GetRound() == 1 && GDuelColdStartWorld != GetWorld();
    }
    return true;
}

bool ARangeWalker::IsAwaitingColdStart() const
{
    if (Damage.IsMechDestroyed()) return false;
    if (bColdStartActive)
        return Systems.Power == ERangePower::Starting || Systems.Power == ERangePower::Online;
    return WantsColdStart();
}

void ARangeWalker::UpdateCockpitAlerts()
{
    const APlayerController* PC = Cast<APlayerController>(GetController());
    auto& A = CockpitAlerts;
    const bool bListening = IsPilotListenerInCockpit() && PC && PC->GetViewTarget() == this && !GetHangar() && !Damage.IsMechDestroyed();
    // Never leave the legs locked: the report can be cut short by the camera, a shutdown, destruction or a missing recording.
    if (bColdStartActive && (GetWorld()->GetTimeSeconds() > ColdStartDeadline || Damage.IsMechDestroyed() ||
        Systems.Power == ERangePower::Stopping || Systems.Power == ERangePower::Offline || Systems.Power == ERangePower::Ejected ||
        (!bListening && ReactorOnline())))
    {
        const TCHAR* Reason = GetWorld()->GetTimeSeconds() > ColdStartDeadline ? TEXT("timeout") :
            Damage.IsMechDestroyed() ? TEXT("chassis destroyed") :
            Systems.Power != ERangePower::Starting && Systems.Power != ERangePower::Online ? TEXT("reactor shutdown") :
            TEXT("left the cockpit");
        ReleaseColdStart(Reason);
    }
    if (!bListening)
    {
        if (A.Listening) ResetCockpitAlerts();
        return;
    }

    const float Fraction = GetHeatFraction();
    const bool bCritical = Fraction > .8f;
    const bool bOverheated = Fraction >= 1.f || Arsenal.Shutdown;
    const bool bOffline = Systems.Power == ERangePower::Offline || Arsenal.Shutdown;
    const bool bOnline = ReactorOnline();
    // A duel pilot seated before the pairing cold-starts when its first round goes live.
    if (A.Listening && !bColdStartDone && IsA<ARangeDuelWalker>() && WantsColdStart())
    {
        BeginColdStart();
        A.AwaitingRestart = true;
    }
    if (A.Listening)
    {
        const double Now = GetWorld()->GetTimeSeconds();
        // The 2017 dialogue table drops late warning lines after 2 s. Keep only the latest state.
        const auto Queue = [this, &A, Now](FName Name)
        {
            UE_LOG(LogCockpitAlerts, Verbose, TEXT("Queue %s at %.3f | target %s playing %d | cockpit %s playing %d"),
                *Name.ToString(), Now, TargetVoice && TargetVoice->Sound ? *TargetVoice->Sound->GetName() : TEXT("none"), TargetVoice && TargetVoice->IsPlaying(),
                CockpitAlertVoice && CockpitAlertVoice->Sound ? *CockpitAlertVoice->Sound->GetName() : TEXT("none"), CockpitAlertVoice && CockpitAlertVoice->IsPlaying());
            A.PendingVoice = Name;
            A.VoiceDeadline = Now + 2.;
        };
        if (bCritical && !A.Critical)
        {
            PlayCockpitAlert(TEXT("HeatWarning"), false, .141254f); // -17 dB
            if (Now >= A.NextHeatVoice)
            {
                Queue(TEXT("HeatCritical"));
                A.NextHeatVoice = Now + 3.;
            }
        }
        if (bOverheated && !A.Overheated) PlayCockpitAlert(TEXT("OverheatVent"), false, .158489f); // -16 dB
        if (bOffline && !A.Offline)
        {
            A.AwaitingRestart = true;
            Queue(TEXT("SystemsOffline"));
        }
        if (A.AwaitingRestart && bOnline)
        {
            A.AwaitingRestart = false;
            // Only the cold drop reports; a later restart comes back silently.
            if (bColdStartActive)
            {
                Queue(TEXT("ReactorOnline"));
                A.StartupStep = 0; // The rest of the report follows once "reactor online" has played.
            }
        }
        if (bOffline) A.StartupStep = INDEX_NONE;
        // O can restart a thermally disabled reactor in the same frame. Confirm the pilot command once.
        if (bHeatOverride && !A.Override && Now >= A.NextOverrideVoice)
        {
            Queue(TEXT("OverrideEngaged"));
            A.NextOverrideVoice = Now + 4.;
        }

        if (bOnline && !bColdStartActive && EllaStatusVoice())
        {
            // The first pass only records the current state, so a damaged spawn or a track switch reports nothing.
            const bool bReport = A.StatusTracked;
            const auto Offer = [&A, Now, bReport](const TCHAR* Line, int32 Priority, double Repeat = 0.)
            {
                if (!bReport || !Line || !RangeClassicAudio::FindBettyWave(Line)) return;
                const FName Name(Line);
                double& RepeatAt = A.NextStatusLine.FindOrAdd(Name);
                if (Now < RepeatAt || A.StatusLines.ContainsByPredicate([&Name](const auto& Queued) { return Queued.Line == Name; })) return;
                // Keep the three most urgent lines.
                int32 At = 0;
                while (At < A.StatusLines.Num() && A.StatusLines[At].Priority >= Priority) ++At;
                constexpr int32 MaxLines = 3;
                if (At >= MaxLines) return;
                A.StatusLines.Insert(FRangeCockpitAlertState::FStatusLine{Name, Priority, Now + 4.}, At);
                if (A.StatusLines.Num() > MaxLines) A.StatusLines.Pop();
                RepeatAt = Now + Repeat;
            };
            static_assert(sizeof(A.SectionCalls) == MechChassis::RegionCount);
            // Arms come before torsos, so a side torso lost with its arm reports the torso.
            bool bSectionLost = false;
            for (const MechChassis::ERegion Region : MechChassis::AllRegions)
            {
                const int32 I = MechChassis::ToIndex(Region);
                const float MaxStructure = Damage.Definition().Regions[I].MaxStructure;
                const uint8 State = Damage.IsDisabled(Region) ? 2 : Damage.GetHealth(Region).Structure <= .5f * MaxStructure ? 1 : 0;
                uint8& Called = A.SectionCalls[I];
                if (State > Called) Offer(SectionLine(Region, State == 2), State == 2 ? 3 : 2);
                bSectionLost |= State == 2 && Called < 2;
                Called = State; // A repair resets the section, so later damage is reported again.
            }

            // Ammunition, per feed. The section's loss empties its bins on the same tick
            // (ARangeWalker's damage update calls LoseSection), so a feed that drops then was destroyed, not spent.
            struct FFeedRounds { const char* Feed; int32 Rounds; bool bFiring; bool bAMS; };
            TArray<FFeedRounds, TInlineAllocator<8>> Feeds;
            for (int32 Mount = 0; Mount < static_cast<int32>(TimberWolf::Hardpoints.size()); ++Mount)
            {
                const auto Weapon = Arsenal.MountedWeapon(Mount);
                const char* Feed = Weapon ? TimberWolf::WeaponDefinition(*Weapon).Ammo : nullptr;
                if (!Feed || !*Feed) continue;
                const auto Readout = Arsenal.Readout(Mount, true);
                auto* Same = Feeds.FindByPredicate([Feed](const FFeedRounds& F) { return Armory::SameId(F.Feed, Feed); });
                if (!Same) Same = &Feeds.Add_GetRef({Feed, Readout.Ammo, false, false});
                Same->bFiring |= Readout.State == TimberWolf::EMountState::Firing;
            }
            if (Arsenal.GetLoadout().HasAMS()) Feeds.Add({"AMS", Arsenal.RemainingAmmo(Armory::EAmmo::AMS), false, true});
            decltype(A.FeedWatches) Watches;
            for (const FFeedRounds& Feed : Feeds)
            {
                const auto* Old = A.FeedWatches.FindByPredicate([&Feed](const auto& W) { return Armory::SameId(W.Feed, Feed.Feed); });
                auto& W = Watches.Add_GetRef(Old ? *Old : FRangeCockpitAlertState::FFeedWatch{Feed.Feed, Feed.Rounds, Feed.Rounds, 0});
                W.Feed = Feed.Feed;
                if (Feed.Rounds > W.Last) W.Full = Feed.Rounds; // Rearmed.
                const uint8 State = Feed.Rounds <= 0 ? 2 : 4 * Feed.Rounds <= W.Full ? 1 : 0;
                const TCHAR* Family = Feed.bAMS ? TEXT("AMS") : AmmoFamily(Feed.Feed);
                const bool bGauss = Family && !FCString::Strcmp(Family, TEXT("GaussRifle"));
                const auto Line = [Family](const TCHAR* Event)
                {
                    return Family ? FString::Printf(TEXT("BB_%s_Ammo_%s"), Family, Event) : FString::Printf(TEXT("BB_Ammo_%s"), Event);
                };
                if (!bReport || !Old || Feed.Rounds > W.Last) W.Called = State;
                else if (Feed.Rounds < W.Last && bSectionLost)
                {
                    // A weapon firing on the same tick could explain the drop, so it reports nothing.
                    if (!Feed.bFiring) Offer(*Line(TEXT("Destroyed")), 2);
                }
                // QueueGaussAmmoVoice reports Gauss rounds as the rifles fire.
                else if (Feed.Rounds < W.Last && State > W.Called && !bGauss)
                {
                    Offer(*Line(State == 2 ? TEXT("Empty") : TEXT("Low")), State == 2 ? 2 : 1, 10.);
                    W.Called = State;
                }
                W.Last = Feed.Rounds;
            }
            A.FeedWatches = MoveTemp(Watches);
            if (HasJumpJets())
            {
                if (Now >= A.NextFuelVoice && Systems.Fuel <= .02f && A.LastFuel > .02f)
                {
                    Offer(TEXT("BB_Mech_Fuel_Empty"), 1);
                    A.NextFuelVoice = Now + 10.;
                }
                else if (Now >= A.NextFuelVoice && Systems.Fuel < .25f && A.LastFuel >= .25f)
                {
                    Offer(TEXT("BB_Mech_Fuel_Low"), 1);
                    A.NextFuelVoice = Now + 10.;
                }
                A.LastFuel = Systems.Fuel;
            }
            // The target may be deselected on the tick it dies, so remember the last contact.
            if (const ARangeWalker* Last = A.LastContact.Get(); Last && !A.LastContactDestroyed && Last->GetDamageModel().IsMechDestroyed())
            {
                A.LastContactDestroyed = true;
                Offer(TEXT("BB_Target_Destroyed"), 2);
            }
            if (ARangeWalker* Contact = GetSelectedContact(); Contact && Contact != A.LastContact.Get())
            {
                A.LastContact = Contact;
                A.LastContactDestroyed = Contact->GetDamageModel().IsMechDestroyed();
            }
            A.StatusTracked = true;
        }
        else
        {
            A.StatusTracked = false;
            A.StatusLines.Reset();
        }

        if (!A.PendingVoice.IsNone())
        {
            const bool bStale = (A.PendingVoice == TEXT("HeatCritical") && !bCritical) ||
                (A.PendingVoice == TEXT("OverrideEngaged") && !bHeatOverride) ||
                (A.PendingVoice == TEXT("SystemsOffline") && !bOffline) ||
                (A.PendingVoice == TEXT("ReactorOnline") && !bOnline);
            if (bStale || Now > A.VoiceDeadline)
            {
                UE_LOG(LogCockpitAlerts, Verbose, TEXT("Drop %s at %.3f stale %d deadline %.3f"), *A.PendingVoice.ToString(), Now, bStale, A.VoiceDeadline);
                if (A.PendingVoice == TEXT("ReactorOnline")) A.StartupStep = INDEX_NONE;
                A.PendingVoice = NAME_None;
            }
        }
        A.StatusLines.RemoveAll([Now](const auto& Queued) { return Now > Queued.Deadline; });
        // Warnings and pilot commands go first. Then the power-on report, one line at a time, ahead of
        // the ammunition lines, which the October table gives lower priority and no queue timeout.
        // Ella's status reports come last, and any of the others cuts one short.
        constexpr int32 StartupLineCount = UE_ARRAY_COUNT(CockpitStartupLines);
        const bool bReportDue = A.StartupStep >= 1 && A.StartupStep <= StartupLineCount;
        const bool bAhead = !A.PendingVoice.IsNone() || bReportDue || !A.PendingGaussVoice.IsNone();
        const bool bCockpitBusy = CockpitAlertVoice && CockpitAlertVoice->IsPlaying() && !(A.StatusVoicePlaying && bAhead);
        const bool bVoiceFree = (!TargetVoice || !TargetVoice->IsPlaying()) && !bCockpitBusy;
        if (bVoiceFree && A.PendingVoice.IsNone() && bReportDue)
        {
            PlayCockpitAlert(CockpitStartupLines[A.StartupStep - 1], true, .325462f); // Betty event gain, -9.75 dB
            A.StartupStep = A.StartupStep < StartupLineCount ? A.StartupStep + 1 : INDEX_NONE;
            A.StatusVoicePlaying = false;
        }
        else
        {
            FName& Voice = A.PendingVoice.IsNone() ? A.PendingGaussVoice : A.PendingVoice;
            if (!Voice.IsNone() && bVoiceFree)
            {
                if (Voice == TEXT("ReactorOnline") && A.StartupStep == 0) A.StartupStep = 1;
                PlayCockpitAlert(Voice, true, .325462f); // Betty event gain, -9.75 dB
                Voice = NAME_None;
                A.StatusVoicePlaying = false;
            }
            else if (!A.StatusLines.IsEmpty() && bVoiceFree)
            {
                PlayCockpitAlert(A.StatusLines[0].Line, true, .325462f); // Betty event gain, -9.75 dB
                A.StatusLines.RemoveAt(0);
                A.StatusVoicePlaying = true;
            }
        }
    }
    else
    {
        if (WantsColdStart()) BeginColdStart();
        A.AwaitingRestart = bOffline || Systems.Power == ERangePower::Starting;
    }
    // The legs unlock once the last line of the report has finished.
    if (bColdStartActive && bOnline && A.StartupStep == INDEX_NONE && A.PendingVoice != TEXT("ReactorOnline") &&
        !A.AwaitingRestart && (!CockpitAlertVoice || !CockpitAlertVoice->IsPlaying()))
        ReleaseColdStart(TEXT("report complete"));
    A.Listening = true;
    A.Critical = bCritical;
    A.Overheated = bOverheated;
    A.Override = bHeatOverride;
    A.Offline = bOffline;
}
