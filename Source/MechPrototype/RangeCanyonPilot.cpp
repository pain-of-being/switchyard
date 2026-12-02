// The trained Canyon team pilot on live walkers. See RangeCanyonPilot.h.
//
// Per frame: every seat's gym mech is rewritten from its walker (pose, speed, jets, fuel, a copy of the walker's own arsenal and damage
// model). At 20 Hz the cockpit picture is refreshed from the live world: terrain line of sight by UE traces from the walker's real eye,
// the trained R-return rule (horizontal reach, weapon cone) on that sight, allied R spots from ARangeGameMode::HasAlliedSpot, the radio
// callouts, scans, missile lock and the reaction-delayed track. At 6 Hz each bot seat's actor decides on Sim.Observe; every frame the
// gym command layer turns the decision into the same MechBot::FCommand the walker accepts through ApplyBotCommand. The gym mirror never
// steps: it only holds the copied state that Observe and TranslateTacticalAction read.

#include "RangeCanyonPilot.h"

#include "CollisionQueryParams.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RangeCanyonBattle.h"
#include "RangeGameMode.h"
#include "RangeWalker.h"

#include <array>
#include <cmath>
#include <cstring>
#include <exception>
#include <memory>
#include <vector>

#include "CanyonTacticalGym.h"
#include "CanyonCommander.h"
#include "MechNeuralPilot.h"
#include "CanyonHybridPilot.h"
#include "CanyonPoptartAssist.h"
#include "CanyonWingmateRidge.h"
#include "CanyonWingmate.h"
#include "CanyonWingmateIntent.h"

// Named, not anonymous: these files may share a unity translation unit with others.
namespace RangeCanyonPilotLocal
{
namespace CA = CanyonAI2017;
using MechChassis::ERegion;

constexpr double PerceptionStep = 1. / 20.;
constexpr double DecisionStep = CA::FCanyonArenaSim::PhysicsDt * CA::FCanyonArenaSim::ActionRepeat; // 6 Hz, as trained
constexpr double WaypointReachedCm = 12000.;
constexpr double SearchLeadCm = 35000.;

inline bool SameText(const char* A, const char* B)
{
    return std::strcmp(A ? A : "", B ? B : "") == 0;
}

inline FVector ToVector(const CA::FVec& V) { return FVector(V.X, V.Y, V.Z); }

inline bool IsPrecisionWeapon(TimberWolf::EWeapon Weapon)
{
    const auto& Def = TimberWolf::WeaponDefinition(Weapon);
    return Def.IsPPC() || Def.Projectile.Charge > 0.;
}
} // namespace RangeCanyonPilotLocal

using namespace RangeCanyonPilotLocal;

struct FCanyonLivePilots::FImpl
{
    enum class EProfileMode : uint8 { Generalist, Established, Learned };
    struct FProfile
    {
        const char* Fit;
        const TCHAR* Checkpoint;
        bool bPairedPeek;
    };
    static constexpr FProfile Profiles[] =
    {
        {"TBR Gauss + 2xcERPPC", TEXT("timber-gauss.bin"), true},
        {"ACH-Prime 6xcSPL", TEXT("cheetah-spl.bin"), false},
        {"VTR-DS 2xPPC + Gauss", TEXT("dragon-slayer.bin"), true}
    };

    struct FSeat
    {
        bool bHasSeenContact = false;
        int32 SoloSearchLeg = 0;
        TWeakObjectPtr<ARangeWalker> Walker;
        int32 Team = 0;
        int32 Build = 0;
        bool bJumpJets = false;
        bool bPoptartCapable = false; // jump jets and a PPC or Gauss
        double GaussCharge = 0.;      // longest Gauss charge on the fit, seconds
        CA::FTacticalAction Act;
        CanyonWingmate::FEngagementIntent Engagement;
        bool bHasAct = false;

        // Jets: what asked for the current burn, and the assist's own schedule.
        bool bAssisting = false;
        bool bSearchPeek = false;
        double AssistUntil = 0.;
        double NextAssist = 0.;
        double NextPeek = 0.;
        std::array<double, Armory::SocketCount> AssistReadyAt{};
        double ReleaseSeenAt = -1.;
        double LastGroundZ = 0., NextLaneSurvey = 0., FirstClearAt = -1.;
        double LaneRise = -1., PeekStartedOnArsenal = 0.;
        int32 LaneTarget = INDEX_NONE, LaneMount = INDEX_NONE;
        bool bDropping = false;
        bool bWasBurning = false;
        bool bBurnAssisted = false;
        FCanyonLivePilots::FJetStats Stats;

        // Distances here measure what the feet actually made good after collision.
        FVector ProgressAnchor = FVector::ZeroVector;
        double PressedSeconds = 0., BlindIdleSeconds = 0., RetryLaneAt = 0.;
        FVector DetourStart = FVector::ZeroVector, DetourGoal = FVector::ZeroVector;
        double DetourUntil = 0.;
        FVector DetourProgressAnchor = FVector::ZeroVector;
        double DetourDriveSeconds = 0.;
        FVector FailedLane = FVector::ZeroVector;
        double AvoidFailedLaneUntil = 0., LastSupportedAt = -10., PreviousSupportIntegral = 0.;

        int32 Profile = INDEX_NONE;
        bool bEstablishedProfile = false;
        int32 ContactPeer = INDEX_NONE, YieldPeer = INDEX_NONE;
        double ContactSeconds = 0., RetryYieldAt = 0., YieldUntil = 0., NextYieldProbe = 0.;
        FVector YieldOrigin = FVector::ZeroVector, YieldDirection = FVector::ZeroVector;
        CA::FBotContactTiming ContactTiming;
    };

    TWeakObjectPtr<UWorld> WorldRef;
    CA::FCanyonMap Map;
    CA::FNeuralPolicyWeights Policy, HybridPolicy;
    std::array<CA::FNeuralPolicyWeights, UE_ARRAY_COUNT(Profiles)> LearnedPolicies;
    std::array<bool, UE_ARRAY_COUNT(Profiles)> bLearnedLoaded{};
    EProfileMode ProfileMode = EProfileMode::Established;
    std::vector<CA::FCuratedBuild> Roster; // The simulator holds a reference for the lifetime of the match.
    std::unique_ptr<CA::FCanyonArenaSim> Sim;
    TArray<FSeat> Seats;
    TArray<AActor*> IgnoredWalkers;
    int32 MutualYieldMask = 0;
    double MutualYieldFrom = 0.;
    double Clock = 0.;
    double PerceptionAccum = 0.;
    double DecisionAccum = 1.e9;
    int32 Decisions = 0;
    CA::FCanyonPoptartAssist RidgeJump;
    bool bPoptart = false;
    bool bLegacyPeek = false;
    bool bPolicyPeek = true;
    bool bRecoverMobility = true, bRecoverRock = false;
    // Who decides for the bot seats: the trained actor (default), or a scripted pilot (-CanyonPilot=v1|v2). All three emit the same
    // tactical action and go through the same command layer.
    enum class EPilot : uint8 { Network, Hybrid, TeacherV1, TeacherV2 };
    std::array<EPilot, 2> DecisionPilots{EPilot::Network, EPilot::Network};
    static bool ParsePilot(const FString& Name, EPilot& Value)
    {
        if (Name.Equals(TEXT("v2"), ESearchCase::IgnoreCase)) Value = EPilot::TeacherV2;
        else if (Name.Equals(TEXT("v1"), ESearchCase::IgnoreCase)) Value = EPilot::TeacherV1;
        else if (Name.Equals(TEXT("hybrid"), ESearchCase::IgnoreCase)) Value = EPilot::Hybrid;
        else if (Name.Equals(TEXT("network"), ESearchCase::IgnoreCase)) Value = EPilot::Network;
        else return false;
        return true;
    }
    static bool IsNeural(EPilot Pilot) { return Pilot == EPilot::Network || Pilot == EPilot::Hybrid; }
    static const char* PilotName(EPilot Pilot)
    {
        return Pilot == EPilot::TeacherV2 ? "v2" : Pilot == EPilot::TeacherV1 ? "v1" : Pilot == EPilot::Hybrid ? "hybrid" : "network";
    }
    static int32 DefaultTactics(EPilot Pilot) { return Pilot == EPilot::Hybrid || Pilot == EPilot::TeacherV2 ? 2 : 1; }
    CA::FCanyonPilotGuidance Guidance;
    std::array<CA::FCanyonCommander, 2> Commanders;
    double NextOrders = 0.;
    bool bLog = false;
    double NextLog = 0.;
    FRandomStream Jitter;

    // Canyon match wingmate controller and trace (CanyonWingmate.h). bWingmate: control or recording is on for this match.
    CanyonWingmate::FController Wingmate;
    CanyonWingmate::FMatchPublic WingmatePublic;
    bool bWingmate = false;
    // Native paired-fixture control, with the same arena, opponent, and aim as the new pilot.
    bool bVolleyCoordination = true;
    std::vector<CA::FTacticalAction*> WingmateActs;

    ~FImpl()
    {
        if (Wingmate.IsRecording()) Wingmate.Finish(Clock, -2, "shutdown");
    }

    // Until a team's first real contact (a direct sight or an R spot by any of its pilots) its pilots move on a waypoint plan built only
    // from public and own-team knowledge: ahead of the team's own drop along the direction it was facing, then the Theta objective,
    // alternating. The waypoint is a movement goal only (FCanyonMech::LiveWaypoint); no enemy is ever placed, sensed or reported.
    std::array<bool, 2> TeamHasSeen{};
    std::array<CA::FVec, 2> OwnDrop{};
    std::array<CA::FVec, 2> OwnFacing{};
    std::array<int32, 2> SearchLeg{};

    ARangeWalker* WalkerAt(int32 Index) const
    {
        return Seats.IsValidIndex(Index) ? Seats[Index].Walker.Get() : nullptr;
    }

    int32 SeatOf(const ARangeWalker* Walker) const
    {
        if (!Walker) return INDEX_NONE;
        for (int32 I = 0; I < Seats.Num(); ++I)
            if (Seats[I].Walker.Get() == Walker) return I;
        return INDEX_NONE;
    }

    bool TerrainClear(UWorld& World, const FVector& From, const FVector& To) const
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(CanyonPilotSight), true);
        Query.AddIgnoredActors(IgnoredWalkers);
        return !World.LineTraceTestByChannel(From, To, ECC_Visibility, Query);
    }

    // Rewrite every gym mech from its walker. Controller memory (route, intent, aim noise, scans, tracks) is not touched here.
    void SyncFromWalkers()
    {
        auto& Mechs = Sim->GetMechsMutable();
        for (int32 I = 0; I < Seats.Num(); ++I)
        {
            const ARangeWalker* Walker = WalkerAt(I);
            if (!Walker) continue;
            auto& M = Mechs[static_cast<std::size_t>(I)];
            const MechBot::FSelf Instruments = Walker->GetBotInstruments();
            M.Position = Instruments.Position;
            M.LegYaw = Instruments.LegYaw;
            M.TorsoYaw = static_cast<float>(Instruments.TorsoYaw);
            M.Pitch = static_cast<float>(Instruments.Pitch);
            M.WeaponYaw = static_cast<float>(Instruments.WeaponYaw);
            M.WeaponPitch = static_cast<float>(Instruments.WeaponPitch);
            M.Speed = Instruments.Speed;
            M.bArmLocked = Walker->IsArmLocked();
            M.JetFuel = Instruments.JetFuel;
            M.bGrounded = Walker->GetSystems().bGrounded;
            M.bJetsActive = Walker->GetSystems().bJets;
            M.VerticalVelCmPerSec = Walker->GetSystems().VerticalSpeed;
            M.Arsenal = Walker->GetArsenal();
            M.Damage = Walker->GetDamageModel();
            M.UpdateShedSections();
        }
    }

    void UpdatePerception(UWorld& World, double Dt)
    {
        auto& Mechs = Sim->GetMechsMutable();
        const int32 N = Seats.Num();
        const ARangeGameMode* Range = World.GetAuthGameMode<ARangeGameMode>();
        const bool bLiveSpots = Range && Range->GetCanyonBattle();

        // Personal sight uses the cockpit optics. The HUD can independently report a sensor contact.
        for (int32 I = 0; I < N; ++I)
        {
            auto& Viewer = Mechs[static_cast<std::size_t>(I)];
            const ARangeWalker* Eyes = WalkerAt(I);
            const bool bSensors = Eyes && Viewer.Alive() && Viewer.ReactorOnline() && Eyes->CanUseSensors();
            const FVector Eye = Eyes ? Eyes->GetSightOrigin() : FVector::ZeroVector;
            const CA::FCanyonCockpitView View(Viewer.LegYaw + Viewer.TorsoYaw, Viewer.Pitch,
                Eyes && !Eyes->IsBotPilot() ? Eyes->GetCockpitVerticalFov() : 60., Eyes ? Eyes->GetZoom() : 1.);
            for (int32 J = 0; J < N; ++J)
            {
                const auto& Target = Mechs[static_cast<std::size_t>(J)];
                const ARangeWalker* Seen = WalkerAt(J);
                bool bVisual = false, bReturn = false;
                if (bSensors && Seen && Target.Team != Viewer.Team && Target.Alive())
                {
                    const auto VisibleSurface = [&](ERegion Region)
                    {
                        const FVector Point = Seen->GetRegionCenter(Region);
                        const FVector Offset = Point - Eye;
                        if (!View.Contains({Offset.X, Offset.Y, Offset.Z})) return false;
                        if (!Range) return TerrainClear(World, Eye, Point);
                        const FVector End = Point + Offset.GetSafeNormal() * (600. * Target.ChassisScale);
                        return Range->TraceRange(Eye, End, Eyes).Walker == Seen;
                    };
                    bVisual = VisibleSurface(ERegion::Hull) || VisibleSurface(ERegion::Cockpit);
                    if (Range) bReturn = Eyes->HasPersonalSensorContact(*Range, *Seen);
                    else
                    {
                        const FVector Head = Seen->GetRegionCenter(ERegion::Cockpit);
                        bReturn = FVector::Dist2D(Seen->GetActorLocation(), Eyes->GetActorLocation()) <= RangeSensors::DirectRangeCm &&
                            FVector::DotProduct((Head - Eye).GetSafeNormal(), Eyes->GetWeaponAimDirection()) > .5 &&
                            TerrainClear(World, Eye, Head);
                    }
                }
                const auto& Fix = Viewer.FriendlyFixes[J];
                const bool bFollowingAlly = Target.Team == Viewer.Team && Fix.bVisual && Clock - Fix.At <= .3;
                if (Seen && bSensors && (Viewer.EnemySeenDirect[J] || bFollowingAlly) && !Target.Alive())
                {
                    const FVector Point = Seen->GetRegionCenter(ERegion::Hull), Offset = Point - Eye;
                    if (View.Contains({Offset.X, Offset.Y, Offset.Z}))
                    {
                        const auto Hit = Range ? Range->TraceRange(Eye, Point, Eyes) : FRangeContact{};
                        if (Range ? (!Hit.HasSurface() || Hit.Walker == Seen) : TerrainClear(World, Eye, Point))
                        {
                            Viewer.WitnessedDestruction[J] = true;
                            Viewer.LastEnemySeenTime[J] = -100.;
                        }
                    }
                }
                Viewer.RecordDirectSight(static_cast<std::size_t>(J), bVisual, Clock);
                Viewer.SensorContact[static_cast<std::size_t>(J)] = bReturn;
            }
        }

        // 2. The live selection each pilot publishes, and the team's R spots: the game's own HasAlliedSpot when the Canyon battle owns
        //    the teams, otherwise the same rule over the live selections.
        for (int32 I = 0; I < N; ++I)
        {
            auto& M = Mechs[static_cast<std::size_t>(I)];
            const ARangeWalker* Walker = WalkerAt(I);
            const int32 Sel = Walker ? SeatOf(Walker->GetSelectedContact()) : INDEX_NONE;
            if (!Walker || !Walker->IsBotPilot()) M.SelectedEnemyIdx = Sel;
            M.HudSelection = Sel;
            M.Scans = {};
            if (Walker && Sel >= 0 && Walker->CanUseSensors())
            {
                auto& Scan = M.Scans[static_cast<std::size_t>(Sel)];
                Scan.ContactLevel = Walker->GetContactInfoLevel();
                Scan.Fraction = Walker->GetTargetScanFraction();
            }
            M.SharedSelection = (Sim->CommsOn(M.Team) && M.ReactorOnline() && Sel >= 0 && Mechs[static_cast<std::size_t>(Sel)].Alive() &&
                                 Mechs[static_cast<std::size_t>(Sel)].Team != M.Team && M.SensorContact[static_cast<std::size_t>(Sel)]) ? Sel : -1;
            const float Lock = Walker ? Walker->GetMissileLockFraction() : 0.f;
            M.MissileLockFraction = Lock;
            M.LockedEnemyIdx = Lock > 0.f ? Sel : -1;
        }
        for (int32 I = 0; I < N; ++I)
        {
            auto& Viewer = Mechs[static_cast<std::size_t>(I)];
            Viewer.EnemySpottedByAlly.fill(false);
            const ARangeWalker* Eyes = WalkerAt(I);
            if (!Eyes || !Eyes->CanUseSensors() || !Viewer.ReactorOnline() || !Sim->CommsOn(Viewer.Team)) continue;
            for (int32 J = 0; J < N; ++J)
            {
                const ARangeWalker* Target = WalkerAt(J);
                if (!Target || Mechs[static_cast<std::size_t>(J)].Team == Viewer.Team || !Mechs[static_cast<std::size_t>(J)].Alive()) continue;
                bool bSpot = false;
                if (bLiveSpots) bSpot = Range->HasAlliedSpot(*Eyes, *Target);
                else
                    for (const auto& Ally : Mechs)
                        bSpot |= Ally.Team == Viewer.Team && Ally.Index != Viewer.Index && Ally.ReactorOnline() && Ally.SharedSelection == J;
                Viewer.EnemySpottedByAlly[static_cast<std::size_t>(J)] = bSpot;
            }
        }

        // Humans originate their own R designations. Only bot pilots synthesize voice calls.
        uint32 Speakers = 0, Listeners = 0;
        for (int32 I = 0; I < N; ++I)
        {
            const ARangeWalker* Walker = WalkerAt(I);
            if (!Walker || !Walker->CanUseSensors()) continue;
            Listeners |= uint32{1} << I;
            if (Walker->IsBotPilot()) Speakers |= uint32{1} << I;
        }
        Sim->BroadcastCallouts(Speakers, Listeners);

        // 4. Aim wander and the reaction-delayed track (gym rules, live inputs).
        for (int32 I = 0; I < N; ++I)
        {
            auto& Viewer = Mechs[static_cast<std::size_t>(I)];
            if (!Viewer.Alive()) continue;
            const double Decay = std::exp(-Dt / std::max(0.05, Viewer.Skill.AimNoiseTau));
            const double Kick = Viewer.Skill.AimNoiseDeg * std::sqrt(std::max(0., 1. - Decay * Decay));
            Viewer.AimNoiseDeg.X = Viewer.AimNoiseDeg.X * Decay + Kick * Viewer.Rng.Normal();
            Viewer.AimNoiseDeg.Y = Viewer.AimNoiseDeg.Y * Decay + Kick * Viewer.Rng.Normal();
            if (Clock - Viewer.LastPerceptionSample < std::max(0.08, 0.5 * Viewer.Skill.ReactionTime)) continue;
            const double SampleDt = std::max(0.08, Clock - Viewer.LastPerceptionSample);
            Viewer.LastPerceptionSample = Clock;
            for (int32 J = 0; J < N; ++J)
            {
                const auto& Enemy = Mechs[static_cast<std::size_t>(J)];
                if (Enemy.Team != Viewer.Team && Enemy.Alive()) Sim->SampleContact(Viewer, Enemy, Clock, SampleDt);
            }
        }

        UpdateWaypoints();
    }

    void UpdateWaypoints()
    {
        auto& Mechs = Sim->GetMechsMutable();
        for (const auto& M : Mechs)
        {
            if (!M.Alive() || !M.ReactorOnline()) continue;
            if (Seats[M.Index].bHasSeenContact) continue;
            for (std::size_t J = 0; J < Mechs.size(); ++J)
            {
                if (Mechs[J].Team == M.Team) continue;
                if (!(M.EnemySeenDirect[J] || M.SensorContact[J] || M.EnemySpottedByAlly[J] || M.LastTrackFromCallout[J])) continue;
                if (!TeamHasSeen[static_cast<std::size_t>(M.Team & 1)] && (bLog || bPoptart))
                    UE_LOG(LogTemp, Display, TEXT("CanyonPilot first contact | t %.2f | team %d | seat %d"), Clock, M.Team, M.Index);
                TeamHasSeen[static_cast<std::size_t>(M.Team & 1)] = true;
                Seats[M.Index].bHasSeenContact = true;
                break;
            }
        }
        for (int32 Team = 0; Team < 2; ++Team)
        {
            const bool Shared = Sim->CommsOn(Team);
            bool bReached = false;
            for (int32 I = 0; I < Seats.Num(); ++I)
            {
                auto& M = Mechs[static_cast<std::size_t>(I)];
                if (Seats[I].Team != Team) continue;
                auto& Seat = Seats[I];
                M.bLiveWaypoint = !Seat.bHasSeenContact;
                M.LiveWaypoint = WaypointFor(Seat);
                if (M.bLiveWaypoint && M.Alive() && CA::Length2D(M.Position - M.LiveWaypoint) < WaypointReachedCm)
                {
                    if (Shared) bReached = true;
                    else ++Seat.SoloSearchLeg;
                }
            }
            if (!bReached) continue;
            ++SearchLeg[static_cast<std::size_t>(Team)];
            if (bLog || bPoptart)
                UE_LOG(LogTemp, Display, TEXT("CanyonPilot search waypoint | t %.2f | team %d | leg %d"), Clock, Team, SearchLeg[static_cast<std::size_t>(Team)]);
        }
    }

    // Even legs: ahead of the team's own drop along its spawn facing, a little further each pass. Odd legs: the public Theta objective.
    CA::FVec WaypointFor(const FSeat& Seat) const
    {
        const int32 Team = Seat.Team;
        const int32 Leg = Sim->CommsOn(Team) ? SearchLeg[static_cast<std::size_t>(Team & 1)] : Seat.SoloSearchLeg;
        if (Leg % 2) return Map.ThetaObjective();
        const double Lead = SearchLeadCm * (1. + 0.5 * (Leg / 2));
        return OwnDrop[static_cast<std::size_t>(Team & 1)] + OwnFacing[static_cast<std::size_t>(Team & 1)] * Lead;
    }

    // Distance along a ray to the first terrain or static blocker (Max when clear), walkers ignored.
    double TerrainReach(UWorld& World, const FVector& From, const FVector& Dir, double Max) const
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(CanyonPilotPeek), true);
        Query.AddIgnoredActors(IgnoredWalkers);
        FHitResult Hit;
        return World.LineTraceSingleByChannel(Hit, From, From + Dir * Max, ECC_Visibility, Query) ? Hit.Distance : Max;
    }

    // A precision gun (PPC or Gauss) of this mech that can shoot within the next third of a second, the reach of the longest one and the
    // installed heat of the coolest ready one. ReadyAt and Time are both the walker's own fixed-step arsenal clock (copied each frame).
    bool PrecisionReady(const CA::FCanyonMech& M, double& ReachCm, double& ShotHeat) const
    {
        ReachCm = 0.;
        ShotHeat = 1.e9;
        bool bReady = false;
        const auto Online = M.OnlineMounts();
        for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto Weapon = M.Arsenal.MountedWeapon(Mount);
            if (!Weapon || !Online[static_cast<std::size_t>(Mount)] || !IsPrecisionWeapon(*Weapon) || M.Arsenal.Ammo(*Weapon) == 0) continue;
            const auto Readout = M.Arsenal.Readout(Mount, true);
            if (Readout.State == TimberWolf::EMountState::Offline) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*Weapon)];
            ReachCm = std::max(ReachCm, Spec.MaxMeters * 100.);
            const bool bSoon = Readout.State == TimberWolf::EMountState::Ready ||
                M.Arsenal.Cycles[static_cast<std::size_t>(Mount)].ReadyAt - M.Arsenal.Time <= 0.35;
            if (bSoon) ShotHeat = std::min(ShotHeat, static_cast<double>(Spec.InstalledHeat()));
            bReady |= bSoon;
        }
        return bReady;
    }

    // The poptart assist: a capable bot whose chosen target is hidden from its eye by cover, but would be in the open from an eye lifted
    // one short jump, with a precision gun about ready and heat and fuel to spare, rises for the shot and drops once it has fired.
    bool WantsCoveredShot(UWorld& World, const FSeat& Seat, const CA::FCanyonMech& M) const
    {
        if (!bPoptart || !Seat.bPoptartCapable || !M.bGrounded || M.JetFuel < 0.55 || Clock < Seat.NextAssist || !Seat.bHasAct) return false;
        if (Seat.Act.FireChoice == 0 || Seat.Act.FireChoice == 4) return false; // the actor is cooling or escaping
        const int32 Target = M.NavigationContact;
        if (Target < 0 || Target >= Seats.Num() || M.EnemySeenDirect[static_cast<std::size_t>(Target)]) return false;
        if (Clock - M.LastEnemySeenTime[static_cast<std::size_t>(Target)] > 8.) return false;
        // Heat room for one precision shot under the command layer's own fire cap (0.80, or 0.94 at max alpha): it would refuse the
        // shot above it, so a hop without that room would only expose the mech.
        double ReachCm = 0., ShotHeat = 0.;
        if (!PrecisionReady(M, ReachCm, ShotHeat)) return false;
        const double FireCap = Seat.Act.FireChoice == 2 ? 0.94 : 0.80;
        if ((M.Arsenal.Heat + ShotHeat) / std::max(1., M.HeatSinks().Capacity) > FireCap) return false;
        const CA::FVec Known = M.DelayedEnemyPos[static_cast<std::size_t>(Target)];
        const double Range = CA::Length2D(Known - M.Position);
        if (Range < 9000. || Range > ReachCm) return false;
        const ARangeWalker* Walker = Seat.Walker.Get();
        if (!Walker) return false;
        // Where the pilot believes the enemy stands, at chest height: only its own (or its team's) picture, never the hidden body.
        const FVector Eye = Walker->GetSightOrigin();
        const FVector Chest = ToVector(Known) + FVector(0., 0., 0.75 * (Eye.Z - M.Position.Z));
        return !TerrainClear(World, Eye, Chest) && TerrainClear(World, Eye + FVector(0., 0., 700.), Chest);
    }

    // A search peek is honest: nobody on the team has a contact yet, and the pilot's own forward view is cut short by a crest that an eye
    // lifted one short jump would see past. Only terrain and the pilot's own sight lines decide it.
    bool WantsSearchPeek(UWorld& World, const FSeat& Seat, const CA::FCanyonMech& M) const
    {
        if (!bPoptart || !Seat.bJumpJets || !M.bLiveWaypoint || !M.bGrounded || M.JetFuel < 0.6 ||
            Clock < Seat.NextPeek || Clock < Seat.NextAssist)
            return false;
        const ARangeWalker* Walker = Seat.Walker.Get();
        if (!Walker) return false;
        const FVector Eye = Walker->GetSightOrigin();
        const FVector Ahead = ToVector(CA::Direction(M.LegYaw + M.TorsoYaw, 0.));
        constexpr double Look = 40000.;
        const double Ground = TerrainReach(World, Eye, Ahead, Look);
        if (Ground > 20000.) return false; // the view ahead is already open
        const double Lifted = TerrainReach(World, Eye + FVector(0., 0., 700.), Ahead, Look);
        return Lifted >= std::min(Look, 1.5 * Ground + 5000.);
    }

    void StartAssist(FSeat& Seat, const CA::FCanyonMech& M, bool bPeek)
    {
        Seat.bAssisting = true;
        Seat.bSearchPeek = bPeek;
        Seat.AssistUntil = Clock + (bPeek ? 0.8 : std::clamp(Seat.GaussCharge + 0.6, 0.9, 1.6));
        Seat.ReleaseSeenAt = -1.;
        for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
            Seat.AssistReadyAt[static_cast<std::size_t>(Mount)] = M.Arsenal.Cycles[static_cast<std::size_t>(Mount)].ReadyAt;
    }

    void StopAssist(FSeat& Seat)
    {
        Seat.bAssisting = false;
        Seat.NextAssist = Clock + (Seat.bSearchPeek ? 2.5 : 4.0);
        if (Seat.bSearchPeek) Seat.NextPeek = Clock + 7. + Jitter.FRandRange(0.f, 3.f);
        Seat.bSearchPeek = false;
    }

    // While the assist holds the jets: keep rising until the burn time is up, fuel runs low, or a precision gun has fired (then drop a
    // moment later so the shot leaves from the top of the hop).
    bool HoldAssist(FSeat& Seat, const CA::FCanyonMech& M)
    {
        if (!Seat.bAssisting) return false;
        if (!Seat.bSearchPeek && Seat.ReleaseSeenAt < 0.)
            for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
            {
                const auto Weapon = M.Arsenal.MountedWeapon(Mount);
                if (Weapon && IsPrecisionWeapon(*Weapon) &&
                    M.Arsenal.Cycles[static_cast<std::size_t>(Mount)].ReadyAt > Seat.AssistReadyAt[static_cast<std::size_t>(Mount)] + 1.e-6)
                    Seat.ReleaseSeenAt = Clock;
            }
        const bool bDone = Clock >= Seat.AssistUntil || M.JetFuel < 0.15 || !M.ReactorOnline() ||
            (Seat.ReleaseSeenAt >= 0. && Clock - Seat.ReleaseSeenAt > 0.15);
        if (bDone) StopAssist(Seat);
        return !bDone;
    }

    bool UsesPairedPeek(const FSeat& Seat) const
    {
        return Seat.bEstablishedProfile && Profiles[Seat.Profile].bPairedPeek;
    }

    void GuideSkirmish(const CA::FCanyonMech& M, CA::FTacticalAction& Act) const
    {
        if (!M.ReactorOnline() || Act.FireChoice == 0 || Act.FireChoice == 4 ||
            M.Damage.GetStructureFraction(ERegion::Hull) < .58 ||
            M.Arsenal.Heat > .68 * M.HeatSinks().Capacity) return;
        const int Target = Sim->SelectTargetForAction(M, Act.TargetChoice, Sim->AlliedFocusTarget(M), true);
        if (Target < 0) return;
        const auto Local = Sim->SquadPicture(M, Target);
        if (!Local.NearbyAllies || Local.LocalThreats > Local.NearbyAllies + 2) return;
        const double Optimal = M.ComputeLiveEffectiveRangeMeters();
        const double Range = CA::Length2D(M.DelayedEnemyPos[Target] - M.Position) * .01;
        if (Range > 1.55 * Optimal || Range < .43 * Optimal) return;
        const float Side = FMath::Abs(Act.MoveStrafe) > .15f ? FMath::Sign(Act.MoveStrafe) : M.Index % 2 ? -1.f : 1.f;
        Act.MoveStrafe = Side * FMath::Max(.48f, FMath::Abs(Act.MoveStrafe));
        if (Range > .85 * Optimal) Act.MoveForward = FMath::Max(.20f, Act.MoveForward);
    }

    // Survey from elevated cockpit and muzzle positions. A contact behind cover supplies only its reported position.
    void SurveyPeekLane(UWorld& World, const ARangeWalker& Walker, FSeat& Seat,
        const CA::FCanyonMech& M, const MechBot::FCommand& Command) const
    {
        const int Target = M.NavigationContact;
        Seat.LaneTarget = Target;
        Seat.LaneMount = INDEX_NONE;
        Seat.LaneRise = -1.;
        if (Target < 0 || Clock - M.LastEnemySeenTime[Target] > 8.) return;
        const FVector Eye = Walker.GetSightOrigin();
        const FVector Aim = M.SelectedEnemyIdx == Target && Command.AimDistanceCm > 0. ?
            Eye + ToVector(CA::Direction(M.LegYaw + Command.DesiredYaw, Command.DesiredPitch)) * Command.AimDistanceCm :
            ToVector(M.DelayedEnemyPos[Target]) + FVector(0., 0., .75 * (Eye.Z - M.Position.Z));
        const double Range = FVector::Dist(Eye, Aim);
        if (Range < 9000.) return;
        const auto Online = M.OnlineMounts();
        const double HeatLimit = (Seat.Act.FireChoice == 2 ? .94 : .80) * M.HeatSinks().Capacity;
        const double FuelRate = M.Build.Loadout.JetFuelRate();
        const double ReadyLead = UsesPairedPeek(Seat) ? .55 : .35;
        const double Velocity = std::clamp(static_cast<double>(Walker.GetSystems().VerticalSpeed), 0., 950.);
        const double TimeToCruise = (950. - Velocity) / 1350.;
        const double RiseToCruise = .5 * (Velocity + 950.) * TimeToCruise;
        const double MaxRise = 1800. - std::max(0., M.Position.Z - Seat.LastGroundZ);
        for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto Weapon = M.Arsenal.MountedWeapon(Mount);
            if (!Weapon || !IsPrecisionWeapon(*Weapon)) continue;
            const auto Readout = M.Arsenal.Readout(Mount, Online[Mount]);
            const auto& Cycle = M.Arsenal.Cycles[Mount];
            if (Readout.State != TimberWolf::EMountState::Ready &&
                !(Readout.State == TimberWolf::EMountState::Recycling && Cycle.ReadyAt - M.Arsenal.Time <= ReadyLead)) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*Weapon)];
            if (Range > Spec.MaxMeters * 100.) continue;
            const FVector Muzzle = Walker.GetMuzzleLocation(Mount);
            // Once this ordinary shot assist is aloft, retain its original height ceiling as a survey sample.
            // A small ascent otherwise discards the largest grounded sample for nearly a full 150 cm.
            const bool bKeepCeiling = Seat.bAssisting && !Seat.bSearchPeek && !M.bGrounded;
            const int LastStep = static_cast<int>(bKeepCeiling ? std::ceil(MaxRise / 150.) : std::floor(MaxRise / 150.));
            for (int Step = 0; MaxRise >= 0. && Step <= LastStep; ++Step)
            {
                const double Rise = std::min(150. * Step, MaxRise);
                if (Seat.LaneRise >= 0. && Rise >= Seat.LaneRise) break;
                const double Burn = Rise <= RiseToCruise ? (std::sqrt(Velocity * Velocity + 2700. * Rise) - Velocity) / 1350.
                    : TimeToCruise + (Rise - RiseToCruise) / 950.;
                if (M.JetFuel - Burn * FuelRate < .18 || M.Arsenal.Heat + Spec.InstalledHeat() + Burn * 3. > HeatLimit) break;
                const FVector Up(0., 0., Rise);
                if (TerrainClear(World, Eye + Up, Aim) && TerrainClear(World, Muzzle + Up, Aim))
                {
                    Seat.LaneMount = Mount;
                    Seat.LaneRise = Rise;
                    break;
                }
            }
            if (Seat.LaneRise == 0.) break; // One usable exposed gun already gives us the shot.
        }
    }

    bool AdaptivePeek(UWorld& World, ARangeWalker& Walker, FSeat& Seat, const CA::FCanyonMech& M,
        MechBot::FCommand& Command)
    {
        if (M.bGrounded)
        {
            Seat.LastGroundZ = M.Position.Z;
            Seat.bDropping = false;
        }
        if (Seat.bDropping || !Seat.bJumpJets) return false;
        const bool bFiringIntent = Seat.Act.FireChoice != 0 && Seat.Act.FireChoice != 4 && !Command.bTwisting;
        const bool bAscending = Walker.GetSystems().VerticalSpeed > 0.f || Walker.GetSystems().bJets;
        const bool bPairedPeek = UsesPairedPeek(Seat);
        const int Target = M.NavigationContact;
        const bool bHasFreshTrack = Target >= 0 && Clock - M.LastEnemySeenTime[Target] <= 1.5;
        const bool bFuelReady = M.bGrounded ? M.HasFuelForPrecisionPeek() : M.JetFuel >= .18;
        const bool bCanSurvey = (bPoptart || (bPairedPeek && bHasFreshTrack) || Seat.bAssisting || Command.bJets || bAscending) &&
            Seat.bPoptartCapable && bFiringIntent && M.ReactorOnline() &&
            bFuelReady && Target >= 0 && (Seat.bAssisting || Clock >= Seat.NextAssist);
        if (!bCanSurvey)
        {
            Seat.LaneTarget = INDEX_NONE;
            Seat.LaneRise = -1.;
        }
        else if (Clock >= Seat.NextLaneSurvey || Seat.LaneTarget != Target)
        {
            Seat.NextLaneSurvey = Clock + .08;
            SurveyPeekLane(World, Walker, Seat, M, Command);
        }

        // The actor may request jets even when its planned shot cannot clear the ridge or just failed.
        // Keep its ground movement and let the next survey decide when the crest is reachable.
        if (Command.bJets && Seat.bPoptartCapable && M.bGrounded && bFiringIntent && bHasFreshTrack &&
            !M.EnemySeenDirect[Target] && Seat.LaneRise < 0.)
        {
            const double Range = CA::Length2D(M.DelayedEnemyPos[Target] - M.Position);
            if (Range >= 9000. && Range <= 135. * M.ComputeLiveEffectiveRangeMeters()) Command.bJets = false;
        }

        const bool bSearch = Seat.bAssisting && Seat.bSearchPeek;
        if ((!Seat.bAssisting || bSearch) && Seat.LaneRise > 0. && (M.bGrounded || bAscending))
        {
            StartAssist(Seat, M, false);
            Seat.AssistUntil = Clock + 2.2;
            Seat.FirstClearAt = -1.;
            Seat.PeekStartedOnArsenal = M.Arsenal.Time;
            UE_LOG(LogTemp, Display, TEXT("CanyonPilot peek | t %.2f | seat %d | %s | target %d mount %d rise %.0f"),
                Clock, M.Index, bSearch ? TEXT("extend search") : bAscending ? TEXT("extend climb") : TEXT("lift"),
                Target, Seat.LaneMount, Seat.LaneRise);
        }
        if (Seat.bAssisting && !Seat.bSearchPeek)
        {
            int32 Released = 0;
            for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
            {
                const auto Weapon = M.Arsenal.MountedWeapon(Mount);
                if (Weapon && IsPrecisionWeapon(*Weapon) && M.Arsenal.Cycles[Mount].LastEmission > Seat.PeekStartedOnArsenal)
                    ++Released;
            }
            if (Seat.LaneRise == 0.)
            {
                if (Seat.FirstClearAt < 0.) Seat.FirstClearAt = Clock;
            }
            else Seat.FirstClearAt = -1.;
            if (Released > 0 && Seat.ReleaseSeenAt < 0.) Seat.ReleaseSeenAt = Clock;
            const bool bWaitForPair = bPairedPeek && Released == 1 && Clock - Seat.ReleaseSeenAt < .38;
            const double ClearHold = bPairedPeek ? .53 : DecisionStep;
            // Once the gun clears, allow its fire decision; upward momentum
            // carries it through the crest after thrust stops. Never chase a lost firing lane.
            if ((Released > 0 && !bWaitForPair) || Seat.LaneRise < 0. || Clock >= Seat.AssistUntil ||
                (Seat.FirstClearAt >= 0. && Clock - Seat.FirstClearAt >= ClearHold))
            {
                UE_LOG(LogTemp, Display, TEXT("CanyonPilot peek | t %.2f | seat %d | drop %s"),
                    Clock, M.Index, Released > 0 ? TEXT("release") : Seat.LaneRise < 0. ? TEXT("lane lost") :
                    Seat.FirstClearAt >= 0. ? TEXT("clear") : TEXT("time limit"));
                StopAssist(Seat);
                Seat.bDropping = !M.bGrounded;
                return false;
            }
            return true;
        }
        if (!Seat.bAssisting && !Command.bJets && WantsSearchPeek(World, Seat, M))
        {
            StartAssist(Seat, M, true);
            ++Seat.Stats.SearchPeeks;
        }
        return HoldAssist(Seat, M);
    }

    // Mirror visible combat selections to the walker's scan and lock. Allied spots remain available to navigation.
    // A pilot keeps the target it has locked the way a human wingman does: through a torso twist, a reload or a look
    // elsewhere. It lets go when it picks another, or when its sensors have had no return for the target
    // decay. The team still receives the spot only while this pilot's own sensors hold the contact (HasAlliedSpot).
    void AcquireContact(FSeat& Seat, ARangeWalker& Walker, const CA::FCanyonMech& M)
    {
        ARangeWalker* Current = Walker.GetSelectedContact();
        const int32 CurrentSeat = SeatOf(Current);
        ARangeWalker* Want = WalkerAt(M.SelectedEnemyIdx);
        const bool bCurrentReturn = Current && Walker.IsSensorContact(Current);
        const bool bWantedReturn = Want && Want != Current && Walker.IsSensorContact(Want);
        const int32 Next = Seat.ContactTiming.Update(CurrentSeat, M.SelectedEnemyIdx, bCurrentReturn, bWantedReturn, Clock);
        if (Current != WalkerAt(Next)) Walker.ObserveBotTarget(WalkerAt(Next));
    }

    // Sample a short corridor against the same blocking channel as the moving capsule. Follow the
    // relief between samples so an uphill lane can be selected, and require support below every step.
    double WalkLane(UWorld& World, const ARangeWalker& Walker, FVector Foot, const FVector& Direction,
                    const FCollisionQueryParams& Query, double& UphillGrade, bool bYield = false) const
    {
        constexpr double Spacing = 500.;
        constexpr int32 Steps = 7;
        const float Radius = MechChassis::MovementCapsuleRadius * .9f;
        const double ProbeHeight = FMath::Max(Walker.ActualHalfHeight(), static_cast<double>(Radius) + 280.);
        const FVector Lift(0., 0., ProbeHeight);
        const auto Body = FCollisionShape::MakeSphere(Radius);
        double Reach = 0.;
        for (int32 J = 0; J < Steps; ++J)
        {
            const FVector Next = Foot + Direction * Spacing;
            FHitResult Ground;
            if (!World.LineTraceSingleByChannel(Ground, Next + FVector(0.,0.,650.), Next - FVector(0.,0.,850.),
                                                ECC_Pawn, Query)) break;
            if (bYield && Cast<ARangeWalker>(Ground.GetActor())) break;
            const double Rise = Ground.ImpactPoint.Z - Foot.Z;
            if (Rise > Spacing || Rise < -Spacing * 1.4 || Ground.ImpactNormal.Z < .55) break;
            FHitResult Blocker;
            if (World.SweepSingleByChannel(Blocker, Foot + Lift, Ground.ImpactPoint + Lift, FQuat::Identity,
                                           ECC_Pawn, Body, Query)) break;
            UphillGrade = FMath::Max(UphillGrade, Rise / Spacing);
            Foot = Ground.ImpactPoint;
            Reach += Spacing;
        }
        return Reach;
    }

    void RecoverMobility(UWorld& World, const ARangeWalker& Walker, FSeat& Seat, const CA::FCanyonMech& M,
                         MechBot::FCommand& Command, double Dt)
    {
        const FVector Foot = ToVector(M.Position);
        const bool Powered = M.ReactorOnline() && !Walker.IsStartupMovementLocked();
        if (!Powered)
        {
            // Recovery must not build up while the reactor is down.
            Seat.ProgressAnchor = Foot;
            Seat.PressedSeconds = Seat.BlindIdleSeconds = Seat.DetourUntil = 0.;
            return;
        }
        // Pause ground recovery through a jump. On landing actual horizontal progress clears the
        // stall history; hopping straight up beside the same wall must not clear it.
        const double SupportedTime = Walker.GetSupportedSubstepSeconds();
        const bool bFootContact = SupportedTime > Seat.PreviousSupportIntegral;
        Seat.PreviousSupportIntegral = SupportedTime;
        if (Command.bJets || M.bJetsActive)
        {
            Seat.DetourDriveSeconds = 0.;
            Seat.LastSupportedAt = -10.;
            return;
        }
        const bool bDriven = FMath::Abs(Walker.GetThrottle()) >= .35 && FMath::Abs(Command.Drive) >= .18;
        const bool bUseContact = bRecoverRock || (bDriven || Seat.DetourUntil > Clock);
        if (M.bGrounded || (bUseContact && bFootContact)) Seat.LastSupportedAt = Clock;
        // The capsule alternates supported/unsupported while its feet chatter against a steep toe.
        // Let the existing lane recovery count those brief gaps when altitude is nearly stationary.
        if (!M.bGrounded && (!bUseContact || Clock - Seat.LastSupportedAt > .25 ||
                             FMath::Abs(M.VerticalVelCmPerSec) > 220.)) return;
        if (FVector::DistSquared2D(Foot, Seat.ProgressAnchor) > FMath::Square(280.))
        {
            Seat.ProgressAnchor = Foot;
            Seat.PressedSeconds = Seat.BlindIdleSeconds = 0.;
        }
        // Recheck actual travel along a committed lane. Time spent pivoting into
        // the lane or changing from forward to reverse is not a failed attempt.
        bool bDetourBlocked = false;
        if (Seat.DetourUntil > Clock)
        {
            const FVector Lane = (Seat.DetourGoal - Foot).GetSafeNormal2D();
            const double Along = FVector::DotProduct(Walker.GetActorForwardVector(), Lane) * Walker.GetThrottle();
            if (Along < .55 || FVector::DistSquared2D(Foot, Seat.DetourProgressAnchor) >= FMath::Square(100.))
            {
                Seat.DetourProgressAnchor = Foot;
                Seat.DetourDriveSeconds = 0.;
            }
            else
            {
                Seat.DetourDriveSeconds += Dt;
                bDetourBlocked = Seat.DetourDriveSeconds >= 1.5;
            }
        }
        if (Seat.DetourUntil > 0. && (bDetourBlocked || Clock >= Seat.DetourUntil ||
            FVector::DistSquared2D(Foot, Seat.DetourGoal) < FMath::Square(300.)))
        {
            if (bDetourBlocked || (Clock >= Seat.DetourUntil && FVector::DistSquared2D(Foot, Seat.DetourStart) < FMath::Square(500.)))
            {
                Seat.FailedLane = (Seat.DetourGoal - Seat.DetourStart).GetSafeNormal2D();
                Seat.AvoidFailedLaneUntil = Clock + 15.;
            }
            Seat.DetourUntil = 0.;
            Seat.ProgressAnchor = Foot;
            Seat.PressedSeconds = bDetourBlocked ? 2.75 : 0.;
            Seat.BlindIdleSeconds = 0.;
        }
        if (Seat.DetourUntil <= 0.)
        {
            const auto Contact = [](bool Seen) { return Seen; };
            const bool HasContact = std::any_of(M.EnemySeenDirect.begin(), M.EnemySeenDirect.end(), Contact) ||
                std::any_of(M.EnemySpottedByAlly.begin(), M.EnemySpottedByAlly.end(), Contact);
            Seat.PressedSeconds = FMath::Max(0., Seat.PressedSeconds + (FMath::Abs(Command.Drive) >= .18f ? Dt : -Dt));
            const bool HoldingCover = Sim->UsesTacticsV2(M.Team) && M.Tactics.Mode == CA::FCanyonTacticalMemory::EMode::Covered;
            Seat.BlindIdleSeconds = !HasContact && !HoldingCover && Walker.GetHeatFraction() < .78f ? Seat.BlindIdleSeconds + Dt : 0.;
            if (Clock < Seat.RetryLaneAt || (Seat.PressedSeconds < 2.75 && Seat.BlindIdleSeconds < 6.)) return;

            // A stationary bot with no sight should regain an angle near its team. If it was trying to
            // move, keep as much of the requested (possibly reverse) travel heading as the real terrain allows.
            double Preferred = M.LegYaw + Command.Steer * 40. + (Command.Drive < 0.f ? 180. : 0.);
            if (Seat.PressedSeconds < 2.75)
            {
                CA::FVec Goal = WaypointFor(Seat);
                double BestRange = 1.e30;
                for (const auto& Ally : Sim->GetMechs())
                {
                    const auto Fix = Sim->FriendlyFix(M, Ally);
                    if (!Fix) continue;
                    const double Range = CA::Length2D(Fix->Position - M.Position);
                    if (Range > 3000. && Range < BestRange) { Goal = Fix->Position; BestRange = Range; }
                }
                Preferred = CA::YawOf(Goal - M.Position);
            }

            // A live, grounded throttle with no displacement is stronger evidence than a point
            // sampled above the soles. Look across or back down the grade on the first stalled attempt.
            const bool Pushing = Seat.PressedSeconds >= 2.75 && FMath::Abs(Walker.GetThrottle()) >= .18f;
            const FVector BlockedTravel = Walker.GetActorForwardVector() * FMath::Sign(Walker.GetThrottle());
            FCollisionQueryParams Query(SCENE_QUERY_STAT(CanyonPilotDetour), false, &Walker);
            // Check the first half-chassis length at the actual toe of the stuck walker.
            // The long corridor probe samples at chest height and can see over a rocky lip.
            const auto* Capsule = CastChecked<UCapsuleComponent>(Walker.GetRootComponent());
            const FVector ProbeStart = Walker.GetActorLocation() + FVector(0., 0., 3.);
            const double LocalStep = Capsule->GetScaledCapsuleRadius();
            const auto Shape = Capsule->GetCollisionShape(-2.f);
            double BestScore = -1.e30, BestReach = 0.;
            FVector BestDirection = FVector::ZeroVector;
            for (int32 I=0; I<12; ++I)
            {
                const double Offset = (I <= 6 ? I : I-12) * 30.;
                const FVector Direction = FRotator(0., Preferred + Offset, 0.).Vector();
                double UphillGrade = 0.;
                const double Reach = WalkLane(World, Walker, Foot, Direction, Query, UphillGrade);
                if (Reach < 500.) continue;
                // At stalls, several clear lanes are usually available; prefer the direction the policy wanted.
                const bool FailedRecently = Clock < Seat.AvoidFailedLaneUntil && FVector::DotProduct(Direction, Seat.FailedLane) > .8;
                const double IntoBlocker = Pushing ? FMath::Max(0., FVector::DotProduct(Direction, BlockedTravel)) : 0.;
                double Clearance = 1.;
                if (Pushing)
                {
                    FHitResult Obstacle;
                    if (World.SweepSingleByChannel(Obstacle, ProbeStart, ProbeStart + Direction * LocalStep,
                            FQuat::Identity, ECC_Pawn, Shape, Query) && Obstacle.ImpactNormal.Z < .63)
                        Clearance = Obstacle.Time;
                }
                const double Score = 12000. * (Clearance - 1.) + Reach + 850. * FMath::Cos(FMath::DegreesToRadians(Offset)) -
                    4800. * IntoBlocker - 1000. * UphillGrade - (FailedRecently ? 5000. : 0.);
                if (Score <= BestScore) continue;
                BestScore = Score;
                BestDirection = Direction;
                BestReach = Reach;
            }
            Seat.RetryLaneAt = Clock + 1.;
            if (BestReach <= 0.) return;
            Seat.DetourProgressAnchor = Foot;
            Seat.DetourDriveSeconds = 0.;
            Seat.DetourStart = Foot;
            Seat.DetourGoal = Foot + BestDirection * (BestReach - 150.);
            Seat.DetourUntil = Clock + 7.;
            if (bLog) UE_LOG(LogTemp, Display, TEXT("CanyonPilot detour | t %.2f | seat %d | stalled %.1f | blind idle %.1f | lane %.0f cm | heading %.0f"),
                Clock, M.Index, Seat.PressedSeconds, Seat.BlindIdleSeconds, BestReach, BestDirection.Rotation().Yaw);
        }
        // Pivot if the open lane is off to the side. Back down it when it lies aft, so a reversing
        // mech can keep using its forward mounts. All aiming, grouping and trigger fields stay policy-driven.
        const double Yaw = (Seat.DetourGoal - Foot).Rotation().Yaw;
        const double Delta = FMath::FindDeltaAngleDegrees(M.LegYaw,Yaw);
        const bool Reverse = FMath::Abs(Delta) > 100.;
        const double HeadingError = Reverse ? FMath::FindDeltaAngleDegrees(M.LegYaw,Yaw+180.) : Delta;
        Command.Steer = static_cast<float>(FMath::Clamp(HeadingError / 20.,-1.,1.));
        Command.Drive = static_cast<float>((Reverse ? -1. : 1.) * .9 * FMath::Clamp((70. - FMath::Abs(HeadingError)) / 45.,0.,1.));
    }

    // The lower seat has right of way. If the yielding seat has no clear exit, its partner
    // may take the exit instead. The pair chooses together before either command is applied.
    bool FindYieldLane(UWorld& World, const ARangeWalker& Walker, const CA::FCanyonMech& M,
                       const ARangeWalker& Peer, FVector& Direction) const
    {
        const FVector Away = (Walker.GetActorLocation() - Peer.GetActorLocation()).GetSafeNormal2D();
        const FVector Foot = ToVector(M.Position);
        FCollisionQueryParams Query(SCENE_QUERY_STAT(CanyonFriendlyYield), false, &Walker);
        double Best = -1.e10;
        for (double Offset : {0., 180., -25., 25., 155., 205., -50., 50., 130., 230.})
        {
            const double Angle = FMath::DegreesToRadians(M.LegYaw + Offset);
            const FVector Want(FMath::Cos(Angle), FMath::Sin(Angle), 0.);
            const double Opening = FVector::DotProduct(Away, Want);
            if (Opening <= .32) continue;
            double Grade = 0.;
            const double Reach = WalkLane(World, Walker, Foot, Want, Query, Grade, true);
            if (Reach < 1000.) continue;
            const double Score = 2.5 * Opening + .0003 * FMath::Min(Reach, 2000.) -
                .012 * FMath::Min(FMath::Abs(FMath::UnwindDegrees(Offset)), FMath::Abs(FMath::UnwindDegrees(Offset - 180.)));
            if (Score > Best) { Best = Score; Direction = Want; }
        }
        return Best > -1.e9;
    }

    void PlanMutualYield(UWorld& World, double Dt)
    {
        for (int32 I = 0; I < Seats.Num(); ++I)
        {
            FSeat& A = Seats[I];
            if (!(MutualYieldMask & (1 << A.Team))) continue;
            auto* Walker = WalkerAt(I);
            const int32 J = Walker ? SeatOf(Walker->RecentPilotDriveBlocker()) : INDEX_NONE;
            const auto* Peer = WalkerAt(J);
            if (J <= I || !Peer || !Walker->IsBotPilot() || !Peer->IsBotPilot() || Seats[J].Team != A.Team ||
                Peer->RecentPilotDriveBlocker() != Walker)
            {
                A.ContactPeer = INDEX_NONE;
                A.ContactSeconds = 0.;
                continue;
            }
            if (A.ContactPeer != J) { A.ContactSeconds = 0.; A.ContactPeer = J; }
            A.ContactSeconds += Dt;
            if (A.ContactSeconds < .55 || Clock < A.RetryYieldAt || Clock < Seats[J].RetryYieldAt) continue;
            A.RetryYieldAt = Seats[J].RetryYieldAt = Clock + .4;
            const auto& Mechs = Sim->GetMechs();
            bool Assigned = false;
            for (int32 K : {J, I})
            {
                const auto& M = Mechs[K];
                const int32 Other = (K == J ? I : J);
                auto* Yielder = WalkerAt(K);
                if (!M.bGrounded || M.bJetsActive || !M.ReactorOnline() || Yielder->IsStartupMovementLocked()) continue;
                FVector Lane;
                if (!FindYieldLane(World, *Yielder, M, *WalkerAt(Other), Lane)) continue;
                auto& Yield = Seats[K];
                Yield.YieldPeer = Other;
                Assigned = true;
                Yield.YieldUntil = Clock + 2.3;
                Yield.NextYieldProbe = Clock + .15;
                Yield.YieldOrigin = Yielder->GetActorLocation();
                Yield.YieldDirection = Lane;
                A.RetryYieldAt = Seats[J].RetryYieldAt = Yield.YieldUntil + .65;
                UE_LOG(LogTemp, Display, TEXT("CanyonPilot mutual yield | t %.4f | seat %d | peer %d | lane %.3f,%.3f"), Clock, K, Other, Lane.X, Lane.Y);
                break;
            }
            if (!Assigned && bLog) UE_LOG(LogTemp, Display, TEXT("CanyonPilot mutual yield no exit | t %.4f | seats %d,%d"), Clock, I, J);
        }
    }

    void ApplyMutualYield(UWorld& World, FSeat& Seat, const ARangeWalker& Walker, const CA::FCanyonMech& M,
                          MechBot::FCommand& Command)
    {
        const auto* Other = WalkerAt(Seat.YieldPeer);
        if (!Other) return;
        const FVector Position = Walker.GetActorLocation();
        bool Active = Clock < Seat.YieldUntil && M.ReactorOnline() && !Walker.IsStartupMovementLocked() &&
            M.bGrounded && !M.bJetsActive && !Command.bJets &&
            FVector::DotProduct(Position - Seat.YieldOrigin, Seat.YieldDirection) < 1050. &&
            FVector::DistSquared2D(Position, Other->GetActorLocation()) < FMath::Square(1550.);
        if (Active && Clock >= Seat.NextYieldProbe)
        {
            FCollisionQueryParams Query(SCENE_QUERY_STAT(CanyonFriendlyYield), false, &Walker);
            double Grade = 0.;
            Active = WalkLane(World, Walker, ToVector(M.Position), Seat.YieldDirection, Query, Grade, true) >= 500.;
            Seat.NextYieldProbe = Clock + .15;
        }
        if (!Active)
        {
            if (bLog) UE_LOG(LogTemp, Display, TEXT("CanyonPilot mutual yield end | t %.4f | seat %d | peer %d | travelled_cm %.1f | separation_cm %.1f"),
                Clock, M.Index, Seat.YieldPeer, FVector::Dist2D(Position, Seat.YieldOrigin),
                FVector::Dist2D(Position, Other->GetActorLocation()));
            Seat.YieldPeer = INDEX_NONE;
            return;
        }
        const double Yaw = Seat.YieldDirection.Rotation().Yaw;
        const bool Reverse = FMath::Abs(FMath::FindDeltaAngleDegrees(M.LegYaw, Yaw)) > 90.;
        const double SteeringError = FMath::FindDeltaAngleDegrees(M.LegYaw, Yaw + (Reverse ? 180. : 0.));
        Command.Steer = static_cast<float>(FMath::Clamp(SteeringError / 20., -1., 1.));
        Command.Drive = static_cast<float>((Reverse ? -.9 : .9) * FMath::Clamp((60. - FMath::Abs(SteeringError)) / 40., 0., 1.));
    }

    // Per frame, before decisions: which seats a bot flies, cold-start locks, real eyes, and the public match clock and survivors.
    void UpdateWingmateInputs(UWorld& World)
    {
        for (int32 I = 0; I < Seats.Num(); ++I)
        {
            const ARangeWalker* Walker = WalkerAt(I);
            CanyonWingmate::FSeatLive Live;
            Live.bBot = Walker && Walker->IsBotPilot();
            Live.bStartupLocked = Walker && Walker->IsStartupMovementLocked();
            Live.bCanUseSensors = Walker && Walker->CanUseSensors();
            Live.bHasEye = Walker != nullptr;
            if (Walker)
            {
                const FVector Eye = Walker->GetSightOrigin();
                Live.Eye = CA::FVec{Eye.X, Eye.Y, Eye.Z};
            }
            Wingmate.SetLive(I, Live);
        }
        const ARangeGameMode* Range = World.GetAuthGameMode<ARangeGameMode>();
        if (const ARangeCanyonBattle* Battle = Range ? Range->GetCanyonBattle() : nullptr)
        {
            WingmatePublic.Elapsed = Battle->ElapsedSeconds();
            WingmatePublic.SecondsLeft = Battle->SecondsLeft();
            WingmatePublic.Alive = {Battle->Survivors(0), Battle->Survivors(1)};
        }
        Wingmate.SetMatch(WingmatePublic);
    }

    // Live terrain for the wingmate: the pilot's own sight traces, a floor trace and the walkers' real muzzles.
    CanyonWingmate::FGeometry WingmateGeometry()
    {
        CanyonWingmate::FGeometry Geometry;
        Geometry.Clear = [this](CA::FVec From, CA::FVec To)
        {
            UWorld* Now = WorldRef.Get();
            return Now && TerrainClear(*Now, ToVector(From), ToVector(To));
        };
        Geometry.Floor = [this](CA::FVec Near, CA::FVec& Floor)
        {
            UWorld* Now = WorldRef.Get();
            if (!Now) return false;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(CanyonWingmateFloor), true);
            Query.AddIgnoredActors(IgnoredWalkers);
            FHitResult Ground;
            const FVector At = ToVector(Near);
            if (!Now->LineTraceSingleByChannel(Ground, At + FVector(0., 0., 1500.), At - FVector(0., 0., 3000.), ECC_Visibility, Query) ||
                Ground.ImpactNormal.Z < .55)
                return false;
            Floor = CA::FVec{Ground.ImpactPoint.X, Ground.ImpactPoint.Y, Ground.ImpactPoint.Z};
            return true;
        };
        Geometry.Muzzle = [this](int Seat, int Mount, CA::FVec& World)
        {
            const ARangeWalker* Walker = WalkerAt(Seat);
            if (!Walker || Mount < 0 || Mount >= Armory::SocketCount || !Walker->GetArsenal().MountedWeapon(Mount)) return false;
            const FVector Muzzle = Walker->GetMuzzleLocation(Mount);
            World = CA::FVec{Muzzle.X, Muzzle.Y, Muzzle.Z};
            return true;
        };
        if (!bVolleyCoordination) return Geometry;
        Geometry.FindRidge = [this, Clear = Geometry.Clear, Floor = Geometry.Floor, Muzzle = Geometry.Muzzle]
            (int Seat, int Target, CanyonWingmate::FRidgeSite& Site)
        {
            CanyonWingmateRidge::FRidgeGeometry Live;
            Live.Clear = Clear;
            const auto& Pilot = Sim->GetMechs()[Seat];
            const auto Threats = Sim->KnownThreats(Pilot);
            const double EyeHeight = WalkerAt(Seat)->GetSightOrigin().Z - Pilot.Position.Z;
            Live.Floor = [&](CA::FVec Near, CA::FVec& Ground)
            {
                if (!Floor(Near, Ground)) return false;
                const CA::FVec Head = Ground + CA::FVec{0., 0., EyeHeight};
                for (int K = 0; K < Threats.Count; ++K)
                    if (Clear(Threats.Eye[K], Head)) return false;
                return true;
            };
            Live.Muzzle = [&](int Mount, CA::FVec& Position) { return Muzzle(Seat, Mount, Position); };
            const auto Ridge = CanyonWingmateRidge::ChooseRidgeSpot(*Sim, Seat, Target,
                CanyonWingmateRidge::FRidgeConfig::Windows(), Live);
            if (!Ridge.bFound) return false;
            Site.Floor = Ridge.Best.Ground; Site.Rise = Ridge.Best.RiseCm;
            return true;
        };
        return Geometry;
    }

    void Drive(float DeltaSeconds)
    {
        UWorld* World = WorldRef.Get();
        if (!World || !Sim) return;
        const double Dt = std::clamp(static_cast<double>(DeltaSeconds), 0., 0.1);
        Clock += Dt;
        Sim->SetLiveClock(Clock);
        SyncFromWalkers();
        if (MutualYieldMask && Clock >= MutualYieldFrom) PlanMutualYield(*World, Dt);

        PerceptionAccum += Dt;
        for (int32 Steps = 0; PerceptionAccum >= PerceptionStep && Steps < 3; ++Steps)
        {
            PerceptionAccum -= PerceptionStep;
            UpdatePerception(*World, PerceptionStep);
        }
        PerceptionAccum = std::min(PerceptionAccum, PerceptionStep);

        if ((Commanders[0].Enabled || Commanders[1].Enabled) && Clock >= NextOrders)
        {
            NextOrders = Clock + CA::FCanyonCommander::IntervalSeconds;
            for (int32 Team = 0; Team < 2; ++Team)
                if (Commanders[Team].Enabled)
                    Sim->TeamOrders[Team] = Commanders[Team].Plan(*Sim, Team);
        }

        if (bWingmate) UpdateWingmateInputs(*World);

        auto& Mechs = Sim->GetMechsMutable();
        DecisionAccum += Dt;
        if (DecisionAccum >= DecisionStep)
        {
            DecisionAccum = std::min(DecisionAccum - DecisionStep, DecisionStep);
            std::array<float, CA::kObsDim> Obs{};
            for (int32 I = 0; I < Seats.Num(); ++I)
            {
                const ARangeWalker* Walker = WalkerAt(I);
                if (!Walker || !Walker->IsBotPilot() || !Mechs[static_cast<std::size_t>(I)].Alive()) continue;
                auto& Seat = Seats[I];
                if (bWingmate && Wingmate.Controls(I))
                {
                    Seat.Act = Seat.Engagement.Decide(*Sim, I, Clock);
                    Wingmate.SetBaseIntent(I, Seat.Engagement.Name, Seat.Act.MoveForward < 0.f, Seat.Engagement.TrackedSeat);
                    Wingmate.Shape(I, Seat.Act);
                }
                else
                {
                    Sim->Observe(I, Obs.data());
                    const EPilot Pilot = DecisionPilots[Seat.Team];
                    const auto& Actor = Pilot == EPilot::Hybrid ? HybridPolicy :
                        Seat.Profile >= 0 && bLearnedLoaded[Seat.Profile] ? LearnedPolicies[Seat.Profile] : Policy;
                    Seat.Act = Pilot == EPilot::TeacherV2 ? CA::FCanyonTeacherV2::Decide(*Sim, I, Clock) :
                        Pilot == EPilot::TeacherV1 ? CA::FCanyonHeuristicTeacher::Decide(*Sim, I, Clock) : Actor.Act(Obs.data(), true);
                    if (IsNeural(Pilot)) Seat.Act = Guidance.Apply(*Sim, I, Clock, Seat.Act);
                    if (Seat.bEstablishedProfile && !Profiles[Seat.Profile].bPairedPeek)
                        GuideSkirmish(Mechs[static_cast<std::size_t>(I)], Seat.Act);
                }
                Seat.bHasAct = true;
                ++Decisions;
            }
        }

        for (int32 I = 0; I < Seats.Num(); ++I)
        {
            ARangeWalker* Walker = WalkerAt(I);
            auto& Seat = Seats[I];
            auto& M = Mechs[static_cast<std::size_t>(I)];
            if (!Walker || !Walker->IsBotPilot() || !M.Alive() || !Seat.bHasAct) continue;
            const bool bRecordMotor = bWingmate && Wingmate.TickDue(I, Clock);
            CA::FCanyonFireTrace FireTrace;
            const int RidgeTarget = bWingmate ? Wingmate.AirborneRidgeTarget(I) : -1;
            MechBot::FCommand Command = Sim->TranslateTacticalAction(M, Seat.Act, Dt,
                (bRecordMotor || (bWingmate && Wingmate.Controls(I))) ? &FireTrace : nullptr, RidgeTarget);
            const MechBot::FCommand BaseCommand = Command;
            // A wingmate maneuver with somewhere to go owns locomotion: no jet assist and no stall recovery while it drives. Aim and
            // trigger stay the command layer's. An in-place trade brakes while the ordinary aiming controls remain available.
            const bool bManeuver = bWingmate && Wingmate.Steer(I, Command, Clock);
            bool bPolicyJets = Command.bJets;
            bool bAssist = false;
            const char* AssistKind = "";
            const bool bRidgePilot = RidgeJump.Enabled[Seat.Team] && RidgeJump.IsCapable(M);
            if (bManeuver)
            {
                if (Seat.bAssisting) StopAssist(Seat);
            }
            else if (bRidgePilot)
            {
                RidgeJump.RefineCommand(*Sim, M, Seat.Act, Command, Dt);
                bAssist = Command.bJets;
                AssistKind = "ridge";
            }
            else if (bPolicyPeek && !bLegacyPeek)
            {
                bAssist = AdaptivePeek(*World, *Walker, Seat, M, Command);
                bPolicyJets = Command.bJets;
                Command.bJets = (!Seat.bDropping && bPolicyJets) || (bAssist && M.HasJumpJets());
                AssistKind = Seat.bSearchPeek ? "search" : "peek";
            }
            else
            {
                if (!Seat.bAssisting && !bPolicyJets)
                {
                    if (WantsCoveredShot(*World, Seat, M)) StartAssist(Seat, M, false);
                    else if (WantsSearchPeek(*World, Seat, M))
                    {
                        StartAssist(Seat, M, true);
                        ++Seat.Stats.SearchPeeks;
                    }
                }
                bAssist = HoldAssist(Seat, M);
                Command.bJets = bPolicyJets || (bAssist && M.HasJumpJets());
                AssistKind = Seat.bSearchPeek ? "search" : "poptart";
            }
            const float PreRecoveryDrive = Command.Drive, PreRecoverySteer = Command.Steer;
            if (bRecoverMobility && !bManeuver) RecoverMobility(*World, *Walker, Seat, M, Command, Dt);
            const bool bRecovery = Command.Drive != PreRecoveryDrive || Command.Steer != PreRecoverySteer;
            if (Seat.YieldPeer != INDEX_NONE) ApplyMutualYield(*World, Seat, *Walker, M, Command);
            const bool bYield = Seat.YieldPeer != INDEX_NONE; // still set after the call only while the yield steered this frame
            if (bWingmate && bVolleyCoordination) Wingmate.CoordinateVolley(I, Command, FireTrace, Clock);
            AcquireContact(Seat, *Walker, M);
            Walker->ApplyBotCommand(Command);
            if (bWingmate) Wingmate.NoteGunner(I, FireTrace, Command, Clock);
            if (bRecordMotor)
            {
                CanyonWingmate::FMotorFrame Frame;
                Frame.Fire = &FireTrace;
                Frame.Base = BaseCommand;
                Frame.Final = Command;
                Frame.bAssist = bAssist;
                Frame.AssistKind = AssistKind;
                Frame.bRecovery = bRecovery;
                Frame.bYield = bYield;
                Frame.bManeuver = bManeuver;
                Frame.Throttle = Walker->GetThrottle();
                const MechBot::FSelf After = Walker->GetBotInstruments();
                Frame.SpeedCmPerSec = After.Speed;
                Frame.LegYaw = After.LegYaw;
                Frame.Position = After.Position;
                Frame.bGrounded = Walker->GetSystems().bGrounded;
                Frame.bJetsActive = Walker->GetSystems().bJets;
                Frame.bStartupLocked = Walker->IsStartupMovementLocked();
                Frame.bReactorOnline = M.ReactorOnline();
                Wingmate.NoteMotor(I, Frame, Clock);
            }

            const bool bBurning = Walker->GetSystems().bJets;
            if (bBurning && !Seat.bWasBurning)
            {
                Seat.bBurnAssisted = bAssist && !bPolicyJets;
                ++(Seat.bBurnAssisted ? Seat.Stats.AssistBurns : Seat.Stats.PolicyBurns);
                if (bLog || bPoptart)
                    UE_LOG(LogTemp, Display, TEXT("CanyonPilot jets | t %.2f | seat %d | %s"), Clock, I,
                        !Seat.bBurnAssisted ? TEXT("policy") : bRidgePilot ? TEXT("assist ridge survey") : Seat.bSearchPeek ? TEXT("assist search peek") : TEXT("assist covered shot"));
            }
            if (!bBurning) Seat.bBurnAssisted = false;
            Seat.bWasBurning = bBurning;
        }

        if (bWingmate)
        {
            WingmateActs.assign(static_cast<std::size_t>(Seats.Num()), nullptr);
            for (int32 I = 0; I < Seats.Num(); ++I)
                if (Seats[I].bHasAct) WingmateActs[static_cast<std::size_t>(I)] = &Seats[I].Act;
            Wingmate.Update(Clock, WingmateActs);
        }

        if (bLog && Clock >= NextLog)
        {
            NextLog = Clock + 1.;
            for (int32 I = 0; I < Seats.Num(); ++I)
            {
                const ARangeWalker* Walker = WalkerAt(I);
                const auto& M = Mechs[static_cast<std::size_t>(I)];
                if (!Walker || !Walker->IsBotPilot() || !M.Alive()) continue;
                int32 Seen = 0, Spotted = 0;
                for (int32 J = 0; J < Seats.Num(); ++J)
                {
                    Seen += M.EnemySeenDirect[static_cast<std::size_t>(J)];
                    Spotted += M.EnemySpottedByAlly[static_cast<std::size_t>(J)];
                }
                const auto& A = Seats[I].Act;
                const int32 Selected = SeatOf(Walker->GetSelectedContact());
                const int32 Nav = M.NavigationContact;
                const TCHAR* Cue = TEXT("none");
                double Age = -1.;
                if (Nav >= 0 && M.LastEnemySeenTime[Nav] > -50.)
                {
                    Age = Clock - M.LastEnemySeenTime[Nav];
                    Cue = M.EnemySeenDirect[Nav] ? TEXT("visual") : M.SensorContact[Nav] ? TEXT("radar") :
                        M.EnemySpottedByAlly[Nav] ? TEXT("allied spot") : M.LastTrackFromCallout[Nav] ? TEXT("callout") : TEXT("memory");
                }
                UE_LOG(LogTemp, Display, TEXT("CanyonPilot | t %.1f | seat %d | move %+.2f strafe %+.2f twist %+.2f jet %+.2f | target %d aim %d fire %d | ")
                    TEXT("intent %d selected %d | sees %d spots %d | heat %.0f%% fuel %.0f%% | jets policy %d assist %d peeks %d | search %s | selected sight %d | nav %d | cue %s age %.2f"),
                    bWingmate && WingmatePublic.Elapsed >= 0. ? WingmatePublic.Elapsed : Clock, I, A.MoveForward, A.MoveStrafe, A.TorsoTwist, A.JumpJet, A.TargetChoice, A.AimChoice, A.FireChoice,
                    M.SelectedEnemyIdx, Selected, Seen, Spotted, 100.f * Walker->GetHeatFraction(),
                    100. * M.JetFuel, Seats[I].Stats.PolicyBurns, Seats[I].Stats.AssistBurns, Seats[I].Stats.SearchPeeks,
                    M.bSearching ? (M.bAreaSearch ? TEXT("waypoint") : TEXT("angle")) : TEXT("off"),
                    int32(Selected >= 0 && M.EnemySeenDirect[Selected]), Nav, Cue, Age);
            }
        }
    }
};

FCanyonLivePilots::FCanyonLivePilots() = default;
FCanyonLivePilots::~FCanyonLivePilots() = default;

bool FCanyonLivePilots::IsReady() const
{
    return Impl.IsValid() && Impl->Sim != nullptr;
}

int32 FCanyonLivePilots::GetDecisionCount() const
{
    return Impl.IsValid() ? Impl->Decisions : 0;
}

FCanyonLivePilots::FJetStats FCanyonLivePilots::GetJetStats(int32 Seat) const
{
    return Impl.IsValid() && Impl->Seats.IsValidIndex(Seat) ? Impl->Seats[Seat].Stats : FJetStats{};
}

bool FCanyonLivePilots::IsJetAssisted(const ARangeWalker* Walker) const
{
    if (!IsReady() || !Walker) return false;
    const int32 Seat = Impl->SeatOf(Walker);
    return Seat != INDEX_NONE && Impl->Seats[Seat].bBurnAssisted && Walker->GetSystems().bJets;
}

void FCanyonLivePilots::Tick(float DeltaSeconds)
{
    if (IsReady()) Impl->Drive(DeltaSeconds);
}

void FCanyonLivePilots::NoteEnemyDamage(const ARangeWalker& Shooter, float Amount)
{
    if (!IsReady() || !Impl->bWingmate) return;
    const int32 Seat = Impl->SeatOf(&Shooter);
    if (Seat != INDEX_NONE) Impl->Wingmate.NoteEnemyDamage(Seat, Amount);
}

void FCanyonLivePilots::FinishWingmateTrace(int32 WinningTeam, const TCHAR* Reason, double MatchElapsed)
{
    if (!IsReady() || !Impl->bWingmate || !Impl->Wingmate.IsRecording()) return;
    Impl->SyncFromWalkers(); // the final damage and positions, since the battle stops ticking the pilots once it finishes
    const FString Why = Reason ? FString(Reason) : FString(TEXT("finish"));
    Impl->WingmatePublic.Elapsed = MatchElapsed;
    Impl->Wingmate.SetMatch(Impl->WingmatePublic);
    Impl->Wingmate.Finish(Impl->Clock, WinningTeam, TCHAR_TO_UTF8(*Why));
}

bool FCanyonLivePilots::IsWingmateRecording() const
{
    return IsReady() && Impl->bWingmate && Impl->Wingmate.IsRecording();
}

bool FCanyonLivePilots::Initialize(UWorld* World, const TArray<ARangeWalker*>& Walkers, const TArray<int32>& BuildIndices,
                                 std::vector<CA::FCuratedBuild>&& MatchRoster, int32 TeamSize, int32 Seed, double MatchSeconds, const FString& Options)
{
    Impl.Reset();
    Error.Reset();
    auto Fail = [this](const FString& Why)
    {
        Error = Why;
        Impl.Reset();
        UE_LOG(LogTemp, Error, TEXT("CanyonPilot cannot start: %s"), *Why);
        return false;
    };

    if (!World) return Fail(TEXT("no world"));
    if (TeamSize < 1 || TeamSize > CA::kMaxTeamSize) return Fail(FString::Printf(TEXT("team size %d outside 1..%d"), TeamSize, CA::kMaxTeamSize));
    if (Walkers.Num() != 2 * TeamSize || BuildIndices.Num() != Walkers.Num())
        return Fail(FString::Printf(TEXT("%d walkers and %d builds for team size %d"), Walkers.Num(), BuildIndices.Num(), TeamSize));
    TUniquePtr<FImpl> Staged = MakeUnique<FImpl>();
    Staged->Roster = std::move(MatchRoster);
    const auto& Roster = Staged->Roster;
    for (int32 I = 0; I < Walkers.Num(); ++I)
    {
        if (!IsValid(Walkers[I])) return Fail(FString::Printf(TEXT("seat %d has no walker"), I));
        if (BuildIndices[I] < 0 || BuildIndices[I] >= static_cast<int32>(Roster.size()))
            return Fail(FString::Printf(TEXT("seat %d build index %d outside the %d-build roster"), I, BuildIndices[I], static_cast<int32>(Roster.size())));
        // The command layer reads the roster fit (mount regions, jets, roles) next to the walker's live arsenal; they must be one fit.
        const auto& Expected = Roster[static_cast<std::size_t>(BuildIndices[I])].Loadout;
        const auto& Fitted = Walkers[I]->GetArsenal().GetLoadout();
        bool bSame = SameText(Expected.Chassis().Id, Fitted.Chassis().Id);
        for (int32 Mount = 0; bSame && Mount < Armory::SocketCount; ++Mount) bSame = SameText(Expected.ItemIdAt(Mount), Fitted.ItemIdAt(Mount));
        if (!bSame)
            return Fail(FString::Printf(TEXT("seat %d walker fit differs from roster build %d (%s)"), I, BuildIndices[I],
                UTF8_TO_TCHAR(Roster[static_cast<std::size_t>(BuildIndices[I])].Name)));
    }

    // Inputs: fixed names under Content/CanyonAI (staged loose). Each file is checked for presence and its format magic first, so a
    // missing or foreign file fails here with a message instead of inside a native loader.
    const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("CanyonAI"));
    auto Probe = [&](const TCHAR* Name, const char* Magic, int64 MinBytes, FString& OutPath, FString& Why)
    {
        OutPath = Directory / Name;
        const int64 Bytes = IFileManager::Get().FileSize(*OutPath);
        if (Bytes < 0) { Why = FString::Printf(TEXT("missing %s"), *OutPath); return false; }
        if (Bytes < MinBytes) { Why = FString::Printf(TEXT("%s is %lld bytes"), *OutPath, Bytes); return false; }
        TArray<uint8> Head;
        const int32 MagicLen = static_cast<int32>(std::strlen(Magic));
        if (!FFileHelper::LoadFileToArray(Head, *OutPath) || Head.Num() < MagicLen || std::memcmp(Head.GetData(), Magic, MagicLen) != 0)
        {
            Why = FString::Printf(TEXT("%s is not a %s file"), *OutPath, UTF8_TO_TCHAR(Magic));
            return false;
        }
        return true;
    };
    FString PilotPath, MapPath, GeometryPath, Why;
    if (!Probe(TEXT("pilot.bin"), "2017", 64, PilotPath, Why) || !Probe(TEXT("canyon_tactical_map.bin"), "CNYN2017", 64, MapPath, Why) ||
        !Probe(TEXT("canyon_geometry.bin"), "CNYGEO01", 16, GeometryPath, Why))
        return Fail(Why);

    FString PrivateWeights;
    if (FParse::Value(FCommandLine::Get(), TEXT("CanyonNetworkWeights="), PrivateWeights))
    {
        PilotPath = FPaths::IsRelative(PrivateWeights) ? FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / PrivateWeights) : PrivateWeights;
        UE_LOG(LogTemp, Display, TEXT("CanyonPilot network weights | %s"), *PilotPath);
    }
    if (!Staged->Policy.LoadBinary(TCHAR_TO_UTF8(*PilotPath))) return Fail(FString::Printf(TEXT("rejected weights %s"), *PilotPath));
    if (Staged->Policy.ActorL1.InDim != CA::kObsDim || Staged->Policy.ActorHead.OutDim != CA::kActorOutDim)
        return Fail(FString::Printf(TEXT("weights %s are %dx%d, not the %d-input actor"), *PilotPath, Staged->Policy.ActorL1.InDim,
            Staged->Policy.ActorHead.OutDim, CA::kObsDim));
    if (!Staged->Map.LoadFromBinary(TCHAR_TO_UTF8(*MapPath)) || !Staged->Map.IsLoadedFrom2017Survey())
        return Fail(FString::Printf(TEXT("rejected tactical map %s"), *MapPath));
    try
    {
        Staged->Map.Geometry = CA::FCanyonGeometryDB::Load(TCHAR_TO_UTF8(*GeometryPath));
    }
    catch (const std::exception& Problem)
    {
        return Fail(FString::Printf(TEXT("rejected geometry %s: %s"), *GeometryPath, UTF8_TO_TCHAR(Problem.what())));
    }
    if (!Staged->Map.Geometry || Staged->Map.Geometry->Size() == 0)
        return Fail(FString::Printf(TEXT("rejected geometry %s: no chassis models"), *GeometryPath));

    // The mirror: one gym mech per seat with the roster build (geometry body, drive and aim axes), then every perception and controller
    // field cleared, since ResetMatch sensed the gym's own sampled spawns.
    Staged->Sim = std::make_unique<CA::FCanyonArenaSim>(&Staged->Map, static_cast<uint64_t>(static_cast<uint32>(Seed)), Roster);
    std::vector<int> Indices(BuildIndices.GetData(), BuildIndices.GetData() + BuildIndices.Num());
    Staged->Sim->ResetMatch(TeamSize, true, &Indices);
    Staged->Sim->SetMatchSeconds(MatchSeconds);
    if (TeamSize == 1) Staged->Sim->TeamComms.fill(CA::ECanyonComms::Off);
    auto& Mechs = Staged->Sim->GetMechsMutable();
    if (static_cast<int32>(Mechs.size()) != Walkers.Num()) return Fail(TEXT("gym mirror did not seat every walker"));

    Staged->WorldRef = World;
    Staged->Sim->LiveTerrainSight = [Live = Staged.Get()](CA::FVec From, CA::FVec To)
    {
        UWorld* Now = Live->WorldRef.Get();
        return Now && Live->TerrainClear(*Now, ToVector(From), ToVector(To));
    };
    const auto FriendlyProjection = [Live = Staged.Get()](int Viewer, int Ally, bool bMarker)
    {
        const auto* Eyes = Live->WalkerAt(Viewer);
        const auto* Wing = Live->WalkerAt(Ally);
        if (!Eyes || !Wing || !Eyes->CanUseSensors() || Wing->GetDamageModel().IsMechDestroyed() || (!Eyes->GetSystems().bFriendlyIcons && !Eyes->GetSystems().bTargetOverlay)) return false;
        const FVector Offset = Wing->GetActorLocation() - Eyes->GetSightOrigin();
        const FRotator Rot = Eyes->GetSightDirection().Rotation();
        const CA::FCanyonCockpitView View(Rot.Yaw, Rot.Pitch, Eyes->IsBotPilot() ? 60. : Eyes->GetCockpitVerticalFov(), Eyes->GetZoom());
        return View.ShowsFriendlyCard({Offset.X, Offset.Y, Offset.Z}, Wing->ActualHalfHeight(), bMarker || Eyes->GetSystems().bTargetOverlay);
    };
    Staged->Sim->LiveFriendlyHudMarker = [FriendlyProjection](int Viewer, int Ally) { return FriendlyProjection(Viewer, Ally, true); };
    Staged->Sim->LiveFriendlyHudCard = [FriendlyProjection](int Viewer, int Ally) { return FriendlyProjection(Viewer, Ally, false); };
    Staged->Sim->LiveDirectFireLane = [Live = Staged.Get()](int Shooter, int Mount, int Target)
    {
        UWorld* Now = Live->WorldRef.Get();
        const ARangeWalker* Walker = Live->WalkerAt(Shooter);
        const ARangeWalker* Enemy = Live->WalkerAt(Target);
        if (!Now || !Walker || !Enemy) return false;
        const FVector From = Walker->GetMuzzleLocation(Mount);
        return Live->TerrainClear(*Now, From, Enemy->GetRegionCenter(ERegion::Hull)) ||
            Live->TerrainClear(*Now, From, Enemy->GetRegionCenter(ERegion::Cockpit));
    };
    Staged->bVolleyCoordination = !FParse::Param(FCommandLine::Get(), TEXT("CanyonWingmateSeparateGuns"));
    const bool bCanyonMatchAI = UGameplayStatics::HasOption(Options, TEXT("CanyonMatchAI"));
    Staged->Jitter.Initialize(Seed);
    Staged->bLog = FParse::Param(FCommandLine::Get(), TEXT("CanyonPilotLog"));
    {
        // -CanyonPilot=network|hybrid|v1|v2 picks who flies the bot seats. -CanyonTactics=1|2 picks the command layer; the v2 scripted pilot
        // is written for the v2 motor tactics, so it defaults to them. -CanyonDoctrine=FILE and -CanyonDoctrineSet=key=value,...
        // adjust that doctrine (CanyonDoctrine.h). All seats use the same Elite gunnery as training.
        FString PilotName = TEXT("network");
        FParse::Value(FCommandLine::Get(), TEXT("CanyonPilot="), PilotName);
        FImpl::EPilot DefaultPilot;
        if (!FImpl::ParsePilot(PilotName, DefaultPilot))
            return Fail(FString::Printf(TEXT("-CanyonPilot=%s expects network, hybrid, v1 or v2"), *PilotName));
        Staged->DecisionPilots.fill(DefaultPilot);
        for (int32 Team = 0; Team < 2; ++Team)
        {
            const TCHAR* Option = Team == 0 ? TEXT("CanyonPilotTeam0=") : TEXT("CanyonPilotTeam1=");
            FString Name;
            if (!FParse::Value(FCommandLine::Get(), Option, Name)) continue;
            if (!FImpl::ParsePilot(Name, Staged->DecisionPilots[Team]))
                return Fail(FString::Printf(TEXT("Unknown Canyon pilot %s for team %d"), *Name, Team));
            UE_LOG(LogTemp, Display, TEXT("CanyonPilot decision source | team %d | %s"), Team, *Name.ToLower());
        }
        FString Guidance;
        if (FParse::Value(FCommandLine::Get(), TEXT("CanyonGuidance="), Guidance) &&
            (!Staged->Guidance.Parse(TCHAR_TO_UTF8(*Guidance)) || (Staged->Guidance.Heads && std::none_of(Staged->DecisionPilots.begin(), Staged->DecisionPilots.end(),
                FImpl::IsNeural))))
            return Fail(FString::Printf(TEXT("Invalid network -CanyonGuidance=%s"), *Guidance));
        if (Staged->Guidance.Heads)
            UE_LOG(LogTemp, Display, TEXT("CanyonPilot network uses scripted %s choices; actor retains jump jets"), *Guidance);
        if (std::find(Staged->DecisionPilots.begin(), Staged->DecisionPilots.end(), FImpl::EPilot::Hybrid) != Staged->DecisionPilots.end())
        {
            FString HybridPath;
            if (!Probe(TEXT("pilot-hybrid.bin"), "2017", 64, HybridPath, Why)) return Fail(Why);
            if (!Staged->HybridPolicy.LoadBinary(TCHAR_TO_UTF8(*HybridPath)) ||
                Staged->HybridPolicy.ActorL1.InDim != CA::kObsDim || Staged->HybridPolicy.ActorHead.OutDim != CA::kActorOutDim)
                return Fail(FString::Printf(TEXT("rejected hybrid weights %s"), *HybridPath));
            UE_LOG(LogTemp, Display, TEXT("CanyonPilot hybrid weights | %s"), *HybridPath);
        }
        int32 TacticsVersion = FImpl::DefaultTactics(DefaultPilot);
        const bool bExplicitTactics = FParse::Value(FCommandLine::Get(), TEXT("CanyonTactics="), TacticsVersion);
        if (TacticsVersion != 1 && TacticsVersion != 2) return Fail(FString::Printf(TEXT("-CanyonTactics=%d is not 1 or 2"), TacticsVersion));
        std::string Problem;
        FString DoctrineFile, DoctrineSet;
        if (FParse::Value(FCommandLine::Get(), TEXT("CanyonDoctrine="), DoctrineFile) && FPaths::IsRelative(DoctrineFile))
            DoctrineFile = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / DoctrineFile);
        FParse::Value(FCommandLine::Get(), TEXT("CanyonDoctrineSet="), DoctrineSet, false);
        for (int32 Team = 0; Team < 2; ++Team)
        {
            const auto Pilot = Staged->DecisionPilots[Team];
            Staged->Sim->TacticsV2[Team] = (bExplicitTactics ? TacticsVersion : FImpl::DefaultTactics(Pilot)) == 2;
            auto& Side = Staged->Sim->Doctrine[Team];
            if (FImpl::IsNeural(Pilot)) Side.bMotorJink = false;
            if (Pilot == FImpl::EPilot::Hybrid) Side.LaneRadiusCm = 500.;
            if (!DoctrineFile.IsEmpty() && !Side.Load(TCHAR_TO_UTF8(*DoctrineFile), &Problem))
                return Fail(FString(UTF8_TO_TCHAR(Problem.c_str())));
            if (!DoctrineSet.IsEmpty() && !Side.Apply(TCHAR_TO_UTF8(*DoctrineSet), &Problem))
                return Fail(FString(UTF8_TO_TCHAR(Problem.c_str())));
            const TCHAR* Option = Team == 0 ? TEXT("CanyonDoctrineTeam0=") : TEXT("CanyonDoctrineTeam1=");
            FString Path;
            if (!FParse::Value(FCommandLine::Get(), Option, Path)) continue;
            if (FPaths::IsRelative(Path)) Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Path);
            if (!Side.Load(TCHAR_TO_UTF8(*Path), &Problem)) return Fail(FString(UTF8_TO_TCHAR(Problem.c_str())));
            UE_LOG(LogTemp, Display, TEXT("CanyonPilot team doctrine | team %d | arc %d | settle %d | window %.2f | tempo %d | routes %d | file %s"),
                Team, int32(Side.bFiringArc), int32(Side.bSettleTurn), Side.SettleSeconds, int32(Side.bTeamTempo), int32(Side.bTeamRoutes), *Path);
        }
        Staged->RidgeJump.Enabled = {Staged->Sim->Doctrine[0].bRidgeJump, Staged->Sim->Doctrine[1].bRidgeJump};
        // Native vertical motion is integrated by ARangeWalker::UpdateJumpJets.
        Staged->RidgeJump.Config.GravityCmPerSec2 = 3630.;
        Staged->RidgeJump.Config.ThrustAccelCmPerSec2 = 1350.;
        Staged->RidgeJump.Config.MaxClimbCmPerSec = 950.;
        if (Staged->RidgeJump.Enabled[0] || Staged->RidgeJump.Enabled[1])
            UE_LOG(LogTemp, Display, TEXT("CanyonPilot precision ridge jumps | team 0 %d | team 1 %d"),
                int32(Staged->RidgeJump.Enabled[0]), int32(Staged->RidgeJump.Enabled[1]));
        const auto& Skill = Mechs.front().Skill;
        UE_LOG(LogTemp, Display, TEXT("CanyonPilot control | pilot %s | tactics v%d | skill Elite (reaction %.2f s, aim wander %.3f deg) | perception cockpit and HUD"),
            *PilotName.ToLower(), TacticsVersion, Skill.ReactionTime, Skill.AimNoiseDeg);
    }
    FString ProfilesMode;
    if (FParse::Value(FCommandLine::Get(), TEXT("CanyonPilotProfiles="), ProfilesMode))
    {
        if (ProfilesMode.Equals(TEXT("generalist"), ESearchCase::IgnoreCase))
            Staged->ProfileMode = FImpl::EProfileMode::Generalist;
        else if (ProfilesMode.Equals(TEXT("learned"), ESearchCase::IgnoreCase))
            Staged->ProfileMode = FImpl::EProfileMode::Learned;
        else if (!ProfilesMode.Equals(TEXT("established"), ESearchCase::IgnoreCase))
            return Fail(TEXT("-CanyonPilotProfiles expects generalist, established or learned"));
    }
    int32 PoptartFlag = (bCanyonMatchAI || TeamSize <= 2) ? 1 : 0;
    const bool bExplicitAssist = FParse::Value(FCommandLine::Get(), TEXT("CanyonPoptartAssist="), PoptartFlag);
    Staged->bPolicyPeek = !bExplicitAssist || PoptartFlag != 0;
    Staged->bPoptart = PoptartFlag != 0;
    Staged->bLegacyPeek = FParse::Param(FCommandLine::Get(), TEXT("CanyonLegacyPeek"));
    if (FParse::Value(FCommandLine::Get(), TEXT("CanyonMutualYieldMask="), Staged->MutualYieldMask) &&
        (Staged->MutualYieldMask < 0 || Staged->MutualYieldMask > 3)) return Fail(TEXT("CanyonMutualYieldMask must be 0..3"));
    FParse::Value(FCommandLine::Get(), TEXT("CanyonMutualYieldFrom="), Staged->MutualYieldFrom);
    int32 RecoveryFlag = 1;
    FParse::Value(FCommandLine::Get(), TEXT("CanyonPilotRecovery="), RecoveryFlag);
    Staged->bRecoverMobility = RecoveryFlag != 0;
    Staged->bRecoverRock = FParse::Param(FCommandLine::Get(), TEXT("CanyonRockRecovery"));
    FString GlobalOrders = TEXT("off");
    FParse::Value(FCommandLine::Get(), TEXT("CanyonCommander="), GlobalOrders, false);
    for (int32 Team = 0; Team < 2; ++Team)
    {
        FString Orders = GlobalOrders;
        const TCHAR* Option = Team == 0 ? TEXT("CanyonCommanderTeam0=") : TEXT("CanyonCommanderTeam1=");
        FParse::Value(FCommandLine::Get(), Option, Orders, false);
        if (!Staged->Commanders[Team].Parse(TCHAR_TO_UTF8(*Orders)))
            return Fail(FString::Printf(TEXT("invalid commander settings %s"), *Orders));
        if (Staged->Commanders[Team].Enabled)
            UE_LOG(LogTemp, Display, TEXT("CanyonPilot commander | team %d | %s"), Team, *Orders);
    }

    // The hangar match uses the wingmate on both sides. For explicit 2v2 drills, CanyonWingmateTeam=0|1|both: the wingmate flies that team's bot seats and every bot seat is
    // recorded. CanyonWingmateRecord: record every bot seat, control none. Both come from the travel options or the command line, which
    // wins when both name a team.
    const bool bVictorRidgeChoice = bCanyonMatchAI || UGameplayStatics::HasOption(Options, TEXT("CanyonVictorRidgeChoice"));
    std::array<bool, 2> WingmateTeams{false, false};
    bool bWingmateRecord = false, bWingmateAsked = false;
    FString WingmateSource;
    {
        FString TeamText;
        bool bTeamGiven = false, bFromOptions = false, bFromCli = false;
        if (UGameplayStatics::HasOption(Options, TEXT("CanyonWingmateTeam")))
        {
            TeamText = UGameplayStatics::ParseOption(Options, TEXT("CanyonWingmateTeam"));
            bTeamGiven = bFromOptions = true;
        }
        FString CliTeam;
        if (FParse::Value(FCommandLine::Get(), TEXT("-CanyonWingmateTeam="), CliTeam))
        {
            TeamText = CliTeam;
            bTeamGiven = bFromCli = true;
        }
        if (UGameplayStatics::HasOption(Options, TEXT("CanyonWingmateRecord")))
        {
            const FString Value = UGameplayStatics::ParseOption(Options, TEXT("CanyonWingmateRecord"));
            bWingmateRecord = Value.IsEmpty() || Value != TEXT("0");
            bFromOptions = true;
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("CanyonWingmateRecord")))
        {
            bWingmateRecord = true;
            bFromCli = true;
        }
        if (bTeamGiven)
        {
            if (TeamText == TEXT("0")) WingmateTeams[0] = true;
            else if (TeamText == TEXT("1")) WingmateTeams[1] = true;
            else if (TeamText.Equals(TEXT("both"), ESearchCase::IgnoreCase)) WingmateTeams = {true, true};
            else if (!TeamText.Equals(TEXT("none"), ESearchCase::IgnoreCase) && !TeamText.Equals(TEXT("off"), ESearchCase::IgnoreCase))
                return Fail(FString::Printf(TEXT("CanyonWingmateTeam=%s expects 0, 1 or both"), *TeamText));
        }
        if (bVictorRidgeChoice)
        {
            WingmateTeams = {true, true};
            bWingmateRecord = true;
            bFromOptions = true;
        }
        bWingmateAsked = WingmateTeams[0] || WingmateTeams[1] || bWingmateRecord;
        WingmateSource = bFromCli && bFromOptions ? TEXT("cli+options") : bFromCli ? TEXT("cli") : TEXT("options");
        if (bWingmateAsked && !bCanyonMatchAI && TeamSize != 2)
        {
            UE_LOG(LogTemp, Warning, TEXT("CanyonWingmate drill off | 2v2 only | this match is %dv%d"), TeamSize, TeamSize);
            bWingmateAsked = false;
            WingmateTeams = {false, false};
        }
        for (int32 Team = 0; Team < 2; ++Team)
            if (WingmateTeams[Team] && Staged->Commanders[Team].Enabled)
                return Fail(FString::Printf(TEXT("CanyonWingmateTeam includes team %d, which also has a commander; choose one"), Team));
    }

    std::array<CA::FVec, 2> DropSum{}, FacingSum{};
    std::array<int32, 2> DropCount{};
    int32 OffMap = 0;
    for (int32 I = 0; I < Walkers.Num(); ++I)
    {
        ARangeWalker* Walker = Walkers[I];
        FImpl::FSeat Seat;
        Seat.Walker = Walker;
        Seat.Team = I / TeamSize;
        if (Staged->MutualYieldMask & (1 << Seat.Team)) Walker->ObservePilotDriveBlocks();
        Seat.Build = BuildIndices[I];
        const auto& Build = Roster[static_cast<std::size_t>(Seat.Build)];
        if (Staged->DecisionPilots[Seat.Team] == FImpl::EPilot::Network && Staged->ProfileMode != FImpl::EProfileMode::Generalist)
        {
            for (int32 P = 0; P < UE_ARRAY_COUNT(FImpl::Profiles); ++P)
            {
                const auto& Profile = FImpl::Profiles[P];
                if (FCStringAnsi::Strcmp(Build.Name, Profile.Fit) != 0) continue;
                Seat.Profile = P;
                if (Staged->ProfileMode == FImpl::EProfileMode::Learned && !Staged->bLearnedLoaded[P])
                {
                    const FString Path = FPaths::ConvertRelativePathToFull(
                        FPaths::ProjectContentDir() / TEXT("CanyonAI") / TEXT("Specialists") / Profile.Checkpoint);
                    if (FPaths::FileExists(Path))
                    {
                        if (!Staged->LearnedPolicies[P].LoadBinary(TCHAR_TO_UTF8(*Path)))
                            return Fail(FString::Printf(TEXT("cannot read learned pilot %s"), *Path));
                        Staged->bLearnedLoaded[P] = true;
                    }
                }
                Seat.bEstablishedProfile = !Staged->bLearnedLoaded[P];
                UE_LOG(LogTemp, Display, TEXT("CanyonPilot profile | seat %d | %s | %s"),
                    I, UTF8_TO_TCHAR(Build.Name), Seat.bEstablishedProfile ? TEXT("established") : TEXT("learned"));
                break;
            }
        }
        Seat.bJumpJets = Build.Loadout.JumpJetCount() > 0;
        bool bPrecision = false;
        for (int32 Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto Weapon = Walker->GetArsenal().MountedWeapon(Mount);
            if (!Weapon || !IsPrecisionWeapon(*Weapon)) continue;
            bPrecision = true;
            Seat.GaussCharge = std::max(Seat.GaussCharge, static_cast<double>(TimberWolf::WeaponDefinition(*Weapon).Projectile.Charge));
        }
        Seat.bPoptartCapable = Seat.bJumpJets && bPrecision;
        Seat.NextPeek = 4. + 0.8 * I + Staged->Jitter.FRandRange(0.f, 2.f);
        Staged->Seats.Add(Seat);
        Staged->IgnoredWalkers.Add(Walker);

        auto& M = Mechs[static_cast<std::size_t>(I)];
        const MechBot::FSelf Instruments = Walker->GetBotInstruments();
        M.Position = Instruments.Position;
        M.Scans = {};
        M.DelayedEnemyPos = {};
        M.DelayedEnemyVel = {};
        M.TrackFromMap = {};
        M.ResetDirectSight();
        M.EnemySpottedByAlly = {};
        M.LastEnemySeenTime.fill(-100.);
        M.SensorContact = {};
        M.LastTrackFromCallout = {};
        M.SharedSelection = -1;
        M.SelectedEnemyIdx = -1;
        M.LockedEnemyIdx = -1;
        M.MissileLockFraction = 0.;
        M.NextCalloutTime = 0.;
        M.ReceivedCoverCalls = {};
        M.FriendlyFixes = {};
        M.NextPositionCall = CA::FCanyonArenaSim::FriendlyCheckInSec;
        M.LastPerceptionSample = -10.;
        M.Route.clear();
        M.RouteNext = 0;
        M.RoutePlannedAt = -1.e9;
        M.ProgressAnchor = Instruments.Position;
        M.ProgressSince = 0.;
        M.IntentVictim = -1;

        DropSum[static_cast<std::size_t>(Seat.Team)] = DropSum[static_cast<std::size_t>(Seat.Team)] + Instruments.Position;
        FacingSum[static_cast<std::size_t>(Seat.Team)] = FacingSum[static_cast<std::size_t>(Seat.Team)] + CA::Direction(Instruments.LegYaw, 0.);
        ++DropCount[static_cast<std::size_t>(Seat.Team)];
        const double Floor = Staged->Map.FloorHeightCm(Instruments.Position.X, Instruments.Position.Y);
        if (std::abs(Floor - Instruments.Position.Z) > 3000.) ++OffMap;
        UE_LOG(LogTemp, Display, TEXT("CanyonPilot seat %d | team %d | %s | %s | jets %d poptart %d | map floor %+.0f cm"), I, Seat.Team,
            Walker->IsBotPilot() ? TEXT("bot") : TEXT("observed"), UTF8_TO_TCHAR(Build.Name), int32(Seat.bJumpJets),
            int32(Seat.bPoptartCapable), Instruments.Position.Z - Floor);
    }
    Staged->Sim->RememberFriendlySpawns();
    if (2 * OffMap > Walkers.Num())
        return Fail(FString::Printf(TEXT("%d of %d walkers stand more than 30 m off the tactical map floor: the map does not match this level"),
            OffMap, Walkers.Num()));
    for (std::size_t Team = 0; Team < 2; ++Team)
    {
        Staged->OwnDrop[Team] = DropSum[Team] * (1. / std::max(1, DropCount[Team]));
        const double Length = CA::Length2D(FacingSum[Team]);
        Staged->OwnFacing[Team] = Length > 1.e-3 ? CA::FVec{FacingSum[Team].X / Length, FacingSum[Team].Y / Length, 0.} : CA::FVec{1., 0., 0.};
    }

    if (bWingmateAsked)
    {
        CanyonWingmate::FHeaderInfo Info;
        Info.Seed = Seed;
        Info.TeamSize = TeamSize;
        Info.MatchSeconds = MatchSeconds;
        Info.Source = TCHAR_TO_UTF8(*WingmateSource);
        for (int32 Team = 0; Team < 2; ++Team)
        {
            Info.Pilots[Team] = FImpl::PilotName(Staged->DecisionPilots[Team]);
            Info.Tactics[Team] = Staged->Sim->TacticsV2[Team] ? 2 : 1;
        }
        std::vector<CanyonWingmate::FSeatLive> SeatsLive(static_cast<std::size_t>(Walkers.Num()));
        for (int32 I = 0; I < Walkers.Num(); ++I)
        {
            SeatsLive[static_cast<std::size_t>(I)].bBot = Walkers[I]->IsBotPilot();
            SeatsLive[static_cast<std::size_t>(I)].bStartupLocked = Walkers[I]->IsStartupMovementLocked();
            SeatsLive[static_cast<std::size_t>(I)].bCanUseSensors = Walkers[I]->CanUseSensors();
        }
        auto Sink = [](const std::string& Json) { UE_LOG(LogTemp, Display, TEXT("CanyonWingmate %s"), UTF8_TO_TCHAR(Json.c_str())); };
        Staged->Wingmate.bVictorRidgeChoice = bVictorRidgeChoice;
        Staged->bWingmate = Staged->Wingmate.Configure(*Staged->Sim, WingmateTeams, bWingmateRecord, Staged->WingmateGeometry(), Sink,
                                                       Info, SeatsLive);
        UE_LOG(LogTemp, Display, TEXT("CanyonPilot wingmate | control team 0 %d team 1 %d | record %d | source %s"),
            int32(WingmateTeams[0]), int32(WingmateTeams[1]), int32(Staged->bWingmate), *WingmateSource);
    }

    UE_LOG(LogTemp, Display, TEXT("CanyonPilot ready | %dv%d | seed %d | weights %s (%d inputs) | map %s | geometry %d models | poptart assist %d | comms %d"),
        TeamSize, TeamSize, Seed, *PilotPath, Staged->Policy.ActorL1.InDim, *MapPath, static_cast<int32>(Staged->Map.Geometry->Size()),
        int32(Staged->bPoptart), static_cast<int32>(Staged->Sim->TeamComms[0]));
    Impl = MoveTemp(Staged);
    return true;
}
