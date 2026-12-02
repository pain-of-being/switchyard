#pragma once

// Headless October 2017 Canyon Network Multi-Agent (1v1 / 2v2 / 4v4) Simulation Gym
// & Unified Generalist Pilot Observation/Action Adapter.
//
// Plain C++17 with zero Unreal Engine dependencies. Shares Switchyard's exact:
//   - MechChassis::FChassisDamageModel & 8-region directional hitboxes
//   - Armory::FLoadout & all 26 October 2017 LiveWeapons (beams, streams, ballistics/Gauss, SRMs, LRMs)
//   - TimberWolf::FDriveCalibration, FAimAxis, FArsenal, ghost heat, and heat sink degradation
//   - RangeSensors::FTargetScan & allied R-spotting rules (ARangeGameMode::HasAlliedSpot)
//   - MechBot::FSkill humanized reaction delay, Ornstein-Uhlenbeck aim noise, and lead error

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "CanyonDoctrine.h"
#include "CanyonHitGeometry.h"
#include "CanyonRoster2017.h"
#include "CanyonSkirmishStart.h"
#include "MechBotBrain.h"
#include "TargetScan.h"

namespace CanyonAI2017
{
using MechBot::DeltaAngle;
using MechBot::Direction;
using MechBot::Dot;
using MechBot::FRandom;
using MechBot::FVec;
using MechBot::Length;
using MechBot::Length2D;
using MechBot::PitchOf;
using MechBot::Rad;
using MechBot::YawOf;
using MechChassis::ERegion;
using MechChassis::RegionCount;

// Unzoomed player cockpit at the game's reference 16:9 aspect (DefaultGame.ini).
// Compute the axes once per viewer, then project each candidate sightline into the cockpit.
struct FCanyonCockpitView
{
    FVec Forward, Right, Up;
    double HalfHeight;

    FCanyonCockpitView(double Yaw, double Pitch, double VerticalFov = 60., double Zoom = 1.)
        : Forward(Direction(Yaw, Pitch)), Right(Direction(Yaw + 90., 0.)), Up(Direction(Yaw, Pitch + 90.)),
          HalfHeight(std::tan(Rad(VerticalFov * 0.5)) / Zoom) {}

    bool Contains(FVec Offset) const
    {
        const double Depth = Dot(Offset, Forward);
        return Depth > 0. && Dot(Offset, Offset) <= 115000. * 115000. &&
               std::abs(Dot(Offset, Right)) <= Depth * HalfHeight * (16. / 9.) &&
               std::abs(Dot(Offset, Up)) <= Depth * HalfHeight;
    }

    // Friendly HUD marker at the reference 16:9 cockpit aspect. The card opens on Q or under the reticle.
    bool ShowsFriendlyCard(FVec ToCenter, double HalfHeightCm, bool Overlay) const
    {
        const double Depth = Dot(ToCenter, Forward);
        const FVec Top = ToCenter + FVec{0., 0., HalfHeightCm};
        const double TopDepth = Dot(Top, Forward);
        if (Depth <= 0. || TopDepth <= 0.) return false;
        const double Scale = 360. / HalfHeight;
        const double X = Scale * Dot(ToCenter, Right) / Depth;
        const double Y = -Scale * Dot(ToCenter, Up) / Depth;
        if (std::abs(X) > 640. - 12. || Y < -360. + 30. || Y > 360. - 21.) return false;
        if (Overlay) return true;
        const double TopY = -Scale * Dot(Top, Up) / TopDepth;
        const double H = std::max(11., std::abs(Y - TopY) + 3.);
        return std::abs(X) <= std::max(12., H * .89) && std::abs(Y) <= H;
    }
};

inline FVec RotateYaw(FVec V, double YawDeg)
{
    const double C = std::cos(Rad(YawDeg)), S = std::sin(Rad(YawDeg));
    return {C * V.X - S * V.Y, S * V.X + C * V.Y, V.Z};
}

inline FVec UnitOr(FVec V, FVec Fallback)
{
    const double N = Length(V);
    return N > 1.e-9 ? V * (1. / N) : Fallback;
}

// Unreal's zero-roll firing basis. For a forward shot along X, positive offsets point right (Y) and up (Z).
inline FVec ShotOffset(FVec Axis, double Horizontal, double Vertical)
{
    const double Yaw = std::atan2(Axis.Y, Axis.X);
    const FVec Right{-std::sin(Yaw), std::cos(Yaw), 0.};
    return Right * Horizontal + CanyonGeometry::Cross(Axis, Right) * Vertical;
}

inline FVec PelletSpreadAxis(FVec Axis, double Degrees, int Pellet, int Count)
{
    if (Count <= 1) return Axis;
    const double Radius = std::tan(Rad(Degrees)) * std::sqrt((Pellet + .5) / Count);
    const double Angle = Pellet * 2.399963229728653;
    return UnitOr(Axis + ShotOffset(Axis, Radius * std::cos(Angle), Radius * std::sin(Angle)), Axis);
}

// --- October 2017 Canyon Network Spatial Height, Cover & Spawn Map -------------------------

struct FCanyonSpawnPoint
{
    uint8_t Team = 0;
    uint8_t Mode = 0;
    uint8_t Lance = 0;
    uint8_t Slot = 0;
    FVec Location;
    double Yaw = 0.;
};

class FCanyonMap
{
public:
    static constexpr int DefaultGridN = 768;
    std::shared_ptr<const FCanyonGeometryDB> Geometry;

    FCanyonMap() { BuildProceduralCanyonFallback(); }

    bool LoadFromBinary(const char* Path)
    {
        if (!Path || !*Path) return false;
        std::FILE* File = std::fopen(Path, "rb");
        if (!File) return false;

        char Magic[8]{};
        uint32_t Version = 0, InGridN = 0, NumSpawns = 0, NumObj = 0;
        float InCellCm = 0.f, InMinXY = 0.f;
        const bool bHeaderOk =
            std::fread(Magic, 1, 8, File) == 8 &&
            std::memcmp(Magic, "CNYN2017", 8) == 0 &&
            std::fread(&Version, sizeof(uint32_t), 1, File) == 1 && Version == 1 &&
            std::fread(&InGridN, sizeof(uint32_t), 1, File) == 1 && InGridN >= 64 && InGridN <= 4096 &&
            std::fread(&InCellCm, sizeof(float), 1, File) == 1 &&
            std::fread(&InMinXY, sizeof(float), 1, File) == 1 &&
            std::fread(&NumSpawns, sizeof(uint32_t), 1, File) == 1 &&
            std::fread(&NumObj, sizeof(uint32_t), 1, File) == 1;
        if (!bHeaderOk)
        {
            std::fclose(File);
            return false;
        }

        const std::size_t Total = static_cast<std::size_t>(InGridN) * InGridN;
        std::vector<float> NewFloor(Total), NewCover(Total);
        std::vector<uint8_t> NewFlags(Total);
        if (std::fread(NewFloor.data(), sizeof(float), Total, File) != Total ||
            std::fread(NewCover.data(), sizeof(float), Total, File) != Total ||
            std::fread(NewFlags.data(), sizeof(uint8_t), Total, File) != Total)
        {
            std::fclose(File);
            return false;
        }

        std::vector<FCanyonSpawnPoint> NewSpawns;
        NewSpawns.reserve(NumSpawns);
        for (uint32_t I = 0; I < NumSpawns; ++I)
        {
            uint8_t Meta[4]{};
            float Loc[4]{};
            if (std::fread(Meta, 1, 4, File) != 4 || std::fread(Loc, sizeof(float), 4, File) != 4) break;
            NewSpawns.push_back({Meta[0], Meta[1], Meta[2], Meta[3], {Loc[0], Loc[1], Loc[2]}, Loc[3]});
        }

        FVec NewTheta{10534.77, -25217.99, 7037.70};
        for (uint32_t I = 0; I < NumObj; ++I)
        {
            char Name[17]{};
            float Loc[4]{};
            if (std::fread(Name, 1, 16, File) != 16 || std::fread(Loc, sizeof(float), 4, File) != 4) break;
            if (std::strncmp(Name, "Theta", 5) == 0) NewTheta = {Loc[0], Loc[1], Loc[2]};
        }
        std::fclose(File);

        GridN = static_cast<int>(InGridN);
        CellCm = InCellCm;
        MinXYCm = InMinXY;
        MaxXYCm = MinXYCm + GridN * CellCm;
        FloorZ = std::move(NewFloor);
        CoverZ = std::move(NewCover);
        Flags = std::move(NewFlags);
        if (!NewSpawns.empty()) Spawns = std::move(NewSpawns);
        Theta = NewTheta;
        bLoadedRetail2017 = true;
        BuildNavGrid();
        return true;
    }

    bool IsLoadedFrom2017Survey() const { return bLoadedRetail2017; }
    FVec ThetaObjective() const { return Theta; }

    bool TrySkirmishSpawns(int TeamSize, uint64_t Seed, std::vector<FCanyonSpawnPoint>& OutTeamA,
                          std::vector<FCanyonSpawnPoint>& OutTeamB) const
    {
        if (!IsLoadedFrom2017Survey() || (TeamSize != 8 && TeamSize != 12)) return false;
        std::array<std::vector<FCanyonSpawnPoint>, 2> Teams;
        for (int Team = 0; Team < 2; ++Team)
        {
            for (int Seat = 0; Seat < TeamSize; ++Seat)
            {
                const int Lance = SkirmishLanceForSeat(TeamSize, Seat, Seed);
                const auto Spawn = std::find_if(Spawns.begin(), Spawns.end(), [&](const FCanyonSpawnPoint& Point)
                {
                    return Point.Mode == 0 && Point.Team == Team && Point.Lance == Lance && Point.Slot == Seat % 4;
                });
                if (Spawn == Spawns.end() || !IsWalkable(Spawn->Location.X, Spawn->Location.Y)) return false;
                auto Landing = *Spawn;
                Landing.Location.Z = FloorHeightCm(Landing.Location.X, Landing.Location.Y);
                Teams[Team].push_back(Landing);
            }
        }
        OutTeamA = std::move(Teams[0]);
        OutTeamB = std::move(Teams[1]);
        return true;
    }

    double FloorHeightCm(double X, double Y) const
    {
        const double Gx = std::clamp((X - MinXYCm) / CellCm - 0.5, 0., static_cast<double>(GridN - 1));
        const double Gy = std::clamp((Y - MinXYCm) / CellCm - 0.5, 0., static_cast<double>(GridN - 1));
        const int X0 = static_cast<int>(Gx), Y0 = static_cast<int>(Gy);
        const int X1 = std::min(X0 + 1, GridN - 1), Y1 = std::min(Y0 + 1, GridN - 1);
        const double Tx = Gx - X0, Ty = Gy - Y0;
        const double Z00 = FloorZ[static_cast<std::size_t>(Y0 * GridN + X0)];
        const double Z10 = FloorZ[static_cast<std::size_t>(Y0 * GridN + X1)];
        const double Z01 = FloorZ[static_cast<std::size_t>(Y1 * GridN + X0)];
        const double Z11 = FloorZ[static_cast<std::size_t>(Y1 * GridN + X1)];
        return (1. - Ty) * ((1. - Tx) * Z00 + Tx * Z10) + Ty * ((1. - Tx) * Z01 + Tx * Z11);
    }

    double CoverHeightCm(double X, double Y) const
    {
        const int Gx = std::clamp(static_cast<int>((X - MinXYCm) / CellCm), 0, GridN - 1);
        const int Gy = std::clamp(static_cast<int>((Y - MinXYCm) / CellCm), 0, GridN - 1);
        return CoverZ[static_cast<std::size_t>(Gy * GridN + Gx)];
    }

    bool IsWalkable(double X, double Y) const
    {
        if (X < MinXYCm + 4000. || X > MaxXYCm - 4000. || Y < MinXYCm + 4000. || Y > MaxXYCm - 4000.) return false;
        const int Gx = static_cast<int>((X - MinXYCm) / CellCm);
        const int Gy = static_cast<int>((Y - MinXYCm) / CellCm);
        if (Gx < 0 || Gy < 0 || Gx >= GridN || Gy >= GridN) return false;
        return (Flags[static_cast<std::size_t>(Gy * GridN + Gx)] & 1u) == 0u;
    }

    // True when a mech's centre can walk the straight segment: every map cell along it is walkable, and so are the
    // cells ClearanceCm to either side.
    bool IsWalkLineClear(FVec A, FVec B, double ClearanceCm = 0., bool bGentleUphill = false) const
    {
        const FVec D{B.X - A.X, B.Y - A.Y, 0.};
        const double Len = Length2D(D);
        const int Steps = std::max(1, static_cast<int>(Len / (0.5 * CellCm)) + 1);
        const FVec Side = Len > 1. ? FVec{-D.Y / Len, D.X / Len, 0.} : FVec{};
        constexpr double GentleGrade = 0.60; // About 31 degrees. Steeper climbs can still be explicit route legs.
        double LastHeight = bGentleUphill ? FloorHeightCm(A.X, A.Y) : 0.;
        for (int I = 0; I <= Steps; ++I)
        {
            const double T = static_cast<double>(I) / Steps;
            const double X = A.X + D.X * T, Y = A.Y + D.Y * T;
            if (!IsWalkable(X, Y)) return false;
            if (ClearanceCm > 0. && (!IsWalkable(X + Side.X * ClearanceCm, Y + Side.Y * ClearanceCm) ||
                                     !IsWalkable(X - Side.X * ClearanceCm, Y - Side.Y * ClearanceCm)))
                return false;
            if (bGentleUphill && I > 0)
            {
                const double Height = FloorHeightCm(X, Y);
                if (Height - LastHeight > GentleGrade * (Len / Steps) + 1.) return false;
                LastHeight = Height;
            }
        }
        return true;
    }

    // Routes are planned on the walkability grid itself, so they use the same narrow passages the drive physics can.
    // Each walkable cell carries the region it reaches through side-sharing neighbours (-1 when blocked) and whether
    // it borders a blocked cell, which a route avoids where there is room.
    int GridSize() const { return GridN; }
    double GridCellCm() const { return CellCm; }
    void GridCellOf(double X, double Y, int& Gx, int& Gy) const
    {
        Gx = static_cast<int>(std::floor((X - MinXYCm) / CellCm));
        Gy = static_cast<int>(std::floor((Y - MinXYCm) / CellCm));
    }
    FVec GridCellCenter(int Gx, int Gy) const
    {
        const double X = MinXYCm + (Gx + 0.5) * CellCm, Y = MinXYCm + (Gy + 0.5) * CellCm;
        return {X, Y, FloorHeightCm(X, Y)};
    }
    double GridHeightCm(int Gx, int Gy) const { return FloorZ[static_cast<std::size_t>(Gy * GridN + Gx)]; }
    int RegionOf(int Gx, int Gy) const
    {
        return Gx >= 0 && Gy >= 0 && Gx < GridN && Gy < GridN ? Region[static_cast<std::size_t>(Gy * GridN + Gx)] : -1;
    }
    bool IsNearWall(int Gx, int Gy) const { return NearWall[static_cast<std::size_t>(Gy * GridN + Gx)] != 0u; }

    // Fast 3D raymarch against Canyon ground + Proxy.glb rock spires/bridges.
    // Returns hit fraction in [0, 1], or > 1.0 when unobstructed.
    double RaycastWorld(FVec Start, FVec End) const
    {
        const FVec Delta = End - Start;
        const double Dist2D = Length2D(Delta);
        const int Steps = std::clamp(static_cast<int>(Dist2D / (CellCm * 0.75)) + 1, 1, 512);
        const double InvSteps = 1. / Steps;
        for (int I = 1; I <= Steps; ++I)
        {
            const double T = I * InvSteps;
            const double X = Start.X + Delta.X * T;
            const double Y = Start.Y + Delta.Y * T;
            const double Z = Start.Z + Delta.Z * T;
            const int Gx = std::clamp(static_cast<int>((X - MinXYCm) / CellCm), 0, GridN - 1);
            const int Gy = std::clamp(static_cast<int>((Y - MinXYCm) / CellCm), 0, GridN - 1);
            const std::size_t Idx = static_cast<std::size_t>(Gy * GridN + Gx);
            const uint8_t CellFlags = Flags[Idx];
            const double SolidTop = (CellFlags & 2u) ? FloorZ[Idx] : CoverZ[Idx];
            if (Z <= SolidTop) return T - 0.5 * InvSteps;
        }
        return 2.0;
    }

    bool HasLineOfSight(FVec Start, FVec End) const { return RaycastWorld(Start, End) > 1.0; }

    // Parabolic indirect LRM flight clearance check over Canyon ridges (matches ARangeWalker ArcHeight).
    bool ClearParabolicArc(FVec Start, FVec End, double ArcHeightCm) const
    {
        const FVec Delta = End - Start;
        const int Steps = std::clamp(static_cast<int>(Length2D(Delta) / (CellCm * 1.2)) + 1, 4, 256);
        for (int I = 1; I < Steps; ++I)
        {
            const double T = static_cast<double>(I) / Steps;
            const double X = Start.X + Delta.X * T;
            const double Y = Start.Y + Delta.Y * T;
            const double Z = Start.Z + Delta.Z * T + 4.0 * ArcHeightCm * T * (1.0 - T);
            if (Z <= CoverHeightCm(X, Y)) return false;
        }
        return true;
    }

    // Select opposing lance spawns. Mixing full MWO survey drops with mid-Canyon tactical bowls
    // gives RL fast combat density early while also practicing full Canyon approach lanes.
    // A walkable position near Want that stays at least MinSepCm (horizontally) from every point in Taken, on distinct cells: a spiral over
    // the 4 m grid, deterministic. Falls back to the plain nearest walkable cell only when the surroundings are exhausted.
    FVec FindSeparatedWalkable(double X, double Y, const std::vector<FVec>& Taken, double MinSepCm) const
    {
        auto Free = [&](const FVec& P)
        {
            for (const auto& Q : Taken)
                if (std::hypot(P.X - Q.X, P.Y - Q.Y) < MinSepCm) return false;
            return true;
        };
        const FVec First = FindNearestWalkable(X, Y);
        if (Free(First)) return First;
        for (int Radius = 1; Radius <= 60; ++Radius)
            for (int K = 0; K < 24; ++K)
            {
                const double A = (2. * MechBot::Pi * K) / 24.;
                const FVec Candidate = FindNearestWalkable(First.X + std::cos(A) * Radius * CellCm, First.Y + std::sin(A) * Radius * CellCm);
                if (Free(Candidate)) return Candidate;
            }
        return First;
    }

    // Teams of 5..12. Retail: one drop mode, three lances of four per side, each side filled from its own lance rotation, so no two mechs
    // share a spawn. Close: lances of four in a 32 m line, 45 m behind each other, every cell separated by at least 15 m.
    void SampleLargeTeamSpawns(FRandom& Rng, int TeamSize, bool bCloseEngagement,
                               std::vector<FCanyonSpawnPoint>& OutTeamA, std::vector<FCanyonSpawnPoint>& OutTeamB) const
    {
        constexpr double MinSepCm = 1500.;
        std::vector<FVec> Taken;
        auto Claim = [&](std::vector<FCanyonSpawnPoint>& Out, FCanyonSpawnPoint S)
        {
            S.Location = FindSeparatedWalkable(S.Location.X, S.Location.Y, Taken, MinSepCm);
            Taken.push_back(S.Location);
            Out.push_back(S);
        };
        if (!bCloseEngagement && Spawns.size() >= 96)
        {
            const uint8_t Mode = static_cast<uint8_t>(Rng.Next() % 4);
            const int StartA = static_cast<int>(Rng.Next() % 3), StartB = static_cast<int>(Rng.Next() % 3);
            for (int Side = 0; Side < 2; ++Side)
            {
                auto& Out = Side == 0 ? OutTeamA : OutTeamB;
                for (int Step = 0; Step < 3 && static_cast<int>(Out.size()) < TeamSize; ++Step)
                {
                    const uint8_t Lance = static_cast<uint8_t>(((Side == 0 ? StartA : StartB) + Step) % 3);
                    for (const auto& S : Spawns)
                        if (S.Mode == Mode && S.Team == Side && S.Lance == Lance && static_cast<int>(Out.size()) < TeamSize)
                            Claim(Out, S);
                }
            }
            if (static_cast<int>(OutTeamA.size()) == TeamSize && static_cast<int>(OutTeamB.size()) == TeamSize) return;
            OutTeamA.clear();
            OutTeamB.clear();
            Taken.clear();
        }
        const double Angle = Rng.Range(0., 2. * MechBot::Pi);
        const double HalfSep = Rng.Range(26000., 40000.) + 2200. * std::max(0, TeamSize / 4 - 1);
        const FVec Center{Theta.X + Rng.Range(-18000., 18000.), Theta.Y + Rng.Range(-18000., 18000.), 0.};
        const FVec Axis{std::cos(Angle), std::sin(Angle), 0.};
        const FVec Perp{-Axis.Y, Axis.X, 0.};
        const FVec BaseA = Center - Axis * HalfSep, BaseB = Center + Axis * HalfSep;
        const double YawA = YawOf(BaseB - BaseA), YawB = YawOf(BaseA - BaseB);
        for (int I = 0; I < TeamSize; ++I)
        {
            const int Lance = I / 4, InLance = I % 4, Rows = std::min(4, TeamSize - 4 * Lance);
            const double Lateral = (InLance - 0.5 * (Rows - 1)) * 3200.;
            const double Back = Lance * 4500.;
            Claim(OutTeamA, {0, 0, static_cast<uint8_t>(Lance), static_cast<uint8_t>(InLance), BaseA - Axis * Back + Perp * Lateral, YawA});
        }
        for (int I = 0; I < TeamSize; ++I)
        {
            const int Lance = I / 4, InLance = I % 4, Rows = std::min(4, TeamSize - 4 * Lance);
            const double Lateral = (InLance - 0.5 * (Rows - 1)) * 3200.;
            const double Back = Lance * 4500.;
            Claim(OutTeamB, {1, 0, static_cast<uint8_t>(Lance), static_cast<uint8_t>(InLance), BaseB + Axis * Back - Perp * Lateral, YawB});
        }
    }

    void SampleTeamSpawns(FRandom& Rng, int TeamSize, bool bCloseEngagement,
                          std::vector<FCanyonSpawnPoint>& OutTeamA,
                          std::vector<FCanyonSpawnPoint>& OutTeamB) const
    {
        OutTeamA.clear();
        OutTeamB.clear();

        if (TeamSize > 4) { SampleLargeTeamSpawns(Rng, TeamSize, bCloseEngagement, OutTeamA, OutTeamB); return; }

        if (!bCloseEngagement && Spawns.size() >= 16)
        {
            const uint8_t Mode = static_cast<uint8_t>(Rng.Next() % 4);
            const uint8_t LanceA = static_cast<uint8_t>(Rng.Next() % 3);
            const uint8_t LanceB = static_cast<uint8_t>(Rng.Next() % 3);
            for (const auto& S : Spawns)
            {
                if (S.Mode == Mode && S.Team == 0 && S.Lance == LanceA && static_cast<int>(OutTeamA.size()) < TeamSize)
                    OutTeamA.push_back(S);
                if (S.Mode == Mode && S.Team == 1 && S.Lance == LanceB && static_cast<int>(OutTeamB.size()) < TeamSize)
                    OutTeamB.push_back(S);
            }
            if (static_cast<int>(OutTeamA.size()) == TeamSize && static_cast<int>(OutTeamB.size()) == TeamSize)
            {
                for (auto& S : OutTeamA) S.Location = FindNearestWalkable(S.Location.X, S.Location.Y);
                for (auto& S : OutTeamB) S.Location = FindNearestWalkable(S.Location.X, S.Location.Y);
                return;
            }
            OutTeamA.clear();
            OutTeamB.clear();
        }

        // Canyon Bowl / Theta ridge engagement spawns (320m - 680m initial separation across Canyon ridges)
        const double Angle = Rng.Range(0., 2. * MechBot::Pi);
        const double HalfSep = Rng.Range(18000., 34000.); // 360m - 680m total separation
        const FVec Center{Theta.X + Rng.Range(-22000., 22000.), Theta.Y + Rng.Range(-22000., 22000.), 0.};
        const FVec Axis{std::cos(Angle), std::sin(Angle), 0.};
        const FVec Perp{-Axis.Y, Axis.X, 0.};

        const FVec BaseA = Center - Axis * HalfSep;
        const FVec BaseB = Center + Axis * HalfSep;
        const double YawA = YawOf(BaseB - BaseA);
        const double YawB = YawOf(BaseA - BaseB);

        for (int I = 0; I < TeamSize; ++I)
        {
            const double Lateral = (I - 0.5 * (TeamSize - 1)) * 3200.; // 32m lance spacing
            const FVec PosA = FindNearestWalkable(BaseA.X + Perp.X * Lateral, BaseA.Y + Perp.Y * Lateral);
            const FVec PosB = FindNearestWalkable(BaseB.X - Perp.X * Lateral, BaseB.Y - Perp.Y * Lateral);
            OutTeamA.push_back({0, 0, 0, static_cast<uint8_t>(I), PosA, YawA});
            OutTeamB.push_back({1, 0, 0, static_cast<uint8_t>(I), PosB, YawB});
        }
    }

    FVec FindNearestWalkable(double X, double Y) const
    {
        auto IsMainWalkable = [&](double Px, double Py)
        {
            if (!IsWalkable(Px, Py)) return false;
            if (MainRegion < 0) return true;
            int Gx = 0, Gy = 0;
            GridCellOf(Px, Py, Gx, Gy);
            return RegionOf(Gx, Gy) == MainRegion;
        };
        if (IsMainWalkable(X, Y)) return {X, Y, FloorHeightCm(X, Y)};
        for (int Radius = 1; Radius <= 36; ++Radius)
        {
            for (int K = 0; K < 16; ++K)
            {
                const double A = (2. * MechBot::Pi * K) / 16.;
                const double Nx = X + std::cos(A) * Radius * CellCm;
                const double Ny = Y + std::sin(A) * Radius * CellCm;
                if (IsMainWalkable(Nx, Ny)) return {Nx, Ny, FloorHeightCm(Nx, Ny)};
            }
        }
        if (IsWalkable(X, Y)) return {X, Y, FloorHeightCm(X, Y)};
        for (int Radius = 1; Radius <= 24; ++Radius)
        {
            for (int K = 0; K < 16; ++K)
            {
                const double A = (2. * MechBot::Pi * K) / 16.;
                const double Nx = X + std::cos(A) * Radius * CellCm;
                const double Ny = Y + std::sin(A) * Radius * CellCm;
                if (IsWalkable(Nx, Ny)) return {Nx, Ny, FloorHeightCm(Nx, Ny)};
            }
        }
        return {X, Y, FloorHeightCm(X, Y)};
    }

private:
    int GridN = DefaultGridN;
    double CellCm = 400.;
    double MinXYCm = -153600.;
    double MaxXYCm = 153600.;
    std::vector<float> FloorZ;
    std::vector<float> CoverZ;
    std::vector<uint8_t> Flags;
    std::vector<FCanyonSpawnPoint> Spawns;
    FVec Theta{10534.77, -25217.99, 7037.70};
    bool bLoadedRetail2017 = false;
    std::vector<int32_t> Region;
    std::vector<uint8_t> NearWall;
    int32_t MainRegion = -1;

    void BuildNavGrid()
    {
        const std::size_t Total = static_cast<std::size_t>(GridN) * GridN;
        std::vector<uint8_t> Open(Total);
        for (int Gy = 0; Gy < GridN; ++Gy)
            for (int Gx = 0; Gx < GridN; ++Gx)
                Open[static_cast<std::size_t>(Gy * GridN + Gx)] = IsWalkable(MinXYCm + (Gx + 0.5) * CellCm, MinXYCm + (Gy + 0.5) * CellCm);
        static constexpr int Sides[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        Region.assign(Total, -1);
        NearWall.assign(Total, 0u);
        MainRegion = -1;
        std::size_t LargestCount = 0;
        std::vector<int> Frontier;
        int32_t Next = 0;
        for (std::size_t Seed = 0; Seed < Total; ++Seed)
        {
            if (!Open[Seed] || Region[Seed] >= 0) continue;
            Region[Seed] = Next;
            Frontier.assign(1, static_cast<int>(Seed));
            std::size_t Count = 0;
            while (!Frontier.empty())
            {
                const int Idx = Frontier.back();
                Frontier.pop_back();
                ++Count;
                const int X = Idx % GridN, Y = Idx / GridN;
                for (const auto& D : Sides)
                {
                    const int Nx = X + D[0], Ny = Y + D[1];
                    const std::size_t Adj = static_cast<std::size_t>(Ny * GridN + Nx);
                    if (Nx < 0 || Ny < 0 || Nx >= GridN || Ny >= GridN || !Open[Adj])
                    {
                        NearWall[static_cast<std::size_t>(Idx)] = 1u;
                        continue;
                    }
                    if (Region[Adj] >= 0) continue;
                    Region[Adj] = Next;
                    Frontier.push_back(static_cast<int>(Adj));
                }
            }
            if (Count > LargestCount)
            {
                LargestCount = Count;
                MainRegion = Next;
            }
            ++Next;
        }
    }

    // Realistic procedural Canyon Network fallback (central Theta mesa, intersecting washes,
    // ridge berms, and rock pillars) so portable unit tests work even without Saved/ assets.
    void BuildProceduralCanyonFallback()
    {
        GridN = 256;
        CellCm = 800.; // 8m cells covering [-1024m, +1024m]^2
        MinXYCm = -0.5 * GridN * CellCm;
        MaxXYCm = -MinXYCm;
        const std::size_t Total = static_cast<std::size_t>(GridN) * GridN;
        FloorZ.assign(Total, 400.f);
        CoverZ.assign(Total, 400.f);
        Flags.assign(Total, 0u);
        Theta = {0., 0., 2800.};

        for (int Gy = 0; Gy < GridN; ++Gy)
        {
            const double Y = MinXYCm + (Gy + 0.5) * CellCm;
            for (int Gx = 0; Gx < GridN; ++Gx)
            {
                const double X = MinXYCm + (Gx + 0.5) * CellCm;
                const std::size_t Idx = static_cast<std::size_t>(Gy * GridN + Gx);

                // Sinuous canyon washes + central Theta saddle ridge + flank mesas
                const double Wash1 = std::exp(-std::pow((Y - 12000. * std::sin(X / 28000.)) / 9500., 2.));
                const double Wash2 = std::exp(-std::pow((X + 10000. * std::cos(Y / 26000.)) / 9000., 2.));
                const double Ridge = 2200. * std::exp(-(X * X + Y * Y) / (42000. * 42000.)) * (1. - 0.55 * Wash1);
                const double BermN = 1800. * std::exp(-std::pow((X - 24000.) / 7500., 2.)) * (1. - 0.85 * Wash2);
                const double BermS = 1800. * std::exp(-std::pow((X + 24000.) / 7500., 2.)) * (1. - 0.85 * Wash2);
                const float Z = static_cast<float>(300. + Ridge + BermN + BermS - 450. * std::max(Wash1, Wash2));
                FloorZ[Idx] = Z;
                CoverZ[Idx] = Z;

                // Four classic Canyon rock pillars near center ridges for hard LoS cover
                static constexpr double Pillars[4][2] = {{14000., 15000.}, {-14000., -15000.}, {15000., -14000.}, {-15000., 14000.}};
                for (const auto& P : Pillars)
                {
                    if (std::hypot(X - P[0], Y - P[1]) < 3200.)
                    {
                        CoverZ[Idx] = Z + 2600.f;
                        Flags[Idx] = 1u;
                    }
                }
            }
        }
        BuildNavGrid();
    }
};

// --- Unified Observation & Tactical Action Spaces ------------------------------------------

inline constexpr int kLegacyObsDim = 92;
inline constexpr int kV2ObsDim = 93;   // + primary enemy tonnage
// + six squad-support inputs (indices 93..98): covering allies /3, local known threats /4, nearby living allies /4,
//   bearing to the support anchor /180, anchor distance /800 m, has-anchor flag.
inline constexpr int kObsDim = 99;
inline constexpr int kMaxTeamSize = 12;
inline constexpr int kMaxMechs = 2 * kMaxTeamSize;
inline constexpr int kContActionDim = 4; // MoveForward, MoveStrafe, TorsoTwist, JumpJet
inline constexpr int kTargetChoices = 4; // 0:PrimaryNearest, 1:AllyFocusTarget, 2:MostDamaged, 3:ExposedInLoS
inline constexpr int kAimChoices = 3;    // 0:CenterTorso, 1:WeakestSideTorso, 2:Legs
inline constexpr int kLegacyFireChoices = 4;
inline constexpr int kFireChoices = 5;   // 0:HoldCool, 1:ConservativeHeat, 2:MaxAlpha, 3:PokeAndTwist, 4:EscapeSprint

struct FTacticalAction
{
    float MoveForward = 0.f; // [-1, 1] radial approach (+) / retreat (-) relative to combat focus
    float MoveStrafe = 0.f;  // [-1, 1] lateral flank / ridge-peek velocity
    float TorsoTwist = 0.f;  // [-1, 1] defensive torso offset when not actively burning/firing
    float JumpJet = -1.f;    // > 0 activates jump jets (for VTR-DS / CPLT-C1)
    int TargetChoice = 1;    // Defaults to AllyFocusTarget when available
    int AimChoice = 0;       // Component selection
    int FireChoice = 1;      // Heat/volley discipline: 0:HoldCool, 1:ConservativeHeat, 2:MaxAlpha, 3:PokeAndTwist, 4:EscapeSprint
};

// --- Projectiles & Guided/Unguided Missiles in Flight --------------------------------------

// Read-only provenance for the emission that created a hit, including delayed bolts and missiles.
struct FCanyonShotSource
{
    int Mount = -1;
    TimberWolf::EWeapon Weapon = TimberWolf::EWeapon::AC5;
    double Released = 0.;
    bool Airborne = false;
};

struct FSimProjectile
{
    FCanyonShotSource Source{};
    int ShooterIdx = -1;
    TimberWolf::EWeapon Weapon = TimberWolf::EWeapon::AC5;
    FVec Position, Velocity;
    double GravityCmPerSec2 = 0., SpeedCmPerSec = 0., Travel = 0.;
    int IntentVictim = -1;                    // gunnery measurement: what the shooter meant to hit when it released this shell
    ERegion IntentRegion = ERegion::Hull;
    bool bPrecisionTracked = false;           // a Gauss or PPC shell
};

struct FSimMissile
{
    FCanyonShotSource Source{};
    int ShooterIdx = -1, TargetIdx = -1;
    TimberWolf::EWeapon Weapon = TimberWolf::EWeapon::LRM20;
    FVec Start, Position, Direction, LaunchDirection, TargetOffset;
    ERegion GuideRegion = ERegion::Hull;
    double SpeedCmPerSec = 0., ArcHeightCm = 0., Travel = 0.;
    bool bGuided = false, bLaunchedGuided = false;
};

struct FCanyonContact : FCanyonGeometryHit
{
    int Mech = -1;
    FVec Point;
    bool HasSurface() const { return Fraction <= 1.; } // Mech < 0 on terrain.
    FVec DirectionFrom(FVec Muzzle, FVec SightAxis) const
    {
        const FVec Delta = Point - Muzzle;
        return HasSurface() && Dot(Delta, SightAxis) > 0. ? UnitOr(Delta, SightAxis) : SightAxis;
    }
};

// --- Per-Mech State & Humanized Motor / Sensor Layer ---------------------------------------

// Per-team public radio mode. Off: no ally contact, focus, scan or paperdoll information is shared (allied positions and
// physics stay). ROnly: a wingman's selected live personal sensor return (R spot). Callouts: R spots plus low-bandwidth
// time-stamped voice reports of a personally seen location and at most one target the speaking bot can cover.
enum class ECanyonComms { Off, ROnly, Callouts };

// The Canyon pilot may fire at another visible opponent while its R selection is held.
struct FBotContactTiming
{
    double LastSelection = -10.;
    double LastReturn = -10.;

    int Update(int Current, int Wanted, bool bCurrentReturn, bool bWantedReturn, double Now)
    {
        if (Current >= 0)
        {
            if (bCurrentReturn) LastReturn = Now;
            else if (Now - LastReturn > RangeSensors::TargetDecaySeconds) Current = -1;
        }
        if (Wanted < 0 || Wanted == Current || !bWantedReturn || (Current >= 0 && Now - LastSelection < .5)) return Current;
        LastSelection = LastReturn = Now;
        return Wanted;
    }
};

struct FCanyonMech
{
    int Index = 0;
    int Team = 0;
    FCuratedBuild Build;

    // Pose & Kinematics
    FVec Position;
    double VerticalVelCmPerSec = 0.;
    bool bGrounded = true;
    double LegYaw = 0.;
    double AirTravelYaw = 0.;
    double Speed = 0.;
    float TorsoYaw = 0.f, WeaponYaw = 0.f;
    float Pitch = 0.f, WeaponPitch = 0.f;
    bool bArmLocked = false;
    double JetFuel = 1.;
    bool bJetsActive = false;

    // Switchyard Simulation Subsystems
    TimberWolf::FDriveCalibration Drive = TimberWolf::PrimeDrive;
    TimberWolf::FAimAxis YawAxis = TimberWolf::YawAxis;
    TimberWolf::FAimAxis PitchAxis = TimberWolf::PitchAxis;
    TimberWolf::FArsenal Arsenal;
    MechChassis::FChassisDamageModel Damage;
    double ChassisScale = 1.0; // Scales hitbox footprint slightly by tonnage (Locust 20t vs Stalker 85t)
    FCanyonBodyGeometry Body;
    std::array<unsigned, Armory::SocketCount> NextTube{};
    uint8_t ShedSections = 0;

    int EffectiveShieldSide(int Fallback = 0) const
    {
        return MechBot::IntactTorsoShieldSide(Damage, Build.ShieldSide != 0 ? Build.ShieldSide : Fallback);
    }

    void UpdateShedSections()
    {
        ShedSections = 0;
        if (Damage.IsDisabled(ERegion::LeftTorso))
            ShedSections |= MechChassis::RegionBit(ERegion::LeftTorso) | MechChassis::RegionBit(ERegion::LeftArm);
        else if (Damage.IsDisabled(ERegion::LeftArm))
            ShedSections |= MechChassis::RegionBit(ERegion::LeftArm);

        if (Damage.IsDisabled(ERegion::RightTorso))
            ShedSections |= MechChassis::RegionBit(ERegion::RightTorso) | MechChassis::RegionBit(ERegion::RightArm);
        else if (Damage.IsDisabled(ERegion::RightArm))
            ShedSections |= MechChassis::RegionBit(ERegion::RightArm);
    }

    // Sensors, R-Spot & Delayed Human Perception
    MechBot::FSkill Skill = MechBot::FSkill::Elite();
    FRandom Rng{1};
    FVec AimNoiseDeg{};
    int SelectedEnemyIdx = -1; // Command layer's desired firing target.
    std::optional<int> HudSelection; // Actual held R contact after the targeting controls run.
    FBotContactTiming ContactTiming;
    int SelectedHudContact() const { return HudSelection.value_or(SelectedEnemyIdx); }
    int NavigationContact = -1; // A personal or reported cue used to find a sightline.
    std::array<RangeSensors::FTargetScan, kMaxMechs> Scans{};
    std::array<FVec, kMaxMechs> DelayedEnemyPos{};
    std::array<FVec, kMaxMechs> DelayedEnemyVel{};
    std::array<bool, kMaxMechs> TrackFromMap{};
    std::array<bool, kMaxMechs> EnemySeenDirect{};
    std::array<double, kMaxMechs> LastDirectSight{}, EarliestVisualShot{};
    struct FOpticalSample
    {
        double Time = -100.;
        FVec Position{}, Velocity{};
        double LegYaw = 0.;
        float TorsoYaw = 0.f;
        bool bHasPose = false;
    };
    struct FOpticalHistory
    {
        // Elite samples at roughly 10 Hz. Keep enough observations to aim from the
        // last picture this pilot has had time to process, including at low frame rates.
        std::array<FOpticalSample, 6> Samples{};
        size_t Next = 0, Count = 0;
        void Add(double Time, FVec Position, FVec Velocity, double LegYaw = 0., float TorsoYaw = 0.f, bool bHasPose = false)
        {
            Samples[Next] = {Time, Position, Velocity, LegYaw, TorsoYaw, bHasPose};
            Next = (Next + 1) % Samples.size();
            Count = std::min(Count + 1, Samples.size());
        }
        const FOpticalSample* ForAim(double Cutoff) const
        {
            const FOpticalSample* Oldest = nullptr;
            for (size_t I = 0; I < Count; ++I)
            {
                const auto& Sample = Samples[(Next + Samples.size() - 1 - I) % Samples.size()];
                if (Sample.Time <= Cutoff) return &Sample;
                Oldest = &Sample;
            }
            // Orient to the first visible picture while the firing reaction runs.
            return Oldest;
        }
    };
    std::array<FOpticalHistory, kMaxMechs> OpticalHistory{};
    int PendingGunTarget = -1;
    double PendingGunSince = -100.;
    int AttendedEnemy = -1;
    double SwitchReadyAt = -100.;
    std::array<bool, kMaxMechs> WitnessedDestruction{};
    std::array<bool, kMaxMechs> EnemySpottedByAlly{};
    std::array<double, kMaxMechs> LastEnemySeenTime{};
    // R-grade personal sensor return: the viewer's own reactor online, terrain LOS, <= RangeSensors::DirectRangeCm horizontally and
    // strictly inside the weapon cone (dot > 0.5, RangePilotSystems). EnemySeenDirect stays the broad personal visual cue.
    std::array<bool, kMaxMechs> SensorContact{};
    // True while DelayedEnemyPos / LastEnemySeenTime of this enemy came from an ally's voice report and no direct or R track has
    // replaced it. A radio-only track is LastTrackFromCallout && !EnemySeenDirect && !EnemySpottedByAlly (see IsRadioOnlyTrack).
    std::array<bool, kMaxMechs> LastTrackFromCallout{};
    // This pilot's selected enemy while it holds a genuine live sensor return on it, published once per sensor update so every
    // consumer (focus flag, spots, shared scans, rewards) sees the same value regardless of command order within a tick.
    int SharedSelection = -1;
    struct FCoverCall
    {
        int Target = -1;
        double Time = -100.;
        int WorkingRangeM = 0; // speaker's stated range band, in 100 m steps
    };
    std::array<FCoverCall, kMaxMechs> ReceivedCoverCalls{}; // last spoken support call, by sender
    struct FFriendlyFix
    {
        FVec Position{};
        double At = -100.;
        bool bVisual = false;
    };
    std::array<FFriendlyFix, kMaxMechs> FriendlyFixes{}; // each viewer's last received or seen XY
    double NextPositionCall = 4.;
    double NextCalloutTime = 0.;
    double LastPerceptionSample = -10.;
    double MissileLockFraction = 0.;
    int LockedEnemyIdx = -1;

    // Gauss charge tracking
    bool bHoldingGaussCharge = false;

    // Live adapter only (RangeCanyonPilot), off in every gym match: a movement waypoint that replaces the Theta objective as the goal
    // while the pilot holds no fresh track. It carries no enemy information and never changes perception.
    bool bLiveWaypoint = false;
    FVec LiveWaypoint{};
    // What the v2 motor tactics remember for this pilot (CanyonTacticsV2.inl). Untouched while its team's TacticsV2 switch is off.
    FCanyonTacticalMemory Tactics;
    struct FTradeSight
    {
        int Target = -1;
        double AcquiredAt = 0., LastLook = -100.;
        double SampledArsenalTime = 0., LastFlashAt = -100.;
        double NextLaneCheck = 0.;
        bool bClearMuzzle = false;
    } TradeSight;

    // Route toward the current movement goal (FCanyonNavigator), replanned as the goal or the mech's progress changes.
    std::vector<FVec> Route;
    std::size_t RouteNext = 0;
    FVec RouteOrigin{};
    FVec RouteGoal{};
    double BlindSince = -1.;
    double NextSearchPlan = 0.;
    FVec SearchGoal{};
    bool bSearching = false, bAreaSearch = false;
    int SearchSweep = 0;
    double RoutePlannedAt = -1.e9;
    FVec HighRoutePoint{}, HighRouteGoal{};
    double NextHighRouteReview = -1.;
    bool bOnHighRoute = false;
    int HighRouteLegs = 0;
    double TrafficYieldSeconds = 0.;
    double NextPositionReview = -1., PositionRangeM = 300.;
    int PositionBuddy = -1;
    bool bLocallyOutnumbered = false;
    FVec ProgressAnchor{};
    double ProgressSince = 0.;

    // Episode Telemetry & Reward Counters
    double EnemyDamageDealt = 0.;
    double EnemyDamageMeters = 0.;
    double FriendlyDamageDealt = 0.;
    // Telemetry only: friendly damage by what delivered it (beam tick, stream round, shell, missile) and the part that landed on a
    // wingman standing nearer this pilot's intended victim than this pilot (a miss or splash at the target, not a crossed lane).
    std::array<double, 4> FriendlyByDelivery{};
    double FriendlyNearTarget = 0.;
    double DamageTakenHull = 0.;
    double DamageTakenShield = 0.;
    double FocusFireDamageDealt = 0.;
    double SpotAssistDamage = 0.;
    // Gunnery measurement. The intent (victim and section the controller aimed at) is stamped on every beam tick and on every Gauss/PPC
    // shell when it is emitted; cumulative damage that physically lands on that victim, directly (no splash, no friendly fire), is credited
    // to Direct and, when it lands on that section, also to OnSection. Total damage (EnemyDamageDealt) is unaffected. Direct/OnSection are
    // the sums of the Beam and Volley parts. Valid whichever bPrecisionGunnery setting is used.
    int IntentVictim = -1;
    ERegion IntentRegion = ERegion::Hull;
    std::optional<FVec> LastShotAimPoint;
    double PrecisionDirectDamage = 0., PrecisionOnSectionDamage = 0.;
    double PrecisionBeamDirectDamage = 0., PrecisionBeamOnSectionDamage = 0.;
    double PrecisionVolleyDirectDamage = 0., PrecisionVolleyOnSectionDamage = 0.;
    int PrecisionDualReleases = 0; // ticks in which a charged Gauss and a PPC left the barrels together
    int BeamContactMech = -1;      // what the most recent beam tick of this pilot actually struck (-1: terrain or nothing)
    double BeamContactTime = -100.;
    ERegion BeamContactRegion = ERegion::Hull; // section of that victim the beam struck
    double SteadyLineSeconds = 0.; // continuous time of a direct, aligned, unobstructed line on the aimed target and section
    int SteadyTarget = -1;
    ERegion SteadyRegion = ERegion::Hull;
    double BlockedAllyLaneSeconds = 0.;
    int CommanderPressTicks = 0;
    int CommanderRallyTicks = 0;
    int CommanderHoldTicks = 0;
    int CommanderFocusTicks = 0;
    int Kills = 0;
    int Shutdowns = 0;
    bool bWasShutdown = false;

    void ResetDirectSight()
    {
        EnemySeenDirect.fill(false);
        WitnessedDestruction.fill(false);
        LastDirectSight.fill(-100.);
        for (auto& History : OpticalHistory) History.Count = 0;
        EarliestVisualShot.fill(-100.);
        AttendedEnemy = PendingGunTarget = -1;
        PendingGunSince = -100.;
        SwitchReadyAt = -100.;
    }

    void RecordDirectSight(std::size_t Enemy, bool Visible, double Now)
    {
        if (Visible)
        {
            // Brief geometry flicker preserves a held angle. A fresh exposure after real cover needs a reaction.
            constexpr double SightBreakSeconds = 0.12;
            if (!EnemySeenDirect[Enemy] && Now - LastDirectSight[Enemy] > SightBreakSeconds)
            {
                EarliestVisualShot[Enemy] = Now + Skill.ReactionTime;
                OpticalHistory[Enemy].Count = 0;
                if (TrackFromMap[Enemy] || LastTrackFromCallout[Enemy]) DelayedEnemyVel[Enemy] = {};
            }
            LastDirectSight[Enemy] = Now;
        }
        EnemySeenDirect[Enemy] = Visible;
    }

    void SampleEnemyTrack(std::size_t Enemy, FVec Pos, double Now, double SampleDt, bool FromMap = false,
                          double PoseLegYaw = 0., float PoseTorsoYaw = 0.f, bool bHasPose = false)
    {
        const double Age = Now - LastEnemySeenTime[Enemy];
        if (LastTrackFromCallout[Enemy] || TrackFromMap[Enemy] != FromMap || (Skill.bTrackSampleAge && Age > 0.5))
            DelayedEnemyVel[Enemy] = {};
        else if (LastEnemySeenTime[Enemy] > -50.)
        {
            const double Interval = Skill.bTrackSampleAge ? std::max(0.001, Age) : SampleDt;
            const FVec Velocity = (Pos - DelayedEnemyPos[Enemy]) * (1. / Interval);
            DelayedEnemyVel[Enemy] = DelayedEnemyVel[Enemy] * 0.55 + Velocity * 0.45;
        }
        TrackFromMap[Enemy] = FromMap;
        if (FromMap) DelayedEnemyVel[Enemy].Z = 0.;
        DelayedEnemyPos[Enemy] = Pos;
        if (Skill.bTrackSampleAge && !FromMap && EnemySeenDirect[Enemy])
            OpticalHistory[Enemy].Add(Now, Pos, DelayedEnemyVel[Enemy], PoseLegYaw, PoseTorsoYaw, bHasPose);
        LastEnemySeenTime[Enemy] = Now;
        LastTrackFromCallout[Enemy] = false;
    }

    void Init(int InIdx, int InTeam, const FCuratedBuild& InBuild, FVec SpawnPos, double SpawnYaw,
              const MechBot::FSkill& InSkill, uint64_t Seed, const FCanyonGeometryDB* GeometryDB = nullptr)
    {
        Index = InIdx;
        Team = InTeam;
        Build = InBuild;
        Body.Bind(GeometryDB, Build.Loadout);
        NextTube.fill(0);
        ShedSections = 0;
        Position = SpawnPos;
        VerticalVelCmPerSec = 0.;
        bGrounded = true;
        LegYaw = AirTravelYaw = SpawnYaw;
        Speed = 0.;
        TorsoYaw = WeaponYaw = Pitch = WeaponPitch = 0.f;
        bArmLocked = !MechBot::HasOnlyArmWeapons(Build.Loadout);
        JetFuel = HasJumpJets() ? 1.0 : 0.0;
        bJetsActive = false;

        const auto& Fit = Build.Loadout;
        const auto* Data = Fit.Chassis().StockData;
        Drive = Data ? TimberWolf::PortDrive(*Data) : Fit.IsDragonSlayer() ? TimberWolf::VictorDrive : TimberWolf::PrimeDrive;
        const double SpeedScale = Fit.EngineSpeedScale();
        Drive.Forward *= SpeedScale;
        Drive.Reverse *= SpeedScale;
        YawAxis = Data ? TimberWolf::PortAxis(Data->Yaw) : Fit.IsDragonSlayer() ? TimberWolf::VictorYaw : TimberWolf::YawAxis;
        PitchAxis = Data ? TimberWolf::PortAxis(Data->Pitch) : Fit.IsDragonSlayer() ? TimberWolf::VictorPitch : TimberWolf::PitchAxis;

        Arsenal = TimberWolf::FArsenal{};
        Arsenal.SetLoadout(Fit);
        Arsenal.Groups = Build.Groups;
        Damage = MechChassis::FChassisDamageModel(Fit.FittedProtection());
        ChassisScale = std::cbrt(static_cast<double>(Fit.Chassis().MaxTons) / 75.0);

        Skill = InSkill.WithEliteAim();
        Rng = FRandom(Seed);
        AimNoiseDeg = {};
        SelectedEnemyIdx = -1;
        HudSelection.reset();
        ContactTiming = {};
        NavigationContact = -1;
        Scans = {};
        DelayedEnemyPos = {};
        DelayedEnemyVel = {};
        TrackFromMap = {};
        ResetDirectSight();
        EnemySpottedByAlly = {};
        LastEnemySeenTime.fill(-100.);
        SensorContact = {};
        LastTrackFromCallout = {};
        SharedSelection = -1;
        NextCalloutTime = 0.;
        ReceivedCoverCalls = {};
        FriendlyFixes = {};
        NextPositionCall = 4.;
        LastPerceptionSample = -10.;
        MissileLockFraction = 0.;
        LockedEnemyIdx = -1;
        bHoldingGaussCharge = false;
        Route.clear();
        RouteNext = 0;
        RouteOrigin = {};
        RouteGoal = {};
        BlindSince = -1.;
        NextSearchPlan = 0.;
        bSearching = bAreaSearch = false;
        SearchSweep = 0;
        RoutePlannedAt = -1.e9;
        bOnHighRoute = false;
        NextHighRouteReview = -1.;
        HighRouteLegs = 0;
        TrafficYieldSeconds = 0.;
        NextPositionReview = -1.;
        PositionRangeM = 300.;
        PositionBuddy = -1;
        bLocallyOutnumbered = false;
        ProgressAnchor = SpawnPos;
        ProgressSince = 0.;
        bLiveWaypoint = false;
        LiveWaypoint = {};
        Tactics = {};
        TradeSight = {};

        EnemyDamageDealt = EnemyDamageMeters = FriendlyDamageDealt = DamageTakenHull = DamageTakenShield = 0.;
        FriendlyByDelivery = {};
        FriendlyNearTarget = 0.;
        FocusFireDamageDealt = SpotAssistDamage = BlockedAllyLaneSeconds = 0.;
        IntentVictim = -1;
        IntentRegion = ERegion::Hull;
        LastShotAimPoint.reset();
        PrecisionDirectDamage = PrecisionOnSectionDamage = PrecisionBeamDirectDamage = PrecisionBeamOnSectionDamage = 0.;
        PrecisionVolleyDirectDamage = PrecisionVolleyOnSectionDamage = 0.;
        PrecisionDualReleases = 0;
        BeamContactMech = -1;
        BeamContactTime = -100.;
        BeamContactRegion = ERegion::Hull;
        SteadyLineSeconds = 0.;
        SteadyTarget = -1;
        SteadyRegion = ERegion::Hull;
        CommanderPressTicks = CommanderRallyTicks = CommanderHoldTicks = CommanderFocusTicks = 0;
        Kills = Shutdowns = 0;
        bWasShutdown = false;
    }

    double ComputeLiveEffectiveRangeMeters() const
    {
        double OptRangeWeighted = 0., DpsSum = 0.;
        const auto Online = OnlineMounts();
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const auto W = Arsenal.MountedWeapon(M);
            if (!W || !Online[static_cast<std::size_t>(M)]) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            const auto Read = Arsenal.Readout(M, true);
            if (Read.Ammo == 0) continue;
            const double Dmg = WeaponShotDamage(Spec, Def);
            const double Dps = Dmg / std::max(0.1, Spec.Burn + Spec.Cooldown);
            OptRangeWeighted += Dps * Spec.OptimalMeters;
            DpsSum += Dps;
        }
        return DpsSum > 0. ? (OptRangeWeighted / DpsSum) : 300.;
    }

    bool Alive() const { return !Damage.IsMechDestroyed(); }
    bool ReactorOnline() const { return Alive() && !Arsenal.Shutdown; }
    bool HasPrecisionJumpFit() const
    {
        if (!HasJumpJets()) return false;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto Weapon = Arsenal.MountedWeapon(Mount);
            if (Weapon)
            {
                const auto& Def = TimberWolf::WeaponDefinition(*Weapon);
                if (Def.IsPPC() || Def.Projectile.Charge > 0.) return true;
            }
        }
        return false;
    }

    bool HasJumpJets() const
    {
        return Build.Loadout.JumpJetCount() > 0;
    }

    bool HasFuelForPrecisionPeek() const
    {
        // Budget a meaningful initial climb and keep fuel in reserve for clearing the lip.
        return JetFuel >= std::max(0.45, 0.18 + 0.75 * Build.Loadout.JetFuelRate());
    }

    FVec Eye() const
    {
        if (Body.HasModel())
            return Position + RotateYaw(Body.EyeLocal(TorsoYaw), LegYaw);

        const auto LocalEye = MechChassis::InTorsoFrame(MechChassis::CockpitEye);
        const FVec Pivot{MechChassis::DefaultChassis.TorsoPivot.X * ChassisScale,
                         MechChassis::DefaultChassis.TorsoPivot.Y * ChassisScale,
                         MechChassis::DefaultChassis.TorsoPivot.Z * ChassisScale};
        return Position + RotateYaw(Pivot + RotateYaw({LocalEye.X * ChassisScale, LocalEye.Y * ChassisScale, LocalEye.Z * ChassisScale}, TorsoYaw), LegYaw);
    }

    FVec RegionOffsetAtPose(ERegion Region, double PoseLegYaw, float PoseTorsoYaw) const
    {
        if (Body.HasModel())
            return RotateYaw(Body.TargetLocal(Region, PoseTorsoYaw), PoseLegYaw);

        const auto& Def = MechChassis::GetRegionDefinition(MechChassis::DefaultChassis, Region);
        const auto Pt = MechChassis::TargetPoints[MechChassis::ToIndex(Region)];
        const FVec ScaledPt{Pt.X * ChassisScale, Pt.Y * ChassisScale, Pt.Z * ChassisScale};
        if (Def.Frame == MechChassis::EFrame::Root)
            return RotateYaw(ScaledPt, PoseLegYaw);
        const auto Local = MechChassis::InTorsoFrame(Pt);
        const FVec Pivot{MechChassis::DefaultChassis.TorsoPivot.X * ChassisScale,
                         MechChassis::DefaultChassis.TorsoPivot.Y * ChassisScale,
                         MechChassis::DefaultChassis.TorsoPivot.Z * ChassisScale};
        return RotateYaw(Pivot + RotateYaw({Local.X * ChassisScale, Local.Y * ChassisScale, Local.Z * ChassisScale}, PoseTorsoYaw), PoseLegYaw);
    }

    FVec RegionCenter(ERegion Region) const
    {
        return Position + RegionOffsetAtPose(Region, LegYaw, TorsoYaw);
    }

    bool MountOnline(int Mount) const
    {
        return !Damage.IsDisabled(Build.Loadout.RegionForMount(Mount));
    }

    TimberWolf::FOnlineMounts OnlineMounts() const
    {
        TimberWolf::FOnlineMounts O{};
        for (int I = 0; I < static_cast<int>(O.size()); ++I) O[static_cast<std::size_t>(I)] = MountOnline(I);
        return O;
    }

    TimberWolf::FHeatSinkPerformance HeatSinks() const
    {
        auto Rating = TimberWolf::HeatSinksFor(Damage);
        const double TopSpeed = std::max(100., Drive.Forward);
        Rating.CoolingPerSecond -= 0.3 * std::clamp(std::abs(Speed) / TopSpeed, 0., 1.);
        return Rating;
    }

    FVec MuzzleOrigin(int Mount, int Tube = -1) const
    {
        if (Body.HasModel())
        {
            FVec LocalMuzzle;
            if (Body.MuzzleLocal(Mount, Tube, TorsoYaw, LocalMuzzle))
                return Position + RotateYaw(LocalMuzzle, LegYaw);
        }
        FVec Base = Eye();
        if (Build.bHighMounts) Base.Z += 45. * ChassisScale; // Stalker/Catapult/TBR shoulder clearance
        else
        {
            const ERegion Reg = Build.Loadout.RegionForMount(Mount);
            if (Reg == ERegion::LeftArm || Reg == ERegion::RightArm) Base.Z -= 110. * ChassisScale;
            else Base.Z -= 45. * ChassisScale;
        }
        return Base;
    }

    bool IntersectBody(FVec Start, FVec End, FCanyonGeometryHit& Hit) const
    {
        const FVec Delta = End - Start;
        const double LengthSquared = Dot(Delta, Delta);
        if (LengthSquared <= 1.e-16) return false;
        const double T = std::clamp(Dot(Position - Start, Delta) / LengthSquared, 0., 1.);
        const FVec Offset = Start + Delta*T - Position;
        const double Radius = Body.HasModel() ? Body.Radius() : 2400.*ChassisScale;
        if (Dot(Offset, Offset) > Radius*Radius) return false;
        const FVec A = RotateYaw(Start - Position, -LegYaw), B = RotateYaw(End - Position, -LegYaw);
        if (Body.HasModel()) return Body.TraceLocal(A, B, TorsoYaw, Hit, ShedSections);
        auto Scaled = [&](FVec P) -> MechChassis::FVec3 {
            return {float(P.X/ChassisScale), float(P.Y/ChassisScale), float(P.Z/ChassisScale)};
        };
        MechChassis::FSegmentHit Box;
        if (!MechChassis::IntersectSegment(MechChassis::DefaultChassis, Scaled(A), Scaled(B), TorsoYaw, Box)) return false;
        Hit = {Box.Fraction, Box.Region, MechChassis::EArmorFacing::Undirected};
        return true;
    }

    bool IsFreeArmMount(int Mount) const
    {
        const ERegion Reg = Build.Loadout.RegionForMount(Mount);
        return !bArmLocked && YawAxis.ArmLimit > 0.5f && (Reg == ERegion::LeftArm || Reg == ERegion::RightArm);
    }

    FVec AimAxisForMount(int Mount) const
    {
        if (IsFreeArmMount(Mount)) return Direction(LegYaw + WeaponYaw, WeaponPitch);
        return Direction(LegYaw + TorsoYaw, Pitch);
    }

    MechBot::FSelf ToBotSelf(double SimTime) const
    {
        MechBot::FSelf S;
        S.Time = SimTime;
        S.Position = Position;
        S.Eye = Eye();
        S.LegYaw = LegYaw;
        S.TorsoYaw = TorsoYaw;
        S.Pitch = Pitch;
        S.WeaponYaw = bArmLocked ? TorsoYaw : WeaponYaw;
        S.WeaponPitch = bArmLocked ? Pitch : WeaponPitch;
        S.Speed = Speed;
        S.ReadArsenal(Arsenal, OnlineMounts());
        const auto Sinks = HeatSinks();
        S.HeatCapacity = Sinks.Capacity;
        S.CoolingPerSecond = Sinks.CoolingPerSecond;
        S.bReactorOnline = ReactorOnline();
        S.Damage = &Damage;
        S.JetFuel = JetFuel;
        return S;
    }
};

// --- Route Planning ------------------------------------------------------------------------

// A* over the map's walkability grid without corner cutting, a little dearer beside walls, then pulled taut into the
// fewest straight legs a mech's centre can walk with clearance. The goal is first moved to the nearest cell in the
// start's region, so every search ends in a route. One planner per simulation reuses its search buffers.
class FCanyonNavigator
{
public:
    // Fills Out with the waypoints after From, ending at To, or at the nearest cell reachable from From when To is not.
    bool FindRoute(const FCanyonMap& Map, FVec From, FVec To, std::vector<FVec>& Out, bool bPreferRamps = false)
    {
        Out.clear();
        const int N = Map.GridSize();
        if (N <= 0) return false;
        const std::size_t Total = static_cast<std::size_t>(N) * N;
        if (Cost.size() != Total)
        {
            Cost.assign(Total, 0.f);
            Parent.assign(Total, -1);
            Seen.assign(Total, 0u);
            Closed.assign(Total, 0u);
            Search = 0;
        }
        int Sx = 0, Sy = 0, Gx = 0, Gy = 0;
        Map.GridCellOf(From.X, From.Y, Sx, Sy);
        Map.GridCellOf(To.X, To.Y, Gx, Gy);
        const int GoalX = Gx, GoalY = Gy;
        if (!NearestInRegion(Map, Sx, Sy, -1, 8)) return false;
        if (!NearestInRegion(Map, Gx, Gy, Map.RegionOf(Sx, Sy), 96)) return false;
        if (++Search == 0)
        {
            std::fill(Seen.begin(), Seen.end(), 0u);
            std::fill(Closed.begin(), Closed.end(), 0u);
            Search = 1;
        }

        const int Start = Sy * N + Sx, Goal = Gy * N + Gx;
        const auto Estimate = [&](int Idx)
        {
            const int Dx = std::abs(Idx % N - Gx), Dy = std::abs(Idx / N - Gy);
            return HeuristicWeight * static_cast<float>(std::max(Dx, Dy) + (Diagonal - 1.f) * std::min(Dx, Dy));
        };
        Heap.clear();
        Seen[static_cast<std::size_t>(Start)] = Search;
        Cost[static_cast<std::size_t>(Start)] = 0.f;
        Parent[static_cast<std::size_t>(Start)] = -1;
        Heap.push_back({Estimate(Start), Start});
        bool bFound = false;
        for (int Expanded = 0; !Heap.empty() && Expanded < MaxExpansions;)
        {
            std::pop_heap(Heap.begin(), Heap.end(), std::greater<>());
            const int Idx = Heap.back().second;
            Heap.pop_back();
            if (Closed[static_cast<std::size_t>(Idx)] == Search) continue;
            Closed[static_cast<std::size_t>(Idx)] = Search;
            if (Idx == Goal)
            {
                bFound = true;
                break;
            }
            ++Expanded;
            const int X = Idx % N, Y = Idx / N;
            const double Height = bPreferRamps ? Map.GridHeightCm(X, Y) : 0.;
            for (int Dy = -1; Dy <= 1; ++Dy)
                for (int Dx = -1; Dx <= 1; ++Dx)
                {
                    if ((!Dx && !Dy) || Map.RegionOf(X + Dx, Y + Dy) < 0) continue;
                    if (Dx && Dy && (Map.RegionOf(X + Dx, Y) < 0 || Map.RegionOf(X, Y + Dy) < 0)) continue;
                    const int Next = (Y + Dy) * N + X + Dx;
                    if (Closed[static_cast<std::size_t>(Next)] == Search) continue;
                    const float Distance = Dx && Dy ? Diagonal : 1.f;
                    float GradeCost = 1.f;
                    if (bPreferRamps)
                    {
                        const double Grade = (Map.GridHeightCm(X + Dx, Y + Dy) - Height) / (Distance * Map.GridCellCm());
                        // Match the normal ground-drive limit. Prefer a longer ramp once a direct climb begins to slow the chassis.
                        if (Grade >= 1.28) continue;
                        GradeCost += static_cast<float>(5. * std::max(0., Grade - 0.47));
                    }
                    const float Step = Distance * GradeCost * (Map.IsNearWall(X + Dx, Y + Dy) ? WallCost : 1.f);
                    const float G = Cost[static_cast<std::size_t>(Idx)] + Step;
                    if (Seen[static_cast<std::size_t>(Next)] == Search && G >= Cost[static_cast<std::size_t>(Next)]) continue;
                    Seen[static_cast<std::size_t>(Next)] = Search;
                    Cost[static_cast<std::size_t>(Next)] = G;
                    Parent[static_cast<std::size_t>(Next)] = Idx;
                    Heap.push_back({G + Estimate(Next), Next});
                    std::push_heap(Heap.begin(), Heap.end(), std::greater<>());
                }
        }
        if (!bFound) return false;

        Cells.clear();
        for (int Idx = Goal; Idx != Start && Idx >= 0; Idx = Parent[static_cast<std::size_t>(Idx)])
            Cells.push_back(Map.GridCellCenter(Idx % N, Idx / N));
        std::reverse(Cells.begin(), Cells.end());
        if (Cells.empty()) Cells.push_back(Map.GridCellCenter(Gx, Gy));
        if (Gx == GoalX && Gy == GoalY && Map.IsWalkable(To.X, To.Y)) Cells.back() = To;

        // From each anchor, walk on to the farthest cell still reachable in a straight, clear leg.
        const double Clearance = 0.3 * Map.GridCellCm();
        FVec Anchor = From;
        for (std::size_t I = 0; I < Cells.size();)
        {
            std::size_t J = I;
            while (J + 1 < Cells.size() && Map.IsWalkLineClear(Anchor, Cells[J + 1], Clearance, bPreferRamps)) ++J;
            Out.push_back(Cells[J]);
            Anchor = Cells[J];
            I = J + 1;
        }
        return true;
    }

private:
    static constexpr float Diagonal = 1.41421356f;
    static constexpr float WallCost = 1.6f;        // Per step onto a cell beside a blocked one.
    static constexpr float HeuristicWeight = 1.2f; // Trades at most a fifth of route length for a much smaller search.
    static constexpr int MaxExpansions = 800000;
    std::vector<float> Cost;
    std::vector<int> Parent;
    std::vector<uint32_t> Seen, Closed;
    uint32_t Search = 0;
    std::vector<std::pair<float, int>> Heap;
    std::vector<FVec> Cells;

    // Moves (Gx, Gy) to the closest walkable cell within Radius rings, in Region when it is not -1.
    static bool NearestInRegion(const FCanyonMap& Map, int& Gx, int& Gy, int Region, int Radius)
    {
        const auto Fits = [&](int X, int Y) { const int R = Map.RegionOf(X, Y); return R >= 0 && (Region < 0 || R == Region); };
        if (Fits(Gx, Gy)) return true;
        for (int R = 1; R <= Radius; ++R)
        {
            int BestX = 0, BestY = 0, BestD = 1 << 30;
            for (int Dy = -R; Dy <= R; ++Dy)
                for (int Dx = -R; Dx <= R; ++Dx)
                {
                    if (std::max(std::abs(Dx), std::abs(Dy)) != R || !Fits(Gx + Dx, Gy + Dy)) continue;
                    const int D = Dx * Dx + Dy * Dy;
                    if (D < BestD) { BestD = D; BestX = Gx + Dx; BestY = Gy + Dy; }
                }
            if (BestD < (1 << 30))
            {
                Gx = BestX;
                Gy = BestY;
                return true;
            }
        }
        return false;
    }
};

// --- Multi-Agent Canyon Match Environment --------------------------------------------------

struct FCanyonJumpTelemetry
{
    virtual ~FCanyonJumpTelemetry() = default;
    int Focal = -1;
    virtual void BeforeMove(const FCanyonMap&, const FCanyonMech&, const std::vector<FCanyonMech>&,
                            float, bool, double) {}
    virtual void AfterMove(const FCanyonMap&, const FCanyonMech&, const std::vector<FCanyonMech>&, double) {}
    virtual void Fired(const FCanyonMap&, const FCanyonMech&, const FCanyonMech&, int,
                       MechChassis::ERegion, const char*, double) {}
};

// Optional headless match telemetry. Implementations observe real inputs, applied commands and
// resolved impacts. The simulator owns all gameplay state; observers receive read-only views.
struct FCanyonFireTrace
{
    int Target = -1, FireChoice = -1, RequestedTarget = -1;
    bool bShotFallback = false;
    int DeferredGunTarget = -1;
    bool bRidgeAimOverride = false;
    const char* Gate = "reactor_offline";
    double ArmError = -1., TorsoError = -1., Tolerance = -1., HeatLimit = -1.;
    bool AllyAcrossArm = false, AllyAcrossTorso = false;
    unsigned PreLane = 0, PostLane = 0, PostBudget = 0;
    double OpticalSampleAge = -1.;
    const char* GroundAim = nullptr;
    uint64_t BlockedByAim = 0, BlockedByAlly = 0, WaitingForPpc = 0;
    uint64_t OutOfRange = 0, Recycling = 0;
};

class FCanyonArenaSim;
struct FCanyonMatchObserver
{
    virtual ~FCanyonMatchObserver() = default;
    virtual void OnCommand(const FCanyonArenaSim&, const FCanyonMech&, const FCanyonFireTrace&, const FTacticalAction&, const MechBot::FCommand&) = 0;
    virtual void OnPrecisionVolleyGate(const FCanyonMech&, bool, double) {}
    virtual void AfterMovement(const FCanyonArenaSim&, double) = 0;
    virtual void OnEmission(const FCanyonArenaSim&, const FCanyonMech&, int, ERegion, const char*, const TimberWolf::FEmission&, double) = 0;
    virtual void OnImpact(const FCanyonMech&, const FCanyonMech&, ERegion, double, double) = 0;
    virtual void OnResolvedImpact(const FCanyonMech& Shooter, const FCanyonMech& Victim, ERegion Region,
                                  double Damage, double Now, const FCanyonShotSource&)
    { OnImpact(Shooter, Victim, Region, Damage, Now); }
    virtual void OnWorldImpact(const FCanyonMech&, const FCanyonShotSource&, FVec, double, double) {}
};

// Optional opt-in poptart assist hook (default nullptr; zero impact unless explicitly attached).
struct FCanyonPoptartHook
{
    virtual ~FCanyonPoptartHook() = default;
    virtual void RefineCommand(const FCanyonArenaSim&, FCanyonMech&, const FTacticalAction&, MechBot::FCommand&, double) {}
    virtual void RefineTracedCommand(const FCanyonArenaSim& Sim, FCanyonMech& Mech, const FTacticalAction& Act,
                                     MechBot::FCommand& Cmd, const FCanyonFireTrace&, double Dt)
    { RefineCommand(Sim, Mech, Act, Cmd, Dt); }
    virtual int PreferredAirborneTarget(int) const { return -1; }
    virtual bool BuildClearToFire(const FCanyonArenaSim&, const FCanyonMech&, const MechBot::FCommand&, TimberWolf::FOnlineMounts&) { return false; }
};

struct FStepRewards
{
    std::array<float, kMaxMechs> TeamShared{};
    std::array<float, kMaxMechs> Individual{};
    std::array<float, kMaxMechs> Total{};
};

// Who a shot was meant for when it was emitted (see FCanyonMech::Precision*).
struct FPrecisionTag
{
    int Victim = -1;                 // intended victim, -1 when the pilot had no target (the shot still counts as direct damage)
    ERegion Region = ERegion::Hull;  // intended section
    bool bBeam = false;
    bool bTracked = true;            // false: an untracked weapon (autocannons, missiles), never measured
    bool bActive() const { return bTracked; }
};

// What one pilot can act on about the people around it, derived only from what its own team shares with it (see Sim.SquadPicture).
struct FCanyonSquadPicture
{
    int CoveringAllies = 0; // allies that personally see the target and hold a loaded in-range weapon or a locked indirect lane on it
    int LocalThreats = 0;   // known enemies within SquadRadiusCm of the pilot
    int NearbyAllies = 0;   // living, operational, combat-capable allies within NearbyAllyRadiusCm
    int Anchor = -1;        // the ally to regroup on, -1 when none is known
    FVec AnchorPosition{};
};

struct FCanyonTeamOrder
{
    int Focus = -1;
    std::array<int, kMaxMechs> RallyWing;
    std::array<bool, kMaxMechs> Press{};
    std::array<int, kMaxMechs> PressTarget;
    std::array<int, kMaxMechs> CoverWing;
    std::array<float, kMaxMechs> HoldCap;
    float PressFloor = .33f;

    FCanyonTeamOrder()
    {
        RallyWing.fill(-1);
        PressTarget.fill(-1);
        CoverWing.fill(-1);
        HoldCap.fill(1.f);
    }
};

class FCanyonArenaSim
{
public:
    static constexpr double PhysicsDt = 1. / 30.; // Fast 30 Hz physics + 120 Hz internal arsenal substeps
    static constexpr int ActionRepeat = 5;        // 6 Hz pilot tactical decision rate (0.166 s per RL step)

    FCanyonJumpTelemetry* JumpTelemetry = nullptr;
    // The live mirror checks the walker's actual sockets and the world's collision instead of the baked map.
    std::function<bool(int Shooter, int Mount, int Target)> LiveDirectFireLane;
    std::function<bool(FVec From, FVec To)> LiveTerrainSight;
    std::function<bool(int Viewer, int Ally)> LiveFriendlyHudCard;
    std::function<bool(int Viewer, int Ally)> LiveFriendlyHudMarker;
    FCanyonMatchObserver* MatchObserver = nullptr;
    FCanyonPoptartHook* PoptartHook = nullptr;

    // Radio mode per team (index = Team). Both default to Callouts; set after construction to ablate one side.
    std::array<ECanyonComms, 2> TeamComms{ECanyonComms::Callouts, ECanyonComms::Callouts};
    // Personal positioning per team so paired trials can run the same weights with either controller.
    std::array<bool, 2> BuildPositioning{true, true};
    // Gunnery mode per shooting team (index = Team): true keeps the aimed target and live section through an active beam or Gauss charge and
    // may release a charged Gauss together with a PPC that is about to be ready; false is the original per-tick gunner. The global flag
    // switches both teams at once. Precision damage is measured whichever way each side is set, so a side-swapped A/B can hold one fixed.
    bool bPrecisionGunnery = true;
    std::array<bool, 2> PrecisionGunnery{true, true};
    bool UsesPrecisionGunnery(int Team) const { return bPrecisionGunnery && PrecisionGunnery[static_cast<std::size_t>(Team & 1)]; }
    // v2 motor tactics per team (index = Team), off by default: jink timing, cover while cooling or recycling, re-peeking from the last
    // firing spot and searching last known positions, all in CanyonTacticsV2.inl. Doctrine holds that team's switches and numbers, and
    // is also what the v2 scripted pilot (CanyonTeacherV2.h) reads.
    std::array<bool, 2> TacticsV2{false, false};
    std::array<FCanyonDoctrine, 2> Doctrine{};
    std::array<FCanyonTeamOrder, 2> TeamOrders{};
    bool UsesTacticsV2(int Team) const { return TacticsV2[static_cast<std::size_t>(Team & 1)]; }
    const FCanyonDoctrine& DoctrineFor(int Team) const { return Doctrine[static_cast<std::size_t>(Team & 1)]; }
    static constexpr double CalloutIntervalSec = 1.0; // one packet per sender per second: its nearest personally seen enemy
    static constexpr double CalloutGridCm = 1000.;     // 10 m quantisation of the reported location
    static constexpr double CalloutFieldDot = 0.5;     // sender's sight-axis cone for a report (about +/-60 degrees)
    bool CommsOn(int Team) const { return TeamComms[static_cast<std::size_t>(Team & 1)] != ECanyonComms::Off; }
    static constexpr double SquadRadiusCm = 80000.;     // 800 m: local threats and anchor reach
    static constexpr double NearbyAllyRadiusCm = 60000.; // 600 m

    // Any online mount with ammunition, optionally one whose maximum range reaches RangeCm (negative: any distance).
    bool HasLoadedWeapon(const FCanyonMech& M, double RangeCm, bool bDirectOnly = false) const
    {
        const auto Online = M.OnlineMounts();
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto W = M.Arsenal.MountedWeapon(Mount);
            if (!W || !Online[static_cast<std::size_t>(Mount)] || M.Arsenal.Readout(Mount, true).Ammo == 0) continue;
            if (bDirectOnly && TimberWolf::IsGuidedRack(W)) continue;
            if (RangeCm >= 0. && RangeCm * 0.01 > TimberWolf::Weapons[static_cast<std::size_t>(*W)].MaxMeters) continue;
            return true;
        }
        return false;
    }

    // A wingman backs its mate on Target by one of two lanes, both requiring the radio. Direct: it personally sees the target and a loaded
    // weapon reaches it. Indirect: it holds a completed lock on a genuine contact (its own return or an R spot, so no direct sight needed)
    // with an online, loaded guided rack whose range window contains the target and a clear arc to it. A lock on something out of the
    // rack's window, or an empty rack, backs nobody.
    bool IsCoveringAlly(const FCanyonMech& Ally, int Target) const
    {
        if (Target < 0 || Target >= static_cast<int>(Mechs.size()) || !Ally.ReactorOnline() || !CommsOn(Ally.Team)) return false;
        const std::size_t E = static_cast<std::size_t>(Target);
        if (Mechs[E].Team == Ally.Team) return false;
        const FVec Known = Ally.DelayedEnemyPos[E];
        if (Ally.EnemySeenDirect[E] && HasLoadedWeapon(Ally, Length(Known - Ally.Eye()), true)) return true;
        if (Ally.LockedEnemyIdx != Target || Ally.MissileLockFraction < 0.99 || !(Ally.SensorContact[E] || Ally.EnemySpottedByAlly[E])) return false;
        const auto Online = Ally.OnlineMounts();
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto W = Ally.Arsenal.MountedWeapon(Mount);
            if (!W || !Online[static_cast<std::size_t>(Mount)] || Ally.Arsenal.Readout(Mount, true).Ammo == 0 ||
                !TimberWolf::WeaponDefinition(*W).Missile.bGuided)
                continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            const double RangeM = Length(Known - Ally.MuzzleOrigin(Mount)) * 0.01;
            if (RangeM < Spec.MinFullDamageMeters * 0.85 || RangeM > Spec.MaxMeters) continue;
            if (Map->ClearParabolicArc(Ally.MuzzleOrigin(Mount), Known + FVec{0., 0., 600.}, 3200.0)) return true;
        }
        return false;
    }

    bool HasReportedCover(const FCanyonMech& Self, const FCanyonMech& Ally, int Target) const
    {
        if (Target < 0 || Self.Team != Ally.Team || !Self.ReactorOnline() ||
            TeamComms[Self.Team & 1] != ECanyonComms::Callouts) return false;
        const auto& Call = Self.ReceivedCoverCalls[Ally.Index];
        return Call.Target == Target && SimTime - Call.Time <= CalloutIntervalSec;
    }

    // One voice packet per speaker per second. It may contain one visible opponent's coarse
    // location and one opponent the speaker can cover. A guided carrier can call coverage
    // from a genuine held lock. Cover names the target and the speaker's range band, without target coordinates.
    // Live supplies the current bot-speaker and powered-listener masks. Gym seats are bots.
    void BroadcastCallouts(uint32_t Speakers = ~uint32_t{0}, uint32_t Listeners = ~uint32_t{0})
    {
        for (auto& Viewer : Mechs)
            if (Listeners & (uint32_t{1} << Viewer.Index))
                for (const auto& Ally : Mechs)
                    if (SeesFriendlyMarker(Viewer, Ally))
                        Viewer.FriendlyFixes[Ally.Index] = {GroundMarker(Ally.Position), SimTime, true};
        for (auto& Sender : Mechs)
        {
            if (!(Speakers & (uint32_t{1} << Sender.Index)) || !Sender.ReactorOnline() ||
                TeamComms[Sender.Team & 1] != ECanyonComms::Callouts || SimTime < Sender.NextCalloutTime) continue;
            int Seen = -1;
            double Nearest = 1.e18;
            for (const auto& E : Mechs)
            {
                if (E.Team == Sender.Team || !Sender.EnemySeenDirect[E.Index]) continue;
                const FVec To = E.RegionCenter(ERegion::Hull) - Sender.Eye();
                const double Reach = Length(To);
                if (Reach < 1. || Dot(To * (1. / Reach), Direction(Sender.LegYaw + Sender.TorsoYaw, Sender.Pitch)) <= CalloutFieldDot) continue;
                const double Distance = Length2D(E.Position - Sender.Position);
                if (Distance < Nearest) { Nearest = Distance; Seen = E.Index; }
            }
            const int Locked = Sender.LockedEnemyIdx;
            const bool bGuidedCover = Locked >= 0 && Sender.MissileLockFraction >= .99 &&
                HasCurrentSensorContact(Sender, Locked) && IsCoveringAlly(Sender, Locked);
            const bool bCheckIn = SimTime >= Sender.NextPositionCall;
            if (Seen < 0 && !bGuidedCover && !bCheckIn) continue;
            int Cover = bGuidedCover ? Locked : -1;
            const auto Quantize = [](double Cm) { return std::round(Cm / CalloutGridCm) * CalloutGridCm; };
            FVec Report{};
            if (Seen >= 0)
            {
                const FVec P = Mechs[Seen].Position;
                Report = {Quantize(P.X), Quantize(P.Y), Quantize(P.Z)};
                if (Cover < 0 && HasLoadedWeapon(Sender, Length(P - Sender.Eye()), true)) Cover = Seen;
            }
            const int WorkingRangeM = Cover >= 0 ?
                100 * std::clamp(static_cast<int>(std::lround(Sender.ComputeLiveEffectiveRangeMeters() / 100.)), 1, 10) : 0;
            Sender.NextCalloutTime = SimTime + CalloutIntervalSec;
            FVec ReportedFeet{};
            if (bCheckIn)
            {
                Sender.NextPositionCall = SimTime + FriendlyCheckInSec;
                ReportedFeet = GroundMarker({std::round(Sender.Position.X / FriendlyGridCm) * FriendlyGridCm,
                    std::round(Sender.Position.Y / FriendlyGridCm) * FriendlyGridCm, 0.});
            }
            for (auto& Rx : Mechs)
            {
                if (Rx.Team != Sender.Team || Rx.Index == Sender.Index || !Rx.ReactorOnline() ||
                    !(Listeners & (uint32_t{1} << Rx.Index))) continue;
                auto& Fix = Rx.FriendlyFixes[Sender.Index];
                if (bCheckIn && !(Fix.bVisual && Fix.At == SimTime)) Fix = {ReportedFeet, SimTime, false};
                Rx.ReceivedCoverCalls[Sender.Index] = {Cover, SimTime, WorkingRangeM};
                if (Seen < 0 || Rx.EnemySeenDirect[Seen] || Rx.SensorContact[Seen] || Rx.EnemySpottedByAlly[Seen] ||
                    SimTime <= Rx.LastEnemySeenTime[Seen]) continue;
                Rx.DelayedEnemyPos[Seen] = Report;
                Rx.DelayedEnemyVel[Seen] = {};
                Rx.LastEnemySeenTime[Seen] = SimTime;
                Rx.LastTrackFromCallout[Seen] = true;
            }
        }
    }

    static constexpr double FriendlyMemorySec = 6.;
    static constexpr double FriendlyCheckInSec = 4.;
    static constexpr double FriendlyGridCm = 5000.; // a spoken 50 m square

    FVec GroundMarker(FVec Feet) const { return {Feet.X, Feet.Y, Map->FloorHeightCm(Feet.X, Feet.Y)}; }

    bool SeesFriendlyMarker(const FCanyonMech& Self, const FCanyonMech& Ally) const
    {
        if (!Self.ReactorOnline() || !Ally.Alive() || Ally.Index == Self.Index || Ally.Team != Self.Team) return false;
        if (!CommsOn(Self.Team))
        {
            const FVec Eye = Self.Eye(), Hull = Ally.RegionCenter(ERegion::Hull);
            if (!FCanyonCockpitView(Self.LegYaw + Self.TorsoYaw, Self.Pitch).Contains(Hull - Eye) ||
                !(LiveTerrainSight ? LiveTerrainSight(Eye, Hull) : Map->HasLineOfSight(Eye, Hull))) return false;
        }
        if (LiveFriendlyHudMarker) return LiveFriendlyHudMarker(Self.Index, Ally.Index);
        const double HalfHeight = .5 * MechChassis::BareShoulderHeight * Ally.ChassisScale;
        const FVec Center = Ally.Position + FVec{0., 0., HalfHeight};
        return FCanyonCockpitView(Self.LegYaw + Self.TorsoYaw, Self.Pitch).ShowsFriendlyCard(Center - Self.Eye(), HalfHeight, true);
    }

    std::optional<FCanyonMech::FFriendlyFix> FriendlyFix(const FCanyonMech& Self, const FCanyonMech& Ally) const
    {
        if (Self.Index == Ally.Index || Self.Team != Ally.Team) return {};
        if (SeesFriendlyMarker(Self, Ally)) return FCanyonMech::FFriendlyFix{GroundMarker(Ally.Position), SimTime, true};
        const auto& Last = Self.FriendlyFixes[Ally.Index];
        if ((Last.bVisual || CommsOn(Self.Team)) && Last.At >= 0. &&
            SimTime >= Last.At && SimTime - Last.At <= FriendlyMemorySec) return Last;
        return {};
    }

    // Both adapters call this after seating their own walkers at the actual, public drop.
    void RememberFriendlySpawns()
    {
        for (auto& Viewer : Mechs)
            for (const auto& Ally : Mechs)
                if (Viewer.Index != Ally.Index && Viewer.Team == Ally.Team)
                    Viewer.FriendlyFixes[Ally.Index] = {GroundMarker(Ally.Position), SimTime, false};
    }

    bool InLancePanel(const FCanyonMech& Self, const FCanyonMech& Ally) const
    {
        int Row = 0;
        for (const auto& Member : Mechs)
        {
            if (Member.Team != Self.Team || Member.Index == Self.Index) continue;
            if (Member.Index == Ally.Index) return true;
            if (++Row == 3) break;
        }
        return false;
    }

    // The first three lance rows always display whole-mech integrity. Other friendlies have
    // a world card on the crosshair or with Q. The silent-radio ablation also requires personal sight.
    std::optional<double> ReadAllyIntegrity(const FCanyonMech& Self, const FCanyonMech& Ally) const
    {
        if (Ally.Team != Self.Team || Ally.Index == Self.Index) return {};
        if (!CommsOn(Self.Team) && !SeesFriendlyMarker(Self, Ally)) return {};
        if (!InLancePanel(Self, Ally))
        {
            const double HalfHeightCm = .5 * MechChassis::BareShoulderHeight * Ally.ChassisScale;
            const FVec Center = Ally.Position + FVec{0., 0., HalfHeightCm};
            const bool Visible = LiveFriendlyHudCard ? LiveFriendlyHudCard(Self.Index, Ally.Index) :
                FCanyonCockpitView(Self.LegYaw + Self.TorsoYaw, Self.Pitch).ShowsFriendlyCard(Center - Self.Eye(), HalfHeightCm, false);
            if (!Visible) return {};
        }
        return .01 * std::nearbyint(Ally.Damage.GetIntegrityPercent());
    }

    double KnownAllyHealth(const FCanyonMech& Self, const FCanyonMech& Ally) const
    {
        return ReadAllyIntegrity(Self, Ally).value_or(.75);
    }

    // O(allies + enemies) per call with at most one arc test per locked ally; the sim calls it once per pilot per decision and only
    // while a pilot asks to retreat, so no per-tick all-pairs work.
    FCanyonSquadPicture SquadPicture(const FCanyonMech& Self, int Target) const
    {
        FCanyonSquadPicture Pic;
        const bool bShared = CommsOn(Self.Team);
        for (const auto& E : Mechs)
        {
            if (E.Team == Self.Team) continue;
            const std::size_t J = static_cast<std::size_t>(E.Index);
            const bool bKnown = Self.EnemySeenDirect[J] || Self.EnemySpottedByAlly[J] || SimTime - Self.LastEnemySeenTime[J] < 8.0;
            if (bKnown && Length2D(Self.DelayedEnemyPos[J] - Self.Position) <= SquadRadiusCm) ++Pic.LocalThreats;
        }
        double Best = 1.e18;
        for (const auto& A : Mechs)
        {
            if (A.Team != Self.Team || A.Index == Self.Index) continue;
            const bool bCovering = bShared && HasReportedCover(Self, A, Target);
            Pic.CoveringAllies += bCovering;
            const auto Fix = FriendlyFix(Self, A);
            if (!Fix) continue;
            const double Dist = Length2D(Fix->Position - Self.Position);
            if (Dist <= NearbyAllyRadiusCm) ++Pic.NearbyAllies;
            const double Health = KnownAllyHealth(Self, A);
            if (Dist > SquadRadiusCm || Health <= 0.2) continue;
            const double Score = Dist - (bCovering ? 30000. : 0.) - (Health > 0.6 ? 5000. : 0.);
            if (Score < Best) { Best = Score; Pic.Anchor = A.Index; Pic.AnchorPosition = Fix->Position; }
        }
        return Pic;
    }
    // A track known only from an ally's voice report (not a current direct sight, R spot or earlier own track refreshed since).
    bool IsRadioOnlyTrack(const FCanyonMech& Viewer, int EnemyIdx) const
    {
        return EnemyIdx >= 0 && EnemyIdx < static_cast<int>(Mechs.size()) && Viewer.LastTrackFromCallout[static_cast<std::size_t>(EnemyIdx)] &&
               !Viewer.EnemySeenDirect[static_cast<std::size_t>(EnemyIdx)] && !Viewer.EnemySpottedByAlly[static_cast<std::size_t>(EnemyIdx)];
    }

    explicit FCanyonArenaSim(const FCanyonMap* InMap, uint64_t Seed = 1,
                             const std::vector<FCuratedBuild>& InRoster = GetCurated2017Roster())
        : Map(InMap), Roster(InRoster), Rng(Seed) {}

    const std::vector<FCuratedBuild>& GetRoster() const { return Roster; }
    const std::vector<FCanyonMech>& GetMechs() const { return Mechs; }
    std::vector<FCanyonMech>& GetMechsMutable() { return Mechs; }
    double GetTime() const { return SimTime; }
    // Live adapter (RangeCanyonPilot): a game-side mirror whose mechs are copied from real walkers sets the clock it reads instead of
    // stepping. Nothing here simulates; Observe and TranslateTacticalAction just see the live match time.
    void SetLiveClock(double Seconds) { SimTime = Seconds; }
    // Study tools only: play the current match to a different time limit (ResetMatch restores 150 s close / 210 s drop).
    void SetMatchSeconds(double Seconds) { MaxMatchSeconds = Seconds; }
    int GetTeamSize() const { return TeamSize; }
    const FCanyonMap& GetMap() const { return *Map; }

    // A sensor icon gives a position on the battlegrid. It cannot reveal an airborne
    // target's altitude through a ridge or supply a vertical lead on reacquisition.
    void SampleContact(FCanyonMech& Viewer, const FCanyonMech& Target, double Now, double SampleDt) const
    {
        const int J = Target.Index;
        if (Viewer.EnemySeenDirect[J])
            Viewer.SampleEnemyTrack(J, Target.Position, Now, SampleDt, false, Target.LegYaw, Target.TorsoYaw, true);
        else if (Viewer.SensorContact[J] || Viewer.EnemySpottedByAlly[J])
        {
            const FVec Marker{Target.Position.X, Target.Position.Y, Map->FloorHeightCm(Target.Position.X, Target.Position.Y)};
            Viewer.SampleEnemyTrack(J, Marker, Now, SampleDt, true);
        }
    }

    // The target panel draws separate coloured surfaces for remaining front armour and structure.
    // Absolute armour allocated to a custom fit never appears in that readout.
    static float ScannedFrontCondition(const FCanyonMech& Enemy, ERegion Region)
    {
        if (Enemy.Damage.IsDisabled(Region)) return 0.f;
        return .5f * (Enemy.Damage.GetArmorFraction(Region, false) + Enemy.Damage.GetStructureFraction(Region));
    }

    static int ScannedAimChoice(const FCanyonMech& Enemy, bool bLight)
    {
        const auto& Damage = Enemy.Damage;
        const bool LeftLeg = !Damage.IsDisabled(ERegion::LeftLeg), RightLeg = !Damage.IsDisabled(ERegion::RightLeg);
        const bool LeftTorso = !Damage.IsDisabled(ERegion::LeftTorso), RightTorso = !Damage.IsDisabled(ERegion::RightTorso);
        if (!LeftLeg || !RightLeg || !LeftTorso || !RightTorso || Damage.GetArmorFraction(ERegion::Hull, false) <= 0.f)
        {
            int Choice = 0;
            float Best = ScannedFrontCondition(Enemy, ERegion::Hull);
            if (LeftLeg != RightLeg)
            {
                const float Leg = ScannedFrontCondition(Enemy, LeftLeg ? ERegion::LeftLeg : ERegion::RightLeg);
                if (Leg < Best) { Choice = 2; Best = Leg; }
            }
            if (!bLight && LeftTorso != RightTorso &&
                ScannedFrontCondition(Enemy, LeftTorso ? ERegion::LeftTorso : ERegion::RightTorso) < Best) return 1;
            return Choice;
        }
        if (!bLight && (Damage.GetArmorFraction(ERegion::LeftTorso, false) <= 0.f ||
                        Damage.GetArmorFraction(ERegion::RightTorso, false) <= 0.f)) return 1;
        return bLight ? 2 : 0;
    }

    // The pilot's own selected contact while its own operational sensors hold a genuine return on it (personal R-grade return or an
    // allied R spot). This is the UE IsSensorContact: only then does the pilot's OWN TargetScan advance, and only then may it read it.
    bool HasCurrentSensorContact(const FCanyonMech& Viewer, int EnemyIdx) const
    {
        return EnemyIdx >= 0 && EnemyIdx < static_cast<int>(Mechs.size()) && Viewer.ReactorOnline() &&
               Viewer.SelectedHudContact() == EnemyIdx &&
               Mechs[static_cast<std::size_t>(EnemyIdx)].Alive() &&
               (Viewer.SensorContact[static_cast<std::size_t>(EnemyIdx)] || Viewer.EnemySpottedByAlly[static_cast<std::size_t>(EnemyIdx)]);
    }

    bool HasIdentifiedContact(const FCanyonMech& Viewer, int EnemyIdx) const
    {
        if (!HasCurrentSensorContact(Viewer, EnemyIdx)) return false;
        const auto& Scan = Viewer.Scans[static_cast<std::size_t>(EnemyIdx)];
        return Scan.ContactLevel >= 3 || Scan.HasReadout(true);
    }

    bool HasScannedPaperdoll(const FCanyonMech& Viewer, int EnemyIdx) const
    {
        return HasCurrentSensorContact(Viewer, EnemyIdx) && Viewer.Scans[static_cast<std::size_t>(EnemyIdx)].HasReadout(true);
    }

    void ResetMatch(int InTeamSize = 2, bool bCloseBowl = true,
                    const std::vector<int>* ExplicitBuildIndices = nullptr,
                    const MechBot::FSkill& Skill = MechBot::FSkill::Elite(),
                    const std::array<FCanyonSpawnPoint, 2>* DuelSpawns = nullptr)
    {
        const int Size = std::clamp(InTeamSize, 1, kMaxTeamSize);
        std::vector<FCanyonSpawnPoint> SpawnsA, SpawnsB;
        Map->SampleTeamSpawns(Rng, Size, bCloseBowl, SpawnsA, SpawnsB);
        if (Size == 1 && DuelSpawns)
        {
            SpawnsA.front() = (*DuelSpawns)[0];
            SpawnsB.front() = (*DuelSpawns)[1];
        }
        ResetMatchAtSpawns(Size, bCloseBowl ? 150. : 210., ExplicitBuildIndices, Skill, SpawnsA, SpawnsB);
    }

    bool ResetSkirmishMatch(int Size, uint64_t Seed, const std::vector<int>* BuildIndices = nullptr,
                            const MechBot::FSkill& Skill = MechBot::FSkill::Elite())
    {
        std::vector<FCanyonSpawnPoint> SpawnsA, SpawnsB;
        if (!Map->TrySkirmishSpawns(Size, Seed, SpawnsA, SpawnsB)) return false;
        ResetMatchAtSpawns(Size, 210., BuildIndices, Skill, SpawnsA, SpawnsB);
        return true;
    }

private:
    void ResetMatchAtSpawns(int Size, double Seconds, const std::vector<int>* ExplicitBuildIndices,
                            const MechBot::FSkill& Skill, const std::vector<FCanyonSpawnPoint>& SpawnsA,
                            const std::vector<FCanyonSpawnPoint>& SpawnsB)
    {
        TeamSize = Size;
        const int TotalMechs = 2 * TeamSize;
        SimTime = 0.;
        TeamOrders = {};
        MaxMatchSeconds = Seconds;
        Projectiles.clear();
        Missiles.clear();
        Mechs.resize(static_cast<std::size_t>(TotalMechs));

        // Without an explicit lineup, 8v8 and 12v12 sides each draw the shared balanced mix (2/2/2/2 and 3/3/3/3 per weight class) from
        // the whole roster; an explicit list still allows any specialised lineup, and other sizes draw freely as before.
        std::vector<int> Balanced;
        if (!ExplicitBuildIndices && (TeamSize == 8 || TeamSize == 12))
        {
            auto TeamA = DrawBalancedCanyonTeam(Roster, static_cast<int>(Roster.size()), TeamSize, Rng);
            auto TeamB = DrawBalancedCanyonTeam(Roster, static_cast<int>(Roster.size()), TeamSize, Rng);
            if (!TeamA.empty() && !TeamB.empty())
            {
                Balanced = std::move(TeamA);
                Balanced.insert(Balanced.end(), TeamB.begin(), TeamB.end());
            }
        }

        for (int I = 0; I < TotalMechs; ++I)
        {
            const int Team = I < TeamSize ? 0 : 1;
            const int Slot = Team == 0 ? I : (I - TeamSize);
            const auto& Spawn = Team == 0 ? SpawnsA[static_cast<std::size_t>(Slot)] : SpawnsB[static_cast<std::size_t>(Slot)];
            int BuildIdx = 0;
            if (ExplicitBuildIndices && I < static_cast<int>(ExplicitBuildIndices->size()))
                BuildIdx = std::clamp((*ExplicitBuildIndices)[static_cast<std::size_t>(I)], 0, static_cast<int>(Roster.size()) - 1);
            else if (!Balanced.empty())
                BuildIdx = Balanced[static_cast<std::size_t>(I)];
            else
                BuildIdx = static_cast<int>(Rng.Next() % Roster.size());

            Mechs[static_cast<std::size_t>(I)].Init(
                I, Team, Roster[static_cast<std::size_t>(BuildIdx)],
                Spawn.Location, Spawn.Yaw, Skill, Rng.Next(),
                Map ? Map->Geometry.get() : nullptr);
        }
        RememberFriendlySpawns();
        UpdateSensorsAndPerception(0.);
    }

public:
    bool IsDone() const
    {
        if (SimTime >= MaxMatchSeconds) return true;
        int AliveA = 0, AliveB = 0;
        for (const auto& M : Mechs)
        {
            if (!M.Alive()) continue;
            if (M.Team == 0) ++AliveA;
            else ++AliveB;
        }
        return AliveA == 0 || AliveB == 0;
    }

    // Returns 0 for Team A win, 1 for Team B win, -1 for draw/tiebreak
    int WinningTeam() const
    {
        int AliveA = 0, AliveB = 0;
        double DmgA = 0., DmgB = 0.;
        for (const auto& M : Mechs)
        {
            if (M.Team == 0) { AliveA += M.Alive() ? 1 : 0; DmgA += M.EnemyDamageDealt; }
            else             { AliveB += M.Alive() ? 1 : 0; DmgB += M.EnemyDamageDealt; }
        }
        if (AliveA > 0 && AliveB == 0) return 0;
        if (AliveB > 0 && AliveA == 0) return 1;
        if (AliveA != AliveB) return AliveA > AliveB ? 0 : 1;
        if (std::abs(DmgA - DmgB) > 15.) return DmgA > DmgB ? 0 : 1;
        return -1;
    }

    // The 92 legacy channels are followed by the identified primary contact tonnage.
    void Observe(int MechIdx, float* OutObs) const
    {
        std::fill(OutObs, OutObs + kObsDim, 0.f);
        if (MechIdx < 0 || MechIdx >= static_cast<int>(Mechs.size())) return;
        const auto& Self = Mechs[static_cast<std::size_t>(MechIdx)];
        if (!Self.Alive()) return;

        int K = 0;
        const auto Sinks = Self.HeatSinks();
        const double TopFwd = std::max(100., Self.Drive.Forward);

        // [0..17] Self Chassis, Kinematics, Heat & 8-Region Health (18 floats)
        OutObs[K++] = static_cast<float>(std::clamp(Self.Speed / TopFwd, -1., 1.));
        OutObs[K++] = static_cast<float>(Self.TorsoYaw / std::max(1.f, Self.YawAxis.TorsoLimit));
        OutObs[K++] = static_cast<float>(Self.Pitch / 35.f);
        OutObs[K++] = static_cast<float>((Self.WeaponYaw - Self.TorsoYaw) / 35.f);
        OutObs[K++] = static_cast<float>(std::clamp(Self.Arsenal.Heat / std::max(1., Sinks.Capacity), 0., 1.5));
        OutObs[K++] = static_cast<float>(Sinks.CoolingPerSecond / 5.0);
        OutObs[K++] = Self.ReactorOnline() ? 1.f : 0.f;
        OutObs[K++] = static_cast<float>(Self.JetFuel);
        OutObs[K++] = static_cast<float>(Self.Build.Loadout.Chassis().MaxTons / 100.0);
        OutObs[K++] = static_cast<float>(TopFwd / 4500.0);
        for (const ERegion R : MechChassis::AllRegions) // 8 floats
        {
            const auto& H = Self.Damage.GetHealth(R);
            const auto& Def = Self.Damage.Definition().Regions[MechChassis::ToIndex(R)];
            const float MaxHP = std::max(1.f, Def.MaxFrontArmor() + Def.MaxStructure);
            OutObs[K++] = H.Structure > 0.f ? (H.FrontArmor + H.Structure) / MaxHP : 0.f;
        }

        // [18..29] Loadout / Weapon-Role Card & Readiness (12 floats)
        double LongReady = 0., MidReady = 0., ShortReady = 0., LrmReady = 0.;
        double OptRangeWeighted = 0., DpsSum = 0.;
        bool bHasGauss = false, bGaussCharged = false;
        const auto Online = Self.OnlineMounts();
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const auto W = Self.Arsenal.MountedWeapon(M);
            if (!W || !Online[static_cast<std::size_t>(M)]) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            const auto Read = Self.Arsenal.Readout(M, true);
            if (Read.Ammo == 0) continue;
            const double Dmg = WeaponShotDamage(Spec, Def);
            const double Dps = Dmg / std::max(0.1, Spec.Burn + Spec.Cooldown);
            const double ReadyScale = Read.State == TimberWolf::EMountState::Ready ? 1.0 : (1.0 - 0.7 * Read.Cooldown);
            OptRangeWeighted += Dps * Spec.OptimalMeters;
            DpsSum += Dps;
            if (Def.Missile.bGuided) LrmReady += Dps * ReadyScale;
            else if (Spec.OptimalMeters >= 500.) LongReady += Dps * ReadyScale;
            else if (Spec.OptimalMeters >= 260.) MidReady += Dps * ReadyScale;
            else ShortReady += Dps * ReadyScale;
            if (Def.Projectile.Charge > 0.)
            {
                bHasGauss = true;
                bGaussCharged |= Self.Arsenal.Cycles[static_cast<std::size_t>(M)].bAtFullCharge;
            }
        }
        OutObs[K++] = static_cast<float>(LongReady / 15.0);
        OutObs[K++] = static_cast<float>(MidReady / 20.0);
        OutObs[K++] = static_cast<float>(ShortReady / 25.0);
        OutObs[K++] = static_cast<float>(LrmReady / 15.0);
        OutObs[K++] = static_cast<float>((DpsSum > 0. ? OptRangeWeighted / DpsSum : 270.) / 800.0);
        OutObs[K++] = Self.Build.bHighMounts ? 1.f : 0.f;
        OutObs[K++] = static_cast<float>(Self.EffectiveShieldSide());
        OutObs[K++] = bHasGauss ? 1.f : 0.f;
        OutObs[K++] = bGaussCharged ? 1.f : 0.f;
        OutObs[K++] = static_cast<float>(Self.MissileLockFraction);
        // Objective bearing & distance (Theta central Canyon control)
        const FVec ToTheta = Map->ThetaObjective() - Self.Position;
        OutObs[K++] = static_cast<float>(DeltaAngle(Self.LegYaw, YawOf(ToTheta)) / 180.0);
        OutObs[K++] = static_cast<float>(std::clamp(Length2D(ToTheta) / 100000.0, 0., 1.5));

        // [30..45] Canyon Local Terrain Walkability & Ridge Cover Lidar (16 floats: 8 bearings around LegYaw)
        const FVec EyePos = Self.Eye();
        for (int Ray = 0; Ray < 8; ++Ray)
        {
            const double WorldAng = Self.LegYaw + Ray * 45.0;
            const FVec Dir = Direction(WorldAng, 0.);
            const FVec PNear = Self.Position + Dir * 3200.; // 32m step
            const FVec PFar = Self.Position + Dir * 7500.;  // 75m ridge check
            const bool bClear = Map->IsWalkable(PNear.X, PNear.Y) && Map->IsWalkable(PFar.X, PFar.Y);
            const double CrestRelEye = (Map->CoverHeightCm(PNear.X, PNear.Y) - EyePos.Z) / 1500.0;
            OutObs[K++] = bClear ? 1.f : -1.f;
            OutObs[K++] = static_cast<float>(std::clamp(CrestRelEye, -1.5, 1.5));
        }

        // [46..66] Allied Lance Block (3 allies x 7 floats = 21 floats): the three nearest living wingmen, so in a large battle the slots
        // describe the pilots that matter now instead of the first roster entries.
        const int AllyFocusEnemy = AlliedFocusTarget(Self);
        std::array<FVec, kMaxMechs> SlotPositions{};
        std::array<int, 3> Slots{-1, -1, -1};
        std::array<double, 3> SlotDist{1.e18, 1.e18, 1.e18};
        for (const auto& Other : Mechs)
        {
            const auto Fix = FriendlyFix(Self, Other);
            if (!Fix) continue;
            SlotPositions[Other.Index] = Fix->Position;
            double D = Length2D(Fix->Position - Self.Position);
            int Id = Other.Index;
            for (int S = 0; S < 3; ++S)
                if (D < SlotDist[static_cast<std::size_t>(S)])
                {
                    std::swap(D, SlotDist[static_cast<std::size_t>(S)]);
                    std::swap(Id, Slots[static_cast<std::size_t>(S)]);
                }
        }
        const FVec LookDir = Direction(Self.LegYaw + Self.TorsoYaw, 0.);
        const FVec MoveBack = Direction(Self.LegYaw + 180., 0.);
        for (int AllySlot = 0; AllySlot < 3; ++AllySlot)
        {
            if (Slots[static_cast<std::size_t>(AllySlot)] < 0) continue;
            const auto& Other = Mechs[static_cast<std::size_t>(Slots[static_cast<std::size_t>(AllySlot)])];
            const int Base = K + AllySlot * 7;
            const FVec Rel = SlotPositions[Other.Index] - Self.Position;
            const double Dist = std::max(1., Length2D(Rel));
            const FVec Unit = Rel * (1. / Dist);
            const bool bInFireCone = Dist < 35000. && Dot(Unit, LookDir) > 0.94;
            const bool bBlockingBack = Dist < 3200. && Dot(Unit, MoveBack) > 0.70;
            OutObs[Base + 0] = 1.f;
            OutObs[Base + 1] = static_cast<float>(std::clamp(Dist / 80000., 0., 1.5));
            OutObs[Base + 2] = static_cast<float>(DeltaAngle(Self.LegYaw + Self.TorsoYaw, YawOf(Rel)) / 180.0);
            OutObs[Base + 3] = static_cast<float>(KnownAllyHealth(Self, Other));
            OutObs[Base + 4] = bInFireCone ? 1.f : 0.f;
            OutObs[Base + 5] = bBlockingBack ? 1.f : 0.f;
            OutObs[Base + 6] = CommsOn(Self.Team) && Self.ReactorOnline() && Other.SharedSelection >= 0 ? 1.f : 0.f;
        }
        K += 21;

        // [67..91] Primary & Secondary Enemy Contacts (17 floats Primary + 8 floats Secondary = 25 floats -> total 92!)
        const int PrimaryIdx = ChoosePrimaryObservedEnemy(Self, AllyFocusEnemy);
        if (PrimaryIdx >= 0)
        {
            const auto& Enemy = Mechs[static_cast<std::size_t>(PrimaryIdx)];
            const FVec EstPos = Self.DelayedEnemyPos[static_cast<std::size_t>(PrimaryIdx)];
            const FVec EstVel = Self.DelayedEnemyVel[static_cast<std::size_t>(PrimaryIdx)];
            const FVec Rel = EstPos - Self.Position;
            const double Dist = std::max(100., Length2D(Rel));
            OutObs[K + 0] = Self.EnemySeenDirect[static_cast<std::size_t>(PrimaryIdx)] ? 1.f : 0.f;
            OutObs[K + 1] = Self.EnemySpottedByAlly[static_cast<std::size_t>(PrimaryIdx)] ? 1.f : 0.f;
            OutObs[K + 2] = (PrimaryIdx == AllyFocusEnemy) ? 1.f : 0.f;
            OutObs[K + 3] = static_cast<float>(std::clamp((SimTime - Self.LastEnemySeenTime[static_cast<std::size_t>(PrimaryIdx)]) / 10.0, 0., 1.5));
            OutObs[K + 4] = static_cast<float>(std::clamp(Dist / 100000.0, 0., 1.5));
            OutObs[K + 5] = static_cast<float>(DeltaAngle(Self.LegYaw + Self.TorsoYaw, YawOf(Rel)) / 180.0);
            OutObs[K + 6] = static_cast<float>(std::clamp((EstPos.Z - Self.Position.Z) / 8000.0, -1., 1.));
            OutObs[K + 7] = static_cast<float>(std::clamp(EstVel.X / 4000.0, -1., 1.));
            OutObs[K + 8] = static_cast<float>(std::clamp(EstVel.Y / 4000.0, -1., 1.));
            // The selected contact's completed scan shows the front and inner damage colours.
            const bool bPaperdollKnown = HasScannedPaperdoll(Self, PrimaryIdx);
            for (int R = 0; R < 8; ++R)
                OutObs[K + 9 + R] = bPaperdollKnown ? ScannedFrontCondition(Enemy, MechChassis::AllRegions[R]) : .75f;
        }
        K += 17;

        // Secondary enemy summary (nearest other live/known threat, 8 floats -> K reaches 92)
        int SecIdx = -1;
        double BestSecDist = 1.e18;
        for (const auto& E : Mechs)
        {
            if (E.Team == Self.Team || E.Index == PrimaryIdx) continue;
            if (SimTime - Self.LastEnemySeenTime[static_cast<std::size_t>(E.Index)] > 12.0) continue;
            const double D = Length2D(Self.DelayedEnemyPos[static_cast<std::size_t>(E.Index)] - Self.Position);
            if (D < BestSecDist) { BestSecDist = D; SecIdx = E.Index; }
        }
        if (SecIdx >= 0)
        {
            const auto& E2 = Mechs[static_cast<std::size_t>(SecIdx)];
            const FVec Rel2 = Self.DelayedEnemyPos[static_cast<std::size_t>(SecIdx)] - Self.Position;
            const bool bSecIdentified = HasIdentifiedContact(Self, SecIdx);
            const bool bSecPaperdoll = HasScannedPaperdoll(Self, SecIdx);
            OutObs[K + 0] = Self.EnemySeenDirect[static_cast<std::size_t>(SecIdx)] ? 1.f : 0.f;
            OutObs[K + 1] = Self.EnemySpottedByAlly[static_cast<std::size_t>(SecIdx)] ? 1.f : 0.f;
            OutObs[K + 2] = static_cast<float>(std::clamp(Length2D(Rel2) / 100000.0, 0., 1.5));
            OutObs[K + 3] = static_cast<float>(DeltaAngle(Self.LegYaw + Self.TorsoYaw, YawOf(Rel2)) / 180.0);
            OutObs[K + 4] = bSecIdentified ? static_cast<float>(E2.Build.Loadout.Chassis().MaxTons / 100.0) : 0.f;
            OutObs[K + 5] = bSecPaperdoll ? static_cast<float>(E2.Damage.GetStructureFraction(ERegion::Hull)) : 0.75f;
            OutObs[K + 6] = (SecIdx == AllyFocusEnemy) ? 1.f : 0.f;
            OutObs[K + 7] = 1.f;
        }
        K += 8;

        // [92] Primary Enemy Chassis Tonnage with explicit unknown (0.f) before HUD identification (1 float -> kObsDim = 93)
        OutObs[K++] = HasIdentifiedContact(Self, PrimaryIdx) ?
            static_cast<float>(Mechs[static_cast<std::size_t>(PrimaryIdx)].Build.Loadout.Chassis().MaxTons / 100.0) : 0.f;

        // [93..98] Squad support (kObsDim = 99): covering allies /3, local known threats /4, nearby living allies /4, bearing to the
        // anchor (relative to the legs) /180, anchor distance /800 m, has-anchor.
        const FCanyonSquadPicture Picture = SquadPicture(Self, PrimaryIdx);
        OutObs[K++] = static_cast<float>(std::min(Picture.CoveringAllies, 3)) / 3.f;
        OutObs[K++] = static_cast<float>(std::min(Picture.LocalThreats, 4)) / 4.f;
        OutObs[K++] = static_cast<float>(std::min(Picture.NearbyAllies, 4)) / 4.f;
        if (Picture.Anchor >= 0)
        {
            const FVec ToAnchor = Picture.AnchorPosition - Self.Position;
            OutObs[K++] = static_cast<float>(DeltaAngle(Self.LegYaw, YawOf(ToAnchor)) / 180.0);
            OutObs[K++] = static_cast<float>(std::clamp(Length2D(ToAnchor) / SquadRadiusCm, 0., 1.));
            OutObs[K++] = 1.f;
        }
        else
            K += 3;
    }

    // Advance ActionRepeat physics frames (0.166 s) executing each pilot's tactical action through
    // Switchyard's humanized motor/aim/arsenal controller and return shaped MAPPO team + individual rewards.
    FStepRewards Step(const std::vector<FTacticalAction>& Actions)
    {
        FStepRewards Rewards{};
        const int N = static_cast<int>(Mechs.size());
        std::array<double, kMaxMechs> PrevEnemyDmg{}, PrevFriendlyDmg{}, PrevHullTaken{}, PrevShieldTaken{};
        std::array<double, kMaxMechs> PrevFocusDmg{}, PrevSpotDmg{}, PrevBlockSec{}, PrevOnSection{};
        std::array<int, kMaxMechs> PrevKills{}, PrevShutdowns{};

        for (int I = 0; I < N; ++I)
        {
            const auto& M = Mechs[static_cast<std::size_t>(I)];
            PrevEnemyDmg[I] = M.EnemyDamageDealt;
            PrevFriendlyDmg[I] = M.FriendlyDamageDealt;
            PrevHullTaken[I] = M.DamageTakenHull;
            PrevShieldTaken[I] = M.DamageTakenShield;
            PrevFocusDmg[I] = M.FocusFireDamageDealt;
            PrevOnSection[I] = M.PrecisionOnSectionDamage;
            PrevSpotDmg[I] = M.SpotAssistDamage;
            PrevBlockSec[I] = M.BlockedAllyLaneSeconds;
            PrevKills[I] = M.Kills;
            PrevShutdowns[I] = M.Shutdowns;
        }

        const bool bWasDone = IsDone();
        for (int Sub = 0; Sub < ActionRepeat && !IsDone(); ++Sub)
        {
            StepSinglePhysicsTick(Actions, PhysicsDt);
        }

        // Compute dense tactical + cooperative team rewards
        std::array<double, 2> TeamDeltaDmg{0., 0.}, TeamDeltaTaken{0., 0.};
        for (int I = 0; I < N; ++I)
        {
            const auto& M = Mechs[static_cast<std::size_t>(I)];
            const double Dealt = M.EnemyDamageDealt - PrevEnemyDmg[I];
            const double Taken = (M.DamageTakenHull - PrevHullTaken[I]) + 0.55 * (M.DamageTakenShield - PrevShieldTaken[I]);
            TeamDeltaDmg[M.Team] += Dealt;
            TeamDeltaTaken[M.Team] += Taken;
        }

        const bool bNowDone = !bWasDone && IsDone();
        const int Winner = bNowDone ? WinningTeam() : -1;

        for (int I = 0; I < N; ++I)
        {
            const auto& M = Mechs[static_cast<std::size_t>(I)];
            const int T = M.Team;
            const int EnemyT = 1 - T;

            // Team shared objective: out-trade opponent lance & win match
            // The shared trade sums every pilot's damage, so a large team's per-step share grows with its size: scale it back to the 2v2
            // level (2 / TeamSize) above four a side. Terminal win/loss and the individual terms keep their scale.
            const double TradeScale = TeamSize > 4 ? 2.0 / static_cast<double>(TeamSize) : 1.0;
            double TeamR = 0.018 * TradeScale * (TeamDeltaDmg[T] - 0.85 * TeamDeltaTaken[T]);
            if (bNowDone)
            {
                if (Winner == T) TeamR += 4.0;
                else if (Winner == EnemyT) TeamR -= 4.0;
            }

            // Individual pilot craftsmanship & lance etiquette
            const double Dealt = M.EnemyDamageDealt - PrevEnemyDmg[I];
            const double Focus = M.FocusFireDamageDealt - PrevFocusDmg[I];
            const double Spot = M.SpotAssistDamage - PrevSpotDmg[I];
            const double Friendly = M.FriendlyDamageDealt - PrevFriendlyDmg[I];
            const double Blocked = M.BlockedAllyLaneSeconds - PrevBlockSec[I];
            const double ShieldTanked = M.DamageTakenShield - PrevShieldTaken[I];
            const int NewKills = M.Kills - PrevKills[I];
            const int NewShut = M.Shutdowns - PrevShutdowns[I];

            // Balanced large-team training only (8v8, 12v12): a pinpoint bonus of 5% of the personal damage weight on the health that landed on
            // the section this pilot meant to hit during THIS step. No accuracy fraction, no waiting or missed-shot penalty.
            const double OnSection = (TeamSize == 8 || TeamSize == 12) ? M.PrecisionOnSectionDamage - PrevOnSection[I] : 0.;
            double IndR =
                0.0006 * OnSection +
                0.012 * Dealt +
                0.010 * Focus +        // Concentrating fire on allied-called target
                0.008 * Spot +         // Holding R-spot for teammates / LRM support
                0.004 * ShieldTanked + // Spreading incoming fire onto shield arms/side torsos
                0.75 * NewKills -
                0.085 * Friendly -     // Never shoot through a friendly mech!
                0.35 * Blocked -       // Keep allied firing & reverse lanes clear!
                0.45 * NewShut;        // Respect heat ceiling!

            Rewards.TeamShared[I] = static_cast<float>(TeamR);
            Rewards.Individual[I] = static_cast<float>(IndR);
            Rewards.Total[I] = static_cast<float>(0.60 * TeamR + 0.40 * IndR);
        }
        return Rewards;
    }

    int AlliedFocusTarget(const FCanyonMech& Self) const
    {
        if (!CommsOn(Self.Team) || !Self.ReactorOnline()) return -1;
        // Each wingman's published selection (a genuine live return) is one vote. A vote counts only for an enemy this pilot also knows,
        // so the result is always something it can act on. Most votes wins; ties go to the enemy nearest this pilot, never to a roster slot.
        std::array<int, kMaxMechs> Votes{};
        for (const auto& Ally : Mechs)
        {
            if (Ally.Team != Self.Team || Ally.Index == Self.Index || Ally.SharedSelection < 0) continue;
            const std::size_t E = static_cast<std::size_t>(Ally.SharedSelection);
            if (Self.EnemySeenDirect[E] || Self.EnemySpottedByAlly[E] || SimTime - Self.LastEnemySeenTime[E] < 8.0) ++Votes[E];
        }
        int Best = -1;
        double BestDist = 1.e18;
        for (int E = 0; E < static_cast<int>(Mechs.size()); ++E)
        {
            if (!Votes[static_cast<std::size_t>(E)]) continue;
            const double D = Length2D(Self.DelayedEnemyPos[static_cast<std::size_t>(E)] - Self.Position);
            if (Best < 0 || Votes[static_cast<std::size_t>(E)] > Votes[static_cast<std::size_t>(Best)] ||
                (Votes[static_cast<std::size_t>(E)] == Votes[static_cast<std::size_t>(Best)] && D < BestDist))
            {
                Best = E;
                BestDist = D;
            }
        }
        return Best;
    }

    int SelectTargetForAction(const FCanyonMech& Self, int Choice, int AllyFocus, bool bDirectOnly = false) const
    {
        const auto& D = DoctrineFor(Self.Team);
        const bool ScoreTrack = Choice == 2 && UsesTacticsV2(Self.Team) && D.bHoldTrack;
        if (Choice == 2 && UsesTacticsV2(Self.Team) && D.bDamageTargets)
        {
            const int Target = SelectDamageTargetV2(Self, AllyFocus, bDirectOnly);
            return ScoreTrack ? PreferUsableTrack(Self, Target, AllyFocus) : Target;
        }
        if (Choice == 1 && AllyFocus >= 0 &&
            (Self.EnemySeenDirect[AllyFocus] || (!bDirectOnly &&
             (Self.EnemySpottedByAlly[AllyFocus] || SimTime - Self.LastEnemySeenTime[AllyFocus] < 8.0))))
            return AllyFocus;

        int Best = -1;
        double BestScore = -1.e18;
        for (const auto& E : Mechs)
        {
            if (E.Team == Self.Team) continue;
            const bool bDirect = Self.EnemySeenDirect[E.Index];
            if (bDirectOnly && !bDirect) continue;
            const bool bSpot = Self.EnemySpottedByAlly[E.Index];
            const double Age = SimTime - Self.LastEnemySeenTime[E.Index];
            if (!bDirect && !bSpot && Age > 12.0) continue;

            const double DistM = Length2D(Self.DelayedEnemyPos[E.Index] - Self.Position) * 0.01;
            double Score = -DistM + (bDirect ? 250. : 0.) + (bSpot ? 100. : 0.);
            if (Choice == 2 && HasScannedPaperdoll(Self, E.Index))
                Score += (1.0 - E.Damage.GetStructureFraction(ERegion::Hull)) * 400.0;
            else if (Choice == 3 && bDirect)
                Score += 500.0;
            if (E.Index == AllyFocus) Score += 120.0;
            if (Score > BestScore) { BestScore = Score; Best = E.Index; }
        }
        return ScoreTrack ? PreferUsableTrack(Self, Best, AllyFocus) : Best;
    }

#include "CanyonTacticsV2.inl"

    // Refine only this pilot's movement, using its weapons, its own contact and friendly positions.
    // An ally's throttle, route, and movement requests are deliberately absent from this calculation.
    int PositionForBuild(FCanyonMech& Self, int Target, FTacticalAction& Act) const
    {
        if (TeamSize < 2 || !BuildPositioning[Self.Team] || Target < 0 || !Self.EnemySeenDirect[Target] ||
            Act.FireChoice == 0 || Act.FireChoice == 4 || !Self.bGrounded || Self.bJetsActive ||
            Self.Arsenal.Heat >= 0.75 * Self.HeatSinks().Capacity || Self.Damage.GetStructureFraction(ERegion::Hull) < 0.55)
            return -1;

        const auto Settings = PositioningFor(Self.Build.PositionStyle);
        if (SimTime >= Self.NextPositionReview)
        {
            Self.NextPositionReview = SimTime + 0.5;
            Self.PositionRangeM = Self.ComputeLiveEffectiveRangeMeters();
            Self.PositionBuddy = -1;
            double Best = SquadRadiusCm;
            int NearFriends = 0, NearEnemies = 0;
            for (const auto& Other : Mechs)
            {
                if (Other.Index == Self.Index) continue;
                if (Other.Team != Self.Team)
                {
                    if (Self.EnemySeenDirect[Other.Index] &&
                        Length2D(Self.DelayedEnemyPos[Other.Index] - Self.Position) < 25000.) ++NearEnemies;
                    continue;
                }
                const auto Fix = FriendlyFix(Self, Other);
                if (!Fix) continue;
                const double Dist = Length2D(Fix->Position - Self.Position);
                if (Dist < 25000.) ++NearFriends;
                if (Dist < Best) { Best = Dist; Self.PositionBuddy = Other.Index; }
            }
            Self.bLocallyOutnumbered = NearEnemies > NearFriends + 1;
        }

        const FVec ToEnemy = Self.DelayedEnemyPos[Target] - Self.Position;
        const double DistCm = Length2D(ToEnemy);
        if (DistCm < 1.) return -1;
        const FVec Right{-ToEnemy.Y / DistCm, ToEnemy.X / DistCm, 0.};
        double Side = Self.Index % 2 ? -1. : 1.;
        if (Self.PositionBuddy >= 0)
        {
            const auto& Buddy = Mechs[Self.PositionBuddy];
            if (const auto Fix = FriendlyFix(Self, Buddy))
            {
                const FVec Separation = Self.Position - Fix->Position;
                if (Length2D(Separation) > Settings.SupportMeters * 100.)
                    return Buddy.Index;
                const double Offset = Dot(Separation, Right);
                if (std::abs(Offset) > 800.) Side = Offset > 0. ? 1. : -1.;
            }
        }
        if (Self.bLocallyOutnumbered) return -1;

        const double Ratio = DistCm / (100. * std::max(1., Self.PositionRangeM));
        const double Floor = Ratio > 1. ? std::min(0.85, (Ratio - 1.) * 2.) :
            std::clamp((Ratio - Settings.GiveGroundBelow) * 4., -1., 0.);
        Act.MoveForward = std::max(Act.MoveForward, static_cast<float>(Floor));
        if (std::abs(Act.MoveStrafe) < Settings.LateralSpeed)
            Act.MoveStrafe = static_cast<float>(Side * Settings.LateralSpeed);
        return -1;
    }

    // A pilot leading a crossing paces the closest living wingman. A rear pilot
    // or one with allied fire over the crossing keeps moving. Distances are horizontal cm.
    double TeamApproachLimit(const FCanyonMech& Self, int Target, FVec Goal, int* RallyWing = nullptr) const
    {
        if (RallyWing) *RallyWing = -1;
        if (!CommsOn(Self.Team) || Self.Build.WeightClass == EWeightClass::Light) return 1.;
        const double ToGoal = Length2D(Goal - Self.Position);
        if (ToGoal < 3000.) return 1.;
        double Nearest = 1.e18, Lead = 0.;
        int NearestWing = -1;
        for (const auto& Ally : Mechs)
        {
            if (Ally.Team != Self.Team || Ally.Index == Self.Index) continue;
            if (HasReportedCover(Self, Ally, Target)) return 1.;
            const auto Fix = FriendlyFix(Self, Ally);
            if (!Fix) continue;
            const double Distance = Length2D(Fix->Position - Self.Position);
            if (Distance < Nearest)
            {
                Nearest = Distance;
                NearestWing = Ally.Index;
                Lead = Length2D(Fix->Position - Goal) - ToGoal;
            }
        }
        if (NearestWing < 0 || Nearest < 9000. || Lead <= 5500.) return 1.;
        // An isolated shooter approaching a fresh threat can still fight while giving ground
        // to the wing. Remaining stationary on the approach makes a poor rendezvous point.
        if (RallyWing && Target >= 0 && SimTime - Self.LastEnemySeenTime[Target] < 3. &&
            Nearest > 15000. && Lead > 10000.)
            *RallyWing = NearestWing;
        // Keep making progress even if a trailing chassis is stuck or very slow.
        return std::clamp(1. - (Lead - 5500.) / 12000., 0.22, 1.);
    }

    // Translate FTacticalAction -> MechBot::FCommand using humanized perception & weapon ballistics
    MechBot::FCommand TranslateTacticalAction(FCanyonMech& Self, const FTacticalAction& PilotAct, double Dt, FCanyonFireTrace* Trace = nullptr, int RidgeTarget = -1) const
    {
        FTacticalAction Act = PilotAct; // the v2 motor tactics may refine the pilot's request below; otherwise an exact copy
        MechBot::FCommand Cmd{};
        Cmd.bArmLocked = !MechBot::HasOnlyArmWeapons(Self.Build.Loadout);
        if (!Self.ReactorOnline())
        {
            Self.SelectedEnemyIdx = Self.NavigationContact = Self.IntentVictim = -1;
            Self.LastShotAimPoint.reset();
            Self.SteadyLineSeconds = 0.;
            Cmd.DesiredYaw = Self.TorsoYaw;
            Cmd.DesiredPitch = Self.Pitch;
            return Cmd;
        }

        // 1. Radio and last-known positions can guide movement. Only personal sight can select a firing target.
        const int AllyFocus = AlliedFocusTarget(Self);
        const int Contact = SelectTargetForAction(Self, Act.TargetChoice, AllyFocus);
        int TargetIdx = Contact >= 0 && Self.EnemySeenDirect[Contact] ? Contact :
            SelectTargetForAction(Self, Act.TargetChoice, AllyFocus, true);
        if (TargetIdx >= 0 && !Mechs[TargetIdx].Alive()) TargetIdx = -1;
        const bool bBeamBurning = std::any_of(Self.Arsenal.Cycles.begin(), Self.Arsenal.Cycles.end(),
            [](const auto& Cycle) { return Cycle.BurnLeft > 0.; });
        const bool bBeamCommitted = bBeamBurning && Self.IntentVictim >= 0;
        // A committed jump has already chosen whom to aim at. Use the pilot's own sight to acquire that enemy.
        const bool bRidgeTarget = !Self.bGrounded && !bBeamCommitted && RidgeTarget >= 0 &&
            RidgeTarget < static_cast<int>(Mechs.size()) && Self.EnemySeenDirect[RidgeTarget] &&
            Mechs[RidgeTarget].Team != Self.Team && Mechs[RidgeTarget].Alive();
        if (bRidgeTarget)
        {
            if (Trace) Trace->bRidgeAimOverride = TargetIdx != RidgeTarget;
            TargetIdx = RidgeTarget;
        }
        const bool bRetained = !bBeamCommitted && (!bRidgeTarget || Self.IntentVictim == TargetIdx) && HoldsPrecisionIntent(Self);
        if (bRetained) TargetIdx = Self.IntentVictim;
        if (Trace) Trace->RequestedTarget = bRidgeTarget ? RidgeTarget : Contact;
        const auto& Order = TeamOrders[Self.Team];
        const int Focus = Order.Focus;
        if (!bRidgeTarget && !bBeamCommitted && !bRetained && Act.FireChoice != 0 && Act.FireChoice != 4 && Focus >= 0 &&
            Focus < static_cast<int>(Mechs.size()) && Mechs[Focus].Team != Self.Team && Mechs[Focus].Alive() &&
            Self.EnemySeenDirect[Focus] && SimTime - Self.LastEnemySeenTime[Focus] < 1.5)
        {
            const double Range = Length2D(Self.DelayedEnemyPos[Focus] - Self.Position);
            if (TargetIdx != Focus && Range <= 135. * Self.ComputeLiveEffectiveRangeMeters() &&
                (TargetIdx < 0 || !Self.EnemySeenDirect[TargetIdx] ||
                 Range <= 1.20 * Length2D(Self.DelayedEnemyPos[TargetIdx] - Self.Position)))
            {
                TargetIdx = Focus;
                ++Self.CommanderFocusTicks;
            }
        }
        const auto& Gunnery = DoctrineFor(Self.Team);
        const auto Sinks = Self.HeatSinks();
        const double HeatFrac = Self.Arsenal.Heat / std::max(1., Sinks.Capacity);
        if (!bRidgeTarget && Gunnery.bVisibleShotFallback && Act.FireChoice != 0 && Act.FireChoice != 4 &&
            HeatFrac < (Act.FireChoice == 2 ? 0.94 : 0.80) && !bBeamCommitted && !bRetained && Contact != TargetIdx)
        {
            const int Visible = FindVisibleShot(Self);
            if (Visible >= 0)
            {
                TargetIdx = Visible;
                if (Trace) Trace->bShotFallback = true;
            }
        }
        // In a crowded engagement, another visible mech can briefly rank ahead on a single
        // frame. Keep tracking the present opponent until the new preference has persisted
        // for one reaction interval. A team designation or loss of sight takes effect immediately.
        const int Held = Self.AttendedEnemy;
        if (TeamSize >= 8 && !bRidgeTarget && !bRetained && !bBeamCommitted && Held >= 0 &&
            TargetIdx >= 0 && TargetIdx != Held && Focus != TargetIdx && !(Act.TargetChoice == 1 && AllyFocus == TargetIdx) &&
            Self.EnemySeenDirect[Held] && Mechs[Held].Alive() && SimTime - Self.LastEnemySeenTime[Held] <= .5)
        {
            if (Self.PendingGunTarget != TargetIdx)
            {
                Self.PendingGunTarget = TargetIdx;
                Self.PendingGunSince = SimTime;
            }
            if (SimTime - Self.PendingGunSince < Self.Skill.ReactionTime)
            {
                if (Trace) Trace->DeferredGunTarget = TargetIdx;
                TargetIdx = Held;
            }
        }
        else Self.PendingGunTarget = -1;
        if (bBeamCommitted)
        {
            const int Victim = Self.IntentVictim;
            TargetIdx = Mechs[Victim].Alive() && Self.EnemySeenDirect[Victim] ? Victim : -1;
        }
        const int ShotTarget = TargetIdx;
        if (ShotTarget >= 0 && ShotTarget != Self.AttendedEnemy)
        {
            // Spotting two mechs in one view does not pre-acquire the trigger on both.
            // A switch can be recognized while the torso slews or the weapons cycle.
            if (Self.AttendedEnemy >= 0) Self.SwitchReadyAt = SimTime + Self.Skill.ReactionTime;
            Self.AttendedEnemy = ShotTarget;
        }
        if (Trace) { Trace->Target = ShotTarget; Trace->Gate = "no_fresh_track"; }
        Self.SelectedEnemyIdx = ShotTarget;
        if (TargetIdx < 0) TargetIdx = Contact;
        Self.NavigationContact = TargetIdx;
        FTacticsV2Plan Tactics;
        if (UsesTacticsV2(Self.Team)) PlanTacticsV2(Self, Act, TargetIdx, Dt, Tactics);

        // 2. Movement: combine radial approach/retreat + lateral strafe + terrain/ally collision avoidance
        FVec GoalPoint = Self.bLiveWaypoint ? Self.LiveWaypoint : Map->ThetaObjective();
        if (TargetIdx >= 0 && SimTime - Self.LastEnemySeenTime[TargetIdx] < 15.0)
            GoalPoint = Self.DelayedEnemyPos[TargetIdx];
        if (Tactics.bGoal) GoalPoint = Tactics.Goal;

        const bool bSearchMove = SearchWhileBlind(Self, TargetIdx, Act.FireChoice, GoalPoint) ||
            (Tactics.bGoal && Self.Tactics.Mode == FCanyonTacticalMemory::EMode::Repeek);
        const FVec ToGoal = GoalPoint - Self.Position;
        // Approach along a planned route wherever terrain blocks the straight line; give ground straight back from it.
        bool bRouted = false;
        // Contextual regroup. A pilot that asks to give ground (MoveForward < -0.25, a plain reverse or an escape sprint) while isolated (threats
        // known, nobody combat-capable nearby) or outmatched (two or more threats than nearby wingmen) heads for its support anchor along the
        // planned route instead of straight away from the enemy. A scout (<= 35 t) only does so when outmatched, so it can still break contact
        // alone; with no anchor, or an anchor already at hand, the ordinary retreat is unchanged. The torso keeps aiming at the enemy.
        int RegroupAnchor = (!bSearchMove && !Tactics.bGoal && !Tactics.bNoRegroup)
            ? PositionForBuild(Self, TargetIdx, Act) : -1;
        double AdvanceLimit = 1.;
        if (RegroupAnchor < 0 && UsesTacticsV2(Self.Team) && DoctrineFor(Self.Team).bTeamTempo && !Tactics.bNoRegroup &&
            Act.FireChoice != 4 && (bSearchMove || Act.MoveForward > 0.) && (!Tactics.bGoal ||
            Self.Tactics.Mode == FCanyonTacticalMemory::EMode::Search || Self.Tactics.Mode == FCanyonTacticalMemory::EMode::Repeek))
            AdvanceLimit = TeamApproachLimit(Self, TargetIdx, GoalPoint, &RegroupAnchor);
        if (RegroupAnchor < 0 && !Tactics.bNoRegroup && !Tactics.bGoal && Self.bGrounded && Act.FireChoice != 4)
        {
            const int RallyWing = Order.RallyWing[Self.Index];
            const auto RallyFix = RallyWing >= 0 && RallyWing < static_cast<int>(Mechs.size()) ?
                FriendlyFix(Self, Mechs[RallyWing]) : std::nullopt;
            if (RallyFix && Length2D(RallyFix->Position - Self.Position) > 7000. && Act.MoveForward >= -0.25f)
            {
                RegroupAnchor = RallyWing;
                ++Self.CommanderRallyTicks;
            }
            const double RangeM = Length2D(ToGoal) * 0.01;
            const int CoverWing = Order.CoverWing[Self.Index];
            if (Order.Press[Self.Index] && TargetIdx >= 0 && Self.EnemySeenDirect[TargetIdx] &&
                (Order.PressTarget[Self.Index] < 0 || Order.PressTarget[Self.Index] == TargetIdx) &&
                (CoverWing < 0 || (CoverWing < static_cast<int>(Mechs.size()) && Mechs[CoverWing].Team == Self.Team &&
                 Mechs[CoverWing].ReactorOnline() && Mechs[CoverWing].EnemySeenDirect[TargetIdx])) &&
                Act.MoveForward >= -0.05f && Act.MoveForward < Order.PressFloor && HeatFrac < .68)
            {
                const double Preferred = Self.ComputeLiveEffectiveRangeMeters();
                if (RangeM >= .92 * Preferred && RangeM <= 1.55 * Preferred)
                {
                    Act.MoveForward = Order.PressFloor;
                    ++Self.CommanderPressTicks;
                }
            }
        }
        const bool bReturningToBuddy = RegroupAnchor >= 0;
        if (!bReturningToBuddy && !bSearchMove && Act.MoveForward < -0.25f && !Tactics.bNoRegroup)
        {
            const FCanyonSquadPicture Pic = SquadPicture(Self, TargetIdx);
            const bool bScout = Self.Build.Loadout.Chassis().MaxTons <= 35;
            const bool bIsolated = Pic.NearbyAllies == 0 && Pic.LocalThreats >= 1;
            const bool bOutmatched = Pic.LocalThreats >= Pic.NearbyAllies + 2;
            if (Pic.Anchor >= 0 && (bScout ? bOutmatched : (bIsolated || bOutmatched)) &&
                Length2D(Pic.AnchorPosition - Self.Position) > 2500.)
                RegroupAnchor = Pic.Anchor;
        }
        const auto RegroupFix = RegroupAnchor >= 0 ? FriendlyFix(Self, Mechs[RegroupAnchor]) : std::nullopt;
        const bool bRegroup = RegroupFix.has_value();
        double Bearing = bRegroup ? ApproachBearing(Self, RegroupFix->Position, bRouted)
                               : (!bSearchMove && (Act.FireChoice == 4 || Act.MoveForward < -0.05f)) ? (Length2D(ToGoal) > 100. ? YawOf(ToGoal) : Self.LegYaw)
                                                         : ApproachBearing(Self, GoalPoint, bRouted);
        const bool bTeamRoutes = UsesTacticsV2(Self.Team) && DoctrineFor(Self.Team).bTeamRoutes && TeamSize > 1 && Self.bGrounded;
        if (bTeamRoutes)
        {
            const bool bApproach = (bSearchMove || Act.MoveForward > 0.25f) && !bRegroup &&
                (TargetIdx < 0 || !Self.EnemySeenDirect[TargetIdx]) &&
                (!Tactics.bGoal || Self.Tactics.Mode == FCanyonTacticalMemory::EMode::Search) &&
                Act.FireChoice != 4 && !(Act.FireChoice == 0 && TargetIdx >= 0);
            if (bApproach)
                Bearing = HighApproachBearing(Self, GoalPoint, Bearing);
            else
                Self.bOnHighRoute = false;
        }
        const FVec FwdVec = Direction(Bearing, 0.);
        const FVec RightVec{-FwdVec.Y, FwdVec.X, 0.};
        const double Radial = bReturningToBuddy ? 0.85 : bRegroup ? std::clamp(Act.FireChoice == 4 ? 1. : -static_cast<double>(Act.MoveForward), 0.4, 1.)
                                       : Act.FireChoice == 4 ? -1. : std::clamp(static_cast<double>(Act.MoveForward), -1., 1.);
        FVec MoveWish = bSearchMove ? FwdVec * 0.9 :
            FwdVec * Radial + RightVec * (bReturningToBuddy ? 0. : std::clamp(static_cast<double>(Act.MoveStrafe), -1., 1.));

        const double LocalCap = !bSearchMove && !Tactics.bNoRegroup && !Tactics.bGoal && Self.bGrounded &&
            TargetIdx >= 0 && Self.EnemySeenDirect[TargetIdx] ? Order.HoldCap[Self.Index] : 1.;
        if (std::min(AdvanceLimit, LocalCap) < 1. && !bRegroup)
        {
            const double Forward = Dot(MoveWish, FwdVec);
            if (LocalCap < AdvanceLimit && Forward > LocalCap) ++Self.CommanderHoldTicks;
            AdvanceLimit = std::min(AdvanceLimit, LocalCap);
            if (Forward > AdvanceLimit) MoveWish = MoveWish - FwdVec * (Forward - AdvanceLimit);
        }

        // Local terrain & teammate reverse-lane steering nudge. A route already keeps to open ground, so its walls only
        // brush the wish rather than turn it.
        const FVec RequestedMove = MoveWish;
        FVec WallCorrection{};
        const double WallPush = bRouted ? 0.12 : 0.65;
        for (int Ray = 0; Ray < 8; ++Ray)
        {
            const double A = Self.LegYaw + Ray * 45.;
            const FVec D = Direction(A, 0.);
            const FVec Check = Self.Position + D * 2800.;
            const double IntoWall = RequestedMove.X * D.X + RequestedMove.Y * D.Y;
            if (IntoWall > 0. && !Map->IsWalkable(Check.X, Check.Y))
                WallCorrection = WallCorrection - D * (WallPush * IntoWall);
        }
        // A wall may deflect a step, but cannot supply throttle to a stopped pilot or reverse its intended travel.
        const double DesiredSpeed = std::min(1., Length2D(RequestedMove));
        const double Correction = Length2D(WallCorrection);
        if (Correction > 0.) MoveWish = MoveWish + WallCorrection * std::min(1., 0.75 * DesiredSpeed / Correction);
        for (const auto& Ally : Mechs)
        {
            const auto Fix = FriendlyFix(Self, Ally);
            if (!Fix) continue;
            const FVec Rel = Self.Position - Fix->Position;
            const double Dist = Length2D(Rel);
            if (Dist > 1. && Dist < 2600.) MoveWish = MoveWish + Rel * ((2600. - Dist) / (2600. * Dist) * 0.8);

            // Wingman echelon etiquette: if an ally stands between us and the target's line of fire,
            // slide laterally to open a clean parallel crossfire lane instead of stacking single-file!
            const FVec ToAlly = Fix->Position - Self.Position;
            const double AllyDist = Length2D(ToAlly);
            const double GoalDist = Length2D(ToGoal);
            if (TargetIdx >= 0 && !(bRegroup && Ally.Index == RegroupAnchor) && AllyDist > 100. && AllyDist < GoalDist &&
                std::abs(DeltaAngle(Bearing, YawOf(ToAlly))) < 22.)
            {
                const double Side = DeltaAngle(Bearing, YawOf(ToAlly)) >= 0. ? -1.0 : 1.0;
                MoveWish = MoveWish + RightVec * (0.85 * Side * DesiredSpeed);
            }
        }

        if (bTeamRoutes && (bSearchMove || Radial > 0.25))
            SpaceApproach(Self, FwdVec, RightVec, MoveWish, Dt);

        const double WishMag = std::clamp(Length2D(MoveWish), 0., 1.);
        const auto& Footwork = DoctrineFor(Self.Team);
        bool bAimWithFeet = false;
        if (UsesTacticsV2(Self.Team) && (Footwork.bFiringArc || Footwork.bSettleTurn) &&
            !bSearchMove && !bRegroup && !Tactics.bGoal && Self.bGrounded && Act.JumpJet <= 0.15f &&
            (Self.JetFuel >= Footwork.PrecisionFeetMinFuel || !Self.HasPrecisionJumpFit()) &&
            TargetIdx >= 0 && Self.EnemySeenDirect[TargetIdx] && Act.FireChoice != 0 && Act.FireChoice != 4)
        {
            const double RangeM = Length2D(Self.DelayedEnemyPos[TargetIdx] - Self.Position) * 0.01;
            const auto Volley = DirectFireAt(Self, RangeM);
            bAimWithFeet = (Volley.Ready > 0. || Volley.bCommitted) && HasTradeMuzzleLane(Self, Mechs[TargetIdx], RangeM);
        }
        if (WishMag > 0.08)
        {
            double WishYaw = YawOf(MoveWish);
            double Sign = 1.0;
            if (!bSearchMove && !bRegroup && Act.FireChoice != 4 && TargetIdx >= 0 && std::abs(DeltaAngle(WishYaw, Bearing)) > 105.)
            {
                // In normal fire modes, both light and assault reverse when retreating
                // to keep front armor & torso guns oriented toward threat
                WishYaw += 180.;
                Sign = -1.0;
            }
            if (bAimWithFeet)
            {
                const bool Settled = SetFiringBearing(Self, TargetIdx, YawOf(MoveWish), WishMag, WishYaw, Sign);
                if (Trace) Trace->GroundAim = Settled ? "hold_hull" : Footwork.bFiringArc ? "choose_bearing" : nullptr;
            }
            const double Err = DeltaAngle(Self.LegYaw, WishYaw);
            Cmd.Steer = static_cast<float>(std::clamp(Err / 15.0, -1., 1.));
            const double Align = std::clamp(1.0 - (std::abs(Err) - 35.0) / 95.0, 0.25, 1.0);
            Cmd.Drive = static_cast<float>(Sign * WishMag * Align);
        }
        else if (bAimWithFeet && Footwork.bFiringArc)
        {
            // Zero throttle cannot turn a stationary walker's torso past its mechanical stop.
            // Pivot the legs only as far as needed to bring that ready shot back within traverse.
            const double Offset = DeltaAngle(Self.LegYaw, YawOf(Self.DelayedEnemyPos[TargetIdx] - Self.Position));
            const double Limit = std::max(5., Self.YawAxis.TorsoLimit - std::max(0., Footwork.ArcReserveDeg));
            Cmd.Steer = static_cast<float>(std::clamp((Offset - std::clamp(Offset, -Limit, Limit)) / 15., -1., 1.));
            if (Trace && Cmd.Steer != 0.f) Trace->GroundAim = "stationary_pivot";
        }
        Cmd.bJets = Act.JumpJet > 0.15f && Self.JetFuel > 0.12 && Self.HasJumpJets() &&
            (Self.bJetsActive || Act.FireChoice == 4 || !Self.HasPrecisionJumpFit() || Self.HasFuelForPrecisionPeek());

        if (Trace) Trace->FireChoice = Act.FireChoice;

        // 3. Aiming & Defensive Torso Twisting
        TargetIdx = ShotTarget;
        if (TargetIdx < 0 || SimTime - Self.LastEnemySeenTime[TargetIdx] > 8.)
        {
            Self.SteadyLineSeconds = 0.;
            if (bBeamCommitted && Self.LastShotAimPoint)
            {
                const FVec LastLine = *Self.LastShotAimPoint - Self.Eye();
                Cmd.DesiredYaw = static_cast<float>(DeltaAngle(Self.LegYaw, YawOf(LastLine)));
                double SafePitch = PitchOf(LastLine);
                if (IsAllyInLineOfFire(Self, UnitOr(LastLine, {}), Length(LastLine))) SafePitch += 18.;
                Cmd.DesiredPitch = static_cast<float>(std::clamp(SafePitch, -32., 32.));
                Cmd.bStabilizeAimYaw = Gunnery.bAimTurnCompensation;
                Cmd.AimRegion = Self.IntentRegion;
            }
            else
            {
                Self.IntentVictim = -1;
                Self.LastShotAimPoint.reset();
                if (Contact >= 0 && SimTime - Self.LastEnemySeenTime[Contact] < 8.)
                {
                    const FVec Cue = Self.DelayedEnemyPos[Contact] - Self.Position;
                    const double Limit = Self.YawAxis.TorsoLimit;
                    Cmd.DesiredYaw = static_cast<float>(std::clamp(DeltaAngle(Self.LegYaw, YawOf(Cue)), -Limit, Limit));
                    Cmd.DesiredPitch = static_cast<float>(std::clamp(PitchOf(Cue), -32., 32.));
                }
                else
                {
                    Cmd.DesiredYaw = static_cast<float>(25.0 * std::sin(SimTime * 0.9 + Self.Index));
                    Cmd.DesiredPitch = -2.0f;
                }
            }
            return Cmd;
        }

        const auto& Enemy = Mechs[static_cast<std::size_t>(TargetIdx)];
        const auto* Sample = Self.Skill.bTrackSampleAge && Self.EnemySeenDirect[TargetIdx]
            ? Self.OpticalHistory[TargetIdx].ForAim(SimTime - Self.Skill.ReactionTime) : nullptr;
        const bool bHasObservedPose = Sample && Sample->bHasPose;
        const bool bKeepBeamSection = bBeamCommitted && !KnownLostSection(Self, Enemy, Self.IntentRegion);
        ERegion AimReg = ERegion::Hull;
        if (!Self.Skill.bTrackSampleAge || bHasObservedPose || bKeepBeamSection)
        {
            AimReg = bRetained || bKeepBeamSection ? Self.IntentRegion : ChooseAimRegion(Self, Enemy, TargetIdx, Act.AimChoice);
            if (!bRetained && !bKeepBeamSection && UsesTacticsV2(Self.Team) && Gunnery.bDamageAim)
                AimReg = DamageAimRegionV2(Self, Enemy, AimReg);
            if (UsesPrecisionGunnery(Self.Team) && !bKeepBeamSection)
                AimReg = ExposedAimRegion(Self, Enemy, TargetIdx, AimReg);
        }
        Cmd.AimRegion = AimReg;
        Self.IntentVictim = TargetIdx;
        Self.IntentRegion = AimReg;
        // A steady line belongs to one target and one section: any change starts it over.
        if (Self.SteadyTarget != TargetIdx || Self.SteadyRegion != AimReg) Self.SteadyLineSeconds = 0.;
        Self.SteadyTarget = TargetIdx;
        Self.SteadyRegion = AimReg;

        // Extrapolate delayed track with humanized LeadError + projectile flight time & gravity drop
        const double ProjSpeedCm = DominantProjectileSpeedCm(Self);
        if (Trace && Sample) Trace->OpticalSampleAge = std::max(0., SimTime - Sample->Time);
        const FVec Position = Sample ? Sample->Position : Self.DelayedEnemyPos[TargetIdx];
        const FVec Velocity = Sample ? Sample->Velocity :
            (Self.Skill.bTrackSampleAge && (Self.TrackFromMap[TargetIdx] || Self.LastTrackFromCallout[TargetIdx])) ?
            FVec{} : Self.DelayedEnemyVel[TargetIdx];
        const FVec RegionOffset = !Self.Skill.bTrackSampleAge ? (Enemy.RegionCenter(AimReg) - Enemy.Position) :
            bHasObservedPose ? Enemy.RegionOffsetAtPose(AimReg, Sample->LegYaw, Sample->TorsoYaw) :
            FVec{0., 0., Enemy.RegionOffsetAtPose(ERegion::Hull, 0., 0.).Z};
        const FVec BaseEnemyPos = Position + RegionOffset;
        const double DistCm = Length(BaseEnemyPos - Self.Eye());
        // A burning beam is hitscan: with the precision gunner and a visible target it leads only by the pilot's reaction delay, with no
        // projectile flight time or gravity drop (a mixed Gauss+laser build otherwise aims a laser burn as if it were the slug).
        const bool bHitscanLead = UsesPrecisionGunnery(Self.Team) && bBeamBurning;
        const double FlightSec = (ProjSpeedCm > 0. && !bHitscanLead) ? DistCm / ProjSpeedCm : 0.;
        const double TrackAge = Sample ? std::clamp(SimTime - Sample->Time, 0., Self.Skill.ReactionTime + .15) :
            Self.Skill.bTrackSampleAge ? std::clamp(SimTime - Self.LastEnemySeenTime[TargetIdx], 0., Self.Skill.ReactionTime) :
            Self.Skill.ReactionTime;
        const double LeadTime = (TrackAge + FlightSec) * (1.0 - Self.Skill.LeadError);
        FVec AimPoint = BaseEnemyPos + Velocity * LeadTime;
        if (DominantProjectileFalls(Self) && FlightSec > 0.)
            AimPoint.Z += 0.5 * 980.0 * FlightSec * FlightSec * (1.0 - 0.5 * Self.Skill.LeadError);
        Self.LastShotAimPoint = AimPoint;

        const FVec SightLine = AimPoint - Self.Eye();
        Cmd.AimDistanceCm = Length(SightLine);
        double DesiredTorsoYaw = DeltaAngle(Self.LegYaw, YawOf(SightLine) + Self.AimNoiseDeg.X);
        const double DesiredPitch = std::clamp(PitchOf(SightLine) + Self.AimNoiseDeg.Y, -32., 32.);

        // Test the intended ray so lifting the beam does not cause repeated up-down corrections.
        double SafePitch = DesiredPitch;
        if (bBeamBurning && IsAllyInLineOfFire(Self, UnitOr(SightLine, {}), DistCm))
        {
            SafePitch = std::min(32., DesiredPitch + 18.0);
        }

        // Present the surviving side when cooling or twisting between volleys.
        if (!bBeamBurning && (Act.FireChoice == 0 || (Act.FireChoice == 3 && ShouldPokeTwist(Self, DistCm * 0.01))))
        {
            const int Shield = Self.EffectiveShieldSide(Act.TorsoTwist >= 0.f ? -1 : 1);
            if (Shield != 0)
            {
                const double Angle = Act.FireChoice == 0 ? 68. : 62.;
                const double Limit = Self.YawAxis.TorsoLimit;
                DesiredTorsoYaw = std::clamp(DesiredTorsoYaw - Shield * Angle, -Limit, Limit);
                Cmd.bTwisting = true;
            }
        }

        Cmd.DesiredYaw = static_cast<float>(DesiredTorsoYaw);
        Cmd.DesiredPitch = static_cast<float>(SafePitch);
        Cmd.bStabilizeAimYaw = Gunnery.bAimTurnCompensation && Cmd.AimDistanceCm > 0. && !Cmd.bTwisting;

        const double MaxHeatFrac = (Act.FireChoice == 2) ? 0.94 : 0.80;
        const bool bWantsShot = Act.FireChoice != 0 && Act.FireChoice != 4 && HeatFrac < MaxHeatFrac;
        if (Gunnery.bTurnForShot && bWantsShot && !Cmd.bTwisting && Self.bGrounded && !Cmd.bJets &&
            !bSearchMove && !bRegroup && !Tactics.bGoal && Self.EnemySeenDirect[TargetIdx])
        {
            const double Offset = DeltaAngle(Self.LegYaw, YawOf(SightLine));
            const double Limit = std::max(5., static_cast<double>(Self.YawAxis.TorsoLimit) - 10.);
            // Steering away from a target close to the traverse stop is capped as it approaches the stop.
            const double TurnRight = std::clamp((Limit + Offset) / 15., -1., 1.);
            const double TurnLeft = std::clamp((Offset - Limit) / 15., -1., 1.);
            const double Steer = std::clamp(static_cast<double>(Cmd.Steer), TurnLeft, TurnRight);
            if (Steer != Cmd.Steer && HasDirectFireLane(Self, Enemy, true))
            {
                Cmd.Steer = static_cast<float>(Steer);
                if (std::abs(Offset) > Limit)
                {
                    // Turn back toward the shot without driving full speed away from it.
                    const float DriveLimit = static_cast<float>(std::clamp(1. - (std::abs(Offset) - Limit) / 40., 0.25, 1.));
                    Cmd.Drive = std::clamp(Cmd.Drive, -DriveLimit, DriveLimit);
                }
            }
        }

        // 4. Fire Control & Friendly-Fire Interlock
        // FireChoice 0 (HoldCool), FireChoice 4 (EscapeSprint), or active torso twist holds fire
        if (Act.FireChoice == 0 || Act.FireChoice == 4 || Cmd.bTwisting)
        {
            if (Trace) Trace->Gate = Act.FireChoice == 0 ? "hold" : Act.FireChoice == 4 ? "escape" : "twisting";
            Self.SteadyLineSeconds = 0.;
            return Cmd;
        }

        if (Trace) Trace->HeatLimit = MaxHeatFrac;
        if (HeatFrac >= MaxHeatFrac)
        {
            if (Trace) Trace->Gate = "heat_ceiling";
            Self.SteadyLineSeconds = 0.;
            return Cmd;
        }

        if (SimTime < Self.EarliestVisualShot[TargetIdx] || SimTime < Self.SwitchReadyAt)
        {
            if (Trace) Trace->Gate = SimTime < Self.EarliestVisualShot[TargetIdx] ? "visual_reaction" : "switch_reaction";
            Self.SteadyLineSeconds = 0.;
            return Cmd;
        }

        // Check line-of-fire alignment and friendly-fire clearance
        const FVec TorsoAxis = Direction(Self.LegYaw + Self.TorsoYaw, Self.Pitch);
        const bool bArmsIndependent = !Cmd.bArmLocked && Self.YawAxis.ArmLimit > 0.5f;
        const FVec TrueAimAxis = bArmsIndependent ? Direction(Self.LegYaw + Self.WeaponYaw, Self.WeaponPitch) : TorsoAxis;
        const double AimErrArm = MechBot::AngleBetween(TrueAimAxis, SightLine);
        const double AimErrTorso = MechBot::AngleBetween(TorsoAxis, SightLine);
        const double AngTol = std::max(Self.Skill.MinFireToleranceDeg, MechBot::Deg(std::atan2(220.0 * Enemy.ChassisScale, std::max(500., DistCm))) * Self.Skill.FireTolerance);
        const double RangeMeters = DistCm * 0.01;

        // Check if an allied mech stands in our torso or arm firing corridor
        const bool bAllyBlockingTorso = IsAllyInLineOfFire(Self, TorsoAxis, DistCm);
        const bool bAllyBlockingArm = bArmsIndependent ? IsAllyInLineOfFire(Self, TrueAimAxis, DistCm) : bAllyBlockingTorso;
        if (Trace)
        {
            Trace->Gate = "checked_mounts";
            Trace->ArmError = AimErrArm; Trace->TorsoError = AimErrTorso; Trace->Tolerance = AngTol;
            Trace->AllyAcrossArm = bAllyBlockingArm; Trace->AllyAcrossTorso = bAllyBlockingTorso;
        }
        // A line that is direct, aligned on every aim lane, clear of wingmen and not struck by cover (the last beam tick landed on nothing
        // else), held without a break. Every path above that skips firing (hold, twist, heat, offline, no target) has already reset it.
        const bool bAligned = AimErrTorso <= AngTol * 1.15 && (!bArmsIndependent || AimErrArm <= AngTol * 1.15);
        const bool bUnblocked = !bAllyBlockingTorso && !(bArmsIndependent && bAllyBlockingArm);
        const bool bNoStrikeElsewhere = !(SimTime - Self.BeamContactTime < 0.3 && Self.BeamContactMech != TargetIdx);
        Self.SteadyLineSeconds = (bAligned && bUnblocked && bNoStrikeElsewhere) ? Self.SteadyLineSeconds + Dt : 0.;

        const auto Online = Self.OnlineMounts();
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const auto W = Self.Arsenal.MountedWeapon(M);
            if (!W || !Online[static_cast<std::size_t>(M)]) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            const unsigned GroupMask = Self.Arsenal.Groups.Members[static_cast<std::size_t>(M)];
            if (!GroupMask) continue;
            if (RangeMeters > Spec.MaxMeters)
            {
                if (Trace) Trace->OutOfRange |= uint64_t{1} << M;
                continue;
            }
            if (Trace && Self.Arsenal.Cycles[static_cast<std::size_t>(M)].ReadyAt > Self.Arsenal.Time)
                Trace->Recycling |= uint64_t{1} << M;

            // Guided racks also need a completed missile lock on this visible target.
            if (Def.Missile.bGuided)
            {
                if (!bAllyBlockingTorso && RangeMeters >= Spec.MinFullDamageMeters * 0.85 &&
                    Self.LockedEnemyIdx == TargetIdx && Self.MissileLockFraction >= 0.99 &&
                    (Self.SensorContact[TargetIdx] || Self.EnemySpottedByAlly[TargetIdx]))
                {
                    Cmd.TappedGroups |= GroupMask;
                }
                continue;
            }

            const bool bArm = bArmsIndependent && Self.IsFreeArmMount(M);
            if (bArm ? bAllyBlockingArm : bAllyBlockingTorso)
            {
                if (Trace) Trace->BlockedByAlly |= uint64_t{1} << M;
                continue;
            }
            const double Err = bArm ? AimErrArm : AimErrTorso;

            // Gauss Rifle charge-and-release state machine: start charging as aim converges, release on target!
            if (Def.Projectile.Charge > 0.)
            {
                const auto& Cyc = Self.Arsenal.Cycles[static_cast<std::size_t>(M)];
                if (Cyc.bAtFullCharge && Err <= AngTol * 1.15)
                {
                    // Releasing Cmd.Trigger fires the charged Gauss slug. With the precision gunner, a charged Gauss waits briefly (never a
                    // fresh charge) when a PPC of this pilot is about to be ready, the line has been steady and open, and the charge window
                    // outlasts the wait: the two then leave together. A lost, blocked or unsteady line releases the slug on the spot.
                    bool bWaitForPpc = false;
                    if (UsesPrecisionGunnery(Self.Team) && Self.SteadyLineSeconds >= 0.6)
                    {
                        const double Window = Def.Projectile.Charge + Def.Projectile.ChargeHold - (Self.Arsenal.Time - Cyc.ChargeStart);
                        for (int Other = 0; Other < Armory::SocketCount && !bWaitForPpc; ++Other)
                        {
                            const auto OW = Self.Arsenal.MountedWeapon(Other);
                            if (Other == M || !OW || !Online[static_cast<std::size_t>(Other)] || !TimberWolf::WeaponDefinition(*OW).IsPPC()) continue;
                            if (Self.Arsenal.Ammo(*OW) == 0 || Self.Arsenal.Cycles[static_cast<std::size_t>(Other)].ShellsLeft ||
                                Self.Arsenal.Readout(Other, true).State == TimberWolf::EMountState::Offline)   // lost or unpowered mount
                                continue;
                            // The waiting PPC must really be able to shoot at the end of the wait: in range, in a firing group, on its own aim lane
                            // (arm or torso) aligned and not blocked by a wingman, and with heat room for its own shot.
                            const auto& OSpec = TimberWolf::Weapons[static_cast<std::size_t>(*OW)];
                            const bool bOArm = bArmsIndependent && Self.IsFreeArmMount(Other);
                            const double OHeat = (Self.Arsenal.Heat + OSpec.InstalledHeat()) / std::max(1., Sinks.Capacity);
                            if (RangeMeters > OSpec.MaxMeters || !Self.Arsenal.Groups.Members[static_cast<std::size_t>(Other)] ||
                                (bOArm ? bAllyBlockingArm : bAllyBlockingTorso) || OHeat > MaxHeatFrac)
                                continue;
                            const double Wait = Self.Arsenal.Cycles[static_cast<std::size_t>(Other)].ReadyAt - Self.Arsenal.Time;
                            const double PpcErr = bOArm ? AimErrArm : AimErrTorso;
                            bWaitForPpc = Wait > 0.02 && Wait <= 0.30 && Window > Wait + 0.15 && PpcErr <= AngTol;
                        }
                    }
                    if (bWaitForPpc)
                    {
                        Cmd.Trigger |= GroupMask;
                        if (Trace) Trace->WaitingForPpc |= uint64_t{1} << M;
                    }
                    else
                    {
                        Cmd.Trigger &= ~GroupMask;
                        Cmd.ChargedReleaseMounts |= uint64_t{1} << M;
                    }
                }
                else if ((Err <= AngTol * 3.5 && Self.Arsenal.CanStart(M, Online)) || Cyc.ChargeStart >= 0.)
                {
                    Cmd.Trigger |= GroupMask;
                }
                continue;
            }

            if (Err > AngTol)
            {
                if (Trace) Trace->BlockedByAim |= uint64_t{1} << M;
                continue;
            }

            if (Def.Delivery == Armory::EDelivery::Stream || Def.Projectile.SpinUp > 0.)
            {
                Cmd.Trigger |= GroupMask;
            }
            else
            {
                // A fresh press can start an Ultra's second burst. The arsenal handles shell timing and jams.
                if (Self.Arsenal.CanStart(M, Online, GroupMask))
                    Cmd.TappedGroups |= GroupMask;
            }
        }
        if (Trace) Trace->PreLane = Cmd.Trigger | Cmd.TappedGroups;
        if (UsesTacticsV2(Self.Team)) FireEtiquetteV2(Self, Cmd, TargetIdx, Dt);
        if (Trace) Trace->PostLane = Cmd.Trigger | Cmd.TappedGroups;
        if (Cmd.Trigger || Cmd.TappedGroups || Cmd.ChargedReleaseMounts)
            BudgetPilotVolley(Self, Cmd, Online, MaxHeatFrac * Sinks.Capacity, Dt);
        if (Trace) Trace->PostBudget = Cmd.Trigger | Cmd.TappedGroups;
        return Cmd;
    }

private:
    const FCanyonMap* Map = nullptr;
    const std::vector<FCuratedBuild>& Roster;
    std::vector<FCanyonMech> Mechs;
    std::vector<FSimProjectile> Projectiles;
    std::vector<FSimMissile> Missiles;
    FRandom Rng;
    double SimTime = 0.;
    double MaxMatchSeconds = 180.;
    int TeamSize = 2;
    int DamageDelivery = 2; // telemetry: what is delivering the damage being applied (0 beam, 1 stream, 2 shell, 3 missile)
    mutable FCanyonNavigator Navigator; // Route search buffers; steering itself is const.

    // Price the controls the arsenal actually receives. A beam or rack can still owe heat
    // after its trigger is up, and a staggered bank must still respect the previous 0.5 s.
    static void BudgetPilotVolley(const FCanyonMech& Self, MechBot::FCommand& Cmd,
        const TimberWolf::FOnlineMounts& Online, double HeatLimit, double Dt)
    {
        const auto& Rack = Self.Arsenal;
        const unsigned Requested = Cmd.TappedGroups | Cmd.Trigger;
        double Committed = Rack.Heat;
        TimberWolf::FClassicVolleyHeat Window;
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const auto W = Rack.MountedWeapon(M);
            if (!W) continue;
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            const auto& Cycle = Rack.Cycles[M];
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            if (Rack.Time + 1.e-9 < Cycle.LastStart + TimberWolf::VolleyHeatWindow)
                Window.Count(Def, false);
            if (!Online[M]) continue;
            const double Heat = Spec.InstalledHeat();
            if (Cycle.BurnLeft > 0. && Spec.Burn > 0.) Committed += Heat * Cycle.BurnLeft / Spec.Burn;
            if (Cycle.MissilesLeft) Committed += Heat * Cycle.MissilesLeft / Def.Missile.Salvo;
            if (Cycle.ShellsLeft) Committed += Heat * Cycle.ShellsLeft / Def.Projectile.Shells;
            // An already charged slug releases on trigger-up independently of new starts.
            if (Def.Projectile.Charge > 0. && Cycle.ChargeStart >= 0. && !(Cmd.Trigger & Rack.Groups.Members[M]))
                Committed += Heat;
        }

        uint64_t Admitted = 0;
        for (int G = 0; G < TimberWolf::GroupCount; ++G)
        {
            const unsigned Bit = 1u << G;
            if (!(Requested & Bit)) continue;
            const bool Chain = Rack.Groups.IsChained(G + 1);
            const int ChainMount = Chain ? Rack.NextInChain(G + 1, Online, Cmd.TappedGroups & Bit) : -1;
            double NewHeat = 0.;
            uint64_t Starts = 0;
            auto Trial = Window;
            for (int M = 0; M < Armory::SocketCount; ++M)
            {
                if (!(Rack.Groups.Members[M] & Bit) || (Admitted & (uint64_t{1} << M))) continue;
                if (Chain && (Rack.Time + 1.e-9 < Rack.ChainReadyAt[G] || M != ChainMount)) continue;
                const auto W = Rack.MountedWeapon(M);
                if (!W || !Online[M]) continue;
                const auto& Def = TimberWolf::WeaponDefinition(*W);
                if (Def.Projectile.Charge > 0.) continue; // holding a charge costs no heat
                if (!Rack.CanStart(M, Online, Cmd.TappedGroups & Bit))
                {
                    // Held fire can recycle before this command ends. A newly acquired Streak
                    // lock also reaches the arsenal on this step, after command translation.
                    if (!(Cmd.Trigger & Bit) && !Def.Missile.bNeedsLock) continue;
                    const auto Readout = Rack.Readout(M, true);
                    const double Horizon = Cmd.Trigger & Bit ? Dt : 0.;
                    if (Readout.State == TimberWolf::EMountState::Offline || Readout.Ammo == 0 ||
                        Rack.Cycles[M].ReadyAt > Rack.Time + Horizon + 1.e-9 || Rack.Cycles[M].ShellsLeft) continue;
                }
                Starts |= uint64_t{1} << M;
                NewHeat += TimberWolf::Weapons[static_cast<std::size_t>(*W)].InstalledHeat();
                Trial.Count(Def, true);
            }
            if (!Starts) continue;
            const double Ghost = Trial.ExtraHeat();
            if (Ghost > 0. || Committed + NewHeat + Ghost > HeatLimit)
            {
                Cmd.TappedGroups &= ~Bit;
                Cmd.Trigger &= ~Bit;
                continue;
            }
            Committed += NewHeat;
            Admitted |= Starts;
            Window = Trial;
        }
    }

    static double DistanceToSegment2D(FVec P, FVec A, FVec B)
    {
        const FVec AB{B.X - A.X, B.Y - A.Y, 0.}, AP{P.X - A.X, P.Y - A.Y, 0.};
        const double Len2 = AB.X * AB.X + AB.Y * AB.Y;
        const double T = Len2 > 1. ? std::clamp((AP.X * AB.X + AP.Y * AB.Y) / Len2, 0., 1.) : 0.;
        return Length2D(FVec{AP.X - AB.X * T, AP.Y - AB.Y * T, 0.});
    }

    // Find a connected position where the cockpit and a usable weapon can both see the reported location.
    FVec SearchApproach(const FCanyonMech& Self, FVec Report) const
    {
        int Sx, Sy;
        Map->GridCellOf(Self.Position.X, Self.Position.Y, Sx, Sy);
        const int Region = Map->RegionOf(Sx, Sy);
        FVec Best = Map->FindNearestWalkable(Report.X, Report.Y);
        const FVec Look{Report.X, Report.Y, Report.Z + 600.};
        const FVec EyeOffset = Self.Eye() - Self.Position;
        struct FSearchWeapon { FVec Offset; double RangeCm; };
        std::array<FSearchWeapon, Armory::SocketCount> Weapons{};
        int WeaponCount = 0;
        const auto Online = Self.OnlineMounts();
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto Weapon = Self.Arsenal.MountedWeapon(Mount);
            if (!Weapon || !Online[Mount] || !Self.Arsenal.Groups.Members[Mount] || Self.Arsenal.Ammo(*Weapon) == 0) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*Weapon)];
            if (WeaponShotDamage(Spec, TimberWolf::WeaponDefinition(*Weapon)) <= 0.) continue;
            Weapons[WeaponCount++] = {Self.MuzzleOrigin(Mount) - Self.Position, 100. * Spec.MaxMeters};
        }
        const auto Clear = [&](FVec From)
        {
            return LiveTerrainSight ? LiveTerrainSight(From, Look) : Map->HasLineOfSight(From, Look);
        };
        const bool bPreferRamps = !Self.HasJumpJets();
        double BestCost = 1.e30;
        for (double Radius : {4500., 9500., 16500.})
            for (int I = 0; I < 12; ++I)
            {
                FVec P = Self.Position + Direction(30. * I, 0.) * Radius;
                int X, Y;
                Map->GridCellOf(P.X, P.Y, X, Y);
                if (Region < 0 || Map->RegionOf(X,Y) != Region || Map->IsNearWall(X,Y)) continue;
                P.Z = Map->FloorHeightCm(P.X,P.Y);
                const double Cost = Radius + 0.65 * Length2D(P - Report) -
                    std::clamp(P.Z - Self.Position.Z, -1500., 3000.) +
                    (Map->IsWalkLineClear(Self.Position, P, 0.3 * Map->GridCellCm(), bPreferRamps) ? 0. : 3500.);
                const double Turn = DeltaAngle(Self.LegYaw + Self.TorsoYaw, YawOf(Look - P));
                if (Cost >= BestCost || !Clear(P + RotateYaw(EyeOffset, Turn))) continue;
                const bool bShot = std::any_of(Weapons.begin(), Weapons.begin() + WeaponCount, [&](const FSearchWeapon& Weapon)
                {
                    const FVec Muzzle = P + RotateYaw(Weapon.Offset, Turn);
                    return Length(Look - Muzzle) <= Weapon.RangeCm && Clear(Muzzle);
                });
                if (!bShot && WeaponCount) continue;
                BestCost = Cost;
                Best = P;
            }
        return Best;
    }

    bool SearchWhileBlind(FCanyonMech& Self, int Target, int FireChoice, FVec& Goal) const
    {
        const bool Sight = std::any_of(Self.EnemySeenDirect.begin(), Self.EnemySeenDirect.end(), [](bool V){ return V; });
        if (Sight) Self.BlindSince = -1.;
        else if (Self.BlindSince < 0.) Self.BlindSince = SimTime;
        const bool bAreaSearch = Target < 0;
        using Mode = FCanyonTacticalMemory::EMode;
        const bool Cover = UsesTacticsV2(Self.Team) && (Self.Tactics.Mode == Mode::Covered ||
                           Self.Tactics.Mode == Mode::Ducking || Self.Tactics.Mode == Mode::Repeek);
        const double Heat = Self.Arsenal.Heat / std::max(1., Self.HeatSinks().Capacity);
        const bool Preserving = (FireChoice == 4 && Target >= 0) || (FireChoice == 0 && Heat > 0.5);
        // Move to a firing angle promptly when a wingman already has the contact in its sights.
        const bool bJoinFire = !Sight && !bAreaSearch && UsesTacticsV2(Self.Team) && DoctrineFor(Self.Team).bTeamTempo &&
            Self.Build.WeightClass != EWeightClass::Light && Self.EnemySpottedByAlly[Target];
        const double SearchDelay = bAreaSearch ? 16. : bJoinFire ? 1. : 2.;
        if (Sight || Preserving || !Self.bGrounded || SimTime - Self.BlindSince < SearchDelay || Cover ||
            Heat > 0.8)
        {
            Self.bSearching = false;
            return false;
        }
        const bool Arrived = Length2D(Self.SearchGoal - Self.Position) < 1200.;
        if (!Self.bSearching || bAreaSearch != Self.bAreaSearch || SimTime >= Self.NextSearchPlan ||
            (Arrived && SimTime >= Self.NextSearchPlan - (bAreaSearch ? 8. : 6.)))
        {
            if (bAreaSearch)
            {
                if (Arrived && Self.bSearching) ++Self.SearchSweep;
                const double Angle = 45. * ((Self.Index + Self.SearchSweep) % 8);
                const FVec Sweep = Self.bLiveWaypoint ? Self.LiveWaypoint : Map->ThetaObjective() + Direction(Angle, 0.) * 7000.;
                Self.SearchGoal = Map->FindNearestWalkable(Sweep.X, Sweep.Y);
            }
            else Self.SearchGoal = SearchApproach(Self, Self.DelayedEnemyPos[static_cast<std::size_t>(Target)]);
            Self.NextSearchPlan = SimTime + (bAreaSearch ? 10. : 8.);
        }
        Self.bSearching = true;
        Self.bAreaSearch = bAreaSearch;
        Goal = Self.SearchGoal;
        return true;
    }

#include "CanyonTeamRoutes.inl"

    // The bearing a mech walks to close on Goal: straight at it across open ground, otherwise toward the next waypoint
    // of a route that is replanned when the goal moves, the route ages, the mech strays off it or stops progressing.
    double ApproachBearing(FCanyonMech& Self, FVec Goal, bool& bRouted) const
    {
        bRouted = false;
        const FVec ToGoal = Goal - Self.Position;
        const double Dist = Length2D(ToGoal);
        const double Clearance = 0.3 * Map->GridCellCm();
        const bool bPreferRamps = !Self.HasJumpJets();
        if (Length2D(Self.Position - Self.ProgressAnchor) > 400.)
        {
            Self.ProgressAnchor = Self.Position;
            Self.ProgressSince = SimTime;
        }
        if (Dist < 100.) return Self.LegYaw;
        if (Map->IsWalkLineClear(Self.Position, Goal, Clearance, bPreferRamps))
        {
            Self.Route.clear();
            return YawOf(ToGoal);
        }
        const bool bStuck = SimTime - Self.ProgressSince > 2.5;
        const bool bGoalMoved = Length2D(Goal - Self.RouteGoal) > std::max(4000., 0.2 * Dist);
        // Strafing off a leg is fine while the next waypoint stays in clear view; only gross drift is replanned.
        const bool bOffRoute = Self.RouteNext < Self.Route.size() && SimTime - Self.RoutePlannedAt > 1. &&
            DistanceToSegment2D(Self.Position, Self.RouteNext ? Self.Route[Self.RouteNext - 1] : Self.RouteOrigin,
                                Self.Route[Self.RouteNext]) > 4800.;
        const bool bLegBlocked = Self.RouteNext < Self.Route.size() && SimTime - Self.RoutePlannedAt > 0.5 &&
            !Map->IsWalkLineClear(Self.Position, Self.Route[Self.RouteNext]);
        const bool bRetry = Self.Route.empty() && !bGoalMoved && SimTime - Self.RoutePlannedAt < 2.;
        if (!bRetry && (Self.RouteNext >= Self.Route.size() || bGoalMoved || bStuck || bOffRoute || bLegBlocked ||
                        SimTime - Self.RoutePlannedAt > 8.))
        {
            Self.RouteOrigin = Self.Position;
            Self.RouteGoal = Goal;
            Self.RoutePlannedAt = SimTime;
            Self.RouteNext = 0;
            if (bStuck)
            {
                Self.ProgressAnchor = Self.Position;
                Self.ProgressSince = SimTime;
            }
            if (!Navigator.FindRoute(*Map, Self.Position, Goal, Self.Route, bPreferRamps)) Self.Route.clear();
        }
        if (Self.Route.empty()) return YawOf(ToGoal);
        // Pass waypoints already reached, or whose successor is already in clear view.
        while (Self.RouteNext + 1 < Self.Route.size() &&
               (Length2D(Self.Route[Self.RouteNext] - Self.Position) < 300. ||
                Map->IsWalkLineClear(Self.Position, Self.Route[Self.RouteNext + 1], Clearance, bPreferRamps)))
            ++Self.RouteNext;
        const FVec ToWaypoint = Self.Route[Self.RouteNext] - Self.Position;
        bRouted = true;
        return Length2D(ToWaypoint) > 1. ? YawOf(ToWaypoint) : YawOf(ToGoal);
    }

    int ChoosePrimaryObservedEnemy(const FCanyonMech& Self, int AllyFocusEnemy) const
    {
        if (Self.SelectedEnemyIdx >= 0 && (Self.EnemySeenDirect[Self.SelectedEnemyIdx] ||
            SimTime - Self.LastEnemySeenTime[Self.SelectedEnemyIdx] < 12.0))
            return Self.SelectedEnemyIdx;
        if (AllyFocusEnemy >= 0 &&
            SimTime - Self.LastEnemySeenTime[static_cast<std::size_t>(AllyFocusEnemy)] < 10.0)
            return AllyFocusEnemy;

        int Best = -1;
        double BestScore = 1.e18;
        for (const auto& E : Mechs)
        {
            if (E.Team == Self.Team) continue;
            const bool bKnown = Self.EnemySeenDirect[E.Index] || Self.EnemySpottedByAlly[E.Index] ||
                                (SimTime - Self.LastEnemySeenTime[E.Index] < 12.0);
            if (!bKnown) continue;
            const double D = Length2D(Self.DelayedEnemyPos[E.Index] - Self.Position) - (Self.EnemySeenDirect[E.Index] ? 15000. : 0.);
            if (D < BestScore) { BestScore = D; Best = E.Index; }
        }
        return Best;
    }

    // An absent arm or torso is visible. The structure of a part still on the model is known only from a completed scan.
    bool KnownLostSection(const FCanyonMech& Self, const FCanyonMech& Enemy, ERegion Region) const
    {
        return (Enemy.ShedSections & MechChassis::RegionBit(Region)) != 0 ||
               (HasScannedPaperdoll(Self, Enemy.Index) && Enemy.Damage.IsDisabled(Region));
    }

    // True while the pilot is committed to a shot (a beam is burning or a Gauss is charging) and the target it was aiming at can still be
    // pinpointed: alive, in direct sight, the aimed section still alive, the last beam tick did not land on something else (cover, another
    // mech), and no wingman stands in the line. Anything else releases the commitment at once so the gunner can take clean damage elsewhere.
    bool HoldsPrecisionIntent(const FCanyonMech& Self) const
    {
        if (!UsesPrecisionGunnery(Self.Team) || Self.IntentVictim < 0 || Self.IntentVictim >= static_cast<int>(Mechs.size())) return false;
        const std::size_t V = static_cast<std::size_t>(Self.IntentVictim);
        const auto& Victim = Mechs[V];
        if (!Victim.Alive() || Victim.Team == Self.Team || !Self.EnemySeenDirect[V] || KnownLostSection(Self, Victim, Self.IntentRegion)) return false;
        bool bCommitted = false;
        for (const auto& Cyc : Self.Arsenal.Cycles) bCommitted |= Cyc.BurnLeft > 0.02 || Cyc.ChargeStart >= 0.;
        if (!bCommitted) return false;
        if (SimTime - Self.BeamContactTime < 0.3)
        {
            if (Self.BeamContactMech != Self.IntentVictim) return false;
            // The beam is landing on the victim but on another section: only if the aimed one is really covered (a trace to it meets a
            // different part first) does the pilot give it up for the exposed section; otherwise it keeps pinpointing.
            if (Self.BeamContactRegion != Self.IntentRegion)
            {
                const auto Probe = TraceRange(Self.Eye(), Victim.RegionCenter(Self.IntentRegion), Self.Index);
                if (Probe.Mech != Self.IntentVictim || Probe.Region != Self.IntentRegion) return false;
            }
        }
        const double DistCm = Length(Self.DelayedEnemyPos[V] - Self.Eye());
        return !IsAllyInLineOfFire(Self, Direction(Self.LegYaw + Self.TorsoYaw, Self.Pitch), DistCm);
    }

    // The section to actually aim at on a directly visible enemy for the precision gunner. The requested one when a trace to it meets that very
    // section; otherwise (cover, a ridge, another part of the mech in front) the section this pilot's own beam just struck on this victim if
    // it is still alive, else the first live section a trace reaches. Policy choice, alignment, heat and wingman gating are untouched: only
    // the point aimed at moves to damage that can really be done.
    ERegion ExposedAimRegion(const FCanyonMech& Self, const FCanyonMech& Enemy, int EnemyIdx, ERegion Wanted) const
    {
        auto Open = [&](ERegion Region)
        {
            if (KnownLostSection(Self, Enemy, Region)) return false;
            const auto Probe = TraceRange(Self.Eye(), Enemy.RegionCenter(Region), Self.Index);
            return Probe.Mech == EnemyIdx && Probe.Region == Region;
        };
        if (Open(Wanted)) return Wanted;
        if (SimTime - Self.BeamContactTime < 0.3 && Self.BeamContactMech == EnemyIdx && Self.BeamContactRegion != Wanted &&
            !KnownLostSection(Self, Enemy, Self.BeamContactRegion))
            return Self.BeamContactRegion;
        for (const ERegion Region : {ERegion::Hull, ERegion::LeftTorso, ERegion::RightTorso, ERegion::LeftArm, ERegion::RightArm,
                                     ERegion::LeftLeg, ERegion::RightLeg})
            if (Region != Wanted && Open(Region)) return Region;
        return Wanted;
    }

    ERegion ChooseAimRegion(const FCanyonMech& Self, const FCanyonMech& Enemy, int EnemyIdx, int AimChoice) const
    {
        const bool bIdentified = HasIdentifiedContact(Self, EnemyIdx);
        const bool bPaperdollKnown = HasScannedPaperdoll(Self, EnemyIdx);
        // Fast lights (< 40t): legged light is a dead light in 2017 MWO! (Gated on sensor identification)
        if (AimChoice == 2 || (bIdentified && Enemy.Build.Loadout.Chassis().MaxTons <= 35 && AimChoice != 0))
        {
            if (bPaperdollKnown)
            {
                // A scanned paperdoll shows which leg is still standing: shoot the weaker live one, the only one if one is gone, the centre
                // once both are gone. An unscanned light keeps the old prior (left leg).
                const bool bLeftGone = Enemy.Damage.IsDisabled(ERegion::LeftLeg), bRightGone = Enemy.Damage.IsDisabled(ERegion::RightLeg);
                if (bLeftGone && bRightGone) return ERegion::Hull;
                if (bLeftGone) return ERegion::RightLeg;
                if (bRightGone) return ERegion::LeftLeg;
                return ScannedFrontCondition(Enemy, ERegion::LeftLeg) <= ScannedFrontCondition(Enemy, ERegion::RightLeg)
                    ? ERegion::LeftLeg : ERegion::RightLeg;
            }
            return ERegion::LeftLeg;
        }
        if (AimChoice == 1 && bPaperdollKnown)
        {
            if (!Enemy.Damage.IsDisabled(ERegion::RightTorso) &&
                (Enemy.Damage.IsDisabled(ERegion::LeftTorso) ||
                 ScannedFrontCondition(Enemy, ERegion::RightTorso) <= ScannedFrontCondition(Enemy, ERegion::LeftTorso)))
                return ERegion::RightTorso;
            if (!Enemy.Damage.IsDisabled(ERegion::LeftTorso))
                return ERegion::LeftTorso;
        }
        return ERegion::Hull;
    }

    static double DominantProjectileSpeedCm(const FCanyonMech& Self)
    {
        double BestDmg = 0., SpeedCm = 0.;
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const auto W = Self.Arsenal.MountedWeapon(M);
            if (!W || !Self.MountOnline(M)) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            const double ShotDmg = WeaponShotDamage(Spec, Def);
            if (Def.Delivery == Armory::EDelivery::Projectile && ShotDmg > BestDmg)
            {
                BestDmg = ShotDmg;
                SpeedCm = Def.Projectile.MetersPerSecond * 100.0;
            }
            else if (Def.Delivery == Armory::EDelivery::Missile && !Def.Missile.bGuided && ShotDmg > BestDmg)
            {
                BestDmg = ShotDmg;
                SpeedCm = Def.Missile.MetersPerSecond * 100.0;
            }
        }
        return SpeedCm;
    }

    static bool DominantProjectileFalls(const FCanyonMech& Self)
    {
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const auto W = Self.Arsenal.MountedWeapon(M);
            if (W && Self.MountOnline(M) && TimberWolf::WeaponDefinition(*W).Projectile.bFalls)
                return true;
        }
        return false;
    }

    static bool IsUltraFollowupPending(const TimberWolf::FArsenal& Rack, int Mount, const Armory::FProjectile& Gun)
    {
        const auto& Cycle = Rack.Cycles[Mount];
        if (!Gun.ExtraShots || Cycle.LastStart < 0. || Cycle.bUsedExtraShot || Rack.Time >= Cycle.ReadyAt) return false;
        // Give a volley time to finish its shells and make the fresh press before expecting a shield twist.
        const double FollowupAt = Cycle.LastEmission + (Cycle.ShellsLeft + 1) * Gun.ShellDelay;
        return Rack.Time <= FollowupAt + 0.20;
    }

    static bool ShouldPokeTwist(const FCanyonMech& Self, double RangeM)
    {
        double Total = 0., Ready = 0.;
        const auto Online = Self.OnlineMounts();
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const auto W = Self.Arsenal.MountedWeapon(M);
            if (!W || !Online[static_cast<std::size_t>(M)]) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            if (Def.Missile.bGuided) continue;
            const double Dmg = WeaponShotDamage(Spec, Def);
            Total += Dmg;
            const unsigned Group = Self.Arsenal.Groups.Members[M];
            if (!Group) continue;
            if (Self.Arsenal.CanStart(M, Online, Group)) Ready += Dmg;
            if (RangeM <= Spec.MaxMeters && IsUltraFollowupPending(Self.Arsenal, M, Def.Projectile))
            {
                const auto Readout = Self.Arsenal.Readout(M, true);
                if (Readout.State != TimberWolf::EMountState::Offline && Readout.Ammo != 0) return false;
            }
        }
        return Ready <= 0. || Ready < 0.25 * Total;
    }

public:
    // The same finite world/armor query feeds optical convergence, hitscan, bolts and every missile.
    FCanyonContact TraceRange(FVec Start, FVec End, int ShooterIdx) const
    {
        FCanyonContact Closest;
        Closest.Fraction = Map->RaycastWorld(Start, End);
        for (const auto& Target : Mechs)
        {
            FCanyonGeometryHit Hit;
            if (Target.Index != ShooterIdx && Target.Alive() && Target.IntersectBody(Start, End, Hit) &&
                Hit.Fraction < Closest.Fraction)
            {
                static_cast<FCanyonGeometryHit&>(Closest) = Hit;
                Closest.Mech = Target.Index;
            }
        }
        Closest.Point = Closest.HasSurface() ? Start + (End - Start) * Closest.Fraction : End;
        return Closest;
    }

private:
    using FOpticCache = std::array<std::optional<FCanyonContact>, 2>;

    const FCanyonContact& SightForMount(const FCanyonMech& Self, int Mount, FVec Axis, FOpticCache& Cache) const
    {
        auto& Hit = Cache[Self.IsFreeArmMount(Mount) ? 1 : 0];
        if (!Hit) Hit = TraceRange(Self.Eye(), Self.Eye() + Axis * 600000., Self.Index);
        return *Hit;
    }

    // Mirrors RangeWeapons::UpdateWeapons before FArsenal::Advance for straight precision bolts.
    // QueuedGroups includes taps already queued this frame and requests retained by the arsenal.
    bool BuildNativePrecisionGate(const FCanyonMech& Self, const MechBot::FCommand& Cmd, double Dt,
                                  const TimberWolf::FOnlineMounts& Online, FOpticCache& Sights,
                                  TimberWolf::FOnlineMounts& Clear) const
    {
        Clear.fill(true);
        const auto& Arsenal = Self.Arsenal;
        const unsigned Requested = Cmd.Trigger | Arsenal.QueuedGroups();
        bool Blocked = false;
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto& Cycle = Arsenal.Cycles[Mount];
            if (!Online[Mount] || (!(Requested & (Arsenal.Groups.Members[Mount] | TimberWolf::AlphaBit)) &&
                                  Cycle.ChargeStart < 0.)) continue;
            const auto W = Arsenal.MountedWeapon(Mount);
            if (!W) continue;
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            if (Def.Delivery != Armory::EDelivery::Projectile || Def.Projectile.bFalls ||
                (!Def.IsPPC() && Def.Projectile.Charge <= 0.)) continue;
            if (Cycle.ChargeStart >= 0. && !(Cmd.ChargedReleaseMounts & (uint64_t{1} << Mount)))
            {
                Clear[Mount] = false;
                Blocked = true;
                continue;
            }
            if (Cmd.AimDistanceCm <= 0. || Cycle.BurnLeft > 0. ||
                (Cycle.ReadyAt > Arsenal.Time + Dt + 1. / 120. && !Def.Projectile.ExtraShots)) continue;
            const FVec Axis = Self.AimAxisForMount(Mount);
            const auto& Sight = SightForMount(Self, Mount, Axis, Sights);
            const FVec Muzzle = Self.MuzzleOrigin(Mount);
            const FVec Dir = Sight.DirectionFrom(Muzzle, Axis);
            const double Depth = Sight.Mech >= 0 ? Length(Sight.Point - Muzzle) + 1. :
                Cmd.AimDistanceCm - Dot(Muzzle - Self.Eye(), Dir) - 400.;
            const double Reach = std::min(Depth, TimberWolf::Weapons[static_cast<std::size_t>(*W)].MaxMeters * 100.);
            if (Reach <= 0.) continue;
            const auto First = TraceRange(Muzzle, Muzzle + Dir * Reach, Self.Index);
            if (First.HasSurface() && (First.Mech < 0 || Mechs[First.Mech].Team == Self.Team))
            {
                Clear[Mount] = false;
                Blocked = true;
            }
        }
        // Match the Windows walker: a blocked barrel vetoes the entire commanded volley.
        if (Cmd.PrecisionVolleyMounts)
        {
            bool AllClear = Cmd.bReleasePrecisionVolley;
            for (int M = 0; M < Armory::SocketCount && AllClear; ++M)
                if (Cmd.PrecisionVolleyMounts & (uint64_t{1} << M))
                    AllClear = Online[M] && Clear[M] && Arsenal.CanStart(M, Online);
            if (MatchObserver && Cmd.bReleasePrecisionVolley)
                MatchObserver->OnPrecisionVolleyGate(Self, AllClear, SimTime + Dt);
            if (!AllClear)
            {
                for (int M = 0; M < Armory::SocketCount; ++M)
                    if (Cmd.PrecisionVolleyMounts & (uint64_t{1} << M)) Clear[M] = false;
                Blocked = true;
            }
        }
        return Blocked;
    }

    bool IsAllyInLineOfFire(const FCanyonMech& Shooter, FVec AimDir, double EnemyDistCm) const
    {
        const FVec Start = Shooter.Eye();
        const FVec End = Start + AimDir * EnemyDistCm;
        for (const auto& Ally : Mechs)
        {
            if (Ally.Team != Shooter.Team || Ally.Index == Shooter.Index || !Ally.Alive()) continue;
            if (Ally.Body.HasModel())
            {
                FCanyonGeometryHit Hit;
                if (Ally.IntersectBody(Start, End, Hit) && Hit.Fraction < 1.) return true;
            }
            else
            {
                const FVec Rel = Ally.RegionCenter(ERegion::Hull) - Start;
                const double Along = Dot(Rel, AimDir);
                if (Along <= -150. || Along >= EnemyDistCm) continue;
                const FVec Perp = Rel - AimDir * std::max(0., Along);
                if (Length(Perp) < 560.0 * Ally.ChassisScale) return true;
            }
        }
        return false;
    }

    void ApplyDamageToMech(FCanyonMech& Shooter, FCanyonMech& Victim, ERegion HitRegion,
                           FVec ShotTravel, double RawDamage, double SplashFraction = 0.,
                           MechChassis::EArmorFacing KnownFacing = MechChassis::EArmorFacing::Undirected,
                           const FPrecisionTag* Tag = nullptr, const FCanyonShotSource* Source = nullptr)
    {
        if (RawDamage <= 0. || !Victim.Alive()) return;
        const bool bWasAlive = Victim.Alive();
        MechChassis::EArmorFacing Facing = KnownFacing;
        if (Facing == MechChassis::EArmorFacing::Undirected)
        {
            const auto LocalTravel = RotateYaw(ShotTravel, -Victim.LegYaw);
            const MechChassis::FVec3 LocalF{static_cast<float>(LocalTravel.X), static_cast<float>(LocalTravel.Y), static_cast<float>(LocalTravel.Z)};
            Facing = MechChassis::GetImpactFacing(LocalF, Victim.TorsoYaw);
        }
        // Precision measurement. Direct: the shot's own HP on any enemy (no splash, no friendlies), the splash-free share being measured on a
        // copy of the damage model. On-section: only the HP physically lost by the intended section of the intended victim, from before
        // and after figures of that one region, so inward transfer and adjacent splash can never count.
        const bool bCredit = Tag && Tag->bActive() && Shooter.Team != Victim.Team;
        const auto LocalBefore = Victim.Damage.GetHealth(HitRegion);
        double Primary = -1.;
        auto DirectAfter = LocalBefore;
        if (bCredit && SplashFraction > 0.)
        {
            auto Probe = Victim.Damage;
            const auto Own = Probe.ApplyWeaponImpact(HitRegion, static_cast<float>(RawDamage), Facing, 0.f);
            Primary = Own.ArmorDamage + Own.StructureDamage;
            DirectAfter = Probe.GetHealth(HitRegion);
        }
        const auto Res = Victim.Damage.ApplyWeaponImpact(HitRegion, static_cast<float>(RawDamage), Facing, static_cast<float>(SplashFraction));
        for (const ERegion Reg : MechChassis::AllRegions)
            if ((Res.ChangedRegions & MechChassis::RegionBit(Reg)) && Victim.Damage.IsDisabled(Reg))
                Victim.Arsenal.LoseSection(Reg);
        if (Res.ChangedRegions)
            Victim.UpdateShedSections();

        const double Applied = Res.ArmorDamage + Res.StructureDamage;
        if (MatchObserver && Applied > 0.)
        {
            if (Source) MatchObserver->OnResolvedImpact(Shooter, Victim, HitRegion, Applied, SimTime + PhysicsDt, *Source);
            else MatchObserver->OnImpact(Shooter, Victim, HitRegion, Applied, SimTime + PhysicsDt);
        }
        if (HitRegion == ERegion::Hull) Victim.DamageTakenHull += Applied;
        else Victim.DamageTakenShield += Applied;

        if (Shooter.Team == Victim.Team)
        {
            Shooter.FriendlyDamageDealt += Applied;
            Shooter.FriendlyByDelivery[static_cast<std::size_t>(DamageDelivery & 3)] += Applied;
            if (Shooter.IntentVictim >= 0 && Shooter.IntentVictim < static_cast<int>(Mechs.size()) &&
                Length2D(Victim.Position - Mechs[static_cast<std::size_t>(Shooter.IntentVictim)].Position) < Length2D(Victim.Position - Shooter.Position))
                Shooter.FriendlyNearTarget += Applied;
            return;
        }

        Shooter.EnemyDamageDealt += Applied;
        if (bCredit)
        {
            const double Direct = Primary >= 0. ? Primary : Applied;
            Shooter.PrecisionDirectDamage += Direct;
            (Tag->bBeam ? Shooter.PrecisionBeamDirectDamage : Shooter.PrecisionVolleyDirectDamage) += Direct;
            if (Victim.Index == Tag->Victim && HitRegion == Tag->Region)
            {
                // A splashing PPC can sever an arm by destroying its torso after striking the arm.
                // Only the plate it actually hit and the structure removed by the primary impact count.
                const auto& After = Primary >= 0. ? DirectAfter : Victim.Damage.GetHealth(HitRegion);
                const bool Rear = Facing == MechChassis::EArmorFacing::Rear && MechChassis::HasSeparateRearArmor(HitRegion);
                const double PlateLoss = Rear ? LocalBefore.RearArmor - After.RearArmor : LocalBefore.FrontArmor - After.FrontArmor;
                const double Lost = std::clamp(PlateLoss + LocalBefore.Structure - After.Structure, 0., Direct);
                Shooter.PrecisionOnSectionDamage += Lost;
                (Tag->bBeam ? Shooter.PrecisionBeamOnSectionDamage : Shooter.PrecisionVolleyOnSectionDamage) += Lost;
            }
        }
        Shooter.EnemyDamageMeters += Applied * 0.01 * Length2D(Shooter.Position - Victim.Position);
        if (bWasAlive && !Victim.Alive()) ++Shooter.Kills;

        // Focus-fire (once per damage event, however many wingmen share the focus) and R-spot credit (to every genuine originating
        // observer: an operational wingman whose own live sensor return is on this victim).
        if (CommsOn(Shooter.Team))
        {
            bool bFocused = false;
            for (auto& Ally : Mechs)
            {
                if (Ally.Team != Shooter.Team || Ally.Index == Shooter.Index || !Ally.ReactorOnline() || Ally.SharedSelection != Victim.Index) continue;
                bFocused = true;
                if (Ally.SensorContact[static_cast<std::size_t>(Victim.Index)]) Ally.SpotAssistDamage += Applied;
            }
            if (bFocused) Shooter.FocusFireDamageDealt += Applied;
        }
    }

    void ResolveContact(FCanyonMech& Shooter, const FCanyonContact& Hit, FVec Travel,
                        const TimberWolf::FWeaponSpec& Spec, double Amount, double DistanceCm, double Splash = 0.,
                        const FPrecisionTag* Tag = nullptr, const FCanyonShotSource* Source = nullptr)
    {
        if (Hit.Mech < 0)
        {
            if (MatchObserver && Source && Hit.HasSurface())
                MatchObserver->OnWorldImpact(Shooter, *Source, Hit.Point, DistanceCm, SimTime + PhysicsDt);
            return;
        }
        const double Damage = Amount * TimberWolf::DamageFraction(Spec, DistanceCm * .01);
        ApplyDamageToMech(Shooter, Mechs[Hit.Mech], Hit.Region, Travel, Damage, Splash, Hit.Facing, Tag, Source);
    }

    void FireBeam(FCanyonMech& M, FVec Origin, FVec ViewAxis, const FCanyonContact& Sight,
                  const TimberWolf::FWeaponSpec& Spec, double Amount, const FCanyonShotSource& Source)
    {
        const double Reach = Spec.MaxMeters * 100.;
        const FVec Offset = Sight.Point - Origin;
        const bool Converged = Sight.HasSurface() && Dot(Offset, ViewAxis) > 0. && Dot(Offset,Offset) <= Reach*Reach;
        const FVec End = Converged ? Sight.Point : Origin + Sight.DirectionFrom(Origin, ViewAxis) * Reach;
        auto Hit = TraceRange(Origin, End, M.Index);
        // The game preserves the optical endpoint if roundoff omits it on the muzzle segment.
        if (Converged && !Hit.HasSurface()) Hit = Sight;
        M.BeamContactMech = Hit.Mech;
        M.BeamContactRegion = Hit.Region;
        M.BeamContactTime = SimTime;
        const FPrecisionTag Tag{M.IntentVictim, M.IntentRegion, true, true};
        DamageDelivery = 0;
        ResolveContact(M, Hit, Hit.Point-Origin, Spec, Amount, Length(Hit.Point-Origin), 0., &Tag, &Source);
    }

    void LaunchMissile(FCanyonMech& M, int Mount, TimberWolf::EWeapon Weapon, FVec Axis, const FCanyonContact& Sight)
    {
        const auto& Rack = TimberWolf::WeaponDefinition(Weapon).Missile;
        FSimMissile Shot;
        Shot.Source = {Mount, Weapon, SimTime + PhysicsDt, !M.bGrounded};
        Shot.ShooterIdx = M.Index;
        Shot.Weapon = Weapon;
        Shot.TargetIdx = M.LockedEnemyIdx;
        Shot.Start = Shot.Position = M.MuzzleOrigin(Mount, static_cast<int>(M.NextTube[Mount]++));
        Shot.Direction = Shot.LaunchDirection = Sight.DirectionFrom(Shot.Start, Axis);
        Shot.bLaunchedGuided = Shot.bGuided = Rack.bGuided && Shot.TargetIdx >= 0 && M.MissileLockFraction >= .95;
        if (Rack.bNeedsLock)
        {
            if (!Shot.bGuided) return;
            Shot.GuideRegion = TimberWolf::StreakRegions[M.Rng.Next() % TimberWolf::StreakRegions.size()];
        }
        const bool Direct = !Shot.bGuided || M.EnemySeenDirect[Shot.TargetIdx];
        Shot.SpeedCmPerSec = Rack.MetersPerSecond * 100. * (Direct ? Rack.DirectSpeedScale : 1.);
        const FVec Center = Shot.bGuided ? Mechs[Shot.TargetIdx].RegionCenter(Shot.GuideRegion)
            : Shot.Start + Shot.Direction * (TimberWolf::Weapons[static_cast<std::size_t>(Weapon)].MaxMeters * 100.);
        const FVec ToCenter = Center - Shot.Start;
        const FVec Aim = UnitOr(ToCenter, Shot.Direction);
        // The client's missile spread is a fixed-diameter disk in metres projected into the shot frame.
        const double Radius = std::sqrt(M.Rng.Uniform()) * 50. * (Direct ? Rack.DirectSpreadDegrees : Rack.SpreadDegrees);
        const double Angle = 2. * MechBot::Pi * M.Rng.Uniform();
        Shot.TargetOffset = ShotOffset(Aim, Radius*std::cos(Angle), Radius*std::sin(Angle));
        if (Shot.bGuided && Rack.bNeedsLock) Shot.Direction = Aim;
        else if (Shot.bGuided)
            Shot.ArcHeightCm = std::clamp(Length(ToCenter) * (Direct ? .08 : .32), 90., Direct ? 1600. : 18500.);
        else Shot.Direction = UnitOr(Shot.Direction + Shot.TargetOffset * (1./2500.), Shot.Direction);
        Missiles.push_back(Shot);
    }

    bool StepMissile(FSimMissile& Shot, double Dt)
    {
        const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(Shot.Weapon)];
        auto& Shooter = Mechs[Shot.ShooterIdx];
        if (Shot.bGuided)
        {
            if (!Mechs[Shot.TargetIdx].Alive()) Shot.bGuided = false;
            if (TimberWolf::WeaponDefinition(Shot.Weapon).Missile.bNeedsLock &&
                (Shooter.LockedEnemyIdx != Shot.TargetIdx || Shooter.MissileLockFraction < 1.)) Shot.bGuided = false;
        }
        for (double Left = Dt; Left > 1.e-8; )
        {
            const double Step = std::min(Left, 1./120.);
            Left -= Step;
            double Travel = Shot.SpeedCmPerSec * Step;
            if (Shot.bGuided)
            {
                const FVec Center = Mechs[Shot.TargetIdx].RegionCenter(Shot.GuideRegion);
                const FVec FromStart = Center - Shot.Start;
                const double Span = std::max(1., Length(FromStart));
                const double Ahead = Dot(Center + Shot.TargetOffset - Shot.Position, FromStart) / Span;
                if (Ahead > 0.)
                {
                    const double T = std::clamp((Span - Ahead + 650.) / Span, 0., 1.);
                    FVec Guide = Shot.Start + FromStart*T + Shot.TargetOffset*std::min(1., T*Span/2500.);
                    Guide.Z += 4.*Shot.ArcHeightCm*T*(1.-T);
                    const FVec ToGuide = Guide - Shot.Position;
                    Shot.Direction = UnitOr(ToGuide, Shot.Direction);
                    if (T >= 1. && Dot(ToGuide, ToGuide) <= Travel*Travel) Shot.bGuided = false;
                }
                else Shot.bGuided = false;
            }
            else if (!Shot.bLaunchedGuided && Shot.Travel >= 2500.) Shot.Direction = Shot.LaunchDirection;

            const FVec FromMuzzle = Shot.Position - Shot.Start;
            const double Reach = Spec.MaxMeters * 100.;
            const FVec Next = FromMuzzle + Shot.Direction*Travel;
            const bool AtRange = Dot(Next, Next) >= Reach*Reach;
            if (AtRange)
            {
                const double Along = Dot(FromMuzzle, Shot.Direction);
                Travel = std::max(0., std::sqrt(std::max(0., Along*Along + Reach*Reach - Dot(FromMuzzle,FromMuzzle))) - Along);
            }
            const FVec End = Shot.Position + Shot.Direction*Travel;
            const auto Hit = TraceRange(Shot.Position, End, Shot.ShooterIdx);
            if (Hit.HasSurface())
            {
                DamageDelivery = 3;
                ResolveContact(Shooter, Hit, Shot.Direction, Spec, Spec.Damage, Length(Hit.Point-Shot.Start), 0., nullptr, &Shot.Source);
                return true;
            }
            Shot.Position = End;
            Shot.Travel += Travel;
            if (AtRange) return true;
        }
        return false;
    }

    void StepProjectilesAndMissiles(double Dt)
    {
        for (std::size_t I = 0; I < Projectiles.size();)
        {
            auto& P = Projectiles[I];
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(P.Weapon)];
            const double Remaining = Spec.MaxMeters * 100. - P.Travel;
            const double Step = std::min(Dt, Remaining / P.SpeedCmPerSec);
            const FVec NextVel{P.Velocity.X, P.Velocity.Y, P.Velocity.Z - P.GravityCmPerSec2*Step};
            const FVec End = P.Position + (P.Velocity + NextVel)*(.5*Step);
            const auto Hit = TraceRange(P.Position, End, P.ShooterIdx);
            const double Travel = P.SpeedCmPerSec * Step;
            const FPrecisionTag Tag{P.IntentVictim, P.IntentRegion, false, P.bPrecisionTracked};
            DamageDelivery = 2;
            if (Hit.HasSurface())
                ResolveContact(Mechs[P.ShooterIdx], Hit, End-P.Position, Spec, Spec.Damage,
                               P.Travel + Travel*Hit.Fraction, TimberWolf::WeaponDefinition(P.Weapon).Projectile.Splash, &Tag, &P.Source);
            P.Position = End;
            P.Velocity = NextVel;
            P.Travel += Travel;
            if (Hit.HasSurface() || Travel >= Remaining) { P = Projectiles.back(); Projectiles.pop_back(); }
            else ++I;
        }
        for (std::size_t I = 0; I < Missiles.size();)
        {
            if (StepMissile(Missiles[I], Dt)) { Missiles[I] = Missiles.back(); Missiles.pop_back(); }
            else ++I;
        }
    }

    void AcquireHudContact(FCanyonMech& Pilot)
    {
        const int Previous = Pilot.HudSelection.value_or(-1);
        const auto Returned = [&](int Target)
        {
            return Target >= 0 && Target < static_cast<int>(Mechs.size()) && Pilot.ReactorOnline() &&
                   (Pilot.SensorContact[Target] || Pilot.EnemySpottedByAlly[Target]);
        };
        const int Wanted = Pilot.SelectedEnemyIdx;
        const int Next = Pilot.ContactTiming.Update(Previous, Wanted, Returned(Previous), Returned(Wanted), SimTime);
        Pilot.HudSelection = Next;
        if (Next == Previous) return;
        Pilot.LockedEnemyIdx = -1;
        Pilot.MissileLockFraction = 0.;
        if (Next >= 0)
        {
            // The cockpit restores only elapsed scan time on re-selection. Inactive entries
            // have already drained at one second per second, as in the walker's contact memory.
            auto& Scan = Pilot.Scans[Next];
            const double Elapsed = Scan.Elapsed;
            Scan = {};
            Scan.Elapsed = Elapsed;
        }
    }

    void UpdateSensorsAndPerception(double Dt)
    {
        const int N = static_cast<int>(Mechs.size());
        // 1. Cockpit visibility and the weapon-axis sensor return are independent sources.
        for (int I = 0; I < N; ++I)
        {
            auto& Viewer = Mechs[static_cast<std::size_t>(I)];
            if (!Viewer.Alive()) continue;
            const FVec VOrigin = Viewer.Eye();
            const FCanyonCockpitView View(Viewer.LegYaw + Viewer.TorsoYaw, Viewer.Pitch);
            const FVec SensorAxis = Viewer.bArmLocked ? View.Forward
                : Direction(Viewer.LegYaw + Viewer.WeaponYaw, Viewer.WeaponPitch);
            for (int J = 0; J < N; ++J)
            {
                const auto& Target = Mechs[static_cast<std::size_t>(J)];
                if (Viewer.Team == Target.Team || !Target.Alive())
                {
                    const auto& Fix = Viewer.FriendlyFixes[J];
                    const bool bFollowingAlly = Target.Team == Viewer.Team && Fix.bVisual && SimTime - Fix.At <= .3;
                    if (Viewer.ReactorOnline() && (Viewer.EnemySeenDirect[J] || bFollowingAlly) && !Target.Alive())
                    {
                        const FVec Point = Target.RegionCenter(ERegion::Hull);
                        if (View.Contains(Point - VOrigin) && !TraceRange(VOrigin, Point, I).HasSurface())
                        {
                            Viewer.WitnessedDestruction[J] = true;
                            Viewer.LastEnemySeenTime[J] = -100.;
                        }
                    }
                    Viewer.RecordDirectSight(J, false, SimTime);
                    Viewer.SensorContact[J] = false;
                    continue;
                }
                const FVec TCenter = Target.RegionCenter(ERegion::Hull);
                const FVec Head = Target.RegionCenter(ERegion::Cockpit);
                const FVec ToHead = Head - VOrigin;
                const bool SensorCone = Viewer.ReactorOnline() &&
                    Length2D(Target.Position - Viewer.Position) <= RangeSensors::DirectRangeCm &&
                    Dot(UnitOr(ToHead, {}), SensorAxis) > 0.5;
                const bool HullInView = Viewer.ReactorOnline() && View.Contains(TCenter - VOrigin);
                const bool HeadInView = Viewer.ReactorOnline() && View.Contains(ToHead);
                const auto SeesSurface = [&](FVec Point)
                {
                    const FVec End = Point + UnitOr(Point - VOrigin, {}) * (600. * Target.ChassisScale);
                    return TraceRange(VOrigin, End, I).Mech == J;
                };
                const bool HullClear = (HullInView || SensorCone) && SeesSurface(TCenter);
                const bool HeadClear = !(HullClear && HullInView) && (HeadInView || (SensorCone && !HullClear)) && SeesSurface(Head);
                Viewer.RecordDirectSight(J, (HullInView && HullClear) || (HeadInView && HeadClear), SimTime);
                Viewer.SensorContact[J] = SensorCone && (HullClear || HeadClear);
            }
        }

        // 2. Allied 'R' Spotting (matches ARangeGameMode::HasAlliedSpot). Every pilot first publishes its selected enemy only while it
        //    holds a genuine live sensor return on it (SharedSelection), after all commands of the tick, so no consumer depends on command
        //    order. A spot is then an operational wingman's published selection; it is never relayed, and nothing is shared while the
        //    team's radio is Off.
        for (int I = 0; I < N; ++I)
        {
            auto& Mech = Mechs[static_cast<std::size_t>(I)];
            const int Sel = Mech.SelectedHudContact();
            Mech.SharedSelection = (CommsOn(Mech.Team) && Mech.ReactorOnline() && Sel >= 0 && Sel < N &&
                                    Mechs[static_cast<std::size_t>(Sel)].Alive() && Mech.SensorContact[static_cast<std::size_t>(Sel)]) ? Sel : -1;
        }
        for (int I = 0; I < N; ++I)
        {
            auto& Viewer = Mechs[static_cast<std::size_t>(I)];
            Viewer.EnemySpottedByAlly.fill(false);
            if (!Viewer.ReactorOnline() || !CommsOn(Viewer.Team)) continue;
            for (const auto& Ally : Mechs)
            {
                if (Ally.Team != Viewer.Team || Ally.Index == Viewer.Index || !Ally.ReactorOnline()) continue;
                if (Ally.SharedSelection >= 0) Viewer.EnemySpottedByAlly[static_cast<std::size_t>(Ally.SharedSelection)] = true;
            }
        }

        // 2b. Deliver the same voice packets used by the live cockpit adapter.
        if (Dt > 0.) BroadcastCallouts();

        // 3. Advance FTargetScan & LRM Missile Lock + Delayed Human Perception Snapshot
        for (int I = 0; I < N; ++I)
        {
            auto& Viewer = Mechs[static_cast<std::size_t>(I)];
            if (!Viewer.Alive()) continue;

            // Ornstein-Uhlenbeck human aim wander
            if (Dt > 0.)
            {
                const double A = std::exp(-Dt / std::max(0.05, Viewer.Skill.AimNoiseTau));
                const double B = Viewer.Skill.AimNoiseDeg * std::sqrt(std::max(0., 1. - A * A));
                Viewer.AimNoiseDeg.X = Viewer.AimNoiseDeg.X * A + B * Viewer.Rng.Normal();
                Viewer.AimNoiseDeg.Y = Viewer.AimNoiseDeg.Y * A + B * Viewer.Rng.Normal();
            }

            for (int J = 0; J < N; ++J)
            {
                if (Viewer.Team == Mechs[static_cast<std::size_t>(J)].Team) continue;
                const auto& Target = Mechs[static_cast<std::size_t>(J)];
                if (!Target.Alive())
                {
                    Viewer.Scans[static_cast<std::size_t>(J)] = {};
                    continue;
                }
                const double Dist = Length2D(Target.Position - Viewer.Position);
                // RangeWeapons.cpp UpdateWeapons: the pilot's own scan of its own selected contact runs while IsSensorContact holds
                // (own R-grade return or an allied R spot, operational); a wingman's finished scan is never copied and a voice-only or
                // merely visual (1150 m) contact gives no progress. Distance is horizontal actor centre to actor centre.
                const bool bVisible = HasCurrentSensorContact(Viewer, J);
                Viewer.Scans[static_cast<std::size_t>(J)].Advance(Dt, Dist, bVisible, RangeSensors::DirectRangeCm);
            }

            // The headless seeker operates on its pilot's held R contact.
            const int Sel = Viewer.SelectedHudContact();
            bool bHasLauncher = false;
            if (Sel >= 0 && Viewer.ReactorOnline())
                for (int Mount = 0; Mount < Armory::SocketCount && !bHasLauncher; ++Mount)
                    bHasLauncher = TimberWolf::IsGuidedRack(Viewer.Arsenal.MountedWeapon(Mount)) && Viewer.MountOnline(Mount);
            if (!bHasLauncher) { Viewer.LockedEnemyIdx = -1; Viewer.MissileLockFraction = 0.; }
            else if (Viewer.SensorContact[Sel] || Viewer.EnemySpottedByAlly[Sel])
            {
                const FVec ToSel = Mechs[static_cast<std::size_t>(Sel)].RegionCenter(ERegion::Hull) - Viewer.Eye();
                const FVec Sight = Direction(Viewer.LegYaw + Viewer.TorsoYaw, Viewer.Pitch);
                if (MechBot::AngleBetween(Sight, ToSel) <= 14.0)
                {
                    if (Viewer.LockedEnemyIdx != Sel) { Viewer.LockedEnemyIdx = Sel; Viewer.MissileLockFraction = 0.; }
                    Viewer.MissileLockFraction = std::min(1.0, Viewer.MissileLockFraction + Dt / 1.35);
                }
                else Viewer.MissileLockFraction = std::max(0., Viewer.MissileLockFraction - Dt / 2.0);
            }
            else Viewer.MissileLockFraction = std::max(0., Viewer.MissileLockFraction - Dt / 1.5);

            // Sample perception with ReactionTime smoothing
            if (SimTime - Viewer.LastPerceptionSample >= std::max(0.08, 0.5 * Viewer.Skill.ReactionTime))
            {
                const double SampleDt = std::max(0.08, SimTime - Viewer.LastPerceptionSample);
                Viewer.LastPerceptionSample = SimTime;
                for (int J = 0; J < N; ++J)
                {
                    const auto& E = Mechs[static_cast<std::size_t>(J)];
                    if (E.Team == Viewer.Team || !E.Alive()) continue;
                    SampleContact(Viewer, E, SimTime, SampleDt);
                }
            }
        }
    }

    void StepSinglePhysicsTick(const std::vector<FTacticalAction>& Actions, double Dt)
    {
        const int N = static_cast<int>(Mechs.size());
        std::array<MechBot::FCommand, kMaxMechs> Commands{};
        for (int I = 0; I < N; ++I)
        {
            if (!Mechs[static_cast<std::size_t>(I)].Alive()) continue;
            const FTacticalAction Act = I < static_cast<int>(Actions.size()) ? Actions[static_cast<std::size_t>(I)] : FTacticalAction{};
            auto& Pilot = Mechs[static_cast<std::size_t>(I)];
            if (MatchObserver || PoptartHook)
            {
                FCanyonFireTrace Trace;
                const int Preferred = PoptartHook ? PoptartHook->PreferredAirborneTarget(I) : -1;
                Commands[I] = TranslateTacticalAction(Pilot, Act, Dt, &Trace, Preferred);
                if (PoptartHook) PoptartHook->RefineTracedCommand(*this, Pilot, Act, Commands[I], Trace, Dt);
                if (MatchObserver) MatchObserver->OnCommand(*this, Pilot, Trace, Act, Commands[I]);
            }
            else
            {
                Commands[I] = TranslateTacticalAction(Pilot, Act, Dt);
            }
            AcquireHudContact(Pilot);
            if (JumpTelemetry && I == JumpTelemetry->Focal)
                JumpTelemetry->BeforeMove(*Map, Mechs[static_cast<std::size_t>(I)], Mechs, Act.JumpJet, Commands[I].bJets, SimTime);
        }

        // 1. Advance drive, jump jets, Canyon terrain walkability & actuator slews
        for (int I = 0; I < N; ++I)
        {
            auto& M = Mechs[static_cast<std::size_t>(I)];
            if (!M.Alive()) continue;
            const auto& Cmd = Commands[I];
            const bool bOnline = M.ReactorOnline();

            const bool bLegged = M.Damage.IsDisabled(ERegion::LeftLeg) || M.Damage.IsDisabled(ERegion::RightLeg);
            TimberWolf::FDriveCalibration EffDrive = M.Drive;
            if (bLegged) { EffDrive.Forward *= 0.5; EffDrive.Reverse *= 0.5; }

            const bool bPoweredJump = bOnline && Cmd.bJets && M.HasJumpJets() && M.JetFuel > 0.02;
            const bool bDrivingGround = M.bGrounded && !bPoweredJump;
            if (M.bGrounded) M.AirTravelYaw = M.LegYaw;
            const auto StepOut = TimberWolf::AdvanceDrive(M.Speed, bOnline ? Cmd.Drive : 0., Dt, EffDrive, bDrivingGround);
            const double Mobility = MechChassis::HasSideMountedEngine(M.Damage.Definition().Engine) &&
                (M.Damage.IsDisabled(ERegion::LeftTorso) || M.Damage.IsDisabled(ERegion::RightTorso)) ? 0.8 : 1.0;
            M.Speed = StepOut.Speed;
            const double Turn = bOnline ? std::clamp(static_cast<double>(Cmd.Steer), -1., 1.) * StepOut.MaxTurn * Mobility : 0.;
            const double MidYaw = M.LegYaw + .5 * Turn;
            FVec HorizTravel = RotateYaw({StepOut.Travel, 0., 0.}, MidYaw);
            if (!bDrivingGround)
            {
                const auto Air = TimberWolf::AdvanceJetTravel(M.Speed, M.AirTravelYaw, MidYaw,
                    bPoweredJump ? Cmd.Drive : 0., EffDrive.Forward, Dt);
                M.Speed = Air.Speed;
                M.AirTravelYaw = Air.Yaw;
                HorizTravel = {Air.X, Air.Y, 0.};
            }
            else M.AirTravelYaw = MidYaw;
            M.LegYaw += Turn;

            const FVec CandidatePos = M.Position + HorizTravel;
            const double TravelCm = std::max(1., Length2D(HorizTravel));
            if (Map->IsWalkable(CandidatePos.X, CandidatePos.Y))
            {
                M.Position.X = CandidatePos.X;
                M.Position.Y = CandidatePos.Y;
            }
            // Against a cliff or rock proxy, slide along it on whichever axis stays walkable, keeping that share of speed.
            else if (Map->IsWalkable(CandidatePos.X, M.Position.Y))
            {
                M.Position.X = CandidatePos.X;
                M.Speed *= std::max(0.25, std::abs(HorizTravel.X) / TravelCm);
            }
            else if (Map->IsWalkable(M.Position.X, CandidatePos.Y))
            {
                M.Position.Y = CandidatePos.Y;
                M.Speed *= std::max(0.25, std::abs(HorizTravel.Y) / TravelCm);
            }
            else
            {
                M.Speed *= 0.25; // Brushed against Canyon cliff/rock proxy
            }

            // Jump jets & vertical floor tracking
            if (bPoweredJump)
            {
                M.bJetsActive = true;
                M.JetFuel = std::max(0., M.JetFuel - Dt * M.Build.Loadout.JetFuelRate());
                M.VerticalVelCmPerSec = std::min(1450., M.VerticalVelCmPerSec + 1850. * Dt);
                M.bGrounded = false;
            }
            else
            {
                M.bJetsActive = false;
                if (M.bGrounded && M.HasJumpJets()) M.JetFuel = std::min(1.0, M.JetFuel + Dt * 0.16);
                M.VerticalVelCmPerSec -= 980.0 * Dt;
            }
            const double FloorZ = Map->FloorHeightCm(M.Position.X, M.Position.Y);
            M.Position.Z += M.VerticalVelCmPerSec * Dt;
            if (M.Position.Z <= FloorZ + 2.0)
            {
                M.Position.Z = FloorZ;
                M.VerticalVelCmPerSec = 0.;
                M.bGrounded = true;
            }

            if (bOnline)
            {
                M.bArmLocked = Cmd.bArmLocked;
                const float Scale = static_cast<float>(Mobility);
                const float AimYaw = Cmd.DesiredYaw - (Cmd.bStabilizeAimYaw ? static_cast<float>(Turn) : 0.f);
                M.YawAxis.Advance(M.TorsoYaw, M.WeaponYaw, AimYaw, static_cast<float>(Dt), Cmd.bArmLocked, Scale);
                M.PitchAxis.Advance(M.Pitch, M.WeaponPitch, Cmd.DesiredPitch, static_cast<float>(Dt), Cmd.bArmLocked, Scale);
            }
        }

        // 2. Mech-to-mech capsule separation & Teammate reverse/firing-lane blocking telemetry
        for (int I = 0; I < N; ++I)
        {
            if (!Mechs[static_cast<std::size_t>(I)].Alive()) continue;
            for (int J = I + 1; J < N; ++J)
            {
                if (!Mechs[static_cast<std::size_t>(J)].Alive()) continue;
                auto& A = Mechs[static_cast<std::size_t>(I)];
                auto& B = Mechs[static_cast<std::size_t>(J)];
                const FVec Diff = B.Position - A.Position;
                const double Dist2D = Length2D(Diff);
                const double MinSep = 480.0 * (A.ChassisScale + B.ChassisScale);
                if (Dist2D < MinSep && std::abs(Diff.Z) < 900.0)
                {
                    const FVec Push = (Dist2D > 1. ? FVec{Diff.X / Dist2D, Diff.Y / Dist2D, 0.} : FVec{1., 0., 0.}) * (0.5 * (MinSep - Dist2D));
                    if (Map->IsWalkable(A.Position.X - Push.X, A.Position.Y - Push.Y)) { A.Position.X -= Push.X; A.Position.Y -= Push.Y; }
                    if (Map->IsWalkable(B.Position.X + Push.X, B.Position.Y + Push.Y)) { B.Position.X += Push.X; B.Position.Y += Push.Y; }

                    // Penalize body-blocking an ally trying to reverse into cover!
                    if (A.Team == B.Team)
                    {
                        if (A.Speed < -200.) B.BlockedAllyLaneSeconds += Dt;
                        if (B.Speed < -200.) A.BlockedAllyLaneSeconds += Dt;
                    }
                }
            }
        }

        if (MatchObserver) MatchObserver->AfterMovement(*this, SimTime + Dt);
        if (JumpTelemetry && JumpTelemetry->Focal >= 0 &&
            JumpTelemetry->Focal < static_cast<int>(Mechs.size()) &&
            Mechs[static_cast<std::size_t>(JumpTelemetry->Focal)].Alive())
        {
            JumpTelemetry->AfterMove(*Map, Mechs[static_cast<std::size_t>(JumpTelemetry->Focal)], Mechs, SimTime + Dt);
        }

        // 3. Advance arsenals & emit beams, streams, projectiles, and missiles
        for (int I = 0; I < N; ++I)
        {
            auto& M = Mechs[static_cast<std::size_t>(I)];
            if (!M.Alive()) continue;
            const auto& Cmd = Commands[I];
            M.Arsenal.QueueGroups(Cmd.TappedGroups);
            const auto Online = M.OnlineMounts();
            const auto Sinks = M.HeatSinks();
            const int Locked = M.LockedEnemyIdx;
            const double StreakRange = Locked >= 0 && Locked == M.SelectedHudContact() && M.MissileLockFraction >= 1. &&
                (M.SensorContact[Locked] || M.EnemySpottedByAlly[Locked]) && Mechs[Locked].Alive() ?
                .01 * Length(Mechs[Locked].RegionCenter(ERegion::Hull) - M.Eye()) : -1.;
            FOpticCache SightCache;
            TimberWolf::FOnlineMounts ClearMounts;
            const bool NativeGate = DoctrineFor(M.Team).bNativePrecisionGate;
            bool bHasClearMask = NativeGate ?
                BuildNativePrecisionGate(M, Cmd, Dt, Online, SightCache, ClearMounts) :
                PoptartHook && PoptartHook->BuildClearToFire(*this, M, Cmd, ClearMounts);
            // An early return from the gunner releases the input button. A charged rifle
            // must still wait for a deliberate shot, including during headless training.
            if (!NativeGate)
                for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
                {
                    if (M.Arsenal.Cycles[Mount].ChargeStart < 0. ||
                        (Cmd.ChargedReleaseMounts & (uint64_t{1} << Mount))) continue;
                    if (!bHasClearMask) ClearMounts.fill(true);
                    ClearMounts[Mount] = false;
                    bHasClearMask = true;
                }
            const auto Emitted = M.Arsenal.Advance(Dt, Cmd.Trigger, Online, M.ReactorOnline(), false, Sinks, true, StreakRange, bHasClearMask ? &ClearMounts : nullptr);
            if (M.Arsenal.Shutdown && !M.bWasShutdown) ++M.Shutdowns;
            M.bWasShutdown = M.Arsenal.Shutdown;

            // Arm and torso have independent aim axes. All emitting mounts on one axis share its optical contact.
            bool bGaussReleased = false, bPpcReleased = false;
            for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
            {
                const auto& E = Emitted[static_cast<std::size_t>(Mount)];
                if (E.BeamDamage <= 0. && !E.Rounds && !E.Missiles) continue;
                const auto W = M.Arsenal.MountedWeapon(Mount);
                if (!W) continue;
                const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
                const auto& Def = TimberWolf::WeaponDefinition(*W);
                if (MatchObserver) MatchObserver->OnEmission(*this, M, Mount, Cmd.AimRegion, Def.Id, E, SimTime + Dt);
                if (JumpTelemetry && I == JumpTelemetry->Focal && !M.bGrounded &&
                    M.SelectedEnemyIdx >= 0 && M.SelectedEnemyIdx < static_cast<int>(Mechs.size()) &&
                    !Def.Missile.bGuided && (E.Rounds || E.Missiles || (E.Starts && E.BeamDamage > 0.)))
                {
                    JumpTelemetry->Fired(*Map, M, Mechs[static_cast<std::size_t>(M.SelectedEnemyIdx)], Mount, Cmd.AimRegion, Def.Id, SimTime + Dt);
                }
                if (E.Rounds && Def.Delivery == Armory::EDelivery::Projectile)
                {
                    bGaussReleased |= Def.Projectile.Charge > 0.;
                    bPpcReleased |= Def.IsPPC();
                }
                const FVec ViewAxis = M.AimAxisForMount(Mount), Origin = M.MuzzleOrigin(Mount);
                const auto& Sight = SightForMount(M, Mount, ViewAxis, SightCache);
                const FCanyonShotSource Source{Mount, *W, SimTime + Dt, !M.bGrounded};
                if (E.BeamDamage > 0.) FireBeam(M, Origin, ViewAxis, Sight, Spec, E.BeamDamage, Source);
                const FVec Axis = Sight.DirectionFrom(Origin, ViewAxis);
                for (int R = 0; R < E.Rounds; ++R)
                {
                    if (Def.Delivery == Armory::EDelivery::Stream)
                    {
                        const double Width = Def.Stream.SpreadDegrees * .008;
                        const FVec Dir = UnitOr(Axis + ShotOffset(Axis, M.Rng.Range(-Width,Width), M.Rng.Range(-Width,Width)), Axis);
                        const auto Hit = TraceRange(Origin, Origin + Dir*(Spec.MaxMeters*100.), M.Index);
                        DamageDelivery = 1;
                        ResolveContact(M, Hit, Dir, Spec, Spec.Damage, Length(Hit.Point-Origin), 0., nullptr, &Source);
                    }
                    else if (Def.Delivery == Armory::EDelivery::Projectile)
                    {
                        const int Count = std::max(1, Def.Projectile.Pellets);
                        for (int K = 0; K < Count; ++K)
                        {
                            FSimProjectile P;
                            P.Source = Source;
                            P.ShooterIdx = M.Index; P.Weapon = *W; P.Position = Origin;
                            P.SpeedCmPerSec = Def.Projectile.MetersPerSecond * 100.;
                            P.Velocity = PelletSpreadAxis(Axis, Def.Projectile.SpreadDegrees, K, Count) * P.SpeedCmPerSec;
                            P.GravityCmPerSec2 = Def.Projectile.bFalls ? 980. : 0.;
                            if (Def.Projectile.Charge > 0. || Def.IsPPC()) { P.IntentVictim = M.IntentVictim; P.IntentRegion = M.IntentRegion; P.bPrecisionTracked = true; }
                            Projectiles.push_back(P);
                        }
                    }
                }
                for (int K = 0; K < E.Missiles; ++K) LaunchMissile(M, Mount, *W, ViewAxis, Sight);
            }
            if (bGaussReleased && bPpcReleased) ++M.PrecisionDualReleases;
        }

        // 4. Advance flying shells & missiles, then refresh sensors
        StepProjectilesAndMissiles(Dt);
        SimTime += Dt;
        UpdateSensorsAndPerception(Dt);
    }
};
} // namespace CanyonAI2017
