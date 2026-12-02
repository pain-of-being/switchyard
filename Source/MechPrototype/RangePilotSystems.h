#pragma once

#include "CoreMinimal.h"
#include "ClassicMechEfficiencies.h"

// Inner image in the October 2017 central sight frame, in HUD units.
inline constexpr float RangeScopeWidth = 448.8f;
inline constexpr float RangeScopeHeight = 291.f;
inline constexpr float RangeScopeCorner = 12.f;
inline constexpr float RangeScopeMagnification = 4.4f;

inline float RangeHudScale(float Width, float Height)
{
    return FMath::Min(Width / 1152.f, Height / 720.f);
}

// Project a cockpit HUD offset through the center optic. The magnified image covers the
// underlying central scene; markers outside the optic still use the normal camera.
inline double RangeScopeScaleAt(const FVector2D& Offset, double CockpitZoom)
{
    const double Scale = RangeScopeMagnification / CockpitZoom;
    const auto InLens = [&](double Factor)
    {
        const double X = FMath::Abs(Offset.X * Factor), Y = FMath::Abs(Offset.Y * Factor);
        return X <= RangeScopeWidth * .5 && Y <= RangeScopeHeight * .5 &&
               X + Y <= (RangeScopeWidth + RangeScopeHeight) * .5 - RangeScopeCorner;
    };
    if (InLens(Scale)) return Scale;
    return InLens(1.) ? 0. : 1.;
}

// Controls shared by the cockpit, the tactical displays and the observer camera.
enum class EPilotAction : uint8
{
    ThrottleUp, ThrottleDown, ThrottleReverse, ThrottleDecay, ZoomIn, ZoomOut, ZoomReset,
    ZoomLevel1, ZoomLevel2, ZoomMax, ToggleZoom1, ToggleZoom2, ToggleZoomMax,
    Power, Override, ThermalVision, NightVision, AdvancedZoom, CockpitLamp, CockpitItem,
    Jets, Masc, ECM, Stealth, AMS, Eject, Slot1, Slot2, Slot3, Slot4, Slot5,
    NextContact, PreviousContact, ClearContact, TargetOverlay, FriendlyIcons, BattleGrid, GridInfo, Scoreboard, Help, PauseRange, MechLab,
    Screenshot, ToggleHUD, Telemetry, CombatCamera, Spectator, SpectatorHud, EquipmentDrill,
    ArtCloser, ArtFarther, SpectateUp, SpectateDown, SpectateOrbit, SpectateCursor, SpectateExit, SpectateBoost
};

enum class ERangePage : uint8 { Cockpit, Controls, Grid, Pause, MechLab, Hangar };
enum class ERangePower : uint8 { Online, Offline, Starting, Stopping, Ejected };
enum class ERangeOptic : uint8 { Day, Thermal, Night };

struct FRangePilotSystems
{
    // The Timber Wolf's manual power-on and power-off animations each last two seconds.
    static constexpr float PowerTransitionSeconds = static_cast<float>(2. * (1. - ClassicEfficiency::QuickIgnition));
    void TogglePower();
    void AdvancePower(float DeltaSeconds);

    ERangePage Page = ERangePage::Cockpit;
    ERangePower Power = ERangePower::Online;
    ERangeOptic Optic = ERangeOptic::Day;
    int32 HelpPage = 0;
    bool bGridInfo = true;
    bool bTargetOverlay = false;
    bool bFriendlyIcons = true;
    bool bScoreboard = false;
    bool bHud = true;
    bool bTelemetry = false;
    bool bThirdPerson = false;
    bool bSpectator = false;
    bool bSpectatorHud = true;
    bool bOrbit = false;
    bool bRig = false;
    bool bStealth = false;
    bool bCounter = false;
    bool bAMS = true;
    bool bAdvancedZoom = false;
    bool bLamp = false;
    bool bItem = true;
    bool bJets = false;
    bool bGrounded = false;
    bool bMasc = false;
    float PowerSecondsLeft = 0.f;
    float Fuel = 1.f;
    float Stress = 0.f;
    float VerticalSpeed = 0.f;
    float CoolLeft = 0.f;
    float UavLeft = 0.f;
    FVector UavOrigin = FVector::ZeroVector;
    int32 Charges[5] = {};
    int32 AMSAmmo = 0;
    int32 Interceptions = 0;
    int32 IncomingHits = 0;
    float EnemyLock = 0.f;
    float IncomingTime = -1.f;
    FVector IncomingStart = FVector::ZeroVector;
    FVector IncomingGoal = FVector::ZeroVector;
    FVector IncomingPosition = FVector::ZeroVector;
    float DamageDealt = 0.f;
    int32 Kills = 0;
    float Elapsed = 0.f;
    float FrameMs = 0.f;
    FString Notice;
    double NoticeUntil = 0.;
};

struct FRangeStrike
{
    FVector Point;
    FVector Heading;
    float Age = 0.f;
    int32 Bursts = 0;
    bool bAir = false;
};
