// Tests for FNeuralPolicyWeights checkpoint I/O (strict atomic v1/v2 loading, legacy migration) and ControlLogProb.
//
//   g++ -std=c++17 -O2 -ISource/MechPrototype tests/canyon_checkpoint_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_checkpoint_tests
//   /tmp/canyon_checkpoint_tests
//
// The test creates a unique directory under the system temp directory (TMPDIR if set), works inside it (so the
// relative "Saved/CanyonAI2017/..." path used by the embedded header never resolves to project files), and removes it
// on exit. It never writes into the working tree, so concurrent invocations cannot collide.

#include <array>
#include <cmath>
#include <limits>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "CanyonTrainedWeights.h"

using namespace CanyonAI2017;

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

// ---------------------------------------------------------------------------------------------------------------------
// An independent legacy (v1) network: 92 -> 128 -> 128 -> 15 actor, 108 -> 128 -> 128 -> 1 critic.
// ---------------------------------------------------------------------------------------------------------------------
struct FRawLayer
{
    int In = 0, Out = 0;
    std::vector<float> W, B;
};

FRawLayer RandomRaw(int In, int Out, FRandom& Rng, float Scale)
{
    FRawLayer L;
    L.In = In;
    L.Out = Out;
    L.W.resize(static_cast<std::size_t>(In * Out));
    L.B.resize(static_cast<std::size_t>(Out));
    for (float& V : L.W) V = static_cast<float>(Rng.Normal()) * Scale;
    for (float& V : L.B) V = static_cast<float>(Rng.Normal()) * 0.1f;
    return L;
}

struct FLegacyNet
{
    FRawLayer A1, A2, AH, C1, C2, CH;
    std::array<float, 4> LogStd{-0.55f, -0.55f, -0.65f, -0.85f};
};

FLegacyNet MakeLegacy(uint64_t Seed)
{
    FRandom Rng(Seed);
    FLegacyNet N;
    N.A1 = RandomRaw(kLegacyObsDim, kHiddenDim, Rng, 0.18f);
    N.A2 = RandomRaw(kHiddenDim, kHiddenDim, Rng, 0.12f);
    N.AH = RandomRaw(kHiddenDim, kLegacyActorOutDim, Rng, 0.2f);
    N.C1 = RandomRaw(kLegacyCriticInputDim, kHiddenDim, Rng, 0.15f);
    N.C2 = RandomRaw(kHiddenDim, kHiddenDim, Rng, 0.12f);
    N.CH = RandomRaw(kHiddenDim, 1, Rng, 0.2f);
    return N;
}

std::vector<float> RawForward(const FRawLayer& L, const std::vector<float>& X)
{
    std::vector<float> Y(static_cast<std::size_t>(L.Out));
    for (int O = 0; O < L.Out; ++O)
    {
        double S = L.B[static_cast<std::size_t>(O)];
        for (int I = 0; I < L.In; ++I) S += static_cast<double>(L.W[static_cast<std::size_t>(O * L.In + I)]) * X[static_cast<std::size_t>(I)];
        Y[static_cast<std::size_t>(O)] = static_cast<float>(S);
    }
    return Y;
}

std::vector<float> Tanh(std::vector<float> V)
{
    for (float& X : V) X = std::tanh(X);
    return V;
}

std::vector<float> LegacyActor(const FLegacyNet& N, const std::vector<float>& Obs92)
{
    return RawForward(N.AH, Tanh(RawForward(N.A2, Tanh(RawForward(N.A1, Obs92)))));
}

float LegacyCritic(const FLegacyNet& N, const std::vector<float>& In108)
{
    return RawForward(N.CH, Tanh(RawForward(N.C2, Tanh(RawForward(N.C1, In108)))))[0];
}

// Writes a checkpoint with explicit per-layer dimensions so tests can build legacy, current and mixed files.
struct FDims { int A1In, AHOut, C1In; };

bool WriteFile(const std::string& Path, const FLegacyNet& N, FDims D, std::size_t ExtraBytes = 0, bool bBadMagic = false,
               int Hidden = kHiddenDim, float PoisonFirstWeight = 0.f)
{
    std::FILE* F = std::fopen(Path.c_str(), "wb");
    if (!F) return false;
    const uint32_t Magic = bBadMagic ? 0x12345678u : 0x37313032u;
    const uint32_t H = static_cast<uint32_t>(Hidden);
    std::fwrite(&Magic, 4, 1, F);
    std::fwrite(&H, 4, 1, F);
    FRandom Fill(99);
    auto Layer = [&](int In, int Out, const FRawLayer* Src, bool bPoison)
    {
        std::fwrite(&In, 4, 1, F);
        std::fwrite(&Out, 4, 1, F);
        std::vector<float> W(static_cast<std::size_t>(In * Out)), B(static_cast<std::size_t>(Out));
        for (int O = 0; O < Out; ++O)
            for (int I = 0; I < In; ++I)
                W[static_cast<std::size_t>(O * In + I)] =
                    (Src && O < Src->Out && I < Src->In) ? Src->W[static_cast<std::size_t>(O * Src->In + I)] : static_cast<float>(Fill.Normal()) * 0.1f;
        for (int O = 0; O < Out; ++O)
            B[static_cast<std::size_t>(O)] = (Src && O < Src->Out) ? Src->B[static_cast<std::size_t>(O)] : 0.f;
        if (bPoison && !W.empty()) W[0] = PoisonFirstWeight;
        std::fwrite(W.data(), sizeof(float), W.size(), F);
        std::fwrite(B.data(), sizeof(float), B.size(), F);
    };
    Layer(D.A1In, kHiddenDim, &N.A1, PoisonFirstWeight != 0.f);
    Layer(kHiddenDim, kHiddenDim, &N.A2, false);
    Layer(kHiddenDim, D.AHOut, &N.AH, false);
    std::fwrite(N.LogStd.data(), sizeof(float), 4, F);
    Layer(D.C1In, kHiddenDim, &N.C1, false);
    Layer(kHiddenDim, kHiddenDim, &N.C2, false);
    Layer(kHiddenDim, 1, &N.CH, false);
    for (std::size_t I = 0; I < ExtraBytes; ++I) std::fputc(0, F);
    return std::fclose(F) == 0;
}

constexpr FDims kV1{kLegacyObsDim, kLegacyActorOutDim, kLegacyCriticInputDim};

bool SameLayer(const FLinearLayer& A, const FLinearLayer& B)
{
    return A.InDim == B.InDim && A.OutDim == B.OutDim && A.W == B.W && A.B == B.B;
}

bool SamePolicy(const FNeuralPolicyWeights& A, const FNeuralPolicyWeights& B)
{
    return SameLayer(A.ActorL1, B.ActorL1) && SameLayer(A.ActorL2, B.ActorL2) && SameLayer(A.ActorHead, B.ActorHead) &&
           SameLayer(A.CriticL1, B.CriticL1) && SameLayer(A.CriticL2, B.CriticL2) && SameLayer(A.CriticHead, B.CriticHead) &&
           A.LogStd == B.LogStd;
}

std::vector<char> ReadAll(const std::string& Path)
{
    std::vector<char> Data;
    if (std::FILE* F = std::fopen(Path.c_str(), "rb"))
    {
        char Buf[4096];
        std::size_t N;
        while ((N = std::fread(Buf, 1, sizeof(Buf), F)) > 0) Data.insert(Data.end(), Buf, Buf + N);
        std::fclose(F);
    }
    return Data;
}

void WriteBytes(const std::string& Path, const char* Data, std::size_t Size)
{
    if (std::FILE* F = std::fopen(Path.c_str(), "wb"))
    {
        std::fwrite(Data, 1, Size, F);
        std::fclose(F);
    }
}

std::vector<float> RandomVec(FRandom& Rng, int N, double Scale = 1.)
{
    std::vector<float> V(static_cast<std::size_t>(N));
    for (float& X : V) X = static_cast<float>(Rng.Normal() * Scale);
    return V;
}

// Actor and critic of a migrated policy must equal the legacy network on the legacy part of the input, whatever the new
// input value is, including non-zero team/match globals.
void CheckEquivalence(const FNeuralPolicyWeights& P, const FLegacyNet& N, const char* Label)
{
    FRandom Rng(4242);
    float WorstActor = 0.f, WorstCritic = 0.f;
    bool bSuppressed = true;
    for (int Trial = 0; Trial < 24; ++Trial)
    {
        std::vector<float> OriginalObs = RandomVec(Rng, N.A1.In, 0.7);
        std::vector<float> Globals = RandomVec(Rng, 16, 1.5); // non-zero globals
        std::vector<float> CurrentObs = OriginalObs;
        while (CurrentObs.size() < kObsDim) CurrentObs.push_back(static_cast<float>(Rng.Normal() * 3.));
        std::array<float, kActorOutDim> Out{};
        P.ForwardActor(CurrentObs.data(), Out.data());
        const auto Ref = LegacyActor(N, OriginalObs);
        for (int K = 0; K < N.AH.Out; ++K) WorstActor = std::max(WorstActor, std::abs(Out[static_cast<std::size_t>(K)] - Ref[static_cast<std::size_t>(K)]));
        bSuppressed = bSuppressed && Out[kActorOutDim - 1] < -1.e5f;

        std::vector<float> OriginalCritic = OriginalObs;
        OriginalCritic.insert(OriginalCritic.end(), Globals.begin(), Globals.end());
        std::vector<float> CurrentCritic = CurrentObs;
        CurrentCritic.insert(CurrentCritic.end(), Globals.begin(), Globals.end());
        WorstCritic = std::max(WorstCritic, std::abs(P.ForwardCritic(CurrentCritic.data()) - LegacyCritic(N, OriginalCritic)));
    }
    char Msg[160];
    std::snprintf(Msg, sizeof(Msg), "%s: actor logits equal the legacy network (worst %.2e)", Label, static_cast<double>(WorstActor));
    Check(WorstActor < 1.e-4f, Msg);
    std::snprintf(Msg, sizeof(Msg), "%s: critic equals the legacy network with non-zero globals (worst %.2e)", Label, static_cast<double>(WorstCritic));
    Check(WorstCritic < 1.e-4f, Msg);
    if (N.AH.Out == kLegacyActorOutDim) Check(bSuppressed, "the new fire choice is suppressed");
    Check(P.CriticL1.InDim == kCriticInputDim && P.ActorL1.InDim == kObsDim && P.ActorHead.OutDim == kActorOutDim, "migrated dims are current");
    for (int O = 0; O < kHiddenDim; ++O)
    {
        for (int I = N.A1.In; I < kObsDim; ++I)
        {
            Check(P.ActorL1.W[static_cast<std::size_t>(O * kObsDim + I)] == 0.f, "added actor column starts at zero");
            Check(P.CriticL1.W[static_cast<std::size_t>(O * kCriticInputDim + I)] == 0.f, "added critic column starts at zero");
        }
    }
}

// Deterministic and sampled actions of a migrated legacy policy never choose the suppressed fifth fire choice, and the
// deterministic choice is the legacy argmax over the first four.
void CheckLegacyEscapeBehavior(const FNeuralPolicyWeights& P, const FLegacyNet& N)
{
    FRandom Rng(77), Sample(78);
    bool bNeverEscape = true, bSameArgmax = true;
    for (int Trial = 0; Trial < 400; ++Trial)
    {
        std::vector<float> CurrentObs = RandomVec(Rng, kObsDim, 0.8);
        const FTacticalAction Det = P.Act(CurrentObs.data(), true);
        const auto Ref = LegacyActor(N, std::vector<float>(CurrentObs.begin(), CurrentObs.begin() + kLegacyObsDim));
        const int LegacyFire = FNeuralPolicyWeights::ArgMax(&Ref[kContActionDim + kTargetChoices + kAimChoices], kLegacyFireChoices);
        bSameArgmax = bSameArgmax && Det.FireChoice == LegacyFire;
        bNeverEscape = bNeverEscape && Det.FireChoice != 4;
        for (int S = 0; S < 25; ++S) bNeverEscape = bNeverEscape && P.Act(CurrentObs.data(), false, &Sample).FireChoice != 4;
    }
    Check(bSameArgmax, "deterministic fire choice equals the legacy argmax");
    Check(bNeverEscape, "a migrated legacy policy never selects EscapeSprint, deterministic or sampled");
}

// ---------------------------------------------------------------------------------------------------------------------
void TestLegacyAndRoundTrip()
{
    const FLegacyNet Net = MakeLegacy(2017);
    const std::string V1 = "ckpt_test_v1.bin", CurrentA = "ckpt_test_current_a.bin", CurrentB = "ckpt_test_current_b.bin";
    Check(WriteFile(V1, Net, kV1), "wrote v1 file");

    FNeuralPolicyWeights P;
    Check(P.LoadBinary(V1.c_str()), "v1 checkpoint loads");
    Check(P.LogStd == Net.LogStd, "log-std restored");
    CheckEquivalence(P, Net, "v1 load");
    CheckLegacyEscapeBehavior(P, Net);

    // Save as current, reload: identical policy; saving again: byte-identical file (stable, idempotent).
    Check(P.SaveBinary(CurrentA.c_str()), "current save");
    FNeuralPolicyWeights Q;
    Check(Q.LoadBinary(CurrentA.c_str()) && SamePolicy(P, Q), "current round trip");
    CheckEquivalence(Q, Net, "current reload");
    Check(Q.SaveBinary(CurrentB.c_str()) && ReadAll(CurrentA) == ReadAll(CurrentB), "current re-save is byte-identical");

    FLegacyNet RadioPilot = MakeLegacy(15);
    FRandom Rng(37);
    RadioPilot.A1 = RandomRaw(kV2ObsDim, kHiddenDim, Rng, 0.18f);
    RadioPilot.AH = RandomRaw(kHiddenDim, kActorOutDim, Rng, 0.2f);
    RadioPilot.C1 = RandomRaw(kV2CriticInputDim, kHiddenDim, Rng, 0.15f);
    Check(WriteFile(V1, RadioPilot, {kV2ObsDim, kActorOutDim, kV2CriticInputDim}) && P.LoadBinary(V1.c_str()), "93-input radio pilot loads");
    CheckEquivalence(P, RadioPilot, "v2 migration");

    // A fresh random current policy round trips too.
    FNeuralPolicyWeights R;
    R.InitRandom(5);
    Check(R.SaveBinary(CurrentA.c_str()), "random policy save");
    FNeuralPolicyWeights R2;
    Check(R2.LoadBinary(CurrentA.c_str()) && SamePolicy(R, R2), "random policy round trip");
    std::remove(V1.c_str()); std::remove(CurrentA.c_str()); std::remove(CurrentB.c_str());
}

void TestMalformedFiles()
{
    const FLegacyNet Net = MakeLegacy(31);
    const FDims V2{kObsDim, kActorOutDim, kCriticInputDim};
    const std::string Path = "ckpt_test_bad.bin";

    FNeuralPolicyWeights Live;
    Live.InitRandom(123);
    FNeuralPolicyWeights Snapshot = Live;
    auto Rejected = [&](const char* What)
    {
        const bool bRejected = !Live.LoadBinary(Path.c_str());
        Check(bRejected, What);
        Check(SamePolicy(Live, Snapshot), "a rejected file leaves the live policy untouched");
    };

    Check(!Live.LoadBinary("ckpt_test_does_not_exist.bin") && SamePolicy(Live, Snapshot), "missing file rejected without change");

    WriteFile(Path, Net, kV1, 0, true);
    Rejected("bad magic rejected");
    WriteFile(Path, Net, kV1, 0, false, 64);
    Rejected("wrong hidden size rejected");
    // Mix all three supported input widths with both output heads.
    for (int A1 : {kLegacyObsDim, kV2ObsDim, kObsDim})
        for (int AH : {kLegacyActorOutDim, kActorOutDim})
            for (int C1 : {kLegacyCriticInputDim, kV2CriticInputDim, kCriticInputDim})
            {
                const bool bAllLegacy = A1 == kLegacyObsDim && AH == kLegacyActorOutDim && C1 == kLegacyCriticInputDim;
                const bool bAllCurrent = A1 != kLegacyObsDim && AH == kActorOutDim && C1 == A1 + 16;
                WriteFile(Path, Net, {A1, AH, C1});
                if (bAllLegacy || bAllCurrent)
                {
                    FNeuralPolicyWeights Ok;
                    Check(Ok.LoadBinary(Path.c_str()), "coherent shape accepted");
                }
                else
                    Rejected("mixed legacy/current shapes rejected");
            }
    WriteFile(Path, Net, kV1, 3);
    Rejected("trailing bytes rejected");
    WriteFile(Path, Net, V2, 1);
    Rejected("trailing byte after a current file rejected");
    WriteFile(Path, Net, kV1, 0, false, kHiddenDim, std::nanf(""));
    Rejected("NaN weight rejected");
    WriteFile(Path, Net, V2, 0, false, kHiddenDim, std::numeric_limits<float>::infinity());
    Rejected("infinite weight rejected");
    WriteFile(Path, Net, {kLegacyObsDim + 5, kLegacyActorOutDim, kLegacyCriticInputDim});
    Rejected("unknown actor input width rejected");

    // Truncation at many points, for both versions: header, layer headers, mid-payload and one byte short.
    for (const FDims& D : {kV1, V2})
    {
        WriteFile(Path, Net, D);
        const std::vector<char> Whole = ReadAll(Path);
        std::vector<std::size_t> Cuts = {0, 1, 3, 4, 7, 8, 11, 12, 15, 16, 19, 20, Whole.size() - 1, Whole.size() - 4, Whole.size() / 2};
        for (std::size_t Cut = 24; Cut < Whole.size(); Cut += Whole.size() / 41 + 1) Cuts.push_back(Cut);
        bool bAll = true, bUntouched = true;
        for (const std::size_t Cut : Cuts)
        {
            WriteBytes(Path, Whole.data(), std::min(Cut, Whole.size() - 1));
            bAll = bAll && !Live.LoadBinary(Path.c_str());
            bUntouched = bUntouched && SamePolicy(Live, Snapshot);
        }
        Check(bAll, "every truncation point is rejected");
        Check(bUntouched, "truncated files never change the live policy");
    }
    std::remove(Path.c_str());
}

void TestEmbeddedMigration()
{
    const FLegacyNet Net = MakeLegacy(555);

    // Mimic CanyonTrainedWeights.h: InitRandom, then legacy actor vectors assigned, then the upgrade.
    FNeuralPolicyWeights P;
    P.InitRandom(20171019ull);
    const FNeuralPolicyWeights Before = P;
    P.ActorL1.W = Net.A1.W;
    P.ActorL1.B = Net.A1.B;
    P.ActorL2.W = Net.A2.W;
    P.ActorL2.B = Net.A2.B;
    P.ActorHead.W = Net.AH.W;
    P.ActorHead.B = Net.AH.B;
    P.LogStd = Net.LogStd;
    Check(P.UpgradeLegacyEmbeddedActor(), "embedded legacy actor upgrades");
    Check(SameLayer(P.CriticL1, Before.CriticL1) && SameLayer(P.CriticHead, Before.CriticHead), "embedded upgrade leaves the current critic alone");
    // Actor equivalence (critic is the random one, so only the actor is compared here).
    FRandom Rng(9);
    float Worst = 0.f;
    for (int T = 0; T < 12; ++T)
    {
        std::vector<float> Obs92 = RandomVec(Rng, kLegacyObsDim, 0.7), CurrentObs = Obs92;
        CurrentObs.resize(kObsDim, 2.5f);
        std::array<float, kActorOutDim> Out{};
        P.ForwardActor(CurrentObs.data(), Out.data());
        const auto Ref = LegacyActor(Net, Obs92);
        for (int K = 0; K < kLegacyActorOutDim; ++K) Worst = std::max(Worst, std::abs(Out[static_cast<std::size_t>(K)] - Ref[static_cast<std::size_t>(K)]));
    }
    Check(Worst < 1.e-4f, "embedded actor equals the legacy network");
    CheckLegacyEscapeBehavior(P, Net);

    const FNeuralPolicyWeights Once = P;
    Check(P.UpgradeLegacyEmbeddedActor() && SamePolicy(P, Once), "embedded upgrade is idempotent");
    Check(P.UpgradeLegacyEmbeddedActor() && SamePolicy(P, Once), "embedded upgrade is idempotent a second time");

    // A legacy critic inside an embedded/raw policy migrates with zero observation columns after 92.
    FNeuralPolicyWeights W = P;
    W.CriticL1.W = Net.C1.W;
    W.CriticL1.B = Net.C1.B;
    W.CriticL2.W = Net.C2.W;
    W.CriticL2.B = Net.C2.B;
    W.CriticHead.W = Net.CH.W;
    W.CriticHead.B = Net.CH.B;
    Check(W.UpgradeLegacyEmbeddedActor(), "legacy critic upgrades");
    CheckEquivalence(W, Net, "embedded legacy critic");

    // Mixed or inconsistent shapes are refused and leave the policy unchanged.
    FNeuralPolicyWeights M;
    M.InitRandom(1);
    M.ActorL1.W = Net.A1.W; // legacy actor input, current head
    M.ActorL1.B = Net.A1.B;
    const FNeuralPolicyWeights MSnap = M;
    Check(!M.UpgradeLegacyEmbeddedActor() && SamePolicy(M, MSnap), "mixed actor shapes refused without change");
    FNeuralPolicyWeights Empty;
    Check(!Empty.UpgradeLegacyEmbeddedActor(), "an empty policy is refused");

    // The real embedded header produces a current, upgrade-stable policy.
    const FNeuralPolicyWeights Embedded = LoadEmbeddedCanyonPolicy();
    FNeuralPolicyWeights E2 = Embedded;
    Check(E2.UpgradeLegacyEmbeddedActor() && SamePolicy(E2, Embedded), "the embedded policy is current and stable under upgrade");
}

void TestControlLogProb()
{
    using W = FNeuralPolicyWeights;
    // Finite-difference check of the mean derivative: inside, both endpoints, near and far tails.
    double WorstRel = 0.;
    int Cases = 0;
    for (const float Action : {-1.f, -0.6f, 0.f, 0.37f, 0.999f, 1.f})
        for (float Mean = -3.f; Mean <= 3.f; Mean += 0.29f)
            for (const float Std : {0.11f, 0.4f, 1.1f, 1.35f})
            {
                float D = 0.f;
                const float LogP = W::ControlLogProb(Action, Mean, Std, &D);
                Check(std::isfinite(LogP) && std::isfinite(D), "control log-prob and derivative are finite");
                const double H = 1.e-3;
                const double Fd = (static_cast<double>(W::ControlLogProb(Action, static_cast<float>(Mean + H), Std)) -
                                   W::ControlLogProb(Action, static_cast<float>(Mean - H), Std)) / (2. * H);
                WorstRel = std::max(WorstRel, std::abs(Fd - D) / (1. + std::abs(D)));
                ++Cases;
            }
    char Msg[120];
    std::snprintf(Msg, sizeof(Msg), "mean derivative matches finite differences (%d cases, worst %.2e)", Cases, WorstRel);
    Check(WorstRel < 2.e-3, Msg);

    // Sign of the endpoint derivatives: raising the mean raises P(action = +1) and lowers P(action = -1).
    float D = 0.f;
    W::ControlLogProb(1.f, 0.2f, 0.5f, &D);
    Check(D > 0.f, "upper-endpoint derivative is positive");
    W::ControlLogProb(-1.f, 0.2f, 0.5f, &D);
    Check(D < 0.f, "lower-endpoint derivative is negative");

    // Probability mass: P(>=1) + integral of the interior density + P(<=-1) = 1.
    for (const float Mean : {-1.4f, -0.3f, 0.5f, 1.2f})
        for (const float Std : {0.2f, 0.6f, 1.3f})
        {
            double Mass = std::exp(static_cast<double>(W::ControlLogProb(1.f, Mean, Std))) +
                          std::exp(static_cast<double>(W::ControlLogProb(-1.f, Mean, Std)));
            const int Steps = 4000;
            for (int I = 0; I < Steps; ++I)
            {
                const double A = -1. + 2. * (I + 0.5) / Steps;
                Mass += std::exp(static_cast<double>(W::ControlLogProb(static_cast<float>(A), Mean, Std))) * (2. / Steps);
            }
            Check(std::abs(Mass - 1.) < 2.e-4, "endpoint masses plus interior density integrate to one");
        }

    // Deep tail stays finite and follows the Gaussian asymptote: log Q(u) ~ -u^2/2 - log(u*sqrt(2*pi)), d/dmean ~ u/std.
    W::ControlLogProb(1.f, -30.f, 1.f, &D);
    const float Deep = W::ControlLogProb(1.f, -30.f, 1.f, &D);
    Check(std::isfinite(Deep) && Deep < -400.f && std::abs(D - 31.f) < 0.05f, "deep tail is finite with the right slope");
    Check(std::abs(W::ControlLogProb(1.f, 40.f, 1.f)) < 1.e-6f, "a mean far inside the clamp has certain endpoint mass");

    // Act's reported log-prob equals EvaluateActionLogProb for the action it actually returned, including clamped ones.
    FNeuralPolicyWeights P;
    P.InitRandom(8);
    P.LogStd = {0.3f, 0.3f, 0.3f, 0.3f}; // widest noise: many samples land on an endpoint
    FRandom Rng(10), Obs(11);
    int Clamped = 0;
    double WorstGap = 0.;
    for (int Trial = 0; Trial < 400; ++Trial)
    {
        std::vector<float> O = RandomVec(Obs, kObsDim, 0.8);
        float LogP = 0.f;
        const FTacticalAction A = P.Act(O.data(), false, &Rng, &LogP);
        for (const float V : {A.MoveForward, A.MoveStrafe, A.TorsoTwist, A.JumpJet}) if (std::abs(V) >= 1.f) ++Clamped;
        WorstGap = std::max(WorstGap, std::abs(static_cast<double>(LogP) - P.EvaluateActionLogProb(O.data(), A)));
    }
    Check(Clamped > 100, "the sampling test exercised clamped actions");
    Check(WorstGap < 1.e-4, "Act and EvaluateActionLogProb agree on log-probability");
}

// Unique scratch directory, entered for the lifetime of the test and deleted afterwards.
class FScratchDir
{
public:
    FScratchDir()
    {
        namespace fs = std::filesystem;
        std::error_code Ec;
        Previous = fs::current_path(Ec);
        const fs::path Base = fs::temp_directory_path(Ec);
        std::random_device Entropy;
        for (int Attempt = 0; Attempt < 100 && !bReady; ++Attempt)
        {
            const auto Tick = std::chrono::steady_clock::now().time_since_epoch().count();
            const fs::path Candidate = Base / ("canyon_checkpoint_tests_" + std::to_string(Tick) + "_" + std::to_string(Entropy()) + "_" + std::to_string(Attempt));
            if (fs::create_directory(Candidate, Ec) && !Ec)
            {
                Dir = Candidate;
                fs::current_path(Dir, Ec);
                bReady = !Ec;
            }
        }
    }
    ~FScratchDir()
    {
        std::error_code Ec;
        if (!Dir.empty())
        {
            std::filesystem::current_path(Previous, Ec);
            std::filesystem::remove_all(Dir, Ec); // only the directory this object created
        }
    }
    FScratchDir(const FScratchDir&) = delete;
    FScratchDir& operator=(const FScratchDir&) = delete;
    bool Ready() const { return bReady; }

private:
    std::filesystem::path Dir, Previous;
    bool bReady = false;
};
} // namespace

int main()
{
    FScratchDir Scratch;
    if (!Scratch.Ready())
    {
        std::printf("FAIL: could not create a unique scratch directory\n");
        return EXIT_FAILURE;
    }
    TestLegacyAndRoundTrip();
    TestMalformedFiles();
    TestEmbeddedMigration();
    TestControlLogProb();
    if (Failures == 0) std::printf("canyon_checkpoint_tests PASSED\n");
    return Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
