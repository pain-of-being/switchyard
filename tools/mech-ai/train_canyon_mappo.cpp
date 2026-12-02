// 16-Core Multi-Agent PPO (MAPPO) + Behavior-Cloning Warm-Start Trainer
// for Switchyard's Curated October 2017 Canyon Network Roster.
//
// Experiment options (--output-dir, --init, --seed, --variant-percent, ...) never touch the embedded header; see PrintUsage().
// Compiles cleanly with zero external dependencies:
//   g++ -std=c++17 -O3 -march=native -pthread -ISource/MechPrototype tools/mech-ai/train_canyon_mappo.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/train_canyon_mappo

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <string>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#include "MechNeuralPilot.h"
#include "CanyonCriticInput.h"
#include "CanyonTeacherV2.h"
#include "CanyonFitTrials.h"
#include "competitive/CanyonTeamDoctrine.h"

using namespace CanyonAI2017;

namespace CanyonTrainer
{
// Every pilot on a side shares the same training-only 16 globals for this pre-action snapshot (CanyonCriticInput.h, shared with
// the C ABI gym so Python trainers build the identical critic input).
using CanyonCriticInput::FCriticGlobals;
using CanyonCriticInput::CriticGlobals;
using CanyonCriticInput::BuildCentralizedCriticInput;
static_assert(CanyonCriticInput::kInputDim == kCriticInputDim, "the shared critic input must match the policy's critic");

struct FAdamState
{
    std::vector<float> M, V;
    int Step = 0;

    void Init(std::size_t Size)
    {
        M.assign(Size, 0.f);
        V.assign(Size, 0.f);
        Step = 0;
    }

    void Update(std::vector<float>& Params, const std::vector<float>& Grad, float Lr, float WeightDecay = 1.e-5f)
    {
        ++Step;
        const float B1 = 0.9f, B2 = 0.999f, Eps = 1.e-8f;
        const float Corr1 = 1.f - std::pow(B1, static_cast<float>(Step));
        const float Corr2 = 1.f - std::pow(B2, static_cast<float>(Step));
        for (std::size_t I = 0; I < Params.size(); ++I)
        {
            float G = std::clamp(Grad[I] + WeightDecay * Params[I], -5.0f, 5.0f);
            M[I] = B1 * M[I] + (1.f - B1) * G;
            V[I] = B2 * V[I] + (1.f - B2) * G * G;
            const float MHat = M[I] / Corr1;
            const float VHat = V[I] / Corr2;
            Params[I] -= Lr * MHat / (std::sqrt(VHat) + Eps);
        }
    }
};

struct FLayerGrad
{
    std::vector<float> dW, dB;
    FAdamState AdamW, AdamB;

    void Init(const FLinearLayer& L)
    {
        dW.assign(L.W.size(), 0.f);
        dB.assign(L.B.size(), 0.f);
        AdamW.Init(L.W.size());
        AdamB.Init(L.B.size());
    }
    void Zero()
    {
        std::fill(dW.begin(), dW.end(), 0.f);
        std::fill(dB.begin(), dB.end(), 0.f);
    }
    void Step(FLinearLayer& L, float Lr)
    {
        AdamW.Update(L.W, dW, Lr);
        AdamB.Update(L.B, dB, Lr, 0.f);
    }
};

void BackwardLinear(const FLinearLayer& L, const float* X, const float* dY,
                    FLayerGrad& Grad, float* dXOut, float Scale = 1.f)
{
    for (int O = 0; O < L.OutDim; ++O)
    {
        const float Go = dY[O] * Scale;
        Grad.dB[static_cast<std::size_t>(O)] += Go;
        float* dWRow = &Grad.dW[static_cast<std::size_t>(O * L.InDim)];
        const float* WRow = &L.W[static_cast<std::size_t>(O * L.InDim)];
        for (int I = 0; I < L.InDim; ++I)
        {
            dWRow[I] += Go * X[I];
            if (dXOut) dXOut[I] += Go * WRow[I];
        }
    }
}

struct FPolicyOptimizer
{
    FLayerGrad AL1, AL2, AHead;
    FLayerGrad CL1, CL2, CHead;

    explicit FPolicyOptimizer(const FNeuralPolicyWeights& P)
    {
        AL1.Init(P.ActorL1);
        AL2.Init(P.ActorL2);
        AHead.Init(P.ActorHead);
        CL1.Init(P.CriticL1);
        CL2.Init(P.CriticL2);
        CHead.Init(P.CriticHead);
    }

    void ZeroActor() { AL1.Zero(); AL2.Zero(); AHead.Zero(); }

    // Adds another optimizer's accumulated gradients (a worker's share of a minibatch) to this one.
    static void Add(FLayerGrad& To, const FLayerGrad& From)
    {
        for (std::size_t I = 0; I < To.dW.size(); ++I) To.dW[I] += From.dW[I];
        for (std::size_t I = 0; I < To.dB.size(); ++I) To.dB[I] += From.dB[I];
    }
    void AddGradients(const FPolicyOptimizer& From, bool bActor)
    {
        if (bActor) { Add(AL1, From.AL1); Add(AL2, From.AL2); Add(AHead, From.AHead); }
        Add(CL1, From.CL1); Add(CL2, From.CL2); Add(CHead, From.CHead);
    }
    void ZeroCritic() { CL1.Zero(); CL2.Zero(); CHead.Zero(); }

    void StepActor(FNeuralPolicyWeights& P, float Lr)
    {
        AL1.Step(P.ActorL1, Lr);
        AL2.Step(P.ActorL2, Lr);
        AHead.Step(P.ActorHead, Lr);
    }

    void StepCritic(FNeuralPolicyWeights& P, float Lr)
    {
        CL1.Step(P.CriticL1, Lr);
        CL2.Step(P.CriticL2, Lr);
        CHead.Step(P.CriticHead, Lr);
    }

    void BackpropActorFromOutGrad(const FNeuralPolicyWeights& P, const float* Obs,
                                  const float* H1, const float* H2, const float* dOut, float Scale)
    {
        std::array<float, kHiddenDim> dH2{}, dH1{};
        BackwardLinear(P.ActorHead, H2, dOut, AHead, dH2.data(), Scale);
        for (int I = 0; I < kHiddenDim; ++I) dH2[I] *= (1.f - H2[I] * H2[I]);
        BackwardLinear(P.ActorL2, H1, dH2.data(), AL2, dH1.data(), 1.f);
        for (int I = 0; I < kHiddenDim; ++I) dH1[I] *= (1.f - H1[I] * H1[I]);
        BackwardLinear(P.ActorL1, Obs, dH1.data(), AL1, nullptr, 1.f);
    }

    void BackpropCritic(const FNeuralPolicyWeights& P, const float* CObs,
                        const float* H1, const float* H2, float dVal, float Scale)
    {
        std::array<float, kHiddenDim> dH2{}, dH1{};
        BackwardLinear(P.CriticHead, H2, &dVal, CHead, dH2.data(), Scale);
        for (int I = 0; I < kHiddenDim; ++I) dH2[I] *= (1.f - H2[I] * H2[I]);
        BackwardLinear(P.CriticL2, H1, dH2.data(), CL2, dH1.data(), 1.f);
        for (int I = 0; I < kHiddenDim; ++I) dH1[I] *= (1.f - H1[I] * H1[I]);
        BackwardLinear(P.CriticL1, CObs, dH1.data(), CL1, nullptr, 1.f);
    }
};

// ---------------------------------------------------------------------------------------------------------------------
// Training data. A transition exists ONLY for an agent that was alive when it chose its action. The step in which the
// agent dies is kept (its action, reward and terminal flag); nothing is recorded afterwards. Observation, critic input
// and value are all captured BEFORE Sim.Step so the critic snapshot matches the state the action was taken in.
// ---------------------------------------------------------------------------------------------------------------------
struct FTransition
{
    std::array<float, kObsDim> Obs{};
    std::array<float, kCriticInputDim> CriticObs{};
    FTacticalAction Action{};
    float OldLogProb = 0.f;
    float Reward = 0.f;
    float Value = 0.f;
    float Advantage = 0.f;
    float Return = 0.f;
    bool bTerminal = false;     // agent died this step, or the match ended (elimination or scored time limit)
    int Agent = -1;
    int StepIndex = 0;
};

struct FEpisodeOut
{
    std::vector<FTransition> Trans; // agent-major, step ascending
    int NumMechs = 0;
    int Steps = 0;
    bool bTimedOut = false;         // ended on the time limit (a scored outcome, so still terminal for returns)
    int Fits = 0;                   // participating fits at reset
    int VariantFits = 0;            // of those, fits that are variants rather than parent builds
    int WinningTeam = -1;
    std::array<int, kMaxMechs> DeathStep{}; // step index of the agent's final (fatal) action, -1 if it survived
    double RewardSum = 0.;
};

enum class EStream : uint64_t { Bc = 1, Ppo = 2, Val = 3, Test = 4, PpoRoll = 12 };
constexpr int kBcEpisodeBase = 0;
constexpr int kPpoEpisodeBase = 1000000;
constexpr int kValEpisodeBase = 4000000;
constexpr int kTestEpisodeBase = 5000000;
constexpr int kMaxPpoEpisodeSpan = 2500000;

uint64_t Mix64(uint64_t X)
{
    X += 0x9E3779B97F4A7C15ull;
    X = (X ^ (X >> 30)) * 0xBF58476D1CE4E5B9ull;
    X = (X ^ (X >> 27)) * 0x94D049BB133111EBull;
    return X ^ (X >> 31);
}

uint64_t SeedFor(uint64_t Base, EStream Stream, uint64_t Episode)
{
    return Mix64(Mix64(Mix64(Base) ^ (static_cast<uint64_t>(Stream) * 0xD1B54A32D192ED03ull)) ^ Episode);
}

int CountAlive(const FCanyonArenaSim& Sim, int Team)
{
    int N = 0;
    for (const auto& M : Sim.GetMechs()) if (M.Team == Team && M.Alive()) ++N;
    return N;
}

template <typename Fn>
void ParallelFor(int Count, int Threads, Fn&& Work)
{
    std::atomic<int> Next{0};
    auto Body = [&]()
    {
        for (;;)
        {
            const int I = Next.fetch_add(1);
            if (I >= Count) break;
            Work(I);
        }
    };
    const int T = std::max(1, std::min(Threads, Count));
    std::vector<std::thread> Workers;
    for (int K = 1; K < T; ++K) Workers.emplace_back(Body);
    Body();
    for (auto& W : Workers) W.join();
}

int RolloutSize(int Requested, int Episode)
{
    return Requested > 0 ? Requested : (Episode % 2 == 0 ? 8 : 12);
}

// The command layer one team flies on. V2 is the v2 motor tactics (CanyonTacticsV2.inl); V2NoJink is the same without the jink
// override, for an actor that chooses its own strafe side.
enum class EMotor { V1, V2, V2NoJink };

bool ParseMotor(const std::string& Text, EMotor& Out)
{
    if (Text == "v1") Out = EMotor::V1;
    else if (Text == "v2") Out = EMotor::V2;
    else if (Text == "v2-nojink") Out = EMotor::V2NoJink;
    else return false;
    return true;
}

const char* MotorName(EMotor M) { return M == EMotor::V1 ? "v1" : M == EMotor::V2 ? "v2" : "v2-nojink"; }

void SetMotor(FCanyonArenaSim& Sim, int Team, EMotor Motor, const FCanyonDoctrine& Doctrine)
{
    const std::size_t T = static_cast<std::size_t>(Team & 1);
    Sim.TacticsV2[T] = Motor != EMotor::V1;
    Sim.Doctrine[T] = Doctrine;
    if (Motor == EMotor::V2NoJink) Sim.Doctrine[T].bMotorJink = false;
}

// How behaviour-cloning data is collected. The defaults are the original trainer: the v1 teacher flies both sides on the v1
// command layer and its own decisions are the labels.
struct FBcOptions
{
    int Teacher = 1;            // which scripted pilot labels: 1 = FCanyonHeuristicTeacher, 2 = FCanyonTeacherV2
    FCanyonDoctrine Doctrine;   // the v2 teacher's doctrine, also given to any v2 command layer
    // Matched collection. This actor flies and the teacher only labels, so the visited states do not depend on the teacher:
    // two runs that differ only in Teacher record bit-identical observations, rewards and returns. In half of the episodes
    // the actor flies both sides; in the other half it flies one side (alternating, independent of format and layout) against
    // the v1 teacher, which is the opponent in every arm. Only states of mechs the actor flies are recorded.
    const FNeuralPolicyWeights* Rollout = nullptr;
    EMotor Motors[2] = {EMotor::V1, EMotor::V1}; // matched collection: command layer of team 0 and team 1, the same in every arm
    EMotor PolicyMotor = EMotor::V1;             // relabelling: command layer of the side the student flies
};

// What the labels depend on that the 99-input observation does not carry. Counted over recorded states.
struct FBcAudit
{
    long long Samples = 0;
    // The teacher is asked again with only its explicit clock argument moved by half a v1 jink period. Tracks, ages and every
    // other input are unchanged, so any difference is a decision keyed to the match clock (or seat index through it).
    long long ClockChanged = 0, ClockTarget = 0, ClockAim = 0, ClockFire = 0;
    double ClockAbs[4] = {0., 0., 0., 0.}; // mean |change| of forward, strafe, twist, jump
    // Where the enemy the label is about appears in the observation: as its primary contact, as its secondary contact, or not
    // at all (then range, aim and fire labels concern something the actor cannot see in its input).
    long long WithTarget = 0, TargetPrimary = 0, TargetSecondary = 0, TargetUnshown = 0;

    void Add(const FBcAudit& O)
    {
        Samples += O.Samples; ClockChanged += O.ClockChanged; ClockTarget += O.ClockTarget; ClockAim += O.ClockAim; ClockFire += O.ClockFire;
        for (int C = 0; C < 4; ++C) ClockAbs[C] += O.ClockAbs[C];
        WithTarget += O.WithTarget; TargetPrimary += O.TargetPrimary; TargetSecondary += O.TargetSecondary; TargetUnshown += O.TargetUnshown;
    }
};

FTacticalAction TeacherLabel(const FCanyonArenaSim& Sim, int Index, int Teacher, double Clock)
{
    return Teacher == 2 ? FCanyonTeacherV2::Decide(Sim, Index, Clock) : FCanyonHeuristicTeacher::Decide(Sim, Index, Clock);
}

void AuditLabel(const FCanyonArenaSim& Sim, int Index, int Teacher, const FTacticalAction& Label, const float* Obs, FBcAudit& Audit)
{
    constexpr double HalfJinkPeriod = 6.98; // pi / 0.45: the v1 strafe side flips after this long
    ++Audit.Samples;
    const FTacticalAction Later = TeacherLabel(Sim, Index, Teacher, Sim.GetTime() + HalfJinkPeriod);
    const float Before[4] = {Label.MoveForward, Label.MoveStrafe, Label.TorsoTwist, Label.JumpJet};
    const float After[4] = {Later.MoveForward, Later.MoveStrafe, Later.TorsoTwist, Later.JumpJet};
    bool bChanged = Later.TargetChoice != Label.TargetChoice || Later.AimChoice != Label.AimChoice || Later.FireChoice != Label.FireChoice;
    for (int C = 0; C < 4; ++C)
    {
        Audit.ClockAbs[C] += std::abs(After[C] - Before[C]);
        bChanged |= After[C] != Before[C];
    }
    Audit.ClockChanged += bChanged;
    Audit.ClockTarget += Later.TargetChoice != Label.TargetChoice;
    Audit.ClockAim += Later.AimChoice != Label.AimChoice;
    Audit.ClockFire += Later.FireChoice != Label.FireChoice;

    const auto& Self = Sim.GetMechs()[static_cast<std::size_t>(Index)];
    if (!Self.ReactorOnline()) return;
    const int Target = Sim.SelectTargetForAction(Self, Label.TargetChoice, Sim.AlliedFocusTarget(Self));
    if (Target < 0) return;
    ++Audit.WithTarget;
    // The observation gives each contact's range and bearing off the torso; compare them with the label's enemy.
    const FVec Rel = Self.DelayedEnemyPos[static_cast<std::size_t>(Target)] - Self.Position;
    const float Bearing = static_cast<float>(DeltaAngle(Self.LegYaw + Self.TorsoYaw, YawOf(Rel)) / 180.0);
    const float PrimaryRange = static_cast<float>(std::clamp(std::max(100., Length2D(Rel)) / 100000.0, 0., 1.5));
    const float SecondaryRange = static_cast<float>(std::clamp(Length2D(Rel) / 100000.0, 0., 1.5));
    auto Same = [](float A, float B) { return std::abs(A - B) < 1.e-4f; };
    constexpr int Primary = 67, Secondary = 84; // first index of each contact block in the observation
    if (Same(Obs[Primary + 4], PrimaryRange) && Same(Obs[Primary + 5], Bearing)) ++Audit.TargetPrimary;
    else if (Obs[Secondary + 7] != 0.f && Same(Obs[Secondary + 2], SecondaryRange) && Same(Obs[Secondary + 3], Bearing)) ++Audit.TargetSecondary;
    else ++Audit.TargetUnshown;
}

// Record the expert action on each observed state. In relabelling mode, the fixed student
// drives one side in three quarters of the layout pairs. Critic returns follow the actions actually flown.
// Options chooses the labelling teacher and the matched collection (see FBcOptions); Audit, when given, counts what the labels
// depend on outside the observation. With neither, this is the original collection.
void CollectBcEpisode(const FCanyonMap& Map, const FCanyonFitPool& Pool, int TeamSize, uint64_t BaseSeed,
                      int EpisodeNo, FEpisodeOut& Out, const FNeuralPolicyWeights* Student = nullptr, int VariantPercent = 0,
                      const FMatchApproachPrior* Prior = nullptr, FDoctrineStats* Stats = nullptr,
                      const FBcOptions* Options = nullptr, FBcAudit* Audit = nullptr)
{
    Out = FEpisodeOut{};
    Out.DeathStep.fill(-1);
    const FBcOptions DefaultOptions;
    const FBcOptions& O = Options ? *Options : DefaultOptions;
    const bool bMatched = O.Rollout != nullptr;
    const uint64_t Seed = SeedFor(BaseSeed, EStream::Bc, static_cast<uint64_t>(EpisodeNo));
    FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
    const bool bClose = TeamSize >= 8 ? (EpisodeNo / 2) % 2 == 0 : (EpisodeNo % 4) != 0;
    ResetTrainingMatch(Sim, Pool, TeamSize, bClose, kBcEpisodeBase + EpisodeNo, VariantPercent, Seed);

    const int N = static_cast<int>(Sim.GetMechs().size());
    Out.NumMechs = N;
    std::vector<std::vector<FTransition>> Seq(static_cast<std::size_t>(N));
    std::vector<FTacticalAction> Acts(static_cast<std::size_t>(N));
    std::vector<std::array<float, kObsDim>> Obs(static_cast<std::size_t>(N));
    std::vector<std::array<float, kCriticInputDim>> CObs(static_cast<std::size_t>(N));
    std::vector<char> bActive(static_cast<std::size_t>(N), 0);

    std::vector<FTacticalAction> Labels(static_cast<std::size_t>(N));
    std::array<FRoleMemory, kMaxMechs> RoleMemory{};
    const int StudentTeam = !bMatched && Student && (EpisodeNo / 2) % 4 != 0 ? (EpisodeNo / 4) % 2 : -1;
    // Matched collection: -1 = the rollout actor flies both sides, otherwise the one side it flies against the v1 teacher.
    // Episodes come in blocks of eight: four with the actor on both sides, then four with it on one side, each four covering
    // both formats (mixed mode) and both layouts. The single side alternates per block, so it is independent of format and
    // layout and every combination is flown from both seats over sixteen episodes.
    const int ActorTeam = bMatched && (EpisodeNo / 4) % 2 != 0 ? (EpisodeNo / 8) % 2 : -1;
    auto FlownByActor = [&](int Team) { return bMatched && (ActorTeam < 0 || Team == ActorTeam); };

    // Command layers. The original collection (v1 teacher, no rollout actor, student on the v1 layer) touches nothing here.
    if (bMatched)
        for (int Team = 0; Team < 2; ++Team) SetMotor(Sim, Team, O.Motors[Team], O.Doctrine);
    else
        for (int Team = 0; Team < 2; ++Team)
        {
            const EMotor Motor = Team == StudentTeam ? O.PolicyMotor : (O.Teacher == 2 ? EMotor::V2 : EMotor::V1);
            if (Motor != EMotor::V1) SetMotor(Sim, Team, Motor, O.Doctrine);
        }
    // The v2 teacher reads its doctrine from the simulator. While it labels, both teams carry the labelling doctrine, so its
    // labels never depend on which command layer the recorded pilot happens to be flying on; the flying doctrines are put
    // back before the step. The v1 teacher, the actors and the observation read no doctrine.
    const std::array<FCanyonDoctrine, 2> FlyingDoctrine = Sim.Doctrine;
    const bool bSwapDoctrine = O.Teacher == 2;

    int Step = 0;
    while (!Sim.IsDone())
    {
        const auto Globals = CriticGlobals(Sim);
        if (bSwapDoctrine) Sim.Doctrine = {O.Doctrine, O.Doctrine};
        for (int I = 0; I < N; ++I)
        {
            const std::size_t U = static_cast<std::size_t>(I);
            const int Team = Sim.GetMechs()[U].Team;
            bActive[U] = Sim.GetMechs()[U].Alive() ? 1 : 0;
            if (!bActive[U]) continue;
            Sim.Observe(I, Obs[U].data());
            BuildCentralizedCriticInput(Globals[Team], Obs[U].data(), CObs[U].data());
            if (bMatched && !FlownByActor(Team))
            {
                // The fixed opponent of every arm: never recorded, never labelled.
                Acts[U] = FCanyonHeuristicTeacher::Decide(Sim, I, Sim.GetTime());
                bActive[U] = 0;
                continue;
            }
            Labels[U] = TeacherLabel(Sim, I, O.Teacher, Sim.GetTime());
            if (Prior && Stats && O.Teacher == 1 && !bMatched) CoachTeamMove(Sim, I, *Prior, RoleMemory[U], Labels[U], *Stats);
            if (Audit) AuditLabel(Sim, I, O.Teacher, Labels[U], Obs[U].data(), *Audit);
            Acts[U] = bMatched ? O.Rollout->Act(Obs[U].data(), true) :
                      Student && Team == StudentTeam ? Student->Act(Obs[U].data(), true) : Labels[U];
        }
        if (bSwapDoctrine) Sim.Doctrine = FlyingDoctrine;
        const auto Rew = Sim.Step(Acts);
        const bool bDone = Sim.IsDone();
        for (int I = 0; I < N; ++I)
        {
            const std::size_t U = static_cast<std::size_t>(I);
            if (!bActive[U]) continue;
            const bool bAliveNow = Sim.GetMechs()[U].Alive();
            FTransition Tr{};
            Tr.Obs = Obs[U];
            Tr.CriticObs = CObs[U];
            Tr.Action = Labels[U];
            Tr.Reward = Rew.Total[I];
            Tr.bTerminal = !bAliveNow || bDone;
            Tr.Agent = I;
            Tr.StepIndex = Step;
            if (!bAliveNow) Out.DeathStep[U] = Step;
            Out.RewardSum += Rew.Total[I];
            Seq[U].push_back(Tr);
        }
        ++Step;
    }
    Out.Steps = Step;
    Out.bTimedOut = CountAlive(Sim, 0) > 0 && CountAlive(Sim, 1) > 0;
    Out.WinningTeam = Sim.WinningTeam();

    for (int I = 0; I < N; ++I)
    {
        auto& S = Seq[static_cast<std::size_t>(I)];
        float Ret = 0.f;
        for (int K = static_cast<int>(S.size()) - 1; K >= 0; --K)
        {
            Ret = S[static_cast<std::size_t>(K)].Reward + 0.99f * Ret;
            S[static_cast<std::size_t>(K)].Return = Ret;
        }
        Out.Trans.insert(Out.Trans.end(), S.begin(), S.end());
    }
}

// One MAPPO episode. Team 0 is always the learner. Opponent mode: 50% self-play (both teams learn), 30% past league
// checkpoint, 20% heuristic teacher; only learner-controlled agents produce transitions.
void CollectPpoEpisode(const FCanyonMap& Map, const FCanyonFitPool& Pool, const FNeuralPolicyWeights& Policy,
                       const std::vector<FNeuralPolicyWeights>& League, int TeamSize, int VariantPercent,
                       uint64_t BaseSeed, int EpisodeNo, FEpisodeOut& Out, EMotor PolicyMotor = EMotor::V1,
                       const FCanyonDoctrine* Doctrine = nullptr)
{
    Out = FEpisodeOut{};
    Out.DeathStep.fill(-1);
    const uint64_t Seed = SeedFor(BaseSeed, EStream::Ppo, static_cast<uint64_t>(EpisodeNo));
    FRandom Rng(SeedFor(BaseSeed, EStream::PpoRoll, static_cast<uint64_t>(EpisodeNo)));
    const double ModeRoll = Rng.Uniform();
    const int OppMode = ModeRoll < 0.50 ? 0 : (ModeRoll < 0.80 ? 1 : 2);
    const FNeuralPolicyWeights& PastPolicy = League[Rng.Next() % League.size()];

    FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
    const bool bClose = TeamSize >= 8 ? (EpisodeNo / 2) % 2 == 0 : (EpisodeNo % 5) != 0;
    Out.VariantFits = ResetTrainingMatch(Sim, Pool, TeamSize, bClose, EpisodeNo, VariantPercent, Seed);
    // Every side an actor flies (the learner, a past checkpoint) uses the policy's command layer; the v1 teacher keeps v1.
    if (PolicyMotor != EMotor::V1)
        for (int Team = 0; Team < 2; ++Team)
            if (Team == 0 || OppMode != 2) SetMotor(Sim, Team, PolicyMotor, Doctrine ? *Doctrine : FCanyonDoctrine{});

    const int N = static_cast<int>(Sim.GetMechs().size());
    Out.NumMechs = N;
    Out.Fits = N;
    std::vector<std::vector<FTransition>> Seq(static_cast<std::size_t>(N));
    std::vector<FTacticalAction> Acts(static_cast<std::size_t>(N));
    std::vector<std::array<float, kObsDim>> Obs(static_cast<std::size_t>(N));
    std::vector<std::array<float, kCriticInputDim>> CObs(static_cast<std::size_t>(N));
    std::vector<float> LogProbs(static_cast<std::size_t>(N), 0.f), Values(static_cast<std::size_t>(N), 0.f);
    std::vector<char> bActive(static_cast<std::size_t>(N), 0), bLearner(static_cast<std::size_t>(N), 0);

    int Step = 0;
    while (!Sim.IsDone())
    {
        const auto Globals = CriticGlobals(Sim);
        for (int I = 0; I < N; ++I)
        {
            const std::size_t U = static_cast<std::size_t>(I);
            const auto& Mech = Sim.GetMechs()[U];
            bActive[U] = Mech.Alive() ? 1 : 0;
            bLearner[U] = 0;
            if (!bActive[U]) continue;
            Sim.Observe(I, Obs[U].data());
            BuildCentralizedCriticInput(Globals[Sim.GetMechs()[U].Team], Obs[U].data(), CObs[U].data());

            if (Mech.Team == 0 || OppMode == 0)
            {
                bLearner[U] = 1;
                Acts[U] = Policy.Act(Obs[U].data(), false, &Rng, &LogProbs[U]);
                Values[U] = Policy.ForwardCritic(CObs[U].data());
            }
            else if (OppMode == 1)
                Acts[U] = PastPolicy.Act(Obs[U].data(), false, &Rng);
            else
                Acts[U] = FCanyonHeuristicTeacher::Decide(Sim, I, Sim.GetTime());
        }

        const auto Rew = Sim.Step(Acts);
        const bool bDone = Sim.IsDone();
        for (int I = 0; I < N; ++I)
        {
            const std::size_t U = static_cast<std::size_t>(I);
            if (!bActive[U] || !bLearner[U]) continue;
            const bool bAliveNow = Sim.GetMechs()[U].Alive();
            FTransition Tr{};
            Tr.Obs = Obs[U];
            Tr.CriticObs = CObs[U];
            Tr.Action = Acts[U];
            Tr.OldLogProb = LogProbs[U];
            Tr.Reward = Rew.Total[I];
            Tr.Value = Values[U];
            Tr.bTerminal = !bAliveNow || bDone;
            Tr.Agent = I;
            Tr.StepIndex = Step;
            if (!bAliveNow) Out.DeathStep[U] = Step;
            Out.RewardSum += Rew.Total[I];
            Seq[U].push_back(Tr);
        }
        ++Step;
    }
    Out.Steps = Step;
    Out.bTimedOut = CountAlive(Sim, 0) > 0 && CountAlive(Sim, 1) > 0;
    Out.WinningTeam = Sim.WinningTeam();

    // GAE(gamma=0.99, lambda=0.95). A sequence only holds consecutive live steps, so every non-final entry has a real
    // successor. The final entry is always terminal (death, elimination, or the scored time limit) and bootstraps 0.
    for (int I = 0; I < N; ++I)
    {
        auto& S = Seq[static_cast<std::size_t>(I)];
        float LastGae = 0.f;
        for (int K = static_cast<int>(S.size()) - 1; K >= 0; --K)
        {
            auto& Tr = S[static_cast<std::size_t>(K)];
            const bool bLast = K + 1 == static_cast<int>(S.size());
            const float NextVal = bLast ? 0.f : S[static_cast<std::size_t>(K + 1)].Value;
            const float Delta = Tr.Reward + 0.99f * NextVal - Tr.Value;
            LastGae = Delta + (bLast ? 0.f : 0.99f * 0.95f * LastGae);
            Tr.Advantage = LastGae;
            Tr.Return = LastGae + Tr.Value;
        }
        Out.Trans.insert(Out.Trans.end(), S.begin(), S.end());
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Evaluation. A set is a fixed list of (layout, pair) matches; each match is played twice from the SAME reset, once with
// the policy on team 0 and once on team 1. Validation (checkpoint selection) and test (reporting) use disjoint seed
// streams and episode ranges, and neither depends on the iteration, so every checkpoint sees the identical set.
// ---------------------------------------------------------------------------------------------------------------------
struct FMatchResult
{
    int Result = 0; // +1 win, 0 draw, -1 loss, from the policy's point of view
    double Dealt = 0., Taken = 0., Focus = 0., Friendly = 0.;
};

struct FLayoutStats
{
    int Matches = 0, Wins = 0, Losses = 0, Draws = 0;
    double Dealt = 0., Taken = 0., Focus = 0., Friendly = 0.;
    double Score = 0.; // (W + D/2)/M + 0.1 * mean((dealt-taken)/(dealt+taken)), both terms size-independent
};

struct FEvalReport
{
    FLayoutStats Close, Full, Eight, Twelve;
    double Score = 0.; // mean of the two layout scores
};

FMatchResult PlayEvalMatch(const FCanyonMap& Map, const FCanyonFitPool& Pool, const FNeuralPolicyWeights& Policy,
                           int TeamSize, bool bClose, int EpisodeNo, uint64_t Seed, int PolicyTeam,
                           EMotor PolicyMotor = EMotor::V1, const FCanyonDoctrine* Doctrine = nullptr)
{
    FCanyonArenaSim Sim(&Map, Seed, Pool.Builds);
    ResetTrainingMatch(Sim, Pool, TeamSize, bClose, EpisodeNo, 0, Seed, TeamSize >= 8 && PolicyTeam == 1);
    if (PolicyMotor != EMotor::V1) SetMotor(Sim, PolicyTeam, PolicyMotor, Doctrine ? *Doctrine : FCanyonDoctrine{});
    const int N = static_cast<int>(Sim.GetMechs().size());
    std::vector<FTacticalAction> Actions(static_cast<std::size_t>(N));
    std::array<float, kObsDim> Obs{};
    while (!Sim.IsDone())
    {
        for (int I = 0; I < N; ++I)
        {
            const std::size_t U = static_cast<std::size_t>(I);
            const auto& Mech = Sim.GetMechs()[U];
            if (!Mech.Alive()) continue;
            if (Mech.Team == PolicyTeam)
            {
                Sim.Observe(I, Obs.data());
                Actions[U] = Policy.Act(Obs.data(), true);
            }
            else
                Actions[U] = FCanyonHeuristicTeacher::Decide(Sim, I, Sim.GetTime());
        }
        Sim.Step(Actions);
    }
    FMatchResult R{};
    const int Win = Sim.WinningTeam();
    R.Result = Win < 0 ? 0 : (Win == PolicyTeam ? 1 : -1);
    for (const auto& M : Sim.GetMechs())
    {
        if (M.Team == PolicyTeam)
        {
            R.Dealt += M.EnemyDamageDealt;
            R.Focus += M.FocusFireDamageDealt;
            R.Friendly += M.FriendlyDamageDealt;
        }
        else
            R.Taken += M.EnemyDamageDealt;
    }
    return R;
}

FEvalReport EvaluateSet(const FCanyonMap& Map, const FCanyonFitPool& Pool, const FNeuralPolicyWeights& Policy,
                        int TeamSize, int Pairs, EStream Stream, int EpisodeBase, uint64_t BaseSeed, int Threads,
                        EMotor PolicyMotor = EMotor::V1, const FCanyonDoctrine* Doctrine = nullptr)
{
    // Both formats get the same number of close and full-map cases even with a single validation pair.
    const int JobsPerFormat = 4 * Pairs, Jobs = JobsPerFormat * (TeamSize == 0 ? 2 : 1);
    auto Size = [&](int J) { return TeamSize > 0 ? TeamSize : (J < JobsPerFormat ? 8 : 12); };
    auto Layout = [&](int J) { return (J % JobsPerFormat) / (2 * Pairs); };
    std::vector<FMatchResult> Results(static_cast<std::size_t>(Jobs));
    ParallelFor(Jobs, Threads, [&](int J)
    {
        const int Pair = (J >> 1) % Pairs;
        const int EpisodeNo = EpisodeBase + (J / JobsPerFormat) * 200000 + Layout(J) * 100000 + Pair;
        const uint64_t Seed = SeedFor(BaseSeed, Stream, static_cast<uint64_t>(EpisodeNo));
        Results[J] = PlayEvalMatch(Map, Pool, Policy, Size(J), Layout(J) == 0, EpisodeNo, Seed, J & 1, PolicyMotor, Doctrine);
    });

    FEvalReport Rep{};
    auto Add = [](FLayoutStats& L, const FMatchResult& R)
    {
        ++L.Matches;
        if (R.Result > 0) ++L.Wins; else if (R.Result < 0) ++L.Losses; else ++L.Draws;
        L.Dealt += R.Dealt; L.Taken += R.Taken; L.Focus += R.Focus; L.Friendly += R.Friendly;
        L.Score += (R.Dealt - R.Taken) / std::max(1., R.Dealt + R.Taken);
    };
    for (int J = 0; J < Jobs; ++J)
    {
        Add(Layout(J) == 0 ? Rep.Close : Rep.Full, Results[J]);
        if (Size(J) == 8) Add(Rep.Eight, Results[J]);
        if (Size(J) == 12) Add(Rep.Twelve, Results[J]);
    }
    for (auto* L : {&Rep.Close, &Rep.Full, &Rep.Eight, &Rep.Twelve})
    {
        if (!L->Matches) continue;
        const double M = L->Matches;
        L->Dealt /= M; L->Taken /= M; L->Focus /= M; L->Friendly /= M;
        L->Score = (L->Wins + .5 * L->Draws + .1 * L->Score) / M;
    }
    Rep.Score = 0.5 * (Rep.Close.Score + Rep.Full.Score);
    return Rep;
}

void PrintReport(const char* Label, const FEvalReport& R)
{
    auto One = [](const char* Name, const FLayoutStats& L)
    {
        std::printf("  %-5s %2dW-%2dL-%2dD | dmg=%.0f vs %.0f | focus=%.0f | ff=%.1f | score=%.3f\n",
                    Name, L.Wins, L.Losses, L.Draws, L.Dealt, L.Taken, L.Focus, L.Friendly, L.Score);
    };
    std::printf("[%s] score=%.4f\n", Label, R.Score);
    One("close", R.Close);
    One("full", R.Full);
    if (R.Eight.Matches) One("8v8", R.Eight);
    if (R.Twelve.Matches) One("12v12", R.Twelve);
}

// ---------------------------------------------------------------------------------------------------------------------
// Reliable output. Everything is written to <path>.tmp, verified, then renamed over the target.
// ---------------------------------------------------------------------------------------------------------------------
bool SamePolicy(const FNeuralPolicyWeights& A, const FNeuralPolicyWeights& B)
{
    auto Same = [](const FLinearLayer& X, const FLinearLayer& Y)
    { return X.InDim == Y.InDim && X.OutDim == Y.OutDim && X.W == Y.W && X.B == Y.B; };
    return Same(A.ActorL1, B.ActorL1) && Same(A.ActorL2, B.ActorL2) && Same(A.ActorHead, B.ActorHead) &&
           Same(A.CriticL1, B.CriticL1) && Same(A.CriticL2, B.CriticL2) && Same(A.CriticHead, B.CriticHead) &&
           A.LogStd == B.LogStd;
}

bool ReplaceFile(const std::string& Tmp, const std::string& Path, std::string& Err)
{
    std::error_code Ec;
    std::filesystem::rename(Tmp, Path, Ec);
    if (Ec) { Err = "rename " + Tmp + " -> " + Path + ": " + Ec.message(); return false; }
    return true;
}

bool SavePolicyVerified(const FNeuralPolicyWeights& P, const std::string& Path, std::string& Err)
{
    const std::string Tmp = Path + ".tmp";
    if (!P.SaveBinary(Tmp.c_str())) { Err = "cannot write " + Tmp; return false; }
    FNeuralPolicyWeights Check;
    if (!Check.LoadBinary(Tmp.c_str()) || !SamePolicy(P, Check))
    {
        std::remove(Tmp.c_str());
        Err = "read-back verification failed for " + Tmp;
        return false;
    }
    return ReplaceFile(Tmp, Path, Err);
}

bool WriteTextAtomic(const std::string& Path, const std::string& Text, std::string& Err)
{
    const std::string Tmp = Path + ".tmp";
    std::FILE* F = std::fopen(Tmp.c_str(), "wb");
    if (!F) { Err = "cannot open " + Tmp; return false; }
    const bool bWrote = std::fwrite(Text.data(), 1, Text.size(), F) == Text.size();
    const bool bClosed = std::fclose(F) == 0;
    if (!bWrote || !bClosed) { std::remove(Tmp.c_str()); Err = "short write to " + Tmp; return false; }
    return ReplaceFile(Tmp, Path, Err);
}

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
void Appendf(std::string& S, const char* Fmt, ...)
{
    char Buf[2048];
    std::va_list Args;
    va_start(Args, Fmt);
    const int Len = std::vsnprintf(Buf, sizeof(Buf), Fmt, Args);
    va_end(Args);
    if (Len <= 0) return;
    if (static_cast<std::size_t>(Len) < sizeof(Buf))
    {
        S.append(Buf, static_cast<std::size_t>(Len));
        return;
    }
    std::vector<char> Full(static_cast<std::size_t>(Len) + 1);
    va_start(Args, Fmt);
    std::vsnprintf(Full.data(), Full.size(), Fmt, Args);
    va_end(Args);
    S.append(Full.data(), static_cast<std::size_t>(Len));
}

std::string JsonEscape(const std::string& In)
{
    std::string Out;
    for (const char C : In)
    {
        if (C == '"' || C == '\\') { Out.push_back('\\'); Out.push_back(C); }
        else if (static_cast<unsigned char>(C) < 0x20) Out.push_back(' ');
        else Out.push_back(C);
    }
    return Out;
}

// The embedded header: weights only, same format as before, written atomically.
bool ExportEmbeddedWeightsHeader(const FNeuralPolicyWeights& P, const std::string& HeaderPath, std::string& Err)
{
    std::string Text;
    Appendf(Text,
        "#pragma once\n\n"
        "// Auto-generated trained weights for CanyonAI2017::FNeuralPolicyWeights.\n"
        "// Trained on October 2017 Canyon Network (mixed 2017 meta builds via BC + MAPPO).\n\n"
        "#include \"MechNeuralPilot.h\"\n\n"
        "namespace CanyonAI2017\n{\n"
        "inline FNeuralPolicyWeights LoadEmbeddedCanyonPolicy()\n{\n"
        "    FNeuralPolicyWeights P;\n"
        "    if (P.LoadBinary(\"Saved/CanyonAI2017/canyon_pilot_v1.bin\")) return P;\n"
        "    P.InitRandom(20171019ull);\n");
    auto WriteVec = [&](const char* Name, const std::vector<float>& V)
    {
        Appendf(Text, "    {\n        static constexpr float Data[%zu] = {", V.size());
        for (std::size_t I = 0; I < V.size(); ++I)
        {
            if (I % 12 == 0) Text += "\n            ";
            Appendf(Text, "%.6ff%s", static_cast<double>(V[I]), I + 1 < V.size() ? "," : "");
        }
        Appendf(Text, "\n        };\n        P.%s.assign(Data, Data + %zu);\n    }\n", Name, V.size());
    };
    WriteVec("ActorL1.W", P.ActorL1.W);
    WriteVec("ActorL1.B", P.ActorL1.B);
    WriteVec("ActorL2.W", P.ActorL2.W);
    WriteVec("ActorL2.B", P.ActorL2.B);
    WriteVec("ActorHead.W", P.ActorHead.W);
    WriteVec("ActorHead.B", P.ActorHead.B);
    Appendf(Text, "    P.LogStd = {%.6ff, %.6ff, %.6ff, %.6ff};\n",
            static_cast<double>(P.LogStd[0]), static_cast<double>(P.LogStd[1]),
            static_cast<double>(P.LogStd[2]), static_cast<double>(P.LogStd[3]));
    Text += "    return P;\n}\n} // namespace CanyonAI2017\n";
    return WriteTextAtomic(HeaderPath, Text, Err);
}

// ---------------------------------------------------------------------------------------------------------------------
// Arguments
// ---------------------------------------------------------------------------------------------------------------------
struct FConfig
{
    int BcEpisodes = 64;
    int BcEpochs = 8;
    bool bBcRelabel = false;
    int PpoIters = 18;
    int EpisodesPerIter = 32;
    int TeamSize = 0; // mixed 8v8 and 12v12; a positive value selects a single format
    int Threads = 1;
    int VariantPercent = 0;
    int ValPairs = 8;     // per layout; every pair is played from both sides
    int TestPairs = 16;
    int EvalEvery = 3;
    int EpisodeOffset = 0;
    uint64_t Seed = 20171019ull;
    std::string OutputDir;
    std::string InitPath;
    FMatchApproachPrior MatchPrior;
    std::string MatchPriorPath;
    // Teacher comparison (all opt-in; the defaults are the original v1 pipeline).
    int BcTeacher = 1;                 // --bc-teacher=v1|v2
    std::string BcRolloutPath;         // --bc-rollout=PATH: matched collection flown by this actor
    FNeuralPolicyWeights BcRollout;
    EMotor BcMotors[2] = {EMotor::V1, EMotor::V1}; // --bc-motors=M[,M]
    EMotor PolicyMotor = EMotor::V1;   // --policy-motor=M: command layer of sides the trained policy flies
    std::string DoctrinePath;          // --v2-doctrine=PATH
    FCanyonDoctrine Doctrine;
    int BcHoldout = 0;                 // --bc-holdout=N: every Nth BC episode is scored, not fitted
    bool bBcAudit = false;             // --bc-audit
    bool bTeacherOptions = false;      // any of the above was given
    std::string MapPath = "Content/CanyonAI/canyon_tactical_map.bin";
    std::string GeometryPath = CanyonGeometryPath;
    bool bExperiment = false; // any option that must not touch the embedded header
};

int TryInt(const char* Arg, const char* Key, long long Lo, long long Hi, int& Dst, std::string& Err)
{
    const std::size_t KeyLen = std::strlen(Key);
    if (std::strncmp(Arg, Key, KeyLen) != 0) return 0;
    const char* Text = Arg + KeyLen;
    char* End = nullptr;
    errno = 0;
    const long long V = *Text ? std::strtoll(Text, &End, 10) : 0;
    if (!*Text || errno != 0 || *End != '\0' || V < Lo || V > Hi)
    {
        Err = std::string(Key) + " expects an integer in [" + std::to_string(Lo) + ", " + std::to_string(Hi) + "], got '" + Text + "'";
        return -1;
    }
    Dst = static_cast<int>(V);
    return 1;
}

int TryString(const char* Arg, const char* Key, std::string& Dst, std::string& Err)
{
    const std::size_t KeyLen = std::strlen(Key);
    if (std::strncmp(Arg, Key, KeyLen) != 0) return 0;
    if (!Arg[KeyLen]) { Err = std::string(Key) + " expects a non-empty value"; return -1; }
    Dst = Arg + KeyLen;
    return 1;
}

void PrintUsage()
{
    std::fprintf(stderr,
        "usage: train_canyon_mappo [options]\n"
        "  legacy (writes Saved/CanyonAI2017 + embedded header):\n"
        "    --bc-episodes=N(1..900000, 64)  --iters=N(1..100000, 18)  --episodes-per-iter=N(1..4096, 32)\n"
        "    --team-size=mixed|1..12 (mixed alternates balanced 8v8 and 12v12)  --threads=1..64\n"
        "  experiment (require --output-dir; never touch the embedded header):\n"
        "    --output-dir=PATH  --init=PATH  --map=PATH  --geometry=PATH  --seed=N  --variant-percent=0..100 (PPO and relabelled BC)\n"
        "    --bc-episodes=0 (skip BC)  --iters=0 (BC-only checkpoint)  --bc-epochs=1..200 (8)\n"
        "    --team-doctrine=PATH (BC coach for team range, covered approaches and terrain trades)\n"
        "    --bc-relabel (expert corrections on frozen student rollouts, BC actor step 0.0003)\n"
        "  teacher comparison (experiment options; defaults keep the v1 pipeline exactly):\n"
        "    --bc-teacher=v1|v2 (v1)   scripted pilot whose decisions are the BC labels; v2 flies on the v2 command layer\n"
        "    --bc-rollout=PATH         matched collection: this actor flies, the teacher only labels; runs that differ only in\n"
        "                              --bc-teacher record identical states. BC actor step 0.0003, no squad-drill resampling\n"
        "    --bc-motors=M[,M]         matched collection: command layer of team 0[,1], M = v1|v2|v2-nojink (v1)\n"
        "    --policy-motor=M (v1)     command layer of every side the trained policy flies in evaluation, PPO and relabelling\n"
        "    --v2-doctrine=PATH        doctrine file for the v2 teacher and v2 command layers (CanyonDoctrine.h)\n"
        "    --bc-holdout=N(2..1000)   every Nth BC episode is left out of the fit and scored: label agreement per head\n"
        "    --bc-audit                count label dependence on the match clock and on enemies the observation does not show\n"
        "    --episode-offset=N  --val-pairs=1..256 (8)  --test-pairs=1..256 (16)  --eval-every=1..1000 (3)\n");
}

bool ParseArgs(int argc, char** argv, FConfig& C, std::string& Err)
{
    C.Threads = static_cast<int>(std::max(1u, std::min(16u, std::thread::hardware_concurrency())));
    std::string SeedText, TeacherText, MotorsText, PolicyMotorText;
    for (int I = 1; I < argc; ++I)
    {
        const char* A = argv[I];
        int R = 0;
        auto Try = [&](int Got, bool bExp) { if (Got != 0) { R = Got; if (bExp && Got > 0) C.bExperiment = true; } };
        Try(TryInt(A, "--bc-episodes=", 0, 900000, C.BcEpisodes, Err), false);
        if (R == 0) Try(TryInt(A, "--iters=", 0, 100000, C.PpoIters, Err), false);
        if (R == 0) Try(TryInt(A, "--episodes-per-iter=", 1, 4096, C.EpisodesPerIter, Err), false);
        if (R == 0 && std::strcmp(A, "--team-size=mixed") == 0) { C.TeamSize = 0; R = 1; }
        if (R == 0) Try(TryInt(A, "--team-size=", 1, kMaxTeamSize, C.TeamSize, Err), false);
        if (R == 0) Try(TryInt(A, "--threads=", 1, 64, C.Threads, Err), false);
        if (R == 0) Try(TryInt(A, "--variant-percent=", 0, 100, C.VariantPercent, Err), true);
        if (R == 0 && std::strcmp(A, "--bc-relabel") == 0) { C.bBcRelabel = true; Try(1, true); }
        if (R == 0) Try(TryInt(A, "--bc-epochs=", 1, 200, C.BcEpochs, Err), true);
        if (R == 0) Try(TryInt(A, "--episode-offset=", 0, kMaxPpoEpisodeSpan, C.EpisodeOffset, Err), true);
        if (R == 0) Try(TryInt(A, "--val-pairs=", 1, 256, C.ValPairs, Err), true);
        if (R == 0) Try(TryInt(A, "--test-pairs=", 1, 256, C.TestPairs, Err), true);
        if (R == 0) Try(TryInt(A, "--eval-every=", 1, 1000, C.EvalEvery, Err), true);
        if (R == 0) Try(TryString(A, "--output-dir=", C.OutputDir, Err), false);
        if (R == 0) Try(TryString(A, "--init=", C.InitPath, Err), true);
        if (R == 0) Try(TryString(A, "--team-doctrine=", C.MatchPriorPath, Err), true);
        if (R == 0) Try(TryString(A, "--bc-teacher=", TeacherText, Err), true);
        if (R == 0) Try(TryString(A, "--bc-rollout=", C.BcRolloutPath, Err), true);
        if (R == 0) Try(TryString(A, "--bc-motors=", MotorsText, Err), true);
        if (R == 0) Try(TryString(A, "--policy-motor=", PolicyMotorText, Err), true);
        if (R == 0) Try(TryString(A, "--v2-doctrine=", C.DoctrinePath, Err), true);
        if (R == 0) Try(TryInt(A, "--bc-holdout=", 2, 1000, C.BcHoldout, Err), true);
        if (R == 0 && std::strcmp(A, "--bc-audit") == 0) { C.bBcAudit = true; Try(1, true); }
        if (R == 0) Try(TryString(A, "--map=", C.MapPath, Err), true);
        if (R == 0) Try(TryString(A, "--geometry=", C.GeometryPath, Err), true);
        if (R == 0) Try(TryString(A, "--seed=", SeedText, Err), true);
        if (R == 0) { Err = std::string("unknown argument '") + A + "'"; return false; }
        if (R < 0) return false;
    }
    if (!SeedText.empty())
    {
        char* End = nullptr;
        errno = 0;
        const unsigned long long V = std::strtoull(SeedText.c_str(), &End, 10);
        if (SeedText[0] == '-' || SeedText[0] == '+' || errno != 0 || *End != '\0')
        {
            Err = "--seed expects an unsigned 64-bit integer, got '" + SeedText + "'";
            return false;
        }
        C.Seed = V;
    }
    if (!TeacherText.empty())
    {
        if (TeacherText != "v1" && TeacherText != "v2") { Err = "--bc-teacher expects v1 or v2, got '" + TeacherText + "'"; return false; }
        C.BcTeacher = TeacherText == "v2" ? 2 : 1;
    }
    if (!MotorsText.empty())
    {
        const auto Comma = MotorsText.find(',');
        const std::string First = MotorsText.substr(0, Comma), Second = Comma == std::string::npos ? First : MotorsText.substr(Comma + 1);
        if (!ParseMotor(First, C.BcMotors[0]) || !ParseMotor(Second, C.BcMotors[1]))
        { Err = "--bc-motors expects v1, v2 or v2-nojink for one or both teams, got '" + MotorsText + "'"; return false; }
        if (C.BcRolloutPath.empty()) { Err = "--bc-motors fixes the command layers of a matched collection and needs --bc-rollout"; return false; }
    }
    if (!PolicyMotorText.empty() && !ParseMotor(PolicyMotorText, C.PolicyMotor))
    { Err = "--policy-motor expects v1, v2 or v2-nojink, got '" + PolicyMotorText + "'"; return false; }
    if (!C.DoctrinePath.empty())
    {
        std::string Why;
        if (!C.Doctrine.Load(C.DoctrinePath.c_str(), &Why)) { Err = "--v2-doctrine: " + Why; return false; }
    }
    C.bTeacherOptions = !TeacherText.empty() || !C.BcRolloutPath.empty() || !MotorsText.empty() || !PolicyMotorText.empty() ||
                        !C.DoctrinePath.empty() || C.BcHoldout > 0 || C.bBcAudit;
    if (!C.BcRolloutPath.empty())
    {
        if (C.BcEpisodes == 0) { Err = "--bc-rollout needs BC episodes"; return false; }
        if (C.bBcRelabel) { Err = "--bc-rollout already flies a fixed actor; drop --bc-relabel"; return false; }
        if (!C.BcRollout.LoadBinary(C.BcRolloutPath.c_str())) { Err = "cannot load --bc-rollout actor " + C.BcRolloutPath; return false; }
    }
    if (!C.MatchPriorPath.empty() && (C.BcTeacher == 2 || !C.BcRolloutPath.empty()))
    { Err = "--team-doctrine coaches the v1 teacher's own flight; with --bc-teacher=v2 or --bc-rollout use a --v2-doctrine file"; return false; }
    if ((C.BcHoldout > 0 || C.bBcAudit) && C.BcEpisodes == 0) { Err = "--bc-holdout and --bc-audit need BC episodes"; return false; }
    if (!C.MatchPriorPath.empty() && !C.MatchPrior.Load(C.MatchPriorPath.c_str()))
    { Err = "cannot read a valid --team-doctrine prior from " + C.MatchPriorPath; return false; }
    if (!C.MatchPriorPath.empty() && (C.BcEpisodes == 0 || C.TeamSize == 1))
    { Err = "--team-doctrine needs BC episodes and teammates"; return false; }
    if (C.BcEpisodes == 0 || C.PpoIters == 0) C.bExperiment = true;
    if (C.OutputDir.empty() && C.bExperiment)
    {
        Err = "--init/--map/--seed/--variant-percent/--bc-epochs/--bc-relabel/--episode-offset/--val-pairs/--test-pairs/--eval-every/"
              "--bc-episodes=0/--iters=0 and the teacher comparison options are experiment options and require --output-dir";
        return false;
    }
    if (static_cast<long long>(C.PpoIters) * C.EpisodesPerIter + C.EpisodeOffset > kMaxPpoEpisodeSpan)
    {
        Err = "iters * episodes-per-iter + episode-offset exceeds the PPO episode range";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Update steps
// ---------------------------------------------------------------------------------------------------------------------
// How well an actor reproduces a teacher's labels on states left out of the fit. Agreement is the actor's greedy choice against
// the label; the "common" figures are what one constant answer would score; the control errors are the actor's mean command
// against the label, beside the label's own spread. With two teachers labelling identical states, the teacher whose labels the
// same actor reproduces worse is asking for decisions the observation determines less well.
struct FBcLabelFit
{
    std::size_t Samples = 0;
    double Target = 0., Aim = 0., Fire = 0., All = 0.;
    double TargetCommon = 0., AimCommon = 0., FireCommon = 0.;
    double Rmse[4] = {0., 0., 0., 0.}, LabelSd[4] = {0., 0., 0., 0.}; // forward, strafe, twist, jump
};

struct FBcReport
{
    bool bAudit = false, bHoldout = false, bDigest = false;
    FBcAudit Audit;
    int HoldoutEpisodes = 0;
    FBcLabelFit Before, After; // the actor before and after the fit, on the held-out states
    uint64_t StateDigest = 0, LabelDigest = 0;
};

FBcLabelFit ScoreLabels(const FNeuralPolicyWeights& Policy, const std::vector<FTransition>& Set)
{
    FBcLabelFit F;
    F.Samples = Set.size();
    if (Set.empty()) return F;
    std::array<double, kTargetChoices> TargetSeen{};
    std::array<double, kAimChoices> AimSeen{};
    std::array<double, kFireChoices> FireSeen{};
    double Sum[4] = {0., 0., 0., 0.}, SumSq[4] = {0., 0., 0., 0.}, Err[4] = {0., 0., 0., 0.};
    for (const auto& S : Set)
    {
        std::array<float, kActorOutDim> Out{};
        Policy.ForwardActor(S.Obs.data(), Out.data());
        auto Greedy = [&](int Offset, int Count)
        {
            int Best = 0;
            for (int C = 1; C < Count; ++C)
                if (Out[static_cast<std::size_t>(Offset + C)] > Out[static_cast<std::size_t>(Offset + Best)]) Best = C;
            return Best;
        };
        const bool bTarget = Greedy(kContActionDim, kTargetChoices) == S.Action.TargetChoice;
        const bool bAim = Greedy(kContActionDim + kTargetChoices, kAimChoices) == S.Action.AimChoice;
        const bool bFire = Greedy(kContActionDim + kTargetChoices + kAimChoices, kFireChoices) == S.Action.FireChoice;
        F.Target += bTarget; F.Aim += bAim; F.Fire += bFire; F.All += bTarget && bAim && bFire;
        ++TargetSeen[static_cast<std::size_t>(std::clamp(S.Action.TargetChoice, 0, kTargetChoices - 1))];
        ++AimSeen[static_cast<std::size_t>(std::clamp(S.Action.AimChoice, 0, kAimChoices - 1))];
        ++FireSeen[static_cast<std::size_t>(std::clamp(S.Action.FireChoice, 0, kFireChoices - 1))];
        const float Label[4] = {S.Action.MoveForward, S.Action.MoveStrafe, S.Action.TorsoTwist, S.Action.JumpJet};
        for (int C = 0; C < 4; ++C)
        {
            const double Diff = std::tanh(Out[static_cast<std::size_t>(C)]) - Label[C];
            Err[C] += Diff * Diff;
            Sum[C] += Label[C];
            SumSq[C] += static_cast<double>(Label[C]) * Label[C];
        }
    }
    const double N = static_cast<double>(Set.size());
    F.Target /= N; F.Aim /= N; F.Fire /= N; F.All /= N;
    F.TargetCommon = *std::max_element(TargetSeen.begin(), TargetSeen.end()) / N;
    F.AimCommon = *std::max_element(AimSeen.begin(), AimSeen.end()) / N;
    F.FireCommon = *std::max_element(FireSeen.begin(), FireSeen.end()) / N;
    for (int C = 0; C < 4; ++C)
    {
        F.Rmse[C] = std::sqrt(Err[C] / N);
        F.LabelSd[C] = std::sqrt(std::max(0., SumSq[C] / N - (Sum[C] / N) * (Sum[C] / N)));
    }
    return F;
}

// FNV-1a over the recorded states (observation, critic input, reward, return, terminal flag, agent, step) and, separately,
// over the labels. Two arms of a matched collection must print the same state digest.
void DigestDemos(const std::vector<FTransition>& Set, uint64_t& States, uint64_t& Labels)
{
    auto Mix = [](uint64_t& H, const void* Data, std::size_t Size)
    {
        const auto* P = static_cast<const unsigned char*>(Data);
        for (std::size_t I = 0; I < Size; ++I) { H ^= P[I]; H *= 1099511628211ull; }
    };
    for (const auto& S : Set)
    {
        Mix(States, S.Obs.data(), sizeof(float) * S.Obs.size());
        Mix(States, S.CriticObs.data(), sizeof(float) * S.CriticObs.size());
        Mix(States, &S.Reward, sizeof(S.Reward));
        Mix(States, &S.Return, sizeof(S.Return));
        const int Flags[3] = {S.bTerminal ? 1 : 0, S.Agent, S.StepIndex};
        Mix(States, Flags, sizeof(Flags));
        const float Controls[4] = {S.Action.MoveForward, S.Action.MoveStrafe, S.Action.TorsoTwist, S.Action.JumpJet};
        const int Choices[3] = {S.Action.TargetChoice, S.Action.AimChoice, S.Action.FireChoice};
        Mix(Labels, Controls, sizeof(Controls));
        Mix(Labels, Choices, sizeof(Choices));
    }
}

bool RunBc(FNeuralPolicyWeights& Policy, FPolicyOptimizer& Opt, const FCanyonMap& Map, const FCanyonFitPool& Pool,
           const FConfig& Cfg, std::size_t& OutDemos, FBcReport* Report = nullptr)
{
    const auto& Prior = Cfg.MatchPrior;
    const bool bMatched = !Cfg.BcRolloutPath.empty();
    FBcOptions Options;
    Options.Teacher = Cfg.BcTeacher;
    Options.Doctrine = Cfg.Doctrine;
    Options.Rollout = bMatched ? &Cfg.BcRollout : nullptr;
    Options.Motors[0] = Cfg.BcMotors[0];
    Options.Motors[1] = Cfg.BcMotors[1];
    Options.PolicyMotor = Cfg.PolicyMotor;
    std::vector<FBcAudit> Audits(static_cast<std::size_t>(Cfg.bBcAudit ? Cfg.BcEpisodes : 0));
    std::vector<FDoctrineStats> Stats(static_cast<std::size_t>(Cfg.BcEpisodes));
    std::vector<FEpisodeOut> Eps(static_cast<std::size_t>(Cfg.BcEpisodes));
    ParallelFor(Cfg.BcEpisodes, Cfg.Threads, [&](int Ep)
    {
        CollectBcEpisode(Map, Pool, RolloutSize(Cfg.TeamSize, Ep), Cfg.Seed, Ep, Eps[static_cast<std::size_t>(Ep)],
                         Cfg.bBcRelabel ? &Policy : nullptr, Cfg.bBcRelabel ? Cfg.VariantPercent : 0,
                         Prior.Enabled ? &Prior : nullptr, &Stats[Ep], &Options,
                         Cfg.bBcAudit ? &Audits[static_cast<std::size_t>(Ep)] : nullptr);
    });
    if (Prior.Enabled)
        for (std::size_t I = 0; I < Stats.size(); ++I)
        {
            const auto& S = Stats[I];
            std::printf("Doctrine episode %zu: stage %d commit %d trade %d cover %d reached %d reopened %d\n",
                        I, S.Stages, S.Commits, S.Trades, S.CoverChoices, S.Reached, S.Reopened);
        }
    // Every --bc-holdout'th episode is kept out of the fit and only scored.
    std::vector<FTransition> Demos, Holdout;
    std::size_t Count = 0;
    for (const auto& E : Eps) Count += E.Trans.size();
    Demos.reserve(Count);
    int HoldoutEpisodes = 0;
    for (std::size_t Ep = 0; Ep < Eps.size(); ++Ep)
    {
        auto& E = Eps[Ep];
        const bool bHeldOut = Cfg.BcHoldout > 0 && static_cast<int>(Ep) % Cfg.BcHoldout == Cfg.BcHoldout - 1;
        auto& Into = bHeldOut ? Holdout : Demos;
        Into.insert(Into.end(), E.Trans.begin(), E.Trans.end());
        HoldoutEpisodes += bHeldOut;
        E.Trans = {};
    }
    OutDemos = Demos.size();
    std::printf("[Phase 1 BC] %zu live-agent expert steps from %d episodes across %zu parent builds\n",
                Demos.size(), Cfg.BcEpisodes - HoldoutEpisodes, static_cast<std::size_t>(Pool.ParentCount));
    if (Report && Cfg.bTeacherOptions)
    {
        Report->bDigest = true;
        Report->StateDigest = Report->LabelDigest = 1469598103934665603ull;
        DigestDemos(Demos, Report->StateDigest, Report->LabelDigest);
        DigestDemos(Holdout, Report->StateDigest, Report->LabelDigest);
        std::printf("  labels: teacher v%d%s | state digest %016llx | label digest %016llx\n", Cfg.BcTeacher,
                    bMatched ? ", matched collection" : "", static_cast<unsigned long long>(Report->StateDigest),
                    static_cast<unsigned long long>(Report->LabelDigest));
    }
    if (Report && Cfg.bBcAudit)
    {
        Report->bAudit = true;
        for (const auto& A : Audits) Report->Audit.Add(A);
        const auto& A = Report->Audit;
        const double N = static_cast<double>(std::max<long long>(1, A.Samples)), T = static_cast<double>(std::max<long long>(1, A.WithTarget));
        std::printf("  label audit: %lld states | changed by the clock alone %.1f%% (target %.1f%% aim %.1f%% fire %.1f%%; mean |d| forward %.3f "
                    "strafe %.3f twist %.3f jump %.3f)\n", A.Samples, 100. * A.ClockChanged / N, 100. * A.ClockTarget / N, 100. * A.ClockAim / N,
                    100. * A.ClockFire / N, A.ClockAbs[0] / N, A.ClockAbs[1] / N, A.ClockAbs[2] / N, A.ClockAbs[3] / N);
        std::printf("  label audit: the label's enemy is the observation's primary contact %.1f%%, its secondary %.1f%%, not shown %.1f%% "
                    "(of %lld states with a target)\n", 100. * A.TargetPrimary / T, 100. * A.TargetSecondary / T, 100. * A.TargetUnshown / T,
                    A.WithTarget);
    }
    if (Report && !Holdout.empty())
    {
        Report->bHoldout = true;
        Report->HoldoutEpisodes = HoldoutEpisodes;
        Report->Before = ScoreLabels(Policy, Holdout);
    }

    const std::size_t BatchSize = 256;
    if (Demos.size() < BatchSize) return false;
    std::vector<std::size_t> Order(Demos.size());
    std::vector<std::size_t> Unsupported, Covered;
    // The squad drill repeats samples chosen by their label, so it is skipped in a matched collection: both arms then see the
    // same samples in the same order with the same weight.
    if ((Cfg.TeamSize == 0 || Cfg.TeamSize >= 8) && !bMatched)
        for (std::size_t I = 0; I < Demos.size(); ++I)
        {
            const auto& O = Demos[I].Obs;
            if (O[94] < 0.5f || O[98] == 0.f) continue; // at least two known threats and a reachable wingman
            if (O[93] > 0.f) Covered.push_back(I);
            else if (Demos[I].Action.MoveForward < -0.25f) Unsupported.push_back(I);
        }
    const std::size_t Repeats = std::min({Demos.size() / 8, Unsupported.size(), Covered.size()});
    std::printf("  squad drill: %zu uncovered withdrawals, %zu covered decisions; %zu extra from each per epoch\n",
                Unsupported.size(), Covered.size(), Repeats);
    for (int Epoch = 0; Epoch < Cfg.BcEpochs; ++Epoch)
    {
        FRandom ShufRng(SeedFor(Cfg.Seed, EStream::Bc, 0x5000000ull + static_cast<uint64_t>(Epoch)));
        Order.resize(Demos.size());
        for (std::size_t I = 0; I < Demos.size(); ++I) Order[I] = I;
        for (auto* Group : {&Unsupported, &Covered})
            for (std::size_t J = 0; J < Repeats; ++J)
            {
                std::swap((*Group)[J], (*Group)[J + ShufRng.Next() % (Group->size() - J)]);
                Order.push_back((*Group)[J]);
            }
        for (std::size_t I = Order.size() - 1; I > 0; --I)
            std::swap(Order[I], Order[ShufRng.Next() % (I + 1)]);

        double LossSum = 0.;
        std::size_t Used = 0;
        for (std::size_t Start = 0; Start + BatchSize <= Order.size(); Start += BatchSize)
        {
            Opt.ZeroActor();
            Opt.ZeroCritic();
            const float InvB = 1.f / static_cast<float>(BatchSize);
            for (std::size_t B = 0; B < BatchSize; ++B)
            {
                const auto& Sample = Demos[Order[Start + B]];
                std::array<float, kActorOutDim> Out{}, dOut{};
                std::array<float, kHiddenDim> AH1{}, AH2{}, CH1{}, CH2{};
                Policy.ForwardActor(Sample.Obs.data(), Out.data(), AH1.data(), AH2.data());

                const float Targets[4] = {Sample.Action.MoveForward, Sample.Action.MoveStrafe,
                                          Sample.Action.TorsoTwist, Sample.Action.JumpJet};
                for (int C = 0; C < 4; ++C)
                {
                    const float Pred = std::tanh(Out[static_cast<std::size_t>(C)]);
                    const float Diff = Pred - Targets[C];
                    LossSum += 0.5 * Diff * Diff;
                    dOut[static_cast<std::size_t>(C)] = Diff * (1.f - Pred * Pred);
                }
                float TProbs[kTargetChoices]{}, AProbs[kAimChoices]{}, FProbs[kFireChoices]{};
                FNeuralPolicyWeights::Softmax(&Out[4], kTargetChoices, TProbs);
                FNeuralPolicyWeights::Softmax(&Out[4 + kTargetChoices], kAimChoices, AProbs);
                FNeuralPolicyWeights::Softmax(&Out[4 + kTargetChoices + kAimChoices], kFireChoices, FProbs);
                for (int C = 0; C < kTargetChoices; ++C)
                    dOut[static_cast<std::size_t>(4 + C)] = TProbs[C] - (C == Sample.Action.TargetChoice ? 1.f : 0.f);
                for (int C = 0; C < kAimChoices; ++C)
                    dOut[static_cast<std::size_t>(4 + kTargetChoices + C)] = AProbs[C] - (C == Sample.Action.AimChoice ? 1.f : 0.f);
                for (int C = 0; C < kFireChoices; ++C)
                    dOut[static_cast<std::size_t>(4 + kTargetChoices + kAimChoices + C)] = FProbs[C] - (C == Sample.Action.FireChoice ? 1.f : 0.f);

                Opt.BackpropActorFromOutGrad(Policy, Sample.Obs.data(), AH1.data(), AH2.data(), dOut.data(), InvB);

                const float Val = Policy.ForwardCritic(Sample.CriticObs.data(), CH1.data(), CH2.data());
                Opt.BackpropCritic(Policy, Sample.CriticObs.data(), CH1.data(), CH2.data(), Val - Sample.Return, InvB);
                ++Used;
            }
            Opt.StepActor(Policy, Cfg.bBcRelabel || bMatched ? 3.e-4f : 1.5e-3f);
            Opt.StepCritic(Policy, 2.0e-3f);
        }
        if ((Epoch + 1) % 4 == 0 || Epoch + 1 == Cfg.BcEpochs)
            std::printf("  BC Epoch %d/%d | cont_loss=%.4f\n", Epoch + 1, Cfg.BcEpochs, LossSum / static_cast<double>(std::max<std::size_t>(1, Used)));
    }
    if (Report && Report->bHoldout)
    {
        Report->After = ScoreLabels(Policy, Holdout);
        const auto& B = Report->Before;
        const auto& A = Report->After;
        std::printf("  held-out labels (%zu states, %d episodes): target %.3f -> %.3f (common %.3f) | aim %.3f -> %.3f (%.3f) | fire %.3f -> %.3f (%.3f) "
                    "| all three %.3f -> %.3f\n", A.Samples, Report->HoldoutEpisodes, B.Target, A.Target, A.TargetCommon, B.Aim, A.Aim,
                    A.AimCommon, B.Fire, A.Fire, A.FireCommon, B.All, A.All);
        std::printf("  held-out controls, rmse (label sd): forward %.3f (%.3f) | strafe %.3f (%.3f) | twist %.3f (%.3f) | jump %.3f (%.3f)\n",
                    A.Rmse[0], A.LabelSd[0], A.Rmse[1], A.LabelSd[1], A.Rmse[2], A.LabelSd[2], A.Rmse[3], A.LabelSd[3]);
    }
    return true;
}

// The rollout's old action likelihood includes the Gaussian masses at both control limits.
float AccumulatePpoActor(const FNeuralPolicyWeights& Policy, FPolicyOptimizer& Opt, const FTransition& Tr, float InvM)
{
    std::array<float, kActorOutDim> Out{}, dOut{};
    std::array<float, kHiddenDim> AH1{}, AH2{};
    Policy.ForwardActor(Tr.Obs.data(), Out.data(), AH1.data(), AH2.data());

    const float RawCont[4] = {Tr.Action.MoveForward, Tr.Action.MoveStrafe, Tr.Action.TorsoTwist, Tr.Action.JumpJet};
    float NewLogP = 0.f;
    float dLogP_dOut[kActorOutDim]{};
    for (int C = 0; C < 4; ++C)
    {
        const float Mean = std::tanh(Out[static_cast<std::size_t>(C)]);
        const float Std = std::exp(std::clamp(Policy.LogStd[static_cast<std::size_t>(C)], -2.2f, 0.3f));
        float dMean = 0.f;
        NewLogP += FNeuralPolicyWeights::ControlLogProb(RawCont[C], Mean, Std, &dMean);
        dLogP_dOut[C] = dMean * (1.f - Mean * Mean);
    }
    float TProbs[kTargetChoices]{}, AProbs[kAimChoices]{}, FProbs[kFireChoices]{};
    FNeuralPolicyWeights::Softmax(&Out[4], kTargetChoices, TProbs);
    FNeuralPolicyWeights::Softmax(&Out[4 + kTargetChoices], kAimChoices, AProbs);
    FNeuralPolicyWeights::Softmax(&Out[4 + kTargetChoices + kAimChoices], kFireChoices, FProbs);
    NewLogP += std::log(std::max(1.e-8f, TProbs[Tr.Action.TargetChoice]));
    NewLogP += std::log(std::max(1.e-8f, AProbs[Tr.Action.AimChoice]));
    NewLogP += std::log(std::max(1.e-8f, FProbs[Tr.Action.FireChoice]));
    for (int C = 0; C < kTargetChoices; ++C)
        dLogP_dOut[4 + C] = (C == Tr.Action.TargetChoice ? 1.f : 0.f) - TProbs[C];
    for (int C = 0; C < kAimChoices; ++C)
        dLogP_dOut[4 + kTargetChoices + C] = (C == Tr.Action.AimChoice ? 1.f : 0.f) - AProbs[C];
    for (int C = 0; C < kFireChoices; ++C)
        dLogP_dOut[4 + kTargetChoices + kAimChoices + C] = (C == Tr.Action.FireChoice ? 1.f : 0.f) - FProbs[C];

    const float LogRatio = NewLogP - Tr.OldLogProb;
    const float Ratio = std::exp(std::clamp(LogRatio, -4.f, 4.f));
    const bool bClipped = (Tr.Advantage >= 0.f && Ratio > 1.2f) || (Tr.Advantage < 0.f && Ratio < 0.8f);
    if (!bClipped)
    {
        const float Weight = -Tr.Advantage * Ratio;
        for (int K = 0; K < kActorOutDim; ++K) dOut[static_cast<std::size_t>(K)] = Weight * dLogP_dOut[K];
        Opt.BackpropActorFromOutGrad(Policy, Tr.Obs.data(), AH1.data(), AH2.data(), dOut.data(), InvM);
    }
    return LogRatio;
}

// Persistent workers for the PPO update (E5). Run(Fn) calls Fn(0..N-1) once each, Fn(0) on the calling thread, and returns when
// all have finished. With N == 1 it is a plain call.
struct FUpdatePool
{
    explicit FUpdatePool(int InN) : N(std::max(1, InN))
    {
        for (int I = 1; I < N; ++I) Threads.emplace_back([this, I] { Loop(I); });
    }
    ~FUpdatePool()
    {
        { std::lock_guard<std::mutex> Lock(Mutex); Stop = true; ++Generation; }
        Wake.notify_all();
        for (auto& T : Threads) T.join();
    }
    void Run(const std::function<void(int)>& Fn)
    {
        if (N == 1) { Fn(0); return; }
        { std::lock_guard<std::mutex> Lock(Mutex); Job = &Fn; Pending = N - 1; ++Generation; }
        Wake.notify_all();
        Fn(0);
        std::unique_lock<std::mutex> Lock(Mutex);
        Done.wait(Lock, [this] { return Pending == 0; });
    }
    const int N;

private:
    void Loop(int Index)
    {
        uint64_t Seen = 0;
        for (;;)
        {
            const std::function<void(int)>* Fn = nullptr;
            {
                std::unique_lock<std::mutex> Lock(Mutex);
                Wake.wait(Lock, [&] { return Generation != Seen; });
                Seen = Generation;
                if (Stop) return;
                Fn = Job;
            }
            (*Fn)(Index);
            std::lock_guard<std::mutex> Lock(Mutex);
            if (--Pending == 0) Done.notify_one();
        }
    }
    std::vector<std::thread> Threads;
    std::mutex Mutex;
    std::condition_variable Wake, Done;
    uint64_t Generation = 0;
    int Pending = 0;
    bool Stop = false;
    const std::function<void(int)>* Job = nullptr;
};

void RunPpoUpdate(FNeuralPolicyWeights& Policy, FPolicyOptimizer& Opt, std::vector<FTransition>& Batch, uint64_t Seed, bool LargeTeams,
                  int Threads)
{
    double MeanAdv = 0., VarAdv = 0.;
    for (const auto& B : Batch) MeanAdv += B.Advantage;
    MeanAdv /= static_cast<double>(Batch.size());
    for (const auto& B : Batch) { const double D = B.Advantage - MeanAdv; VarAdv += D * D; }
    const float InvStdAdv = 1.f / static_cast<float>(std::sqrt(VarAdv / static_cast<double>(Batch.size()) + 1.e-8));
    for (auto& B : Batch) B.Advantage = static_cast<float>((B.Advantage - MeanAdv) * InvStdAdv);

    FRandom PpoRng(Seed);
    std::vector<std::size_t> Idxs(Batch.size());
    for (std::size_t I = 0; I < Idxs.size(); ++I) Idxs[I] = I;

    const std::size_t MiniBatch = 256;
    FUpdatePool Pool(std::clamp(Threads, 1, static_cast<int>(MiniBatch)));
    std::vector<FPolicyOptimizer> Locals(static_cast<std::size_t>(Pool.N), FPolicyOptimizer(Policy));
    std::vector<double> ShareKL(static_cast<std::size_t>(Pool.N), 0.);
    bool TrainActor = true;
    int ActorSteps = 0;
    double PeakKL = 0.;
    for (int Epoch = 0; Epoch < 3; ++Epoch)
    {
        for (std::size_t I = Idxs.size() - 1; I > 0; --I)
            std::swap(Idxs[I], Idxs[PpoRng.Next() % (I + 1)]);

        for (std::size_t Start = 0; Start + MiniBatch <= Idxs.size(); Start += MiniBatch)
        {
            if (TrainActor) Opt.ZeroActor();
            Opt.ZeroCritic();
            const float InvM = 1.f / static_cast<float>(MiniBatch);
            // Each worker accumulates a contiguous share of the minibatch into its own gradients; the shares are summed in worker
            // order, so a run is deterministic for a given thread count and a single thread reproduces the serial sums exactly.
            Pool.Run([&](int W) {
                auto& Local = Locals[static_cast<std::size_t>(W)];
                if (TrainActor) Local.ZeroActor();
                Local.ZeroCritic();
                double KL = 0.;
                const std::size_t Begin = MiniBatch * static_cast<std::size_t>(W) / static_cast<std::size_t>(Pool.N);
                const std::size_t End = MiniBatch * static_cast<std::size_t>(W + 1) / static_cast<std::size_t>(Pool.N);
                for (std::size_t M = Begin; M < End; ++M)
                {
                    const auto& Tr = Batch[Idxs[Start + M]];
                    if (TrainActor)
                    {
                        const double LogRatio = std::clamp(static_cast<double>(AccumulatePpoActor(Policy, Local, Tr, InvM)), -16., 16.);
                        if (LargeTeams) KL += std::expm1(LogRatio) - LogRatio;
                    }
                    std::array<float, kHiddenDim> CH1{}, CH2{};
                    const float Val = Policy.ForwardCritic(Tr.CriticObs.data(), CH1.data(), CH2.data());
                    Local.BackpropCritic(Policy, Tr.CriticObs.data(), CH1.data(), CH2.data(), Val - Tr.Return, InvM);
                }
                ShareKL[static_cast<std::size_t>(W)] = KL;
            });
            double BatchKL = 0.;
            for (int W = 0; W < Pool.N; ++W)
            {
                Opt.AddGradients(Locals[static_cast<std::size_t>(W)], TrainActor);
                BatchKL += ShareKL[static_cast<std::size_t>(W)];
            }
            if (TrainActor)
            {
                // A full-company batch has far more decisions than a lance. Stop reusing it for actor
                // updates once the new policy has moved away from the one that produced these actions.
                const double KL = BatchKL / MiniBatch;
                PeakKL = std::max(PeakKL, KL);
                if (LargeTeams && KL > 0.02) TrainActor = false;
                else
                {
                    Opt.StepActor(Policy, LargeTeams ? 1.e-4f : 3.5e-4f);
                    ++ActorSteps;
                }
            }
            Opt.StepCritic(Policy, 8.0e-4f);
        }
    }
    if (LargeTeams) std::printf("  PPO actor: %d minibatches, peak sampled KL %.4f\n", ActorSteps, PeakKL);
}

struct FHistoryEntry
{
    int Iter = 0;
    double Score = 0., Close = 0., Full = 0.;
    bool bBest = false;
};

void AppendLayout(std::string& S, const FLayoutStats& L)
{
    Appendf(S, "{\"matches\": %d, \"wins\": %d, \"losses\": %d, \"draws\": %d, \"score\": %.4f, "
               "\"avg_team_damage_dealt\": %.1f, \"avg_team_damage_taken\": %.1f, "
               "\"avg_focus_fire_damage\": %.1f, \"avg_friendly_fire_damage\": %.2f}",
            L.Matches, L.Wins, L.Losses, L.Draws, L.Score, L.Dealt, L.Taken, L.Focus, L.Friendly);
}

void AppendReport(std::string& S, const char* Key, const FEvalReport& R)
{
    Appendf(S, "  \"%s\": {\n    \"score\": %.4f,\n    \"close\": ", Key, R.Score);
    AppendLayout(S, R.Close);
    S += ",\n    \"full\": ";
    AppendLayout(S, R.Full);
    if (R.Eight.Matches) { S += ",\n    \"8v8\": "; AppendLayout(S, R.Eight); }
    if (R.Twelve.Matches) { S += ",\n    \"12v12\": "; AppendLayout(S, R.Twelve); }
    S += "\n  }";
}

// Frozen v1 imports suppress the newly added escape choice to preserve playback. When learning starts,
// give it one tenth of hold-fire's odds; its initial greedy action is still exactly the same.
void EnableLegacyEscapeExploration(FNeuralPolicyWeights& Policy)
{
    constexpr int Hold = kContActionDim + kTargetChoices + kAimChoices;
    constexpr int Escape = Hold + kLegacyFireChoices;
    auto& Head = Policy.ActorHead;
    if (Head.B[Escape] != FNeuralPolicyWeights::kSuppressedChoiceBias) return;
    std::copy_n(Head.W.begin() + Hold * kHiddenDim, kHiddenDim, Head.W.begin() + Escape * kHiddenDim);
    Head.B[Escape] = Head.B[Hold] - std::log(10.f);
}

int Run(int argc, char** argv)
{
    if (argc == 2 && (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h"))
    {
        PrintUsage();
        return 0;
    }
    FConfig Cfg;
    std::string Err;
    if (!ParseArgs(argc, argv, Cfg, Err))
    {
        std::fprintf(stderr, "error: %s\n", Err.c_str());
        PrintUsage();
        return 2;
    }
    const bool bLegacy = Cfg.OutputDir.empty();
    const std::string OutDir = bLegacy ? std::string("Saved/CanyonAI2017") : Cfg.OutputDir;
    {
        std::error_code Ec;
        std::filesystem::create_directories(OutDir, Ec);
        if (Ec) { std::fprintf(stderr, "error: cannot create %s: %s\n", OutDir.c_str(), Ec.message().c_str()); return 1; }
    }
    const std::string SummaryPath = OutDir + "/training_summary.json";
    const std::string BestPath = OutDir + (bLegacy ? "/canyon_pilot_v1.bin" : "/canyon_pilot_candidate.bin");
    const std::string LastPath = OutDir + "/canyon_pilot_last.bin";
    const std::string BcPath = OutDir + "/canyon_pilot_bc.bin";

    const FCanyonFitPool& Pool = GetCanyonFitPool();
    std::size_t TrainingVariantCount = 0, HeldOutVariantCount = 0;
    for (int I = 0; I < Pool.ParentCount; ++I)
    {
        TrainingVariantCount += Pool.TrainingVariants[I].size();
        HeldOutVariantCount += Pool.HeldOutVariants[I].size();
    }
    FCanyonMap Map;
    const bool bRetailMap = Map.LoadFromBinary(Cfg.MapPath.c_str());
    const std::string Format = Cfg.TeamSize == 0 ? "8v8+12v12" : std::to_string(Cfg.TeamSize) + "v" + std::to_string(Cfg.TeamSize);
    std::printf("Canyon 2017 AI Trainer | map=%s | threads=%d | format=%s | parent builds=%d | seed=%llu | variants=%d%% | %s\n",
                bRetailMap ? "RetailCanyon2017(Survey+Terrain+Proxy)" : "ProceduralFallback", Cfg.Threads,
                Format.c_str(), Pool.ParentCount, static_cast<unsigned long long>(Cfg.Seed),
                Cfg.VariantPercent, bLegacy ? "legacy" : "experiment");

    // Common prefix of every summary version.
    auto Header = [&](const char* Status, double Seconds)
    {
        std::string S = "{\n";
        Appendf(S, "  \"status\": \"%s\",\n", Status);
        Appendf(S, "  \"mode\": \"%s\",\n", bLegacy ? "legacy" : "experiment");
        Appendf(S, "  \"map\": \"%s\",\n", bRetailMap ? "CanyonNetwork2017" : "ProceduralCanyon");
        Appendf(S, "  \"map_path\": \"%s\",\n", JsonEscape(Cfg.MapPath).c_str());
        Appendf(S, "  \"geometry_path\": \"%s\",\n  \"geometry_models\": %zu,\n", JsonEscape(Cfg.GeometryPath).c_str(), Map.Geometry ? Map.Geometry->Size() : 0);
        Appendf(S, "  \"team_format\": \"%s\",\n", Format.c_str());
        Appendf(S, "  \"parent_builds\": %d,\n", Pool.ParentCount);
        Appendf(S, "  \"training_variants\": %zu,\n  \"held_out_variants\": %zu,\n", TrainingVariantCount, HeldOutVariantCount);
        Appendf(S, "  \"seed\": %llu,\n  \"variant_percent\": %d,\n  \"episode_offset\": %d,\n",
                static_cast<unsigned long long>(Cfg.Seed), Cfg.VariantPercent, Cfg.EpisodeOffset);
        if (!Cfg.MatchPriorPath.empty()) Appendf(S, "  \"team_doctrine_prior\": \"%s\",\n", JsonEscape(Cfg.MatchPriorPath).c_str());
        Appendf(S, "  \"bc_relabel\": %s,\n", Cfg.bBcRelabel ? "true" : "false");
        if (Cfg.bTeacherOptions)
            Appendf(S, "  \"bc_teacher\": \"v%d\",\n  \"bc_rollout\": \"%s\",\n  \"bc_motors\": \"%s,%s\",\n  \"policy_motor\": \"%s\",\n"
                       "  \"v2_doctrine\": \"%s\",\n  \"bc_holdout_every\": %d,\n",
                    Cfg.BcTeacher, JsonEscape(Cfg.BcRolloutPath).c_str(), MotorName(Cfg.BcMotors[0]), MotorName(Cfg.BcMotors[1]),
                    MotorName(Cfg.PolicyMotor), JsonEscape(Cfg.DoctrinePath).c_str(), Cfg.BcHoldout);
        Appendf(S, "  \"bc_episodes\": %d,\n  \"bc_epochs\": %d,\n  \"ppo_iters\": %d,\n  \"episodes_per_iter\": %d,\n",
                Cfg.BcEpisodes, Cfg.BcEpochs, Cfg.PpoIters, Cfg.EpisodesPerIter);
        Appendf(S, "  \"val_pairs_per_layout\": %d,\n  \"test_pairs_per_layout\": %d,\n  \"eval_every\": %d,\n",
                Cfg.ValPairs, Cfg.TestPairs, Cfg.EvalEvery);
        Appendf(S, "  \"init\": \"%s\",\n  \"output_dir\": \"%s\",\n", JsonEscape(Cfg.InitPath).c_str(), JsonEscape(OutDir).c_str());
        Appendf(S, "  \"training_seconds\": %.2f,\n", Seconds);
        return S;
    };
    auto WriteSummary = [&](const std::string& Text)
    {
        std::string E;
        if (!WriteTextAtomic(SummaryPath, Text, E)) { std::fprintf(stderr, "error: %s\n", E.c_str()); return false; }
        return true;
    };
    auto Fail = [&](const std::string& Why)
    {
        std::fprintf(stderr, "error: %s\n", Why.c_str());
        std::string S = Header("failed", 0.);
        Appendf(S, "  \"error\": \"%s\"\n}\n", JsonEscape(Why).c_str());
        WriteSummary(S);
        return 1;
    };
    if (!bLegacy && !bRetailMap)
        return Fail("cannot load the requested Canyon survey " + Cfg.MapPath);
    try { Map.Geometry = FCanyonGeometryDB::Load(Cfg.GeometryPath.c_str()); }
    catch (const std::exception& Error) { return Fail(Error.what()); }
    if (!WriteSummary(Header("running", 0.) + "  \"history\": []\n}\n")) return 1;

    FNeuralPolicyWeights Policy;
    if (!Cfg.InitPath.empty())
    {
        if (!Policy.LoadBinary(Cfg.InitPath.c_str())) return Fail("cannot load --init checkpoint " + Cfg.InitPath);
        if (Cfg.BcEpisodes > 0 || Cfg.PpoIters > 0) EnableLegacyEscapeExploration(Policy);
        std::printf("Loaded init checkpoint %s\n", Cfg.InitPath.c_str());
    }
    else
        Policy.InitRandom(Cfg.Seed);
    FPolicyOptimizer Opt(Policy);

    const auto TStart = std::chrono::steady_clock::now();
    auto Elapsed = [&]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - TStart).count(); };
    // Wall-clock phase timers (steady_clock; they read time only, so training is unchanged). Collection covers the parallel PPO
    // rollouts and assembling their batch; update covers RunPpoUpdate and the log-std decay; evaluation covers every validation and
    // test set; BC covers the warm start.
    using FClock = std::chrono::steady_clock;
    auto Since = [](FClock::time_point T0) { return std::chrono::duration<double>(FClock::now() - T0).count(); };
    double BcSeconds = 0., CollectSeconds = 0., UpdateSeconds = 0., EvalSeconds = 0.;
    long long PpoDecisions = 0;
    struct FIterTiming
    {
        int Iter = 0;
        std::size_t Samples = 0;
        double Collect = 0., Update = 0.;
    };
    std::vector<FIterTiming> IterTimings;
    const uint64_t ValSeed = Cfg.Seed, TestSeed = Cfg.Seed;

    std::size_t BcSteps = 0;
    FBcReport BcReport;
    if (Cfg.BcEpisodes > 0)
    {
        const auto TBc = FClock::now();
        const bool bBcOk = RunBc(Policy, Opt, Map, Pool, Cfg, BcSteps, &BcReport);
        BcSeconds = Since(TBc);
        if (!bBcOk)
            return Fail("BC produced fewer than 256 live-agent samples; raise --bc-episodes");
        std::string E;
        if (!bLegacy && !SavePolicyVerified(Policy, BcPath, E)) return Fail(E);
    }

    const auto TBaseVal = FClock::now();
    const FEvalReport BaseVal = EvaluateSet(Map, Pool, Policy, Cfg.TeamSize, Cfg.ValPairs, EStream::Val, kValEpisodeBase, ValSeed, Cfg.Threads,
                                            Cfg.PolicyMotor, &Cfg.Doctrine);
    EvalSeconds += Since(TBaseVal);
    PrintReport(Cfg.BcEpisodes > 0 ? "After BC | val" : "Init | val", BaseVal);

    FNeuralPolicyWeights BestPolicy = Policy;
    FEvalReport BestVal = BaseVal;
    int BestIter = 0, SkippedIters = 0;
    long long PpoEpisodes = 0, TotalFits = 0, VariantFits = 0, VariantEpisodes = 0;
    int Matches8 = 0, Matches12 = 0;
    std::vector<FHistoryEntry> History{{0, BaseVal.Score, BaseVal.Close.Score, BaseVal.Full.Score, true}};
    std::vector<FNeuralPolicyWeights> LeaguePool = {Policy};

    for (int Iter = 1; Iter <= Cfg.PpoIters; ++Iter)
    {
        const auto TCollect = FClock::now();
        std::vector<FEpisodeOut> Eps(static_cast<std::size_t>(Cfg.EpisodesPerIter));
        ParallelFor(Cfg.EpisodesPerIter, Cfg.Threads, [&](int Ep)
        {
            const int EpisodeNo = kPpoEpisodeBase + Cfg.EpisodeOffset + (Iter - 1) * Cfg.EpisodesPerIter + Ep;
            CollectPpoEpisode(Map, Pool, Policy, LeaguePool, RolloutSize(Cfg.TeamSize, EpisodeNo), Cfg.VariantPercent, Cfg.Seed, EpisodeNo,
                              Eps[static_cast<std::size_t>(Ep)], Cfg.PolicyMotor, &Cfg.Doctrine);
        });
        std::vector<FTransition> Batch;
        std::size_t Count = 0;
        for (const auto& E : Eps) Count += E.Trans.size();
        Batch.reserve(Count);
        double RewardSum = 0.;
        int IterFits = 0, IterVariantFits = 0, IterVariantEpisodes = 0;
        for (auto& E : Eps)
        {
            Batch.insert(Batch.end(), E.Trans.begin(), E.Trans.end());
            RewardSum += E.RewardSum;
            E.Trans = {};
            Matches8 += E.NumMechs == 16;
            Matches12 += E.NumMechs == 24;
            IterFits += E.Fits;
            IterVariantFits += E.VariantFits;
            if (E.VariantFits > 0) ++IterVariantEpisodes;
        }
        PpoEpisodes += Cfg.EpisodesPerIter;
        TotalFits += IterFits;
        VariantFits += IterVariantFits;
        VariantEpisodes += IterVariantEpisodes;
        const double IterCollect = Since(TCollect);
        CollectSeconds += IterCollect;
        PpoDecisions += static_cast<long long>(Batch.size());
        if (Batch.size() < 256)
        {
            IterTimings.push_back({Iter, Batch.size(), IterCollect, 0.});
            ++SkippedIters;
            std::printf("[MAPPO Iter %2d/%2d] only %zu samples (< 256): update skipped\n", Iter, Cfg.PpoIters, Batch.size());
            continue;
        }

        const auto TUpdate = FClock::now();
        RunPpoUpdate(Policy, Opt, Batch, SeedFor(Cfg.Seed, EStream::Ppo, 0x6000000ull + static_cast<uint64_t>(Iter)),
                     Cfg.TeamSize == 0 || Cfg.TeamSize >= 8, Cfg.Threads);
        for (float& Ls : Policy.LogStd) Ls = std::max(-1.05f, Ls - 0.018f);
        const double IterUpdate = Since(TUpdate);
        UpdateSeconds += IterUpdate;
        IterTimings.push_back({Iter, Batch.size(), IterCollect, IterUpdate});
        std::printf("[MAPPO Iter %2d/%2d] timing | live decisions %zu | collect %.2fs | update %.2fs\n", Iter, Cfg.PpoIters, Batch.size(),
                    IterCollect, IterUpdate);

        if (Iter % Cfg.EvalEvery == 0 || Iter == Cfg.PpoIters)
        {
            const auto TVal = FClock::now();
            const FEvalReport Ev = EvaluateSet(Map, Pool, Policy, Cfg.TeamSize, Cfg.ValPairs, EStream::Val, kValEpisodeBase, ValSeed, Cfg.Threads,
                                               Cfg.PolicyMotor, &Cfg.Doctrine);
            EvalSeconds += Since(TVal);
            const bool bNewBest = Ev.Score > BestVal.Score;
            std::printf("[MAPPO Iter %2d/%2d] steps=%zu mean_r=%.4f variants=%d/%d eps, %d/%d fits | val=%.4f (close %.3f full %.3f)%s\n",
                        Iter, Cfg.PpoIters, Batch.size(), RewardSum / static_cast<double>(Batch.size()),
                        IterVariantEpisodes, Cfg.EpisodesPerIter, IterVariantFits, IterFits,
                        Ev.Score, Ev.Close.Score, Ev.Full.Score, bNewBest ? " [NEW BEST]" : "");
            History.push_back({Iter, Ev.Score, Ev.Close.Score, Ev.Full.Score, bNewBest});
            if (bNewBest)
            {
                BestVal = Ev;
                BestIter = Iter;
                BestPolicy = Policy;
                LeaguePool.push_back(Policy);
                if (LeaguePool.size() > 6) LeaguePool.erase(LeaguePool.begin());
            }
        }
    }

    // One-shot test on the selected checkpoint: disjoint seed stream and episode range from validation.
    const auto TTest = FClock::now();
    const FEvalReport Test = EvaluateSet(Map, Pool, BestPolicy, Cfg.TeamSize, Cfg.TestPairs, EStream::Test, kTestEpisodeBase, TestSeed, Cfg.Threads,
                                         Cfg.PolicyMotor, &Cfg.Doctrine);
    EvalSeconds += Since(TTest);
    PrintReport("Selected | test", Test);

    std::string E;
    if (!SavePolicyVerified(BestPolicy, BestPath, E)) return Fail(E);
    if (!SavePolicyVerified(Policy, LastPath, E)) return Fail(E);
    if (bLegacy && !ExportEmbeddedWeightsHeader(BestPolicy, "Source/MechPrototype/CanyonTrainedWeights.h", E)) return Fail(E);

    std::string S = Header("ok", Elapsed());
    Appendf(S, "  \"bc_steps\": %zu,\n  \"skipped_iters\": %d,\n  \"best_iter\": %d,\n", BcSteps, SkippedIters, BestIter);
    Appendf(S, "  \"ppo_8v8\": %d,\n  \"ppo_12v12\": %d,\n", Matches8, Matches12);
    {
        const double Train = CollectSeconds + UpdateSeconds;
        Appendf(S, "  \"timing\": {\"threads\": %d, \"bc_seconds\": %.3f, \"ppo_collect_seconds\": %.3f, \"ppo_update_seconds\": %.3f, "
                   "\"eval_seconds\": %.3f, \"ppo_live_decisions\": %lld, \"collect_decisions_per_second\": %.1f, "
                   "\"collect_update_decisions_per_second\": %.1f, \"per_iter\": [",
                Cfg.Threads, BcSeconds, CollectSeconds, UpdateSeconds, EvalSeconds, PpoDecisions,
                CollectSeconds > 0. ? static_cast<double>(PpoDecisions) / CollectSeconds : 0., Train > 0. ? static_cast<double>(PpoDecisions) / Train : 0.);
        for (std::size_t I = 0; I < IterTimings.size(); ++I)
            Appendf(S, "%s{\"iter\": %d, \"live_decisions\": %zu, \"collect_s\": %.3f, \"update_s\": %.3f}", I ? ", " : "",
                    IterTimings[I].Iter, IterTimings[I].Samples, IterTimings[I].Collect, IterTimings[I].Update);
        S += "]},\n";
    }
    Appendf(S, "  \"ppo_episodes\": %lld,\n  \"variant_episodes\": %lld,\n  \"total_fits\": %lld,\n  \"variant_fits\": %lld,\n",
            PpoEpisodes, VariantEpisodes, TotalFits, VariantFits);
    Appendf(S, "  \"best_checkpoint\": \"%s\",\n  \"last_checkpoint\": \"%s\",\n", JsonEscape(BestPath).c_str(), JsonEscape(LastPath).c_str());
    Appendf(S, "  \"bc_checkpoint\": \"%s\",\n", (!bLegacy && Cfg.BcEpisodes > 0) ? JsonEscape(BcPath).c_str() : "");
    Appendf(S, "  \"embedded_header_written\": %s,\n", bLegacy ? "true" : "false");
    Appendf(S, "  \"validation_note\": \"identical side-swapped close+full set for every checkpoint, disjoint from test\",\n");
    if (BcReport.bDigest)
        Appendf(S, "  \"bc_state_digest\": \"%016llx\",\n  \"bc_label_digest\": \"%016llx\",\n",
                static_cast<unsigned long long>(BcReport.StateDigest), static_cast<unsigned long long>(BcReport.LabelDigest));
    if (BcReport.bAudit)
    {
        const auto& A = BcReport.Audit;
        const double N = static_cast<double>(std::max<long long>(1, A.Samples)), T = static_cast<double>(std::max<long long>(1, A.WithTarget));
        Appendf(S, "  \"bc_audit\": {\"states\": %lld, \"clock_changed\": %.5f, \"clock_target\": %.5f, \"clock_aim\": %.5f, \"clock_fire\": %.5f, "
                   "\"clock_mean_abs\": {\"forward\": %.5f, \"strafe\": %.5f, \"twist\": %.5f, \"jump\": %.5f}, \"states_with_target\": %lld, "
                   "\"target_is_primary\": %.5f, \"target_is_secondary\": %.5f, \"target_not_shown\": %.5f},\n",
                A.Samples, A.ClockChanged / N, A.ClockTarget / N, A.ClockAim / N, A.ClockFire / N, A.ClockAbs[0] / N, A.ClockAbs[1] / N,
                A.ClockAbs[2] / N, A.ClockAbs[3] / N, A.WithTarget, A.TargetPrimary / T, A.TargetSecondary / T, A.TargetUnshown / T);
    }
    if (BcReport.bHoldout)
    {
        auto Fit = [&](const char* Key, const FBcLabelFit& F, const char* Tail)
        {
            Appendf(S, "\"%s\": {\"target\": %.5f, \"aim\": %.5f, \"fire\": %.5f, \"all\": %.5f, \"target_common\": %.5f, \"aim_common\": %.5f, "
                       "\"fire_common\": %.5f, \"rmse\": [%.5f, %.5f, %.5f, %.5f], \"label_sd\": [%.5f, %.5f, %.5f, %.5f]}%s",
                    Key, F.Target, F.Aim, F.Fire, F.All, F.TargetCommon, F.AimCommon, F.FireCommon, F.Rmse[0], F.Rmse[1], F.Rmse[2], F.Rmse[3],
                    F.LabelSd[0], F.LabelSd[1], F.LabelSd[2], F.LabelSd[3], Tail);
        };
        Appendf(S, "  \"bc_holdout\": {\"episodes\": %d, \"states\": %zu, ", BcReport.HoldoutEpisodes, BcReport.After.Samples);
        Fit("before", BcReport.Before, ", ");
        Fit("after", BcReport.After, "},\n");
    }
    AppendReport(S, "baseline_validation", BaseVal);
    S += ",\n";
    AppendReport(S, "selected_validation", BestVal);
    S += ",\n";
    AppendReport(S, "test", Test);
    S += ",\n  \"history\": [";
    for (std::size_t I = 0; I < History.size(); ++I)
        Appendf(S, "%s\n    {\"iter\": %d, \"val_score\": %.4f, \"close\": %.4f, \"full\": %.4f, \"new_best\": %s}",
                I ? "," : "", History[I].Iter, History[I].Score, History[I].Close, History[I].Full, History[I].bBest ? "true" : "false");
    S += "\n  ]\n}\n";
    if (!WriteSummary(S)) return 1;

    std::printf("PPO variant usage: %lld/%lld episodes, %lld/%lld fits (requested %d%%)\n",
                VariantEpisodes, PpoEpisodes, VariantFits, TotalFits, Cfg.VariantPercent);
    std::printf("Timing | PPO collect %.1fs + update %.1fs for %lld live decisions | evaluation %.1fs | BC %.1fs\n", CollectSeconds, UpdateSeconds,
                PpoDecisions, EvalSeconds, BcSeconds);
    std::printf("\n=== DONE in %.1fs | best iter %d | val %.4f | test %.4f ===\n", Elapsed(), BestIter, BestVal.Score, Test.Score);
    std::printf("Saved %s%s\n", BestPath.c_str(), bLegacy ? " and Source/MechPrototype/CanyonTrainedWeights.h" : "");
    return 0;
}
} // namespace CanyonTrainer

#ifndef CANYON_TRAINER_NO_MAIN
int main(int argc, char** argv)
{
    return CanyonTrainer::Run(argc, argv);
}
#endif
