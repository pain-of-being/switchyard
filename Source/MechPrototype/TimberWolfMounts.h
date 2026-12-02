// MWO 1.4.343.0 Timber Wolf firing helpers, fitted to the range chassis.
#pragma once

#include "MechLoadout.h"

namespace TimberWolf
{
enum class EPort { None, ArmUpper, ArmLower, ArmGun, ChinLaser, ChinGun, CheekLaser, CheekGun,
    CheekGun2, ShoulderRack, TorsoRack15, TorsoRack6, InnerRack6, ShoulderInner, ShoulderMiddle, ShoulderOuter, AMS, Count };

constexpr EPort MountPort(const Armory::FLoadout& Fit, MechChassis::ERegion Region, int Local)
{
    using Armory::ESocketKind;
    using Armory::EPreset;
    using MechChassis::ERegion;
    const EPreset Preset = Fit.GetPreset(Region);
    const auto& Layout = Armory::LayoutFor(Region, Preset);
    const auto Kind = Layout.Kind(Local);
    if (Kind == ESocketKind::None) return EPort::None;
    if (Region == ERegion::LeftArm || Region == ERegion::RightArm)
        return Kind == ESocketKind::Ballistic ? EPort::ArmGun : Local == 0 ? EPort::ArmUpper : EPort::ArmLower;
    if (Region == ERegion::Hull) return Kind == ESocketKind::Ballistic ? EPort::ChinGun : EPort::ChinLaser;
    switch (Kind)
    {
        case ESocketKind::Energy:
            if (Preset == EPreset::EEE)
                return Local == 0 ? EPort::ShoulderInner : Local == 1 ? EPort::ShoulderMiddle : EPort::ShoulderOuter;
            return EPort::CheekLaser;
        case ESocketKind::Ballistic:
            for (int I = 0; I < Local; ++I) if (Layout.Kind(I) == Kind) return EPort::CheekGun2;
            return EPort::CheekGun;
        case ESocketKind::Missile:
            // The saved lab slot 1 owns the main shoulder bank on every missile pod.
            if (Local == 1) return EPort::ShoulderRack;
            if (Preset == EPreset::BMMM || Preset == EPreset::EBMMM)
                return Local == Armory::MountCount(Region)-1 ? EPort::InnerRack6 : EPort::TorsoRack6;
            return EPort::TorsoRack15;
        case ESocketKind::AMS: return EPort::AMS;
        default: return EPort::None;
    }
}

constexpr EPort PortForMount(const Armory::FLoadout& Fit, int Mount)
{
    if (Mount < 0 || Mount >= Armory::SocketCount) return EPort::None;
    for (const auto Region : Armory::FittingSections)
        for (int Local = 0; Local < Armory::MountCount(Region); ++Local)
            if (Armory::MountIndex(Region, Local) == Mount) return MountPort(Fit, Region, Local);
    return EPort::None;
}

// Dormant lab slots keep a real representative location for authoring and socket enumeration.
constexpr EPort ReferencePort(MechChassis::ERegion Region, int Local)
{
    if (Local < 0 || Local >= Armory::MountCount(Region)) return EPort::None;
    const EPort Stock = MountPort(Armory::TimberWolfStock, Region, Local);
    if (Stock != EPort::None) return Stock;
    if (Region == MechChassis::ERegion::Hull || Region == MechChassis::ERegion::LeftArm || Region == MechChassis::ERegion::RightArm) return EPort::None;
    if (Region == MechChassis::ERegion::LeftTorso) return Local == 2 ? EPort::TorsoRack6 : EPort::InnerRack6;
    return Local == 2 ? EPort::CheekLaser : Local == 3 ? EPort::TorsoRack6 : EPort::InnerRack6;
}

constexpr bool OnShoulder(EPort Port)
{
    return Port == EPort::ShoulderRack || Port == EPort::ShoulderInner ||
        Port == EPort::ShoulderMiddle || Port == EPort::ShoulderOuter;
}

struct FPortDefinition
{
    const char* Label;
    MechChassis::FVec3 Left, Right;
    int Tubes;
};

// timberwolf.cdf attachment transform composed with each weapon CGA's 'fire' helper. Rack positions
// are centroids of all the mouths on that face. Coordinates are metres (mech right, forward, up).
inline constexpr std::array<FPortDefinition, static_cast<std::size_t>(EPort::Count)> PortDefinitions = {{
    {"", {}, {}, 0},
    {"Upper forearm",         {-4.9542f, 2.8096f, 8.8503f}, {4.9495f, 2.8096f, 8.8502f}, 0},
    {"Lower forearm",         {-4.9478f, 2.8057f, 8.1964f}, {4.9560f, 2.8057f, 8.1964f}, 0},
    {"Forward forearm",       {-4.9514f, 3.8138f, 8.8205f}, {4.9495f, 3.8138f, 8.8205f}, 0},
    {"Chin laser",            {0.1267f, 3.8931f, 10.0670f}, {0.1267f, 3.8931f, 10.0670f}, 0},
    {"Chin ballistic",        {0.1982f, 3.6827f, 10.0844f}, {0.1982f, 3.6827f, 10.0844f}, 0},
    {"Cockpit cheek",         {-1.1481f, 3.4779f, 10.6890f}, {1.1515f, 3.4779f, 10.6867f}, 0},
    {"Side torso",            {-2.2178f, 2.0775f, 11.1933f}, {2.2184f, 2.0775f, 11.1933f}, 0},
    {"Upper side torso",      {-2.2178f, 2.0775f, 12.0124f}, {2.2184f, 2.0775f, 12.0124f}, 0},
    {"High shoulder rack",    {-3.2996f, -0.5955f, 14.3947f}, {3.2990f, -0.5955f, 14.4010f}, 20},
    {"Torso rack, 15 tubes",  {-1.8700f, 1.2871f, 13.0107f}, {1.8763f, 1.2871f, 13.0141f}, 15},
    {"Torso rack, 6 tubes",   {-1.8945f, 1.1814f, 12.4356f}, {1.8945f, 1.1814f, 12.4318f}, 6},
    {"Inner torso rack",      {-0.9486f, 0.5902f, 13.6368f}, {0.9346f, 0.6026f, 13.6376f}, 6},
    {"High shoulder, inner",  {-2.5661f, -0.4024f, 14.1357f}, {2.5132f, -0.4024f, 14.1357f}, 0},
    {"High shoulder, middle", {-3.5272f, -0.4024f, 14.1357f}, {3.5083f, -0.4024f, 14.1357f}, 0},
    {"High shoulder, outer",  {-4.5054f, -0.4024f, 14.1357f}, {4.4926f, -0.4024f, 14.1357f}, 0},
    {"Dorsal mount",          {-1.1025f, -2.5807f, 15.5921f}, {1.1039f, -2.5807f, 15.5921f}, 0},
}};

constexpr const FPortDefinition& PortDefinition(EPort Port)
{
    const auto Index = static_cast<std::size_t>(Port);
    return PortDefinitions[Index < PortDefinitions.size() ? Index : 0];
}

constexpr int TubeCount(EPort Port) { return PortDefinition(Port).Tubes; }
constexpr const char* PortLabel(EPort Port) { return PortDefinition(Port).Label; }

// Left and right donor cassettes have different mouth positions and firing orders.
struct FRackFace
{
    EPort Port;
    const char* Left;
    const char* Right;
};
inline constexpr std::array<FRackFace, 4> RackFaces = {{
    {EPort::ShoulderRack, "SM_LRM20", "SM_LRM20_R"},
    {EPort::TorsoRack15, "SM_LRM20_15", "SM_LRM20_15_R"},
    {EPort::TorsoRack6, "SM_LRM20_6", "SM_LRM20_6_R"},
    {EPort::InnerRack6, "SM_LRM20_6_Inner", "SM_LRM20_6_Inner_R"},
}};

constexpr const char* RackMeshName(EPort Port, bool Left)
{
    for (const auto& Face : RackFaces)
        if (Face.Port == Port) return Left ? Face.Left : Face.Right;
    return Armory::LRM20.Look.Mesh;
}

inline constexpr auto SightRest = MechChassis::CockpitEye;

// Convert native metres (right, forward, up) to Unreal centimetres (forward, right, up).
constexpr MechChassis::FVec3 PortExit(EPort Port, bool Left)
{
    if (Port == EPort::None || Port >= EPort::Count) return {};
    const auto& Def = PortDefinition(Port);
    const auto& P = Left ? Def.Left : Def.Right;
    return {100.f * P.Y, 100.f * P.X, 100.f * P.Z};
}
}
