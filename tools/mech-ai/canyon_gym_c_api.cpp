// Clean C ABI wrapper around CanyonAI2017::FCanyonArenaSim and Curated2017Roster
// so Python (ctypes / PyTorch / uv) can step vectorized Canyon 2v2/4v4 episodes
// and inspect or evolve 2017 MechLab builds with zero pybind11 header dependencies.

#include "CanyonTacticalGym.h"
#include "MechNeuralPilot.h"
#include "CanyonCriticInput.h"
#include "CanyonTokenObservation.h"
#include <filesystem>
#include <mutex>

using namespace CanyonAI2017;

extern "C"
{
struct FCanyonGymHandle
{
    FCanyonMap Map;
    FCanyonArenaSim Sim;
    explicit FCanyonGymHandle(const char* MapPath, uint64_t Seed)
        : Map(), Sim(&Map, Seed)
    {
        if (MapPath && *MapPath) Map.LoadFromBinary(MapPath);
    }
};

// Independent gym handles share the immutable bake. An explicit path can point into a frozen runtime.
FCanyonGymHandle* canyon_gym_create_with_geometry(const char* map_bin_path, const char* geometry_path, uint64_t seed)
{
    try
    {
        auto Handle = std::make_unique<FCanyonGymHandle>(map_bin_path, seed);
        if (geometry_path && *geometry_path)
        {
            static std::mutex Mutex;
            struct FCacheEntry
            {
                std::filesystem::file_time_type Modified;
                std::weak_ptr<const FCanyonGeometryDB> Geometry;
            };
            static std::map<std::filesystem::path, FCacheEntry> Cache;
            std::lock_guard<std::mutex> Lock(Mutex);
            const auto Path = std::filesystem::canonical(geometry_path);
            auto& Entry = Cache[Path];
            const auto Modified = std::filesystem::last_write_time(Path);
            if (Entry.Modified == Modified) Handle->Map.Geometry = Entry.Geometry.lock();
            if (!Handle->Map.Geometry)
            {
                Handle->Map.Geometry = FCanyonGeometryDB::Load(geometry_path);
                Entry = {Modified, Handle->Map.Geometry};
            }
        }
        return Handle.release();
    }
    catch (const std::exception& Error)
    {
        std::fprintf(stderr, "Canyon gym: %s\n", Error.what());
        return nullptr;
    }
}

FCanyonGymHandle* canyon_gym_create(const char* map_bin_path, uint64_t seed)
{
    std::filesystem::path Geometry = CanyonGeometryPath;
    if (map_bin_path && *map_bin_path)
    {
        const auto Dir = std::filesystem::path(map_bin_path).parent_path();
        std::error_code Error;
        const auto Frozen = Dir / "canyon_geometry.bin";
        const auto Project = Dir.parent_path() / "CanyonAI2017" / "canyon_geometry.bin";
        if (std::filesystem::is_regular_file(Frozen, Error)) Geometry = Frozen;
        else if (std::filesystem::is_regular_file(Project, Error)) Geometry = Project;
    }
    return canyon_gym_create_with_geometry(map_bin_path, Geometry.string().c_str(), seed);
}

void canyon_gym_destroy(FCanyonGymHandle* h)
{
    delete h;
}

int canyon_gym_obs_dim() { return kLegacyObsDim; }
int canyon_gym_obs_dim_v2() { return kV2ObsDim; }
int canyon_gym_obs_dim_v3() { return kObsDim; }
int canyon_gym_max_team_size_v3() { return kMaxTeamSize; }
int canyon_gym_fire_choices_v2() { return kFireChoices; }
int canyon_gym_roster_size(FCanyonGymHandle* h) { return h ? static_cast<int>(h->Sim.GetRoster().size()) : 0; }

const char* canyon_gym_build_name(FCanyonGymHandle* h, int idx)
{
    if (!h || idx < 0 || idx >= static_cast<int>(h->Sim.GetRoster().size())) return "";
    return h->Sim.GetRoster()[static_cast<std::size_t>(idx)].Name;
}

const char* canyon_gym_build_role(FCanyonGymHandle* h, int idx)
{
    if (!h || idx < 0 || idx >= static_cast<int>(h->Sim.GetRoster().size())) return "";
    return RoleName(h->Sim.GetRoster()[static_cast<std::size_t>(idx)].Role);
}

double canyon_gym_build_tons(FCanyonGymHandle* h, int idx)
{
    if (!h || idx < 0 || idx >= static_cast<int>(h->Sim.GetRoster().size())) return 0.;
    return h->Sim.GetRoster()[static_cast<std::size_t>(idx)].Loadout.TotalTons();
}

double canyon_gym_build_score(FCanyonGymHandle* h, int idx)
{
    if (!h || idx < 0 || idx >= static_cast<int>(h->Sim.GetRoster().size())) return 0.;
    return Evaluate2017Build(h->Sim.GetRoster()[static_cast<std::size_t>(idx)].Loadout).CompositeScore;
}

int canyon_gym_export_roster_json(FCanyonGymHandle* h, const char* json_out_path)
{
    if (!h || !json_out_path || !*json_out_path) return 0;
    std::FILE* f = std::fopen(json_out_path, "w");
    if (!f) return 0;

    const auto& roster = h->Sim.GetRoster();
    const auto PositionStyleName = [](CanyonAI2017::EPositionStyle Style)
    {
        switch (Style)
        {
            case CanyonAI2017::EPositionStyle::Skirmish: return "Skirmish";
            case CanyonAI2017::EPositionStyle::CloseSupport: return "Close support";
            case CanyonAI2017::EPositionStyle::Overwatch: return "Overwatch";
            default: return "Line";
        }
    };
    std::fprintf(f, "{\n  \"builds\": [\n");
    for (std::size_t i = 0; i < roster.size(); ++i)
    {
        const auto& b = roster[i];
        const auto& fit = b.Loadout;
        const auto& prof = fit.Chassis();
        const auto metrics = Evaluate2017Build(fit);

        FCanyonMech dummy;
        dummy.Init(0, 0, b, {0., 0., 0.}, 0., MechBot::FSkill::Elite(), 1);
        const auto sinks = dummy.HeatSinks();
        const double speed_kph = dummy.Drive.Forward / TimberWolf::KmhToCmPerSec;

        const char* wclass =
            b.WeightClass == EWeightClass::Light ? "Light" :
            b.WeightClass == EWeightClass::Medium ? "Medium" :
            b.WeightClass == EWeightClass::Heavy ? "Heavy" : "Assault";
        const char* faction = prof.Technology == Armory::EFaction::Clan ? "Clan" : "Inner Sphere";
        const char* armor_mat = fit.ArmorUpgrade().Name;

        // Weighted optimal range
        double w_range = 0., w_sum = 0.;
        for (int m = 0; m < Armory::SocketCount; ++m)
        {
            const int widx = fit.WeaponIndex(m);
            if (widx < 0) continue;
            const auto& spec = TimberWolf::Weapons[static_cast<std::size_t>(widx)];
            const auto& def = TimberWolf::WeaponDefinition(spec.Type);
            const double dmg = WeaponShotDamage(spec, def);
            w_range += dmg * spec.OptimalMeters;
            w_sum += dmg;
        }
        const double opt_range = w_sum > 0. ? w_range / w_sum : 0.;

        int total_armor = 0;
        for (const auto r : MechChassis::AllRegions)
            total_armor += fit.Armor(r, false) + fit.Armor(r, true);

        std::fprintf(f,
            "    {\n"
            "      \"index\": %zu,\n"
            "      \"recipe_number\": %d,\n"
            "      \"name\": \"%s\",\n"
            "      \"archetype\": \"%s\",\n"
            "      \"era\": \"%s\",\n"
            "      \"weight_class\": \"%s\",\n"
            "      \"variant\": \"%s\",\n"
            "      \"faction\": \"%s\",\n"
            "      \"role\": \"%s\",\n"
            "      \"position_style\": \"%s\",\n"
            "      \"tons_used\": %.2f,\n"
            "      \"max_tons\": %d,\n"
            "      \"engine_type\": \"%s\",\n"
            "      \"engine_rating\": %d,\n"
            "      \"fixed_engine\": %s,\n"
            "      \"min_engine\": %d,\n"
            "      \"max_engine\": %d,\n"
            "      \"top_speed_kph\": %.1f,\n"
            "      \"jump_jets\": %s,\n"
            "      \"jump_jet_count\": %d,\n"
            "      \"endo_steel\": %s,\n"
            "      \"armor_type\": \"%s\",\n"
            "      \"double_sinks\": %s,\n"
            "      \"sink_count\": %d,\n"
            "      \"heat_capacity\": %.1f,\n"
            "      \"cooling_per_sec\": %.2f,\n"
            "      \"high_mounts\": %s,\n"
            "      \"shield_side\": \"%s\",\n"
            "      \"alpha_damage\": %.1f,\n"
            "      \"sustained_dps\": %.2f,\n"
            "      \"optimal_range_m\": %.0f,\n"
            "      \"total_armor\": %d,\n"
            "      \"front_armor_pct\": %.1f,\n"
            "      \"score_2017\": %.1f,\n"
            "      \"torso_yaw_limit_deg\": %.1f,\n"
            "      \"torso_yaw_rate_dps\": %.1f,\n"
            "      \"arm_yaw_limit_deg\": %.1f,\n"
            "      \"arm_slew_rate_dps\": %.1f,\n",
            i + 1, b.RecipeId + 1, b.Name, b.Archetype, b.Era, wclass, prof.StockLabel, faction, RoleName(b.Role), PositionStyleName(b.PositionStyle),
            fit.TotalTons(), prof.MaxTons, Armory::EngineId(fit.GetEngine().Type), fit.GetEngine().Rating,
            prof.FixedEngine ? "true" : "false",
            prof.MinEngineRating, prof.MaxEngineRating, speed_kph,
            dummy.HasJumpJets() ? "true" : "false",
            fit.JumpJetCount(),
            fit.UsesEndo() ? "true" : "false",
            armor_mat,
            fit.UsesDoubleSinks() ? "true" : "false",
            sinks.Count, sinks.Capacity, sinks.CoolingPerSecond,
            b.bHighMounts ? "true" : "false",
            b.ShieldSide < 0 ? "Left Arm/Torso" : (b.ShieldSide > 0 ? "Right Arm/Torso" : "Symmetric"),
            metrics.AlphaDamage, metrics.SustainedDps, opt_range,
            total_armor, 100.0 * metrics.FrontArmorShare, metrics.CompositeScore,
            dummy.YawAxis.TorsoLimit, dummy.YawAxis.TorsoRate,
            dummy.YawAxis.ArmLimit, dummy.YawAxis.ArmRate);

        // Mounted weapons array
        std::fprintf(f, "      \"mounts\": [");
        bool first_m = true;
        for (int m = 0; m < Armory::SocketCount; ++m)
        {
            const auto* w = fit.WeaponAt(m);
            if (!w) continue;
            const auto reg = fit.RegionForMount(m);
            int grp = 1;
            for (int g = 1; g <= TimberWolf::GroupCount; ++g)
                if (b.Groups.Has(m, g)) { grp = g; break; }
            std::fprintf(f, "%s{\"mount\": %d, \"section\": \"%s\", \"weapon\": \"%s\", \"group\": %d, \"tons\": %.1f}",
                first_m ? "" : ", ", m, TimberWolf::MountLocation(reg), w->Name, grp, w->Tons);
            first_m = false;
        }
        std::fprintf(f, "],\n");

        // Ammo array
        static constexpr const char* AmmoNames[] = {
            "MG", "LRM", "AMS", "IS Gauss", "SRM", "Clan Gauss", "AC/5", "AC/10", "AC/20", "Half MG", "LB 10-X", "UAC/5", "AC/2", "IS Streak SRM", "Clan Streak SRM",
            "UAC/2", "UAC/10", "UAC/20", "C-UAC/2", "C-UAC/5", "C-UAC/10", "C-UAC/20", "Half C-UAC/10", "Half C-UAC/5",
            "NARC", "NARC (half-ton)", "SRM + ART", "SRM + ART (half-ton)", "LRM + ART",
            "LRM + ART (half-ton)", "LB 2-X", "LB 2-X (half-ton)", "RAC/2", "RAC/2 (half-ton)",
            "RAC/5", "RAC/5 (half-ton)", "HEAVY MG", "HEAVY MG (half-ton)", "MRM40",
            "MRM40 (half-ton)", "C-LB 2-X", "C-LB 2-X (half-ton)", "C-LB 5-X", "C-LB 5-X (half-ton)",
            "C-LB 10-X", "C-LB 10-X (half-ton)", "C-LB 20-X", "C-LB 20-X (half-ton)", "C-LRM + ART",
            "C-LRM + ART (half-ton)", "C-SRM + ART", "C-SRM + ART (half-ton)", "C-NARC", "C-NARC (half-ton)",
            "C-LIGHT MG", "C-LIGHT MG (half-ton)", "C-HEAVY MG", "C-HEAVY MG (half-ton)", "C-ATM",
            "C-ATM (half-ton)"
        };
        std::fprintf(f, "      \"ammo\": [");
        bool first_a = true;
        for (std::size_t ak = 0; ak < Armory::AmmoTypes.size(); ++ak)
        {
            const auto kind = Armory::AmmoTypes[ak];
            if (!fit.OffersAmmo(kind)) continue;
            int bins = 0;
            for (const auto r : MechChassis::AllRegions) bins += fit.AmmoBins(r, kind);
            if (bins <= 0) continue;
            const int rounds = bins * fit.BinCapacity(kind);
            const double tons = bins * fit.BinTons(kind);
            const char* aname = ak < std::size(AmmoNames) ? AmmoNames[ak] : "Ammo";
            std::fprintf(f, "%s{\"type\": \"%s\", \"bins\": %d, \"tons\": %.1f, \"rounds\": %d}",
                first_a ? "" : ", ", aname, bins, tons, rounds);
            first_a = false;
        }
        std::fprintf(f, "],\n");

        // Section armor & structure
        const auto prot = fit.FittedProtection();
        std::fprintf(f, "      \"sections\": {");
        for (std::size_t r = 0; r < MechChassis::AllRegions.size(); ++r)
        {
            const auto reg = MechChassis::AllRegions[r];
            const auto& def = prot.Regions[r];
            std::fprintf(f, "%s\"%s\": {\"front\": %d, \"rear\": %d, \"cap\": %d, \"structure\": %.0f}",
                r == 0 ? "" : ", ", TimberWolf::MountLocation(reg),
                fit.Armor(reg, false), fit.Armor(reg, true), fit.ArmorCap(reg), def.MaxStructure);
        }
        std::fprintf(f, "}\n    }%s\n", i + 1 < roster.size() ? "," : "");
    }
    std::fprintf(f, "  ]\n}\n");
    std::fclose(f);
    return 1;
}

// Keep the original 92-float C ABI usable by clients with preallocated observation buffers.
static void write_observations(const FCanyonGymHandle* h, float* out, int stride)
{
    if (!out) return;
    for (int i = 0; i < 2 * h->Sim.GetTeamSize(); ++i)
    {
        std::array<float, kObsDim> obs{};
        h->Sim.Observe(i, obs.data());
        std::copy_n(obs.begin(), stride, out + i * stride);
    }
}

static void reset_gym(FCanyonGymHandle* h, int team_size, int close_bowl, float* out, int stride)
{
    if (!h) return;
    h->Sim.ResetMatch(std::clamp(team_size, 1, 4), close_bowl != 0);
    write_observations(h, out, stride);
}

void canyon_gym_reset(FCanyonGymHandle* h, int team_size, int close_bowl, float* out_obs)
{
    reset_gym(h, team_size, close_bowl, out_obs, kLegacyObsDim);
}

void canyon_gym_reset_v2(FCanyonGymHandle* h, int team_size, int close_bowl, float* out_obs)
{
    reset_gym(h, team_size, close_bowl, out_obs, kV2ObsDim);
}

// v3 buffers are row-major. Capacity is in agents (both teams), each with 99 observations,
// four continuous controls, three discrete controls and one reward. Invalid calls leave the match untouched.
int canyon_gym_reset_v3(FCanyonGymHandle* h, int team_size, int close_bowl, float* obs, int agent_capacity)
{
    if (!h || team_size < 1 || team_size > kMaxTeamSize || agent_capacity < 2 * team_size) return -1;
    h->Sim.ResetMatch(team_size, close_bowl != 0);
    write_observations(h, obs, kObsDim);
    return 0;
}

static int step_gym(FCanyonGymHandle* h, const float* cont_actions, const int* disc_actions,
                    float* out_obs, float* out_rewards, int* out_winner, int stride)
{
    if (!h) return 1;
    const int n = static_cast<int>(h->Sim.GetMechs().size());
    if (n == 0 || !cont_actions || !disc_actions || (stride != kObsDim && n > 8)) return -1;
    std::vector<FTacticalAction> acts(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i)
    {
        acts[static_cast<std::size_t>(i)].MoveForward = cont_actions[i * 4 + 0];
        acts[static_cast<std::size_t>(i)].MoveStrafe = cont_actions[i * 4 + 1];
        acts[static_cast<std::size_t>(i)].TorsoTwist = cont_actions[i * 4 + 2];
        acts[static_cast<std::size_t>(i)].JumpJet = cont_actions[i * 4 + 3];
        acts[static_cast<std::size_t>(i)].TargetChoice = disc_actions[i * 3 + 0];
        acts[static_cast<std::size_t>(i)].AimChoice = disc_actions[i * 3 + 1];
        acts[static_cast<std::size_t>(i)].FireChoice = disc_actions[i * 3 + 2];
    }
    const auto rew = h->Sim.Step(acts);
    write_observations(h, out_obs, stride);
    if (out_rewards) std::copy_n(rew.Total.begin(), n, out_rewards);
    const bool done = h->Sim.IsDone();
    if (out_winner) *out_winner = done ? h->Sim.WinningTeam() : -1;
    return done ? 1 : 0;
}

int canyon_gym_step(FCanyonGymHandle* h, const float* cont, const int* disc, float* obs, float* rewards, int* winner)
{
    return step_gym(h, cont, disc, obs, rewards, winner, kLegacyObsDim);
}

int canyon_gym_step_v2(FCanyonGymHandle* h, const float* cont, const int* disc, float* obs, float* rewards, int* winner)
{
    return step_gym(h, cont, disc, obs, rewards, winner, kV2ObsDim);
}

int canyon_gym_step_v3(FCanyonGymHandle* h, const float* cont, const int* disc, float* obs, float* rewards,
                       int* winner, int agent_capacity)
{
    if (!h || agent_capacity < static_cast<int>(h->Sim.GetMechs().size())) return -1;
    return step_gym(h, cont, disc, obs, rewards, winner, kObsDim);
}

// --- Training bridge (v3 layout, 99 observations) ------------------------------------------------------------------------
// Everything below is additive: the functions above keep their behaviour. All buffers are row-major per agent in seat order
// (team 0 seats, then team 1), sized by agent_capacity >= the current match's agent count. Optional outputs may be NULL.
// Agents are reported whether alive or not; the alive flags say which rows a learner should use. Nothing here draws random
// numbers: with the same seed, reset and actions, every output repeats exactly (Elite gunnery as in every gym match).

int canyon_gym_critic_dim_v3() { return kCriticInputDim; }   // 115 = 99 observations + 16 globals
int canyon_gym_actor_out_dim_v3() { return kActorOutDim; }   // 16 = 4 control means (pre-tanh) + 4 target + 3 aim + 5 fire logits
int canyon_gym_cont_dim_v3() { return kContActionDim; }      // 4: forward, strafe, twist, jump
int canyon_gym_disc_dims_v3(int* out3)                       // {4, 3, 5}: target, aim, fire choices; returns 3
{
    if (out3)
    {
        out3[0] = kTargetChoices;
        out3[1] = kAimChoices;
        out3[2] = kFireChoices;
    }
    return 3;
}
int canyon_gym_agent_count(FCanyonGymHandle* h) { return h ? static_cast<int>(h->Sim.GetMechs().size()) : -1; }

// 1 when the handle's map is the real October 2017 Canyon survey, 0 when creation fell back to the generic terrain (no map path, or
// a path that failed to load), -1 for a NULL handle. Creation itself is unchanged; training wrappers should require 1.
int canyon_gym_has_survey_v3(FCanyonGymHandle* h) { return h ? (h->Map.IsLoadedFrom2017Survey() ? 1 : 0) : -1; }

static_assert(CanyonCriticInput::kInputDim == kCriticInputDim, "critic input layout must match the policy");

// The current snapshot: each agent's 115-float centralized critic input (own observation + its side's 16 globals, exactly as
// the native trainer builds it) and its alive flag (1 alive, 0 destroyed).
static void write_critic_snapshot(const FCanyonGymHandle* h, float* critic, int* alive)
{
    const int n = static_cast<int>(h->Sim.GetMechs().size());
    const auto Globals = CanyonCriticInput::CriticGlobals(h->Sim);
    std::array<float, kObsDim> obs{};
    for (int i = 0; i < n; ++i)
    {
        const auto& M = h->Sim.GetMechs()[static_cast<std::size_t>(i)];
        if (alive) alive[i] = M.Alive() ? 1 : 0;
        if (!critic) continue;
        h->Sim.Observe(i, obs.data());
        CanyonCriticInput::BuildCentralizedCriticInput(Globals[static_cast<std::size_t>(M.Team & 1)], obs.data(), critic + i * kCriticInputDim);
    }
}

// Returns the agent count, or -1 for an invalid call.
int canyon_gym_critic_inputs_v3(FCanyonGymHandle* h, float* critic_out, int* alive_out, int agent_capacity)
{
    if (!h || agent_capacity < static_cast<int>(h->Sim.GetMechs().size())) return -1;
    write_critic_snapshot(h, critic_out, alive_out);
    return static_cast<int>(h->Sim.GetMechs().size());
}

// canyon_gym_step_v3 plus the critic snapshot and alive flags before the step (the pre-action state the actions were chosen
// from) and after it. Returns 1 when the match ended, 0 while it runs, -1 for an invalid call (the match is then untouched).
int canyon_gym_step_v4(FCanyonGymHandle* h, const float* cont, const int* disc, float* obs_after, float* rewards, int* winner,
                       int agent_capacity, float* critic_before, int* alive_before, float* critic_after, int* alive_after)
{
    if (!h || !cont || !disc || agent_capacity < static_cast<int>(h->Sim.GetMechs().size()) || h->Sim.GetMechs().empty()) return -1;
    write_critic_snapshot(h, critic_before, alive_before);
    const int done = step_gym(h, cont, disc, obs_after, rewards, winner, kObsDim);
    write_critic_snapshot(h, critic_after, alive_after);
    return done;
}

static void write_action(const FTacticalAction& a, float* cont, int* disc, int i)
{
    if (cont)
    {
        cont[i * 4 + 0] = a.MoveForward;
        cont[i * 4 + 1] = a.MoveStrafe;
        cont[i * 4 + 2] = a.TorsoTwist;
        cont[i * 4 + 3] = a.JumpJet;
    }
    if (disc)
    {
        disc[i * 3 + 0] = a.TargetChoice;
        disc[i * 3 + 1] = a.AimChoice;
        disc[i * 3 + 2] = a.FireChoice;
    }
}

// The v1 scripted teacher's actions for every agent at the current state (teacher must be 1). Destroyed agents get the default
// action. Feed them straight back into canyon_gym_step_v3/v4 for teacher-flown seats. Returns the agent count or -1.
int canyon_gym_teacher_actions_v3(FCanyonGymHandle* h, int teacher, float* cont_out, int* disc_out, int agent_capacity)
{
    if (!h || teacher != 1 || agent_capacity < static_cast<int>(h->Sim.GetMechs().size())) return -1;
    const int n = static_cast<int>(h->Sim.GetMechs().size());
    for (int i = 0; i < n; ++i)
        write_action(h->Sim.GetMechs()[static_cast<std::size_t>(i)].Alive() ? FCanyonHeuristicTeacher::Decide(h->Sim, i, h->Sim.GetTime())
                                                                             : FTacticalAction{}, cont_out, disc_out, i);
    return n;
}

// --- Reference inference from a native checkpoint ----------------------------------------------------------------------
struct FCanyonPolicyHandle
{
    FNeuralPolicyWeights Weights;
};

// Strict load of a native checkpoint (magic "2017"; v1, v2 or v3 layouts are upgraded to the 99-input actor exactly as the
// game and trainer load them). NULL when the file is missing or rejected.
FCanyonPolicyHandle* canyon_policy_load(const char* checkpoint_path)
{
    if (!checkpoint_path || !*checkpoint_path) return nullptr;
    auto p = std::make_unique<FCanyonPolicyHandle>();
    if (!p->Weights.LoadBinary(checkpoint_path)) return nullptr;
    return p.release();
}

void canyon_policy_destroy(FCanyonPolicyHandle* p)
{
    delete p;
}

// The four continuous log standard deviations as stored (the stochastic policy clamps them to [-2.2, 0.3]). Returns 4 or -1.
int canyon_policy_log_std(const FCanyonPolicyHandle* p, float* out4)
{
    if (!p || !out4) return -1;
    std::copy(p->Weights.LogStd.begin(), p->Weights.LogStd.end(), out4);
    return kContActionDim;
}

// Reference forward pass for n rows. obs: n x 99. critic_in: n x 115 (needed for value). Outputs, each optional:
//   raw_actor  n x 16  the actor head as computed: 4 control means before tanh, then target, aim and fire logits
//   det_cont   n x 4   the deterministic controls: clamp(tanh(mean), -1, 1)
//   det_disc   n x 3   the deterministic categories: argmax of target, aim and fire (first index on ties)
//   value      n       the centralized critic
// These equal FNeuralPolicyWeights::Act(obs, true), ForwardActor and ForwardCritic bit for bit. Returns n or -1.
int canyon_policy_forward(const FCanyonPolicyHandle* p, int n, const float* obs, const float* critic_in, float* raw_actor,
                          float* det_cont, int* det_disc, float* value)
{
    if (!p || n < 0 || (n > 0 && !obs) || (value && !critic_in)) return -1;
    std::array<float, kActorOutDim> out{};
    for (int i = 0; i < n; ++i)
    {
        const float* o = obs + static_cast<std::size_t>(i) * kObsDim;
        if (raw_actor)
        {
            p->Weights.ForwardActor(o, out.data());
            std::copy(out.begin(), out.end(), raw_actor + static_cast<std::size_t>(i) * kActorOutDim);
        }
        if (det_cont || det_disc) write_action(p->Weights.Act(o, true), det_cont, det_disc, i);
        if (value) value[i] = p->Weights.ForwardCritic(critic_in + static_cast<std::size_t>(i) * kCriticInputDim);
    }
    return n;
}

// A frozen checkpoint's deterministic actions for every agent at the gym's current state (frozen opponents or symmetric
// self-play). Destroyed agents get the default action. Returns the agent count or -1.
int canyon_gym_policy_actions_v3(FCanyonGymHandle* h, const FCanyonPolicyHandle* p, float* cont_out, int* disc_out, int agent_capacity)
{
    if (!h || !p || agent_capacity < static_cast<int>(h->Sim.GetMechs().size())) return -1;
    const int n = static_cast<int>(h->Sim.GetMechs().size());
    std::array<float, kObsDim> obs{};
    for (int i = 0; i < n; ++i)
    {
        if (!h->Sim.GetMechs()[static_cast<std::size_t>(i)].Alive())
        {
            write_action(FTacticalAction{}, cont_out, disc_out, i);
            continue;
        }
        h->Sim.Observe(i, obs.data());
        write_action(p->Weights.Act(obs.data(), true), cont_out, disc_out, i);
    }
    return n;
}

// Token observations (CanyonTokenObservation.h, redesign item A1). tokens holds agent_capacity x token_count x token_dim
// floats and mask agent_capacity x token_count bytes, both row-major by agent. A dead agent's rows are all zero.
// Returns the agent count, or -1 for an invalid call (the buffers are then untouched).
int canyon_gym_token_count() { return kTokenCount; }
int canyon_gym_token_dim() { return kTokenDim; }
int canyon_gym_token_types() { return kTokenTypes; }
int canyon_gym_tokens_v1(FCanyonGymHandle* h, float* tokens, unsigned char* mask, int agent_capacity)
{
    if (!h || !tokens || !mask) return -1;
    const int n = static_cast<int>(h->Sim.GetMechs().size());
    if (agent_capacity < n) return -1;
    for (int i = 0; i < n; ++i)
        ObserveTokens(h->Sim, i, tokens + static_cast<std::size_t>(i) * kTokenCount * kTokenDim,
                      reinterpret_cast<uint8_t*>(mask) + static_cast<std::size_t>(i) * kTokenCount);
    return n;
}

} // extern "C"
