#include "RangeDuelDrill.h"
#include "RangeDuelWalker.h"
#include "RangeDuelJoin.h"
#include "RangePilotProfile.h"
#include "RangeDuelGameMode.h"
#include "RangeDuelGameState.h"
#include "RangeDuelController.h"
#include "RangeDuelFit.h"
#include "RangeHangar.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "TimerManager.h"
#include "UnrealClient.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"

#if !UE_BUILD_SHIPPING
#include "RangeDuelResultsInputCheck.inl"
#endif

namespace
{
const FString& DrillRole()
{
    static const FString Role = [] { FString Value; FParse::Value(FCommandLine::Get(),TEXT("DuelDrill="),Value); return Value; }();
    return Role;
}
bool RematchTrial() { return FParse::Param(FCommandLine::Get(),TEXT("DuelRematch")); }
// After its rematch the Shooter stays to see its opponent leave and a fresh pilot start a new 0-0 pairing.
bool RejoinTrial() { return FParse::Param(FCommandLine::Get(),TEXT("DuelRejoin")); }
// The Shooter launches one stock LRM salvo after locking, then keeps its sight and mech moving while it flies.
bool MissileTrial() { return FParse::Param(FCommandLine::Get(),TEXT("DuelMissile")); }
bool SeriesTrial()
{
    static const bool Enabled = FParse::Param(FCommandLine::Get(),TEXT("DuelSeries"));
    return Enabled;
}
bool SeriesExitTrial()
{
    static const bool Enabled = FParse::Param(FCommandLine::Get(),TEXT("DuelSeriesExit"));
    return Enabled;
}
struct FSeriesTrial
{
    TArray<uint8> Fit;
    int32 Pairing = 0;
    int32 LastAimRound = 0;
    double ResultSeenAt = -1.;
    bool SawDraw = false, SawWin = false, SawSingleVote = false, Voted = false, Captured = false, Returning = false;
};
FSeriesTrial Series;
struct FMissileSalvo
{
    int32 Group = 0;
    double FiredAt = -1.;
};
FMissileSalvo MissileSalvo;
struct FRematchTrial
{
    uint32 FirstPawn = 0;
    bool SawLoss = false, BothFresh = false;
    double ReadyAge = 0.;
    TOptional<FVector> AimPoint;
    // The first decided round as this pilot saw it, and whether a restart countdown was shown.
    FString Decided;
    int32 Pairing = 0;
    bool SawCountdown = false, Scored = false, SawDeparture = false;
    // Rejoin: the Target wounds the Shooter before leaving; the Shooter must then start the new pairing whole.
    bool Wounded = false;
    uint32 WoundedPawn = 0, FreshOther = 0;
    double FreshAge = 0.;
};
FRematchTrial Rematch;
bool Wounding() { return RejoinTrial() && DrillRole() == TEXT("Target") && Rematch.Scored; }
}
bool StartCanyonDuelSignInDrill(UWorld* World)
{
#if !UE_BUILD_SHIPPING
    if (Series.Returning && World && World->GetNetMode() == NM_Standalone)
    {
        // The hangar pauses the world. Sample the new local viewport from the application ticker after travel.
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(World, [World, Deadline = FPlatformTime::Seconds() + 15.](float)
        {
            const auto* PC = World->GetFirstPlayerController();
            const auto* Pilot = PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
            const bool Home = Pilot && Pilot->GetSystems().Page == ERangePage::Hangar &&
                Pilot->GetHangar() && Pilot->GetHangar()->GetPage() == EHangarPage::Home;
            if (!Home && FPlatformTime::Seconds() < Deadline) return true;
            UE_LOG(LogTemp,Display,TEXT("Duel drill %s | %s | standalone hangar home after result button"),
                Home ? TEXT("PASSED") : TEXT("FAILED"),*DrillRole());
            FPlatformMisc::RequestExitWithStatus(false,Home ? 0 : 1);
            return false;
        }),.1f);
        return false;
    }
    if (!World || DrillRole().IsEmpty() || !FParse::Param(FCommandLine::Get(),TEXT("DuelSignIn"))) return false;
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(World,[World]()
    {
        auto Pilot = TWeakObjectPtr<APlayerController>(World->GetFirstPlayerController());
        const FString Email = FPlatformMisc::GetEnvironmentVariable(TEXT("SWITCHYARD_DUEL_QA_EMAIL"));
        const FString Password = FPlatformMisc::GetEnvironmentVariable(TEXT("SWITCHYARD_DUEL_QA_PASSWORD"));
        FPlatformMisc::SetEnvironmentVar(TEXT("SWITCHYARD_DUEL_QA_EMAIL"),TEXT(""));
        FPlatformMisc::SetEnvironmentVar(TEXT("SWITCHYARD_DUEL_QA_PASSWORD"),TEXT(""));
        if (!Pilot.IsValid() || Email.IsEmpty() || Password.IsEmpty())
        {
            UE_LOG(LogTemp,Error,TEXT("Duel drill FAILED | QA sign-in configuration"));
            FPlatformMisc::RequestExitWithStatus(false,1);
            return;
        }
        RangePilotProfile::SignIn(Email,Password,FSimpleDelegate::CreateLambda([Pilot]()
        {
            if (RangePilotProfile::Phase() == RangePilotProfile::EPhase::SignedIn && Pilot.IsValid())
            {
                UE_LOG(LogTemp,Display,TEXT("Canyon duel QA signed in | joining through the hangar service"));
                RangeDuelJoin::Start(Pilot.Get());
            }
            else if (RangePilotProfile::Phase() == RangePilotProfile::EPhase::Guest)
            {
                UE_LOG(LogTemp,Error,TEXT("Duel drill FAILED | pilot sign-in"));
                FPlatformMisc::RequestExitWithStatus(false,1);
            }
        }));
    }));
    return true;
#else
    return false;
#endif
}
void ARangeDuelWalker::RunDrillControls()
{
#if !UE_BUILD_SHIPPING
    if (DrillRole().IsEmpty()) return;
    auto* Other = Opponent();
    if (!Other || !Other->ReadyForCombat()) return;
    FString LocalLabel, RemoteLabel;
    if (!bDrillSawStockPort && FParse::Value(FCommandLine::Get(),TEXT("DuelDrillFit="),LocalLabel) &&
        FParse::Value(FCommandLine::Get(),TEXT("DuelDrillPeer="),RemoteLabel) && HasRangeArt() && Other->HasRangeArt() &&
        LocalLabel.Equals(UTF8_TO_TCHAR(Arsenal.GetLoadout().Chassis().StockLabel), ESearchCase::IgnoreCase) &&
        RemoteLabel.Equals(UTF8_TO_TCHAR(Other->GetArsenal().GetLoadout().Chassis().StockLabel), ESearchCase::IgnoreCase))
    {
        bDrillSawStockPort = true;
        UE_LOG(LogTemp,Display,TEXT("Duel stock pair | local=%s remote=%s"),*LocalLabel,*RemoteLabel);
    }
    if (!bDrillSawStockPort && FParse::Param(FCommandLine::Get(),TEXT("DuelStalker")) &&
        IsStalker() && Other->IsStalker() && HasRangeArt() && Other->HasRangeArt() &&
        Arsenal.GetLoadout().WeaponCount() == 10 && Other->GetArsenal().GetLoadout().WeaponCount() == 10)
    {
        bDrillSawStockPort = true;
        UE_LOG(LogTemp, Display, TEXT("Duel stock port | both Stalker cockpits, hulls and ten-weapon fits reconstructed"));
    }
    const bool Shooter = DrillRole() == TEXT("Shooter");
    bool ShortVolley = false;
    if (SeriesTrial())
    {
        const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
        if (!Board || !Board->IsPaired() || Board->GetPairing() != Series.Pairing || Board->GetRound() == 1) return;
        if (Series.LastAimRound != Board->GetRound())
        {
            Rematch.AimPoint.Reset();
            Series.LastAimRound = Board->GetRound();
        }
        // Let the first clock draw, deliver one flank volley in round two, then aim to eliminate in round three.
        ShortVolley = Board->GetRound() == 2;
    }
    if (!Shooter && !Wounding())
    {
        if (RematchTrial() || MissileTrial()) return;
        DriveInput = DrillAge >= 2.4 && DrillAge < 6.3 ? .36f : 0.f;
        SteerInput = DrillAge >= 2.4 && DrillAge < 6.3 ? .43f : 0.f;
        DesiredYaw = float(18.*FMath::Sin(DrillAge*1.15));
        return;
    }
    bArmLocked = true; bInvertArmLock = false;
    if (GetSelectedContact() != Other && CanSeePilot(Other)) SetContact(Other);
    if (MissileTrial())
    {
        if (!MissileSalvo.Group)
            for (int32 Mount = 0; Mount < int32(TimberWolf::Hardpoints.size()) && !MissileSalvo.Group; ++Mount)
                if (TimberWolf::IsGuidedRack(Arsenal.MountedWeapon(Mount)))
                    for (int32 Group = 1; Group <= 6; ++Group)
                        if (Arsenal.Groups.Has(Mount,Group)) { MissileSalvo.Group = Group; break; }
        // Hold the hull until the rack locks and launch once. Afterwards keep the sight sweeping a little across the
        // target and the mech driving, so every later command and view differs from those at launch.
        const bool Launched = MissileSalvo.FiredAt >= 0.;
        const FRotator Want = (Other->GetRegionCenter(MechChassis::ERegion::Hull)-GetSightOrigin()).Rotation();
        const FRotator SightNow = GetSightDirection().Rotation();
        DesiredYaw = TorsoYaw + float(FMath::FindDeltaAngleDegrees(SightNow.Yaw,Want.Yaw)) + (Launched ? float(1.2*FMath::Sin(DrillAge*3.1)) : 0.f);
        DesiredPitch = Pitch + float(FMath::FindDeltaAngleDegrees(SightNow.Pitch,Want.Pitch));
        DriveInput = Launched ? .3f : 0.f;
        SteerInput = Launched ? .25f : 0.f;
        if (MissileSalvo.Group && !Launched && LockFraction >= 1.f && DrillAge >= 1.)
        {
            PressGroup(MissileSalvo.Group-1);
            MissileSalvo.FiredAt = DrillAge;
            UE_LOG(LogTemp,Display,TEXT("Duel missile drill | locked | launching group %d at command %d"),MissileSalvo.Group,Sequence);
        }
        else if (MissileSalvo.Group && (HeldFireSlots >> (MissileSalvo.Group-1) & 1u)) ReleaseGroup(MissileSalvo.Group-1);
        return;
    }
    FVector Goal = Other->GetRegionCenter(MechChassis::ERegion::LeftTorso);
    if (RematchTrial() && !Rematch.SawLoss && !ShortVolley)
    {
        if (!Rematch.AimPoint.IsSet() && DrillAge >= .7)
        {
            const FVector Center = Other->GetRegionCenter(MechChassis::ERegion::Cockpit);
            const FVector Eye = GetSightOrigin();
            const FVector Side = FVector::CrossProduct(FVector::UpVector,(Center-Eye).GetSafeNormal()).GetSafeNormal();
            for (const auto Wanted : {MechChassis::ERegion::Cockpit,MechChassis::ERegion::Hull})
            {
                for (int32 Z=-6; Z<=6 && !Rematch.AimPoint.IsSet(); ++Z)
                    for (int32 Y=-4; Y<=4; ++Y)
                    {
                        const FVector Ray = (Center+FVector::UpVector*(Z*45.)+Side*(Y*35.)-Eye).GetSafeNormal();
                        const auto Hit = ARangeDuelGameMode::SceneTrace(GetWorld(),Eye,Eye+Ray*80000.,this);
                        if (Hit.Walker == Other && Hit.Region == Wanted) { Rematch.AimPoint = Hit.Point; break; }
                    }
                if (Rematch.AimPoint.IsSet()) break;
            }
        }
        Goal = Rematch.AimPoint.Get(Other->GetRegionCenter(MechChassis::ERegion::Hull));
    }
    const FVector Aim = Goal - GetSightOrigin();
    const FRotator R = Aim.Rotation();
    DesiredYaw = float(FMath::FindDeltaAngleDegrees(GetActorRotation().Yaw,R.Yaw));
    DesiredPitch = float(R.Pitch);
    if (RematchTrial())
    {
        const auto Current = GetSightDirection().Rotation();
        DesiredYaw = TorsoYaw + float(FMath::FindDeltaAngleDegrees(Current.Yaw,R.Yaw));
        DesiredPitch = Pitch + float(FMath::FindDeltaAngleDegrees(Current.Pitch,R.Pitch));
    }
    const bool Gauss = FParse::Param(FCommandLine::Get(),TEXT("DuelGauss"));
    const bool Down = ShortVolley ? DrillAge >= 2. && DrillAge < 2.3 : Wounding() ? DrillAge >= 1. && !Rematch.Wounded : RematchTrial() ? DrillAge >= 2. && !Rematch.SawLoss :
        DrillAge >= 2. && DrillAge < 8. && (!Gauss || FMath::Fmod(DrillAge-2.,4.) < 1.2);
    if (Down && !(HeldFireSlots & 1u)) PressGroup(0);
    if (!Down) ReleaseGroup(0);
#endif
}
#if !UE_BUILD_SHIPPING
void ARangeDuelWalker::CheckSeriesDrill(float Seconds)
{
    const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
    DrillAge += Seconds;
    if (!Board || !GetPlayerState() || Series.Returning) return;
    auto* PC = Cast<ARangeDuelController>(GetController());
    if (!PC) return;
    if (!Board->IsPaired())
    {
        if (SeriesExitTrial() && Series.SawSingleVote && Board->IsMatchFinished() &&
            PC->GetResultsPairing() == Series.Pairing && !Board->IsRematchReady(GetPlayerState()->GetPlayerId()))
        {
            Series.Returning = ClickDuelResultButton(*PC, TEXT("DuelResults.Hangar"));
            if (Series.Returning) UE_LOG(LogTemp,Display,TEXT("Duel series survivor left from preserved result"));
        }
        return;
    }
    if (!Series.Pairing && ReadyForCombat())
    {
        Series.Pairing = Board->GetPairing();
        Series.Fit = InstalledFit;
    }
    const bool Shooter = DrillRole() == TEXT("Shooter");
    if (Board->GetPairing() == Series.Pairing && Board->HasRoundDecision())
    {
        const FString Outcome = Board->Outcome(GetPlayerState());
        if (Board->GetRound() == 1 && Outcome == TEXT("draw")) Series.SawDraw = true;
        if (Board->GetRound() == 2 && Outcome == (Shooter ? TEXT("won") : TEXT("lost"))) Series.SawWin = true;
    }
    const auto& Final = Board->GetMatchResult();
    if (Final.Pairing == Series.Pairing && Final.Pairing != 0)
    {
        const int32 Id = GetPlayerState()->GetPlayerId();
        const auto* Me = Final.Pilots.FindByPredicate([Id](const auto& Row){ return Row.PlayerId == Id; });
        if (!Me || Final.Pilots.Num() != 2 || PC->GetResultsPairing() != Final.Pairing) return;
        const auto& Peer = Final.Pilots[0].PlayerId == Id ? Final.Pilots[1] : Final.Pilots[0];
        if (Series.ResultSeenAt < 0.)
        {
            const bool Valid = Series.SawDraw && Series.SawWin && Final.Draws == 1 &&
                FMath::Max(Final.WinsA,Final.WinsB) == 2 && FMath::Min(Final.WinsA,Final.WinsB) == 0 &&
                (Me->Team == Final.Winner) == Shooter &&
                (Shooter ? (Me->Damage > 0.f && Peer.Damage == 0.f) : (Peer.Damage > 0.f && Me->Damage == 0.f));
            UE_LOG(LogTemp,Display,TEXT("Duel series result | pairing=%d wins=%d-%d draws=%d pilot0=%.3f pilot1=%.3f"),
                Final.Pairing,Final.WinsA,Final.WinsB,Final.Draws,Final.Pilots[0].Damage,Final.Pilots[1].Damage);
            if (!Valid)
            {
                UE_LOG(LogTemp,Error,TEXT("Duel drill FAILED | series result or preceding round"));
                bDrillReported = true;
                FPlatformMisc::RequestExitWithStatus(false,1);
                return;
            }
            Series.ResultSeenAt = GetWorld()->GetTimeSeconds();
            PC->ServerRequestRematch(Final.Pairing - 1);
        }
        const double Age = GetWorld()->GetTimeSeconds() - Series.ResultSeenAt;
        if (!Series.Captured && Age >= .8)
        {
            FString Picture;
            if (FParse::Value(FCommandLine::Get(),TEXT("DuelPicture="),Picture)) FScreenshotRequest::RequestScreenshot(Picture,true,false);
            Series.Captured = true;
        }
        const bool Solo = Shooter ? Board->IsRematchReady(Id) && !Board->IsRematchReady(Peer.PlayerId)
                                  : !Board->IsRematchReady(Id) && Board->IsRematchReady(Peer.PlayerId);
        if (Solo && !Series.SawSingleVote && Shooter) PC->ServerRequestRematch(Final.Pairing);
        Series.SawSingleVote |= Solo;
        if (!Series.Voted && (Shooter ? Age >= 1. : Solo && Age >= ARangeDuelGameMode::RespawnDelay + 1.))
        {
            if (SeriesExitTrial() && !Shooter)
            {
                Series.Returning = ClickDuelResultButton(*PC, TEXT("DuelResults.Hangar"));
            }
            else if (ClickDuelResultButton(*PC, TEXT("DuelResults.Rematch")))
            {
                Series.Voted = true;
            }
        }
    }
    auto* Other = Opponent();
    if (Series.Pairing != 0 && Board->GetPairing() > Series.Pairing && ReadyForCombat() && Other && Other->ReadyForCombat())
    {
        const bool Passed = Series.SawSingleVote && Series.Voted && Board->IsFresh() && !Board->IsMatchFinished() &&
            Board->SecondsToRestart() < 0 && InstalledFit == Series.Fit && !ARangeDuelGameMode::IsDamaged(*this) &&
            !ARangeDuelGameMode::IsDamaged(*Other);
        UE_LOG(LogTemp,Display,TEXT("Duel drill %s | %s | first to two, solo vote held, fit carried, rematch | %s"),
            Passed ? TEXT("PASSED") : TEXT("FAILED"),*DrillRole(),*Board->Summary());
        bDrillReported = true;
        // The runner closes both clients only after they have each checked the opening.
        if (!Passed) FPlatformMisc::RequestExitWithStatus(false,1);
    }
}
#endif

void ARangeDuelWalker::CheckDrill(float Seconds)
{
#if !UE_BUILD_SHIPPING
    if (DrillRole().IsEmpty() || bDrillReported) return;
    if (SeriesTrial()) { CheckSeriesDrill(Seconds); return; }
    auto* Other = Opponent();
    const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
    if (DrillRole() == TEXT("Fresh"))
    {
        // A pilot joining after a departure must start a clean 0-0 pairing against a whole opponent. Hold it for
        // 1.5 s on one opponent mech, so the survivor's old mech cannot pass for its fresh one.
        DrillAge += Seconds;
        const bool Now = Board && Board->IsFresh() && Board->Outcome(GetPlayerState()) == TEXT("playing") &&
            ReadyForCombat() && Other && Other->ReadyForCombat() && !ARangeDuelGameMode::IsDamaged(*this) &&
            !ARangeDuelGameMode::IsDamaged(*Other);
        Rematch.FreshAge = Now && Other->GetUniqueID() == Rematch.FreshOther ? Rematch.FreshAge + Seconds : 0.;
        Rematch.FreshOther = Other ? Other->GetUniqueID() : 0;
        const bool Clean = Rematch.FreshAge >= 1.5;
        if (!Clean && DrillAge < 60.) return;
        UE_LOG(LogTemp,Display,TEXT("Duel drill %s | Fresh | %s"),Clean ? TEXT("PASSED") : TEXT("FAILED"),Board ? *Board->Summary() : TEXT("no scoreboard"));
        bDrillReported = true;
        // A passing newcomer stays seated while the survivor holds its own clean opening; the runner closes it.
        if (!Clean) FPlatformMisc::RequestExitWithStatus(false,1);
        return;
    }
    if (RematchTrial())
    {
        if (!Rematch.FirstPawn) Rematch.FirstPawn = GetUniqueID();
        DrillAge += Seconds;
        Rematch.SawLoss |= Damage.IsMechDestroyed() || (Other && Other->Damage.IsMechDestroyed());
        if (Board)
        {
            const FString Outcome = Board->Outcome(GetPlayerState());
            Rematch.SawCountdown |= Board->SecondsToRestart() > 0;
            if (Rematch.Decided.IsEmpty() && (Outcome == TEXT("won") || Outcome == TEXT("lost") || Outcome == TEXT("draw")))
            {
                Rematch.Decided = Outcome;
                Rematch.Pairing = Board->GetPairing();
                UE_LOG(LogTemp,Display,TEXT("Duel score seen | %s | %s | next round in %d"),*Board->Summary(),*Outcome,Board->SecondsToRestart());
            }
        }
        Rematch.BothFresh |= Rematch.SawLoss && GetUniqueID()!=Rematch.FirstPawn && Other && Other->ReadyForCombat() &&
            !Damage.IsMechDestroyed() && !Other->Damage.IsMechDestroyed();
        if (Rematch.BothFresh) Rematch.ReadyAge += Seconds;
        if (!Rematch.Scored)
        {
            if (Rematch.ReadyAge < 1. && DrillAge < 55.) return;
            // The Shooter's fire decides round one; both pilots must agree on the result and see round two begin.
            const bool Attributed = Rematch.Decided == (DrillRole() == TEXT("Shooter") ? TEXT("won") : TEXT("lost")) && Rematch.SawCountdown &&
                Board && Board->GetPairing() == Rematch.Pairing && Board->GetRound() == 2 && Board->Outcome(GetPlayerState()) == TEXT("playing");
            const bool Passed = Rematch.BothFresh && Attributed;
            Rematch.Scored = Passed;
            if (!Passed || !RejoinTrial())
            {
                UE_LOG(LogTemp,Display,TEXT("Duel drill %s | %s | observed destruction=%d | both replacement mechs ready=%d | round=%s countdown=%d | %s"),
                    Passed ? TEXT("PASSED") : TEXT("FAILED"),*DrillRole(),int(Rematch.SawLoss),int(Rematch.BothFresh),
                    *Rematch.Decided,int(Rematch.SawCountdown),Board ? *Board->Summary() : TEXT("no scoreboard"));
                bDrillReported = true;
                FPlatformMisc::RequestExitWithStatus(false,Passed ? 0 : 1);
                return;
            }
            UE_LOG(LogTemp,Display,TEXT("Duel rematch scored | %s | rejoin stage"),*Board->Summary());
            DrillAge = 0.;
        }
        if (DrillRole() == TEXT("Target"))
        {
            // Wound the Shooter, then leave it behind as the damaged survivor.
            Rematch.Wounded |= Other && ARangeDuelGameMode::IsDamaged(*Other);
            if (!Rematch.Wounded && DrillAge < 40.) return;
            UE_LOG(LogTemp,Display,TEXT("Duel drill %s | Target | wounded the survivor=%d | leaving | %s"),
                Rematch.Wounded ? TEXT("PASSED") : TEXT("FAILED"),int(Rematch.Wounded),Board ? *Board->Summary() : TEXT("no scoreboard"));
            bDrillReported = true;
            FPlatformMisc::RequestExitWithStatus(false,Rematch.Wounded ? 0 : 1);
            return;
        }
        if (!Rematch.SawDeparture && Board && Board->IsPaired() && ARangeDuelGameMode::IsDamaged(*this))
        {
            Rematch.Wounded = true;
            Rematch.WoundedPawn = GetUniqueID();
        }
        Rematch.SawDeparture |= Board && !Board->IsPaired();
        // The new pairing: 0-0, round one, no inherited countdown, and the survivor in a new, undamaged, cool mech.
        const bool Fresh = Rematch.SawDeparture && Board && Board->IsFresh() && Board->GetPairing() > Rematch.Pairing &&
            Board->SecondsToRestart() < 0 && Other && Other->ReadyForCombat() && ReadyForCombat();
        const bool Whole = GetUniqueID() != Rematch.WoundedPawn && !ARangeDuelGameMode::IsDamaged(*this) &&
            !Damage.IsMechDestroyed() && GetHeatFraction() < .01f;
        // Hold the clean opening for 5 s: no late damage may arrive, and the newcomer confirms it before this pilot leaves.
        Rematch.FreshAge = Rematch.Wounded && Fresh && Whole ? Rematch.FreshAge + Seconds : 0.;
        const bool Passed = Rematch.FreshAge >= 5.;
        if (!Passed && DrillAge < 90.) return;
        UE_LOG(LogTemp,Display,TEXT("Duel drill %s | %s | wounded survivor=%d departure=%d | fresh pairing=%d whole=%d | %s"),
            Passed ? TEXT("PASSED") : TEXT("FAILED"),*DrillRole(),int(Rematch.Wounded),int(Rematch.SawDeparture),int(Fresh),int(Whole),
            Board ? *Board->Summary() : TEXT("no scoreboard"));
        bDrillReported = true;
        FPlatformMisc::RequestExitWithStatus(false,Passed ? 0 : 1);
        return;
    }
    if (DrillAge == 0. && (!Other || !Other->ReadyForCombat()))
    {
        if (GetWorld()->GetTimeSeconds() < 110.) return;
        UE_LOG(LogTemp,Error,TEXT("Duel drill FAILED | waiting for both fits"));
        FPlatformMisc::RequestExitWithStatus(false,1);
        bDrillReported = true;
        return;
    }
    DrillAge += Seconds;
    const bool ShootingPilot = DrillRole() == TEXT("Shooter");
    const bool FirstIncoming = !bDrillSawIncoming && !GetIncomingArcs().IsEmpty();
    bDrillSawIncoming |= FirstIncoming;
    if ((ShootingPilot && DrillAge >= 5. && DrillAge - Seconds < 5.) || (!ShootingPilot && FirstIncoming))
    {
        FString Picture;
        if (FParse::Value(FCommandLine::Get(),TEXT("DuelPicture="),Picture))
            FScreenshotRequest::RequestScreenshot(Picture,false,false);
    }
    const auto* Victim = DrillRole() == TEXT("Shooter") ? Other : this;
    if (DrillRole() == TEXT("Target") && FParse::Param(FCommandLine::Get(),TEXT("DuelBookmarkTrial")) &&
        DrillAge >= 6. && DrillAge - Seconds < 6.)
    {
        if (auto* PC = Cast<APlayerController>(GetController()))
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::U,IE_Pressed,1.f));
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::U,IE_Released,0.f));
        }
    }
    if (Victim)
    {
        for (auto Part : MechChassis::AllRegions)
            bDrillSawArmor |= Victim->GetDamageModel().GetArmorFraction(Part,false) < .999f &&
                Victim->GetDamageModel().Definition().Regions[int(Part)].MaxFrontArmor() > 0.f;
    }
    const bool Confirm = ShootingPilot ? SeenArm != 0 || SeenTorso != 0 : bDrillSawIncoming;
    if (DrillAge < (MissileTrial() ? 14. : 10.)) return;
    FString RequestedFit;
    const bool CheckFits = FParse::Param(FCommandLine::Get(),TEXT("DuelStalker")) ||
        FParse::Value(FCommandLine::Get(),TEXT("DuelDrillFit="),RequestedFit);
    const bool Passed = (!CheckFits || bDrillSawStockPort) && bDrillSawArmor && Confirm && NetPose.Ack > 0 &&
        (!MissileTrial() || DrillRole() != TEXT("Shooter") || MissileSalvo.FiredAt >= 0.);
    UE_LOG(LogTemp,Display,TEXT("Duel drill %s | %s | acknowledged=%d armor=%d hitFeedback=%d"),
        Passed ? TEXT("PASSED") : TEXT("FAILED"),*DrillRole(),NetPose.Ack,int(bDrillSawArmor),int(Confirm));
    bDrillReported = true;
    FPlatformMisc::RequestExitWithStatus(false,Passed ? 0 : 1);
#endif
}

#if !UE_BUILD_SHIPPING
namespace
{
// The paired lethal trade fixture: two client-less pilots on the host, each holding a laser group on the other.
constexpr uint8 TradeLockedArms = 1, TradeTracking = 4; // FRangeDuelInput flags, as in RangeDuelWalker.cpp
struct FTradeFixtureState
{
    TWeakObjectPtr<ARangeDuelWalker> Seats[2];
    int32 Seq = 0;
    double StartedAt = -1., AdmittedAt = -1.;
    bool Recorded = false, Destroyed[2] = {false, false}, Landed[2] = {false, false};
    FString Region[2];
    bool Reported = false;
};
FTradeFixtureState TradeFixture;
bool TradeBeamBurning(const TimberWolf::FArsenal& Arsenal, int32 Mount)
{
    const auto Weapon = Arsenal.MountedWeapon(Mount);
    return Weapon && TimberWolf::WeaponDefinition(*Weapon).Delivery == Armory::EDelivery::Beam &&
        Arsenal.Cycles[Mount].BurnLeft > ARangeDuelGameMode::Step;
}
void FinishTradeFixture(const FString& Verdict, int32 Status)
{
    UE_LOG(LogTemp,Display,TEXT("Duel trade fixture | %s"),*Verdict);
    TradeFixture.Reported = true;
    FPlatformMisc::RequestExitWithStatus(false,Status);
}
}
#endif
FString ARangeDuelWalker::TradeFixtureOrder()
{
#if !UE_BUILD_SHIPPING
    FString Order;
    FParse::Value(FCommandLine::Get(),TEXT("DuelTradeFixture="),Order);
    Order.ToUpperInline();
    return Order == TEXT("AB") || Order == TEXT("BA") ? Order : FString();
#else
    return FString();
#endif
}
TArray<ARangeDuelWalker*> ARangeDuelWalker::SpawnTradeFixture(UWorld& World, const FVector& SeatA, const FVector& SeatB)
{
    TArray<ARangeDuelWalker*> HostOrder;
#if !UE_BUILD_SHIPPING
    const FString Order = TradeFixtureOrder();
    if (Order.IsEmpty()) return HostOrder;
    const FVector Seats[2] = {SeatA, SeatB};
    for (int32 Seat = 0; Seat < 2; ++Seat)
    {
        FActorSpawnParameters Spawn;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        const FRotator Facing(0., (Seats[1-Seat]-Seats[Seat]).Rotation().Yaw, 0.);
        auto* Pilot = World.SpawnActor<ARangeDuelWalker>(StaticClass(),Seats[Seat],Facing,Spawn);
        auto* State = World.SpawnActor<APlayerState>();
        if (!Pilot || !State) continue;
        // A player state lets the real scoreboard pair the two and decide the round.
        State->SetPlayerName(Seat ? TEXT("Seat B") : TEXT("Seat A"));
        Pilot->SetPlayerState(State);
        Pilot->ServerSecondSeat = Seat == 1;
        // The packed fit a client would send, with group one holding only the beam lasers.
        auto Groups = Pilot->Arsenal.Groups;
        int32 Lasers = 0;
        for (int32 Mount = 0; Mount < int32(TimberWolf::Hardpoints.size()); ++Mount)
        {
            const auto Weapon = Pilot->Arsenal.MountedWeapon(Mount);
            const bool Beam = Weapon && TimberWolf::WeaponDefinition(*Weapon).Delivery == Armory::EDelivery::Beam;
            Groups.Members[Mount] = static_cast<std::uint8_t>(Beam ? 1u : 0u);
            Lasers += Beam ? 1 : 0;
        }
        Groups.Chained = 0;
        Pilot->InstalledFit = RangeDuelFit::Pack(Pilot->Arsenal.GetLoadout(),Groups);
        Pilot->Install(Pilot->InstalledFit);
        TradeFixture.Seats[Seat] = Pilot;
        UE_LOG(LogTemp,Display,TEXT("Duel trade fixture | %s | %s | %d lasers in group one"),*State->GetPlayerName(),Pilot->GetChassisLabel(),Lasers);
    }
    ARangeDuelWalker* A = TradeFixture.Seats[0].Get();
    ARangeDuelWalker* B = TradeFixture.Seats[1].Get();
    if (!A || !B) return HostOrder;
    // Paired up front, so the host's fresh-pair step sees an existing pairing and keeps both client-less pilots.
    if (auto* Board = World.GetGameState<ARangeDuelGameState>()) Board->Pair(A->GetPlayerState(),B->GetPlayerState());
    HostOrder = Order == TEXT("AB") ? TArray<ARangeDuelWalker*>{A,B} : TArray<ARangeDuelWalker*>{B,A};
    UE_LOG(LogTemp,Display,TEXT("Duel trade fixture | order=%s | the host steps %s first"),*Order,Order == TEXT("AB") ? TEXT("Seat A") : TEXT("Seat B"));
#endif
    return HostOrder;
}
void ARangeDuelWalker::TradeFixtureBeforeStep(double Now)
{
#if !UE_BUILD_SHIPPING
    ARangeDuelWalker* Pilots[2] = {TradeFixture.Seats[0].Get(),TradeFixture.Seats[1].Get()};
    if (TradeFixture.Reported || !Pilots[0] || !Pilots[1]) return;
    if (TradeFixture.StartedAt < 0.) TradeFixture.StartedAt = Now;
    for (int32 Seat = 0; Seat < 2; ++Seat)
    {
        // Each pilot holds its laser group on the other's hull through the host's normal command path.
        auto* Pilot = Pilots[Seat];
        const FRotator Want = (Pilots[1-Seat]->GetRegionCenter(MechChassis::ERegion::Hull)-Pilot->GetSightOrigin()).Rotation();
        const FRotator Sight = Pilot->GetSightDirection().Rotation();
        FRangeDuelInput Command;
        Command.Seq = ++TradeFixture.Seq;
        Command.ViewTime = float(Now);
        Command.AimYaw = Pilot->TorsoYaw + float(FMath::FindDeltaAngleDegrees(Sight.Yaw,Want.Yaw));
        Command.AimPitch = Pilot->Pitch + float(FMath::FindDeltaAngleDegrees(Sight.Pitch,Want.Pitch));
        Command.Held = 1;
        Command.Flags = TradeLockedArms | TradeTracking;
        Command.Tracked = Pilots[1-Seat];
        Pilot->Received.Add(Command);
    }
    if (TradeFixture.AdmittedAt >= 0.) return;
    // Admit this authority tick only when, at its start, both pilots are alive with an online laser burning on the
    // other and each has already damaged the other.
    bool Admit = true;
    for (int32 Seat = 0; Seat < 2; ++Seat)
    {
        bool Burning = false;
        for (int32 Mount = 0; Mount < Pilots[Seat]->MuzzleSockets.Num(); ++Mount)
            Burning |= Pilots[Seat]->MountOnline(Mount) && TradeBeamBurning(Pilots[Seat]->Arsenal,Mount);
        Admit &= Burning && !Pilots[Seat]->Damage.IsMechDestroyed() && ARangeDuelGameMode::IsDamaged(*Pilots[1-Seat]);
    }
    if (!Admit)
    {
        if (Now - TradeFixture.StartedAt > 40.) FinishTradeFixture(TEXT("FAILED | no tick with both lasers burning on each other in 40 s"),1);
        return;
    }
    // Leave both lethal sections (centre torso and cockpit) below one laser sample on both pilots, so each pilot's
    // accepted sample in this tick is lethal wherever on them it lands.
    for (auto* Pilot : Pilots)
        for (const auto Part : {MechChassis::ERegion::Hull, MechChassis::ERegion::Cockpit})
        {
            const auto& Health = Pilot->Damage.GetHealth(Part);
            Pilot->ApplyWeaponDamage(Part,Health.FrontArmor + Health.Structure - .01f,MechChassis::EArmorFacing::Front);
        }
    TradeFixture.AdmittedAt = Now;
    UE_LOG(LogTemp,Display,TEXT("Duel trade fixture | admitted tick %.4f | both alive, lasers online and burning on each other | hull %.3f/%.3f cockpit %.3f/%.3f"),
        Now,Pilots[0]->Damage.GetHealth(MechChassis::ERegion::Hull).Structure,Pilots[1]->Damage.GetHealth(MechChassis::ERegion::Hull).Structure,
        Pilots[0]->Damage.GetHealth(MechChassis::ERegion::Cockpit).Structure,Pilots[1]->Damage.GetHealth(MechChassis::ERegion::Cockpit).Structure);
#endif
}
void ARangeDuelWalker::TradeFixtureAfterStep(const ARangeDuelGameMode& Mode)
{
#if !UE_BUILD_SHIPPING
    ARangeDuelWalker* Pilots[2] = {TradeFixture.Seats[0].Get(),TradeFixture.Seats[1].Get()};
    if (TradeFixture.Reported || TradeFixture.AdmittedAt < 0.) return;
    if (!TradeFixture.Recorded)
    {
        // The admitted tick has just run: who fell in it, and did each pilot's own sample land on the other?
        const double Now = Pilots[0] ? Pilots[0]->GetWorld()->GetTimeSeconds() : 0.;
        for (int32 Seat = 0; Seat < 2; ++Seat)
        {
            TradeFixture.Destroyed[Seat] = !Pilots[Seat] || Pilots[Seat]->Damage.IsMechDestroyed();
            const auto& Shot = Pilots[Seat] ? Pilots[Seat]->LastShot : FRangeShot{};
            TradeFixture.Landed[Seat] = Pilots[Seat] && Shot.Time == Now && Shot.Victim == Pilots[1-Seat];
            TradeFixture.Region[Seat] = TradeFixture.Landed[Seat] ? FString(UTF8_TO_TCHAR(MechChassis::GetRegionName(Shot.Damage.Region))) : FString(TEXT("none"));
        }
        TradeFixture.Recorded = true;
    }
    const auto* Board = Mode.GetGameState<ARangeDuelGameState>();
    const FString Outcome = Board ? Board->Outcome(nullptr) : FString();
    if (Outcome == TEXT("pending") && Mode.SimulationTime() - TradeFixture.AdmittedAt < 1.5) return;
    const bool BothFell = TradeFixture.Destroyed[0] && TradeFixture.Destroyed[1];
    const bool OneFell = TradeFixture.Destroyed[0] != TradeFixture.Destroyed[1];
    const FString Order = TradeFixtureOrder();
    const int32 First = Order == TEXT("AB") ? 0 : 1;
    FString Verdict = BothFell ? TEXT("TRADE: both same-tick lethal samples landed") :
        OneFell ? FString::Printf(TEXT("SEAT-ORDER WIN: %s, stepped %s, survived"), TradeFixture.Destroyed[0] ? TEXT("Seat B") : TEXT("Seat A"),
            (TradeFixture.Destroyed[0] ? 1 : 0) == First ? TEXT("first") : TEXT("second")) : TEXT("INCONCLUSIVE: neither fell");
    FinishTradeFixture(FString::Printf(TEXT("order=%s | Seat A destroyed=%d landed=%d on %s | Seat B destroyed=%d landed=%d on %s | %s | %s"),
        *Order,int(TradeFixture.Destroyed[0]),int(TradeFixture.Landed[0]),*TradeFixture.Region[0],int(TradeFixture.Destroyed[1]),int(TradeFixture.Landed[1]),*TradeFixture.Region[1],
        Board ? *Board->Summary() : TEXT("no scoreboard"),*Verdict), BothFell ? 0 : OneFell ? 2 : 1);
#endif
}
