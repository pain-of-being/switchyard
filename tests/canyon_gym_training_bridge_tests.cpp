// The C ABI training bridge (tools/mech-ai/canyon_gym_c_api.cpp): per-agent 115-float critic inputs and alive flags before and
// after a step, reference inference from a native checkpoint (raw actor outputs, deterministic controls and categories, critic),
// frozen-policy and v1-teacher actions, the survey query, the unchanged v3 step, invalid calls, and determinism, in 8v8 and 12v12.
//
//   g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -ISource/MechPrototype tests/canyon_gym_training_bridge_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_gym_training_bridge_tests
//   /tmp/canyon_gym_training_bridge_tests      (run from the project root: the map, geometry and checkpoint paths are relative)
#include <cstdio>
#include <cstring>
#include <vector>

#include "../tools/mech-ai/canyon_gym_c_api.cpp"

namespace
{
int Failures = 0, Checks = 0;

void Check(bool bOk, const char* What)
{
    ++Checks;
    if (bOk) return;
    ++Failures;
    std::printf("  FAIL: %s\n", What);
}

template <typename T>
bool Same(const std::vector<T>& A, const std::vector<T>& B)
{
    return A.size() == B.size() && std::memcmp(A.data(), B.data(), A.size() * sizeof(T)) == 0;
}

constexpr const char* kMap = "Content/CanyonAI/canyon_tactical_map.bin";
constexpr const char* kGeometry = "Content/CanyonAI/canyon_geometry.bin";
constexpr const char* kCheckpoint = "Content/CanyonAI/pilot.bin";

// The expected critic rows, built independently of the ABI from the shared builder and the simulator.
std::vector<float> ExpectedCritic(const FCanyonArenaSim& Sim)
{
    const int N = static_cast<int>(Sim.GetMechs().size());
    std::vector<float> Out(static_cast<std::size_t>(N) * kCriticInputDim);
    const auto Globals = CanyonCriticInput::CriticGlobals(Sim);
    std::array<float, kObsDim> Obs{};
    for (int I = 0; I < N; ++I)
    {
        Sim.Observe(I, Obs.data());
        CanyonCriticInput::BuildCentralizedCriticInput(Globals[static_cast<std::size_t>(Sim.GetMechs()[static_cast<std::size_t>(I)].Team & 1)],
                                                       Obs.data(), Out.data() + static_cast<std::size_t>(I) * kCriticInputDim);
    }
    return Out;
}

// Plays one match on both a v4 handle and an independent v3 handle with identical seeds and actions: team 0 flown by the frozen
// checkpoint through canyon_gym_policy_actions_v3, team 1 by the v1 teacher through canyon_gym_teacher_actions_v3. Checks every
// bridge output against the simulator and policy each step. Returns a digest of the final observations for the repeat check.
uint64_t PlayAndCheck(int TeamSize, uint64_t Seed, FCanyonPolicyHandle* Policy, int MaxSteps)
{
    FCanyonGymHandle* A = canyon_gym_create_with_geometry(kMap, kGeometry, Seed);
    FCanyonGymHandle* B = canyon_gym_create_with_geometry(kMap, kGeometry, Seed);
    Check(A && B, "gym handles open");
    if (!A || !B) return 0;
    const int Cap = 2 * kMaxTeamSize;
    std::vector<float> ObsA(static_cast<std::size_t>(Cap) * kObsDim), ObsB(ObsA.size());
    Check(canyon_gym_reset_v3(A, TeamSize, 1, ObsA.data(), Cap) == 0 && canyon_gym_reset_v3(B, TeamSize, 1, ObsB.data(), Cap) == 0, "v3 reset");
    const int N = canyon_gym_agent_count(A);
    Check(N == 2 * TeamSize, "agent count is both teams");
    for (const auto& M : A->Sim.GetMechs())
        Check(M.Skill.AimNoiseDeg == MechBot::FSkill::Elite().AimNoiseDeg && M.Skill.ReactionTime == MechBot::FSkill::Elite().ReactionTime,
              "every seat flies with Elite gunnery");

    std::vector<float> Critic(static_cast<std::size_t>(Cap) * kCriticInputDim), Before(Critic.size()), After(Critic.size());
    std::vector<int> Alive(static_cast<std::size_t>(Cap)), AliveBefore(Alive.size()), AliveAfter(Alive.size());
    std::vector<float> Cont(static_cast<std::size_t>(Cap) * 4), PolicyCont(Cont.size()), TeacherCont(Cont.size());
    std::vector<int> Disc(static_cast<std::size_t>(Cap) * 3), PolicyDisc(Disc.size()), TeacherDisc(Disc.size());
    std::vector<float> RewA(static_cast<std::size_t>(Cap)), RewB(RewA.size());
    std::vector<float> Raw(static_cast<std::size_t>(Cap) * kActorOutDim), DetCont(Cont.size()), Value(static_cast<std::size_t>(Cap));
    std::vector<int> DetDisc(Disc.size());
    int Step = 0, Done = 0;
    bool bCriticOk = true, bAliveOk = true, bBeforeOk = true, bAfterOk = true, bTeacherOk = true, bPolicyOk = true, bForwardOk = true,
         bV3Same = true;
    for (; Step < MaxSteps && !Done; ++Step)
    {
        Check(canyon_gym_critic_inputs_v3(A, Critic.data(), Alive.data(), Cap) == N, "critic snapshot returns the agent count");
        const auto Expected = ExpectedCritic(A->Sim);
        bCriticOk &= std::memcmp(Critic.data(), Expected.data(), Expected.size() * sizeof(float)) == 0;
        for (int I = 0; I < N; ++I) bAliveOk &= Alive[static_cast<std::size_t>(I)] == (A->Sim.GetMechs()[static_cast<std::size_t>(I)].Alive() ? 1 : 0);

        canyon_gym_policy_actions_v3(A, Policy, PolicyCont.data(), PolicyDisc.data(), Cap);
        canyon_gym_teacher_actions_v3(A, 1, TeacherCont.data(), TeacherDisc.data(), Cap);
        // Reference inference on the same rows: observations are the first 99 floats of each critic row.
        std::vector<float> ObsRows(static_cast<std::size_t>(N) * kObsDim);
        for (int I = 0; I < N; ++I)
            std::copy_n(Critic.data() + static_cast<std::size_t>(I) * kCriticInputDim, kObsDim, ObsRows.data() + static_cast<std::size_t>(I) * kObsDim);
        Check(canyon_policy_forward(Policy, N, ObsRows.data(), Critic.data(), Raw.data(), DetCont.data(), DetDisc.data(), Value.data()) == N,
              "reference forward returns n");
        for (int I = 0; I < N; ++I)
        {
            const std::size_t U = static_cast<std::size_t>(I);
            const float* O = ObsRows.data() + U * kObsDim;
            std::array<float, kActorOutDim> Head{};
            Policy->Weights.ForwardActor(O, Head.data());
            const FTacticalAction Det = Policy->Weights.Act(O, true);
            bForwardOk &= std::memcmp(Head.data(), Raw.data() + U * kActorOutDim, sizeof(Head)) == 0 &&
                          DetCont[U * 4 + 0] == Det.MoveForward && DetCont[U * 4 + 1] == Det.MoveStrafe && DetCont[U * 4 + 2] == Det.TorsoTwist &&
                          DetCont[U * 4 + 3] == Det.JumpJet && DetDisc[U * 3 + 0] == Det.TargetChoice && DetDisc[U * 3 + 1] == Det.AimChoice &&
                          DetDisc[U * 3 + 2] == Det.FireChoice &&
                          Value[U] == Policy->Weights.ForwardCritic(Critic.data() + U * kCriticInputDim);
            if (!Alive[U]) continue;
            const FTacticalAction T = FCanyonHeuristicTeacher::Decide(A->Sim, I, A->Sim.GetTime());
            bTeacherOk &= TeacherCont[U * 4 + 0] == T.MoveForward && TeacherCont[U * 4 + 1] == T.MoveStrafe &&
                          TeacherCont[U * 4 + 2] == T.TorsoTwist && TeacherCont[U * 4 + 3] == T.JumpJet && TeacherDisc[U * 3 + 0] == T.TargetChoice &&
                          TeacherDisc[U * 3 + 1] == T.AimChoice && TeacherDisc[U * 3 + 2] == T.FireChoice;
            bPolicyOk &= std::memcmp(&PolicyCont[U * 4], &DetCont[U * 4], 4 * sizeof(float)) == 0 &&
                         std::memcmp(&PolicyDisc[U * 3], &DetDisc[U * 3], 3 * sizeof(int)) == 0;
        }
        for (int I = 0; I < N; ++I)
        {
            const std::size_t U = static_cast<std::size_t>(I);
            const bool bTeam0 = I < TeamSize;
            std::copy_n(&(bTeam0 ? PolicyCont : TeacherCont)[U * 4], 4, &Cont[U * 4]);
            std::copy_n(&(bTeam0 ? PolicyDisc : TeacherDisc)[U * 3], 3, &Disc[U * 3]);
        }
        int WinA = -2, WinB = -2;
        Done = canyon_gym_step_v4(A, Cont.data(), Disc.data(), ObsA.data(), RewA.data(), &WinA, Cap, Before.data(), AliveBefore.data(),
                                  After.data(), AliveAfter.data());
        const int DoneB = canyon_gym_step_v3(B, Cont.data(), Disc.data(), ObsB.data(), RewB.data(), &WinB, Cap);
        bBeforeOk &= std::memcmp(Before.data(), Critic.data(), static_cast<std::size_t>(N) * kCriticInputDim * sizeof(float)) == 0 &&
                     std::memcmp(AliveBefore.data(), Alive.data(), static_cast<std::size_t>(N) * sizeof(int)) == 0;
        const auto Now = ExpectedCritic(A->Sim);
        bAfterOk &= std::memcmp(After.data(), Now.data(), Now.size() * sizeof(float)) == 0;
        for (int I = 0; I < N; ++I) bAfterOk &= AliveAfter[static_cast<std::size_t>(I)] == (A->Sim.GetMechs()[static_cast<std::size_t>(I)].Alive() ? 1 : 0);
        // The v4 step is the v3 step: identical observations, rewards, winner and done flag on the independent handle.
        bV3Same &= Done == DoneB && WinA == WinB &&
                   std::memcmp(ObsA.data(), ObsB.data(), static_cast<std::size_t>(N) * kObsDim * sizeof(float)) == 0 &&
                   std::memcmp(RewA.data(), RewB.data(), static_cast<std::size_t>(N) * sizeof(float)) == 0;
        // The observations after the step are the first 99 floats of each "after" critic row.
        for (int I = 0; I < N; ++I)
            bAfterOk &= std::memcmp(ObsA.data() + static_cast<std::size_t>(I) * kObsDim, After.data() + static_cast<std::size_t>(I) * kCriticInputDim,
                                    kObsDim * sizeof(float)) == 0;
    }
    Check(bCriticOk, "critic rows equal own observation + the side's 16 globals (shared trainer builder)");
    Check(bAliveOk, "alive flags follow the simulator");
    Check(bBeforeOk, "step_v4 'before' equals the snapshot taken just before the step");
    Check(bAfterOk, "step_v4 'after' equals the snapshot after the step and holds the new observations");
    Check(bV3Same, "step_v4 leaves the v3 step's observations, rewards, winner and done flag unchanged");
    Check(bForwardOk, "reference forward equals ForwardActor, Act(deterministic) and ForwardCritic bit for bit");
    Check(bPolicyOk, "frozen-policy actions equal the reference deterministic actions");
    Check(bTeacherOk, "teacher actions equal FCanyonHeuristicTeacher::Decide");
    int Alive0 = 0, Alive1 = 0;
    for (const auto& M : A->Sim.GetMechs()) (M.Team == 0 ? Alive0 : Alive1) += M.Alive() ? 1 : 0;
    std::printf("  %dv%d seed %llu: %d steps%s, alive %d:%d\n", TeamSize, TeamSize, static_cast<unsigned long long>(Seed), Step,
                Done ? " (match over)" : "", Alive0, Alive1);
    uint64_t Digest = 1469598103934665603ull;
    for (std::size_t K = 0; K < static_cast<std::size_t>(N) * kObsDim; ++K)
    {
        uint32_t Bits = 0;
        std::memcpy(&Bits, &ObsA[K], 4);
        Digest = (Digest ^ Bits) * 1099511628211ull;
    }
    canyon_gym_destroy(A);
    canyon_gym_destroy(B);
    return Digest;
}
} // namespace

int main()
{
    Check(canyon_gym_critic_dim_v3() == 115 && canyon_gym_actor_out_dim_v3() == 16 && canyon_gym_cont_dim_v3() == 4, "dimensions");
    int Disc[3] = {};
    Check(canyon_gym_disc_dims_v3(Disc) == 3 && Disc[0] == 4 && Disc[1] == 3 && Disc[2] == 5, "discrete head sizes");

    FCanyonPolicyHandle* Policy = canyon_policy_load(kCheckpoint);
    Check(Policy != nullptr, "the stock checkpoint loads");
    if (!Policy) { std::printf("FAILED: cannot load %s (run from the project root)\n", kCheckpoint); return 1; }
    float LogStd[4] = {};
    Check(canyon_policy_log_std(Policy, LogStd) == 4 && LogStd[0] == Policy->Weights.LogStd[0], "log std is reported");
    Check(canyon_policy_load("Content/CanyonAI/no_such_checkpoint.bin") == nullptr, "a missing checkpoint is rejected");
    {
        const char* Truncated = "/tmp/canyon_bridge_truncated.bin";
        std::FILE* In = std::fopen(kCheckpoint, "rb");
        std::FILE* Out = std::fopen(Truncated, "wb");
        if (In && Out)
        {
            std::vector<char> Bytes(4096);
            const std::size_t Got = std::fread(Bytes.data(), 1, Bytes.size(), In);
            std::fwrite(Bytes.data(), 1, Got, Out);
        }
        if (In) std::fclose(In);
        if (Out) std::fclose(Out);
        Check(canyon_policy_load(Truncated) == nullptr, "a truncated checkpoint is rejected");
        std::remove(Truncated);
    }

    std::printf("8v8 and 12v12 parity\n");
    const uint64_t D8 = PlayAndCheck(8, 9101, Policy, 1200);
    const uint64_t D12 = PlayAndCheck(12, 9102, Policy, 1200);
    Check(PlayAndCheck(8, 9101, Policy, 1200) == D8 && PlayAndCheck(12, 9102, Policy, 1200) == D12, "replaying a seed repeats every observation");

    // Invalid calls leave the match untouched.
    FCanyonGymHandle* H = canyon_gym_create_with_geometry(kMap, kGeometry, 77);
    Check(canyon_gym_has_survey_v3(H) == 1, "the real survey is reported");
    FCanyonGymHandle* Generic = canyon_gym_create_with_geometry("Content/CanyonAI/no_such_map.bin", kGeometry, 77);
    Check(Generic && canyon_gym_has_survey_v3(Generic) == 0, "a map path that fails to load still creates a handle, reported as no survey");
    canyon_gym_destroy(Generic);
    Check(canyon_gym_has_survey_v3(nullptr) == -1, "a NULL handle reports -1");
    std::vector<float> Obs(static_cast<std::size_t>(2 * kMaxTeamSize) * kObsDim), Critic(static_cast<std::size_t>(2 * kMaxTeamSize) * kCriticInputDim);
    std::vector<float> Cont(static_cast<std::size_t>(2 * kMaxTeamSize) * 4, 0.f);
    std::vector<int> DiscA(static_cast<std::size_t>(2 * kMaxTeamSize) * 3, 1), Alive(static_cast<std::size_t>(2 * kMaxTeamSize));
    canyon_gym_reset_v3(H, 8, 1, Obs.data(), 2 * kMaxTeamSize);
    const double Before = H->Sim.GetTime();
    Check(canyon_gym_step_v4(H, Cont.data(), DiscA.data(), Obs.data(), nullptr, nullptr, 15, Critic.data(), Alive.data(), nullptr, nullptr) == -1 &&
          H->Sim.GetTime() == Before, "a short buffer is refused and the match does not advance");
    Check(canyon_gym_critic_inputs_v3(H, Critic.data(), Alive.data(), 15) == -1, "a short critic buffer is refused");
    Check(canyon_gym_teacher_actions_v3(H, 2, Cont.data(), DiscA.data(), 16) == -1, "only the v1 teacher is offered");
    Check(canyon_policy_forward(Policy, 1, Obs.data(), nullptr, nullptr, nullptr, nullptr, Critic.data()) == -1, "value needs critic input");
    Check(canyon_gym_step_v4(H, Cont.data(), DiscA.data(), nullptr, nullptr, nullptr, 16, nullptr, nullptr, nullptr, nullptr) == 0 &&
          H->Sim.GetTime() > Before, "every v4 output is optional");
    // The legacy 92-float ABI still runs a 2v2.
    std::vector<float> Legacy(4 * kLegacyObsDim);
    canyon_gym_reset(H, 2, 1, Legacy.data());
    int Winner = -2;
    Check(canyon_gym_step(H, Cont.data(), DiscA.data(), Legacy.data(), nullptr, &Winner) == 0, "the legacy ABI still steps");
    canyon_gym_destroy(H);
    canyon_policy_destroy(Policy);

    std::printf("%s: %d checks, %d failed\n", Failures ? "FAILED" : "PASSED", Checks, Failures);
    return Failures ? 1 : 0;
}
