// Frozen-policy Canyon benchmark, invoked by canyon_ai.py eval. Each row is one complete match.
#include "CanyonFitTrials.h"
#include "CanyonJumpTelemetry.h"
#include "CanyonTeamBenchmark.h"
#include "MechNeuralPilot.h"

#include <atomic>
#include <iomanip>
#include <iostream>
#include <optional>
#include <thread>
#include <vector>

using namespace CanyonAI2017;

namespace
{

std::vector<FCase> MakeCases(const FCanyonFitPool& Pool, const FCanyonMap& Map, bool FullRoster,
                             int SeedCount, uint64_t BaseSeed, bool TrainJumps)
{
    std::vector<int> Parents;
    for (auto& Case : TransferCases) Parents.push_back(ParentIndex(Pool, Case.ParentName));
    const auto Focus = Parents;
    if (TrainJumps)
        Parents = {ParentIndex(Pool, "VTR-DS 2xPPC + Gauss"), ParentIndex(Pool, "CTF-3D Gauss + 2xERPPC"),
                   ParentIndex(Pool, "TBR Gauss + 2xcERPPC")};
    else if (FullRoster)
    {
        Parents.clear();
        for (int I = 0; I < Pool.ParentCount; ++I) Parents.push_back(I);
    }
    const auto FirstVariant = Pool.Builds.begin() + Pool.ParentCount;
    const auto CatapultFit = std::find_if(Pool.Builds.begin(), FirstVariant, [](const FCuratedBuild& Build)
    {
        return Armory::SameId(Build.Loadout.Chassis().Id, "CPLT-C1") &&
            (Build.Loadout.HasAmmoConsumer(Armory::EAmmo::LRM) || Build.Loadout.HasAmmoConsumer(Armory::EAmmo::LRMArtemis));
    });
    if (CatapultFit == FirstVariant) throw std::runtime_error("Missing Catapult LRM support parent");
    const int Catapult = static_cast<int>(CatapultFit - Pool.Builds.begin());
    const int Brawler = ParentIndex(Pool, "HBK-4G AC20 Classic");
    std::vector<FCase> Cases;
    for (int Trial = 0; Trial < SeedCount; ++Trial)
        for (int Size : {1, 2})
        {
            if (FullRoster && Size == 1) continue;
            for (EStart Start : {EStart::Approach, EStart::Ridge, EStart::Drop})
            {
                const uint64_t Seed = ScenarioSeed(Map, BaseSeed + 250007ull * Trial + 1009ull * Size
                    + 101ull * static_cast<unsigned>(Start), Start, Size);
                for (std::size_t P = 0; P < Parents.size(); ++P)
                {
                    const int Parent = Parents[P];
                    const auto& Variants = TrainJumps ? Pool.TrainingVariants[Parent] : Pool.HeldOutVariants[Parent];
                    std::vector<int> Fits = {Parent};
                    const uint64_t Rotation = TrainJumps ? BaseSeed + Trial : (FullRoster ? Trial : 0);
                    if (!Variants.empty()) Fits.push_back(Variants[Rotation % Variants.size()]);
                    const bool Light = Pool.Builds[Parent].WeightClass == EWeightClass::Light;
                    const int Ally = Size == 1 ? -1 : (Light ? Catapult : Focus[Trial % 2]);
                    const int EnemyAlly = Size == 1 ? -1 : Brawler;
                    // In focus duels the frozen policy plays its original fit and the opposite weight class.
                    std::vector<int> Opponents;
                    if (TrainJumps)
                    {
                        FRandom Rng(BaseSeed + 93151ull * P + 710657ull * Trial);
                        Opponents.push_back(static_cast<int>(Rng.Next() % Pool.ParentCount));
                    }
                    else if (FullRoster) Opponents.push_back(static_cast<int>((P + 17ull + 31ull * Trial) % Parents.size()));
                    else
                    {
                        Opponents.push_back(Focus[(P + 2) % Focus.size()]);
                        if (Size == 1) Opponents.push_back(Parent);
                    }
                    for (int Opp : Opponents)
                        for (int Fit : Fits)
                            for (int Side : {0, 1})
                                Cases.push_back({Parent,Fit,Ally,Opp,EnemyAlly,Side,Start,Seed,Trial});
                }
            }
        }
    return Cases;
}

// Each fixture replays both ends of the map before and after replacing just the focal seat.
constexpr int SubstitutionSeconds = 600;

std::vector<FCase> MakeSubstitutionCases(const FCanyonFitPool& Pool, const FCanyonMap& Map,
                                         int Incumbent, int Challenger, int Fixtures, uint64_t BaseSeed)
{
    const auto Weight = Pool.Builds[Incumbent].WeightClass;
    if (Incumbent == Challenger || Weight != Pool.Builds[Challenger].WeightClass)
        throw std::invalid_argument("Choose two distinct parent builds of the same weight class");
    const auto SameWeight = std::count_if(Pool.Builds.begin(), Pool.Builds.begin() + Pool.ParentCount,
        [Weight](const auto& Build) { return Build.WeightClass == Weight; });
    std::vector<FCase> Cases;
    for (const int Size : {8, 12})
    {
        if (SameWeight < Size / 4 + 1)
            throw std::invalid_argument("Too few independent same-class teammates for this substitution");
        for (int Fixture = 0; Fixture < Fixtures; ++Fixture)
        {
            const EStart Start = static_cast<EStart>(Fixture % 3);
            const auto Seed = ScenarioSeed(Map, BaseSeed + 300007ull * Fixture + 1009ull * Size, Start, Size);
            FRandom Draw(Seed ^ 0x5D38A4B19F2Cull);
            const int Slot = static_cast<int>(Draw.Next() % Size);
            std::vector<int> Team;
            do {
                Team = BalancedTeamParents(Pool, Size, Draw, Incumbent, Slot);
            } while (std::find(Team.begin(), Team.end(), Challenger) != Team.end());
            const auto Enemy = BalancedTeamParents(Pool, Size, Draw);
            const auto EnemyNames = FormatTeamRoster(Pool, Enemy);
            for (const int Fit : {Incumbent, Challenger})
            {
                Team[Slot] = Fit;
                const auto TeamNames = FormatTeamRoster(Pool, Team);
                for (const int Side : {0, 1})
                    Cases.emplace_back(Incumbent, Fit, Team[(Slot + 1) % Size], Enemy[Slot], Enemy[(Slot + 1) % Size],
                                       Side, Start, Seed, Fixture, Size, Slot, Team, Enemy, TeamNames, EnemyNames);
            }
        }
    }
    return Cases;
}

// Read-only diagnostics. These lanes measure whether a functioning, loaded weapon could contribute
// after aiming or recycling. They never supply contact information to the actor or the teacher.
bool HasWeaponLane(const FCanyonArenaSim& Sim, const FCanyonMech& From, const FCanyonMech& To)
{
    if (!From.ReactorOnline() || !To.Alive()) return false;
    const bool Direct = From.EnemySeenDirect[To.Index];
    const bool Locked = From.LockedEnemyIdx == To.Index && From.MissileLockFraction >= .99 &&
                        Sim.HasCurrentSensorContact(From, To.Index);
    if (!Direct && !Locked) return false;
    const FVec Hull = To.RegionCenter(ERegion::Hull);
    const double Meters = .01 * Length(Hull - From.Eye());
    for (int M = 0; M < Armory::SocketCount; ++M)
    {
        const auto Weapon = From.Arsenal.MountedWeapon(M);
        if (!Weapon || !From.MountOnline(M) || !From.Arsenal.Groups.Members[M] || From.Arsenal.Readout(M, true).Ammo == 0)
            continue;
        const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*Weapon)];
        if (Meters >= Spec.MaxMeters || TimberWolf::DamageFraction(Spec, Meters) <= 0.) continue;
        const auto& Missile = TimberWolf::WeaponDefinition(*Weapon).Missile;
        const FVec Origin = From.MuzzleOrigin(M);
        if (Direct && (!Missile.bNeedsLock || Locked) && Sim.GetMap().HasLineOfSight(Origin, Hull)) return true;
        if (Missile.bGuided && Locked && Sim.GetMap().ClearParabolicArc(Origin, Hull, 3200.)) return true;
    }
    return false;
}

struct FFundamentals
{
    int Threat = 0, Supported = 0, UnsupportedTwo = 0, Forward = 0, OpenSide = 0, AimSide = 0;

    void Sample(const FCanyonArenaSim& Sim, const FCanyonMech& Pilot, const FCanyonMech& Wing, const FTacticalAction& Action)
    {
        if (!Pilot.ReactorOnline()) return;
        const int Target = Sim.SelectTargetForAction(Pilot, Action.TargetChoice, Sim.AlliedFocusTarget(Pilot));
        if (Target >= 0 && Pilot.EnemySeenDirect[Target] && Sim.HasScannedPaperdoll(Pilot, Target))
        {
            const auto& E = Sim.GetMechs()[Target];
            const auto& L = E.Damage.GetHealth(ERegion::LeftTorso);
            const auto& R = E.Damage.GetHealth(ERegion::RightTorso);
            if (E.Build.Loadout.Chassis().MaxTons > 35 && E.Damage.GetHealth(ERegion::Hull).FrontArmor > 0.f &&
                L.Structure > 0.f && R.Structure > 0.f && ((L.FrontArmor <= 0.f) != (R.FrontArmor <= 0.f)))
            {
                ++OpenSide;
                AimSide += Action.AimChoice == 1;
            }
        }
        if (!Wing.ReactorOnline()) return; // A surviving solo pilot has no regroup option.
        int Threats = 0;
        bool HasSupport = false;
        for (const auto& Enemy : Sim.GetMechs())
        {
            if (Enemy.Team == Pilot.Team || !Pilot.EnemySeenDirect[Enemy.Index] || !HasWeaponLane(Sim, Enemy, Pilot))
                continue;
            ++Threats;
            HasSupport |= HasWeaponLane(Sim, Wing, Enemy);
        }
        if (Threats == 0) return;
        ++Threat;
        Supported += HasSupport;
        if (Threats >= 2 && !HasSupport)
        {
            ++UnsupportedTwo;
            Forward += Action.MoveForward > .25f && Action.FireChoice != 4;
        }
    }
};

struct FPrecisionTotals
{
    double DirectDamage = 0.;
    double OnSectionDamage = 0.;
    double BeamDirectDamage = 0.;
    double BeamOnSectionDamage = 0.;
    double VolleyDirectDamage = 0.;
    double VolleyOnSectionDamage = 0.;
    int DualReleases = 0;
};

struct FResult
{
    FFundamentals Fundamentals;
    FPrecisionTotals Precision;
    double BlockedAlly = 0.;
    FPopCounts Jumps;
    int Winner = -1, Retreats = 0, SafeBreaks = 0;
    double Seconds = 0., Damage = 0., Taken = 0., Friendly = 0., FocalDamage = 0., DamageMeters = 0., Spot = 0.;
    double TeamSpot = 0.;
    double AllyRSeconds = 0., CalloutSeconds = 0., FocusDamage = 0.;
    bool Timeout = false, Survived = false;
};

bool HasVisibleEnemy(const FCanyonMech& Mech, const std::vector<FCanyonMech>& Mechs)
{
    for (const auto& Other : Mechs)
        if (Other.Team != Mech.Team && Other.Alive() && Mech.EnemySeenDirect[Other.Index]) return true;
    return false;
}

FResult Run(const FCanyonFitPool& Pool, const FCanyonMap& Map, const FNeuralPolicyWeights* Policy, const FCase& Case,
            bool TrackJumps, bool Fundamentals, bool IsTeams, bool LegacyGunnery, std::optional<ECanyonComms> Comms,
            bool Substitution)
{
    const int Size = Case.TeamSize(), Focal = Case.Side * Size, Enemy = (1 - Case.Side) * Size;
    const int FocalIndex = Case.Side * Size + Case.FocalSlot;
    std::vector<int> Indices(2 * Size);
    if (!Case.FullTeamBuilds.empty())
    {
        for (int I = 0; I < Size; ++I)
        {
            Indices[I] = (Case.Side == 0 ? Case.FullTeamBuilds[I] : Case.FullEnemyBuilds[I]);
            Indices[Size + I] = (Case.Side == 0 ? Case.FullEnemyBuilds[I] : Case.FullTeamBuilds[I]);
        }
    }
    else
    {
        Indices[Focal] = Case.Fit;
        Indices[Enemy] = Case.Opponent;
        if (Size == 2)
        {
            Indices[Focal + 1] = Case.Ally;
            Indices[Enemy + 1] = Case.EnemyAlly;
        }
    }
    FCanyonArenaSim Sim(&Map, Case.Seed, Pool.Builds);
    // Change only the team under evaluation. The opposition keeps the same channel in every paired replay.
    if (Comms) Sim.TeamComms[Case.Side] = *Comms;
    if (LegacyGunnery) Sim.PrecisionGunnery[Case.Side] = false;
    if (Case.Start == EStart::Drop && (Size == 8 || Size == 12))
    {
        if (!Sim.ResetSkirmishMatch(Size, Case.Seed, &Indices))
            throw std::runtime_error("Skirmish requires the surveyed Canyon landing positions");
    }
    else Sim.ResetMatch(Size, Case.Start != EStart::Drop, &Indices);
    if (Substitution) Sim.SetMatchSeconds(SubstitutionSeconds);
    FCanyonJumpTelemetryCollector Telemetry;
    if (TrackJumps)
    {
        Telemetry.Reset(FocalIndex);
        Sim.JumpTelemetry = &Telemetry;
    }
    const auto& Mechs = Sim.GetMechs();
    const auto& Pilot = Mechs[FocalIndex];
    std::vector<FTacticalAction> Actions(2 * Size);
    FResult Result;
    FTeamDiagnostics TeamDiag;
    double Deadline = -1., LastSeen = 0.;
    bool WasRetreating = false;
    int StepCount = 0;
    while (!Sim.IsDone())
    {
        for (const auto& Mech : Mechs)
        {
            if (!Mech.Alive()) continue;
            if (Policy && (Substitution || Mech.Team == Case.Side))
            {
                std::array<float,kObsDim> Obs{};
                Sim.Observe(Mech.Index, Obs.data());
                Actions[Mech.Index] = Policy->Act(Obs.data(), true);
            }
            else Actions[Mech.Index] = FCanyonHeuristicTeacher::Decide(Sim, Mech.Index, Sim.GetTime());
        }
        if (Fundamentals && Size == 2) Result.Fundamentals.Sample(Sim, Pilot, Mechs[Focal + 1], Actions[FocalIndex]);
        if (IsTeams && (StepCount % 6 == 0)) TeamDiag.Sample(Sim, Case.Side, Actions);
        const bool Seen = HasVisibleEnemy(Pilot, Mechs);
        const bool Retreat = Pilot.Alive() && (Actions[FocalIndex].MoveForward < -0.25f || Actions[FocalIndex].FireChoice == 4);
        if (Retreat && !WasRetreating && Seen && Deadline < 0.)
        {
            ++Result.Retreats;
            Deadline = Sim.GetTime() + 10.;
            LastSeen = Sim.GetTime();
        }
        WasRetreating = Retreat;
        int Track = -1;
        if (Comms && Size > 1 && Pilot.ReactorOnline())
            Track = Sim.SelectTargetForAction(Pilot, Actions[FocalIndex].TargetChoice, Sim.AlliedFocusTarget(Pilot));
        const bool AlliedR = Track >= 0 && !Pilot.EnemySeenDirect[Track] && Pilot.EnemySpottedByAlly[Track];
        const bool Radio = Track >= 0 && Sim.IsRadioOnlyTrack(Pilot, Track);
        const double Before = Sim.GetTime();
        Sim.Step(Actions);
        ++StepCount;
        if (AlliedR) Result.AllyRSeconds += Sim.GetTime() - Before;
        if (Radio) Result.CalloutSeconds += Sim.GetTime() - Before;
        if (Deadline >= 0.)
        {
            if (HasVisibleEnemy(Pilot, Mechs)) LastSeen = Sim.GetTime();
            if (!Pilot.Alive() || Sim.GetTime() > Deadline || Sim.IsDone()) Deadline = -1.;
            else if (Sim.GetTime() - LastSeen >= 1.)
            {
                ++Result.SafeBreaks;
                Deadline = -1.;
            }
        }
    }
    Result.Winner = Sim.WinningTeam();
    Result.Seconds = Sim.GetTime();
    Result.Timeout = Result.Seconds >= (Case.Start == EStart::Drop ? 210. : 150.);
    Result.Survived = Pilot.Alive();
    Result.FocalDamage = Pilot.EnemyDamageDealt;
    Result.DamageMeters = Pilot.EnemyDamageMeters;
    Result.Spot = Pilot.SpotAssistDamage;
    Result.FocusDamage = Pilot.FocusFireDamageDealt;
    Result.BlockedAlly = Pilot.BlockedAllyLaneSeconds;
    std::array<int, 2> Survivors{};
    for (const auto& Mech : Mechs)
    {
        Survivors[Mech.Team] += Mech.Alive();
        if (Mech.Team == Case.Side)
        {
            Result.TeamSpot += Mech.SpotAssistDamage;
            Result.Damage += Mech.EnemyDamageDealt;
            Result.Friendly += Mech.FriendlyDamageDealt;
            Result.Precision.DirectDamage += Mech.PrecisionDirectDamage;
            Result.Precision.OnSectionDamage += Mech.PrecisionOnSectionDamage;
            Result.Precision.BeamDirectDamage += Mech.PrecisionBeamDirectDamage;
            Result.Precision.BeamOnSectionDamage += Mech.PrecisionBeamOnSectionDamage;
            Result.Precision.VolleyDirectDamage += Mech.PrecisionVolleyDirectDamage;
            Result.Precision.VolleyOnSectionDamage += Mech.PrecisionVolleyOnSectionDamage;
            Result.Precision.DualReleases += Mech.PrecisionDualReleases;
        }
        else Result.Taken += Mech.EnemyDamageDealt;
    }
    if (Substitution) Result.Timeout = Survivors[0] > 0 && Survivors[1] > 0;
    if (IsTeams)
    {
        Result.Fundamentals.Threat = TeamDiag.ThreatDecisions;
        Result.Fundamentals.Supported = TeamDiag.SupportedDecisions;
        Result.Fundamentals.UnsupportedTwo = TeamDiag.UnsupportedOutnumberedDecisions;
        Result.Fundamentals.Forward = TeamDiag.UnsupportedForwardDecisions;
        Result.Fundamentals.OpenSide = TeamDiag.OpenSideDecisions;
        Result.Fundamentals.AimSide = TeamDiag.AimWeakSideDecisions;
        Result.BlockedAlly = 0.;
        for (const auto& Mech : Mechs)
            if (Mech.Team == Case.Side) Result.BlockedAlly += Mech.BlockedAllyLaneSeconds;
    }
    if (TrackJumps) Result.Jumps = Telemetry.Counts;
    return Result;
}
} // namespace

int main(int argc, char** argv)
try
{
    bool LegacyGunnery = false;
    std::optional<std::pair<std::string, std::string>> Replacements;
    std::vector<char*> PositionalArgs;
    for (int I = 0; I < argc; ++I)
    {
        if (I > 0 && std::string(argv[I]) == "--legacy-gunnery")
            LegacyGunnery = true;
        else if (I > 0 && std::string(argv[I]) == "--substitute")
        {
            if (I + 2 >= argc || Replacements) throw std::invalid_argument("--substitute needs two parent names");
            Replacements.emplace(argv[I + 1], argv[I + 2]);
            I += 2;
        }
        else PositionalArgs.push_back(argv[I]);
    }

    if (PositionalArgs.size() < 7 || PositionalArgs.size() > 9)
        throw std::invalid_argument("Usage: eval_canyon POLICY|teacher MAP SEEDS BASE_SEED THREADS focus|roster|fundamentals|jumps|jumps-train|teams|teams-drop|substitution [GEOMETRY [off|r-only|callouts]] [--legacy-gunnery] [--substitute INCUMBENT CHALLENGER]");
    std::optional<ECanyonComms> Comms;
    if (PositionalArgs.size() == 9)
    {
        const std::string Mode = PositionalArgs[8];
        if (Mode == "off") Comms = ECanyonComms::Off;
        else if (Mode == "r-only") Comms = ECanyonComms::ROnly;
        else if (Mode == "callouts") Comms = ECanyonComms::Callouts;
        else throw std::invalid_argument("Unknown team comms mode: " + Mode);
    }
    const int SeedCount = std::stoi(PositionalArgs[3]), Threads = std::stoi(PositionalArgs[5]);
    const auto BaseSeed = std::stoull(PositionalArgs[4]);
    const std::string Suite = PositionalArgs[6];
    const bool Substitution = Suite == "substitution";
    if (Substitution != Replacements.has_value()) throw std::invalid_argument("Use --substitute with the substitution suite");
    const bool IsTeams = Suite == "teams" || Suite == "teams-drop" || Substitution;
    const bool TrainJumps = Suite == "jumps-train";
    const bool TrackJumps = TrainJumps || Suite == "jumps";
    const bool Fundamentals = Suite == "fundamentals";
    if (SeedCount < 1 || Threads < 1 || (Suite != "focus" && Suite != "roster" && !Fundamentals && !TrackJumps && !IsTeams))
        throw std::invalid_argument("Invalid seed count, worker count or suite");
    FCanyonMap Map;
    if (!Map.LoadFromBinary(PositionalArgs[2])) throw std::runtime_error("Cannot load Canyon map");
    Map.Geometry = FCanyonGeometryDB::Load(PositionalArgs.size() >= 8 ? PositionalArgs[7] : CanyonGeometryPath);
    const bool Teacher = std::string(PositionalArgs[1]) == "teacher";
    if (Substitution && (Teacher || Comms || LegacyGunnery || !Map.Geometry))
        throw std::invalid_argument("A substitution needs a checkpoint, baked geometry and identical controller assists");
    FNeuralPolicyWeights Policy;
    if (!Teacher && !Policy.LoadBinary(PositionalArgs[1])) throw std::runtime_error("Cannot load pilot weights");
    const auto& Pool = GetCanyonFitPool();
    std::vector<FCase> Cases;
    if (Substitution)
        Cases = MakeSubstitutionCases(Pool, Map, ParentIndex(Pool, Replacements->first.c_str()),
                                    ParentIndex(Pool, Replacements->second.c_str()), SeedCount, BaseSeed);
    else Cases = IsTeams ? MakeTeamCases(Pool, Map, SeedCount, BaseSeed)
                         : MakeCases(Pool, Map, Suite != "focus", SeedCount, BaseSeed, TrainJumps);
    if (Suite == "teams-drop")
        Cases.erase(std::remove_if(Cases.begin(), Cases.end(), [](const FCase& C) {
            return C.Start != EStart::Drop;
        }), Cases.end());
    if (TrackJumps)
    {
        Cases.erase(std::remove_if(Cases.begin(), Cases.end(), [&](const FCase& C) {
            return Pool.Builds[C.Fit].Loadout.JumpJetCount() == 0;
        }), Cases.end());
    }
    std::vector<FResult> Results(Cases.size());
    std::atomic<std::size_t> Next{0};
    std::vector<std::thread> Workers;
    for (int T = 0; T < std::min<int>(Threads, Cases.size()); ++T)
        Workers.emplace_back([&]
        {
            for (auto I = Next.fetch_add(1); I < Cases.size(); I = Next.fetch_add(1))
                Results[I] = Run(Pool, Map, Teacher ? nullptr : &Policy, Cases[I], TrackJumps, Fundamentals, IsTeams, LegacyGunnery, Comms, Substitution);
        });
    for (auto& Worker : Workers) Worker.join();

    std::cout << "parent,fit,change,ally,opponent,opponent_ally,team_size,start,seed_index,seed,side,result,"
                 "seconds,timeout,team_damage,enemy_damage,friendly_fire,focal_damage,damage_metres,"
                 "spot_assist_damage,survived,retreats,safe_breaks";
    if (TrackJumps)
    {
        std::cout << ",jets,online_ticks,jet_requests,max_jet_action,takeoffs,air_shot_flights,height_shot_flights,"
                     "covered_shot_flights,lost_sight_flights,complete_flights,max_repeat,cover_window,"
                     "open_ground_takeoffs,missing_contact_takeoffs,covered_takeoffs,grounded_opportunities,"
                     "open_lane_takeoffs,ground_samples,open_lane_samples,"
                     "first_launch,first_shot,first_hidden,first_height_cm,first_target,first_weapon";
    }
    if (Fundamentals || IsTeams) std::cout << ",threat_decisions,supported_decisions,unsupported_1v2_decisions,unsupported_forward_decisions,"
                                             "open_side_decisions,aim_weak_side_decisions,blocked_ally_seconds";
    if (IsTeams)
    {
        std::cout << ",precision_direct_damage,precision_on_section_damage,"
                     "precision_beam_direct_damage,precision_beam_on_section_damage,"
                     "precision_volley_direct_damage,precision_volley_on_section_damage,"
                     "precision_dual_releases,policy_team,opponent_team";
    }
    if (Substitution) std::cout << ",focal_build,focal_slot,team_spot_assist_damage,time_limit_seconds";
    if (Comms) std::cout << ",team_comms,ally_r_only_seconds,callout_only_seconds,focus_damage";
    std::cout << '\n';
    auto Name = [&](int I){ return std::quoted(I < 0 ? "" : Pool.Builds[I].Name, '"', '"'); };
    std::cout << std::fixed << std::setprecision(4);
    for (std::size_t I = 0; I < Cases.size(); ++I)
    {
        const auto& C = Cases[I];
        const auto& R = Results[I];
        const char* FitLabel = C.Parent == C.Fit ? "parent" : TrainJumps ? "training" : "held-out";
        if (Substitution) FitLabel = C.Parent == C.Fit ? "incumbent" : "challenger";
        std::cout << Name(C.Parent) << ',' << FitLabel << ','
                  << std::quoted(Pool.Change[C.Fit], '"', '"') << ',' << Name(C.Ally) << ',' << Name(C.Opponent)
                  << ',' << Name(C.EnemyAlly) << ',' << C.TeamSize() << ',' << StartName(C.Start)
                  << ',' << C.SeedIndex << ',' << C.Seed << ',' << C.Side << ','
                  << (R.Winner == C.Side ? "win" : R.Winner < 0 ? "draw" : "loss") << ',' << R.Seconds
                  << ',' << R.Timeout << ',' << R.Damage << ',' << R.Taken << ',' << R.Friendly
                  << ',' << R.FocalDamage << ',' << R.DamageMeters << ',' << R.Spot << ',' << R.Survived
                  << ',' << R.Retreats << ',' << R.SafeBreaks;
        if (TrackJumps)
        {
            std::cout << ',' << Pool.Builds[C.Fit].Loadout.JumpJetCount()
                      << ',' << R.Jumps.OnlineTicks << ',' << R.Jumps.JetRequests << ',' << R.Jumps.LargestRequest
                      << ',' << R.Jumps.Takeoffs << ',' << R.Jumps.AirborneShots << ',' << R.Jumps.HeightShots
                      << ',' << R.Jumps.CoveredShots << ',' << R.Jumps.LostSight << ',' << R.Jumps.Completed
                      << ',' << R.Jumps.MaxRepeatsOnOneTarget << ',' << R.Jumps.AnyCoverWindow
                      << ',' << R.Jumps.OpenGroundTakeoffs << ',' << R.Jumps.MissingContactTakeoffs
                      << ',' << R.Jumps.CoveredTakeoffs << ',' << R.Jumps.GroundedOpportunities
                      << ',' << R.Jumps.ReadyLaneTakeoffs << ',' << R.Jumps.GroundSamples << ',' << R.Jumps.ReadyLaneSamples
                      << ',' << R.Jumps.FirstLaunch << ',' << R.Jumps.FirstShot << ',' << R.Jumps.FirstHidden
                      << ',' << R.Jumps.FirstHeight << ',' << R.Jumps.FirstTarget << ',' << R.Jumps.FirstWeapon;
        }
        if (Fundamentals || IsTeams)
        {
            const auto& F = R.Fundamentals;
            std::cout << ',' << F.Threat << ',' << F.Supported << ',' << F.UnsupportedTwo << ',' << F.Forward
                      << ',' << F.OpenSide << ',' << F.AimSide << ',' << R.BlockedAlly;
        }
        if (IsTeams)
        {
            const auto& P = R.Precision;
            std::cout << ',' << P.DirectDamage << ',' << P.OnSectionDamage
                      << ',' << P.BeamDirectDamage << ',' << P.BeamOnSectionDamage
                      << ',' << P.VolleyDirectDamage << ',' << P.VolleyOnSectionDamage
                      << ',' << P.DualReleases
                      << ',' << std::quoted(C.TeamComp, '"', '"') << ',' << std::quoted(C.EnemyComp, '"', '"');
        }
        if (Substitution)
            std::cout << ',' << Name(C.Fit) << ',' << C.FocalSlot << ',' << R.TeamSpot << ',' << SubstitutionSeconds;
        if (Comms) std::cout << ',' << (PositionalArgs.size() >= 9 ? PositionalArgs[8] : "") << ',' << R.AllyRSeconds << ',' << R.CalloutSeconds << ',' << R.FocusDamage;
        std::cout << '\n';
    }
    return std::cout ? 0 : 1;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
