// Evaluation-only JSON Lines recorder. The arena runs exactly the same controller and simulation
// with this observer attached; seat knowledge is sampled separately from referee impacts and jump outcomes.
#pragma once

#include "CanyonHybridPilot.h"
#include "CanyonJumpTelemetry.h"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <tuple>

namespace CanyonAI2017
{
namespace CanyonRecord
{
inline std::string Quote(const std::string& Value)
{
    std::ostringstream Out;
    Out << '"';
    for (unsigned char C : Value)
    {
        switch (C)
        {
            case '"': Out << "\\\""; break;
            case '\\': Out << "\\\\"; break;
            case '\n': Out << "\\n"; break;
            case '\r': Out << "\\r"; break;
            case '\t': Out << "\\t"; break;
            default:
                if (C < 32) Out << "\\u00" << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(C) << std::dec;
                else Out << static_cast<char>(C);
        }
    }
    Out << '"';
    return Out.str();
}

inline std::string StringArray(const std::vector<std::string>& Values)
{
    std::ostringstream Out;
    Out << '[';
    for (std::size_t I = 0; I < Values.size(); ++I) Out << (I ? "," : "") << Quote(Values[I]);
    Out << ']';
    return Out.str();
}

inline std::string Ids(uint64_t Mask)
{
    std::ostringstream Out;
    Out << '[';
    bool First = true;
    for (int I = 0; I < 64; ++I)
        if ((Mask >> I) & 1u) { Out << (First ? "" : ",") << I; First = false; }
    Out << ']';
    return Out.str();
}

// Portable identity for reproducibility, paired with the byte count. This is not a signature.
inline std::string Asset(const std::string& Role, const std::filesystem::path& Path)
{
    std::ifstream File(Path, std::ios::binary);
    if (!File) throw std::runtime_error("cannot fingerprint " + Path.string());
    uint64_t Hash = 14695981039346656037ull, Size = 0;
    std::array<char, 65536> Buffer;
    while (File.read(Buffer.data(), Buffer.size()) || File.gcount() > 0)
    {
        for (std::streamsize I = 0; I < File.gcount(); ++I)
            Hash = (Hash ^ static_cast<unsigned char>(Buffer[I])) * 1099511628211ull;
        Size += static_cast<uint64_t>(File.gcount());
    }
    if (File.bad()) throw std::runtime_error("reading " + Path.string());
    std::ostringstream Out;
    Out << "{\"role\":" << Quote(Role) << ",\"path\":" << Quote(std::filesystem::absolute(Path).string())
        << ",\"bytes\":" << Size << ",\"fnv1a64\":\"" << std::hex << std::setw(16) << std::setfill('0') << Hash << "\"}";
    return Out.str();
}

struct FRun
{
    std::filesystem::path Directory;
    std::vector<std::string> Assets; // already serialized asset records
    std::string Binary, Map, Geometry, SpecA, SpecB;
    uint64_t BaseSeed = 0;
    int RecordCount = 0;
    bool MixedStarts = false;
};

inline const char* ReasonName(FCanyonTeacherV2::EReason Reason)
{
    using R = FCanyonTeacherV2::EReason;
    switch (Reason)
    {
        case R::Search: return "search"; case R::Regroup: return "regroup"; case R::Cool: return "cool";
        case R::Finish: return "finish"; case R::Stage: return "stage"; case R::Commit: return "commit";
        case R::Trade: return "trade"; case R::Scout: return "scout"; case R::Wait: return "wait";
        case R::Peek: return "peek"; case R::Fight: return "fight"; case R::Preserve: return "preserve";
    }
    return "unknown";
}
} // namespace CanyonRecord

class FCanyonMatchRecorder : public FCanyonMatchObserver
{
    struct FSeat
    {
        FCanyonJumpTelemetryCollector Jump;
        bool HasJets = false;
        double LastSnapshot = -10.;
        uint64_t AirShotTargets = 0;
        int Landings = 0, CoveredLandings = 0;
        // A signed bucket preserves reversals without treating continuous stick jitter as a new decision.
        std::array<uint64_t, 16> LastKey{};
        bool HasKey = false;
    };
    std::array<FSeat, kMaxMechs> Seats;
    std::filesystem::path Path, Partial;
    std::ofstream Out;
    double DecisionTime = 0.;
    int SlotOfA = 0;
    const char* PilotName[2]{};

    std::ostream& Begin(const char* Type, double Time)
    {
        return Out << "{\"type\":" << CanyonRecord::Quote(Type) << ",\"t\":" << Time;
    }
    void JumpEvent(const char* Type, double Time, int Seat, int Target)
    {
        Begin(Type, Time) << ",\"seat\":" << Seat << ",\"target\":" << Target << "}\n";
    }
    static constexpr std::pair<unsigned, const char*> HeadNames[] = {
        {FCanyonPilotGuidance::Target, "target_choice"}, {FCanyonPilotGuidance::Aim, "aim_choice"},
        {FCanyonPilotGuidance::Fire, "fire_choice"}, {FCanyonPilotGuidance::Fire, "twist"},
        {FCanyonPilotGuidance::Forward, "forward"}, {FCanyonPilotGuidance::Strafe, "strafe"}
    };
    void WriteAction(const FTacticalAction& A)
    {
        Out << "{\"forward\":" << A.MoveForward << ",\"strafe\":" << A.MoveStrafe
            << ",\"twist\":" << A.TorsoTwist << ",\"jet\":" << A.JumpJet << ",\"target_choice\":" << A.TargetChoice
            << ",\"aim_choice\":" << A.AimChoice << ",\"fire_choice\":" << A.FireChoice << '}';
    }
    void Position(FVec P) { Out << '[' << P.X * .01 << ',' << P.Y * .01 << ',' << P.Z * .01 << ']'; }

public:
    std::array<unsigned, 2> Guidance;
    std::array<unsigned, kMaxMechs> AppliedGuidance{};
    std::array<FTacticalAction, kMaxMechs> ActorRequests{};
    std::array<int, kMaxMechs> ActorTargets{}, GuidedTargets{};
    std::array<FCanyonTeacherV2::EReason, kMaxMechs> Reasons{};
    std::array<std::array<float, kObsDim>, kMaxMechs> NeuralInputs{};
    void StartDecision(double Time) { DecisionTime = Time; }

    FCanyonMatchRecorder(const CanyonRecord::FRun& Run, const FCanyonArenaSim& Sim, const std::vector<int>& Fits,
                         int Size, int Fixture, int Slot, uint64_t Seed, uint64_t FixtureHash, double Limit,
                         const char* Start, const char* Pilot0, const char* Pilot1, unsigned Heads0, unsigned Heads1)
        : SlotOfA(Slot), PilotName{Pilot0, Pilot1}, Guidance{Heads0, Heads1}
    {
        using namespace CanyonRecord;
        const std::string Name = std::to_string(Size) + "v" + std::to_string(Size) + "-f" + std::to_string(Fixture)
                               + "-a" + std::to_string(Slot) + ".jsonl";
        Path = Run.Directory / Name;
        Partial = Path;
        Partial += ".partial";
        Out.exceptions(std::ios::badbit | std::ios::failbit);
        Out.open(Partial, std::ios::binary);
        Out << std::boolalpha << std::setprecision(10);
        std::ostringstream LimitString;
        LimitString << std::setprecision(17) << Limit;
        std::vector<std::string> Replay{Run.Binary,Run.Map,Run.Geometry,std::to_string(Size),"1",std::to_string(Run.BaseSeed),
            "1",Run.SpecA,Run.SpecB,"--seconds=" + LimitString.str(),"--fixture-start=" + std::to_string(Fixture),"--behavior"};
        if (Run.MixedStarts) Replay.emplace_back("--starts=mixed");
        Begin("match", 0.) << ",\"schema\":1,\"size\":" << Size << ",\"fixture\":" << Fixture
            << ",\"base_seed\":\"" << Run.BaseSeed << "\",\"seed\":\"" << Seed << "\",\"fixture_hash\":\"" << FixtureHash
            << "\",\"a_slot\":" << Slot << ",\"start\":\"" << Start
            << "\",\"time_limit_s\":" << LimitString.str() << ",\"elite\":true,\"spec_a\":" << Quote(Run.SpecA)
            << ",\"spec_b\":" << Quote(Run.SpecB) << ",\"cwd\":" << Quote(std::filesystem::current_path().string())
            << ",\"replay_argv\":" << StringArray(Replay) << ",\"assets\":[";
        for (std::size_t I = 0; I < Run.Assets.size(); ++I) Out << (I ? "," : "") << Run.Assets[I];
        Out << "]}\n";
        constexpr const char* Classes[] = {"light","medium","heavy","assault"};
        for (const auto& M : Sim.GetMechs())
        {
            auto& S = Seats[M.Index];
            S.HasJets = M.HasJumpJets();
            S.Jump.Reset(M.Index);
            Begin("spawn", 0.) << ",\"seat\":" << M.Index << ",\"team\":" << M.Team << ",\"fit\":" << Quote(M.Build.Name)
                << ",\"fit_id\":" << Fits[M.Index] << ",\"class\":" << Quote(Classes[static_cast<int>(M.Build.WeightClass)])
                << ",\"pilot\":" << Quote(PilotName[M.Team]) << ",\"jets\":" << S.HasJets << ",\"pos\":";
            Position(M.Position);
            Out << ",\"yaw_deg\":" << M.LegYaw << ",\"weapons\":[";
            bool First = true;
            for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
            {
                auto W = M.Arsenal.MountedWeapon(Mount);
                if (!W) continue;
                Out << (First ? "" : ",") << "{\"mount\":" << Mount << ",\"weapon\":" << Quote(TimberWolf::WeaponDefinition(*W).Id) << '}';
                First = false;
            }
            Out << "]}\n";
        }
    }

    void OnCommand(const FCanyonArenaSim& Sim, const FCanyonMech& M, const FCanyonFireTrace& Trace, const FTacticalAction& A,
                   const MechBot::FCommand& C) override
    {
        using namespace CanyonRecord;
        auto& S = Seats[M.Index];
        const double Now = Sim.GetTime();
        if (S.HasJets) S.Jump.BeforeMove(Sim.GetMap(), M, Sim.GetMechs(), A.JumpJet, C.bJets, Now);
        if (Now != DecisionTime) return; // the first actually applied motor command for this 6 Hz decision
        const int Target = Trace.Target;
        const bool Tracked = Target >= 0 && M.LastEnemySeenTime[Target] > -50.;
        const bool Direct = Target >= 0 && M.EnemySeenDirect[Target];
        const bool Spotted = Target >= 0 && M.EnemySpottedByAlly[Target];
        const double Range = Tracked ? Length2D(M.DelayedEnemyPos[Target] - M.Position) * .01 : 0.;
        uint64_t Ready = 0, Clear = 0;
        const auto Online = M.OnlineMounts();
        for (int Mount = 0; Tracked && Mount < Armory::SocketCount; ++Mount)
        {
            const auto W = M.Arsenal.MountedWeapon(Mount);
            if (!W || !Online[Mount] || !M.Arsenal.Groups.Members[Mount] || !M.Arsenal.CanStart(Mount, Online) ||
                TimberWolf::WeaponDefinition(*W).Missile.bGuided || M.Arsenal.Readout(Mount,true).Ammo == 0 ||
                TimberWolf::DamageFraction(TimberWolf::Weapons[static_cast<std::size_t>(*W)], Range) <= 0.) continue;
            Ready |= uint64_t{1} << Mount;
            if (Direct && Sim.GetMap().HasLineOfSight(M.MuzzleOrigin(Mount), Sim.GetMechs()[Target].RegionCenter(C.AimRegion)))
                Clear |= uint64_t{1} << Mount;
        }
        uint64_t Seen = 0, Spots = 0;
        for (const auto& Other : Sim.GetMechs())
        {
            if (M.EnemySeenDirect[Other.Index]) Seen |= uint64_t{1} << Other.Index;
            if (M.EnemySpottedByAlly[Other.Index]) Spots |= uint64_t{1} << Other.Index;
        }
        auto Bucket = [](double Stick) -> uint64_t { return Stick > 0.25 ? 2 : Stick < -0.25 ? 0 : 1; };
        const std::array<uint64_t,16> Key{static_cast<uint64_t>(Target + 1), Seen, Spots, Ready, Clear,
            static_cast<uint64_t>(A.TargetChoice), static_cast<uint64_t>(A.AimChoice), static_cast<uint64_t>(A.FireChoice),
            C.bTwisting, Bucket(A.MoveForward), Bucket(C.Drive), C.bJets, Trace.BlockedByAim, Trace.BlockedByAlly,
            Trace.PreLane & ~Trace.PostLane, Trace.PostLane & ~Trace.PostBudget};
        if (S.HasKey && S.LastKey == Key && Now - S.LastSnapshot < 1. - 1.e-7) return;
        S.LastSnapshot = Now;
        S.LastKey = Key;
        S.HasKey = true;
        int Alive[2]{}, Nearby = 0;
        double Nearest = std::numeric_limits<double>::infinity();
        for (const auto& Other : Sim.GetMechs())
        {
            Alive[Other.Team] += Other.Alive();
            if (Other.Team != M.Team || Other.Index == M.Index || !Other.ReactorOnline() ||
                (!Sim.CommsOn(M.Team) && !Sim.GetMap().HasLineOfSight(M.Eye(), Other.RegionCenter(ERegion::Hull)))) continue;
            const double Dist = Length2D(Other.Position - M.Position) * .01;
            Nearest = std::min(Nearest, Dist);
            Nearby += Dist <= 150.;
        }
        Begin("decision", Now) << ",\"seat\":" << M.Index << ",\"target\":" << Target << ",\"pos\":";
        Position(M.Position);
        Out << ",\"actor_focus\":" << Trace.RequestedTarget
            << ",\"shot_fallback\":" << Trace.bShotFallback
            << ",\"navigation_contact\":" << M.NavigationContact;
        Out << ",\"range_m\":";
        if (Tracked) Out << Range; else Out << "null";
        Out << ",\"direct\":" << Direct << ",\"spotted\":" << Spotted << ",\"track_age_s\":";
        if (Tracked) Out << (Now - M.LastEnemySeenTime[Target]); else Out << "null";
        Out << ",\"track_pos\":";
        if (Tracked) Position(M.DelayedEnemyPos[Target]); else Out << "null";
        Out << ",\"radio_only\":" << Sim.IsRadioOnlyTrack(M, Target)
            << ",\"direct_seats\":" << Ids(Seen) << ",\"spotted_seats\":" << Ids(Spots)
            << ",\"ready_guns\":" << Ids(Ready) << ",\"clear_guns\":" << Ids(Clear)
            << ",\"covering_allies\":" << Sim.SquadPicture(M, Target).CoveringAllies
            << ",\"nearby_allies_150m\":" << Nearby << ",\"nearest_ally_m\":";
        if (std::isfinite(Nearest)) Out << Nearest; else Out << "null";
        constexpr const char* Modes[] = {"fight","ducking","covered","repeek","search"};
        const auto& Memory = M.Tactics;
        Out << ",\"motor_mode\":" << (Sim.UsesTacticsV2(M.Team) ? Quote(Modes[static_cast<unsigned>(Memory.Mode)]) : "null")
            << ",\"lane_hold_s\":" << Memory.LaneHoldSeconds << ",\"traffic_yield_s\":" << M.TrafficYieldSeconds
            << ",\"high_route_legs\":" << M.HighRouteLegs << ",\"own_hull_structure_frac\":" << M.Damage.GetStructureFraction(ERegion::Hull)
            << ",\"speed_mps\":" << M.Speed * .01 << ",\"leg_yaw_deg\":" << M.LegYaw << ",\"torso_yaw_deg\":" << M.TorsoYaw
            << ",\"spot_damage\":" << M.SpotAssistDamage
            << ",\"heat_frac\":" << M.Arsenal.Heat / std::max(1.,M.HeatSinks().Capacity)
            << ",\"grounded\":" << M.bGrounded << ",\"jets_active\":" << M.bJetsActive << ",\"fuel\":" << M.JetFuel
            << ",\"floor_m\":" << Sim.GetMap().FloorHeightCm(M.Position.X,M.Position.Y) * .01
            << ",\"team_alive\":" << Alive[M.Team] << ",\"enemy_alive\":" << Alive[1-M.Team]
            << ",\"reason\":" << (std::strcmp(PilotName[M.Team], "scripted_v2") == 0 ? Quote(ReasonName(Reasons[M.Index])) : "null")
            << ",\"request\":";
        WriteAction(A);
        if (Guidance[M.Team])
        {
            Out << ",\"actor_request\":";
            WriteAction(ActorRequests[M.Index]);
            Out << ",\"actor_selected_target\":" << ActorTargets[M.Index]
                << ",\"request_selected_target\":" << GuidedTargets[M.Index] << ",\"scripted_heads\":[";
            bool First = true;
            for (const auto& Entry : HeadNames)
            {
                if (!(AppliedGuidance[M.Index] & Entry.first)) continue;
                Out << (First ? "" : ",") << Quote(Entry.second);
                First = false;
            }
            Out << "],\"teacher_reason\":" << (AppliedGuidance[M.Index] ? Quote(ReasonName(Reasons[M.Index])) : "null");
        }
        if (Trace.GroundAim) Out << ",\"ground_aim\":" << Quote(Trace.GroundAim);
        if (Sim.DoctrineFor(M.Team).bRidgeJump && M.HasPrecisionJumpFit())
            Out << ",\"precision_ridge_control\":true";
        Out
            << ",\"motor\":{\"drive\":" << C.Drive << ",\"steer\":" << C.Steer << ",\"yaw_deg\":" << C.DesiredYaw
            << ",\"pitch_deg\":" << C.DesiredPitch << ",\"twisting\":" << C.bTwisting << ",\"jets\":" << C.bJets
            << ",\"trigger\":" << C.Trigger << ",\"tapped\":" << C.TappedGroups << ",\"aim_region\":" << Quote(MechChassis::GetRegionName(C.AimRegion)) << '}';
        Out << ",\"weapon_yaw_deg\":" << M.WeaponYaw << ",\"weapon_pitch_deg\":" << M.WeaponPitch
            << ",\"torso_pitch_deg\":" << M.Pitch << ",\"fire_control\":{\"gate\":" << Quote(Trace.Gate)
            << ",\"effective_fire_choice\":" << Trace.FireChoice << ",\"charged_release_mounts\":" << Ids(C.ChargedReleaseMounts)
            << ",\"heat_limit_frac\":";
        if (Trace.HeatLimit >= 0.) Out << Trace.HeatLimit; else Out << "null";
        if (Trace.Tolerance >= 0.)
            Out << ",\"aim_tolerance_deg\":" << Trace.Tolerance << ",\"torso_error_deg\":" << Trace.TorsoError
                << ",\"arm_error_deg\":" << Trace.ArmError << ",\"ally_across_torso\":" << Trace.AllyAcrossTorso
                << ",\"ally_across_arm\":" << Trace.AllyAcrossArm << ",\"ally_blocked_mounts\":" << Ids(Trace.BlockedByAlly)
                << ",\"aim_rejected_mounts\":" << Ids(Trace.BlockedByAim) << ",\"pre_lane_groups\":" << Trace.PreLane
                << ",\"post_lane_groups\":" << Trace.PostLane << ",\"post_heat_budget_groups\":" << Trace.PostBudget;
        Out << '}';
        if (std::strcmp(PilotName[M.Team], "neural") == 0)
        {
            Out << ",\"observation\":[";
            for (int K = 0; K < kObsDim; ++K) Out << (K ? "," : "") << NeuralInputs[M.Index][K];
            Out << ']';
        }
        Out << "}\n";
    }

    void AfterMovement(const FCanyonArenaSim& Sim, double Now) override
    {
        for (const auto& M : Sim.GetMechs())
        {
            auto& S = Seats[M.Index];
            if (!S.HasJets || !M.Alive()) continue;
            auto& J = S.Jump;
            const bool WasFlying = J.Flight.Active && J.Flight.Landed < 0.;
            const int Takeoffs = J.Counts.Takeoffs;
            const int Completed = J.Counts.Completed;
            const auto Repeats = J.Repeats;
            J.AfterMove(Sim.GetMap(), M, Sim.GetMechs(), Now);
            if (J.Counts.Takeoffs != Takeoffs)
            {
                S.AirShotTargets = 0;
                JumpEvent("takeoff", Now, M.Index, M.SelectedEnemyIdx);
            }
            if (WasFlying && J.Flight.Landed >= 0.)
            {
                // Referee LOS to the actual opponents engaged during this flight at the instant of landing.
                uint64_t Protected = 0;
                for (const auto& Enemy : Sim.GetMechs())
                    if ((S.AirShotTargets & (uint64_t{1} << Enemy.Index)) && Enemy.Alive() &&
                        !Sim.GetMap().HasLineOfSight(Enemy.Eye(), M.RegionCenter(ERegion::Hull)))
                        Protected |= uint64_t{1} << Enemy.Index;
                ++S.Landings;
                S.CoveredLandings += Protected != 0;
                Begin("land", Now) << ",\"seat\":" << M.Index << ",\"target\":" << M.SelectedEnemyIdx
                    << ",\"air_shot_targets\":" << CanyonRecord::Ids(S.AirShotTargets)
                    << ",\"screened_from_shot_targets\":" << CanyonRecord::Ids(Protected) << "}\n";
            }
            if (J.Counts.Completed != Completed)
                for (const auto& Other : Sim.GetMechs())
                    if (J.Repeats[Other.Index] > Repeats[Other.Index]) JumpEvent("covered_return", Now, M.Index, Other.Index);
        }
    }

    void OnEmission(const FCanyonArenaSim& Sim, const FCanyonMech& M, int Mount, ERegion Aim,
                    const char* Weapon, const TimberWolf::FEmission& E, double Now) override
    {
        const int T = M.SelectedEnemyIdx;
        Begin("fire", Now) << ",\"seat\":" << M.Index << ",\"target\":" << T << ",\"mount\":" << Mount
            << ",\"weapon\":" << CanyonRecord::Quote(Weapon) << ",\"starts\":" << E.Starts << ",\"rounds\":" << E.Rounds
            << ",\"missiles\":" << E.Missiles << ",\"beam_damage\":" << E.BeamDamage << ",\"airborne\":" << !M.bGrounded << "}\n";
        if (M.bGrounded || !Seats[M.Index].HasJets || T < 0 ||
            !(E.Rounds || E.Missiles || (E.Starts && E.BeamDamage > 0.))) return;
        const auto W = M.Arsenal.MountedWeapon(Mount);
        if (!W || TimberWolf::WeaponDefinition(*W).Missile.bGuided) return;
        auto& J = Seats[M.Index].Jump;
        const int Air = J.Counts.AirborneShots, Height = J.Counts.HeightShots, Covered = J.Counts.CoveredShots;
        if (J.Flight.Active && J.Flight.Landed < 0. && Sim.GetMechs()[T].Alive() &&
            M.Arsenal.Cycles[Mount].LastStart + 1.e-7 >= J.Flight.ArsenalAtLaunch)
            Seats[M.Index].AirShotTargets |= uint64_t{1} << T;
        J.Fired(Sim.GetMap(), M, Sim.GetMechs()[T], Mount, Aim, Weapon, Now);
        if (Air != J.Counts.AirborneShots) JumpEvent("air_shot", Now, M.Index, T);
        if (Height != J.Counts.HeightShots) JumpEvent("height_shot", Now, M.Index, T);
        if (Covered != J.Counts.CoveredShots) JumpEvent("covered_shot", Now, M.Index, T);
    }

    void WriteSource(const FCanyonShotSource& Source)
    {
        Out << ",\"mount\":" << Source.Mount << ",\"weapon\":" << CanyonRecord::Quote(TimberWolf::WeaponDefinition(Source.Weapon).Id)
            << ",\"released_at\":" << Source.Released << ",\"airborne_at_release\":" << Source.Airborne;
    }

    void OnWorldImpact(const FCanyonMech& Shooter, const FCanyonShotSource& Source, FVec Point, double Distance, double Now) override
    {
        const auto Delivery = TimberWolf::WeaponDefinition(Source.Weapon).Delivery;
        if (Delivery != Armory::EDelivery::Projectile && Delivery != Armory::EDelivery::Missile) return;
        Begin("world_impact", Now) << ",\"seat\":" << Shooter.Index << ",\"travel_m\":" << Distance * .01 << ",\"pos\":";
        Position(Point);
        WriteSource(Source);
        Out << "}\n";
    }

    void OnImpact(const FCanyonMech& Shooter, const FCanyonMech& Victim, ERegion Region, double Damage, double Now) override
    { WriteHit(Shooter, Victim, Region, Damage, Now, nullptr); }

    void OnResolvedImpact(const FCanyonMech& Shooter, const FCanyonMech& Victim, ERegion Region, double Damage,
                          double Now, const FCanyonShotSource& Source) override
    { WriteHit(Shooter, Victim, Region, Damage, Now, &Source); }

    void WriteHit(const FCanyonMech& Shooter, const FCanyonMech& Victim, ERegion Region, double Damage,
                  double Now, const FCanyonShotSource* Source)
    {
        const bool Friendly = Shooter.Team == Victim.Team;
        Begin("hit", Now) << ",\"seat\":" << Shooter.Index << ",\"victim\":" << Victim.Index
            << ",\"region\":" << CanyonRecord::Quote(MechChassis::GetRegionName(Region))
            << ",\"damage\":" << Damage << ",\"friendly\":" << Friendly;
        if (Source) WriteSource(*Source);
        Out << "}\n";
        if (!Victim.Alive())
            Begin("death", Now) << ",\"seat\":" << Victim.Index << ",\"killer\":" << Shooter.Index << ",\"friendly\":" << Friendly << "}\n";
    }

    void Finish(const FCanyonArenaSim& Sim)
    {
        const double Now = Sim.GetTime();
        int Alive[2]{};
        double Damage[2]{}, Friendly[2]{}, Spot[2]{};
        for (const auto& M : Sim.GetMechs())
        {
            const auto& J = Seats[M.Index].Jump.Counts;
            Begin("seat_result", Now) << ",\"seat\":" << M.Index << ",\"team\":" << M.Team << ",\"alive\":" << M.Alive()
                << ",\"kills\":" << M.Kills << ",\"damage\":" << M.EnemyDamageDealt << ",\"friendly_damage\":" << M.FriendlyDamageDealt
                << ",\"spot_damage\":" << M.SpotAssistDamage << ",\"takeoffs\":" << J.Takeoffs << ",\"air_shots\":" << J.AirborneShots
                << ",\"height_shots\":" << J.HeightShots << ",\"covered_shots\":" << J.CoveredShots
                << ",\"covered_returns\":" << J.Completed << ",\"landings\":" << Seats[M.Index].Landings
                << ",\"screened_landings\":" << Seats[M.Index].CoveredLandings << "}\n";
            Alive[M.Team] += M.Alive();
            Damage[M.Team] += M.EnemyDamageDealt;
            Friendly[M.Team] += M.FriendlyDamageDealt;
            Spot[M.Team] += M.SpotAssistDamage;
        }
        const int Winner = Sim.WinningTeam();
        Begin("result", Now) << ",\"winner_team\":" << Winner << ",\"winner\":\"" << (Winner < 0 ? "draw" : Winner == SlotOfA ? "A" : "B")
            << "\",\"timeout\":" << (Alive[0] && Alive[1]) << ",\"alive\":[" << Alive[0] << ',' << Alive[1]
            << "],\"damage\":[" << Damage[0] << ',' << Damage[1] << "],\"friendly_damage\":[" << Friendly[0] << ',' << Friendly[1]
            << "],\"spot_damage\":[" << Spot[0] << ',' << Spot[1] << "]}\n";
        Out.close();
        std::filesystem::rename(Partial, Path);
    }
};
} // namespace CanyonAI2017
