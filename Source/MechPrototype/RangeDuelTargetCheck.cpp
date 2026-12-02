#include "RangeDuelTargetCheck.h"
#include "RangeDuelGameMode.h"
#include "RangeDuelGameState.h"
#include "RangeDuelWalker.h"
#include "TimberWolfMeshComponent.h"
#include "InputKeyEventArgs.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "TimerManager.h"

namespace
{
void Tap(APlayerController& PC, const FKey& Key)
{
    PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1.f));
    PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0.f));
}

double TotalHealth(const ARangeWalker& Pilot)
{
    double Sum = 0.;
    for (const auto& Part : Pilot.GetDamageModel().GetAllHealth()) Sum += Part.FrontArmor + Part.RearArmor + Part.Structure;
    return Sum;
}

bool CanTakeBothBurns(MechChassis::ERegion Part)
{
    using MechChassis::ERegion;
    return Part == ERegion::LeftTorso || Part == ERegion::RightTorso || Part == ERegion::LeftArm ||
        Part == ERegion::RightArm || Part == ERegion::LeftLeg || Part == ERegion::RightLeg;
}

FVector ArmorPoint(const ARangeDuelWalker& Shooter, ARangeDuelWalker& Other, bool FirstHostile = false)
{
    using MechChassis::ERegion;
    const FVector Eye = Shooter.GetSightOrigin();
    const auto Hits = [&](ERegion Region, bool MatchSection)
    {
        const FVector Center = Other.GetRegionCenter(Region);
        const auto Hit = ARangeDuelGameMode::SceneTrace(Shooter.GetWorld(), Eye, Center + (Center-Eye).GetSafeNormal()*1200., &Shooter);
        return Hit.Walker == &Other && (!MatchSection || Hit.Region == Region);
    };
    if (FirstHostile)
    {
        // A torso region's reference point can sit behind the cockpit. Verify the first real
        // plate so both pilots can fire a full burn and still reacquire a live opponent.
        for (auto Part : {ERegion::LeftTorso,ERegion::RightTorso,ERegion::LeftArm,ERegion::RightArm,ERegion::LeftLeg,ERegion::RightLeg})
            if (Hits(Part, true)) return Other.GetRegionCenter(Part);
    }
    else
        for (auto Part : {ERegion::Hull,ERegion::LeftTorso,ERegion::RightTorso})
            if (Hits(Part, false)) return Other.GetRegionCenter(Part);
    return Other.GetRegionCenter(FirstHostile ? ERegion::LeftLeg : ERegion::Hull);
}

double BearingFromSight(const ARangeDuelWalker& Pilot, const ARangeDuelWalker& Subject)
{
    const double Heading = (Subject.GetActorLocation() - Pilot.GetSightOrigin()).Rotation().Yaw;
    return FMath::Abs(FMath::FindDeltaAngleDegrees(Pilot.GetWeaponAimDirection().Rotation().Yaw, Heading));
}

FVector AwaySight(const ARangeDuelWalker& Pilot, const ARangeDuelWalker& Subject)
{
    const double Heading = (Subject.GetActorLocation() - Pilot.GetSightOrigin()).Rotation().Yaw;
    const double Offset = FMath::FindDeltaAngleDegrees(Pilot.GetActorRotation().Yaw, Heading);
    // Pick the side with enough real torso travel. The target ends 85 degrees outside the sight.
    const auto Direction = FRotator(0., Heading + (Offset > 0. ? -85. : 85.), 0.).Vector();
    return Pilot.GetSightOrigin() + Direction * 20000.;
}

}

bool URangeDuelTargetCheck::ShouldCreateSubsystem(UObject* Outer) const
{
#if UE_BUILD_SHIPPING
    return false;
#else
    const auto* World = Cast<UWorld>(Outer);
    return World && World->IsGameWorld() && FParse::Param(FCommandLine::Get(), TEXT("DuelTargetCheck"));
#endif
}

void URangeDuelTargetCheck::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    World.GetTimerManager().SetTimer(Timer, this, &URangeDuelTargetCheck::Step, .033f, true);
}

void URangeDuelTargetCheck::Step()
{
    auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>();
    if (!Board || !Board->IsTeamMatch() || !Board->IsPaired()) return;
    for (auto& P : Pilots) P = nullptr;
    for (TActorIterator<ARangeDuelWalker> It(GetWorld()); It; ++It)
    {
        const int32 Seat = Board->SeatOf(It->GetPlayerState());
        if (Seat >= 0 && Seat < 4 && !It->IsActorBeingDestroyed() && It->ReadyForCombat()) Pilots[Seat] = *It;
    }
    for (const auto* P : Pilots) if (!P) return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (Started < 0.)
    {
        Started = Now;
        FirstJoint = Pilots[1]->GetChassisMesh()->GetSocketLocation(Pilots[1]->ReplayReferenceJoint());
    }
    if (auto* Mode = GetWorld()->GetAuthGameMode<ARangeDuelGameMode>()) Inspect(*Mode, Now);
    else if (auto* PC = GetWorld()->GetFirstPlayerController())
        if (const int32 Seat = Board->SeatOf(PC->PlayerState); Seat >= 0 && PC->GetPawn() == Pilots[Seat]) Drive(*PC, Seat, Now);
}

void ARangeDuelWalker::AimTeamTargetCheckAt(const FVector& Point)
{
    bArmLocked = true;
    bInvertArmLock = false;
    const FRotator Want = (Point - GetSightOrigin()).Rotation(), Current = GetSightDirection().Rotation();
    DesiredYaw = TorsoYaw + float(FMath::FindDeltaAngleDegrees(Current.Yaw, Want.Yaw));
    DesiredPitch = Pitch + float(FMath::FindDeltaAngleDegrees(Current.Pitch, Want.Pitch));
}

void URangeDuelTargetCheck::Drive(APlayerController& PC, int32 Seat, double Now)
{
    auto& Pilot = *Pilots[Seat];
    if (Seat == 1)
    {
        // Rotate the actual fitted joints while the other two connections fire at this target.
        const double Yaw = Pilot.GetActorRotation().Yaw + 18.*FMath::Sin((Now-Started)*2.2);
        Pilot.AimTeamTargetCheckAt(Pilot.GetSightOrigin() + FRotator(0.,Yaw,0.).Vector()*20000.);
        return;
    }
    if (Seat == 3) return;
    auto& First = *Pilots[1];
    if (Seat == 2 && Stage >= 2)
    {
        if (Stage == 2 && BearingFromSight(*Pilots[0], First) >= 75.)
        {
            if (SawLeadTurnAt < 0.) SawLeadTurnAt = Now;
            if (Now - SawLeadTurnAt > 1.) Stage = 3;
        }
        Pilot.AimTeamTargetCheckAt(Stage == 2 ? ArmorPoint(Pilot, First, true) : AwaySight(Pilot, First));
        return;
    }
    if (Stage >= 7)
    {
        if (Stage == 7 && Now - Fired > .2)
        {
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton, IE_Released, 0.f));
            Stage = 8;
        }
        Pilot.AimTeamTargetCheckAt(Now - Fired < 1.6 ? LastAim : AwaySight(Pilot, First));
        if (Stage == 8 && BearingFromSight(Pilot, First) >= 75. && Pilot.CanSeePilot(&First))
        {
            UE_LOG(LogTemp, Display, TEXT("Duel target check client | lead sees wingman's contact outside personal arc, angle=%.1f"), BearingFromSight(Pilot, First));
            Stage = 9;
        }
        else if (Stage == 9 && !Pilot.CanSeePilot(&First))
        {
            UE_LOG(LogTemp, Display, TEXT("Duel target check client | shared target expired after wingman turned away"));
            Stage = 10;
        }
        return;
    }
    auto& Wanted = *Pilots[Stage <= 2 ? 1 : 3];
    if (Stage <= 4) LastAim = ArmorPoint(Pilot, Wanted, Stage <= 2);
    Pilot.AimTeamTargetCheckAt(LastAim);
    const auto Sight = Pilot.LocalSight(true);
    const auto* Physical = Sight.Walker;
    const bool Centered = Physical == &Wanted && Pilot.CanSeePilot(&Wanted) &&
        (Stage > 2 || CanTakeBothBurns(Sight.Region));
    if ((Stage == 0 || Stage == 3) && Centered)
    {
        Tap(PC, EKeys::R);
        ++Stage;
        return;
    }
    if (Stage == 1 && Centered && Pilot.GetSelectedContact() == &Wanted && Pilot.GetMissileLockFraction() >= .99f)
    {
        Tap(PC, EKeys::LeftMouseButton);
        Fired = Now;
        ++Stage;
        UE_LOG(LogTemp, Display, TEXT("Duel target check client | seat=%d R first, authoritative lock and trigger on section=%d"), Seat, int(Sight.Region));
    }
    else if (Stage == 2 && Now-Fired > 1.35) ++Stage;
    else if (Stage == 4 && Centered && Pilot.GetSelectedContact() == &Wanted && Pilot.GetMissileLockFraction() >= .99f)
    {
        ++Stage;
        UE_LOG(LogTemp, Display, TEXT("Duel target check client | seat=%d R second, authoritative lock"), Seat);
    }
    else if (Stage == 5 && Physical == Pilots[2] && !Pilot.CanSeePilot(&Wanted) && Pilot.CanSeePilot(Pilots[1]))
    {
        Tap(PC, EKeys::R);
        ++Stage;
    }
    else if (Stage == 6 && Pilot.GetSelectedContact() == Pilots[1] && Pilot.GetMissileLockFraction() == 0.f && Physical == Pilots[2] &&
        Pilot.GetGroupReadiness(1).Ready > 0)
    {
        // Hold the actual trigger through the next accepted server step. The first burn can still be recycling.
        PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton, IE_Pressed, 1.f));
        Fired = Now;
        ++Stage;
        UE_LOG(LogTemp, Display, TEXT("Duel target check client | R reacquired the remaining contact past the allied sight line, fired into shield"));
    }
}

bool URangeDuelTargetCheck::CheckReceipts(const ARangeDuelGameMode& Mode) const
{
    const auto ViewFor = [](const ARangeDuelWalker& Viewer, const ARangeDuelWalker& Subject) -> const FRangeDuelPeerSample*
    {
        const auto& Views = Viewer.LastInput.Views;
        for (int32 I = 0; I < Views.Count; ++I)
            if (Views.Peers[I].PlayerId == Subject.GetPlayerState()->GetPlayerId() && Views.Peers[I].First) return &Views.Peers[I];
        return nullptr;
    };
    const auto* A = ViewFor(*Pilots[0], *Pilots[1]);
    const auto* B = ViewFor(*Pilots[2], *Pilots[1]);
    const auto* Other = ViewFor(*Pilots[0], *Pilots[3]);
    if (!A || !B || !Other) return false;
    FRangeDuelDisplayFrame Frame;
    const auto Accept = [&](int32 Viewer, int32 Actor, uint64 First, uint64 Last, float Time)
    {
        const auto& Subject = *Pilots[Actor];
        return Subject.DisplayHistory.Reconstruct(Subject, *Pilots[Viewer], First, Last, Time,
            Mode.SimulationTime(), FRangeDuelHistory::MaxRewind, Frame);
    };
    return Accept(0,1,A->First,A->Last,A->Time) && Accept(2,1,B->First,B->Last,B->Time) &&
        Accept(0,3,Other->First,Other->Last,Other->Time) &&
        !Accept(2,1,A->First,A->Last,A->Time) && !Accept(0,1,A->First,B->Last,A->Time) &&
        !Accept(0,1,A->First,Other->Last,A->Time) && !Accept(0,3,A->First,A->Last,A->Time);
}

void URangeDuelTargetCheck::Inspect(ARangeDuelGameMode& Mode, double Now)
{
    auto& Lead = *Pilots[0];
    auto& Target = *Pilots[1];
    auto& Wing = *Pilots[2];
    auto& Far = *Pilots[3];
    const FVector Joint = Target.GetChassisMesh()->GetSocketLocation(Target.ReplayReferenceJoint());
    JointTravel = FMath::Max(JointTravel, FVector::Distance(FirstJoint, Joint));
    if (!Receipts) Receipts = CheckReceipts(Mode);
    const auto HurtTarget = [&](const ARangeDuelWalker& Pilot)
    {
        const auto& Shot = Pilot.GetLastShot();
        return Shot.Victim.Get() == &Target && Shot.Damage.ArmorDamage + Shot.Damage.StructureDamage > 0.;
    };
    LeadHit |= HurtTarget(Lead);
    WingHit |= HurtTarget(Wing);
    FirstLock |= Lead.GetSelectedContact() == &Target && Lead.GetMissileLockFraction() >= .99f;
    SwitchReset |= FirstLock && Lead.GetSelectedContact() == &Far && Lead.GetMissileLockFraction() < .3f && Lead.GetTargetScanFraction() < .3;
    SecondLock |= SwitchReset && Lead.GetSelectedContact() == &Far && Lead.GetMissileLockFraction() >= .99f;
    if (SecondLock && SecondLockAt < 0.) SecondLockAt = Now;
    if (ShieldAt < 0. && SecondLock && Now-SecondLockAt > 1. && Receipts && LeadHit && WingHit && JointTravel > 5.)
    {
        FriendlyHP = TotalHealth(Wing);
        ScreenedHP = TotalHealth(Far);
        // Put the actual allied mech across the already acquired sight line. Game collision and floor support remain active.
        const FVector Eye = Lead.GetSightOrigin(), Point = ArmorPoint(Lead,Far);
        const FVector BlockAt = FMath::Lerp(Eye, Point, .10) - (Wing.GetRegionCenter(MechChassis::ERegion::Hull)-Wing.GetActorLocation());
        Wing.SetActorLocation(BlockAt, false, nullptr, ETeleportType::TeleportPhysics);
        ShieldAt = Now;
    }
    if (ShieldAt >= 0.)
    {
        Hidden |= !Lead.CanSeePilot(&Far);
        const auto& Impact = Lead.GetLastShot();
        if (!ShieldHit && Hidden && Lead.GetSelectedContact() == &Target && Lead.GetMissileLockFraction() == 0.f &&
            Impact.Time >= ShieldAt && Impact.Victim.Get() == &Wing && Impact.Damage.ArmorDamage == 0.f &&
            Impact.Damage.StructureDamage == 0.f && TotalHealth(Wing) == FriendlyHP && TotalHealth(Far) == ScreenedHP)
        {
            ShieldHit = true;
            UE_LOG(LogTemp, Display, TEXT("Duel target check | reacquired living first hostile while shield took zero"));
        }
        const double LeadAngle = BearingFromSight(Lead,Target), WingAngle = BearingFromSight(Wing,Target);
        const bool BothSelected = Lead.GetSelectedContact() == &Target && Wing.GetSelectedContact() == &Target;
        const bool WingReport = Mode.HasAlliedSpot(Lead,Target);
        if (ShieldHit && !ExclusiveReport && BothSelected && LeadAngle >= 75. && WingAngle < 60. && WingReport &&
            Lead.CanSeePilot(&Target) && Wing.CanSeePilot(&Target))
        {
            ExclusiveReport = true;
            UE_LOG(LogTemp, Display, TEXT("Duel target check | host exclusive report lead=%.1f wing=%.1f"), LeadAngle,WingAngle);
        }
        if (ExclusiveReport && BothSelected && LeadAngle >= 75. && WingAngle >= 75. && !WingReport &&
            !Lead.CanSeePilot(&Target) && !Wing.CanSeePilot(&Target) && !Target.GetDamageModel().IsMechDestroyed())
        {
            // Allow the owner-only contacts replication to reach each client before the harness closes the session.
            if (ExpiredAt < 0.) ExpiredAt = Now;
            if (Now - ExpiredAt > .5)
            {
                UE_LOG(LogTemp, Display, TEXT("Duel target check PASSED | R first, switch reset, second lock, R skips shielded enemy and selects remaining contact, shield takes zero | exclusive wingman report expires with both selections held, lead=%.1f wing=%.1f | two firing pilots, two valid recipients, four mixed cases refused | joint travel %.2f cm"), LeadAngle,WingAngle,JointTravel);
                GetWorld()->GetTimerManager().ClearTimer(Timer);
                return;
            }
        }
    }
    if (Now-Started > 50.)
    {
        UE_LOG(LogTemp, Error, TEXT("Duel target check FAILED | first=%d reset=%d second=%d receipts=%d hits=%d/%d joint=%.2f shield=%d hidden=%d shieldHit=%d exclusive=%d living=%d personalAngles=%.1f/%.1f visible=%d/%d bothTracking=%d/%d selected=%s lastVictim=%s"),
            int(FirstLock), int(SwitchReset), int(SecondLock), int(Receipts), int(LeadHit), int(WingHit), JointTravel,
            int(ShieldAt >= 0.), int(Hidden), int(ShieldHit), int(ExclusiveReport), int(!Target.GetDamageModel().IsMechDestroyed()),
            BearingFromSight(Lead,Target), BearingFromSight(Wing,Target), int(Lead.CanSeePilot(&Target)), int(Wing.CanSeePilot(&Target)),
            int(Lead.GetSelectedContact()==&Target), int(Wing.GetSelectedContact()==&Target), *GetNameSafe(Lead.GetSelectedContact()), *GetNameSafe(Lead.GetLastShot().Victim.Get()));
        GetWorld()->GetTimerManager().ClearTimer(Timer);
        FPlatformMisc::RequestExitWithStatus(false, 1);
    }
}
