// ARangeWalker's bot-pilot interface. See MechBotBrain.h and RangeBotController.h.

#include "RangeWalker.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"

using MechChassis::ERegion;

static MechBot::FVec RangeBotPoint(const FVector& Point)
{
    return {Point.X, Point.Y, Point.Z};
}

bool ARangeWalker::EquipBattleFit(const Armory::FLoadout& Fit, const TimberWolf::FGroupSetup& Groups, bool bLoaner)
{
    if (!Fit.IsDeployable() || !SetPilotChassis(Fit) || !Arsenal.SetLoadout(Fit)) return false;
    if (bBotPilot)
    {
        bArmLocked = !MechBot::HasOnlyArmWeapons(Fit);
        SyncArmLock();
    }
    bBattleLoaner = bLoaner;
    Arsenal.Groups = Groups;
    ResetTarget();
    RearmMissileDefense();
    RefreshFittedWeapons();
    return true;
}

void ARangeWalker::EnableBotPilot()
{
    bRangeTarget = false;
    bBotPilot = true;
    bThrottleDecay = true; // The bot holds its throttle like W/S, whatever the pilot's config says.
    bInvertArmLock = false;
    bArmLocked = !MechBot::HasOnlyArmWeapons(Arsenal.GetLoadout());
    SyncArmLock();
    bUseControllerRotationYaw = false; // Legs turn only through SteerInput, as for the player.
    ResetTarget();
}

void ARangeWalker::SyncBotStartup(bool bHold, ERangePower Power)
{
    if (!bBotPilot) return;
    bColdStartActive = bHold;
    if (bHold)
    {
        Systems.Power = Power == ERangePower::Starting ? ERangePower::Starting : ERangePower::Online;
        Systems.PowerSecondsLeft = Systems.Power == ERangePower::Starting ? FRangePilotSystems::PowerTransitionSeconds : 0.f;
        DriveInput = SteerInput = 0.f;
        BotTriggerMask = 0;
        BotChargedReleaseMounts = 0;
        Systems.bJets = false;
        ClearContact();
    }
    else
    {
        Systems.Power = ERangePower::Online;
        Systems.PowerSecondsLeft = 0.f;
    }
}

void ARangeWalker::ApplyBotCommand(const MechBot::FCommand& Command)
{
    if (!bBotPilot) return;
    BotAimDistanceCm = Command.AimDistanceCm;
    bBotStabilizeAimYaw = Command.bStabilizeAimYaw;
    BotChargedReleaseMounts = Command.ChargedReleaseMounts;
    BotPrecisionVolleyMounts = Command.PrecisionVolleyMounts;
    bBotReleasePrecisionVolley = Command.bReleasePrecisionVolley;
    DriveInput = FMath::Clamp(Command.Drive, -1.f, 1.f);
    SteerInput = FMath::Clamp(Command.Steer, -1.f, 1.f);
    if (!ReactorOnline())
    {
        BotTriggerMask = 0;
        Systems.bJets = false;
        return;
    }
    // FullStop requires an input release after shutdown. A bot supplies a continuous
    // analog command, so explicitly release for one tick when its reactor restarts.
    if (bWaitForThrottleRelease) DriveInput=0.f;
    const bool bLockArms = Command.bArmLocked || !MechBot::HasOnlyArmWeapons(Arsenal.GetLoadout());
    if (bArmLocked != bLockArms)
    {
        bArmLocked = bLockArms;
        SyncArmLock();
    }
    // A goal only. UpdateAim moves the torso and arms toward it at their rated slew and travel.
    constexpr float YawReach = TimberWolf::YawAxis.TorsoLimit + TimberWolf::YawAxis.ArmLimit;
    constexpr float PitchReach = TimberWolf::PitchAxis.TorsoLimit + TimberWolf::PitchAxis.ArmLimit;
    DesiredYaw = FMath::Clamp(Command.DesiredYaw, -YawReach, YawReach);
    DesiredPitch = FMath::Clamp(Command.DesiredPitch, -PitchReach, PitchReach);
    BotTriggerMask = 0;
    if (CanOperateWeapons())
    {
        BotTriggerMask = Command.Trigger & ((1u << TimberWolf::GroupCount) - 1u);
        Arsenal.QueueGroups(Command.TappedGroups);
    }
    // Same rule as the jump key: a burn needs 12% fuel to start and stops on release.
    if (!Command.bJets) Systems.bJets = false;
    else if (!Systems.bJets) Systems.bJets = HasJumpJets() && Systems.Fuel >= .12f;
}

MechBot::FSelf ARangeWalker::GetBotInstruments() const
{
    MechBot::FSelf S;
    S.Time = GetWorld()->GetTimeSeconds();
    S.Position = RangeBotPoint(FootFrame->GetComponentLocation());
    S.Eye = RangeBotPoint(GetSightOrigin());
    S.LegYaw = GetActorRotation().Yaw;
    S.TorsoYaw = TorsoYaw;
    S.Pitch = Pitch;
    S.WeaponYaw = IsArmLocked() ? TorsoYaw : WeaponYaw;
    S.WeaponPitch = IsArmLocked() ? Pitch : WeaponPitch;
    S.Speed = Speed;
    const auto Sinks = TimberWolf::HeatSinksFor(Damage);
    S.HeatCapacity = Sinks.Capacity;
    S.CoolingPerSecond = Sinks.CoolingPerSecond - .3 * FMath::Clamp(FMath::Abs(static_cast<double>(GetSpeedFraction())), 0., 1.);
    S.bReactorOnline = ReactorOnline();
    TimberWolf::FOnlineMounts Online{};
    for (int32 Index = 0; Index < static_cast<int32>(TimberWolf::Hardpoints.size()); ++Index)
        Online[Index] = MountOnline(Index);
    S.ReadArsenal(Arsenal, Online);
    S.Damage = &Damage;
    S.JetFuel = Systems.Fuel;
    return S;
}

MechBot::FTargetView ARangeWalker::ObserveBotTarget(ARangeWalker* Enemy)
{
    MechBot::FTargetView View;
    View.bDestroyed = Enemy && Enemy->Damage.IsMechDestroyed();
    View.bVisible = IsSensorContact(Enemy);
    // Select the first visible opponent, like cycling to a contact. UpdateWeapons advances
    // the observer's scan and drains its accumulated time while sight is lost.
    if (Enemy != GetSelectedContact()) SetContact(View.bVisible ? Enemy : nullptr);
    if (!View.bVisible) return View;
    View.Position = RangeBotPoint(Enemy->FootFrame->GetComponentLocation());
    for (const ERegion Region : MechChassis::AllRegions)
        View.RegionCenters[MechChassis::ToIndex(Region)] = RangeBotPoint(Enemy->GetRegionCenter(Region));
    View.ReadArmor(TargetScan, Enemy->Damage);
    return View;
}
