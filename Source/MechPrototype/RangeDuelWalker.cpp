#include "RangeDuelWalker.h"
#include "RangeBoltFlight.h"
#include "RangeDuelGameMode.h"
#include "RangeDuelGameState.h"
#include "RangeDuelFit.h"
#include "RangeDuelJoin.h"
#include "RangeMechInventory.h"
#include "RangeNativeTimberWolf.h"
#include "TimberWolfMeshComponent.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Sound/SoundWave.h"

namespace
{
constexpr float DuelStep = float(ARangeDuelGameMode::Step);
constexpr float InterpolationDelay = .060f;
constexpr uint8 Locked = 1, DuelJetFlag = 2, Tracking = 4, Override = 8, TriggerEdge = 16;
constexpr TimberWolf::FSectionRounds TimberWolf::FArsenal::* DuelAmmoBins[] = {
    &TimberWolf::FArsenal::MGRounds, &TimberWolf::FArsenal::LRMRounds, &TimberWolf::FArsenal::AMSRounds,
    &TimberWolf::FArsenal::GaussRounds, &TimberWolf::FArsenal::SRMRounds, &TimberWolf::FArsenal::ClanGaussRounds,
    &TimberWolf::FArsenal::AC5Rounds, &TimberWolf::FArsenal::AC10Rounds, &TimberWolf::FArsenal::AC20Rounds, &TimberWolf::FArsenal::LB10XRounds, &TimberWolf::FArsenal::UltraAC5Rounds, &TimberWolf::FArsenal::AC2Rounds,
    &TimberWolf::FArsenal::StreakRounds, &TimberWolf::FArsenal::ClanStreakRounds};
// Both sizes of MG bin supply the same per-section pool in combat.
constexpr int UltraPoolCount = UE_ARRAY_COUNT(DuelAmmoBins) + Armory::AdditionalUltraFeeds.size();
// Three half-ton bin types share the full-size feed on the wire.
static_assert(UltraPoolCount + 3 + Armory::OctoberBins.size() == Armory::AmmoTypes.size());
constexpr int DuelAmmoPoolCount = UltraPoolCount + Armory::OctoberPoolCount;
TimberWolf::FSectionRounds& DuelAmmoPool(TimberWolf::FArsenal& Arsenal, int Index)
{
    constexpr int LegacyCount = UE_ARRAY_COUNT(DuelAmmoBins);
    if (Index >= UltraPoolCount) return Arsenal.OctoberRounds[Index - UltraPoolCount];
    return Index < LegacyCount ? Arsenal.*DuelAmmoBins[Index] : Arsenal.AdditionalUltraRounds[Index - LegacyCount];
}
bool Valid(const FRangeDuelInput& C)
{
    if (C.Views.Count > FRangeDuelPeerViews::MaxPeers) return false;
    for (int32 I = 0; I < C.Views.Count; ++I)
    {
        const auto& P = C.Views.Peers[I];
        if (P.PlayerId < 0 || !FMath::IsFinite(P.Time) || P.Time <= 0.f || !P.First || !P.Last || P.First == P.Last) return false;
        for (int32 J = 0; J < I; ++J) if (C.Views.Peers[J].PlayerId == P.PlayerId) return false;
    }
    return C.Seq > 0 && C.SelectionCommand >= 0 && C.SelectionCommand <= C.Seq
        && FMath::IsFinite(C.ViewTime) && FMath::IsFinite(C.AimYaw) && FMath::IsFinite(C.AimPitch)
        && FMath::Abs(C.AimYaw) <= 185.f && FMath::Abs(C.AimPitch) <= 90.f
        && FMath::Abs(int(C.Drive)) <= 100 && FMath::Abs(int(C.Turn)) <= 100
        && C.Held < 128 && C.Pressed < 128 && C.Flags < 32;
}
}
ARangeDuelWalker::ARangeDuelWalker()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    SetReplicateMovement(false);
    SetNetUpdateFrequency(30.f);
    SetMinNetUpdateFrequency(30.f);
}
void ARangeDuelWalker::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ARangeDuelWalker, NetPose);
    DOREPLIFETIME(ARangeDuelWalker, InstalledFit);
    DOREPLIFETIME(ARangeDuelWalker, Armor);
    DOREPLIFETIME(ARangeDuelWalker, Barrels);
    DOREPLIFETIME(ARangeDuelWalker, Flight);
    DOREPLIFETIME_CONDITION(ARangeDuelWalker, ServerHeat, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(ARangeDuelWalker, ServerShutdown, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(ARangeDuelWalker, ServerRounds, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(ARangeDuelWalker, ServerVisiblePilots, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(ARangeDuelWalker, ServerSensors, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(ARangeDuelWalker, HitArm, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(ARangeDuelWalker, HitTorso, COND_OwnerOnly);
}
void ARangeDuelWalker::SetupPlayerInputComponent(UInputComponent* Input)
{
    Super::SetupPlayerInputComponent(Input);
    // The server reconstructs and validates the active bay before enabling the weapons.
    if (GetNetMode() != NM_Client || bSentFit) return;
    FString Drill;
    if (FParse::Value(FCommandLine::Get(),TEXT("DuelDrill="),Drill))
    {
        const bool Gauss = FParse::Param(FCommandLine::Get(),TEXT("DuelGauss"));
        const bool Stalker = FParse::Param(FCommandLine::Get(), TEXT("DuelStalker"));
        const auto* Stock = Stalker ? &Armory::StalkerStock : Gauss && Drill == TEXT("Shooter") ? &Armory::DragonSlayerStock : &Armory::TimberWolfStock;
        FString Requested;
        const bool CustomPair = FParse::Value(FCommandLine::Get(),TEXT("DuelDrillFit="),Requested);
        if (CustomPair)
        {
            Stock = RangeDuelFit::FactoryByLabel(Requested);
            if (!Stock) { UE_LOG(LogTemp,Error,TEXT("Unknown drill chassis %s"),*Requested); return; }
        }
        const auto& Fit = *Stock;
        SetPilotChassis(Fit);
        Arsenal.SetLoadout(Fit);
        Arsenal.Groups = TimberWolf::FGroupSetup::ForLoadout(Fit);
        Arsenal.Groups.Members.fill(0);
        Arsenal.Groups.Members[Gauss && Drill == TEXT("Shooter") ? 1 : 0] = 1;
        if (FParse::Param(FCommandLine::Get(),TEXT("DuelRematch")))
            for (int32 I=0; I<5; ++I) Arsenal.Groups.Members[I]=1;
        // The missile drill fires the stock LRM racks from their stock group.
        if (CustomPair || FParse::Param(FCommandLine::Get(),TEXT("DuelMissile"))) Arsenal.Groups = TimberWolf::FGroupSetup::ForLoadout(Fit);
        RefreshFittedWeapons();
    }
    ServerLoadout(RangeDuelFit::Pack(Arsenal.GetLoadout(), Arsenal.Groups));
    bSentFit = true;
    RetryFitAt = GetWorld()->GetTimeSeconds() + 2.;
}
void ARangeDuelWalker::ServerLoadout_Implementation(const TArray<uint8>& Bytes)
{
    // Unpack checks the exact length for each published fit version before reading the payload.
    if (!InstalledFit.IsEmpty()) return;
    Armory::FLoadout Fit;
    TimberWolf::FGroupSetup Groups;
    uint8 TimberBuild = RangeDuelFit::UnknownTimberBuild;
    if (!RangeDuelFit::Unpack(Bytes,Fit,Groups,&TimberBuild))
    {
        ClientFitRefused(TEXT("The host could not read this fit. Check the design in the Mech Lab."));
        return;
    }
    if (!RangeNativeTimberWolf::SameTimberBuild(Fit, TimberBuild))
    {
        ClientFitRefused(FString::Printf(TEXT("This host uses the %s Timber Wolf. Choose the same Timber Wolf version, or update your playtest build, then join again."),
            DragonSlayer::TimberBuildName(DragonSlayer::SelectedTimberBuild())));
        return;
    }
    if (!RangeNativeTimberWolf::ReadyForDuel(Fit) || !RangeMechInventory::FindChassis(Fit) ||
        !SetPilotChassis(Fit) || !Arsenal.SetLoadout(Fit))
    {
        ClientFitRefused(FString::Printf(TEXT("The host could not install %s. Use the same chassis content on the host and clients."), UTF8_TO_TCHAR(Fit.Chassis().StockLabel)));
        return;
    }
    Arsenal.Groups = Groups;
    InstalledFit = Bytes;
    DisplayFitKey = FCrc::MemCrc32(Bytes.GetData(), Bytes.Num());
    RearmMissileDefense();
    RefreshFittedWeapons();
    ForceNetUpdate();
    UE_LOG(LogTemp,Display,TEXT("Canyon duel fit accepted | %s | %d weapons"),GetChassisLabel(),int(Fit.WeaponCount()));
}
void ARangeDuelWalker::ClientFitRefused_Implementation(const FString& Reason)
{
    RangeDuelJoin::ReturnWithFitError(GetWorld(), Reason);
}
void ARangeDuelWalker::ReceiveFit()
{
    if (InstalledFit.IsEmpty()) return;
    if (!Install(InstalledFit))
    {
        InstalledFit.Reset();
        RangeDuelJoin::ReturnWithFitError(GetWorld(), TEXT("This pilot fit requires chassis content missing from your build. Install the host's playtest build."));
        return;
    }
    DisplayFitKey = FCrc::MemCrc32(InstalledFit.GetData(), InstalledFit.Num());
    ShownFirst = ShownLast = 0;
    ReceiveArmor();
    ReceiveAmmo();
    ReceiveReactor();
}
void ARangeDuelWalker::ReceiveReactor()
{
    Arsenal.Heat = ServerHeat;
    Arsenal.Shutdown = ServerShutdown;
}
void ARangeDuelWalker::ReceiveAmmo()
{
    constexpr int LegacyPools = 9, V9Pools = 11, V10Pools = 12;
    if (ServerRounds.Num() != int(LegacyPools * MechChassis::RegionCount) &&
        ServerRounds.Num() != int(V10Pools * MechChassis::RegionCount) &&
        ServerRounds.Num() != int(V9Pools * MechChassis::RegionCount) &&
        ServerRounds.Num() != int(UE_ARRAY_COUNT(DuelAmmoBins) * MechChassis::RegionCount) &&
        ServerRounds.Num() != int(UltraPoolCount * MechChassis::RegionCount) &&
        ServerRounds.Num() != int(DuelAmmoPoolCount * MechChassis::RegionCount)) return;
    int32 At = 0;
    for (int I = 0; I < DuelAmmoPoolCount; ++I)
        for (int& Count : DuelAmmoPool(Arsenal, I).BySection) Count = ServerRounds.IsValidIndex(At) ? ServerRounds[At++] : 0;
}
bool ARangeDuelWalker::Install(const TArray<uint8>& Bytes)
{
    Armory::FLoadout Fit;
    TimberWolf::FGroupSetup Groups;
    uint8 TimberBuild = RangeDuelFit::UnknownTimberBuild;
    if (RangeDuelFit::Unpack(Bytes,Fit,Groups,&TimberBuild) && RangeNativeTimberWolf::SameTimberBuild(Fit, TimberBuild) &&
        RangeNativeTimberWolf::ReadyForDuel(Fit) &&
        SetPilotChassis(Fit) && Arsenal.SetLoadout(Fit))
    {
        Arsenal.Groups = Groups;
        RearmMissileDefense();
        RefreshFittedWeapons();
        return true;
    }
    return false;
}
void ARangeDuelWalker::ReceiveArmor()
{
    if (Armor.Num() != 3 * int(MechChassis::RegionCount) || InstalledFit.IsEmpty()) return;
    const auto Old = Damage.GetAllHealth();
    uint8 Changed = 0;
    for (auto Part : MechChassis::AllRegions)
    {
        const int I = int(Part) * 3;
        const auto& Before = Old[MechChassis::ToIndex(Part)];
        if (Before.FrontArmor != Armor[I] || Before.RearArmor != Armor[I+1] || Before.Structure != Armor[I+2])
        {
            Changed |= MechChassis::RegionBit(Part);
            Damage.RestoreNetworkHealth(Part,Armor[I],Armor[I+1],Armor[I+2]);
        }
    }
    const uint8 PreviousShed = ShedSections;
    if (Changed) UpdateDamagedSections(Changed,Old);
    if (ShedSections != PreviousShed) ShownFirst = ShownLast = 0;
}
ARangeDuelWalker* ARangeDuelWalker::Opponent() const
{
    if (auto* Selected = Cast<ARangeDuelWalker>(GetSelectedContact()); IsOpponent(Selected)) return Selected;
    for (TActorIterator<ARangeDuelWalker> It(GetWorld()); It; ++It)
        if (IsOpponent(*It)) return *It;
    return nullptr;
}
bool ARangeDuelWalker::IsOpponent(const ARangeDuelWalker* Other) const
{
    if (!IsValid(Other) || Other == this || Other->GetWorld() != GetWorld()) return false;
    const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
    if (!Board) return false;
    if (!Board->IsTeamMatch()) return true;
    const int32 Mine = Board->TeamOf(GetPlayerState()), Theirs = Board->TeamOf(Other->GetPlayerState());
    return Mine != INDEX_NONE && Theirs != INDEX_NONE && Mine != Theirs;
}
bool ARangeDuelWalker::CanSeePilot(const ARangeWalker* Other) const
{
    return IsOpponent(Cast<ARangeDuelWalker>(Other)) && !Other->GetDamageModel().IsMechDestroyed() &&
        ServerVisiblePilots.Contains(Other);
}
void ARangeDuelWalker::CycleVisibleContact(int32 Direction)
{
    if (!CanUseSensors()) return;
    const int32 Count = ServerVisiblePilots.Num();
    int32 I = ServerVisiblePilots.IndexOfByKey(GetSelectedContact());
    if (I == INDEX_NONE) I = Direction > 0 ? Count-1 : 0;
    for (int32 StepIndex = 0; StepIndex < Count; ++StepIndex)
    {
        I = (I + Direction + Count) % Count;
        if (CanSeePilot(ServerVisiblePilots[I])) { SetContact(ServerVisiblePilots[I]); return; }
    }
    ClearContact();
}
FRangeContact ARangeDuelWalker::LocalSight(bool Arm) const
{
    const auto Start = GetSightOrigin();
    const auto Axis = GetFiringSightDirection(Arm);
    return ARangeDuelGameMode::SceneTrace(GetWorld(), Start, Start + Axis * GetSightRange(), this);
}

FRangeDuelInput ARangeDuelWalker::ReadControls(int32 StepsRemaining)
{
    FRangeDuelInput C;
    C.Seq = ++Sequence;
    const auto* Reference = Opponent();
    if (Reference) C.ViewTime = Reference->RenderedTime;
    for (TActorIterator<ARangeDuelWalker> It(GetWorld()); It && C.Views.Count < FRangeDuelPeerViews::MaxPeers; ++It)
    {
        const auto* Other = *It;
        if (Other == this) continue;
        if (!Reference && !C.ViewTime) C.ViewTime = Other->RenderedTime;
        const auto* State = Other->GetPlayerState();
        if (!State || State->GetPlayerId() < 0 || !Other->ShownFirst || !Other->ShownLast) continue;
        bool AlreadySampled = false;
        for (int32 I = 0; I < C.Views.Count; ++I) AlreadySampled |= C.Views.Peers[I].PlayerId == State->GetPlayerId();
        if (AlreadySampled) continue;
        C.Views.Peers[C.Views.Count++] = {State->GetPlayerId(), Other->RenderedTime, Other->ShownFirst, Other->ShownLast};
    }
    C.Tracked = Cast<ARangeDuelWalker>(GetSelectedContact());
    C.SelectionCommand = C.Tracked.IsValid() ? LocalSelectionCommand : 0;
    if (!FMath::IsNearlyZero(DriveInput)) bThrottlePreset = false;
    if (bWaitForThrottleRelease) bWaitForThrottleRelease = !FMath::IsNearlyZero(DriveInput);
    const float Demand = bWaitForThrottleRelease ? 0.f : bThrottlePreset ? Throttle :
        bThrottleDecay ? DriveInput : FMath::Clamp(Throttle + DriveInput * DuelStep * ThrottleRate,-1.f,1.f);
    C.Drive = int8(FMath::RoundToInt(Demand*100.f));
    C.Turn = int8(FMath::RoundToInt(FMath::Clamp(SteerInput,-1.f,1.f)*100.f));
    // Share this display frame's raw movement over its pending simulation steps exactly once.
    ConsumeLockedMouse(DuelStep, StepsRemaining);
    C.AimYaw = DesiredYaw; C.AimPitch = DesiredPitch;
    C.Held = uint8(HeldTriggerMask());
    C.Pressed = Tapped;
    Tapped = 0;
    C.Flags = (IsArmLocked() ? Locked : 0) | (Systems.bJets ? DuelJetFlag : 0) | (bTargetSelected ? Tracking : 0) | (bHeatOverride ? Override : 0);
    if (IsStartupMovementLocked())
    {
        // The first round's cold start: the host receives no movement or fire until Ella's report ends.
        Throttle = 0.f;
        bThrottlePreset = bWaitForThrottleRelease = false;
        C.Drive = C.Turn = 0;
        C.Flags &= ~DuelJetFlag;
        C.Held = C.Pressed = 0;
    }
    return C;
}
void ARangeDuelWalker::ServerInputs_Implementation(FRangeDuelInput Old, FRangeDuelInput Previous, FRangeDuelInput Current, FRangeDuelInput RecentEdge)
{
    if (!ReadyForCombat()) return;
    for (const auto& Cmd : {RecentEdge,Old,Previous,Current})
    {
        if (Cmd.Seq <= Ack || !Valid(Cmd)) continue;
        if (Received.ContainsByPredicate([&](const auto& Entry){ return Entry.Seq == Cmd.Seq; })) continue;
        Received.Add(Cmd);
    }
    Received.Sort([](const auto& A,const auto& B){ return A.Seq < B.Seq; });
    while (Received.Num() > 8)
    {
        const int32 Ordinary = Received.IndexOfByPredicate([](const auto& C){return !(C.Flags & TriggerEdge);});
        Received.RemoveAt(Ordinary == INDEX_NONE ? 0 : Ordinary,1,EAllowShrinking::No);
    }
}
void ARangeDuelWalker::QueueServerTap(const FRangeDuelInput& Cmd)
{
    if (!Cmd.Pressed || Cmd.Seq <= LastTap) return;
    LastTap = Cmd.Seq;
    Arsenal.QueueGroups(Cmd.Pressed & (TimberWolf::AlphaBit-1));
    if (Cmd.Pressed & TimberWolf::AlphaBit) Arsenal.QueueAlpha();
}
void ARangeDuelWalker::ServerTriggerEdge_Implementation(FRangeDuelInput Cmd)
{
    if (!ReadyForCombat() || !Valid(Cmd)) return;
    if (Cmd.Seq > Ack) ServerInputs_Implementation({}, {}, Cmd, {});
    else if (int64(Ack)-Cmd.Seq <= 9 && GetWorld()->GetTimeSeconds()-LastInputTime <= .15) QueueServerTap(Cmd);
}
void ARangeDuelWalker::SimulateControls(const FRangeDuelInput& Cmd, bool Replay)
{
    TGuardValue<float> DriveGuard(DriveInput,0.f);
    TGuardValue<float> SteerGuard(SteerInput,float(Cmd.Turn)/100.f);
    TGuardValue<bool> PresetGuard(bThrottlePreset,true);
    TGuardValue<bool> LockGuard(bArmLocked,(Cmd.Flags & Locked) != 0);
    TGuardValue<bool> InvertGuard(bInvertArmLock,false);
    TGuardValue<FVector2D> MouseGuard(PendingLockedMouse,FVector2D::ZeroVector);
    Throttle = float(Cmd.Drive) / 100.f;
    DesiredYaw = Cmd.AimYaw; DesiredPitch = Cmd.AimPitch;
    Systems.bJets = HasJumpJets() && (Cmd.Flags & DuelJetFlag) != 0 && Systems.Fuel > .001f && ReactorOnline();
    const double HeatBefore = Arsenal.Heat;
    UpdateJumpJets(DuelStep);
    if (Replay) Arsenal.Heat = HeatBefore;
    UpdateDrive(DuelStep);
    UpdateAim(DuelStep);
    if (!Replay)
        ChassisMesh->Pose(DuelStep,TorsoYaw,WeaponYaw-TorsoYaw,WeaponPitch,SignedStep,TurnStep,!Systems.bGrounded,true);
}
void ARangeDuelWalker::SimulateServerStep(double Now)
{
    CaptureProjectilePose();
    if (!Received.IsEmpty())
    {
        const auto* PS = GetPlayerState();
        const double Ping = PS ? double(PS->GetPingInMilliseconds())*.001 : 0.;
        const double Window = FMath::Min(FRangeDuelHistory::MaxRewind,.090+FMath::Max(0.,Ping));
        int32 Next = 0;
        // The host already stepped held controls during a gap. Draining every late aim
        // sample afterward can age the next visible pose out of its rewind window.
        while (Next + 1 < Received.Num())
        {
            const auto& Old = Received[Next];
            const auto& Newer = Received[Next + 1];
            if (Old.ViewTime <= 0.f || Old.ViewTime >= Now - Window || Newer.ViewTime < Old.ViewTime ||
                Old.Pressed || (Old.Flags & TriggerEdge) || Old.Held != LastInput.Held ||
                Old.Held != Newer.Held || Old.Drive != Newer.Drive || Old.Turn != Newer.Turn ||
                Old.Flags != Newer.Flags || Old.Tracked != Newer.Tracked) break;
            ++Next;
        }
        LastInput = Received[Next];
        Received.RemoveAt(0, Next + 1, EAllowShrinking::No);
        Ack = LastInput.Seq;
        LastInputTime = Now;
        for (auto It = PeerViewWatermarks.CreateIterator(); It; ++It)
            if (It.Value() < Now - FRangeDuelHistory::MaxRewind) It.RemoveCurrent();
        for (int32 I = 0; I < LastInput.Views.Count; ++I)
        {
            auto& P = LastInput.Views.Peers[I];
            auto& Watermark = PeerViewWatermarks.FindOrAdd(P.PlayerId);
            if (P.Time < Watermark || P.Time < Now - Window || P.Time > Now) P.First = 0;
            else Watermark = P.Time;
        }
        // Only received views set this watermark. A held-control step estimates a pose
        // while waiting, but cannot push a later real sample ahead of what the pilot saw.
        if (LastInput.ViewTime > 0.f)
            ViewStamp = FMath::Min(Now, FMath::Max(ViewStamp, double(LastInput.ViewTime)));
        const double View = LastInput.ViewTime > 0.f ? ViewStamp : Now - InterpolationDelay;
        LastView = FMath::Clamp(View, Now - Window, Now);
        ShotWindow = Window;
        BotTriggerMask = LastInput.Held;
        QueueServerTap(LastInput);
    }
    else
    {
        LastView = FMath::Clamp(LastView + DuelStep,Now-FRangeDuelHistory::MaxRewind,Now);
        if (Now - LastInputTime > .150)
        {
            LastInput.Drive = LastInput.Turn = 0;
            LastInput.Flags &= Locked;
            // Silence is not a release. A charged rifle keeps its real hold deadline;
            // fresh input must release it, while the gate below stops new automatic cycles.
        }
    }
    bInputFresh = Now-LastInputTime <= .150;
    bArmLocked = (LastInput.Flags & Locked) != 0;
    bInvertArmLock = false;
    bHeatOverride = (LastInput.Flags & Override) != 0;
    UpdatePilotSystems(DuelStep);
    SimulateControls(LastInput,false);
    History.Capture(*this,Now);
}
void ARangeDuelWalker::SaveServerPose(double Now)
{
    DisplayHistory.Advance(*this, Now);
    NetPose.Time = float(Now);
    NetPose.Ack = Ack;
    NetPose.Position = GetActorLocation();
    NetPose.Rotation = GetActorRotation();
    NetPose.TorsoYaw = TorsoYaw; NetPose.TorsoPitch = Pitch;
    NetPose.ArmYaw = WeaponYaw; NetPose.ArmPitch = WeaponPitch;
    NetPose.Speed = Speed; NetPose.Throttle = Throttle;
    NetPose.AirTravelYaw = Systems.bGrounded ? 0.f : AirTravelYaw.Get(static_cast<float>(NetPose.Rotation.Yaw));
    NetPose.Jets = Systems.bJets; NetPose.Ground = Systems.bGrounded;
    NetPose.Vertical = Systems.VerticalSpeed; NetPose.Fuel = Systems.Fuel;
    NetPose.FootTilt = FootFrame->GetRelativeRotation();
    NetPose.Joints.SetNum(ChassisMesh->BoneSpaceTransforms.Num());
    for (int32 I = 0; I < NetPose.Joints.Num(); ++I)
    {
        const auto& Bone = ChassisMesh->BoneSpaceTransforms[I];
        NetPose.Joints[I].Position = Bone.GetTranslation();
        NetPose.Joints[I].Rotation = Bone.Rotator();
    }
}
bool ARangeDuelWalker::HistoricalTrace(const FVector& Start,const FVector& End,double From,double To,FTimberWolfSurfaceHit& Hit) const
{
    if (ActiveShotView && From == To && From == ActiveShotView->TraceTime && DisplayHistory.CurrentLayout(*this))
        return FRangeDuelHistory::TracePoses(*this, Start, End, ActiveShotView->Pose, ActiveShotView->Pose, ActiveShotView->Drawn, Hit);
    return History.Trace(*this,Start,End,From,To,Hit);
}
void ARangeDuelWalker::UpdateServerContacts(ARangeDuelGameMode& Mode)
{
    // All mechs have moved for this step. Sensors see the live scene before the weapon rewind begins.
    Mode.SetTraceTime(-1., -1.);
    SensorSight.Reset();
    SensorSightFrame = GFrameCounter;
    ServerVisiblePilots.Reset();
    for (auto* Pilot : Mode.GetHostiles())
        if (auto* Other = Cast<ARangeDuelWalker>(Pilot); IsOpponent(Other) && Other->ReadyForCombat() && IsSensorContact(Other))
            ServerVisiblePilots.Add(Other);
    auto* Requested = (LastInput.Flags & Tracking) ? LastInput.Tracked.Get() : nullptr;
    if (!IsOpponent(Requested) || !CanUseSensors() || Requested->GetDamageModel().IsMechDestroyed() ||
        (Requested != GetSelectedContact() && !ServerVisiblePilots.Contains(Requested))) Requested = nullptr;
    if (!Requested && bTargetSelected) ClearContact();
    else if (Requested != GetSelectedContact()) SetContact(Requested);
}
void ARangeDuelWalker::FireServerStep(ARangeDuelGameMode& Mode,double Now)
{
    if (!ReadyForCombat()) return;
    UpdateServerContacts(Mode);
    Mode.SetTraceTime(LastView,LastView);
    const int32 Existing = Bolts.Num();
    for (auto& Shot : ShotViews) Shot.Target.Reset();
    TriedShotView = false;
    {
        const bool Fresh = LastInputTime == Now && LastInput.ViewTime > 0.f && LastInput.Views.Count != 0;
        TGuardValue<bool> Sample(FreshShotView, Fresh);
        UpdateWeapons(Mode,DuelStep);
    }
    const auto* PS = GetPlayerState();
    const double OneWay = PS ? PS->GetPingInMilliseconds() * .0005 : 0.;
    const double Age = FMath::Clamp(OneWay,0.,FMath::Min(FRangeDuelHistory::MaxRewind, FMath::Max(0.,Now-LastView)));
    for (int32 I = Existing; I < Bolts.Num(); ++I)
    {
        Bolts[I].NetworkCatchup = Age;
        Bolts[I].ReleaseCommand = Ack;
        Bolts[I].ReleaseView = LastView;
        const auto& Bolt = Bolts[I];
        const auto Item = Arsenal.MountedWeapon(Bolt.Mount);
        if (!Item) continue;
        const double Reach = TimberWolf::Weapons[int(*Item)].MaxMeters * 100.;
        double ContactTravel;
        const auto Hit = RangeBoltFlight::Sweep(TimberWolf::WeaponDefinition(*Item).Projectile, Bolt.Position,
            Bolt.Direction, 0., Reach, ContactTravel, [&](const FVector& A, const FVector& B, double, double)
            {
                return Mode.QueryDuel(A, B, this, FVector2D::ZeroVector);
            });
        auto* Other = Hit.Walker ? Cast<ARangeDuelWalker>(Hit.Walker) : Opponent();
        FVector Joint;
        if (Other && TraceReferenceJoint(LastView, Joint, Other))
            TraceReleaseJoints.Add(FIntPoint(Ack,Bolt.Mount), {Other, Joint});
    }
}
void ARangeDuelWalker::ResolveFlight(ARangeDuelGameMode& Mode,double)
{
    UpdateBolts(Mode,DuelStep);
    UpdateMissiles(Mode,DuelStep);
    // Expired shots can leave the range without contacting anything.
    for (auto It = TraceReleaseJoints.CreateIterator(); It; ++It)
    {
        const FIntPoint Key = It.Key();
        if (!Bolts.ContainsByPredicate([Key](const FRangeBolt& B){ return B.ReleaseCommand == Key.X && B.Mount == Key.Y; }))
            It.RemoveCurrent();
    }
}
void ARangeDuelWalker::Publish()
{
    ServerHeat = float(Arsenal.Heat);
    ServerShutdown = Arsenal.Shutdown;
    ServerRounds.Reset();
    const auto& Fit = Arsenal.GetLoadout();
    const int PoolCount = Fit.UsesOctoberFeed() ? DuelAmmoPoolCount : Fit.UsesAdditionalUltraFeed() ? UltraPoolCount :
        Fit.OffersAmmo(Armory::EAmmo::StreakSRM) || Fit.OffersAmmo(Armory::EAmmo::ClanStreakSRM) ? UE_ARRAY_COUNT(DuelAmmoBins) :
        Fit.OffersAmmo(Armory::EAmmo::AC2) ? 12 :
        Fit.OffersAmmo(Armory::EAmmo::LB10X) || Fit.OffersAmmo(Armory::EAmmo::UltraAC5) ? 11 : 9;
    for (int I = 0; I < PoolCount; ++I)
        for (int Count : DuelAmmoPool(Arsenal, I).BySection) ServerRounds.Add(uint16(Count));
    ServerSensors.Target = Cast<ARangeDuelWalker>(GetSelectedContact());
    // Echo the request even if the host rejected it. The stamp stays fixed for this selection.
    ServerSensors.SelectionCommand = LastInput.SelectionCommand;
    ServerSensors.Scan = float(TargetScan.Fraction);
    ServerSensors.Level = uint8(TargetScan.ContactLevel);
    ServerSensors.Lock = LockFraction;
    ServerSensors.Held = bLockHeld;
    ServerSensors.LastSeen = bLockHeld ? LockLastSeen : FVector::ZeroVector;
    Armor.Reset();
    for (const auto& Section : Damage.GetAllHealth())
    { Armor.Add(Section.FrontArmor); Armor.Add(Section.RearArmor); Armor.Add(Section.Structure); }
    Barrels.SetNum(int(TimberWolf::Hardpoints.size()));
    for (int I=0; I<Barrels.Num(); ++I)
    {
        auto& B = Barrels[I];
        B.Mount = I;
        const auto& Cycle = Arsenal.Cycles[I];
        const auto Item = Arsenal.MountedWeapon(I);
        const double Emission = Item && TimberWolf::WeaponDefinition(*Item).Delivery == Armory::EDelivery::Beam ? Cycle.LastStart : Cycle.LastEmission;
        B.Serial = Emission >= 0. ? 1+int32(FMath::Fmod(Emission*120.,1000000.)) : 0;
        B.bLastRound = Cycle.bLastShotEmptiedFeed;
        FVector Start,End;
        B.Beam = GetActiveBeamSegment(I,Start,End);
        if (B.Beam) B.End = End;
    }
    Flight.Reset();
    for (const auto& Bolt : Bolts)
        Flight.Add({Bolt.Position,Bolt.Direction,float(Bolt.Travel),uint8(Bolt.Mount),false,Bolt.ReleaseCommand});
    for (const auto& Missile : Missiles)
        Flight.Add({Missile.Position,Missile.Direction,float(Missile.Distance),uint8(Missile.Hardpoint),true});
}
void ARangeDuelWalker::NoteContact(const FRangeContact& Contact,int32 Mount,const MechChassis::FDamageResult& Result)
{
    if (Contact.HasSurface()) BroadcastSurface(Contact,Mount);
    if (Result.ArmorDamage + Result.StructureDamage > 0.f)
    {
        if (auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>(); HasAuthority() && Board && Contact.Walker)
            Board->RecordDamage(GetPlayerState(), Contact.Walker->GetPlayerState(), Result.ArmorDamage + Result.StructureDamage);
        const auto Part = Arsenal.GetLoadout().RegionForMount(Mount);
        const bool Arm = Part == MechChassis::ERegion::LeftArm || Part == MechChassis::ERegion::RightArm;
        ++(Arm ? HitArm : HitTorso);
    }
    TraceVerdict(Mount,Contact,Result);
    if (Contact.ReleaseCommand) TraceReleaseJoints.Remove(FIntPoint(Contact.ReleaseCommand,Mount));
}
