#pragma once

// Token observation for the Canyon pilot redesign (docs/canyon-ai-redesign.md, item A1).
//
// One vector per entity instead of the fixed 99-float Observe():
//   [0]       self      the pilot's own chassis, heat, health, loadout card and objective (Observe [0..29])
//   [1..11]   ally      every teammate the pilot has a fix on, nearest first (Observe shows only the three nearest)
//   [12..23]  enemy     every contact the pilot knows, one fixed slot per enemy seat so an enemy keeps its slot (and so
//                       its identity) across sightings, the way a HUD target letter does
//   [24..31]  terrain   the eight walkability and ridge-cover bearings around the legs (Observe [30..45])
//   [32]      context   squad picture (Observe [93..98]), match clock and the public scoreboard
//
// Knowledge rule: every field comes from the same helpers Observe() uses (FriendlyFix, ReadAllyIntegrity,
// DelayedEnemyPos, LastEnemySeenTime, HasIdentifiedContact, HasScannedPaperdoll), so a token can never reveal more than
// the cockpit, radio and the pilot's own memory. Unknown values are zero with an explicit "known" flag, never a
// plausible-looking default. Enemy contacts stay for kContactMemorySec after the last sighting and carry their age.
//
// Layout: OutTokens holds kTokenCount x kTokenDim floats, row-major. OutMask holds kTokenCount bytes, 1 for a real token.
// Every token starts with a one-hot of its type in [0..4]; features follow from kTokenFeature.

#include <array>
#include <cmath>
#include <cstdint>

#include "CanyonTacticalGym.h"

namespace CanyonAI2017
{
inline constexpr int kTokenTypes = 5;
inline constexpr int kTokenFeature = kTokenTypes;
inline constexpr int kTokenDim = 40;
inline constexpr int kAllyTokens = kMaxTeamSize - 1;
inline constexpr int kEnemyTokens = kMaxTeamSize;
inline constexpr int kTerrainTokens = 8;
inline constexpr int kSelfToken = 0;
inline constexpr int kFirstAllyToken = 1;
inline constexpr int kFirstEnemyToken = kFirstAllyToken + kAllyTokens;
inline constexpr int kFirstTerrainToken = kFirstEnemyToken + kEnemyTokens;
inline constexpr int kContextToken = kFirstTerrainToken + kTerrainTokens;
inline constexpr int kTokenCount = kContextToken + 1;
inline constexpr double kContactMemorySec = 30.;

enum class ECanyonToken : int { Self = 0, Ally = 1, Enemy = 2, Terrain = 3, Context = 4 };

// Feature offsets inside an enemy token, shared with the tests and the Python model.
namespace EnemyField
{
inline constexpr int SeenDirect = kTokenFeature + 0;
inline constexpr int SpottedByAlly = kTokenFeature + 1;
inline constexpr int RadioOnly = kTokenFeature + 2;
inline constexpr int AllyFocus = kTokenFeature + 3;
inline constexpr int Selected = kTokenFeature + 4;
inline constexpr int Age = kTokenFeature + 5;        // seconds since last seen / 10, capped at kContactMemorySec / 10
inline constexpr int Distance = kTokenFeature + 6;   // / 1000 m, clamped to 1.5 (Observe's scale)
inline constexpr int Bearing = kTokenFeature + 7;    // relative to the torso, / 180
inline constexpr int Height = kTokenFeature + 8;     // / 80 m, clamped to +-1
inline constexpr int VelForward = kTokenFeature + 9; // torso frame, / 40 m/s, clamped to +-1
inline constexpr int VelRight = kTokenFeature + 10;
inline constexpr int Identified = kTokenFeature + 11;
inline constexpr int Tonnage = kTokenFeature + 12;   // / 100, 0 until identified
inline constexpr int Paperdoll = kTokenFeature + 13; // 1 once a completed scan shows the damage colours
inline constexpr int FirstRegion = kTokenFeature + 14; // 8 regions, 0 until scanned
}

namespace AllyField
{
inline constexpr int Distance = kTokenFeature + 0;  // / 800 m, clamped to 1.5 (Observe's scale)
inline constexpr int Bearing = kTokenFeature + 1;   // relative to the torso, / 180
inline constexpr int Height = kTokenFeature + 2;
inline constexpr int HealthKnown = kTokenFeature + 3;
inline constexpr int Health = kTokenFeature + 4;
inline constexpr int InFireCone = kTokenFeature + 5;
inline constexpr int BlockingBack = kTokenFeature + 6;
inline constexpr int SharesTarget = kTokenFeature + 7;
inline constexpr int FixAge = kTokenFeature + 8;    // / FriendlyMemorySec
inline constexpr int FixVisual = kTokenFeature + 9;
inline constexpr int Tonnage = kTokenFeature + 10;
inline constexpr int Alive = kTokenFeature + 11;
}

inline void ObserveTokens(const FCanyonArenaSim& Sim, int MechIdx, float* OutTokens, uint8_t* OutMask)
{
    std::fill(OutTokens, OutTokens + kTokenCount * kTokenDim, 0.f);
    std::fill(OutMask, OutMask + kTokenCount, uint8_t{0});
    const auto& Mechs = Sim.GetMechs();
    if (MechIdx < 0 || MechIdx >= static_cast<int>(Mechs.size())) return;
    const auto& Self = Mechs[static_cast<std::size_t>(MechIdx)];
    if (!Self.Alive()) return;

    auto Row = [&](int Token, ECanyonToken Type) {
        float* R = OutTokens + Token * kTokenDim;
        R[static_cast<int>(Type)] = 1.f;
        OutMask[Token] = 1;
        return R;
    };
    // Self, terrain and squad fields are Observe's own values, so the two views cannot drift apart.
    std::array<float, kObsDim> Obs{};
    Sim.Observe(MechIdx, Obs.data());
    const double SimTime = Sim.GetTime();
    const double ViewYaw = Self.LegYaw + Self.TorsoYaw;

    float* SelfRow = Row(kSelfToken, ECanyonToken::Self);
    for (int I = 0; I < 30; ++I) SelfRow[kTokenFeature + I] = Obs[static_cast<std::size_t>(I)];

    for (int Ray = 0; Ray < kTerrainTokens; ++Ray)
    {
        float* R = Row(kFirstTerrainToken + Ray, ECanyonToken::Terrain);
        const double Angle = Rad(Ray * 45.0);
        R[kTokenFeature + 0] = static_cast<float>(std::cos(Angle)); // bearing around the legs
        R[kTokenFeature + 1] = static_cast<float>(std::sin(Angle));
        R[kTokenFeature + 2] = Obs[static_cast<std::size_t>(30 + 2 * Ray)];
        R[kTokenFeature + 3] = Obs[static_cast<std::size_t>(31 + 2 * Ray)];
    }

    // Allies: every teammate with a fix, nearest first, so the first three slots match Observe's lance block.
    const int AllyFocusEnemy = Sim.AlliedFocusTarget(Self);
    struct FAlly { int Index; double Dist; FCanyonMech::FFriendlyFix Fix; };
    std::array<FAlly, kMaxMechs> Allies{};
    int AllyCount = 0;
    for (const auto& Other : Mechs)
        if (const auto Fix = Sim.FriendlyFix(Self, Other))
            Allies[static_cast<std::size_t>(AllyCount++)] = {Other.Index, Length2D(Fix->Position - Self.Position), *Fix};
    std::sort(Allies.begin(), Allies.begin() + AllyCount, [](const FAlly& A, const FAlly& B) {
        return A.Dist < B.Dist || (A.Dist == B.Dist && A.Index < B.Index);
    });
    const FVec LookDir = Direction(ViewYaw, 0.);
    const FVec MoveBack = Direction(Self.LegYaw + 180., 0.);
    for (int Slot = 0; Slot < std::min(AllyCount, kAllyTokens); ++Slot)
    {
        const auto& A = Allies[static_cast<std::size_t>(Slot)];
        const auto& Other = Mechs[static_cast<std::size_t>(A.Index)];
        float* R = Row(kFirstAllyToken + Slot, ECanyonToken::Ally);
        const FVec Rel = A.Fix.Position - Self.Position;
        const double Dist = std::max(1., Length2D(Rel));
        const FVec Unit = Rel * (1. / Dist);
        R[AllyField::Distance] = static_cast<float>(std::clamp(Dist / 80000., 0., 1.5));
        R[AllyField::Bearing] = static_cast<float>(DeltaAngle(ViewYaw, YawOf(Rel)) / 180.0);
        R[AllyField::Height] = static_cast<float>(std::clamp((A.Fix.Position.Z - Self.Position.Z) / 8000.0, -1., 1.));
        const auto Integrity = Sim.ReadAllyIntegrity(Self, Other);
        R[AllyField::HealthKnown] = Integrity ? 1.f : 0.f;
        R[AllyField::Health] = Integrity ? static_cast<float>(*Integrity) : 0.f;
        R[AllyField::InFireCone] = Dist < 35000. && Dot(Unit, LookDir) > 0.94 ? 1.f : 0.f;
        R[AllyField::BlockingBack] = Dist < 3200. && Dot(Unit, MoveBack) > 0.70 ? 1.f : 0.f;
        R[AllyField::SharesTarget] = Sim.CommsOn(Self.Team) && Self.ReactorOnline() && Other.SharedSelection >= 0 ? 1.f : 0.f;
        R[AllyField::FixAge] = static_cast<float>(std::clamp((SimTime - A.Fix.At) / FCanyonArenaSim::FriendlyMemorySec, 0., 1.));
        R[AllyField::FixVisual] = A.Fix.bVisual ? 1.f : 0.f;
        R[AllyField::Tonnage] = static_cast<float>(Other.Build.Loadout.Chassis().MaxTons / 100.0); // the lance panel shows it
        R[AllyField::Alive] = 1.f; // a fix exists only for a living teammate
    }

    // Enemies: one slot per enemy seat (team order), present while the pilot knows the contact.
    const int Selected = Self.SelectedEnemyIdx;
    int Slot = 0;
    for (const auto& E : Mechs)
    {
        if (E.Team == Self.Team) continue;
        const int Token = kFirstEnemyToken + Slot++;
        if (Slot > kEnemyTokens) break;
        const std::size_t J = static_cast<std::size_t>(E.Index);
        const double Age = SimTime - Self.LastEnemySeenTime[J];
        const bool bKnown = Self.EnemySeenDirect[J] || Self.EnemySpottedByAlly[J] || Age < kContactMemorySec;
        if (!bKnown) continue;
        float* R = Row(Token, ECanyonToken::Enemy);
        const FVec Rel = Self.DelayedEnemyPos[J] - Self.Position;
        const FVec Vel = Self.DelayedEnemyVel[J];
        const double Dist = std::max(100., Length2D(Rel));
        const double C = std::cos(Rad(ViewYaw)), S = std::sin(Rad(ViewYaw));
        R[EnemyField::SeenDirect] = Self.EnemySeenDirect[J] ? 1.f : 0.f;
        R[EnemyField::SpottedByAlly] = Self.EnemySpottedByAlly[J] ? 1.f : 0.f;
        R[EnemyField::RadioOnly] = Sim.IsRadioOnlyTrack(Self, E.Index) ? 1.f : 0.f;
        R[EnemyField::AllyFocus] = E.Index == AllyFocusEnemy ? 1.f : 0.f;
        R[EnemyField::Selected] = E.Index == Selected ? 1.f : 0.f;
        R[EnemyField::Age] = static_cast<float>(std::clamp(Age / 10.0, 0., kContactMemorySec / 10.0));
        R[EnemyField::Distance] = static_cast<float>(std::clamp(Dist / 100000.0, 0., 1.5));
        R[EnemyField::Bearing] = static_cast<float>(DeltaAngle(ViewYaw, YawOf(Rel)) / 180.0);
        R[EnemyField::Height] = static_cast<float>(std::clamp(Rel.Z / 8000.0, -1., 1.));
        R[EnemyField::VelForward] = static_cast<float>(std::clamp((Vel.X * C + Vel.Y * S) / 4000.0, -1., 1.));
        R[EnemyField::VelRight] = static_cast<float>(std::clamp((-Vel.X * S + Vel.Y * C) / 4000.0, -1., 1.));
        const bool bIdentified = Sim.HasIdentifiedContact(Self, E.Index);
        R[EnemyField::Identified] = bIdentified ? 1.f : 0.f;
        R[EnemyField::Tonnage] = bIdentified ? static_cast<float>(E.Build.Loadout.Chassis().MaxTons / 100.0) : 0.f;
        const bool bPaperdoll = Sim.HasScannedPaperdoll(Self, E.Index);
        R[EnemyField::Paperdoll] = bPaperdoll ? 1.f : 0.f;
        for (int Region = 0; Region < 8; ++Region)
            R[EnemyField::FirstRegion + Region] =
                bPaperdoll ? FCanyonArenaSim::ScannedFrontCondition(E, MechChassis::AllRegions[static_cast<std::size_t>(Region)]) : 0.f;
    }

    // Context: Observe's squad picture plus the clock and the scoreboard every pilot can open.
    float* Ctx = Row(kContextToken, ECanyonToken::Context);
    for (int I = 0; I < 6; ++I) Ctx[kTokenFeature + I] = Obs[static_cast<std::size_t>(93 + I)];
    const int TeamSize = std::max(1, Sim.GetTeamSize());
    int AliveOwn = 0, AliveEnemy = 0;
    for (const auto& M : Mechs) (M.Team == Self.Team ? AliveOwn : AliveEnemy) += M.Alive() ? 1 : 0;
    Ctx[kTokenFeature + 6] = static_cast<float>(TeamSize) / kMaxTeamSize;
    Ctx[kTokenFeature + 7] = static_cast<float>(AliveOwn) / TeamSize;
    Ctx[kTokenFeature + 8] = static_cast<float>(AliveEnemy) / TeamSize;
    Ctx[kTokenFeature + 9] = static_cast<float>(std::clamp(SimTime / 600.0, 0., 1.));
}
}
