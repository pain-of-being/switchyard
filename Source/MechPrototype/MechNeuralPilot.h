#pragma once

// Pure C++17 Loadout- & Team-Conditioned Neural Pilot Policy (MLP Actor + Centralized Value Critic).
// Zero external dependencies: runs identically in standalone 16-core Linux MAPPO training,
// portable C++ unit tests, and Unreal Engine 5.8 runtime bot controllers.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "CanyonTacticalGym.h"

namespace CanyonAI2017
{
inline constexpr int kHiddenDim = 128;
// Centralized critic sees own obs (kObsDim) + team/match summary (16 floats)
inline constexpr int kLegacyCriticInputDim = kLegacyObsDim + 16; // 108
inline constexpr int kV2CriticInputDim = kV2ObsDim + 16;
inline constexpr int kCriticInputDim = kObsDim + 16;
// Actor outputs: 4 continuous means + 4 target logits + 3 aim logits + fire logits
inline constexpr int kLegacyActorOutDim = kContActionDim + kTargetChoices + kAimChoices + kLegacyFireChoices; // 15
inline constexpr int kActorOutDim = kContActionDim + kTargetChoices + kAimChoices + kFireChoices;             // 16

struct FLinearLayer
{
    int InDim = 0;
    int OutDim = 0;
    std::vector<float> W; // Row-major [OutDim x InDim]
    std::vector<float> B; // [OutDim]

    void Init(int In, int Out, FRandom& Rng, float Gain = 1.0f)
    {
        InDim = In;
        OutDim = Out;
        W.resize(static_cast<std::size_t>(Out * In));
        B.assign(static_cast<std::size_t>(Out), 0.f);
        const float Scale = Gain * std::sqrt(2.0f / static_cast<float>(In + Out));
        for (float& Val : W) Val = static_cast<float>(Rng.Normal()) * Scale;
    }

    void Forward(const float* X, float* Y) const
    {
        for (int O = 0; O < OutDim; ++O)
        {
            const float* Row = &W[static_cast<std::size_t>(O * InDim)];
            float Sum = B[static_cast<std::size_t>(O)];
            for (int I = 0; I < InDim; ++I) Sum += Row[I] * X[I];
            Y[O] = Sum;
        }
    }
};

struct FNeuralPolicyWeights
{
    FLinearLayer ActorL1;
    FLinearLayer ActorL2;
    FLinearLayer ActorHead;
    std::array<float, kContActionDim> LogStd{-0.55f, -0.55f, -0.65f, -0.85f};

    FLinearLayer CriticL1;
    FLinearLayer CriticL2;
    FLinearLayer CriticHead;

    void InitRandom(uint64_t Seed = 42)
    {
        FRandom Rng(Seed);
        ActorL1.Init(kObsDim, kHiddenDim, Rng, 1.15f);
        ActorL2.Init(kHiddenDim, kHiddenDim, Rng, 1.15f);
        ActorHead.Init(kHiddenDim, kActorOutDim, Rng, 0.15f);
        LogStd = {-0.55f, -0.55f, -0.65f, -0.85f};

        CriticL1.Init(kCriticInputDim, kHiddenDim, Rng, 1.15f);
        CriticL2.Init(kHiddenDim, kHiddenDim, Rng, 1.15f);
        CriticHead.Init(kHiddenDim, 1, Rng, 0.25f);
    }

    // ---- Checkpoint shapes ---------------------------------------------------------------------------------------
    // v1 (legacy):  actor 92 -> 128 -> 128 -> 15,  critic 108 -> 128 -> 128 -> 1, critic input = [92 obs | 16 globals].
    // v2: 93 observations and 16 actor outputs. v3 adds six squad observations, keeping all actions.
    // New observation columns start at zero weight. The critic's 16 global features retain their weights.
    // A v1 actor also gains a suppressed, zero-weight EscapeSprint output.
    static constexpr float kSuppressedChoiceBias = -1.e6f;

    static bool HasShape(const FLinearLayer& L, int In, int Out)
    {
        return In > 0 && Out > 0 && L.W.size() == static_cast<std::size_t>(In) * static_cast<std::size_t>(Out) &&
               L.B.size() == static_cast<std::size_t>(Out);
    }

    static void SetDims(FLinearLayer& L, int In, int Out) { L.InDim = In; L.OutDim = Out; }

    // Preserve the old observations and move any centralized globals behind the new inputs.
    // Embedded headers can assign weight vectors without updating InDim, so infer their shape from payload sizes.
    static void ExpandInputs(FLinearLayer& L, int OldObs, int Globals)
    {
        const int OldIn = OldObs + Globals, NewIn = kObsDim + Globals;
        if (OldObs != kObsDim)
        {
            std::vector<float> W(static_cast<std::size_t>(kHiddenDim * NewIn), 0.f);
            for (int O = 0; O < kHiddenDim; ++O)
            {
                const auto From = L.W.begin() + O * OldIn;
                auto To = W.begin() + O * NewIn;
                std::copy_n(From, OldObs, To);
                std::copy_n(From + OldObs, Globals, To + kObsDim);
            }
            L.W = std::move(W);
        }
        SetDims(L, NewIn, kHiddenDim);
    }

    bool UpgradeActorShapes()
    {
        if (!HasShape(ActorL2, kHiddenDim, kHiddenDim)) return false;
        for (int OldObs : {kLegacyObsDim, kV2ObsDim, kObsDim})
        {
            const bool Legacy = OldObs == kLegacyObsDim;
            if (!HasShape(ActorL1, OldObs, kHiddenDim) ||
                !HasShape(ActorHead, kHiddenDim, Legacy ? kLegacyActorOutDim : kActorOutDim)) continue;
            ExpandInputs(ActorL1, OldObs, 0);
            if (Legacy)
            {
                ActorHead.W.resize(static_cast<std::size_t>(kActorOutDim * kHiddenDim), 0.f);
                ActorHead.B.resize(kActorOutDim, kSuppressedChoiceBias);
            }
            SetDims(ActorL2, kHiddenDim, kHiddenDim);
            SetDims(ActorHead, kHiddenDim, kActorOutDim);
            return true;
        }
        return false;
    }

    bool UpgradeCriticShape()
    {
        if (!HasShape(CriticL2, kHiddenDim, kHiddenDim) || !HasShape(CriticHead, kHiddenDim, 1)) return false;
        for (int OldObs : {kLegacyObsDim, kV2ObsDim, kObsDim})
        {
            if (!HasShape(CriticL1, OldObs + 16, kHiddenDim)) continue;
            ExpandInputs(CriticL1, OldObs, 16);
            SetDims(CriticL2, kHiddenDim, kHiddenDim);
            SetDims(CriticHead, kHiddenDim, 1);
            return true;
        }
        return false;
    }

    // Embedded (header) policies carry actor weights only; the critic is whatever InitRandom produced, or a legacy
    // critic. Each part may independently be legacy or current. All-or-nothing, and safe to call repeatedly.
    bool UpgradeLegacyEmbeddedActor()
    {
        FNeuralPolicyWeights Staged = *this;
        if (!Staged.UpgradeActorShapes() || !Staged.UpgradeCriticShape()) return false;
        *this = std::move(Staged);
        return true;
    }

    void ForwardActor(const float* Obs, float* OutLogits, float* H1Out = nullptr, float* H2Out = nullptr) const
    {
        std::array<float, kHiddenDim> H1{}, H2{};
        ActorL1.Forward(Obs, H1.data());
        for (float& V : H1) V = std::tanh(V);
        ActorL2.Forward(H1.data(), H2.data());
        for (float& V : H2) V = std::tanh(V);
        ActorHead.Forward(H2.data(), OutLogits);
        if (H1Out) std::copy(H1.begin(), H1.end(), H1Out);
        if (H2Out) std::copy(H2.begin(), H2.end(), H2Out);
    }

    float ForwardCritic(const float* CentralizedObs, float* H1Out = nullptr, float* H2Out = nullptr) const
    {
        std::array<float, kHiddenDim> H1{}, H2{};
        CriticL1.Forward(CentralizedObs, H1.data());
        for (float& V : H1) V = std::tanh(V);
        CriticL2.Forward(H1.data(), H2.data());
        for (float& V : H2) V = std::tanh(V);
        float Val = 0.f;
        CriticHead.Forward(H2.data(), &Val);
        if (H1Out) std::copy(H1.begin(), H1.end(), H1Out);
        if (H2Out) std::copy(H2.begin(), H2.end(), H2Out);
        return Val;
    }

    static void Softmax(const float* Logits, int N, float* Probs)
    {
        float MaxL = Logits[0];
        for (int I = 1; I < N; ++I) MaxL = std::max(MaxL, Logits[I]);
        float Sum = 0.f;
        for (int I = 0; I < N; ++I) { Probs[I] = std::exp(Logits[I] - MaxL); Sum += Probs[I]; }
        const float Inv = 1.f / std::max(Sum, 1.e-12f);
        for (int I = 0; I < N; ++I) Probs[I] *= Inv;
    }

    static int SampleCategorical(const float* Probs, int N, FRandom& Rng)
    {
        const double U = Rng.Uniform();
        double Cum = 0.;
        for (int I = 0; I < N - 1; ++I)
        {
            Cum += Probs[I];
            if (U <= Cum) return I;
        }
        // Rounding can leave U just above the summed probabilities: fall back to the last choice that has any mass,
        // never to a suppressed one (a migrated legacy checkpoint gives its fifth fire choice exactly zero).
        for (int I = N - 1; I > 0; --I)
            if (Probs[I] > 0.f) return I;
        return 0;
    }

    // Upper Gaussian tail Q(U) = P(Z > U): log value and the inverse Mills ratio phi(U)/Q(U), stable for any U.
    static double LogUpperTail(double U)
    {
        constexpr double HalfLog2Pi = 0.91893853320467274;
        if (U < 20.) return std::log(0.5 * std::erfc(U / 1.4142135623730951));
        const double I2 = 1. / (U * U);
        const double Series = 1. - I2 * (1. - 3. * I2 * (1. - 5. * I2 * (1. - 7. * I2)));
        return -0.5 * U * U - std::log(U) - HalfLog2Pi + std::log(Series);
    }

    static double MillsRatio(double U)
    {
        constexpr double InvSqrt2Pi = 0.39894228040143268;
        if (U < 20.) return InvSqrt2Pi * std::exp(-0.5 * U * U) / (0.5 * std::erfc(U / 1.4142135623730951));
        const double I2 = 1. / (U * U);
        return U / (1. - I2 * (1. - 3. * I2 * (1. - 5. * I2 * (1. - 7. * I2))));
    }

    // Log-likelihood of one control component whose executed action is clamp(Mean + StdDev * N(0,1), -1, 1):
    // the Gaussian log density strictly inside (-1, 1) and the log probability MASS at the endpoints (an action of
    // exactly +1 stands for every sample >= 1, and -1 for every sample <= -1). *dMean receives d(result)/d(Mean).
    static float ControlLogProb(float Action, float Mean, float StdDev, float* dMean = nullptr)
    {
        constexpr double HalfLog2Pi = 0.91893853320467274;
        const double S = std::max(static_cast<double>(StdDev), 1.e-6);
        const double M = Mean, A = Action;
        double LogP = 0., D = 0.;
        if (A >= 1.)
        {
            const double U = (1. - M) / S;
            LogP = LogUpperTail(U);
            D = MillsRatio(U) / S;
        }
        else if (A <= -1.)
        {
            const double V = (M + 1.) / S;
            LogP = LogUpperTail(V);
            D = -MillsRatio(V) / S;
        }
        else
        {
            const double Z = (A - M) / S;
            LogP = -0.5 * Z * Z - std::log(S) - HalfLog2Pi;
            D = Z / S;
        }
        if (dMean) *dMean = static_cast<float>(D);
        return static_cast<float>(LogP);
    }

    static int ArgMax(const float* Logits, int N)
    {
        int Best = 0;
        for (int I = 1; I < N; ++I) if (Logits[I] > Logits[Best]) Best = I;
        return Best;
    }

    FTacticalAction Act(const float* Obs, bool bDeterministic, FRandom* Rng = nullptr, float* OutLogProb = nullptr) const
    {
        std::array<float, kActorOutDim> Out{};
        ForwardActor(Obs, Out.data());
        FTacticalAction Act{};

        float LogP = 0.f;
        float RawCont[kContActionDim]{};
        for (int C = 0; C < kContActionDim; ++C)
        {
            const float Mean = std::tanh(Out[C]);
            const float Std = std::exp(std::clamp(LogStd[C], -2.2f, 0.3f));
            const float Sample = (!bDeterministic && Rng) ? static_cast<float>(Mean + Std * Rng->Normal()) : Mean;
            RawCont[C] = std::clamp(Sample, -1.f, 1.f);
            if (OutLogProb) LogP += ControlLogProb(RawCont[C], Mean, Std);
        }
        Act.MoveForward = RawCont[0];
        Act.MoveStrafe = RawCont[1];
        Act.TorsoTwist = RawCont[2];
        Act.JumpJet = RawCont[3];

        float TProbs[kTargetChoices]{}, AProbs[kAimChoices]{}, FProbs[kFireChoices]{};
        Softmax(&Out[4], kTargetChoices, TProbs);
        Softmax(&Out[4 + kTargetChoices], kAimChoices, AProbs);
        Softmax(&Out[4 + kTargetChoices + kAimChoices], kFireChoices, FProbs);

        if (bDeterministic || !Rng)
        {
            Act.TargetChoice = ArgMax(TProbs, kTargetChoices);
            Act.AimChoice = ArgMax(AProbs, kAimChoices);
            Act.FireChoice = ArgMax(FProbs, kFireChoices);
        }
        else
        {
            Act.TargetChoice = SampleCategorical(TProbs, kTargetChoices, *Rng);
            Act.AimChoice = SampleCategorical(AProbs, kAimChoices, *Rng);
            Act.FireChoice = SampleCategorical(FProbs, kFireChoices, *Rng);
        }

        if (OutLogProb)
        {
            LogP += std::log(std::max(1.e-8f, TProbs[Act.TargetChoice]));
            LogP += std::log(std::max(1.e-8f, AProbs[Act.AimChoice]));
            LogP += std::log(std::max(1.e-8f, FProbs[Act.FireChoice]));
            *OutLogProb = LogP;
        }
        return Act;
    }

    float EvaluateActionLogProb(const float* Obs, const FTacticalAction& Act) const
    {
        std::array<float, kActorOutDim> Out{};
        ForwardActor(Obs, Out.data());
        const float RawCont[4] = {Act.MoveForward, Act.MoveStrafe, Act.TorsoTwist, Act.JumpJet};
        float LogP = 0.f;
        for (int C = 0; C < kContActionDim; ++C)
        {
            const float Mean = std::tanh(Out[C]);
            const float Std = std::exp(std::clamp(LogStd[C], -2.2f, 0.3f));
            LogP += ControlLogProb(RawCont[C], Mean, Std);
        }
        float TProbs[kTargetChoices]{}, AProbs[kAimChoices]{}, FProbs[kFireChoices]{};
        Softmax(&Out[4], kTargetChoices, TProbs);
        Softmax(&Out[4 + kTargetChoices], kAimChoices, AProbs);
        Softmax(&Out[4 + kTargetChoices + kAimChoices], kFireChoices, FProbs);
        LogP += std::log(std::max(1.e-8f, TProbs[std::clamp(Act.TargetChoice, 0, kTargetChoices - 1)]));
        LogP += std::log(std::max(1.e-8f, AProbs[std::clamp(Act.AimChoice, 0, kAimChoices - 1)]));
        LogP += std::log(std::max(1.e-8f, FProbs[std::clamp(Act.FireChoice, 0, kFireChoices - 1)]));
        return LogP;
    }

    bool AllFinite() const
    {
        auto Finite = [](const std::vector<float>& V)
        { return std::all_of(V.begin(), V.end(), [](float X) { return std::isfinite(X); }); };
        for (const FLinearLayer* L : {&ActorL1, &ActorL2, &ActorHead, &CriticL1, &CriticL2, &CriticHead})
            if (!Finite(L->W) || !Finite(L->B)) return false;
        return std::all_of(LogStd.begin(), LogStd.end(), [](float X) { return std::isfinite(X); });
    }

    // Writes the current layout. Refuses a policy that is not entirely current-shaped.
    bool SaveBinary(const char* Path) const
    {
        if (!HasShape(ActorL1, kObsDim, kHiddenDim) || !HasShape(ActorL2, kHiddenDim, kHiddenDim) ||
            !HasShape(ActorHead, kHiddenDim, kActorOutDim) || !HasShape(CriticL1, kCriticInputDim, kHiddenDim) ||
            !HasShape(CriticL2, kHiddenDim, kHiddenDim) || !HasShape(CriticHead, kHiddenDim, 1))
            return false;
        std::FILE* F = std::fopen(Path, "wb");
        if (!F) return false;
        bool bOk = true;
        auto Write = [&](const void* Data, std::size_t Size, std::size_t Count)
        { if (Count && std::fwrite(Data, Size, Count, F) != Count) bOk = false; };
        const uint32_t Magic = 0x37313032u; // '2017'
        const uint32_t Hidden = kHiddenDim;
        Write(&Magic, 4, 1);
        Write(&Hidden, 4, 1);
        auto WriteLayer = [&](const FLinearLayer& L, int In, int Out)
        {
            Write(&In, 4, 1);
            Write(&Out, 4, 1);
            Write(L.W.data(), sizeof(float), L.W.size());
            Write(L.B.data(), sizeof(float), L.B.size());
        };
        WriteLayer(ActorL1, kObsDim, kHiddenDim);
        WriteLayer(ActorL2, kHiddenDim, kHiddenDim);
        WriteLayer(ActorHead, kHiddenDim, kActorOutDim);
        Write(LogStd.data(), sizeof(float), LogStd.size());
        WriteLayer(CriticL1, kCriticInputDim, kHiddenDim);
        WriteLayer(CriticL2, kHiddenDim, kHiddenDim);
        WriteLayer(CriticHead, kHiddenDim, 1);
        if (std::fclose(F) != 0) bOk = false;
        return bOk;
    }

    // Strict, atomic load of a v1, v2 or v3 checkpoint. Every layer must match one coherent layout (no mixed
    // shapes), all values must be finite and the file must end exactly after the last layer. The live policy changes
    // only when the whole file is accepted.
    bool LoadBinary(const char* Path)
    {
        std::FILE* F = std::fopen(Path, "rb");
        if (!F) return false;
        FNeuralPolicyWeights Staged;
        const bool bOk = ReadCheckpoint(F, Staged);
        std::fclose(F);
        if (!bOk) return false;
        *this = std::move(Staged);
        return true;
    }

private:
    static bool ReadLayerPayload(std::FILE* F, FLinearLayer& L, int In, int Out)
    {
        L.W.resize(static_cast<std::size_t>(In) * static_cast<std::size_t>(Out));
        L.B.resize(static_cast<std::size_t>(Out));
        SetDims(L, In, Out);
        return std::fread(L.W.data(), sizeof(float), L.W.size(), F) == L.W.size() &&
               std::fread(L.B.data(), sizeof(float), L.B.size(), F) == L.B.size();
    }

    static bool ReadLayerExact(std::FILE* F, FLinearLayer& L, int ExpIn, int ExpOut)
    {
        int In = 0, Out = 0;
        if (std::fread(&In, 4, 1, F) != 1 || std::fread(&Out, 4, 1, F) != 1 || In != ExpIn || Out != ExpOut) return false;
        return ReadLayerPayload(F, L, In, Out);
    }

    static bool ReadCheckpoint(std::FILE* F, FNeuralPolicyWeights& Out)
    {
        uint32_t Magic = 0, Hidden = 0;
        if (std::fread(&Magic, 4, 1, F) != 1 || Magic != 0x37313032u ||
            std::fread(&Hidden, 4, 1, F) != 1 || Hidden != static_cast<uint32_t>(kHiddenDim))
            return false;
        // The first layer fixes the version; every later layer must then match that version exactly.
        int In = 0, OutDim = 0;
        if (std::fread(&In, 4, 1, F) != 1 || std::fread(&OutDim, 4, 1, F) != 1 || OutDim != kHiddenDim) return false;
        const bool bLegacy = In == kLegacyObsDim;
        if (!bLegacy && In != kV2ObsDim && In != kObsDim) return false;
        const int ActorOut = bLegacy ? kLegacyActorOutDim : kActorOutDim;
        const int CriticIn = In + 16;
        if (!ReadLayerPayload(F, Out.ActorL1, In, OutDim) ||
            !ReadLayerExact(F, Out.ActorL2, kHiddenDim, kHiddenDim) ||
            !ReadLayerExact(F, Out.ActorHead, kHiddenDim, ActorOut) ||
            std::fread(Out.LogStd.data(), sizeof(float), Out.LogStd.size(), F) != Out.LogStd.size() ||
            !ReadLayerExact(F, Out.CriticL1, CriticIn, kHiddenDim) ||
            !ReadLayerExact(F, Out.CriticL2, kHiddenDim, kHiddenDim) ||
            !ReadLayerExact(F, Out.CriticHead, kHiddenDim, 1))
            return false;
        if (std::fgetc(F) != EOF || std::ferror(F)) return false; // trailing bytes
        if (!Out.AllFinite()) return false;
        return Out.UpgradeActorShapes() && Out.UpgradeCriticShape();
    }
};

// Canyon-aware Heuristic Teacher Policy used both for Behavior-Cloning Warm-Start
// and as a strong multi-role benchmark opponent during MAPPO training.
struct FCanyonHeuristicTeacher
{
    static FTacticalAction Decide(const FCanyonArenaSim& Sim, int MechIdx, double SimTime)
    {
        FTacticalAction Act{};
        const auto& Mechs = Sim.GetMechs();
        const auto& Self = Mechs[static_cast<std::size_t>(MechIdx)];
        if (!Self.ReactorOnline()) return Act;

        // 1. Same target selection the command layer applies: an allied-spotted target when one exists, otherwise the
        //    best contact the pilot actually senses (never an unsensed nearest enemy).
        const int AllyFocus = Sim.AlliedFocusTarget(Self);
        Act.TargetChoice = AllyFocus >= 0 ? 1 : 0;
        const int TargetIdx = Sim.SelectTargetForAction(Self, Act.TargetChoice, AllyFocus);
        if (TargetIdx < 0)
        {
            Act.MoveForward = 0.85f;
            return Act;
        }

        const auto& Enemy = Mechs[static_cast<std::size_t>(TargetIdx)];
        // Range comes from the pilot's (delayed) picture of the contact, not ground truth.
        const double DistMeters = Length2D(Self.DelayedEnemyPos[static_cast<std::size_t>(TargetIdx)] - Self.Position) * 0.01;
        const auto Sinks = Self.HeatSinks();
        const double HeatFrac = Self.Arsenal.Heat / std::max(1., Sinks.Capacity);

        // Preferred engagement band derived live from fitted weapons (replacing static role switch)
        const double PrefMeters = std::clamp(Self.ComputeLiveEffectiveRangeMeters(), 150., 650.);
        // Forward/back command that holds the preferred range (same band and clamp as before).
        const float RangeError = static_cast<float>(
            std::clamp((DistMeters - PrefMeters) / std::max(55., PrefMeters * 0.25), -0.9, 0.95));
        const bool bIsLight = (Self.Build.Loadout.Chassis().MaxTons <= 35);

        const bool bSeen = Self.EnemySeenDirect[TargetIdx] || Self.EnemySpottedByAlly[TargetIdx];
        const bool TeamMatch = Sim.GetTeamSize() >= 8;
        const auto Squad = TeamMatch ? Sim.SquadPicture(Self, TargetIdx) : FCanyonSquadPicture{};
        const bool Outmatched = Squad.LocalThreats >= Squad.NearbyAllies + 2;
        const bool Isolated = !bIsLight && Squad.NearbyAllies == 0 && Squad.LocalThreats > 0;
        const bool Regroup = Squad.Anchor >= 0 && Squad.CoveringAllies == 0 && (Outmatched || Isolated);
        if (!bSeen)
        {
            // A remembered contact can guide a scout. A heavy formation closes more cautiously on an unconfirmed lane.
            Act.MoveForward = Regroup ? -0.8f : (TeamMatch && !bIsLight ? 0.35f : 0.9f);
            Act.MoveStrafe = static_cast<float>(0.35 * std::sin(SimTime * 0.6 + Self.Index * 1.7));
            Act.FireChoice = 1;
            return Act;
        }

        // Sensor knowledge gating on target
        const bool bIdentified = Sim.HasIdentifiedContact(Self, TargetIdx);
        const bool bPaperdoll = Sim.HasScannedPaperdoll(Self, TargetIdx);

        const bool TargetLight = bIdentified && Enemy.Build.Loadout.Chassis().MaxTons <= 35;
        Act.AimChoice = bPaperdoll ? Sim.ScannedAimChoice(Enemy, TargetLight) : (TargetLight ? 2 : 0);

        const double StrafeSign = ((Self.Index % 2) == 0 ? 1. : -1.) * (std::sin(SimTime * 0.45 + Self.Index) >= 0. ? 1. : -1.);
        Act.MoveStrafe = static_cast<float>((bIsLight ? 0.95 : 0.65) * StrafeSign);

        // Heat & poke-and-twist discipline / selective light forward escape vs protect-front reverse
        if (HeatFrac > 0.78 || (bIsLight && Self.Damage.GetStructureFraction(ERegion::Hull) < 0.60))
        {
            const float ShieldDirection = static_cast<float>(-Self.EffectiveShieldSide(-1));
            if (bIsLight)
            {
                // Selective light forward escape: sprint away toward retreat direction, hold fire
                Act.FireChoice = 4; // EscapeSprint (hold fire, forward sprint toward retreat direction)
                Act.MoveForward = -1.0f;
                Act.TorsoTwist = ShieldDirection * (Self.Build.ShieldSide != 0 ? 1.f : 0.6f);
            }
            else
            {
                // Protect-front reverse for assaults/heavies: cool down, reverse into cover with shield side
                Act.FireChoice = 0; // Cool & twist shield side!
                Act.MoveForward = -0.85f;
                Act.TorsoTwist = ShieldDirection * (Self.Build.ShieldSide != 0 ? 1.f : 0.8f);
            }
        }
        else if (bPaperdoll && Enemy.Damage.GetStructureFraction(ERegion::Hull) < 0.45f && HeatFrac < 0.68)
        {
            Act.FireChoice = 2; // Push alpha to finish cored target!
            Act.MoveForward = RangeError;
        }
        else if (Self.Build.Role == ETacticalRole::HeavyLaserVomit || Self.Build.Role == ETacticalRole::AssaultRidgePoker)
        {
            Act.FireChoice = 3; // Poke volley, then twist while recycling!
            Act.TorsoTwist = 0.75f;
            Act.MoveForward = RangeError;
        }
        else
        {
            Act.FireChoice = 1;
            Act.MoveForward = RangeError;
        }

        // Give ground while taking available shots. A loaded wingman covering the same target makes a normal trade viable.
        if (Regroup)
        {
            Act.MoveForward = -0.85f;
            Act.MoveStrafe *= 0.35f;
        }

        // Jump-sniper / ridge jump usage for Victor & Catapult
        if (Self.HasJumpJets() && !Self.EnemySeenDirect[TargetIdx] && DistMeters < 680. && Self.JetFuel > 0.45)
            Act.JumpJet = 0.8f;
        else
            Act.JumpJet = -1.f;

        return Act;
    }
};
} // namespace CanyonAI2017
