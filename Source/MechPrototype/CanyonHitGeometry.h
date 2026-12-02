#pragma once

// Baked Canyon training collision. Coordinates are centimetres in the donor's chassis bind frame,
// X forward. Meshes and joint acceleration trees are shared by all workers. Only the selection
// of fitted surfaces and stations belongs to an individual mech.
#include "MechBotBrain.h"
#include "TimberWolfMounts.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace CanyonAI2017
{
inline constexpr const char* CanyonGeometryPath = "Content/CanyonAI/canyon_geometry.bin";

struct FCanyonGeometryHit
{
    double Fraction = 1.;
    MechChassis::ERegion Region = MechChassis::ERegion::Hull;
    MechChassis::EArmorFacing Facing = MechChassis::EArmorFacing::Undirected;
};

namespace CanyonGeometry
{
using MechBot::FVec;

class FReader
{
public:
    explicit FReader(const char* Path)
    {
        std::ifstream File(Path, std::ios::binary | std::ios::ate);
        if (!File) throw std::runtime_error(std::string("cannot open Canyon geometry: ") + Path);
        const auto Size = File.tellg();
        Require(Size >= 12 && Size <= 512 * 1024 * 1024);
        Bytes.resize(static_cast<std::size_t>(Size));
        File.seekg(0);
        Require(static_cast<bool>(File.read(reinterpret_cast<char*>(Bytes.data()), Size)));
    }
    static void Require(bool Ok)
    {
        if (!Ok) throw std::runtime_error("invalid or truncated Canyon geometry bake");
    }
    const uint8_t* Take(std::size_t N)
    {
        Require(N <= Remaining());
        const auto* Result = Bytes.data() + Offset;
        Offset += N;
        return Result;
    }
    std::size_t Remaining() const { return Bytes.size() - Offset; }
    uint8_t Byte() { return *Take(1); }
    uint16_t U16()
    {
        const auto* P = Take(2);
        return static_cast<uint16_t>(P[0] | (uint16_t(P[1]) << 8));
    }
    uint32_t U32()
    {
        const auto* P = Take(4);
        return uint32_t(P[0]) | (uint32_t(P[1]) << 8) | (uint32_t(P[2]) << 16) | (uint32_t(P[3]) << 24);
    }
    std::string String()
    {
        const uint32_t N = U32();
        Require(N > 0 && N <= 4096);
        return std::string(reinterpret_cast<const char*>(Take(N)), N);
    }
    double Coordinate()
    {
        const uint32_t Bits = U32();
        float F;
        std::memcpy(&F, &Bits, sizeof(F));
        Require(std::isfinite(F) && std::abs(F) <= 100000.f);
        return F;
    }
    FVec Point() { return {Coordinate(), Coordinate(), Coordinate()}; }
    uint8_t Pose()
    {
        const auto P = Byte();
        Require(P <= 1);
        return P;
    }
private:
    std::vector<uint8_t> Bytes;
    std::size_t Offset = 0;
};

struct FPredicate
{
    uint8_t Op, Index;
    std::vector<int32_t> Values;

    bool Matches(const Armory::FLoadout& Fit) const
    {
        int32_t Actual;
        if (Op == 1) Actual = static_cast<int32_t>(Fit.GetPreset(static_cast<MechChassis::ERegion>(Index)));
        else if (const auto* W = Fit.WeaponAt(Index)) Actual = W->ClientItemId;
        else Actual = Armory::SameId(Fit.ItemIdAt(Index), "AMS") ? -1 : 0;
        return std::find(Values.begin(), Values.end(), Actual) != Values.end();
    }
};

using FConditions = std::vector<FPredicate>;
inline FConditions ReadConditions(FReader& R)
{
    FConditions Result(R.Byte());
    for (auto& P : Result)
    {
        P.Op = R.Byte();
        P.Index = R.Byte();
        FReader::Require((P.Op == 0 && P.Index < Armory::SocketCount) ||
            (P.Op == 1 && P.Index < MechChassis::RegionCount));
        const auto N = R.U16();
        FReader::Require(N > 0 && N <= 1024);
        P.Values.resize(N);
        for (auto& Value : P.Values)
        {
            const uint32_t Bits = R.U32();
            std::memcpy(&Value, &Bits, sizeof(Value));
        }
    }
    return Result;
}
inline bool Matches(const FConditions& Conditions, const Armory::FLoadout& Fit)
{
    return std::all_of(Conditions.begin(), Conditions.end(), [&](const auto& P) { return P.Matches(Fit); });
}

inline FVec Turn(FVec Point, FVec Pivot, double C, double S)
{
    const double X = Point.X - Pivot.X, Y = Point.Y - Pivot.Y;
    return {Pivot.X + C * X - S * Y, Pivot.Y + S * X + C * Y, Point.Z};
}
inline double Axis(FVec V, unsigned I) { return I == 0 ? V.X : I == 1 ? V.Y : V.Z; }
inline FVec Cross(FVec A, FVec B) { return {A.Y*B.Z-A.Z*B.Y, A.Z*B.X-A.X*B.Z, A.X*B.Y-A.Y*B.X}; }

struct FRay
{
    FVec Start, Delta;
    double Origin[3], Inv[3];
    explicit FRay(FVec From, FVec To) : Start(From), Delta(To - From), Origin{From.X, From.Y, From.Z},
        Inv{Delta.X == 0. ? 0. : 1./Delta.X, Delta.Y == 0. ? 0. : 1./Delta.Y, Delta.Z == 0. ? 0. : 1./Delta.Z} {}
};

struct FBounds
{
    double Lo[3] = {1e30, 1e30, 1e30}, Hi[3] = {-1e30, -1e30, -1e30};
    void Add(FVec P)
    {
        for (unsigned I = 0; I < 3; ++I)
        {
            Lo[I] = std::min(Lo[I], Axis(P,I));
            Hi[I] = std::max(Hi[I], Axis(P,I));
        }
    }
    void Add(const FBounds& Bounds)
    {
        for (unsigned I = 0; I < 3; ++I)
        {
            Lo[I] = std::min(Lo[I], Bounds.Lo[I]);
            Hi[I] = std::max(Hi[I], Bounds.Hi[I]);
        }
    }
    // As in the native walker, pad slabs slightly so an edge/end-point hit reaches the triangle test.
    bool Enter(const FRay& Ray, double Last, double& Entry) const
    {
        Entry = 0.;
        for (unsigned I = 0; I < 3; ++I)
        {
            const double A = Lo[I] - Ray.Origin[I] - 1.e-6, B = Hi[I] - Ray.Origin[I] + 1.e-6;
            const double Inv = Ray.Inv[I];
            if (Inv == 0.)
            {
                if (A > 0. || B < 0.) return false;
                continue;
            }
            const double T0 = A * Inv, T1 = B * Inv;
            Entry = std::max(Entry, std::min(T0, T1));
            Last = std::min(Last, std::max(T0, T1));
            if (Entry > Last) return false;
        }
        return true;
    }
};

struct FTriangle
{
    FVec A, B, C;
    uint32_t Order;
    double Center(unsigned I) const { return Axis(A,I) + Axis(B,I) + Axis(C,I); }
    double Intersect(const FRay& Ray) const
    {
        const FVec AB = B - A, AC = C - A;
        const FVec P = Cross(Ray.Delta, AC);
        const double Det = Dot(AB, P);
        if (std::abs(Det) <= 1.e-14) return 2.;
        const FVec From = Ray.Start - A;
        const double U = Dot(From, P) / Det;
        if (U < -1.e-10 || U > 1. + 1.e-10) return 2.;
        const FVec Q = Cross(From, AB);
        const double V = Dot(Ray.Delta, Q) / Det;
        if (V < -1.e-10 || U + V > 1. + 1.e-10) return 2.;
        const double T = Dot(AC, Q) / Det;
        return T < -1.e-12 || T > 1. + 1.e-12 ? 2. : std::clamp(T, 0., 1.);
    }
};

struct FNode
{
    FBounds Bounds;
    uint32_t First = 0, Count = 0, Left = 0, Right = 0;
};

struct FPiece
{
    uint8_t Pose;
    MechChassis::ERegion Region;
    MechChassis::EArmorFacing Facing;
    FConditions Conditions;
    std::vector<FTriangle> Triangles;
    std::vector<FNode> Nodes;

    void ReadTriangles(FReader& R, uint32_t& Order)
    {
        const auto Count = R.U32();
        FReader::Require(Count > 0 && Count <= R.Remaining() / 36);
        Triangles.reserve(Count);
        for (uint32_t I = 0; I < Count; ++I) Triangles.push_back({R.Point(), R.Point(), R.Point(), Order++});
        Build(0, Count);
    }
    uint32_t Build(uint32_t First, uint32_t Count)
    {
        const auto Index = static_cast<uint32_t>(Nodes.size());
        Nodes.emplace_back();
        FNode Node;
        for (uint32_t I = First; I < First + Count; ++I)
        {
            const auto& T = Triangles[I];
            Node.Bounds.Add(T.A); Node.Bounds.Add(T.B); Node.Bounds.Add(T.C);
        }
        if (Count <= 8)
        {
            Node.First = First; Node.Count = Count;
        }
        else
        {
            unsigned Split = 0;
            for (unsigned I = 1; I < 3; ++I)
                if (Node.Bounds.Hi[I] - Node.Bounds.Lo[I] > Node.Bounds.Hi[Split] - Node.Bounds.Lo[Split]) Split = I;
            const uint32_t Half = Count / 2;
            auto Begin = Triangles.begin() + First;
            std::nth_element(Begin, Begin + Half, Begin + Count, [Split](const FTriangle& A, const FTriangle& B)
                { return A.Center(Split) < B.Center(Split); });
            Node.Left = Build(First, Half);
            Node.Right = Build(First + Half, Count - Half);
        }
        Nodes[Index] = Node;
        return Index;
    }
    void Trace(uint32_t Index, const FRay& Ray, FCanyonGeometryHit& Hit, uint32_t& Order) const
    {
        const auto& Node = Nodes[Index];
        if (Node.Count)
        {
            for (uint32_t I = Node.First; I < Node.First + Node.Count; ++I)
            {
                const auto& Tri = Triangles[I];
                const double T = Tri.Intersect(Ray);
                if (T < Hit.Fraction || (T == Hit.Fraction && Tri.Order < Order))
                {
                    Hit = {T, Region, Facing};
                    Order = Tri.Order;
                }
            }
            return;
        }
        uint32_t A = Node.Left, B = Node.Right;
        double TA, TB;
        bool InA = Nodes[A].Bounds.Enter(Ray, Hit.Fraction, TA);
        bool InB = Nodes[B].Bounds.Enter(Ray, Hit.Fraction, TB);
        if (InB && (!InA || TB < TA))
        {
            std::swap(A,B); std::swap(TA,TB); std::swap(InA,InB);
        }
        if (InA) Trace(A, Ray, Hit, Order);
        if (InB && TB <= Hit.Fraction) Trace(B, Ray, Hit, Order);
    }
};

struct FStation
{
    int Mount;
    uint8_t Pose;
    FConditions Conditions;
    FVec Tip;
    std::vector<FVec> Tubes;
};

struct FWeaponMesh
{
    FPiece Surface{};
    std::vector<FVec> Tubes; // offsets from the fitted Exit socket
    double Radius = 0.;
};

struct FSeatRotation
{
    FVec V{};
    double W = 1.;
    FVec Rotate(FVec Point, bool Inverse = false) const
    {
        const FVec Q = Inverse ? V * -1. : V;
        const FVec T = Cross(Q, Point) * 2.;
        return Point + T * W + Cross(Q, T);
    }
};

struct FVictorSeat
{
    int Mount, Item;
    std::string Mesh;
    FSeatRotation Rotation;
};

struct FModel
{
    FVec Pivot, Eye;
    std::array<FVec, MechChassis::RegionCount> Targets;
    std::vector<FPiece> Pieces;
    std::vector<FStation> Stations;
    double Radius = 0.;
    void Read(FReader& R)
    {
        Pivot = R.Point(); Eye = R.Point();
        for (auto& Target : Targets) Target = R.Point();
        const uint32_t PieceCount = R.U32();
        FReader::Require(PieceCount > 0 && PieceCount <= 65536);
        Pieces.resize(PieceCount);
        uint32_t Order = 0;
        for (auto& Piece : Pieces)
        {
            R.String(); // The exporter groups by rigid bone and material. One tree per group.
            Piece.Pose = R.Pose();
            const auto Region = R.Byte(), Facing = R.Byte();
            FReader::Require(Region < MechChassis::RegionCount && Facing <= 2);
            Piece.Region = static_cast<MechChassis::ERegion>(Region);
            Piece.Facing = static_cast<MechChassis::EArmorFacing>(Facing);
            Piece.Conditions = ReadConditions(R);
            Piece.ReadTriangles(R, Order);
            const auto& Box = Piece.Nodes.front().Bounds;
            const double OffsetX = Piece.Pose ? Pivot.X : 0., OffsetY = Piece.Pose ? Pivot.Y : 0.;
            const double X = std::max(std::abs(Box.Lo[0]-OffsetX),std::abs(Box.Hi[0]-OffsetX));
            const double Y = std::max(std::abs(Box.Lo[1]-OffsetY),std::abs(Box.Hi[1]-OffsetY));
            const double Z = std::max(std::abs(Box.Lo[2]),std::abs(Box.Hi[2]));
            Radius = std::max(Radius, std::hypot(std::hypot(X,Y) + std::hypot(OffsetX,OffsetY), Z));
        }
        const auto StationCount = R.U32();
        FReader::Require(StationCount <= 65536);
        Stations.resize(StationCount);
        for (auto& Station : Stations)
        {
            Station.Mount = R.U16();
            FReader::Require(Station.Mount < Armory::SocketCount);
            Station.Pose = R.Pose();
            Station.Conditions = ReadConditions(R);
            Station.Tip = R.Point();
            const auto TubeCount = R.U32();
            FReader::Require(TubeCount <= 4096 && TubeCount <= R.Remaining() / 12);
            Station.Tubes.resize(TubeCount);
            for (auto& Tube : Station.Tubes) Tube = R.Point();
        }
    }
};
} // namespace CanyonGeometry

class FCanyonGeometryDB
{
public:
    static std::shared_ptr<const FCanyonGeometryDB> Load(const char* Path)
    {
        CanyonGeometry::FReader R(Path);
        CanyonGeometry::FReader::Require(std::memcmp(R.Take(8), "CNYGEO01", 8) == 0);
        const auto N = R.U32();
        CanyonGeometry::FReader::Require(N > 0 && N <= 4096);
        auto DB = std::make_shared<FCanyonGeometryDB>();
        for (uint32_t I = 0; I < N; ++I)
        {
            auto Entry = DB->Models.try_emplace(R.String());
            CanyonGeometry::FReader::Require(Entry.second);
            Entry.first->second.Read(R);
        }
        if (R.Remaining())
        {
            CanyonGeometry::FReader::Require(std::memcmp(R.Take(4), "FITS", 4) == 0);
            const auto Count = R.U32();
            CanyonGeometry::FReader::Require(Count <= 4096);
            for (uint32_t I = 0; I < Count; ++I)
            {
                auto Entry = DB->Weapons.try_emplace(R.String());
                CanyonGeometry::FReader::Require(Entry.second);
                auto& Mesh = Entry.first->second;
                const auto TubeCount = R.U32();
                CanyonGeometry::FReader::Require(TubeCount <= 4096);
                Mesh.Tubes.resize(TubeCount);
                for (auto& Tube : Mesh.Tubes) Tube = R.Point();
                uint32_t Order = 0;
                Mesh.Surface.ReadTriangles(R, Order);
                const auto& Box = Mesh.Surface.Nodes.front().Bounds;
                Mesh.Radius = std::hypot(std::hypot(std::max(std::abs(Box.Lo[0]), std::abs(Box.Hi[0])),
                    std::max(std::abs(Box.Lo[1]), std::abs(Box.Hi[1]))), std::max(std::abs(Box.Lo[2]), std::abs(Box.Hi[2])));
            }
            const auto SeatCount = R.U32();
            CanyonGeometry::FReader::Require(SeatCount <= Armory::SocketCount * 92);
            for (uint32_t I = 0; I < SeatCount; ++I)
            {
                CanyonGeometry::FVictorSeat Seat;
                Seat.Mount = R.U16(); Seat.Item = static_cast<int>(R.U32()); Seat.Mesh = R.String();
                Seat.Rotation.V = R.Point(); Seat.Rotation.W = R.Coordinate();
                CanyonGeometry::FReader::Require(Seat.Mount < Armory::SocketCount && DB->Weapons.count(Seat.Mesh));
                DB->VictorSeats.push_back(std::move(Seat));
            }
        }
        CanyonGeometry::FReader::Require(R.Remaining() == 0);
        return DB;
    }
    std::size_t Size() const { return Models.size(); }
    const CanyonGeometry::FModel* Find(const Armory::FLoadout& Fit) const
    {
        const auto It = Models.find(Fit.Chassis().Id);
        return It == Models.end() ? nullptr : &It->second;
    }
private:
    friend class FCanyonBodyGeometry;
    std::map<std::string, CanyonGeometry::FModel, std::less<>> Models;
    std::map<std::string, CanyonGeometry::FWeaponMesh, std::less<>> Weapons;
    std::vector<CanyonGeometry::FVictorSeat> VictorSeats;
};

class FCanyonBodyGeometry
{
    using FVec = MechBot::FVec;
public:
    void Bind(const FCanyonGeometryDB* DB, const Armory::FLoadout& Fit)
    {
        Model = DB ? DB->Find(Fit) : nullptr;
        for (auto& Frame : Parts) Frame.clear();
        Stations.fill(nullptr);
        for (auto& Frame : Fittings) Frame.clear();
        Bounds = {};
        BroadRadius = 0.;
        if (!Model) return;
        BroadRadius = Model->Radius;
        for (const auto& Piece : Model->Pieces)
            if (CanyonGeometry::Matches(Piece.Conditions, Fit))
            {
                Parts[Piece.Pose].push_back(&Piece);
                Bounds[Piece.Pose].Add(Piece.Nodes.front().Bounds);
            }
        for (const auto& Station : Model->Stations)
            if (!Stations[Station.Mount] && Fit.IsActive(Station.Mount) && CanyonGeometry::Matches(Station.Conditions, Fit))
                Stations[Station.Mount] = &Station; // A weapon-specific donor socket precedes the bare port.
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
            if (const auto* Gun = Fit.WeaponAt(Mount); Gun && Stations[Mount])
                BindWeapon(*DB, Fit, *Stations[Mount], *Gun);
    }
    bool HasModel() const { return Model != nullptr; }
    double Radius() const { return BroadRadius; }
    FVec EyeLocal(double Yaw) const { return Pose(Model->Eye, 1, Yaw); }
    FVec TargetLocal(MechChassis::ERegion Region, double Yaw) const
    {
        const bool Upper = Region != MechChassis::ERegion::LeftLeg && Region != MechChassis::ERegion::RightLeg;
        return Pose(Model->Targets[MechChassis::ToIndex(Region)], Upper, Yaw);
    }
    bool MuzzleLocal(int Mount, int Tube, double Yaw, FVec& Out) const
    {
        if (Mount < 0 || Mount >= Armory::SocketCount || !Stations[Mount]) return false;
        const auto& S = *Stations[Mount];
        if (Tube >= 0)
            for (const auto& F : Fittings[S.Pose])
                if (F.Mount == Mount)
                {
                    const auto& Tubes = F.Mesh->Tubes;
                    const FVec Offset = Tubes.empty() ? FVec{} : F.Rotation.Rotate(Tubes[static_cast<std::size_t>(Tube) % Tubes.size()]);
                    Out = Pose(S.Tip + Offset, S.Pose, Yaw);
                    return true;
                }
        const auto Point = Tube >= 0 && !S.Tubes.empty() ? S.Tubes[static_cast<std::size_t>(Tube) % S.Tubes.size()] : S.Tip;
        Out = Pose(Point, S.Pose, Yaw);
        return true;
    }
    bool TraceLocal(FVec From, FVec To, double Yaw, FCanyonGeometryHit& Out, uint8_t ShedSections = 0) const
    {
        if (!Model) return false;
        FCanyonGeometryHit Closest;
        constexpr uint32_t None = std::numeric_limits<uint32_t>::max();
        uint32_t Order = None;
        for (unsigned Frame = 0; Frame < 2; ++Frame)
        {
            if (Parts[Frame].empty() && Fittings[Frame].empty()) continue;
            if (Frame && Yaw != 0.)
            {
                const double R = -MechBot::Rad(Yaw), C = std::cos(R), S = std::sin(R);
                From = CanyonGeometry::Turn(From, Model->Pivot, C, S);
                To = CanyonGeometry::Turn(To, Model->Pivot, C, S);
            }
            const CanyonGeometry::FRay Ray(From, To);
            double Entry;
            if (!Bounds[Frame].Enter(Ray, Closest.Fraction, Entry)) continue;
            for (const auto* P : Parts[Frame])
                if (!(ShedSections & MechChassis::RegionBit(P->Region)) && P->Nodes.front().Bounds.Enter(Ray, Closest.Fraction, Entry))
                    P->Trace(0, Ray, Closest, Order);
            for (const auto& F : Fittings[Frame])
            {
                if ((ShedSections & MechChassis::RegionBit(F.Region)) || !F.Bounds.Enter(Ray, Closest.Fraction, Entry)) continue;
                const FVec Origin = Stations[F.Mount]->Tip;
                const CanyonGeometry::FRay Local(F.Rotation.Rotate(From-Origin, true), F.Rotation.Rotate(To-Origin, true));
                FCanyonGeometryHit Hit = Closest;
                uint32_t LocalOrder = None;
                F.Mesh->Surface.Trace(0, Local, Hit, LocalOrder);
                if (LocalOrder != None && (Hit.Fraction < Closest.Fraction || Order == None))
                {
                    Closest = {Hit.Fraction, F.Region, MechChassis::EArmorFacing::Undirected};
                    Order = None-1; // The native hull owns an exactly coincident surface.
                }
            }
        }
        if (Order == None) return false;
        Out = Closest;
        return true;
    }
private:
    struct FFitting
    {
        const CanyonGeometry::FWeaponMesh* Mesh;
        int Mount;
        MechChassis::ERegion Region;
        CanyonGeometry::FSeatRotation Rotation;
        CanyonGeometry::FBounds Bounds;
    };
    void BindWeapon(const FCanyonGeometryDB& DB, const Armory::FLoadout& Fit, const CanyonGeometry::FStation& S,
                    const Armory::FWeaponDefinition& Definition)
    {
        const auto* Gun = &Definition;
        const int Mount = S.Mount;
        const char* Name = Gun->Look.Mesh;
        CanyonGeometry::FSeatRotation Rotation;
        const auto Region = Fit.RegionForMount(Mount);
        if (Fit.IsDragonSlayer())
        {
            Name = nullptr;
            for (const auto& Seat : DB.VictorSeats)
                if (Seat.Mount == Mount && Seat.Item == Gun->ClientItemId)
                {
                    Name = Seat.Mesh.c_str();
                    Rotation = Seat.Rotation;
                    break;
                }
            if (Mount == 1 && Gun->ClientItemId == 1019) Name = "SM_AutoCannon";
        }
        else if (Fit.UsesStockPorts())
        {
            const auto* Port = Fit.Chassis().Station(Mount);
            if (Port && Port->UsesGun(Gun->ClientItemId)) return;
            if (Armory::SameId(Gun->Id, Armory::LRM20.Id))
                Name = TimberWolf::RackMeshName(TimberWolf::PortForMount(Fit, Mount), Region == MechChassis::ERegion::LeftTorso);
            else if (Gun->Delivery == Armory::EDelivery::Missile && !Gun->Look.bArchivedMesh)
                Name = Gun->Missile.bGuided ? "SM_LRM20_15" : "SM_LRM20_6";
            else if (Gun->Mount == Armory::EMount::Energy && (!Name || !*Name)) Name = "SM_ERLargeLaser";
        }
        else
        {
            // The per-port native TBR housing, when available, is already in the chassis pieces.
            if (std::any_of(S.Conditions.begin(), S.Conditions.end(), [](const auto& P) { return P.Op == 0; })) return;
            if (Armory::SameId(Gun->Id, Armory::LRM20.Id))
                Name = TimberWolf::RackMeshName(TimberWolf::PortForMount(Fit, Mount), Region == MechChassis::ERegion::LeftTorso);
        }
        if (!Name || !*Name) return;
        auto Mesh = DB.Weapons.find(Name);
        if (Gun->Look.bArchivedMesh && !Fit.IsDragonSlayer() &&
            (Region == MechChassis::ERegion::RightArm || Region == MechChassis::ERegion::RightTorso))
        {
            const auto Right = DB.Weapons.find(std::string(Name) + "_R");
            if (Right != DB.Weapons.end()) Mesh = Right;
        }
        if (Mesh == DB.Weapons.end()) return;
        FFitting F{&Mesh->second, Mount, Region, Rotation, {}};
        const auto& Box = F.Mesh->Surface.Nodes.front().Bounds;
        for (unsigned Mask = 0; Mask < 8; ++Mask)
        {
            const FVec Corner{Mask&1 ? Box.Hi[0] : Box.Lo[0], Mask&2 ? Box.Hi[1] : Box.Lo[1], Mask&4 ? Box.Hi[2] : Box.Lo[2]};
            F.Bounds.Add(S.Tip + Rotation.Rotate(Corner));
        }
        Bounds[S.Pose].Add(F.Bounds);
        const double XY = S.Pose ? std::hypot(Model->Pivot.X, Model->Pivot.Y) + std::hypot(S.Tip.X-Model->Pivot.X, S.Tip.Y-Model->Pivot.Y)
                                 : std::hypot(S.Tip.X, S.Tip.Y);
        BroadRadius = std::max(BroadRadius, std::hypot(XY,S.Tip.Z) + F.Mesh->Radius);
        Fittings[S.Pose].push_back(F);
    }
    FVec Pose(FVec P, uint8_t Upper, double Yaw) const
    {
        if (!Upper || Yaw == 0.) return P;
        const double R = MechBot::Rad(Yaw);
        return CanyonGeometry::Turn(P, Model->Pivot, std::cos(R), std::sin(R));
    }
    const CanyonGeometry::FModel* Model = nullptr;
    double BroadRadius = 0.;
    std::array<std::vector<FFitting>,2> Fittings;
    std::array<std::vector<const CanyonGeometry::FPiece*>,2> Parts;
    std::array<CanyonGeometry::FBounds,2> Bounds;
    std::array<const CanyonGeometry::FStation*,Armory::SocketCount> Stations{};
};
} // namespace CanyonAI2017
