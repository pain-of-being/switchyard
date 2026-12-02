#pragma once
#include "RangeDragonSlayer.h"

namespace RangeNativeTimberWolf
{
inline bool ReadyForDuel(const Armory::FLoadout& Fit)
{
    // Every peer must use the collision of the body it selected. Choosing Old uses the hand-made
    // body on purpose; a missing import must not silently substitute it online.
    return !Fit.SameChassis(Armory::TimberWolfStock) || DragonSlayer::SelectedTimberBuild() == DragonSlayer::ETimberBuild::Old ||
        FCString::Strcmp(DragonSlayer::TimberExterior(), DragonSlayer::NativeTimberSkin()) == 0;
}

// The 2017 and Latest bodies place some muzzles differently (the left-torso medium pulse by
// about 25 cm), so a Timber Wolf duel needs every peer on the same version.
inline bool SameTimberBuild(const Armory::FLoadout& Fit, uint8 SenderBuild)
{
    return !Fit.SameChassis(Armory::TimberWolfStock) || SenderBuild == uint8(DragonSlayer::SelectedTimberBuild());
}

// Older donors do not contain every newer OmniPod. Never offer a native layout
// whose housings are missing, or accept one through saved/network loadouts.
inline bool SupportsSection(const Armory::FLoadout& Fit, MechChassis::ERegion Region)
{
    if (!Fit.SameChassis(Armory::TimberWolfStock) ||
        FCString::Strcmp(DragonSlayer::TimberExterior(), DragonSlayer::NativeTimberSkin()) != 0) return true;
    const bool Left = Region == MechChassis::ERegion::LeftArm || Region == MechChassis::ERegion::LeftTorso;
    for (int32 Local = 0; Local < Armory::MountCount(Region); ++Local)
    {
        const int32 Mount = Armory::MountIndex(Region, Local);
        const auto Kind = Fit.MountKind(Mount);
        const auto Has = [&](const TCHAR* Weapon)
        {
            return FPackageName::DoesPackageExist(FString::Printf(TEXT("%s/SM_TBR_%d_%s_%s"), DragonSlayer::NativeTimberFolder(),
                int32(TimberWolf::PortForMount(Fit, Mount)), Left ? TEXT("L") : TEXT("R"), Weapon));
        };
        using Armory::ESocketKind;
        if ((Kind == ESocketKind::Energy && !Has(TEXT("Laser"))) ||
            (Kind == ESocketKind::Missile && !Has(TEXT("LRM"))) ||
            (Kind == ESocketKind::AMS && !Has(TEXT("AMS"))) ||
            (Kind == ESocketKind::Ballistic && (!Has(TEXT("MG")) || !Has(TEXT("Gauss")) || !Has(TEXT("UAC10"))))) return false;
    }
    return true;
}

// Whether the installed housings let the Mech Lab offer this layout (the 2017 client lacks some).
inline bool OffersLayout(const Armory::FLoadout& Fit, MechChassis::ERegion Region, const char* VersionId)
{
    const auto Preset = Armory::PresetFromId(VersionId);
    auto Candidate = Fit;
    return Preset && Candidate.SetPreset(Region, *Preset) && SupportsSection(Candidate, Region);
}

inline bool SupportsFit(const Armory::FLoadout& Fit)
{
    for (const auto Region : Armory::FittingSections) if (!SupportsSection(Fit, Region)) return false;
    return true;
}
}
