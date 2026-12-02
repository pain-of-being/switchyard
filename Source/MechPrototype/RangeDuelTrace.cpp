#include "RangeDuelTrace.h"
#include "RangeDuelBookmarks.h"
#include "RangeDuelGameMode.h"
#include "RangeDuelGameState.h"
#include "RangeDuelWalker.h"
#include "TimberWolfMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"

namespace
{
int32 PilotId(const ARangeWalker* Mech)
{
    return Mech && Mech->GetPlayerState() ? Mech->GetPlayerState()->GetPlayerId() : INDEX_NONE;
}

FRangeDuelTraceRow NewRow(const ARangeDuelWalker& Shooter, EDuelTraceKind Kind, int32 Mount)
{
    FRangeDuelTraceRow Row;
    Row.Kind = Kind;
    Row.Pilot = PilotId(&Shooter);
    Row.Mount = Mount;
    const UWorld* World = Shooter.GetWorld();
    if (const auto* Board = World->GetGameState<ARangeDuelGameState>())
    {
        Row.Pair = Board->GetPairing();
        Row.Round = Board->GetRound();
    }
    if (const auto* Mode = World->GetAuthGameMode<ARangeDuelGameMode>()) Row.Tick = Mode->SimulationTime();
    return Row;
}

void SetTraceSurface(FRangeDuelTraceRow& Row, const FRangeContact& Hit)
{
    Row.Impact = Hit.Point;
    Row.Surface = Hit.Walker ? EDuelTraceSurface::Mech : Hit.bWorld ? EDuelTraceSurface::Cover : EDuelTraceSurface::Miss;
    Row.Target = PilotId(Hit.Walker);
    Row.Region = int(Hit.Region);
    Row.Facing = int(Hit.Facing);
}
}

void ARangeDuelWalker::TracePresentation(int32 Mount, const FRangeContact& Contact) const
{
    auto Row = NewRow(*this,EDuelTraceKind::Seen,Mount);
    SetTraceSurface(Row,Contact);
    const auto* Other = Cast<ARangeDuelWalker>(Contact.Walker);
    if (!Other) Other = Opponent();
    Row.View = Other ? Other->RenderedTime : LastInput.ViewTime;
    Row.Tick = Row.View;
    Row.Command = Sequence;
    Row.Muzzle = GetMuzzleLocation(Mount);
    if (Other)
    {
        Row.Anchor = PilotId(Other);
        Row.Joint = Other->GetChassisMesh()->GetSocketLocation(Other->ReplayReferenceJoint());
        Row.bJoint = true;
    }
    GetWorld()->GetSubsystem<URangeDuelBookmarks>()->Record(MoveTemp(Row));
}

void ARangeDuelWalker::TraceVerdict(int32 Mount, const FRangeContact& Contact, const MechChassis::FDamageResult& Result) const
{
    auto Row = NewRow(*this,EDuelTraceKind::Verdict,Mount);
    SetTraceSurface(Row,Contact);
    const auto Weapon = Arsenal.MountedWeapon(Mount);
    Row.bMissile = Contact.MissileTube != INDEX_NONE || (Weapon && TimberWolf::WeaponDefinition(*Weapon).Delivery == Armory::EDelivery::Missile);
    Row.Tube = Contact.MissileTube;
    const int32 Release = Row.bMissile ? Contact.MissileCommand : Contact.ReleaseCommand;
    const double LaunchView = Row.bMissile ? Contact.MissileView : Contact.ReleaseView;
    Row.Command = (Release || Row.bMissile) ? Release : Ack;
    Row.View = LaunchView >= 0. ? LaunchView : LastView;
    Row.Test = Contact.DuelTime >= 0. ? Contact.DuelTime : LastView;
    Row.Muzzle = Release ? (Row.bMissile ? Contact.MissileMuzzle : Contact.ReleaseMuzzle) : GetMuzzleLocation(Mount);
    Row.Armor = Result.ArmorDamage;
    Row.Structure = Result.StructureDamage;
    Row.Input = Release ? EDuelTraceInput::Arrival : Row.bMissile ? EDuelTraceInput::Unpaired :
        (float(LastInputTime) == NetPose.Time ? EDuelTraceInput::Fresh : EDuelTraceInput::Held);
    Row.bDisplayed = Contact.Displayed.IsSet();
    const auto* Other = Cast<ARangeDuelWalker>(Contact.Walker);
    if (!Other) Other = Opponent();
    Row.Anchor = PilotId(Other);
    if (Other && Contact.Displayed.IsSet())
    {
        Row.bJoint = Row.bAtImpact = true;
        Row.Joint = Row.AtImpact = Contact.Displayed->ReferenceJoint;
    }
    else if (Other)
    {
        // A projectile can hit a different mech from the one its pilot aimed at.
        FTransform Anchor;
        const FName Joint = Other->ReplayReferenceJoint();
        if (Contact.bMissileJoint && Contact.MissileJointPilot == Row.Anchor)
        {
            Row.bJoint = true;
            Row.Joint = Contact.MissileJoint;
        }
        else if (const auto* Launch = TraceReleaseJoints.Find(FIntPoint(Contact.ReleaseCommand,Mount)); Launch && Launch->Key.Get() == Other)
        {
            Row.bJoint = true;
            Row.Joint = Launch->Value;
        }
        else if (Other->History.GetAnchor(*Other,Joint,-1,Row.View,Anchor))
        {
            Row.bJoint = true;
            Row.Joint = Anchor.GetLocation();
        }
        Row.bAtImpact = Other->History.GetAnchor(*Other,Joint,-1,Row.Test,Anchor);
        if (Row.bAtImpact) Row.AtImpact = Anchor.GetLocation();
    }
    GetWorld()->GetSubsystem<URangeDuelBookmarks>()->Record(MoveTemp(Row));
}

bool ARangeDuelWalker::TraceReferenceJoint(double View, FVector& Joint, const ARangeDuelWalker* Reference) const
{
    const auto* Other = Reference ? Reference : Opponent();
    if (!Other) return false;
    FTransform Anchor;
    if (!Other->History.GetAnchor(*Other,Other->ReplayReferenceJoint(),-1,View,Anchor)) return false;
    Joint = Anchor.GetLocation();
    return true;
}

namespace RangeDuelTrace
{
void MissileLaunch(const ARangeDuelWalker& Shooter, FRangeMissile& Shot, const ARangeWalker* AimTarget)
{
    const auto* Other = Cast<ARangeDuelWalker>(Shot.bGuided ? Shot.Recipient.Get() : AimTarget);
    const int32 Intended = PilotId(Other);
    if (!Other) Other = Shooter.Opponent();
    Shot.bReleaseJoint = Shot.ReleaseView >= 0. && Shooter.TraceReferenceJoint(Shot.ReleaseView,Shot.ReleaseJoint,Other);
    Shot.ReleaseJointPilot = PilotId(Other);
    auto Row = NewRow(Shooter,EDuelTraceKind::Launch,Shot.Hardpoint);
    Row.Command = Shot.ReleaseCommand;
    Row.Tube = Shot.Tube;
    Row.View = Shot.ReleaseView;
    Row.Muzzle = Shot.Start;
    Row.bJoint = Shot.bReleaseJoint;
    Row.Joint = Shot.ReleaseJoint;
    Row.Target = Intended;
    Shooter.GetWorld()->GetSubsystem<URangeDuelBookmarks>()->Record(MoveTemp(Row));
}

void MissileArrival(const ARangeDuelWalker& Shooter, const FRangeMissile& Shot, const FRangeContact& Impact)
{
    auto Row = NewRow(Shooter,EDuelTraceKind::Arrival,Shot.Hardpoint);
    SetTraceSurface(Row,Impact);
    Row.Command = Shot.ReleaseCommand;
    Row.Tube = Shot.Tube;
    Row.View = Shot.ReleaseView;
    Row.ArrivalCommand = Shooter.AcceptedCommand();
    Row.Test = Shooter.AcceptedView();
    Row.Muzzle = Shot.Start;
    Shooter.GetWorld()->GetSubsystem<URangeDuelBookmarks>()->Record(MoveTemp(Row));
}
}
