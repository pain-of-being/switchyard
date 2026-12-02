// Regression tests for tools/mech-ai/train_canyon_mappo.cpp (data collection, evaluation sets, argument checks).
// The trainer is compiled into this translation unit with its main() disabled.
//
//   g++ -std=c++17 -O2 -pthread -ISource/MechPrototype tests/canyon_trainer_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_trainer_tests
//   /tmp/canyon_trainer_tests        (run from the project root: the map path is relative)

#ifndef CANYON_TRAINER_NO_MAIN
#define CANYON_TRAINER_NO_MAIN
#endif
#include "../tools/mech-ai/train_canyon_mappo.cpp"

#include <cstdlib>
#include <filesystem>
#include <random>

using namespace CanyonTrainer;

namespace
{
int Failures = 0;

void Check(bool Condition, const char* What)
{
    if (!Condition)
    {
        ++Failures;
        std::printf("FAIL: %s\n", What);
    }
}

// A directory of this run's own under the system temporary directory, removed with its contents at scope exit. The name carries
// 64 random bits and create_directory is exclusive, so concurrent runs or a leftover from a crashed run never share it.
class FScratchDir
{
public:
    FScratchDir()
    {
        std::error_code Ec;
        const auto Base = std::filesystem::temp_directory_path(Ec);
        if (Ec) return;
        std::random_device Entropy;
        for (int Attempt = 0; Attempt < 64 && Path.empty(); ++Attempt)
        {
            const uint64_t Tag = (static_cast<uint64_t>(Entropy()) << 32 ^ Entropy()) ^
                                 static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
            char Name[48];
            std::snprintf(Name, sizeof(Name), "canyon_trainer_tests-%016llx", static_cast<unsigned long long>(Tag));
            const auto Candidate = Base / Name;
            if (std::filesystem::create_directory(Candidate, Ec) && !Ec) Path = Candidate;
        }
    }
    ~FScratchDir()
    {
        std::error_code Ec;
        if (!Path.empty()) std::filesystem::remove_all(Path, Ec);
    }
    FScratchDir(const FScratchDir&) = delete;
    FScratchDir& operator=(const FScratchDir&) = delete;
    bool Valid() const { return !Path.empty(); }
    std::string File(const char* Name) const { return (Path / Name).string(); }

private:
    std::filesystem::path Path;
};

struct FTally
{
    int Episodes = 0, Deaths = 0, TimedOut = 0, Eliminated = 0, Samples = 0, Fits = 0, VariantFits = 0;
};

// Per-episode invariants shared by BC and PPO collection.
void CheckEpisode(const FEpisodeOut& E, bool bPpo, FTally& T)
{
    ++T.Episodes;
    if (E.bTimedOut) ++T.TimedOut; else ++T.Eliminated;
    T.Fits += E.Fits;
    T.VariantFits += E.VariantFits;
    const double StepSeconds = FCanyonArenaSim::PhysicsDt * FCanyonArenaSim::ActionRepeat;

    for (int A = 0; A < E.NumMechs; ++A)
    {
        std::vector<const FTransition*> Seq;
        for (const auto& Tr : E.Trans) if (Tr.Agent == A) Seq.push_back(&Tr);
        if (bPpo && Seq.empty()) continue; // team-1 agents are not learners in non-self-play modes
        Check(!Seq.empty(), "every live-at-start learner has at least one sample");
        if (Seq.empty()) continue;
        T.Samples += static_cast<int>(Seq.size());

        for (std::size_t K = 0; K < Seq.size(); ++K)
        {
            const FTransition& Tr = *Seq[K];
            Check(Tr.StepIndex == static_cast<int>(K), "an agent's samples are consecutive from step 0");
            // Critic snapshot is taken before the action: its time feature is the pre-step clock.
            const float Time = Tr.CriticObs[static_cast<std::size_t>(kObsDim + 7)];
            Check(std::abs(Time - static_cast<float>(Tr.StepIndex * StepSeconds / 180.0)) < 1.e-4f,
                  "critic snapshot is the pre-action state");
            Check(std::equal(Tr.Obs.begin(), Tr.Obs.end(), Tr.CriticObs.begin()), "critic input embeds the actor observation");
            Check(Tr.bTerminal == (K + 1 == Seq.size() && Tr.bTerminal), "only the final sample can be terminal");
        }
        const FTransition& Last = *Seq.back();
        if (E.DeathStep[static_cast<std::size_t>(A)] >= 0)
        {
            ++T.Deaths;
            Check(Last.StepIndex == E.DeathStep[static_cast<std::size_t>(A)], "the fatal action is retained and nothing follows it");
            Check(Last.bTerminal, "the fatal sample is terminal");
        }
        else
            Check(Last.bTerminal, "elimination and the scored time limit both end every surviving agent's episode as terminal");
    }
}

void TestCriticKnowledge(const FCanyonMap& Map)
{
    FCanyonArenaSim Sim(&Map, 8021);
    Sim.ResetMatch(2, false);
    const auto Before = CriticGlobals(Sim);
    auto& Enemy = Sim.GetMechsMutable()[2];
    Enemy.Arsenal.Heat = 0.5 * Enemy.HeatSinks().Capacity;
    Enemy.EnemyDamageDealt += 170.;
    Enemy.Damage.ApplyWeaponImpact(ERegion::Hull, 15.f, MechChassis::EArmorFacing::Front, 0.f);
    const auto After = CriticGlobals(Sim);
    Check(After[0] == Before[0], "the critic cannot read opposing heat, hull or damage totals");
    Check(After[1][4] > Before[1][4], "the opposing team can share its own heat by radio");
    Sim.TeamComms.fill(ECanyonComms::Off);
    const auto Silent = CriticGlobals(Sim);
    Check(Silent[1][2] == 0.f && Silent[1][4] == 0.f && Silent[0][1] == Before[0][1],
          "with silent radios only public match information reaches the team critic");
}

void TestCollection(const FCanyonMap& Map, const FCanyonFitPool& Pool)
{
    FNeuralPolicyWeights Policy;
    Policy.InitRandom(7ull);
    const std::vector<FNeuralPolicyWeights> League = {Policy};

    // Both episodes start identically. The student drives team 0 in episode 2.
    // The first supervised target must still be the expert action on that state.
    {
        FEpisodeOut Demonstration, Relabelled;
        CollectBcEpisode(Map, Pool, 2, 123ull, 2, Demonstration);
        CollectBcEpisode(Map, Pool, 2, 123ull, 2, Relabelled, &Policy);
        auto SameAction = [](const FTacticalAction& A, const FTacticalAction& B)
        {
            return A.MoveForward == B.MoveForward && A.MoveStrafe == B.MoveStrafe &&
                   A.TorsoTwist == B.TorsoTwist && A.JumpJet == B.JumpJet &&
                   A.TargetChoice == B.TargetChoice && A.AimChoice == B.AimChoice && A.FireChoice == B.FireChoice;
        };
        const auto& Expert = Demonstration.Trans.at(0);
        const auto& Label = Relabelled.Trans.at(0);
        Check(Expert.Obs == Label.Obs && SameAction(Expert.Action, Label.Action), "student trajectories retain expert labels");
        Check(!SameAction(Policy.Act(Label.Obs.data(), true), Label.Action), "training target differs from the executed student action");
        Check(Demonstration.Trans.at(1).Obs != Relabelled.Trans.at(1).Obs, "the student changes the next observed state");
    }
    FTally Bc, Ppo;
    for (int Ep = 0; Ep < 12; ++Ep)
    {
        FEpisodeOut E, Again;
        CollectBcEpisode(Map, Pool, 2, 123ull, Ep, E);
        CheckEpisode(E, false, Bc);
        CollectBcEpisode(Map, Pool, 2, 123ull, Ep, Again);
        Check(E.Trans.size() == Again.Trans.size() && E.RewardSum == Again.RewardSum, "BC episodes are reproducible from (seed, episode)");
    }
    for (int Ep = 0; Ep < 10; ++Ep)
    {
        FEpisodeOut E, Again;
        CollectPpoEpisode(Map, Pool, Policy, League, 2, 50, 123ull, kPpoEpisodeBase + Ep, E);
        CheckEpisode(E, true, Ppo);
        CollectPpoEpisode(Map, Pool, Policy, League, 2, 50, 123ull, kPpoEpisodeBase + Ep, Again);
        Check(E.Trans.size() == Again.Trans.size() && E.RewardSum == Again.RewardSum, "PPO episodes are reproducible from (seed, episode)");
    }
    // Force the time-limit path independently of how quickly the current gunners eliminate a team.
    {
        auto TrucePool = Pool;
        for (auto& Build : TrucePool.Builds) Build.Groups.Members.fill(0);
        FEpisodeOut Timeout;
        CollectBcEpisode(Map, TrucePool, 2, 123ull, 0, Timeout);
        Check(Timeout.bTimedOut, "a match with weapons ungrouped reaches the time limit");
        CheckEpisode(Timeout, false, Bc);
    }
    Check(Bc.Deaths > 0, "BC episodes include deaths (terminal-action check is not vacuous)");
    Check(Ppo.Samples > 0, "PPO episodes produce samples");
    // Variant accounting: 0% requested -> none; 100% -> some, counted from the fits actually fielded.
    FTally None, All;
    for (int Ep = 0; Ep < 6; ++Ep)
    {
        FEpisodeOut E;
        CollectPpoEpisode(Map, Pool, Policy, League, 2, 0, 321ull, kPpoEpisodeBase + Ep, E);
        None.Fits += E.Fits; None.VariantFits += E.VariantFits;
        CollectPpoEpisode(Map, Pool, Policy, League, 2, 100, 321ull, kPpoEpisodeBase + Ep, E);
        All.Fits += E.Fits; All.VariantFits += E.VariantFits;
    }
    Check(None.Fits == 6 * 4 && None.VariantFits == 0, "0% variants fields only parent builds");
    Check(All.VariantFits > 0 && All.VariantFits <= All.Fits, "100% variants fields variant builds and counts them");
    std::printf("collection: BC %d eps / %d deaths / %d timed out; PPO %d eps / %d deaths / %d timed out; variant fits 0%%=%d/%d 100%%=%d/%d\n",
                Bc.Episodes, Bc.Deaths, Bc.TimedOut, Ppo.Episodes, Ppo.Deaths, Ppo.TimedOut,
                None.VariantFits, None.Fits, All.VariantFits, All.Fits);
}

void TestEvaluationSets(const FCanyonMap& Map, const FCanyonFitPool& Pool)
{
    static_assert(kValEpisodeBase + 2 * 100000 <= kTestEpisodeBase, "validation and test episode ranges are disjoint");
    static_assert(kPpoEpisodeBase + kMaxPpoEpisodeSpan <= kValEpisodeBase, "training and validation episode ranges are disjoint");
    Check(SeedFor(1ull, EStream::Val, 4000000ull) != SeedFor(1ull, EStream::Test, 4000000ull), "validation/test seed streams differ");

    FNeuralPolicyWeights Policy;
    Policy.InitRandom(11ull);
    const FEvalReport A = EvaluateSet(Map, Pool, Policy, 2, 2, EStream::Val, kValEpisodeBase, 5ull, 1);
    const FEvalReport B = EvaluateSet(Map, Pool, Policy, 2, 2, EStream::Val, kValEpisodeBase, 5ull, 3);
    Check(A.Close.Matches == 4 && A.Full.Matches == 4, "each pair is played from both sides in both layouts");
    Check(A.Score == B.Score && A.Close.Wins == B.Close.Wins, "evaluation is independent of thread count");
}

void TestBalancedTeams(const FCanyonMap& Map, const FCanyonFitPool& Pool)
{
    FRandom Rng(20261123);
    for (int Size : {8, 12})
    {
        for (int I = 0; I < 200; ++I)
        {
            const int Parent = I % Pool.ParentCount, Slot = I % Size;
            const auto Line = BalancedTeamParents(Pool, Size, Rng, Parent, Slot);
            std::array<int, 4> Counts{};
            for (int Fit : Line)
            {
                ++Counts[static_cast<std::size_t>(Pool.Builds[Fit].WeightClass)];
                Check(std::count(Line.begin(), Line.end(), Fit) == 1, "parents unique per side");
            }
            Check(Line[Slot] == Parent && std::all_of(Counts.begin(), Counts.end(), [Size](int N){ return N == Size / 4; }),
                  "forced slot and exact class quotas coexist");
        }
        FCanyonArenaSim A(&Map, 42, Pool.Builds), B(&Map, 42, Pool.Builds);
        ResetTrainingMatch(A, Pool, Size, true, 31, 100, 42);
        ResetTrainingMatch(B, Pool, Size, true, 31, 100, 42, true);
        for (int I = 0; I < Size * 2; ++I)
            Check(SameTrialFit(A.GetMechs()[I].Build.Loadout, B.GetMechs()[(I + Size) % (2 * Size)].Build.Loadout),
                  "paired side swap moves the entire lineup including each substitution");
        FEpisodeOut E;
        CollectBcEpisode(Map, Pool, Size, 8851, 0, E);
        Check(E.NumMechs == 2 * Size && !E.Trans.empty() && E.Trans.back().Agent == 2 * Size - 1,
              "full-team teacher collects the last pilot");
    }
    FNeuralPolicyWeights P;
    P.InitRandom(92);
    const auto Report = EvaluateSet(Map, Pool, P, 0, 1, EStream::Val, kValEpisodeBase, 937, 4);
    Check(Report.Eight.Matches == 4 && Report.Twelve.Matches == 4 && Report.Close.Matches == 4 && Report.Full.Matches == 4,
          "mixed validation balances both sizes and starts with side swaps");
}

void TestLegacyTrainingExploration()
{
    constexpr int Hold = kContActionDim + kTargetChoices + kAimChoices;
    constexpr int Escape = Hold + kLegacyFireChoices;
    FNeuralPolicyWeights P;
    P.InitRandom(7);
    const auto NewHead = P.ActorHead;
    EnableLegacyEscapeExploration(P);
    Check(P.ActorHead.W == NewHead.W && P.ActorHead.B == NewHead.B, "current checkpoints retain learned escape weights");
    P.ActorHead.B[Escape] = FNeuralPolicyWeights::kSuppressedChoiceBias;
    EnableLegacyEscapeExploration(P);
    std::array<float,kObsDim> Obs{};
    Obs[8] = 0.85f;
    std::array<float,kActorOutDim> Logits{};
    P.ForwardActor(Obs.data(), Logits.data());
    Check(std::abs(std::exp(Logits[Escape] - Logits[Hold]) - 0.1f) < 1.e-5f,
          "a legacy resume can explore escape without changing its initial greedy choice");
}

void TestStaleTeamBatch()
{
    FNeuralPolicyWeights P;
    P.InitRandom(68);
    const auto Before = P;
    FPolicyOptimizer Opt(P);
    FRandom Rng(789);
    std::vector<FTransition> Batch(256);
    for (std::size_t I = 0; I < Batch.size(); ++I)
    {
        auto& T = Batch[I];
        T.Action = P.Act(T.Obs.data(), false, &Rng, &T.OldLogProb);
        T.OldLogProb += 4.f; // a stale batch from a policy far from the learner
        T.Advantage = I % 2 ? 1.f : -1.f;
        T.Return = 2.f;
    }
    RunPpoUpdate(P, Opt, Batch, 799, true);
    Check(P.ActorL1.W == Before.ActorL1.W && P.ActorHead.B == Before.ActorHead.B,
          "a stale large-team batch stops before changing the actor");
    Check(P.CriticHead.B != Before.CriticHead.B, "the centralized value network still fits its returns");
}

void TestArguments()
{
    auto Parse = [](std::vector<const char*> Args, FConfig& C, std::string& Err)
    {
        C = FConfig{};
        Args.insert(Args.begin(), "trainer");
        return ParseArgs(static_cast<int>(Args.size()), const_cast<char**>(Args.data()), C, Err);
    };
    FConfig C;
    std::string Err;
    Check(Parse({}, C, Err) && C.BcEpisodes == 64 && C.PpoIters == 18 && C.TeamSize == 0 && C.OutputDir.empty() && !C.bExperiment, "mixed-team defaults");
    Check(Parse({"--bc-episodes=0", "--iters=0", "--output-dir=/tmp/x", "--seed=9", "--variant-percent=30"}, C, Err) &&
          C.BcEpisodes == 0 && C.PpoIters == 0 && C.Seed == 9 && C.VariantPercent == 30, "experiment options");
    Check(Parse({"--map=/tmp/frozen-map.bin","--output-dir=/tmp/run"}, C, Err) &&
          C.MapPath == "/tmp/frozen-map.bin", "experiment can use a pinned map");
    Check(!Parse({"--bogus=1"}, C, Err), "unknown option rejected");
    Check(!Parse({"--iters=0"}, C, Err), "--iters=0 without --output-dir rejected");
    Check(!Parse({"--bc-relabel"}, C, Err), "relabelled rollouts require an experiment directory");
    Check(Parse({"--output-dir=/tmp/x", "--bc-relabel", "--variant-percent=25"}, C, Err) &&
          C.bBcRelabel && C.VariantPercent == 25, "student rollouts accept training-fit variation");
    Check(!Parse({"--seed=5"}, C, Err), "--seed without --output-dir rejected");
    Check(!Parse({"--output-dir=/tmp/x", "--variant-percent=101"}, C, Err), "variant percent above 100 rejected");
    Check(!Parse({"--output-dir=/tmp/x", "--seed=-1"}, C, Err), "negative seed rejected");
    Check(!Parse({"--threads=abc"}, C, Err), "non-numeric value rejected");
    Check(!Parse({"--team-size=13"}, C, Err), "team size above 12 rejected");
    Check(Parse({"--team-size=12"}, C, Err) && C.TeamSize == 12, "full 12v12 accepted");
    Check(Parse({"--team-size=mixed"}, C, Err) && RolloutSize(C.TeamSize, 2) == 8 && RolloutSize(C.TeamSize, 3) == 12,
          "mixed rollouts alternate the two team sizes");
    Check(!Parse({"--output-dir="}, C, Err), "empty path rejected");
    Check(Parse({"--bc-episodes=1"}, C, Err) && C.BcEpisodes == 1, "small BC episode counts are accepted");

    // Teacher comparison options: opt-in, experiment-only, and the defaults are the v1 pipeline.
    Check(Parse({}, C, Err) && C.BcTeacher == 1 && C.BcRolloutPath.empty() && C.PolicyMotor == EMotor::V1 && C.BcMotors[0] == EMotor::V1 &&
          C.BcMotors[1] == EMotor::V1 && C.BcHoldout == 0 && !C.bBcAudit && !C.bTeacherOptions, "teacher comparison is off by default");
    Check(Parse({"--output-dir=/tmp/x", "--bc-teacher=v2", "--policy-motor=v2", "--bc-holdout=5", "--bc-audit"}, C, Err) && C.BcTeacher == 2 &&
          C.PolicyMotor == EMotor::V2 && C.BcHoldout == 5 && C.bBcAudit && C.bTeacherOptions, "the v2 teacher and its command layer can be chosen");
    Check(Parse({"--output-dir=/tmp/x", "--bc-teacher=v1"}, C, Err) && C.BcTeacher == 1 && C.bTeacherOptions, "the v1 teacher can be named");
    Check(!Parse({"--bc-teacher=v2"}, C, Err), "the teacher choice requires an experiment directory");
    Check(!Parse({"--output-dir=/tmp/x", "--bc-teacher=v3"}, C, Err), "unknown teacher rejected");
    Check(!Parse({"--output-dir=/tmp/x", "--policy-motor=v9"}, C, Err), "unknown command layer rejected");
    Check(!Parse({"--output-dir=/tmp/x", "--bc-holdout=1"}, C, Err), "a hold-out of every episode rejected");
    Check(!Parse({"--output-dir=/tmp/x", "--bc-motors=v2"}, C, Err), "fixed collection motors need a rollout actor");
    {
        // Files the parser opens live in this run's own scratch directory; the "missing" ones are guaranteed absent there.
        const FScratchDir Scratch;
        Check(Scratch.Valid(), "a private scratch directory for argument fixtures");
        const std::string MissingActor = "--bc-rollout=" + Scratch.File("no-such-actor.bin");
        const std::string UnreadPrior = "--team-doctrine=" + Scratch.File("unread.prior");
        const std::string MissingDoctrine = "--v2-doctrine=" + Scratch.File("no-such-doctrine.txt");
        Check(!Parse({"--output-dir=/tmp/x", MissingActor.c_str()}, C, Err), "a missing rollout actor is rejected");
        Check(!Parse({"--output-dir=/tmp/x", "--bc-teacher=v2", UnreadPrior.c_str()}, C, Err), "the v1 coach cannot label for the v2 teacher");
        Check(!Parse({"--output-dir=/tmp/x", MissingDoctrine.c_str()}, C, Err), "a missing doctrine file is rejected");

        FNeuralPolicyWeights Actor;
        Actor.InitRandom(5);
        const std::string Path = Scratch.File("rollout.bin");
        Check(Scratch.Valid() && Actor.SaveBinary(Path.c_str()), "rollout actor fixture saved");
        const std::string Rollout = "--bc-rollout=" + Path;
        Check(Parse({"--output-dir=/tmp/x", Rollout.c_str(), "--bc-motors=v2-nojink,v1", "--bc-teacher=v2"}, C, Err) && C.BcTeacher == 2 &&
              C.BcRolloutPath == Path && C.BcMotors[0] == EMotor::V2NoJink && C.BcMotors[1] == EMotor::V1, "a matched collection parses");
        Check(Parse({"--output-dir=/tmp/x", Rollout.c_str(), "--bc-motors=v2"}, C, Err) && C.BcMotors[0] == EMotor::V2 && C.BcMotors[1] == EMotor::V2,
              "one motor value covers both teams");
        Check(!Parse({"--output-dir=/tmp/x", Rollout.c_str(), "--bc-relabel"}, C, Err), "a matched collection cannot also relabel student rollouts");
        Check(!Parse({"--output-dir=/tmp/x", Rollout.c_str(), "--bc-episodes=0"}, C, Err), "a matched collection needs BC episodes");
    }
}

// Everything a recorded step holds except the teacher's label.
bool SameStates(const FEpisodeOut& A, const FEpisodeOut& B)
{
    if (A.Trans.size() != B.Trans.size() || A.Steps != B.Steps || A.WinningTeam != B.WinningTeam) return false;
    for (std::size_t I = 0; I < A.Trans.size(); ++I)
    {
        const auto& X = A.Trans[I];
        const auto& Y = B.Trans[I];
        if (X.Obs != Y.Obs || X.CriticObs != Y.CriticObs || X.Reward != Y.Reward || X.Return != Y.Return || X.bTerminal != Y.bTerminal ||
            X.Agent != Y.Agent || X.StepIndex != Y.StepIndex)
            return false;
    }
    return true;
}

bool SameLabel(const FTacticalAction& X, const FTacticalAction& Y)
{
    return X.MoveForward == Y.MoveForward && X.MoveStrafe == Y.MoveStrafe && X.TorsoTwist == Y.TorsoTwist && X.JumpJet == Y.JumpJet &&
           X.TargetChoice == Y.TargetChoice && X.AimChoice == Y.AimChoice && X.FireChoice == Y.FireChoice;
}

bool SameLabels(const FEpisodeOut& A, const FEpisodeOut& B)
{
    if (A.Trans.size() != B.Trans.size()) return false;
    for (std::size_t I = 0; I < A.Trans.size(); ++I)
        if (!SameLabel(A.Trans[I].Action, B.Trans[I].Action)) return false;
    return true;
}

void TestTeacherComparison(const FCanyonMap& Map, const FCanyonFitPool& Pool)
{
    const uint64_t Seed = 4242;
    const FBcOptions Defaults;

    // 1. The default collection is the original one: the v1 teacher flies both sides on an untouched simulator and its own
    //    decisions are the labels. Checked against a replay written out here.
    FEpisodeOut Plain, Explicit;
    CollectBcEpisode(Map, Pool, 8, Seed, 0, Plain);
    CollectBcEpisode(Map, Pool, 8, Seed, 0, Explicit, nullptr, 0, nullptr, nullptr, &Defaults);
    Check(!Plain.Trans.empty() && SameStates(Plain, Explicit) && SameLabels(Plain, Explicit), "default options are the original collection");
    {
        const uint64_t MatchSeed = SeedFor(Seed, EStream::Bc, 0);
        FCanyonArenaSim Sim(&Map, MatchSeed, Pool.Builds);
        ResetTrainingMatch(Sim, Pool, 8, true, kBcEpisodeBase, 0, MatchSeed);
        const int N = static_cast<int>(Sim.GetMechs().size());
        std::vector<std::vector<FTransition>> Seq(static_cast<std::size_t>(N));
        std::vector<FTacticalAction> Acts(static_cast<std::size_t>(N));
        while (!Sim.IsDone())
        {
            for (int I = 0; I < N; ++I)
            {
                if (!Sim.GetMechs()[static_cast<std::size_t>(I)].Alive()) continue;
                FTransition Tr{};
                Sim.Observe(I, Tr.Obs.data());
                Tr.Action = Acts[static_cast<std::size_t>(I)] = FCanyonHeuristicTeacher::Decide(Sim, I, Sim.GetTime());
                Seq[static_cast<std::size_t>(I)].push_back(Tr);
            }
            Sim.Step(Acts);
        }
        std::vector<FTransition> Replay;
        for (const auto& S : Seq) Replay.insert(Replay.end(), S.begin(), S.end());
        bool bSame = Replay.size() == Plain.Trans.size() && !Sim.TacticsV2[0] && !Sim.TacticsV2[1];
        for (std::size_t I = 0; bSame && I < Replay.size(); ++I)
            bSame = Replay[I].Obs == Plain.Trans[I].Obs && SameLabel(Replay[I].Action, Plain.Trans[I].Action);
        Check(bSame, "the default collection matches a hand-written v1 replay on the v1 command layer");
    }

    // 2. Audit: counting must not disturb the collection; the v1 labels move when only the clock moves, the v2 labels do not.
    FBcOptions WithV2 = Defaults;
    WithV2.Teacher = 2;
    FEpisodeOut V1Audited, V2Flown;
    FBcAudit AuditV1, AuditV2;
    CollectBcEpisode(Map, Pool, 8, Seed, 0, V1Audited, nullptr, 0, nullptr, nullptr, &Defaults, &AuditV1);
    CollectBcEpisode(Map, Pool, 8, Seed, 0, V2Flown, nullptr, 0, nullptr, nullptr, &WithV2, &AuditV2);
    Check(SameStates(Plain, V1Audited) && SameLabels(Plain, V1Audited), "the label audit does not disturb the collection");
    Check(AuditV1.Samples == static_cast<long long>(Plain.Trans.size()) && AuditV1.ClockChanged * 5 > AuditV1.Samples,
          "v1 labels change when only the clock moves");
    Check(AuditV2.Samples == static_cast<long long>(V2Flown.Trans.size()) && AuditV2.Samples > 0 && AuditV2.ClockChanged == 0,
          "v2 labels do not depend on the clock");
    Check(AuditV1.WithTarget > 0 && AuditV1.WithTarget == AuditV1.TargetPrimary + AuditV1.TargetSecondary + AuditV1.TargetUnshown &&
          AuditV2.WithTarget == AuditV2.TargetPrimary + AuditV2.TargetSecondary + AuditV2.TargetUnshown,
          "every labelled enemy is placed in or out of the observation");
    long long FinisherAsked = 0;
    for (const auto& Tr : V2Flown.Trans) FinisherAsked += Tr.Action.TargetChoice == 2;
    Check(FinisherAsked * 20 > static_cast<long long>(V2Flown.Trans.size()) * 19, "the v2 teacher asks for the most damaged known enemy");

    // 3. Matched collection: a fixed actor flies, so both teachers label bit-identical states.
    FNeuralPolicyWeights Actor;
    Actor.InitRandom(77);
    auto Matched = [&](int Teacher, int Episode, EMotor Motor, FEpisodeOut& Out, int TeamSize = 8)
    {
        FBcOptions O;
        O.Teacher = Teacher;
        O.Rollout = &Actor;
        O.Motors[0] = O.Motors[1] = Motor;
        CollectBcEpisode(Map, Pool, TeamSize, Seed, Episode, Out, nullptr, 0, nullptr, nullptr, &O);
    };
    FEpisodeOut BothV1, BothV2, OneV1, OneV2;
    Matched(1, 0, EMotor::V1, BothV1);
    Matched(2, 0, EMotor::V1, BothV2);
    Matched(1, 4, EMotor::V1, OneV1);
    Matched(2, 4, EMotor::V1, OneV2);
    Check(!BothV1.Trans.empty() && SameStates(BothV1, BothV2) && !SameLabels(BothV1, BothV2),
          "with the actor on both sides the two teachers label identical states differently");
    Check(!OneV1.Trans.empty() && SameStates(OneV1, OneV2) && !SameLabels(OneV1, OneV2),
          "with the actor on one side the two teachers label identical states differently");
    auto Recorded = [](const FEpisodeOut& E, int Size, bool& bTeam0, bool& bTeam1)
    {
        bTeam0 = bTeam1 = false;
        for (const auto& Tr : E.Trans) (Tr.Agent < Size ? bTeam0 : bTeam1) = true;
    };
    bool bTeam0 = false, bTeam1 = false;
    Recorded(BothV1, 8, bTeam0, bTeam1);
    Check(bTeam0 && bTeam1, "self-play episodes record both sides");

    // The single seat alternates per block of eight episodes, independent of format and layout: in mixed mode both sizes
    // are flown from both seats, close and full.
    struct FSeat { int Episode, Seat; };
    for (const FSeat S : {FSeat{4, 0}, FSeat{5, 0}, FSeat{7, 0}, FSeat{12, 1}, FSeat{13, 1}, FSeat{14, 1}})
    {
        const int Size = RolloutSize(0, S.Episode);
        FEpisodeOut E;
        Matched(1, S.Episode, EMotor::V1, E, Size);
        Recorded(E, Size, bTeam0, bTeam1);
        Check(E.NumMechs == 2 * Size && bTeam0 == (S.Seat == 0) && bTeam1 == (S.Seat == 1), "single-actor episodes record only the actor's seat, both seats per size");
    }

    // Fixed command layers: a different layer gives different states, still identical across the teachers, and the v2 labels
    // keep asking for a constant strafe whatever layer the recorded pilot flies on.
    FEpisodeOut MotorV1, MotorV2, NoJink;
    Matched(1, 0, EMotor::V2, MotorV1);
    Matched(2, 0, EMotor::V2, MotorV2);
    Matched(2, 0, EMotor::V2NoJink, NoJink);
    Check(SameStates(MotorV1, MotorV2) && !SameStates(MotorV1, BothV1), "the collection's command layers are fixed across teachers and do change the flight");
    bool bConstantStrafe = !NoJink.Trans.empty();
    for (const auto& Tr : NoJink.Trans) bConstantStrafe &= Tr.Action.MoveStrafe >= 0.f;
    Check(bConstantStrafe, "v2 labels do not depend on the command layer the recorded pilot flies on");

    // 4. The fit: matched arms digest the same states, hold-out scores are filled, and nothing is resampled by label.
    auto Fit = [&](int Teacher, FBcReport& Report, FNeuralPolicyWeights& Student)
    {
        FConfig Cfg;
        Cfg.BcEpisodes = 3;
        Cfg.BcEpochs = 1;
        Cfg.TeamSize = 2;
        Cfg.Threads = 3;
        Cfg.Seed = Seed;
        Cfg.BcTeacher = Teacher;
        Cfg.BcRolloutPath = "(test actor)";
        Cfg.BcRollout = Actor;
        Cfg.BcHoldout = 3;
        Cfg.bBcAudit = true;
        Cfg.bTeacherOptions = true;
        Student.InitRandom(9);
        FPolicyOptimizer Opt(Student);
        std::size_t Demos = 0;
        return RunBc(Student, Opt, Map, Pool, Cfg, Demos, &Report) && Demos > 0;
    };
    FBcReport ReportV1, ReportV2;
    FNeuralPolicyWeights StudentV1, StudentV2;
    Check(Fit(1, ReportV1, StudentV1) && Fit(2, ReportV2, StudentV2), "matched fits run");
    Check(ReportV1.bDigest && ReportV1.StateDigest == ReportV2.StateDigest && ReportV1.LabelDigest != ReportV2.LabelDigest,
          "matched arms digest identical states and different labels");
    Check(ReportV1.bHoldout && ReportV2.bHoldout && ReportV1.HoldoutEpisodes == 1 && ReportV1.After.Samples == ReportV2.After.Samples &&
          ReportV1.After.Samples > 0 && ReportV2.After.Target >= 0. && ReportV2.After.Target <= 1. && ReportV2.After.TargetCommon > 0.9,
          "held-out label scores are reported for the same states in both arms");
    Check(ReportV1.bAudit && ReportV2.bAudit && ReportV1.Audit.Samples == ReportV2.Audit.Samples && ReportV2.Audit.ClockChanged == 0,
          "the fit reports the label audit");
    Check(!SamePolicy(StudentV1, StudentV2), "the two teachers train different students");

    // 5. The policy's command layer: v1 is the original evaluation; v2 is accepted and deterministic.
    const uint64_t EvalSeed = SeedFor(Seed, EStream::Val, kValEpisodeBase);
    const auto Original = PlayEvalMatch(Map, Pool, Actor, 8, true, kValEpisodeBase, EvalSeed, 0);
    const auto NamedV1 = PlayEvalMatch(Map, Pool, Actor, 8, true, kValEpisodeBase, EvalSeed, 0, EMotor::V1);
    const auto OnV2 = PlayEvalMatch(Map, Pool, Actor, 8, true, kValEpisodeBase, EvalSeed, 0, EMotor::V2);
    const auto OnV2Again = PlayEvalMatch(Map, Pool, Actor, 8, true, kValEpisodeBase, EvalSeed, 0, EMotor::V2);
    Check(Original.Result == NamedV1.Result && Original.Dealt == NamedV1.Dealt && Original.Taken == NamedV1.Taken,
          "evaluation on the v1 command layer is the original evaluation");
    Check(OnV2.Result == OnV2Again.Result && OnV2.Dealt == OnV2Again.Dealt && OnV2.Taken == OnV2Again.Taken,
          "evaluation on the v2 command layer is deterministic");
}
} // namespace

int main()
{
    FCanyonMap Map;
    Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin");
    const FCanyonFitPool& Pool = GetCanyonFitPool();

    TestArguments();
    TestLegacyTrainingExploration();
    TestStaleTeamBatch();
    TestCriticKnowledge(Map);
    TestCollection(Map, Pool);
    TestTeacherComparison(Map, Pool);
    TestBalancedTeams(Map, Pool);
    TestEvaluationSets(Map, Pool);

    if (Failures == 0)
        std::printf("canyon_trainer_tests PASSED\n");
    return Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
