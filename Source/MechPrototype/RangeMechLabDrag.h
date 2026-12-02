#pragma once

#include "MechLoadout.h"
#include "Framework/SlateDelegates.h"
#include "Misc/Attribute.h"

namespace RangeLabDrag
{
enum class EItem { Weapon, OmniPod, Ammo, HeatSink, JumpJet };
enum class ETarget { Section, Socket, Warehouse, OutsideMech };

struct FItem
{
    EItem Kind;
    const char* WeaponId = "";
    Armory::EPreset Preset = Armory::EPreset::Invalid;
    Armory::EAmmo Ammo = Armory::EAmmo::MachineGun;
    TOptional<MechChassis::ERegion> FromSection;
    int32 FromSocket = INDEX_NONE;

    static FItem Utility(EItem Kind, TOptional<MechChassis::ERegion> Section = {});
    static FItem Weapon(const char* Id, TOptional<MechChassis::ERegion> Section = {}, int32 Socket = INDEX_NONE);
    static FItem Pod(const Armory::FPodLayout& Layout);
    static FItem Bin(Armory::EAmmo Ammo, TOptional<MechChassis::ERegion> Section = {});
};

struct FTarget
{
    ETarget Kind;
    MechChassis::ERegion Section = MechChassis::ERegion::Hull;
    int32 Socket = INDEX_NONE;
};

using FTryDrop = TFunction<bool(const FItem&, bool /*Commit*/)>;
// Writes only to the caller's candidate copy. A section drop prefers an empty compatible socket.
bool ApplyToDraft(Armory::FLoadout& Candidate, const FItem& Item, const FTarget& Target, int32& ChosenSocket);
FReply Begin(const TSharedRef<SWidget>& Owner, const FItem& Item, const FString& Label, const FPointerEvent& Pointer);
TSharedRef<SWidget> DropZone(const TSharedRef<SWidget>& Owner, ETarget Kind, FTryDrop TryDrop,
    const TSharedRef<SWidget>& Content, TAttribute<bool> Active = true);
}
