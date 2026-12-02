#pragma once

#include "ClassicMechEfficiencies.h"
#include "StockChassisStats.h"
#include <algorithm>
#include <cmath>

// Timber Wolf base chassis with the final pre-2017 efficiencies permanently applied.
// Source snapshot and unit conversions are recorded in the project README.
namespace TimberWolf
{
inline constexpr double KmhToCmPerSec = 100.0 / 3.6;
inline constexpr double DegPerRadian = 57.29577951308232;
inline constexpr double FactoryForwardKph = 16.2 * 375. / 75.;
inline constexpr double FactoryReverseKph = FactoryForwardKph * .666;
inline constexpr double ForwardSpeed = FactoryForwardKph * (1. + ClassicEfficiency::SpeedTweak) * KmhToCmPerSec;
inline constexpr double ReverseSpeed = FactoryReverseKph * (1. + ClassicEfficiency::SpeedTweak) * KmhToCmPerSec;
// On the factory tape, the first 10% detent corresponds to 15.0 km/h forward or 15.3 km/h in reverse.
inline constexpr double FirstThrottleDetent = .10;
inline constexpr double FirstForwardSpeedFraction = 15. / FactoryForwardKph;
inline constexpr double FirstReverseSpeedFraction = 15.3 / FactoryReverseKph;

inline double MapThrottleDetent(double Value, double InputKnee, double OutputKnee)
{
    const double Magnitude = std::min(std::abs(Value), 1.);
    const double Mapped = Magnitude <= InputKnee ? Magnitude * OutputKnee / InputKnee :
        OutputKnee + (Magnitude - InputKnee) * (1. - OutputKnee) / (1. - InputKnee);
    return std::copysign(Mapped, Value);
}

inline double SpeedFractionForThrottle(double Throttle)
{
    return MapThrottleDetent(Throttle, FirstThrottleDetent, Throttle < 0. ? FirstReverseSpeedFraction : FirstForwardSpeedFraction);
}

inline double ThrottleForSpeedFraction(double SpeedFraction)
{
    return MapThrottleDetent(SpeedFraction, SpeedFraction < 0. ? FirstReverseSpeedFraction : FirstForwardSpeedFraction, FirstThrottleDetent);
}

inline constexpr float FreeLookYawLimit = 60.f;
inline constexpr float FreeLookPitchLimit = 40.f;

struct FAimAxis
{
    float TorsoLimit;   // Degrees to either side of the chassis datum
    float TorsoRate;    // Degrees/second
    float ArmLimit;     // Additional degrees on either side of the current torso
    float ArmRate;      // Degrees/second

    // Mouse input is angular displacement. Only the actuator's available travel
    // is time-scaled. A fast swipe cannot bank movement after the mouse stops.
    float MouseGoal(float Torso, float Arm, float Displacement, float Seconds,
        bool Locked, float TorsoScale) const
    {
        const float Time = std::max(Seconds, 0.f);
        const float TorsoStep = TorsoRate * TorsoScale * Time;
        const float MaxStep = Locked ? TorsoStep : ArmRate * Time;
        const float Goal = (Locked ? Torso : Arm) + std::clamp(Displacement, -MaxStep, MaxStep);
        const float ArmReach = Locked ? 0.f : ArmLimit;
        return std::clamp(Goal, std::max(-TorsoLimit, Torso - TorsoStep) - ArmReach,
            std::min(TorsoLimit, Torso + TorsoStep) + ArmReach);
    }

    void Advance(float& Torso, float& Arm, float Goal, float Seconds, bool Locked, float TorsoScale) const
    {
        const float Time = std::max(Seconds, 0.f);
        const float TorsoStep = TorsoRate * TorsoScale * Time;
        const float TorsoGoal = std::clamp(Goal, -TorsoLimit, TorsoLimit);
        Torso += std::clamp(TorsoGoal - Torso, -TorsoStep, TorsoStep);
        if (Locked)
        {
            Arm = Torso;
            return;
        }
        const float ArmStep = ArmRate * Time;
        Arm = std::clamp(Arm + std::clamp(Goal - Arm, -ArmStep, ArmStep),
            Torso - ArmLimit, Torso + ArmLimit);
    }
};

// Base actuators from client 1.4.343.0 with permanent classic efficiencies.
inline constexpr float ArmSlew = static_cast<float>(191.25 * (1. + ClassicEfficiency::ArmReflex));
inline constexpr FAimAxis YawAxis{static_cast<float>(95. * (1. + ClassicEfficiency::TwistX)),
    static_cast<float>(99. * (1. + ClassicEfficiency::TwistSpeed)), 25.f, ArmSlew};
inline constexpr FAimAxis PitchAxis{static_cast<float>(30. * (1. + ClassicEfficiency::TwistX)),
    static_cast<float>(73.13 * (1. + ClassicEfficiency::TwistSpeed)), 30.f, ArmSlew};
inline constexpr float TorsoYawLimit = YawAxis.TorsoLimit;

struct FRateCurve
{
    double Low;
    double Mid;
    double High;

    constexpr FRateCurve Scaled(double Factor) const { return {Low * Factor, Mid * Factor, High * Factor}; }

    double At(double SpeedFraction) const
    {
        constexpr double Knee = 0.666;
        const double F = std::clamp(SpeedFraction, 0., 1.);
        return F <= Knee ? Low + (Mid - Low) * F / Knee : Mid + (High - Mid) * (F - Knee) / (1. - Knee);
    }
};

inline constexpr auto AccelerationKmhPerSec = FRateCurve{129.01, 29.26, 17.2}.Scaled(1. + ClassicEfficiency::KineticBurst);
inline constexpr auto BrakingKmhPerSec = FRateCurve{158.39, 2375. / 75., 2375. / 75.}.Scaled(1. + ClassicEfficiency::HardBrake);
inline constexpr auto LegTurnRadiansPerSec = FRateCurve{1.5, 1.05, .8}.Scaled(1. + ClassicEfficiency::AnchorTurn);

struct FDriveStep
{
    double Speed;       // Signed cm/s
    double Travel;      // Signed cm along the leg heading
    double MaxTurn;     // Degrees available to the steering actuator over this frame
};

// JumpJets.xml in client 1.4.343.0 gives boost_fwd=4.1 for every standard jet class.
// The remake interprets that coefficient as m/s² at full demand.
inline constexpr double JetForwardAcceleration = 410.; // cm/s²
struct FJetTravel
{
    double Speed, Yaw; // Signed speed and its reference heading, as carried in a duel snapshot.
    double X, Y;       // World-space displacement over this tick, cm.
};

inline FJetTravel AdvanceJetTravel(double Speed, double Yaw, double LegYaw, double ForwardDemand,
    double RunSpeed, double Seconds)
{
    const double Dt = std::max(0., Seconds);
    const double Vx = Speed * std::cos(Yaw / DegPerRadian), Vy = Speed * std::sin(Yaw / DegPerRadian);
    const double Accel = JetForwardAcceleration * std::clamp(ForwardDemand, 0., 1.);
    if (Accel <= 0. || Dt <= 0.) return {Speed, Yaw, Vx * Dt, Vy * Dt};

    // Vector the current momentum toward the leg heading. Limiting acceleration keeps a
    // running launch continuous and allows a standing launch to gather speed in the air.
    const double TargetSpeed = std::max(std::abs(Speed), RunSpeed);
    const double ForwardX = std::cos(LegYaw / DegPerRadian), ForwardY = std::sin(LegYaw / DegPerRadian);
    const double DeltaX = TargetSpeed * ForwardX - Vx, DeltaY = TargetSpeed * ForwardY - Vy;
    const double DeltaSpeed = std::hypot(DeltaX, DeltaY);
    if (DeltaSpeed < 1.e-8) return {Speed, Yaw, Vx * Dt, Vy * Dt};
    const double TimeToTarget = DeltaSpeed / Accel;
    const double Burn = std::min(Dt, TimeToTarget);
    const double Fraction = Burn / TimeToTarget;
    const double EndX = Vx + Fraction * DeltaX, EndY = Vy + Fraction * DeltaY;
    const double DistanceX = Vx * Dt + Fraction * DeltaX * (Dt - 0.5 * Burn);
    const double DistanceY = Vy * Dt + Fraction * DeltaY * (Dt - 0.5 * Burn);
    const double Sign = EndX * ForwardX + EndY * ForwardY < 0. ? -1. : 1.;
    const double EndSpeed = Sign * std::hypot(EndX, EndY);
    const double EndYaw = std::abs(EndSpeed) > 1.e-8 ? std::atan2(Sign * EndY, Sign * EndX) * DegPerRadian : LegYaw;
    return {EndSpeed, EndYaw, DistanceX, DistanceY};
}

struct FDriveCalibration
{
    double Forward, Reverse;
    FRateCurve Accel, Brake;
    FRateCurve Turn = LegTurnRadiansPerSec;
};
inline constexpr FDriveCalibration PrimeDrive{ForwardSpeed, ReverseSpeed, AccelerationKmhPerSec, BrakingKmhPerSec};
// The original Victor MDF rates and stock 330-rated XL, using the range's shared classic pilot efficiencies.
inline constexpr double VictorForward = 16.2 * 330. / 80. * (1. + ClassicEfficiency::SpeedTweak) * KmhToCmPerSec;
inline constexpr FDriveCalibration VictorDrive{VictorForward, VictorForward * .666,
    FRateCurve{139.19, 31.56, 18.56}.Scaled(1. + ClassicEfficiency::KineticBurst),
    FRateCurve{142.01, 2150. / 80., 2150. / 80.}.Scaled(1. + ClassicEfficiency::HardBrake)};
inline constexpr FAimAxis VictorYaw{static_cast<float>(100. * (1. + ClassicEfficiency::TwistX)),
    static_cast<float>(103.5 * (1. + ClassicEfficiency::TwistSpeed)), 20.f, static_cast<float>(236.25 * (1. + ClassicEfficiency::ArmReflex))};
inline constexpr FAimAxis VictorPitch{static_cast<float>(30. * (1. + ClassicEfficiency::TwistX)),
    static_cast<float>(75.94 * (1. + ClassicEfficiency::TwistSpeed)), 30.f, VictorYaw.ArmRate};

constexpr FDriveCalibration PortDrive(const StockChassis::FStats& Data)
{
    const double Forward = Data.SpeedFactor * Data.EngineRating / Data.Tons * (1. + ClassicEfficiency::SpeedTweak) * KmhToCmPerSec;
    const auto& A = Data.Acceleration;
    const auto& B = Data.Braking;
    const auto& T = Data.Turning;
    return {Forward, Forward * Data.ReverseFraction,
        FRateCurve{A[0], A[1], A[2]}.Scaled(1. + ClassicEfficiency::KineticBurst),
        FRateCurve{B[0], B[1] / Data.Tons, B[2] / Data.Tons}.Scaled(1. + ClassicEfficiency::HardBrake),
        FRateCurve{T[0], T[1], T[2]}.Scaled(1. + ClassicEfficiency::AnchorTurn)};
}
constexpr FAimAxis PortAxis(const std::array<double,4>& Axis)
{
    return {static_cast<float>(Axis[0] * (1. + ClassicEfficiency::TwistX)), static_cast<float>(Axis[1] * (1. + ClassicEfficiency::TwistSpeed)),
        static_cast<float>(Axis[2]), static_cast<float>(Axis[3] * (1. + ClassicEfficiency::ArmReflex))};
}

inline FDriveStep AdvanceDrive(double Speed, double Throttle, double Seconds, const FDriveCalibration& Chassis = PrimeDrive,
    bool Grounded = true)
{
    if (!Grounded)
    {
        const double Time = std::max(0., Seconds);
        const double TopSpeed = Speed < 0. ? Chassis.Reverse : Chassis.Forward;
        const double TurnRate = Chassis.Turn.At(std::abs(Speed) / TopSpeed) * DegPerRadian;
        return {Speed, Speed * Time, TurnRate * Time};
    }
    const double Goal = std::clamp(Throttle, -1., 1.) * (Throttle < 0. ? Chassis.Reverse : Chassis.Forward);
    FDriveStep Result{Speed, 0., 0.};
    // Small steps keep the speed-dependent curves consistent between render frame rates.
    while (Seconds > 1.e-9)
    {
        double Step = std::min(Seconds, 1. / 240.);
        const double Before = Result.Speed;
        const bool Reversing = Before * Goal < 0.;
        const double Target = Reversing ? 0. : Goal;
        const auto& Curve = Reversing || std::abs(Target) < std::abs(Before) ? Chassis.Brake : Chassis.Accel;
        // Each direction traverses the same throttle curve over its own top speed.
        // Brake on the current side of zero before accelerating on the other side.
        const bool InReverse = Before < 0. || (Before == 0. && Goal < 0.);
        const double TopSpeed = InReverse ? Chassis.Reverse : Chassis.Forward;
        const double Rate = Curve.At(std::abs(Before) / TopSpeed) * KmhToCmPerSec * (TopSpeed / Chassis.Forward);
        const double TimeToTarget = std::abs(Target - Before) / Rate;
        if (Reversing)
        {
            Step = std::min(Step, TimeToTarget);
        }
        const double MovingTime = std::min(TimeToTarget, Step);
        Result.Speed = TimeToTarget <= Step ? Target : Before + std::copysign(Rate * Step, Target - Before);
        Result.Travel += (Before + Result.Speed) * 0.5 * MovingTime + Result.Speed * (Step - MovingTime);
        // Full reverse and full forward use the same point on the turn curve.
        const double MeanFraction = std::abs((Before + Result.Speed) * 0.5) / TopSpeed;
        Result.MaxTurn += Chassis.Turn.At(MeanFraction) * DegPerRadian * Step;
        Seconds -= Step;
    }
    return Result;
}
}
