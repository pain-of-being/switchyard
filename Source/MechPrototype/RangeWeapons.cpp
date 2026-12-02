#include "RangeWalker.h"
#include "RangeCanyonBattle.h"
#include "RangeBoltFlight.h"
#include "RangeDuelWalker.h"
#include "RangeDuelGameMode.h"
#include "RangeImpactFXComponent.h"
#include "RangeClassicAudio.h"
#include "RangeWeaponPresentation.h"
#include "TimberWolfMeshComponent.h"

#include "Components/AudioComponent.h"
#include "Components/InputComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RangeGameMode.h"

using MechChassis::ERegion;
using TimberWolf::EWeapon;
using TimberWolf::Hardpoints;
using TimberWolf::Weapons;

namespace
{
// The October 2017 seeker holds a completed lock for two seconds inside its 25-degree cone.
constexpr float MissileLockDecay = 2.f;

bool IsArm(ERegion Region) { return Region == ERegion::LeftArm || Region == ERegion::RightArm; }

bool OpensLRMSalvo(const TimberWolf::FArsenal& Arsenal, const TimberWolf::FEmissions& Emissions, int32 FirstMount)
{
    const double StartedAt = Arsenal.Cycles[FirstMount].LastStart;
    // Simultaneous racks share the arsenal's exact fixed-step start, unlike successive chain-fire pulls.
    for (int32 Mount = 0; Mount < FirstMount; ++Mount)
        if (Emissions[Mount].Starts && Emissions[Mount].Missiles && Arsenal.Cycles[Mount].LastStart == StartedAt &&
            TimberWolf::IsGuidedRack(Arsenal.MountedWeapon(Mount)) &&
            !TimberWolf::WeaponDefinition(*Arsenal.MountedWeapon(Mount)).Missile.bNeedsLock) return false;
    return true;
}

float HitFeedbackStrength(double Now, double LastHit, double TimerStart)
{
    constexpr double TickSeconds = .066;
    if (TimerStart < 0. || LastHit < TimerStart || Now < LastHit || Now - LastHit >= 6. * TickSeconds) return 0.f;
    // MWO resets the hit counter while keeping its 66 ms timer running. Ticks 1–3
    // hold full alpha, ticks 4 and 5 fade to 2/3 and 1/3, and the sixth clears it.
    const int32 CurrentTick = FMath::FloorToInt((Now - TimerStart) / TickSeconds + 1.e-7);
    const int32 LastHitTick = FMath::FloorToInt((LastHit - TimerStart) / TickSeconds + 1.e-7);
    return FMath::Clamp((6 - (CurrentTick - LastHitTick)) / 3.f, 0.f, 1.f);
}

void PlaceBeam(UStaticMeshComponent& Beam, const FVector& Start, const FVector& End, double Diameter)
{
    const FVector Segment = End - Start;
    const double Length = Segment.Size();
    if (Length <= UE_KINDA_SMALL_NUMBER || !Beam.GetStaticMesh())
    {
        Beam.SetVisibility(false);
        return;
    }
    const auto Bounds = Beam.GetStaticMesh()->GetBounds();
    const FVector Scale = FVector(Diameter, Diameter, Length) / (2. * Bounds.BoxExtent);
    const FQuat Rotation = FRotationMatrix::MakeFromZ(Segment).ToQuat();
    Beam.SetWorldTransform(FTransform(Rotation, (Start + End) * .5 - Rotation.RotateVector(Bounds.Origin * Scale), Scale));
    Beam.SetVisibility(true);
}
}

namespace
{
// Trigger slots, in binding order. Slot bits live in HeldFireSlots.
const TCHAR* const FireActions[] = {TEXT("FireGroup1"), TEXT("FireGroup2"), TEXT("FireGroup3"), TEXT("FireGroup4"),
    TEXT("FireGroup5"), TEXT("FireGroup6"), TEXT("FireMouse1"), TEXT("FireMouse2"), TEXT("FireMouse3"),
    TEXT("FireMouse4"), TEXT("AlphaStrike"), TEXT("FireSelected")};
constexpr int32 FirstMouseSlot = 6;
constexpr int32 AlphaSlot = 10;
constexpr int32 SelectedSlot = 11;
static_assert(UE_ARRAY_COUNT(FireActions) <= 16, "HeldFireSlots is 16 bits wide");
}

void ARangeWalker::SetupWeaponInput(UInputComponent* Input)
{
    for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(FireActions); ++Slot)
    {
        FInputActionBinding Press(FireActions[Slot], IE_Pressed);
        Press.ActionDelegate = FInputActionHandlerSignature::CreateUObject(this, &ARangeWalker::PressGroup, Slot);
        Input->AddActionBinding(Press);
        FInputActionBinding Release(FireActions[Slot], IE_Released);
        Release.ActionDelegate = FInputActionHandlerSignature::CreateUObject(this, &ARangeWalker::ReleaseGroup, Slot);
        Input->AddActionBinding(Release);
    }
    const struct { const TCHAR* Action; int32 Mounts; int32 Groups; } Moves[] = {
        {TEXT("GroupUp"), -1, 0}, {TEXT("GroupDown"), 1, 0}, {TEXT("GroupLeft"), 0, -1}, {TEXT("GroupRight"), 0, 1}};
    for (const auto& Move : Moves)
    {
        FInputActionBinding Press(Move.Action, IE_Pressed);
        Press.ActionDelegate = FInputActionHandlerSignature::CreateUObject(this, &ARangeWalker::MoveGroupCursor,
            Move.Mounts, Move.Groups);
        Input->AddActionBinding(Press);
    }
    Input->BindAction(TEXT("GroupAssign"), IE_Pressed, this, &ARangeWalker::AssignCursorMount);
    Input->BindAction(TEXT("ChainFire"), IE_Pressed, this, &ARangeWalker::ToggleCursorChain);
    Input->BindAction(TEXT("Target"), IE_Pressed, this, &ARangeWalker::SelectTarget);
    Input->BindAction(TEXT("ChangeTargetRange"), IE_Pressed, this, &ARangeWalker::ChangeTargetRange);
}

unsigned ARangeWalker::SlotTrigger(int32 Slot) const
{
    if (Slot < FirstMouseSlot) return 1u << Slot;
    if (Slot < AlphaSlot) return 1u << (Slot - FirstMouseSlot);
    if (Slot == AlphaSlot) return TimberWolf::AlphaBit;
    return Slot == SelectedSlot ? 1u << (GroupCursorGroup - 1) : 0u;
}

unsigned ARangeWalker::HeldTriggerMask() const
{
    unsigned Mask = 0;
    for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(FireActions); ++Slot)
        if (HeldFireSlots >> Slot & 1u) Mask |= SlotTrigger(Slot);
    return Mask | BotTriggerMask;
}

bool ARangeWalker::IsGroupTriggered(int32 Group) const
{
    const unsigned Mask = HeldTriggerMask();
    return TimberWolf::FGroupSetup::ValidGroup(Group) && ((Mask >> (Group - 1) & 1u) || (Mask & TimberWolf::AlphaBit));
}

void ARangeWalker::PressGroup(int32 Slot)
{
    if (!CanOperateWeapons()) return;
    HeldFireSlots |= static_cast<uint16>(1u << Slot);
    // Queue as well as hold, so a tap shorter than one simulation step still fires.
    const unsigned Trigger = SlotTrigger(Slot);
    if (auto* Duel = Cast<ARangeDuelWalker>(this)) Duel->QueueTrigger(Trigger);
    if (Trigger & TimberWolf::AlphaBit) Arsenal.QueueAlpha();
    Arsenal.QueueGroups(Trigger);
}

void ARangeWalker::ReleaseGroup(int32 Slot)
{
    HeldFireSlots &= static_cast<uint16>(~(1u << Slot));
}

void ARangeWalker::MoveGroupCursor(int32 Mounts, int32 Groups)
{
    const int32 MountCount = static_cast<int32>(Hardpoints.size());
    if (Mounts)
    {
        const int32 Direction = Mounts > 0 ? 1 : -1;
        int32 Next = GroupCursorMount == INDEX_NONE && Direction < 0 ? 0 : GroupCursorMount;
        GroupCursorMount = INDEX_NONE;
        for (int32 Step = 0; Step < MountCount; ++Step)
        {
            Next = (Next + Direction + MountCount) % MountCount;
            if (Arsenal.MountedWeapon(Next))
            {
                GroupCursorMount = Next;
                break;
            }
        }
    }
    GroupCursorGroup = (GroupCursorGroup - 1 + Groups + TimberWolf::GroupCount) % TimberWolf::GroupCount + 1;
}

void ARangeWalker::AssignCursorMount()
{
    if (!Arsenal.MountedWeapon(GroupCursorMount)) return;
    Arsenal.Groups.Toggle(GroupCursorMount, GroupCursorGroup);
    SavePilotWeaponGroups();
}

void ARangeWalker::ToggleCursorChain()
{
    Arsenal.ToggleChain(GroupCursorGroup);
    SavePilotWeaponGroups();
}

void ARangeWalker::ResetWeaponGroupsToFactory()
{
    Arsenal.ResetGroups();
    SavePilotWeaponGroups();
    GroupCursorMount = INDEX_NONE;
    GroupCursorGroup = 1;
    MoveGroupCursor(1, 0);
}

bool ARangeWalker::MountOnline(int32 Index) const
{
    if (!Arsenal.MountedWeapon(Index) || Damage.IsMechDestroyed()) return false;
    const ERegion Region = Arsenal.GetLoadout().RegionForMount(Index);
    return !Damage.IsDisabled(Region);
}

FVector ARangeWalker::GetMuzzleLocation(int32 Index) const
{
    const auto* Model = GetFittedModel(Index);
    if (Model && Model->GetStaticMesh()) return Model->GetSocketLocation(RangeWeaponArt::Exit);
    return ChassisMesh->GetSocketLocation(MuzzleSockets[Index]);
}

FRangeGroupReadiness ARangeWalker::GetGroupReadiness(int32 Group) const
{
    FRangeGroupReadiness Result;
    if (!TimberWolf::FGroupSetup::ValidGroup(Group)) return Result;
    const bool bPowered = CanOperateWeapons() && !Arsenal.Shutdown;
    const double ChainRemaining = Arsenal.Groups.IsChained(Group) ? Arsenal.ChainReadyAt[Group - 1] - Arsenal.Time : 0.;
    const float ChainRecharge = static_cast<float>(FMath::Clamp(1. - ChainRemaining / TimberWolf::ChainDelay, 0., 1.));
    for (int32 I = 0; I < static_cast<int32>(TimberWolf::Hardpoints.size()); ++I)
    {
        if (!Arsenal.Groups.Has(I, Group) || !Arsenal.MountedWeapon(I)) continue;
        ++Result.Assigned;
        const auto Readout = Arsenal.Readout(I, IsMountOnline(I));
        if (!bPowered || Readout.State == TimberWolf::EMountState::Offline || Readout.Ammo == 0) continue;
        ++Result.Available;
        const float Recharge = 1.f - FMath::Clamp(static_cast<float>(Readout.Cooldown), 0.f, 1.f);
        Result.Recharge += FMath::Min(ChainRecharge, Recharge);
        if (Arsenal.Cycles[I].ReadyAt <= Arsenal.Time + 1.e-9 && ChainRemaining <= 1.e-9) ++Result.Ready;
    }
    if (Result.Assigned) Result.Recharge /= Result.Assigned;
    return Result;
}

FRangeWeaponGroupStatus ARangeWalker::GetWeaponGroupStatus(int32 Group) const
{
    FRangeWeaponGroupStatus Status;
    if (!TimberWolf::FGroupSetup::ValidGroup(Group)) return Status;
    FString& Mounts = GroupMountLabels[Group - 1];
    Mounts.Reset();
    int32 FirstType = INDEX_NONE;
    for (int32 Index = 0; Index < MuzzleSockets.Num(); ++Index)
    {
        const auto Weapon = Arsenal.MountedWeapon(Index);
        if (!Weapon || !Arsenal.Groups.Has(Index, Group)) continue;
        const int32 Type = static_cast<int32>(*Weapon);
        if (FirstType == INDEX_NONE)
        {
            FirstType = Type;
            Status.Name = *WeaponNames[Index];
        }
        else if (FirstType != Type) Status.Name = TEXT("MIXED");
        const FString Location = UTF8_TO_TCHAR(TimberWolf::MountLocation(Arsenal.GetLoadout().RegionForMount(Index)));
        if (!Mounts.Contains(Location)) Mounts += (Mounts.IsEmpty() ? TEXT("") : TEXT(" ")) + Location;
        // A group naming several ammunition bins reports the one that will run dry first.
        const int32 Ammo = Arsenal.Ammo(*Weapon);
        if (Ammo >= 0) Status.Ammo = Status.Ammo < 0 ? Ammo : FMath::Min(Status.Ammo, Ammo);
        ++Status.Installed;
        if (!MountOnline(Index)) continue;
        ++Status.Online;
        const auto Readout = Arsenal.Readout(Index, true);
        Status.CooldownFraction = FMath::Max(Status.CooldownFraction, static_cast<float>(Readout.Cooldown));
        Status.bFiring |= Readout.State == TimberWolf::EMountState::Firing;
    }
    Status.Mounts = *Mounts;
    return Status;
}

void ARangeWalker::SetContact(ARangeWalker* Contact)
{
    if (Contact == GetSelectedContact()) return;
    const bool bSwitch = GetSelectedContact() != nullptr;
    ClearContact();
    if (!Contact) return;
    if (const auto* Stored = ContactMemory.Find(Contact))
        TargetScan.Elapsed = FMath::Max(0., Stored->Seconds - (GetWorld()->GetTimeSeconds() - Stored->LastSelected));
    SelectedContact = Contact;
    bTargetSelected = true;
    if (auto* Duel = Cast<ARangeDuelWalker>(this); Duel && GetNetMode() == NM_Client) Duel->BeginLocalScan();
    // Start the readout on selection. Subsequent sensor ticks supply the elapsed time.
    TargetScan.Advance(0., FVector::Dist2D(GetActorLocation(), Contact->GetActorLocation()), true, SensorRangeCm());
    PlayContactVoice(bSwitch);
}

bool ARangeWalker::DecaysLostContact() const
{
    // The local pilot's own target. Bot seats mirror their controller's choice, and a network duel resolves
    // each pilot's selection on the host from the contacts it replicates.
    return !bBotPilot && !IsA<ARangeDuelWalker>() && CanUseSensors();
}

void ARangeWalker::ClearContact()
{
    const double Now = GetWorld()->GetTimeSeconds();
    for (auto It = ContactMemory.CreateIterator(); It; ++It)
        if (!It.Key().IsValid() || Now - It.Value().LastSelected >= It.Value().Seconds) It.RemoveCurrent();
    if (SelectedContact.IsValid() && TargetScan.Elapsed > 0.)
        ContactMemory.Add(SelectedContact, {TargetScan.Elapsed, Now});
    bTargetSelected = false;
    TargetScan = {};
    ContactLostSeconds = 0.f;
    bContactHeld = false;
    SelectedContact.Reset();
    LastManualPriority.Reset();
    DropMissileLock();
}

void ARangeWalker::DropMissileLock()
{
    const float Previous = LockFraction;
    MissileRingProgress = LockFraction = LockDecayLeft = 0.f;
    UpdateLockSound(Previous);
    bLockHeld = false;
}

ARangeWalker::FContactOrder ARangeWalker::RankedSensorContacts() const
{
    FContactOrder Order;
    const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    const auto* Duel = Cast<ARangeDuelWalker>(this);
    if (!CanUseSensors() || (!Range && !Duel)) return Order;
    const auto Roster = Range ? Range->GetHostilesFor(*this) : Duel->VisibleContacts();
    for (auto* Contact : Roster)
        if ((!Duel || Duel->IsOpponent(Cast<ARangeDuelWalker>(Contact))) && IsSensorContact(Contact)) Order.Add(Contact);
    if (Order.Num() < 2) return Order;

    const FVector Eye = GetSightOrigin(), Aim = GetWeaponAimDirection();
    const auto* UnderSight = Range ? TraceSightRay(*Range, Aim).Walker :
        ARangeDuelGameMode::SceneTrace(GetWorld(), Eye, Eye + Aim * GetSightRange(), this).Walker;
    const FVector Right = FVector::CrossProduct(FVector::UpVector, Aim).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);
    // The native R list promotes the mech under the sight, then sorts by lateral distance in world space.
    const auto Priority = [&](const ARangeWalker& Contact)
    {
        return &Contact == UnderSight ? -1. : FMath::Abs(FVector::DotProduct(Contact.GetActorLocation() - Eye, Right));
    };
    Order.StableSort([&](const ARangeWalker& A, const ARangeWalker& B) { return Priority(A) < Priority(B); });
    return Order;
}

void ARangeWalker::SelectTarget()
{
    if (!CanUseSensors()) return;
    const auto Order = RankedSensorContacts();
    if (Order.IsEmpty())
    {
        // With nothing on the scope the key leaves a decaying target to run out its hold. Comma clears it.
        if (!DecaysLostContact()) ClearContact();
        LastManualPriority.Reset();
        return;
    }
    auto* First = Order[0];
    const int32 Current = Order.IndexOfByKey(GetSelectedContact());
    // The client's key is "next target". Moving the sight to a different priority contact starts there. Repeated
    // presses traverse the list and wrap, so the key never leaves the pilot without a target while one is on the scope.
    const bool bNewPriority = First != LastManualPriority.Get() && First != GetSelectedContact();
    SetContact(Order[bNewPriority ? 0 : (Current + 1) % Order.Num()]);
    LastManualPriority = First;
}

void ARangeWalker::CycleContact(int32 Direction)
{
    if (auto* Duel = Cast<ARangeDuelWalker>(this); Duel && GetNetMode() == NM_Client)
    {
        Duel->CycleVisibleContact(Direction);
        return;
    }
    const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    if (!Range || !CanUseSensors()) return;
    TArray<ARangeWalker*> Seen;
    for (auto* Contact : Range->GetHostilesFor(*this)) if (IsSensorContact(Contact)) Seen.Add(Contact);
    if (Seen.IsEmpty()) { ClearContact(); return; }
    const int32 Current = Seen.IndexOfByKey(GetSelectedContact());
    const int32 Next = Current == INDEX_NONE ? (Direction > 0 ? 0 : Seen.Num()-1) :
        (Current + Direction + Seen.Num()) % Seen.Num();
    SetContact(Seen[Next]);
}

void ARangeWalker::ChangeTargetRange()
{
    auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    if (Range && Range->CycleTargetDistance()) ResetDrill();
}

void ARangeWalker::ResetDrill()
{
    if (GetNetMode() == NM_Client && IsA<ARangeDuelWalker>()) return;
    auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    if (Range && Range->GetCanyonBattle()) return;
    if (Range)
    {
        for (auto* Contact : Range->GetHostiles()) if (Contact) Contact->ResetTarget();
        if (auto* Friendly = Range->GetRangeFriendly()) Friendly->ResetImpactEffects();
    }
    // Rearm and repair keep the pilot's current fit and weapon groups.
    Arsenal.Rearm();
    ResetWeaponTravel();
    if (Systems.Page != ERangePage::Cockpit) SetPage(ERangePage::Cockpit);
    RestorePilotChassis();
}

void ARangeWalker::RestorePilotChassis()
{
    if (Systems.Power == ERangePower::Ejected || Damage.IsMechDestroyed()) bEnteredWaterThisDrop = false;
    TagExpires = NarcExpires = -1.;
    ClearContact();
    ContactMemory.Reset();
    LimpSpeedLimitKph = 15.f;
    ResetImpactEffects();
    ResetWreckage();
    Damage.Reset();
    ResetPilotSystems();
    for (const auto Region : MechChassis::AllRegions) PaintRegion(Region);
}

bool ARangeWalker::SharesDesignation(const ARangeWalker* Target) const
{
    if (!Target || Target == this || Target->Damage.IsMechDestroyed()) return false;
    if (const auto* Duel = Cast<ARangeDuelWalker>(this))
        return Duel->IsOpponent(Cast<ARangeDuelWalker>(Target));
    const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    if (Range && Range->GetCanyonBattle()) return Range->GetCanyonBattle()->Opponents(this, Target);
    return Range && Range->GetHostiles().Contains(const_cast<ARangeWalker*>(this)) !=
        Range->GetHostiles().Contains(const_cast<ARangeWalker*>(Target));
}

void ARangeWalker::RecordImpact(const FRangeContact& Contact, int32 Index, float Amount, double FlightTime)
{
    // A duel host lands same-tick hitscan contacts only after every pilot has fired, so a lethal sample earlier in the
    // tick cannot switch off the other pilot's accepted samples. Solo play and the projectile phase land at once.
    if (auto* Duel = Cast<ARangeDuelWalker>(this))
        if (auto* Host = GetWorld()->GetAuthGameMode<ARangeDuelGameMode>(); Host && Host->DeferContact(*Duel, Contact, Index, Amount, FlightTime))
            return;
    const auto Weapon = Arsenal.MountedWeapon(Index);
    if (!Weapon) return;
    if (TimberWolf::WeaponDefinition(*Weapon).IsNARC() && SharesDesignation(Contact.Walker))
        Contact.Walker->NarcExpires = GetWorld()->GetTimeSeconds() + 22.;
    LastShot.Time = GetWorld()->GetTimeSeconds();
    LastShot.Hardpoint = Index;
    LastShot.Impact = Contact.Point;
    LastShot.Normal = Contact.Normal;
    LastShot.Bone = Contact.Bone;
    LastShot.Victim = Contact.Walker;
    LastShot.Facing = Contact.Facing;
    LastShot.bHitWorld = Contact.bWorld;
    LastShot.bHitChassis = Contact.Walker != nullptr;
    LastShot.Damage = {};
    const bool bContact = Contact.Walker || Contact.bWorld;
    bool bContinue = false;
    if (TimberWolf::WeaponDefinition(*Weapon).Delivery == Armory::EDelivery::Beam)
    {
        auto& Previous = LaserContacts[Index];
        const double Burn = Arsenal.Cycles[Index].ReadyAt;
        bContinue = bContact && Previous.bHit && Previous.Burn == Burn &&
            Previous.Surface.Get() == Contact.Surface && Previous.Bone == Contact.Bone;
        Previous.Surface = Contact.Surface;
        Previous.Bone = Contact.Bone;
        Previous.Burn = Burn;
        Previous.bHit = bContact;
    }
    if (bContact)
    {
        auto* Receiver = Contact.Walker ? Contact.Walker : this;
        FVector Point = Contact.Point, Normal = Contact.Normal;
        if (Contact.Walker && FlightTime >= 0.) Receiver->GetCurrentImpact(Contact, FlightTime, Point, Normal);
        Receiver->ImpactFX->RecordImpact(TimberWolf::WeaponDefinition(*Weapon), Point, Normal,
            Contact.Surface, Contact.Bone, this, Index, bContinue);
    }
    if (Contact.Walker)
    {
        LastShot.Damage = Contact.Walker->ApplySurfaceDamage(Contact, Amount, this,
            static_cast<float>(TimberWolf::WeaponDefinition(*Weapon).Projectile.Splash));
        if (!Contact.bProtected && (LastShot.Damage.ArmorDamage > 0.f || LastShot.Damage.StructureDamage > 0.f))
        {
            const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
            if (auto* Battle = Range ? Range->GetCanyonBattle() : nullptr; Battle && Battle->IsRecordingCombat())
                Battle->RecordLandedHit(*this, *Contact.Walker, Index,
                    UTF8_TO_TCHAR(TimberWolf::Weapons[static_cast<std::size_t>(*Weapon)].Name),
                    UTF8_TO_TCHAR(MechChassis::GetRegionName(LastShot.Damage.Region)),
                    LastShot.Damage.ArmorDamage, LastShot.Damage.StructureDamage);
            if (Range && Range->GetHostiles().Contains(Contact.Walker))
            {
                if (HitFeedbackStrength(LastShot.Time, FMath::Max(LastArmConfirmation, LastTorsoConfirmation),
                    HitFeedbackTimerStart) == 0.f) HitFeedbackTimerStart = LastShot.Time;
                (IsArm(Arsenal.GetLoadout().RegionForMount(Index)) ? LastArmConfirmation : LastTorsoConfirmation) = LastShot.Time;
            }
            // Damage that landed on another mech also reaches its own pilot's cockpit.
            const FVector Travel = Contact.Point - GetMuzzleLocation(Index);
            Contact.Walker->NoteIncomingHit(TimberWolf::WeaponDefinition(*Weapon), Travel.IsNearlyZero() ? -Contact.Normal : Travel);
        }
    }
    if (auto* Duel = Cast<ARangeDuelWalker>(this)) Duel->NoteContact(Contact, Index, LastShot.Damage);
}

void ARangeDuelWalker::PresentBeam(int32 Mount, const FVector& End, bool Active)
{
    if (!WeaponBeams.IsValidIndex(Mount) || !WeaponBeams[Mount]) return;
    const auto Weapon = Arsenal.MountedWeapon(Mount);
    if (!Active || !Weapon) { WeaponBeams[Mount]->SetVisibility(false); return; }
    PlaceBeam(*WeaponBeams[Mount], GetMuzzleLocation(Mount), End, TimberWolf::WeaponDefinition(*Weapon).Look.WidthCm);
}

float ARangeWalker::GetHitConfirmation(bool bArm) const
{
    return HitFeedbackStrength(GetWorld()->GetTimeSeconds(), bArm ? LastArmConfirmation : LastTorsoConfirmation,
        HitFeedbackTimerStart);
}

void ARangeWalker::UpdateWeapons(ARangeGameMode& Range, float Seconds)
{
    TimberWolf::FOnlineMounts Online{};
    bool bHasStreak = false;
    double StreakRange = -1.;
    bool bHasLauncher = Missiles.ContainsByPredicate([this](const FRangeMissile& Shot) { return TimberWolf::IsGuidedRack(Arsenal.MountedWeapon(Shot.Hardpoint)); });
    for (int32 Index = 0; Index < MuzzleSockets.Num(); ++Index)
    {
        Online[Index] = MountOnline(Index);
        const auto Weapon = Arsenal.MountedWeapon(Index);
        bHasStreak |= Online[Index] && Weapon && TimberWolf::WeaponDefinition(*Weapon).Missile.bNeedsLock;
        bHasLauncher |= Online[Index] && TimberWolf::IsGuidedRack(Arsenal.MountedWeapon(Index));
    }
    if (bTargetSelected)
    {
        const auto* Contact = GetSelectedContact();
        if (!Contact || Contact->Damage.IsMechDestroyed()) ClearContact();
        const FVector Eye = GetSightOrigin();
        const FVector Center = bTargetSelected ? Contact->GetRegionCenter(ERegion::Hull) : Eye;
        const bool bVisible = bTargetSelected && IsSensorContact(Contact);
        // Target decay: the pilot keeps a lost target, its running scan and its readout for the target decay time.
        const bool bDecays = bTargetSelected && DecaysLostContact();
        ContactLostSeconds = bVisible ? 0.f : ContactLostSeconds + Seconds;
        bContactHeld = bDecays && !bVisible && ContactLostSeconds <= RangeSensors::TargetDecaySeconds;
        const double DistanceCm = Contact ? FVector::Dist2D(GetActorLocation(), Contact->GetActorLocation()) : 0.;
        TargetScan.Advance(Seconds, DistanceCm, bVisible || bContactHeld, SensorRangeCm(),
            !bBotPilot && !bDecays && CanUseSensors() ? RangeSensors::PilotScanGraceSeconds : 0.);
        const bool bCanLock = bTargetSelected && bHasLauncher && CanUseSensors();
        const double AimDot = FVector::DotProduct((Center-Eye).GetSafeNormal(), GetWeaponAimDirection());
        const bool bInCone = bCanLock && AimDot > FMath::Cos(FMath::DegreesToRadians(25.));
        const double Now = GetWorld()->GetTimeSeconds();
        const bool Narc = SharesDesignation(Contact) && Contact->NarcExpires > Now;
        const bool Tagged = SharesDesignation(Contact) && Contact->TagExpires > Now;
        const bool bOnTarget = bInCone && (bVisible || Narc) && (Narc || Tagged || (AimDot > .999 ||
            GetAimContact(Range, true).Walker == Contact));
        if (bOnTarget)
        {
            const float Previous = LockFraction;
            // The unmodified October seeker gains one unit per second. Both 2017 ECM modules
            // set weaponlockfactor to 0.5 while their interference is active.
            const float Rate = (Systems.bRig && !Systems.bCounter ? .5f : 1.f) * (Tagged ? 1.5f : Narc ? 1.25f : 1.f);
            LockFraction = FMath::Min(1.f, LockFraction + Seconds * Rate);
            UpdateLockSound(Previous);
            bLockHeld = false;
            if (LockFraction >= 1.f)
            {
                LockDecayLeft = MissileLockDecay;
                LockLastSeen = Contact->GetActorLocation();
            }
        }
        else if (bInCone && LockFraction >= 1.f && LockDecayLeft > Seconds && InDirectSensorRange(Contact->GetActorLocation()))
        {
            // A complete lock outlasts cover alone. Within reach of the pilot's own sensors, a contact still in
            // the cone can only have been lost to a blocked sight line. Jamming shortens that reach, so it drops
            // the lock at once, as do lost power and a sight swung off the contact.
            LockDecayLeft -= Seconds;
            bLockHeld = !bVisible;
            if (bVisible) LockLastSeen = Contact->GetActorLocation();
        }
        else if (bInCone && bVisible && LockFraction > 0.f)
        {
            // Inside the cone, slipping off a visible contact unwinds the October seeker at 2 - cos(angle).
            const float Previous = LockFraction;
            LockFraction = FMath::Max(0.f, Previous - float(2. - AimDot) * Seconds);
            bLockHeld = false;
            UpdateLockSound(Previous);
        }
        else DropMissileLock();
        // The look-crosshair movie moves a quarter of the remaining distance every 30 Hz frame.
        if (bHasStreak && bInCone && bVisible && LockFraction >= 1.f &&
            Range.TraceRange(Eye, Center, this).HasClearSightTo(Contact))
            StreakRange = FVector::Dist(Eye, Center) * .01;
        MissileRingProgress = FMath::Lerp(LockFraction, MissileRingProgress, FMath::Pow(.75f, Seconds * 30.f));
        if (FMath::Abs(LockFraction - MissileRingProgress) < .01f) MissileRingProgress = LockFraction;
        // Once the decay runs out the target is lost and R must acquire it again. A held missile lock or a
        // NARC beacon on the contact keeps it selected.
        if (bDecays && !bVisible && !bContactHeld && !bLockHeld && !Narc) ClearContact();
    }
    auto Sinks = TimberWolf::HeatSinksFor(Damage);
    // Full-speed travel generates 0.3 heat/s on every map.
    Sinks.CoolingPerSecond -= .3 * FMath::Clamp(FMath::Abs(static_cast<double>(GetSpeedFraction())), 0., 1.);
    const auto* NetworkPilot = Cast<ARangeDuelWalker>(this);
    const bool bPoweredAscent = Systems.bJets && !Systems.bGrounded && Systems.VerticalSpeed > 0.f;
    JetAim.Advance(GetWorld()->GetTimeSeconds(), Seconds, bPoweredAscent, IsDragonSlayer());
    struct FSightTrace { FVector Axis = FVector::ZeroVector; FRangeContact Hit; };
    FSightTrace AuthoritySight[2], DisplayedSight[2];
    const auto SightAlong = [&](FSightTrace& Trace, const FVector& Axis) -> const FRangeContact&
    {
        if (Trace.Axis != Axis)
        {
            Trace.Axis = Axis;
            Trace.Hit = TraceSightRay(Range, Axis);
        }
        return Trace.Hit;
    };

    const unsigned Held = HeldTriggerMask();
    const unsigned Requested = Held | Arsenal.QueuedGroups();
    static const bool LegacyPeek = FParse::Param(FCommandLine::Get(), TEXT("CanyonLegacyPeek"));
    const bool CheckCover = bBotPilot && Range.GetCanyonBattle() && (!LegacyPeek || BotPrecisionVolleyMounts);
    TimberWolf::FOnlineMounts ClearToFire{};
    if (CheckCover)
    {
        ClearToFire.fill(true);
        for (int32 Index = 0; Index < MuzzleSockets.Num(); ++Index)
        {
            const auto& Cycle = Arsenal.Cycles[Index];
            if (!Online[Index] || (!(Requested & (Arsenal.Groups.Members[Index] | TimberWolf::AlphaBit)) &&
                Cycle.ChargeStart < 0.)) continue;
            const auto Weapon = Arsenal.MountedWeapon(Index);
            if (!Weapon) continue;
            const auto& Def = TimberWolf::WeaponDefinition(*Weapon);
            if (Cycle.ChargeStart >= 0. && !(BotChargedReleaseMounts & (uint64{1} << Index)))
            {
                // Lifting the trigger to twist, cool or wait for a wingman is not an aimed release.
                ClearToFire[Index] = false;
                continue;
            }
            if (BotAimDistanceCm <= 0. || Def.Delivery == Armory::EDelivery::Missile || Def.IsTAG() || Cycle.BurnLeft > 0. ||
                (Cycle.ReadyAt > Arsenal.Time + Seconds + 1. / 120. && !Def.Projectile.ExtraShots)) continue;
            const bool FreeArm = IsArm(Arsenal.GetLoadout().RegionForMount(Index)) && !IsArmLocked();
            const FVector Axis = FRangeJetAim::Direction(FreeArm ? GetWeaponAimDirection() : GetSightDirection(), JetAim.Offset);
            const auto& OpticHit = SightAlong(AuthoritySight[FreeArm ? 1 : 0], Axis);
            const FVector Muzzle = GetMuzzleLocation(Index);
            const FVector Dir = OpticHit.DirectionFrom(Muzzle, Axis);
            // A sight on a mech gives its exact surface depth. When leading into open space use the
            // pilot's predicted range with room for the near face. Ground behind a target is a valid backdrop.
            const double Depth = OpticHit.Walker ? FVector::Dist(Muzzle, OpticHit.Point) + 1. :
                BotAimDistanceCm - FVector::DotProduct(Muzzle - GetSightOrigin(), Dir) - 400.;
            const double Reach = FMath::Min(Depth, Weapons[static_cast<int32>(*Weapon)].MaxMeters * 100.);
            if (Reach <= 0.) continue;
            FRangeContact FirstHit;
            if (Def.Delivery == Armory::EDelivery::Projectile && Def.Projectile.bFalls)
            {
                double Travel = 0.;
                FirstHit = RangeBoltFlight::Sweep(Def.Projectile, Muzzle, Dir, 0., Reach, Travel,
                    [&](const FVector& From, const FVector& To, double, double) { return Range.TraceRange(From, To, this); });
            }
            else FirstHit = Range.TraceRange(Muzzle, Muzzle + Dir * Reach, this);
            ClearToFire[Index] = !FirstHit.bWorld && (!FirstHit.Walker || Range.GetCanyonBattle()->Opponents(this, FirstHit.Walker));
        }
        if (BotPrecisionVolleyMounts)
        {
            // A single low barrel striking the lip vetoes the entire salvo. Advance still permits
            // held Gauss to wind up behind terrain without emitting a projectile.
            bool AllClear = bBotReleasePrecisionVolley;
            for (int32 I = 0; I < MuzzleSockets.Num() && AllClear; ++I)
                if (BotPrecisionVolleyMounts & (uint64{1} << I))
                    AllClear = Online[I] && ClearToFire[I] && Arsenal.CanStart(I, Online);
            if (!AllClear)
                for (int32 I = 0; I < MuzzleSockets.Num(); ++I)
                    if (BotPrecisionVolleyMounts & (uint64{1} << I)) ClearToFire[I] = false;
        }
    }
    const auto Emissions = Arsenal.Advance(Seconds, Held, Online, CanOperateWeapons(), bHeatOverride, Sinks,
        !NetworkPilot || NetworkPilot->AllowsNewCycles(), StreakRange, CheckCover ? &ClearToFire : nullptr);
    int32 GaussRoundsFired = 0;
    for (int32 Index = 0; Index < MuzzleSockets.Num(); ++Index)
    {
        const auto Weapon = Arsenal.MountedWeapon(Index);
        if (!Weapon) continue;
        const auto& Spec = Weapons[static_cast<int32>(*Weapon)];
        const auto& Definition = TimberWolf::WeaponDefinition(*Weapon);
        const auto& Out = Emissions[Index];
        if (auto* Battle = Range.GetCanyonBattle())
        {
            const int32 Launched = Out.Rounds + Out.Missiles + (Definition.Delivery == Armory::EDelivery::Beam ? Out.Starts : 0);
            if (Launched) Battle->RecordRelease(*this, UTF8_TO_TCHAR(Spec.Name), Launched, Index);
        }
        auto* Beam = WeaponBeams[Index].Get();
        auto* Emitter = WeaponEmitters[Index].Get();
        if (!Online[Index] && Emitter && Emitter->GetPlayState() == EAudioComponentPlayState::Playing)
            Emitter->FadeOut(.035f, 0.f);
        if (Out.bCharge || Out.bHold || Out.bCancel)
        {
            Emitter->Stop();
            const auto Type = static_cast<int32>(*Weapon);
            Emitter->SetSound(Out.bCancel ? CancelSounds[Type] : Out.bHold ? HoldSounds[Type] : ChargeSounds[Type]);
            Emitter->Play();
        }
        const auto& Cycle = Arsenal.Cycles[Index];
        const bool bBurning = Beam && Online[Index] && Cycle.BurnLeft > 0.;
        if (!Out.Starts && !Out.Rounds && !Out.Missiles && Out.BeamDamage <= 0. && !bBurning)
        {
            if (Beam && Beam->IsVisible()) Beam->SetVisibility(false);
            continue;
        }
        const FVector Muzzle = GetMuzzleLocation(Index);
        if (Out.Starts && Definition.Delivery == Armory::EDelivery::Beam && (!Definition.IsTAG() || !Emitter->IsPlaying()))
        {
            USoundWave* Wave = StartBurnSound(Index, *Weapon);
            if (Emitter->Sound != Wave) Emitter->SetSound(Wave);
            Emitter->Play();
        }
        const bool bFreeArm = IsArm(Arsenal.GetLoadout().RegionForMount(Index)) && !IsArmLocked();
        FVector2D Offset = JetAim.Offset;
        if (bPoweredAscent && Definition.Delivery == Armory::EDelivery::Beam)
        {
            // A burn holds its initial error relative to the pilot's aim, including through manual steering.
            auto& Burn = BeamJetAim[Index];
            if (Out.Starts || Burn.Ascent != JetAim.Ascent) Burn = {JetAim.Ascent, Offset};
            Offset = Burn.Offset;
        }
        const FVector Axis = FRangeJetAim::Direction(bFreeArm ? GetWeaponAimDirection() : GetSightDirection(), Offset);
        const FRangeDuelShotPose ShotPose(NetworkPilot, Definition.Delivery == Armory::EDelivery::Beam || TimberWolf::IsMachineGun(*Weapon));
        auto& Trace = (ShotPose.IsActive() ? DisplayedSight : AuthoritySight)[bFreeArm ? 1 : 0];
        const auto& SightHit = SightAlong(Trace, Axis);
        const double Reach = Spec.MaxMeters * 100.;
        if (Definition.Delivery == Armory::EDelivery::Missile)
        {
            const auto& Rack = Definition.Missile;
            const bool bSpokenRack = RangeClassicAudio::SpeaksOncePerRack(Definition);
            if (bSpokenRack && Out.Starts) Emitter->Play();
            if (!bSpokenRack && Out.Starts && Out.Missiles && Rack.bGuided && !Rack.bNeedsLock && IsPlayerControlled() && IsLocallyControlled() &&
                OpensLRMSalvo(Arsenal, Emissions, Index))
                RangeClassicAudio::PlayReaction(this, TEXT("LRMSalvo"));
            const int32 Volleys = FMath::DivideAndRoundUp(Out.Missiles, Rack.VolleySize);
            for (int32 Missile = 0; Missile < Out.Missiles; ++Missile)
            {
                const int32 LaterVolleys = Volleys - 1 - Missile / Rack.VolleySize;
                const double FiredAt = Cycle.LastEmission - LaterVolleys * Rack.VolleyDelay;
                const double Delay = FMath::Clamp(Seconds - (Arsenal.Time - FiredAt), 0., static_cast<double>(Seconds));
                LaunchMissile(Range, Index, SightHit, Axis, Delay);
                if (!bSpokenRack)
                {
                    const auto& Shot = Missiles.Last();
                    UGameplayStatics::PlaySoundAtLocation(this, Emitter->Sound, Shot.Start, .25f,
                        .94f + .012f * ((Shot.Tube * 7 + Index) % 11), 0.f, ImpactFX->GetOrdnanceAttenuation());
                }
            }
        }
        else if (Definition.Delivery == Armory::EDelivery::Projectile)
        {
            if (*Weapon == EWeapon::ISGauss || *Weapon == EWeapon::ClanGauss) GaussRoundsFired += Out.Rounds;
            const FVector BoltDir = SightHit.DirectionFrom(Muzzle, Axis);
            auto* Battle = Range.GetCanyonBattle();
            const int8 AccuracyCohort = Battle && Out.Rounds ?
                Battle->RecordBoltLaunch(*this, Definition, Out.Rounds * Definition.Projectile.Pellets) : -1;
            for (int32 Round = 0; Round < Out.Rounds; ++Round)
            {
                const double FiredAt = Out.RoundTime(Round, Cycle.LastEmission);
                const double Delay = FMath::Clamp(Seconds - (Arsenal.Time - FiredAt), 0., double(Seconds));
                for (int32 Pellet = 0; Pellet < Definition.Projectile.Pellets; ++Pellet)
                {
                    auto& Bolt = Bolts.Add_GetRef({Muzzle, RangeBoltFlight::PelletAxis(Definition.Projectile, BoltDir, Pellet), 0., Index, Delay});
                    Bolt.CanyonAccuracyCohort = AccuracyCohort;
                    if (AccuracyCohort >= 0) Bolt.CanyonIntentDistanceCm = static_cast<float>(BotAimDistanceCm);
                }
            }
            if (Out.Rounds > 0 && (!NetworkPilot || GetNetMode() != NM_Client))
                TriggerMuzzleBlast(Index, BoltDir);
            Emitter->Stop();
            Emitter->SetSound(GetMountFiringSound(Index, *Weapon, Out.bSpentLastRound));
            Emitter->Play();
        }
        else if (TimberWolf::IsMachineGun(*Weapon))
        {
            // PGI's MG rounds are hitscan. The 100 m/s tracer follows the captured finite ray visually.
            const float HalfWidth = static_cast<float>(Definition.Stream.SpreadDegrees * .008);
            const FVector Aim = SightHit.DirectionFrom(Muzzle, Axis);
            const FQuat SpreadBasis = Aim.Rotation().Quaternion();
            for (int32 Round = 0; Round < Out.Rounds; ++Round)
            {
                Emitter->Play();
                const auto Sample = Dispersion.Next(Index);
                const double Horizontal = (2. * Sample.U - 1.) * HalfWidth;
                const double Vertical = (2. * Sample.V - 1.) * HalfWidth;
                const FVector Direction = SpreadBasis.RotateVector(FVector(1., Horizontal, Vertical)).GetSafeNormal();
                auto Impact = Range.TraceRange(Muzzle, Muzzle + Direction * Reach, this);
                ShotPose.RecordContact(Impact);
                const double Distance = FVector::Distance(Muzzle, Impact.Point);
                RecordImpact(Impact, Index, static_cast<float>(Spec.Damage * TimberWolf::DamageFraction(Spec, Distance * .01)));
                const double FiredAt = Cycle.LastEmission - (Out.Rounds - 1 - Round) * Spec.Cooldown;
                const double Delay = FMath::Clamp(Seconds - (Arsenal.Time - FiredAt), 0., static_cast<double>(Seconds));
                if (Distance > UE_KINDA_SMALL_NUMBER) Tracers.Add({Muzzle, Direction, Distance, -Delay});
            }
        }
        else
        {
            auto Impact = Range.TraceBeam(Muzzle, Axis, Reach, SightHit, this);
            if (Definition.IsTAG() && (bBurning || Out.Starts) && SharesDesignation(Impact.Walker) &&
                FVector::DistSquared(Muzzle, Impact.Point) <= Reach * Reach)
                Impact.Walker->TagExpires = GetWorld()->GetTimeSeconds() + 1.;
            if (Out.BeamDamage > 0.)
            {
                if (auto* Battle = Range.GetCanyonBattle()) Battle->RecordBeamTick(*this, Definition, Impact, Out.BeamDamage);
                ShotPose.RecordContact(Impact);
                const double Meters = FVector::Distance(Muzzle, Impact.Point) * .01;
                RecordImpact(Impact, Index, static_cast<float>(Out.BeamDamage * TimberWolf::DamageFraction(Spec, Meters)));
            }
            else if ((!Impact.Walker && !Impact.bWorld) || LaserContacts[Index].Surface.Get() != Impact.Surface ||
                LaserContacts[Index].Bone != Impact.Bone)
                LaserContacts[Index].bHit = false;
            // A beam follows the sights even on display frames between fixed damage steps.
            const double BurnAge = Spec.Burn - Cycle.BurnLeft;
            const auto& Look = TimberWolf::WeaponDefinition(*Weapon).Look;
            double Diameter = Look.WidthCm;
            if (*Weapon == EWeapon::ISMediumPulse)
                Diameter *= .23 + 2.35 * RangeWeaponArt::ISPulseEnvelope(BurnAge, Spec.Burn);
            else if (Look.PulsePeriod > 0.)
            {
                // The main winding and its softer return are the two attacks in PulseFire.wav.
                const double Beat = FMath::Fmod(BurnAge, Look.PulsePeriod);
                const double Main = FMath::Exp(-Beat / .038);
                const double Return = Beat >= Look.PulseReturn ? .53 * FMath::Exp(-(Beat - Look.PulseReturn) / .033) : 0.;
                Diameter = .31 * Look.WidthCm + Look.PulseCm * (Main + Return);
            }
            const bool OriginalPulse = *Weapon == EWeapon::LargePulseIS || *Weapon == EWeapon::LargePulseClan;
            if (OriginalPulse) Diameter = 9.7737074; // Width of laser_beam.cgf in cm before scaling its length to contact.
            PlaceBeam(*Beam, Muzzle, Impact.Point, Diameter);
            // The source .mtl advances #0_1(.05), and every alpha value of frame 1 is zero.
            if (OriginalPulse && FMath::Fmod(BurnAge, .1) >= .05) Beam->SetVisibility(false);
        }
    }
    if (GaussRoundsFired > 0 && CockpitAlerts.Listening) QueueGaussAmmoVoice(GaussRoundsFired);
    const bool bResolveBolts = !Bolts.IsEmpty();
    if (bResolveBolts) Range.QueueBoltFlight(this, Seconds);
    if (!IsA<ARangeDuelWalker>()) UpdateMissiles(Range, Seconds);
    if (!bResolveBolts) UpdateWeaponVisuals(Seconds);
}
