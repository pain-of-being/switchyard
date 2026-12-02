#include "RangeDuelWalker.h"
#include "RangeBoltFlight.h"
#include "RangeDuelGameMode.h"
#include "RangeDuelGameState.h"
#include "RangeDuelFit.h"
#include "TimberWolfMeshComponent.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Sound/SoundWave.h"

namespace
{
constexpr float Fixed = float(ARangeDuelGameMode::Step);
constexpr float BufferSeconds = .060f;
}
void ARangeDuelWalker::RestorePose(const FRangeDuelPose& P)
{
    FVector Position = P.Position;
    FRotator Rotation = P.Rotation;
    const bool bOwnerCorrection = IsLocallyControlled() && P.Snapshot.OwnerRoot.Time == P.Time;
    if (bOwnerCorrection)
        P.Snapshot.OwnerRoot.Apply(Position, Rotation);
    const bool bMoved = SetActorLocationAndRotation(Position, Rotation, false, nullptr, ETeleportType::None);
    if (bOwnerCorrection && bMoved)
    {
        // MoveComponent can round away a small heading change even when the capsule moved successfully.
        const FTransform Desired(Rotation, Position);
        const FTransform& Actual = GetActorTransform();
        if (!Actual.EqualsNoScale(Desired, UE_SMALL_NUMBER) &&
            FVector::DistSquared(Actual.GetLocation(), Position) <= FMath::Square(FRangeDuelOwnerRoot::PositionCellCm) &&
            Actual.GetRotation().AngularDistance(Desired.GetRotation()) <= FMath::DegreesToRadians(FRangeDuelOwnerRoot::RotationCellDegrees))
        {
            GetRootComponent()->SetWorldLocationAndRotationNoPhysics(Position, Rotation);
        }
    }
    FootFrame->SetRelativeRotation(P.FootTilt);
    SetTorsoYaw(P.TorsoYaw);
    Pitch = P.TorsoPitch; WeaponYaw = P.ArmYaw; WeaponPitch = P.ArmPitch;
    Speed = P.Speed; Throttle = P.Throttle;
    if (IsLocallyControlled())
        AirTravelYaw = P.Ground ? TOptional<float>{} : TOptional<float>{P.AirTravelYaw};
    Systems.VerticalSpeed = P.Vertical; Systems.Fuel = P.Fuel; Systems.bGrounded = P.Ground; Systems.bJets = P.Jets;
    Sight->SetRelativeRotation(FRotator(Pitch+LookPitch,LookYaw,0));
}
void ARangeDuelWalker::ReceivePose()
{
    LastArrival = GetWorld()->GetTimeSeconds();
    if (Snapshots.Num() && NetPose.Time <= Snapshots.Last().Time) return;
    Snapshots.Add(NetPose);
    if (Snapshots.Num() > 16) Snapshots.RemoveAt(0,1,EAllowShrinking::No);
    if (!IsLocallyControlled()) return;
    const float WantedYaw = DesiredYaw, WantedPitch = DesiredPitch;
    const bool PilotJets = Systems.bJets;
    Pending.RemoveAll([this](const auto& C){ return C.Seq <= NetPose.Ack; });
    RestorePose(NetPose);
    for (const auto& Input : Pending) SimulateControls(Input,true);
    DesiredYaw = WantedYaw; DesiredPitch = WantedPitch;
    Systems.bJets = HasJumpJets() && PilotJets && Systems.Fuel > .001f;
}
void ARangeDuelWalker::InterpolateRemote(float Seconds)
{
    ShownFirst = ShownLast = 0;
    if (Snapshots.IsEmpty()) return;
    const float Offset = float(GetWorld()->GetTimeSeconds() - LastArrival);
    const float DesiredTime = FMath::Clamp(NetPose.Time+Offset-BufferSeconds,Snapshots[0].Time,NetPose.Time);
    RenderedTime = FMath::Max(RenderedTime,DesiredTime);
    int32 I = 0;
    while (I+1 < Snapshots.Num() && Snapshots[I+1].Time < RenderedTime) ++I;
    const auto& A = Snapshots[I];
    const auto& B = Snapshots[FMath::Min(I+1,Snapshots.Num()-1)];
    const float T = B.Time > A.Time ? FMath::Clamp((RenderedTime-A.Time)/(B.Time-A.Time),0.f,1.f) : 0.f;
    FRangeDuelPose P;
    P.Position = FMath::Lerp(FVector(A.Position),FVector(B.Position),T);
    P.Rotation = FQuat::Slerp(A.Rotation.Quaternion(),B.Rotation.Quaternion(),T).Rotator();
    P.FootTilt = FQuat::Slerp(A.FootTilt.Quaternion(),B.FootTilt.Quaternion(),T).Rotator();
    P.TorsoYaw = FMath::Lerp(A.TorsoYaw,B.TorsoYaw,T); P.ArmYaw = FMath::Lerp(A.ArmYaw,B.ArmYaw,T);
    P.TorsoPitch = FMath::Lerp(A.TorsoPitch,B.TorsoPitch,T); P.ArmPitch = FMath::Lerp(A.ArmPitch,B.ArmPitch,T);
    P.Speed = FMath::Lerp(A.Speed,B.Speed,T); P.Vertical = FMath::Lerp(A.Vertical,B.Vertical,T);
    P.Ground = A.Ground; P.Jets = A.Jets;
    RestorePose(P);
    auto& Bones = ChassisMesh->BoneSpaceTransforms;
    if (A.Joints.Num() == B.Joints.Num() && B.Joints.Num() == Bones.Num())
    {
        for (int32 J = 0; J < Bones.Num(); ++J)
        {
            Bones[J].SetLocation(FMath::Lerp(FVector(A.Joints[J].Position),FVector(B.Joints[J].Position),T));
            Bones[J].SetRotation(FQuat::Slerp(A.Joints[J].Rotation.Quaternion(),B.Joints[J].Rotation.Quaternion(),T));
        }
        ChassisMesh->MarkRefreshTransformDirty();
        ChassisMesh->RefreshBoneTransforms();
        ChassisMesh->UpdateChildTransforms();
        if (A.Time < B.Time && A.Snapshot.Id && B.Snapshot.Id && ReadyForCombat() &&
            A.Snapshot.Fit == DisplayFitKey && B.Snapshot.Fit == DisplayFitKey &&
            A.Snapshot.Shed == ShedSections && B.Snapshot.Shed == ShedSections)
        {
            ShownFirst = A.Snapshot.Id;
            ShownLast = B.Snapshot.Id;
        }
    }
    else ChassisMesh->Pose(Seconds,TorsoYaw,WeaponYaw-TorsoYaw,WeaponPitch,Speed*Seconds,0,!Systems.bGrounded,true);
}
void ARangeDuelWalker::Tick(float Seconds)
{
    APawn::Tick(Seconds);
    if (HasAuthority()) return;
    if (const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>(); Board && Board->IsPaired() && Board->HasRoundDecision())
    {
        if (!bRoundEffectsStopped)
        {
            ResetWeaponTravel();
            PredictedBolts.Reset();
            CockpitTurn = FVector2D::ZeroVector;
            bRoundEffectsStopped = true;
        }
        if (IsLocallyControlled()) CheckDrill(Seconds);
        return;
    }
    bRoundEffectsStopped = false;
    if (!IsLocallyControlled())
    {
        InterpolateRemote(Seconds);
        Present(Seconds);
        return;
    }
    if (!ReadyForCombat())
    {
        CockpitTurn = FVector2D::ZeroVector;
        if (bSentFit && GetWorld()->GetTimeSeconds() >= RetryFitAt)
        {
            RetryFitAt = GetWorld()->GetTimeSeconds()+2.;
            ServerLoadout(RangeDuelFit::Pack(Arsenal.GetLoadout(),Arsenal.Groups));
        }
        return;
    }
    if (auto* Viewport = GetWorld()->GetGameViewport(); Viewport && Systems.Page == ERangePage::Cockpit && Viewport->bDisableWorldRendering)
        Viewport->bDisableWorldRendering = false;
    UpdateCockpitShake(Seconds);
    LocalRemainder += FMath::Min(Seconds,.1f);
    while (LocalRemainder+1.e-9 >= Fixed)
    {
        const int32 StepsRemaining = FMath::FloorToInt((LocalRemainder + 1.e-9) / Fixed);
        LocalRemainder -= Fixed;
        RunDrillControls();
        auto Command = ReadControls(StepsRemaining);
        if (Command.Pressed || Command.Held != LastInput.Held)
        {
            Command.Flags |= 16;
            LatestEdge = Command;
            UnsentEdges.Add(Command);
        }
        Pending.Add(Command);
        if (Pending.Num() > 96) Pending.RemoveAt(0,Pending.Num()-96,EAllowShrinking::No);
        const bool DrillStall = FParse::Param(FCommandLine::Get(),TEXT("DuelStall")) && DrillAge > 3. && DrillAge < 3.28;
        if (!DrillStall && ((Command.Seq & 1) == 0 || !UnsentEdges.IsEmpty()))
        {
            const int32 Last = Pending.Num()-1;
            for (const auto& Edge : UnsentEdges) ServerTriggerEdge(Edge);
            UnsentEdges.Reset();
            ServerInputs(Pending[FMath::Max(0,Last-2)],Pending[FMath::Max(0,Last-1)],Command,
                Command.Seq-LatestEdge.Seq <= 24 ? LatestEdge : FRangeDuelInput{});
        }
        LastInput = Command;
        // Measure each local prediction step so the camera has the same response at any display FPS.
        const FRotator Before = GetSightDirection().Rotation();
        SimulateControls(Command,false);
        UpdateCockpitTurn(Fixed, Before);
        PredictWeapons(Fixed);
        CheckDrill(Fixed);
    }
    const FVector Gait = FRotator(0.,-TorsoYaw,0.).RotateVector(ChassisMesh->GetGaitCameraOffset());
    Sight->SetRelativeLocation(SightMount+Gait);
    auto* Tracked = Cast<ARangeDuelWalker>(GetSelectedContact());
    if (bTargetSelected && (!IsOpponent(Tracked) || Tracked->GetDamageModel().IsMechDestroyed()))
    {
        ClearContact();
        Tracked = nullptr;
    }
    const bool Answered = ServerSensors.SelectionCommand == LocalSelectionCommand;
    const bool Matched = Tracked && Answered && Tracked == ServerSensors.Target;
    if (Tracked && Answered && !Matched) ClearContact();
    if (Matched)
    {
        TargetScan.Fraction = ServerSensors.Scan;
        TargetScan.ContactLevel = ServerSensors.Level;
    }
    else if (Tracked && !Answered && CanUseSensors() && CanSeePilot(Tracked))
    {
        TargetScan.AdvanceUnconfirmed(Seconds, FVector::Dist2D(GetActorLocation(), Tracked->GetActorLocation()));
    }
    else
    {
        TargetScan.Fraction = 0.;
        TargetScan.ContactLevel = 1;
    }
    TargetScan.ReadoutAge = TargetScan.Fraction >= 1. ? FMath::Min(TargetScan.ReadoutAge+Seconds,1.) : 0.;
    LockFraction = MissileRingProgress = Matched ? ServerSensors.Lock : 0.f;
    bLockHeld = Matched && ServerSensors.Held;
    if (bLockHeld) LockLastSeen = ServerSensors.LastSeen;
    Present(Seconds);
    // The host simulates power; only a cold start's local power-up runs here.
    if (IsStartupMovementLocked()) Systems.AdvancePower(Seconds);
    UpdateDriveAudio(Seconds);
    UpdateCockpitControls(Seconds);
    UpdateCockpitAlerts();
}
void ARangeDuelWalker::PredictWeapons(float Seconds)
{
    TimberWolf::FOnlineMounts Online{};
    for (int I = 0; I < int(Online.size()); ++I) Online[I] = MountOnline(I);
    const auto* Contact = GetSelectedContact();
    const double StreakRange = Contact && ServerSensors.SelectionCommand == LocalSelectionCommand &&
        ServerSensors.Target == Contact && ServerSensors.Lock >= 1.f &&
        !ServerSensors.Held && CanSeePilot(Contact) ? FVector::Dist(GetSightOrigin(), Contact->GetRegionCenter(MechChassis::ERegion::Hull)) * .01 : -1.;
    const auto Out = Arsenal.Advance(Seconds,HeldTriggerMask(),Online,CanOperateWeapons(),bHeatOverride,TimberWolf::HeatSinksFor(Damage),true,StreakRange);
    JetAim.Advance(GetWorld()->GetTimeSeconds(),Seconds,Systems.bJets && !Systems.bGrounded && Systems.VerticalSpeed>0.,IsDragonSlayer());
    for (int32 I = 0; I < int(Online.size()); ++I)
    {
        const auto Weapon = Arsenal.MountedWeapon(I);
        if (!Weapon) continue;
        const auto& Definition = TimberWolf::WeaponDefinition(*Weapon);
        const auto& Cycle = Arsenal.Cycles[I];
        if (auto* Charge = WeaponEmitters[I].Get(); Charge && (Out[I].bCharge || Out[I].bHold || Out[I].bCancel))
        {
            const int Type = int(*Weapon);
            Charge->Stop();
            Charge->SetSound(Out[I].bCancel ? CancelSounds[Type] : Out[I].bHold ? HoldSounds[Type] : ChargeSounds[Type]);
            Charge->Play();
        }
        if (Out[I].Starts || Out[I].Rounds || Out[I].Missiles)
        {
            auto* Emitter = WeaponEmitters[I].Get();
            if (Emitter)
            {
                if (auto* Wave = Definition.Delivery == Armory::EDelivery::Beam ? StartBurnSound(I,*Weapon) : GetMountFiringSound(I,*Weapon,Out[I].bSpentLastRound))
                { Emitter->SetSound(Wave); Emitter->Play(); }
            }
        }
        if (Definition.Delivery != Armory::EDelivery::Beam)
        {
            const bool Bolt = Definition.Delivery == Armory::EDelivery::Projectile && Out[I].Rounds;
            if (Out[I].Rounds || Out[I].Missiles)
            {
                const auto Part = Arsenal.GetLoadout().RegionForMount(I);
                const bool Arm = !IsArmLocked() && (Part == MechChassis::ERegion::LeftArm || Part == MechChassis::ERegion::RightArm);
                const FVector Start = GetMuzzleLocation(I), Axis = GetFiringSightDirection(Arm);
                const FVector Dir = LocalSight(Arm).DirectionFrom(Start,Axis);
                const double Reach = TimberWolf::Weapons[int(*Weapon)].MaxMeters * 100.;
                if (Bolt)
                {
                    for (int32 Round = 0; Round < Out[I].Rounds; ++Round)
                    {
                        const double Released = Out[I].RoundTime(Round, Cycle.LastEmission);
                        const double FiredAt = GetWorld()->GetTimeSeconds() - FMath::Clamp(Arsenal.Time-Released,0.,double(Seconds));
                        for (int32 Pellet = 0; Pellet < Definition.Projectile.Pellets; ++Pellet)
                        {
                            const FVector PelletDirection = RangeBoltFlight::PelletAxis(Definition.Projectile, Dir, Pellet);
                            double ContactTravel = Reach;
                            const auto Hit = RangeBoltFlight::Sweep(Definition.Projectile, Start, PelletDirection, 0., Reach, ContactTravel,
                                [&](const FVector& A, const FVector& B, double, double)
                                {
                                    return ARangeDuelGameMode::SceneTrace(GetWorld(), A, B, this);
                                });
                            TracePresentation(I,Hit);
                            PredictedBolts.Add({Start,PelletDirection,FiredAt,ContactTravel,I,Sequence});
                        }
                    }
                    TriggerMuzzleBlast(I, Dir);
                }
                else TracePresentation(I,ARangeDuelGameMode::SceneTrace(GetWorld(), Start, Start + Dir * Reach, this));
            }
            continue;
        }
        if (Cycle.BurnLeft <= 0.) { PresentBeam(I,{},false); continue; }
        const auto Region = Arsenal.GetLoadout().RegionForMount(I);
        const bool Arm = !IsArmLocked() && (Region == MechChassis::ERegion::LeftArm || Region == MechChassis::ERegion::RightArm);
        auto Offset = JetAim.Offset;
        auto& Burn = BeamJetAim[I];
        if (Out[I].Starts || Burn.Ascent != JetAim.Ascent) Burn = {JetAim.Ascent,Offset};
        if (Systems.bJets && !Systems.bGrounded && Systems.VerticalSpeed > 0.) Offset = Burn.Offset;
        const FVector Axis = FRangeJetAim::Direction(Arm ? GetWeaponAimDirection() : GetSightDirection(),Offset);
        const FVector Eye = GetSightOrigin(), Muzzle = GetMuzzleLocation(I);
        const auto Aim = ARangeDuelGameMode::SceneTrace(GetWorld(),Eye,Eye+Axis*GetSightRange(),this);
        const double Reach = TimberWolf::Weapons[int(*Weapon)].MaxMeters * 100.;
        const FVector End = Muzzle + Aim.DirectionFrom(Muzzle,Axis) * Reach;
        const auto Hit = ARangeDuelGameMode::SceneTrace(GetWorld(),Muzzle,End,this);
        PresentBeam(I,Hit.Point,true);
        TracePresentation(I,Hit);
    }
}
void ARangeDuelWalker::Present(float)
{
    if (!IsLocallyControlled())
    {
        SeenBarrels.SetNumZeroed(Barrels.Num());
        for (const auto& B : Barrels)
        {
            if (!SeenBarrels.IsValidIndex(B.Mount) || B.Mount >= int(TimberWolf::Hardpoints.size())) continue;
            const auto Weapon = Arsenal.MountedWeapon(B.Mount);
            if (!Weapon) continue;
            if (SeenBarrels[B.Mount] != B.Serial && B.Serial && WeaponEmitters[B.Mount])
            {
                auto* Emitter = WeaponEmitters[B.Mount].Get();
                const bool bLaser = TimberWolf::WeaponDefinition(*Weapon).Delivery == Armory::EDelivery::Beam;
                Emitter->SetSound(bLaser ? StartBurnSound(B.Mount,*Weapon) : GetMountFiringSound(B.Mount,*Weapon,B.bLastRound));
                Emitter->Play();
                if (!B.Beam)
                {
                    const FVector Muzzle = GetMuzzleLocation(B.Mount);
                    TriggerMuzzleBlast(B.Mount, (FVector(B.End) - Muzzle).GetSafeNormal(UE_SMALL_NUMBER, GetActorForwardVector()));
                }
            }
            SeenBarrels[B.Mount] = B.Serial;
            PresentBeam(B.Mount,B.End,B.Beam);
        }
    }
    else
    {
        const double Now = GetWorld()->GetTimeSeconds();
        if (HitArm != SeenArm || HitTorso != SeenTorso)
        {
            if (HitArm != SeenArm) LastArmConfirmation = Now;
            if (HitTorso != SeenTorso) LastTorsoConfirmation = Now;
            SeenArm = HitArm; SeenTorso = HitTorso;
            HitFeedbackTimerStart = Now;
        }
    }
    Bolts.Reset(); Missiles.Reset();
    const double Now = GetWorld()->GetTimeSeconds();
    const double DisplayAhead = FMath::Clamp(Now-LastArrival,0.,1./30.);
    for (const auto& F : Flight)
    {
        if (F.Mount >= int(TimberWolf::Hardpoints.size()) || !Arsenal.MountedWeapon(F.Mount)) continue;
        if (F.Missile)
        {
            auto& Missile = Missiles.AddDefaulted_GetRef();
            Missile.Position = F.Tip; Missile.Direction = F.Axis; Missile.Hardpoint = F.Mount;
            Missile.Distance = F.Distance; Missile.Start = FVector(F.Tip)-FVector(F.Axis)*F.Distance;
        }
        else
        {
            PredictedBolts.RemoveAll([&](const FPredictedBolt& P){return P.Mount == F.Mount && FMath::Abs(P.Command-F.Release) <= 4;});
            const auto Item = *Arsenal.MountedWeapon(F.Mount);
            const auto& Round = TimberWolf::WeaponDefinition(Item).Projectile;
            const double Advance = Round.MetersPerSecond * 100. * DisplayAhead;
            const FVector Ahead = FVector(F.Tip) + RangeBoltFlight::Offset(Round, F.Axis, F.Distance + Advance)
                - RangeBoltFlight::Offset(Round, F.Axis, F.Distance);
            FHitResult Cover;
            if (!GetWorld()->LineTraceSingleByChannel(Cover,F.Tip,Ahead,ECC_Visibility,FCollisionQueryParams(SCENE_QUERY_STAT(DuelBoltVisual),true,this)))
                Bolts.Add({Ahead,F.Axis,F.Distance+Advance,F.Mount,0.});
        }
    }
    for (int32 I=PredictedBolts.Num()-1; I>=0; --I)
    {
        const auto& P = PredictedBolts[I];
        const auto Item = Arsenal.MountedWeapon(P.Mount);
        const double Traveled = Item ? FMath::Max(0.,Now-P.StartTime)*TimberWolf::WeaponDefinition(*Item).Projectile.MetersPerSecond*100. : P.Limit;
        if (Traveled >= P.Limit || NetPose.Ack > P.Command+12) PredictedBolts.RemoveAtSwap(I);
        else Bolts.Add({P.Start + RangeBoltFlight::Offset(TimberWolf::WeaponDefinition(*Item).Projectile, P.Direction, Traveled),P.Direction,Traveled,P.Mount,0.});
    }
    UpdateWeaponVisuals(0.f);
}
