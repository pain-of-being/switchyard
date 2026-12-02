#pragma once

// Engine-independent pilot for a stock Timber Wolf. Plain C++17, shared by the
// Unreal bot controller and the portable duel tests under tests/.
//
// The brain only sees what a pilot could: its own instruments and a target
// picture delayed by a reaction time. It only acts through the same inputs a
// player has (throttle, leg steer, torso/arm aim goal, arm lock, group
// triggers, jump jets). The drive, aim and arsenal models enforce every limit.
//
// Units: Unreal centimetres and degrees, +X forward, +Y right, +Z up.
// Yaw follows FRotator: positive turns right, atan2(Y, X).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

#include "ChassisModel.h"
#include "TargetScan.h"
#include "TimberWolfArsenal.h"
#include "TimberWolfDrive.h"

namespace MechBot
{
using MechChassis::ERegion;
using MechChassis::RegionCount;

struct FVec
{
    double X = 0.;
    double Y = 0.;
    double Z = 0.;
};

inline FVec operator+(FVec A, FVec B) { return {A.X + B.X, A.Y + B.Y, A.Z + B.Z}; }
inline FVec operator-(FVec A, FVec B) { return {A.X - B.X, A.Y - B.Y, A.Z - B.Z}; }
inline FVec operator*(FVec A, double S) { return {A.X * S, A.Y * S, A.Z * S}; }
inline double Dot(FVec A, FVec B) { return A.X * B.X + A.Y * B.Y + A.Z * B.Z; }
inline double Length(FVec A) { return std::sqrt(Dot(A, A)); }
inline double Length2D(FVec A) { return std::hypot(A.X, A.Y); }

inline constexpr double Pi = 3.14159265358979323846;
inline double Rad(double Degrees) { return Degrees * Pi / 180.; }
inline double Deg(double Radians) { return Radians * 180. / Pi; }

// Signed shortest rotation from A to B in degrees, in (-180, 180].
inline double DeltaAngle(double A, double B)
{
    double D = std::fmod(B - A, 360.);
    if (D > 180.) D -= 360.;
    if (D <= -180.) D += 360.;
    return D;
}

inline double YawOf(FVec V) { return Deg(std::atan2(V.Y, V.X)); }
inline double PitchOf(FVec V) { return Deg(std::atan2(V.Z, Length2D(V))); }
inline FVec Direction(double YawDeg, double PitchDeg)
{
    const double Cp = std::cos(Rad(PitchDeg));
    return {Cp * std::cos(Rad(YawDeg)), Cp * std::sin(Rad(YawDeg)), std::sin(Rad(PitchDeg))};
}

// Angle between two directions in degrees.
inline double AngleBetween(FVec A, FVec B)
{
    const double L = Length(A) * Length(B);
    if (L <= 0.) return 180.;
    return Deg(std::acos(std::clamp(Dot(A, B) / L, -1., 1.)));
}

// Small deterministic generator. Identical sequences under MSVC, clang and GCC,
// unlike the standard distributions.
class FRandom
{
public:
    explicit FRandom(uint64_t Seed = 1) : State(Seed ? Seed : 0x9E3779B97F4A7C15ull) {}
    uint64_t Next()
    {
        State ^= State >> 12;
        State ^= State << 25;
        State ^= State >> 27;
        return State * 0x2545F4914F6CDD1Dull;
    }
    double Uniform() { return static_cast<double>(Next() >> 11) * (1. / 9007199254740992.); }
    double Range(double Lo, double Hi) { return Lo + (Hi - Lo) * Uniform(); }
    double Normal()
    {
        const double U = std::max(Uniform(), 1.e-12);
        return std::sqrt(-2. * std::log(U)) * std::cos(2. * Pi * Uniform());
    }

private:
    uint64_t State;
};

struct FSkill
{
    double ReactionTime = 0.26;    // Age of the target picture the pilot acts on (s).
    double AimNoiseDeg = 0.10;     // Steady tracking wander, one sigma per axis.
    double AimNoiseTau = 0.45;     // Correlation time of that wander (s).
    double LeadError = 0.25;       // Fraction of target motion the pilot fails to extrapolate.
    double BeamHold = 0.8;         // Chance a burn stays on the chosen component.
    double ComponentIQ = 0.75;     // Chance of picking the best component over centre mass.
    double TwistDiscipline = 0.75; // Chance of spreading damage between volleys.
    double HeatCeiling = 0.82;     // Heat fraction a new volley may reach.
    double FireTolerance = 0.9;    // Trigger cone as a fraction of the target's angular radius.

    // Canyon Elite tracks the timestamp of an observed position and gates fire on a component-sized cone.
    bool bTrackSampleAge = false;
    double MinFireToleranceDeg = 1.8;

    static FSkill Recruit()
    {
        FSkill S;
        S.ReactionTime = 0.36;
        S.AimNoiseDeg = 0.16;
        S.LeadError = 0.4;
        S.BeamHold = 0.45;
        S.ComponentIQ = 0.3;
        S.TwistDiscipline = 0.25;
        S.HeatCeiling = 0.92;
        S.FireTolerance = 1.4;
        return S;
    }
    static FSkill Regular() { return FSkill{}; }
    static FSkill Veteran()
    {
        FSkill S;
        S.ReactionTime = 0.19;
        S.AimNoiseDeg = 0.05;
        S.LeadError = 0.1;
        S.BeamHold = 0.92;
        S.ComponentIQ = 0.92;
        S.TwistDiscipline = 0.9;
        S.HeatCeiling = 0.78;
        S.FireTolerance = 0.7;
        return S;
    }
    static FSkill Elite()
    {
        FSkill S = Veteran();
        S.AimNoiseDeg = 0.075;
        S.LeadError = 0.06;
        S.bTrackSampleAge = true;
        S.MinFireToleranceDeg = 0.15;
        return S;
    }

    FSkill WithEliteAim() const
    {
        FSkill S = Elite();
        S.HeatCeiling = HeatCeiling;
        S.TwistDiscipline = TwistDiscipline;
        return S;
    }
};

inline constexpr std::size_t MountCount = TimberWolf::Hardpoints.size();
using FMountArray = std::array<double, MountCount>;
// Catalogue index of the weapon in each socket, as Armory::FLoadout::WeaponIndex, or -1 when empty.
using FMountWeapons = std::array<int8_t, MountCount>;

constexpr FMountWeapons WeaponsOf(const Armory::FLoadout& Fit)
{
    FMountWeapons Out{};
    for (std::size_t I = 0; I < MountCount; ++I) Out[I] = static_cast<int8_t>(Fit.WeaponIndex(static_cast<int>(I)));
    return Out;
}

constexpr bool HasOnlyArmWeapons(const FMountWeapons& Weapons, const std::array<ERegion, MountCount>& Regions)
{
    bool bHasWeapon = false;
    for (std::size_t I = 0; I < MountCount; ++I)
    {
        if (Weapons[I] < 0) continue;
        if (Regions[I] != ERegion::LeftArm && Regions[I] != ERegion::RightArm) return false;
        bHasWeapon = true;
    }
    return bHasWeapon;
}

constexpr bool HasOnlyArmWeapons(const Armory::FLoadout& Fit)
{
    return HasOnlyArmWeapons(WeaponsOf(Fit), Fit.Chassis().Mounts.Regions);
}

// Left is -1 and right is +1. Keep the preference while both side torsos can shield.
inline int IntactTorsoShieldSide(const MechChassis::FChassisDamageModel& Damage, int Preferred)
{
    const bool Left = !Damage.IsDisabled(ERegion::LeftTorso);
    const bool Right = !Damage.IsDisabled(ERegion::RightTorso);
    return Left && Right ? Preferred : static_cast<int>(Right) - static_cast<int>(Left);
}

inline const TimberWolf::FWeaponSpec* SpecAt(const FMountWeapons& Weapons, std::size_t Mount)
{
    const int Index = Weapons[Mount];
    return Index < 0 ? nullptr : &TimberWolf::Weapons[static_cast<std::size_t>(Index)];
}

// The pilot's own instruments.
struct FSelf
{
    double Time = 0.;
    FVec Position;                  // Ground origin between the feet, world.
    FVec Eye;                       // Sight origin, world.
    double LegYaw = 0.;             // World yaw of the legs.
    double TorsoYaw = 0.;           // Relative to the legs.
    double Pitch = 0.;
    double WeaponYaw = 0.;          // Arm yaw relative to the legs.
    double WeaponPitch = 0.;
    double Speed = 0.;              // Signed cm/s.
    double Heat = 0.;
    double ArsenalTime = 0.;        // Fixed-step weapon clock, independent of render frames.
    double LastBeamStart = -1.;
    double HeatCapacity = TimberWolf::HeatCapacity;
    double CoolingPerSecond = TimberWolf::CoolingPerSecond;
    bool bReactorOnline = true;
    FMountWeapons Weapons = WeaponsOf(Armory::TimberWolfStock);
    std::array<ERegion, MountCount> MountRegions = Armory::LegacyMountLayout.Regions;
    FMountArray ReadyIn{};          // Seconds until each mount can start; huge if lost, offline or empty.
    FMountArray VolleyWindowLeft{}; // An earlier start counts until the shared heat window closes.
    std::array<bool, MountCount> Burning{};
    std::array<uint8_t, MountCount> GroupMembers{}; // FGroupSetup::Members.
    const MechChassis::FChassisDamageModel* Damage = nullptr;
    double JetFuel = 1.;

    void ReadArsenal(const TimberWolf::FArsenal& Arsenal, const TimberWolf::FOnlineMounts& Online)
    {
        Heat = Arsenal.Heat;
        ArsenalTime = Arsenal.Time;
        LastBeamStart = -1.;
        Weapons = WeaponsOf(Arsenal.GetLoadout());
        MountRegions = Arsenal.GetLoadout().Chassis().Mounts.Regions;
        GroupMembers = Arsenal.Groups.Members;
        for (std::size_t I = 0; I < MountCount; ++I)
        {
            const auto Readout = Arsenal.Readout(static_cast<int>(I), Online[I]);
            const auto& Cycle = Arsenal.Cycles[I];
            const bool bUsable = Readout.State != TimberWolf::EMountState::Offline && Readout.Ammo != 0;
            ReadyIn[I] = bUsable ? std::max(0., Cycle.ReadyAt - ArsenalTime) : 1.e9;
            VolleyWindowLeft[I] = std::max(0., Cycle.LastStart + TimberWolf::VolleyHeatWindow - ArsenalTime);
            Burning[I] = Cycle.BurnLeft > 0.;
            const auto* Spec = SpecAt(Weapons, I);
            if (Spec && Spec->Burn > 0.) LastBeamStart = std::max(LastBeamStart, Cycle.LastStart);
        }
    }
};

using FComponentHealth = std::array<float, RegionCount>;

// What the pilot can see of the enemy this frame.
struct FTargetView
{
    bool bVisible = false;
    bool bDestroyed = false;
    FVec Position;
    std::array<FVec, RegionCount> RegionCenters{};
    std::optional<FComponentHealth> Armor;

    void ReadArmor(const RangeSensors::FTargetScan& Scan, const MechChassis::FChassisDamageModel& Target)
    {
        Armor.reset();
        if (!Scan.HasReadout(bVisible) || bDestroyed) return;
        auto& Health = Armor.emplace();
        for (const auto Region : MechChassis::AllRegions)
        {
            const auto& H = Target.GetHealth(Region);
            Health[MechChassis::ToIndex(Region)] = H.Structure > 0.f ? H.FrontArmor + H.Structure : 0.f;
        }
    }
};

enum class EIntent : uint8_t { Hunt, Engage, Cool, Retreat, Unstick };

inline const char* IntentName(EIntent Intent)
{
    switch (Intent)
    {
        case EIntent::Hunt: return "Hunt";
        case EIntent::Engage: return "Engage";
        case EIntent::Cool: return "Cool";
        case EIntent::Retreat: return "Retreat";
        case EIntent::Unstick: return "Unstick";
    }
    return "?";
}

struct FCommand
{
    float Drive = 0.f;
    float Steer = 0.f;
    float DesiredYaw = 0.f;    // Relative to the legs; the aim axes apply rate and travel limits.
    float DesiredPitch = 0.f;
    bool bArmLocked = false;
    uint64_t ChargedReleaseMounts = 0; // Gauss releases explicitly called for on the current aim lane.
    uint64_t PrecisionVolleyMounts = 0; // Native barrel interlock for a coordinated wingmate salvo.
    bool bReleasePrecisionVolley = false;
    double AimDistanceCm = 0.; // Distance to the pilot's predicted point of aim, when tracking a target.
    unsigned Trigger = 0;      // Held streams. Bit (Group - 1) as in FArsenal.
    unsigned TappedGroups = 0; // A laser volley is a single press on the next arsenal step.
    bool bJets = false;
    EIntent Intent = EIntent::Hunt;
    ERegion AimRegion = ERegion::Hull;
    bool bTwisting = false;
    bool bStabilizeAimYaw = false; // Preserve a target bearing through the next chassis turn.
};

struct FStats
{
    int Volleys = 0;
    int Twists = 0;
    double EngageTime = 0.;
    double EngageRangeSum = 0.; // Integral of range over EngageTime, metres.
};

// --- Data-derived engagement ranges -------------------------------------------------------

inline double SustainedDps(const TimberWolf::FWeaponSpec& Spec)
{
    if (TimberWolf::IsMachineGun(Spec.Type)) return Spec.Damage / Spec.Cooldown;
    return Spec.Damage / (Spec.Burn + Spec.Cooldown);
}

// Sustained DPS at a range from the working mounts of one category, or of every direct-fire
// (non-missile) category when Category is empty.
inline double DpsAt(const FSelf& Self, double Meters, std::optional<TimberWolf::EHardpointType> Category)
{
    double Sum = 0.;
    for (std::size_t I = 0; I < MountCount; ++I)
    {
        const auto* Spec = SpecAt(Self.Weapons, I);
        if (!Spec || Self.ReadyIn[I] > 1.e5) continue;
        if (Category ? Spec->Category != *Category : Spec->Category == TimberWolf::EHardpointType::Missile) continue;
        Sum += SustainedDps(*Spec) * TimberWolf::DamageFraction(*Spec, Meters);
    }
    return Sum;
}

// Longest range that keeps the given share of point-blank laser DPS. The stock Prime
// keeps 85% out to about 450 m: ER larges hold full damage to 750 m, ER mediums lose
// it past 400 m and the pulse past 300 m. A fit without working lasers uses its other
// direct-fire weapons instead.
inline double PreferredRange(const FSelf& Self, double Share = 0.85, double CapMeters = 700.)
{
    std::optional<TimberWolf::EHardpointType> Category = TimberWolf::EHardpointType::Energy;
    if (DpsAt(Self, 1., Category) <= 0.) Category.reset();
    const double Full = DpsAt(Self, 1., Category);
    if (Full <= 0.) return 150.;
    double Best = 50.;
    for (double R = 50.; R <= CapMeters; R += 5.)
        if (DpsAt(Self, R, Category) >= Share * Full) Best = R;
    return Best;
}

// --- The pilot ------------------------------------------------------------------------------

class FBrain
{
public:
    explicit FBrain(const FSkill& InSkill = FSkill::Elite(), uint64_t Seed = 1) : Skill(InSkill), Random(Seed) {}

    const FSkill& GetSkill() const { return Skill; }
    const FStats& GetStats() const { return Stats; }
    EIntent GetIntent() const { return Intent; }

    // Where to search before the enemy has ever been seen.
    void SetPatrolPoint(FVec Point, double ArrivalRadiusCm = 6000.)
    {
        PatrolPoint = Point;
        PatrolArrivalRadiusCm = ArrivalRadiusCm;
        bHavePatrol = true;
    }

    void Reset()
    {
        const FVec Patrol = PatrolPoint;
        const double Arrival = PatrolArrivalRadiusCm;
        const bool bPatrol = bHavePatrol;
        *this = FBrain(Skill, Random.Next());
        PatrolPoint = Patrol;
        PatrolArrivalRadiusCm = Arrival;
        bHavePatrol = bPatrol;
    }

    FCommand Update(double Dt, const FSelf& Self, const FTargetView& Live)
    {
        FCommand Out;
        Out.bArmLocked = !HasOnlyArmWeapons(Self.Weapons, Self.MountRegions);
        Dt = std::max(Dt, 0.);
        Record(Self.Time, Live);
        Perceive(Self.Time);
        UpdateNoise(Dt);
        FrameDt = Dt;

        if (!Self.bReactorOnline)
        {
            Out.Intent = Intent;
            Out.DesiredYaw = static_cast<float>(Self.TorsoYaw);
            Out.DesiredPitch = static_cast<float>(Self.Pitch);
            return Out;
        }

        if (Self.Time >= NextDecision)
        {
            Decide(Self);
            NextDecision = Self.Time + 0.25;
        }
        UpdateStuck(Dt, Self);

        const double Range = bHaveTrack ? Length2D(TrackPosition - Self.Position) * .01 : 0.;
        if (Intent == EIntent::Engage || Intent == EIntent::Retreat)
        {
            Stats.EngageTime += Dt;
            Stats.EngageRangeSum += Range * Dt;
        }

        Move(Self, Out);
        Aim(Self, Out);
        Fire(Self, Out);
        Out.Intent = Intent;
        Out.AimRegion = AimRegion;
        Out.bTwisting = Self.Time < TwistUntil;
        return Out;
    }

private:
    struct FSnapshot
    {
        double Time = -1.e9;
        bool bVisible = false;
        bool bDestroyed = false;
        FVec Position;
        std::array<FVec, RegionCount> RegionCenters{};
        std::optional<FComponentHealth> Armor;
    };

    static constexpr int HistorySize = 96;     // 3.2 s at 30 Hz.
    static constexpr double SampleRate = 30.;

    FSkill Skill;
    FRandom Random;
    FStats Stats;

    std::array<FSnapshot, HistorySize> History{};
    int HistoryHead = 0;
    double LastSample = -1.e9;

    // The delayed picture the pilot acts on.
    FSnapshot Seen;
    double SeenTime = -1.e9;
    bool bHaveTrack = false;
    FVec TrackPosition;
    FVec TrackVelocity;
    std::array<FVec, RegionCount> TrackRegions{};
    double LastSeen = -1.e9;

    EIntent Intent = EIntent::Hunt;
    double NextDecision = 0.;
    double StrafeSign = 1.;
    double NextStrafeFlip = 0.;
    double PreferredMeters = 450.;

    FVec NoiseDeg;        // X: yaw, Y: pitch.
    ERegion AimRegion = ERegion::Hull;
    bool bHoldRegion = true;
    double BurnStarted = -1.e9;
    double TwistUntil = -1.e9;
    double TwistSide = 1.;
    bool bVolleyBurning = false;
    double LastBeamStart = -1.;
    double LastTapAt = -1.;

    double StuckFor = 0.;
    double UnstickUntil = -1.e9;
    double UnstickSteer = 1.;
    double HuntScanPhase = 0.;
    double FrameDt = 0.;
    FVec PatrolPoint;
    double PatrolArrivalRadiusCm = 6000.;
    bool bHavePatrol = false;

    // --- Perception ---------------------------------------------------------------------

    void Record(double Time, const FTargetView& Live)
    {
        if (Time - LastSample < 1. / SampleRate - 1.e-9) return;
        LastSample = Time;
        FSnapshot& S = History[HistoryHead];
        HistoryHead = (HistoryHead + 1) % HistorySize;
        S.Time = Time;
        S.bVisible = Live.bVisible && !Live.bDestroyed;
        S.bDestroyed = Live.bDestroyed;
        S.Armor = Live.Armor;
        if (Live.bVisible)
        {
            S.Position = Live.Position;
            S.RegionCenters = Live.RegionCenters;
        }
    }

    void Perceive(double Time)
    {
        const double Cutoff = Time - Skill.ReactionTime;
        const FSnapshot* Best = nullptr;
        for (const auto& S : History)
            if (S.Time <= Cutoff && (!Best || S.Time > Best->Time)) Best = &S;
        if (!Best || Best->Time <= SeenTime) return;

        const FSnapshot Previous = Seen;
        const double PreviousTime = SeenTime;
        Seen = *Best;
        SeenTime = Best->Time;
        if (!Seen.bVisible) return;

        if (bHaveTrack && Previous.bVisible && SeenTime > PreviousTime)
        {
            const FVec Instant = (Seen.Position - Previous.Position) * (1. / (SeenTime - PreviousTime));
            TrackVelocity = TrackVelocity * 0.6 + Instant * 0.4;
        }
        else TrackVelocity = {};
        bHaveTrack = true;
        TrackPosition = Seen.Position;
        TrackRegions = Seen.RegionCenters;
        LastSeen = SeenTime;
    }

    bool TargetVisible() const { return Seen.bVisible; }
    bool TargetDestroyed() const { return Seen.bDestroyed; }

    // Where the pilot believes a point of the target is now: the delayed picture, extrapolated
    // by the share of the target's motion the pilot reads correctly.
    FVec Predict(FVec Point, double Time) const
    {
        const double Ahead = std::min(Time - SeenTime, 1.5) * (1. - Skill.LeadError);
        return Point + TrackVelocity * Ahead;
    }

    void UpdateNoise(double Dt)
    {
        // Ornstein-Uhlenbeck wander with a steady one-sigma of AimNoiseDeg.
        const double A = std::exp(-Dt / Skill.AimNoiseTau);
        const double B = Skill.AimNoiseDeg * std::sqrt(std::max(0., 1. - A * A));
        NoiseDeg.X = NoiseDeg.X * A + B * Random.Normal();
        NoiseDeg.Y = NoiseDeg.Y * A + B * Random.Normal();
    }

    // --- Strategy -----------------------------------------------------------------------

    void Decide(const FSelf& Self)
    {
        PreferredMeters = PreferredRange(Self);
        const double HeatFraction = Self.Heat / std::max(Self.HeatCapacity, 1.);
        const bool bHot = Intent == EIntent::Cool ? HeatFraction > 0.35 : HeatFraction > Skill.HeatCeiling - 0.12;

        if (Self.Time < UnstickUntil) { Intent = EIntent::Unstick; return; }
        if (!bHaveTrack || TargetDestroyed()) { Intent = EIntent::Hunt; return; }
        if (!TargetVisible())
        {
            Intent = bHot ? EIntent::Cool : EIntent::Hunt;
            return;
        }
        if (bHot) { Intent = EIntent::Cool; return; }

        // Pick the component for the next volley early so the sights are already on it.
        bool bBurning = false;
        for (bool B : Self.Burning) bBurning |= B;
        if (!bBurning) AimRegion = ChooseRegion(Self);

        // A cored centre torso fights from the edge of its large-laser band.
        const double Core = Self.Damage ? Self.Damage->GetStructureFraction(ERegion::Hull) : 1.;
        if (Core < 0.5) { Intent = EIntent::Retreat; PreferredMeters = std::max(PreferredMeters, 650.); return; }
        Intent = EIntent::Engage;
    }

    void UpdateStuck(double Dt, const FSelf& Self)
    {
        const bool bWantsMotion = Intent != EIntent::Unstick && std::abs(LastDrive) > 0.5f;
        StuckFor = bWantsMotion && std::abs(Self.Speed) < 60. ? StuckFor + Dt : 0.;
        if (StuckFor > 1.4)
        {
            StuckFor = 0.;
            UnstickUntil = Self.Time + 1.6;
            UnstickSteer = Random.Uniform() < 0.5 ? -1. : 1.;
            Intent = EIntent::Unstick;
        }
    }

    // --- Movement -----------------------------------------------------------------------

    float LastDrive = 0.f;

    void DriveToward(const FSelf& Self, double WorldYaw, double Throttle, FCommand& Out)
    {
        // Reverse when the goal is behind, so the torso keeps the target inside its travel.
        double Goal = WorldYaw;
        double Sign = 1.;
        if (bHaveTrack && TargetVisible())
        {
            const double Bearing = YawOf(TrackPosition - Self.Position);
            if (std::abs(DeltaAngle(Goal, Bearing)) > 100.)
            {
                Goal += 180.;
                Sign = -1.;
            }
        }
        const double Error = DeltaAngle(Self.LegYaw, Goal);
        Out.Steer = static_cast<float>(std::clamp(Error / 12., -1., 1.));
        // Slow while the legs swing round, so the chassis turns on the spot.
        const double Align = std::clamp(1. - (std::abs(Error) - 30.) / 90., 0.25, 1.);
        Out.Drive = static_cast<float>(Sign * Throttle * Align);
    }

    void Move(const FSelf& Self, FCommand& Out)
    {
        if (Intent == EIntent::Unstick)
        {
            Out.Drive = -1.f;
            Out.Steer = static_cast<float>(UnstickSteer);
            Out.bJets = Self.JetFuel > 0.55 && Self.Time > UnstickUntil - 0.9;
            LastDrive = Out.Drive;
            return;
        }
        if (Self.Time >= NextStrafeFlip)
        {
            StrafeSign = -StrafeSign;
            NextStrafeFlip = Self.Time + Random.Range(3., 7.);
        }

        if (Intent == EIntent::Hunt)
        {
            const bool bTrack = bHaveTrack && !TargetDestroyed();
            if (bTrack || bHavePatrol)
            {
                const FVec Offset = (bTrack ? TrackPosition : PatrolPoint) - Self.Position;
                if (Length2D(Offset) > (bTrack ? 6000. : PatrolArrivalRadiusCm)) DriveToward(Self, YawOf(Offset), 0.8, Out);
            }
            LastDrive = Out.Drive;
            return;
        }

        const FVec ToTarget = TrackPosition - Self.Position;
        const double Bearing = YawOf(ToTarget);
        const double Meters = Length2D(ToTarget) * .01;
        double Radial;
        if (Intent == EIntent::Cool)
            Radial = -1.;  // Open the range while the sinks work.
        else
        {
            const double Band = std::max(60., PreferredMeters * 0.22);
            Radial = std::clamp((Meters - PreferredMeters) / Band, -1., 1.);
        }
        // Strafe across the line of fire, bending in (Radial > 0) or out to hold the band.
        const double Heading = Bearing + StrafeSign * (90. - 60. * Radial);
        DriveToward(Self, Heading, Intent == EIntent::Cool ? 1. : 0.85, Out);
        LastDrive = Out.Drive;
    }

    // --- Aim ----------------------------------------------------------------------------

    static double RegionArea(ERegion Region)
    {
        const auto& Def = MechChassis::GetRegionDefinition(MechChassis::DefaultChassis, Region);
        return 4. * Def.HalfExtents.Y * Def.HalfExtents.Z;
    }

    // Front armour plus structure still standing between this shot and the component.
    double RegionHealth(ERegion Region) const
    {
        return Seen.Armor ? std::max(1.f, (*Seen.Armor)[MechChassis::ToIndex(Region)]) : 100.;
    }

    bool RegionDisabled(ERegion Region) const
    {
        return Seen.Armor && (*Seen.Armor)[MechChassis::ToIndex(Region)] <= 0.f;
    }

    // Sustained DPS a component carries, counting the arm a side torso takes with it. The
    // pilot cannot see the enemy's pods, so it assumes the stock Prime.
    static double WeaponValue(ERegion Region)
    {
        static constexpr FMountWeapons Assumed = WeaponsOf(Armory::TimberWolfStock);
        double Sum = 0.;
        for (std::size_t I = 0; I < MountCount; ++I)
        {
            const auto* Spec = SpecAt(Assumed, I);
            const ERegion Mount = TimberWolf::Hardpoints[I].Region;
            const bool bCarried = Mount == Region ||
                (Region == ERegion::LeftTorso && Mount == ERegion::LeftArm) ||
                (Region == ERegion::RightTorso && Mount == ERegion::RightArm);
            if (Spec && bCarried) Sum += SustainedDps(*Spec);
        }
        return Sum;
    }

    // Expected payoff per point of damage, weighted by the chance this pilot's wander keeps
    // a beam on the component at this range (Rayleigh hit probability).
    ERegion ChooseRegion(const FSelf& Self)
    {
        if (Random.Uniform() > Skill.ComponentIQ) return ERegion::Hull;
        const double Meters = std::max(Length(TrackPosition - Self.Position) * .01, 10.);
        const double Sigma = Rad(std::max(Skill.AimNoiseDeg, 0.01));
        double KillValue = 0.;
        for (const auto Region : MechChassis::AllRegions) KillValue += WeaponValue(Region);
        KillValue *= 1.5;

        ERegion Best = ERegion::Hull;
        double BestScore = -1.;
        for (const auto Region : MechChassis::AllRegions)
        {
            // The provisional cockpit box is large and dies to one alpha. Players cannot
            // reliably aim for a real head, so the bot does not either.
            if (RegionDisabled(Region) || Region == ERegion::Cockpit) continue;
            double Payoff = WeaponValue(Region);
            if (Region == ERegion::Hull) Payoff = KillValue;
            if (Region == ERegion::LeftLeg || Region == ERegion::RightLeg) Payoff = 0.15 * KillValue;
            const double Radius = 0.5 * std::sqrt(RegionArea(Region)) / (Meters * 100.);
            const double Hit = 1. - std::exp(-(Radius * Radius) / (2. * Sigma * Sigma));
            const double Score = Payoff / RegionHealth(Region) * Hit;
            if (Score > BestScore) { BestScore = Score; Best = Region; }
        }
        return Best;
    }

    FVec AimPoint(double Time) const
    {
        return Predict(TrackRegions[MechChassis::ToIndex(AimRegion)], Time);
    }

    // Healthier flank: twisting right turns the left side toward the enemy.
    double HealthierSide(const FSelf& Self) const
    {
        if (!Self.Damage) return 1.;
        auto Side = [&](ERegion Torso, ERegion Arm)
        {
            const auto& T = Self.Damage->GetHealth(Torso);
            const auto& A = Self.Damage->GetHealth(Arm);
            return T.FrontArmor + T.Structure + 0.5f * (A.FrontArmor + A.Structure);
        };
        const int Preferred = Side(ERegion::LeftTorso, ERegion::LeftArm) >= Side(ERegion::RightTorso, ERegion::RightArm) ? -1 : 1;
        return -IntactTorsoShieldSide(*Self.Damage, Preferred);
    }

    void Aim(const FSelf& Self, FCommand& Out)
    {
        if (!bHaveTrack || Intent == EIntent::Unstick || (Intent == EIntent::Hunt && !TargetVisible()))
        {
            // Look where we are going, sweeping for contacts.
            HuntScanPhase += 0.9 * FrameDt;
            Out.DesiredYaw = static_cast<float>(35. * std::sin(HuntScanPhase));
            Out.DesiredPitch = -2.5f;
            return;
        }

        const FVec Point = AimPoint(Self.Time);
        const FVec Line = Point - Self.Eye;
        const double WorldYaw = YawOf(Line) + NoiseDeg.X;
        const double WorldPitch = PitchOf(Line) + NoiseDeg.Y;
        double Yaw = DeltaAngle(Self.LegYaw, WorldYaw);

        const bool bTwist = Self.Time < TwistUntil || Intent == EIntent::Cool;
        if (bTwist)
        {
            if (Intent == EIntent::Cool) TwistSide = HealthierSide(Self);
            else if (Self.Damage) TwistSide = -IntactTorsoShieldSide(*Self.Damage, TwistSide >= 0. ? -1 : 1);
            if (TwistSide == 0.) TwistUntil = Self.Time;
            else Yaw = std::clamp(Yaw + TwistSide * 65., -static_cast<double>(TimberWolf::TorsoYawLimit),
                static_cast<double>(TimberWolf::TorsoYawLimit));
        }
        Out.DesiredYaw = static_cast<float>(Yaw);
        Out.DesiredPitch = static_cast<float>(std::clamp(WorldPitch, -30., 30.));
    }

    // --- Fire control -------------------------------------------------------------------

    struct FVolley
    {
        unsigned Groups = 0;
        double Damage = 0.;
        double Heat = 0.;
    };

    struct FDirectFireGroups
    {
        unsigned Lasers = 0;
        unsigned Streams = 0;
    };

    // A trigger acts on the entire group. Reserve groups with live missile launchers for
    // missile control, and only hold a stream group when it cannot also start a laser.
    static FDirectFireGroups DirectFireGroups(const FSelf& Self)
    {
        FDirectFireGroups Groups;
        unsigned Missiles = 0;
        for (std::size_t I = 0; I < MountCount; ++I)
        {
            const auto* Spec = SpecAt(Self.Weapons, I);
            if (!Spec || Self.ReadyIn[I] > 1.e5) continue;
            const unsigned Members = Self.GroupMembers[I];
            if (Spec->Burn > 0.) Groups.Lasers |= Members;
            else if (TimberWolf::IsMachineGun(Spec->Type)) Groups.Streams |= Members;
            else Missiles |= Members;
        }
        Groups.Streams &= ~(Groups.Lasers | Missiles);
        Groups.Lasers &= ~Missiles;
        return Groups;
    }

    // A tap can start each ready laser at most once, even if it belongs to multiple groups.
    FVolley Evaluate(const FSelf& Self, unsigned Groups, double Meters, double Within) const
    {
        FVolley V;
        TimberWolf::FClassicVolleyHeat Penalty;
        for (std::size_t I = 0; I < MountCount; ++I)
        {
            const unsigned Members = Self.GroupMembers[I] & Groups;
            const auto* Spec = SpecAt(Self.Weapons, I);
            if (!Spec) continue;
            // Severing a burning mount ends its beam immediately. Its start still counts
            // against subsequent volleys for the rest of the arsenal's half-second window.
            if (Self.VolleyWindowLeft[I] > Within + 1.e-9)
                Penalty.Count(TimberWolf::WeaponDefinition(Spec->Type), false);
            if (!Members || Spec->Burn <= 0. || Self.ReadyIn[I] > Within + 1.e-9) continue;
            V.Groups |= Members;
            V.Damage += Spec->Damage * TimberWolf::DamageFraction(*Spec, Meters);
            V.Heat += Spec->InstalledHeat();
            Penalty.Count(TimberWolf::WeaponDefinition(Spec->Type), true);
        }
        V.Heat += Penalty.ExtraHeat();
        return V;
    }

    // Best laser volley that fits under the heat ceiling. Within widens readiness for the
    // "worth waiting for" comparison.
    FVolley BestVolley(const FSelf& Self, unsigned Candidates, double Meters, double Within, double CooledFor = 0.) const
    {
        const double Heat = std::max(0., Self.Heat - Self.CoolingPerSecond * CooledFor);
        const double Room = Skill.HeatCeiling * Self.HeatCapacity - Heat;
        FVolley Best;
        for (unsigned Subset = Candidates; Subset; Subset = (Subset - 1) & Candidates)
        {
            const FVolley V = Evaluate(Self, Subset, Meters, Within);
            if (V.Damage <= 0. || V.Heat > Room) continue;
            // Prefer more damage, then less heat for the same damage.
            if (V.Damage > Best.Damage + 1.e-6 || (std::abs(V.Damage - Best.Damage) <= 1.e-6 && V.Heat < Best.Heat))
                Best = V;
        }
        return Best;
    }

    // Seconds until a volley worth taking (60% of the full laser alpha at this range) is both
    // recycled and fits under the heat ceiling.
    double NextVolleyIn(const FSelf& Self, unsigned Candidates, double Meters) const
    {
        const double Full = Evaluate(Self, Candidates, Meters, 1.e5).Damage;
        if (Full <= 0.) return 0.; // No laser recycle to twist through. The streams can still fire.
        for (double T = 0.; T <= 12.; T += 0.1)
            if (BestVolley(Self, Candidates, Meters, T, T).Damage >= 0.6 * Full) return T;
        return 12.;
    }

    // Angle from the aim axis that fires a mount to the believed target point.
    double AimError(const FSelf& Self, bool bArm, FVec Point) const
    {
        const double Yaw = Self.LegYaw + (bArm ? Self.WeaponYaw : Self.TorsoYaw);
        const double Pitch = bArm ? Self.WeaponPitch : Self.Pitch;
        return AngleBetween(Direction(Yaw, Pitch), Point - Self.Eye);
    }

    void Fire(const FSelf& Self, FCommand& Out)
    {
        const FDirectFireGroups Groups = DirectFireGroups(Self);
        bool bAnyBurning = false;
        for (bool B : Self.Burning) bAnyBurning |= B;

        // The arsenal clock can stand still for several render frames, or an entire burn
        // can finish between two updates. Only an actual beam start counts as a volley.
        if (Self.LastBeamStart > LastBeamStart)
        {
            LastBeamStart = Self.LastBeamStart;
            bVolleyBurning = true;
            BurnStarted = Self.Time - (Self.ArsenalTime - LastBeamStart);
            ++Stats.Volleys;
        }
        if (bVolleyBurning && !bAnyBurning)
        {
            bVolleyBurning = false;
            const double Return = 65. / (TimberWolf::YawAxis.TorsoRate) + 0.12;
            const double Meters = bHaveTrack ? Length(TrackPosition - Self.Position) * .01 : PreferredMeters;
            const double Until = Self.Time + NextVolleyIn(Self, Groups.Lasers, Meters) - Return;
            if (Until > Self.Time + 0.3 && Random.Uniform() < Skill.TwistDiscipline)
            {
                TwistSide = HealthierSide(Self);
                if (TwistSide != 0.)
                {
                    TwistUntil = Until;
                    ++Stats.Twists;
                }
            }
        }

        const bool bCanShoot = (Intent == EIntent::Engage || Intent == EIntent::Retreat) && TargetVisible() &&
            !TargetDestroyed() && Self.Time >= TwistUntil;
        if (!bCanShoot) return;

        const FVec Believed = AimPoint(Self.Time);
        const double Meters = Length(Believed - Self.Eye) * .01;
        // Fire when the sight sits on the chosen component as the pilot sees it.
        const double Radius = 0.5 * std::sqrt(RegionArea(AimRegion));
        const double Cone = Deg(std::atan2(Radius * Skill.FireTolerance, Meters * 100.));
        const bool bArmOnTarget = AimError(Self, true, Believed) <= Cone;
        const bool bTorsoOnTarget = AimError(Self, false, Believed) <= Cone;

        // Keep the beam on the chosen component, or let it drift to centre mass.
        if (bAnyBurning && !bHoldRegion && Self.Time - BurnStarted > 0.45) AimRegion = ERegion::Hull;

        unsigned AimedLaserGroups = Groups.Lasers;
        for (std::size_t I = 0; I < MountCount; ++I)
        {
            const auto* Spec = SpecAt(Self.Weapons, I);
            if (!Spec || Self.ReadyIn[I] > 1.e5) continue;
            const auto Region = Self.MountRegions[I];
            const bool bArm = !Out.bArmLocked && (Region == ERegion::LeftArm || Region == ERegion::RightArm);
            const bool bOnTarget = bArm ? bArmOnTarget : bTorsoOnTarget;
            if (!bOnTarget && Spec->Burn > 0.) AimedLaserGroups &= ~static_cast<unsigned>(Self.GroupMembers[I]);
            if (bOnTarget && TimberWolf::IsMachineGun(Spec->Type) && Meters <= Spec->MaxMeters)
                Out.Trigger |= Self.GroupMembers[I] & Groups.Streams;
        }

        if (bAnyBurning || Self.ArsenalTime == LastTapAt || !AimedLaserGroups) return;

        const FVolley Now = BestVolley(Self, AimedLaserGroups, Meters, 0.);
        if (Now.Damage <= 0.) return;
        // Wait briefly when a bigger volley is about to come ready and still fits.
        const FVolley Soon = BestVolley(Self, AimedLaserGroups, Meters, 0.6);
        if (Soon.Damage > Now.Damage * 1.25) return;

        bHoldRegion = Random.Uniform() < Skill.BeamHold;
        LastTapAt = Self.ArsenalTime;
        Out.TappedGroups = Now.Groups;
    }
};
}
