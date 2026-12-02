#pragma once

// Permanent chassis performance, using the final Basic/Elite rules before May 2017.
// Completing Elite doubled the eight Basic effects. Each Elite effect applied once.
namespace ClassicEfficiency
{
inline constexpr double CoolRun = 2. * .075;
inline constexpr double KineticBurst = 2. * .075;
inline constexpr double TwistX = 2. * .025;
inline constexpr double HeatContainment = 2. * .10;
inline constexpr double HardBrake = 2. * .075;
inline constexpr double TwistSpeed = 2. * .025;
inline constexpr double ArmReflex = 2. * .025;
// The archived game data has 10% per rank for Anchor Turn. The 2015 notes list 2.5%.
inline constexpr double AnchorTurn = 2. * .10;

inline constexpr double QuickIgnition = .33;
inline constexpr double FastFire = .05;
inline constexpr double SpeedTweak = .075;
}
