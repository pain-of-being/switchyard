#pragma once

// The trained Victor ridge-choice selector (docs/experiments/victor-ridge-choice in the ai-training checkout, policy.json, SHA-256
// 41acd8e929d30e75661fd860e0637304432d8a7477d30cf56a91f89153191e0b). At a covered start the pilot either holds, attempts one ridge
// volley (peek) or walks out to trade. Two shallow regression trees predict each active choice's score gain over holding from the
// pilot's own knowledge at commitment; the larger gain wins only above kMinimumGain, otherwise the pilot holds.
//
// Exactly as trained (tools/mech-ai/train_victor_ridge_choice.py, predict): every input is rounded to float32 before it is compared
// with a split (scikit-learn's convention), ties between peek and trade go to peek, and the gain must exceed 2.0 strictly. Engine-
// free; the live controller (CanyonWingmate.h) builds the inputs and decides which alternatives are executable now.

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace CanyonVictorRidgeChoice
{
inline constexpr const char* kPolicyId = "victor-ridge-choice/41acd8e9";
inline constexpr double kMinimumGain = 2.0;

// Inputs, in the policy's feature order.
enum EFeature : int8_t { TrackAge, WingCover, ReadyIn, RangeM, RiseM, TradeStepM, GroundLaneMounts, Heat, Fuel, FeatureCount };
inline constexpr std::array<const char*, FeatureCount> kFeatureNames{
    "track_age", "wing_cover", "ready_in", "range_m", "rise_m", "trade_step_m", "ground_lane_mounts", "heat", "fuel"};

struct FFeatures
{
    // track_age: seconds since the pilot's own track on its target was last refreshed (sight, sensor return, spot or callout).
    // wing_cover: 1 when the wingmate is heard holding a firing position on that target, else 0.
    // ready_in: seconds until every precision gun (Gauss and PPCs) is ready. range_m: reported target to own eye.
    // rise_m: smallest rise (25 cm steps, 15.5 m ceiling) at which every precision muzzle has a terrain lane to the reported target,
    //   -1 when none. trade_step_m: shortest walkable step (4-34 m) that opens a precision lane, -1 when none.
    // ground_lane_mounts: precision muzzles with a lane from where the pilot stands. heat, fuel: fractions of capacity.
    std::array<double, FeatureCount> X{};

    bool Finite() const
    {
        for (const double V : X)
            if (!std::isfinite(V)) return false;
        return true;
    }
};

struct FNode
{
    int8_t Feature; // -1: leaf
    double Threshold;
    int16_t Left, Right;
    double Gain;
    int TrainingRows;
};

// Generated from policy.json (pre-order: a node's left subtree follows it).
inline constexpr FNode kPeek[] = {
    {RiseM, 7.875, 1, 8, 0.0, 0},
    {RangeM, 429.9200134277344, 2, 5, 0.0, 0},
    {RangeM, 247.7750015258789, 3, 4, 0.0, 0},
    {-1, 0.0, -1, -1, 30.754823728813573, 59},
    {-1, 0.0, -1, -1, 7.217261460446233, 493},
    {ReadyIn, 1.25, 6, 7, 0.0, 0},
    {-1, 0.0, -1, -1, 30.374975, 40},
    {-1, 0.0, -1, -1, 26.582749999999994, 40},
    {WingCover, 0.5, 9, 12, 0.0, 0},
    {RangeM, 271.4150085449219, 10, 11, 0.0, 0},
    {-1, 0.0, -1, -1, -42.26126619718312, 71},
    {-1, 0.0, -1, -1, -10.025153763440859, 93},
    {TradeStepM, 17.0, 13, 14, 0.0, 0},
    {-1, 0.0, -1, -1, 11.470249999999995, 80},
    {-1, 0.0, -1, -1, -11.242611904761905, 84},
};
inline constexpr FNode kTrade[] = {
    {RiseM, 7.875, 1, 8, 0.0, 0},
    {TradeStepM, 13.0, 2, 5, 0.0, 0},
    {RangeM, 320.9300079345703, 3, 4, 0.0, 0},
    {-1, 0.0, -1, -1, -4.478913580246912, 162},
    {-1, 0.0, -1, -1, -39.60905376344082, 279},
    {RangeM, 306.1499938964844, 6, 7, 0.0, 0},
    {-1, 0.0, -1, -1, -121.2049189189189, 37},
    {-1, 0.0, -1, -1, -42.692230519480525, 154},
    {RangeM, 297.10499572753906, 9, 12, 0.0, 0},
    {RangeM, 264.57000732421875, 10, 11, 0.0, 0},
    {-1, 0.0, -1, -1, -111.5729086419753, 81},
    {-1, 0.0, -1, -1, -166.424676875, 160},
    {TrackAge, 3.1500000059604645, 13, 14, 0.0, 0},
    {-1, 0.0, -1, -1, -73.0906, 40},
    {-1, 0.0, -1, -1, -35.68835106382979, 47},
};
inline constexpr int kPeekNodes = static_cast<int>(sizeof(kPeek) / sizeof(kPeek[0]));
inline constexpr int kTradeNodes = static_cast<int>(sizeof(kTrade) / sizeof(kTrade[0]));

// The leaf gain for these inputs (float32 inputs against the stored double thresholds, as scikit-learn compares them).
inline double TreeGain(const FNode* Tree, int Count, const FFeatures& F)
{
    int Node = 0;
    for (int Guard = 0; Guard < Count && Node >= 0 && Node < Count; ++Guard)
    {
        const FNode& N = Tree[Node];
        if (N.Feature < 0) return N.Gain;
        const double X = static_cast<double>(static_cast<float>(F.X[static_cast<std::size_t>(N.Feature)]));
        Node = X <= N.Threshold ? N.Left : N.Right;
    }
    return -std::numeric_limits<double>::infinity(); // malformed table: never choose
}

enum class EChoice { Hold, Peek, Trade };
inline const char* ChoiceName(EChoice C) { return C == EChoice::Peek ? "peek" : C == EChoice::Trade ? "trade" : "hold"; }

struct FDecision
{
    EChoice Policy = EChoice::Hold; // the trained rule on these inputs alone
    EChoice Choice = EChoice::Hold; // after removing alternatives that cannot be executed now
    double PeekGain = 0., TradeGain = 0.;
    const char* Reason = "below_min_gain";
};

// The trained rule: the larger predicted gain (peek first on a tie) when it exceeds the minimum, otherwise hold.
inline EChoice PolicyChoice(double PeekGain, double TradeGain)
{
    const bool bPeek = PeekGain >= TradeGain;
    const double Best = bPeek ? PeekGain : TradeGain;
    return Best > kMinimumGain ? (bPeek ? EChoice::Peek : EChoice::Trade) : EChoice::Hold;
}

// bPeekOk / bTradeOk: whether a verified ridge volley / a trade can be executed now. Inputs the trees cannot read legitimately
// hold: non-finite values, and a peek with no lane at any reachable rise (rise_m < 0), which the trees would otherwise file under low
// crests. The policy's own pick is reported either way.
inline FDecision Decide(const FFeatures& F, bool bPeekOk, bool bTradeOk)
{
    FDecision D;
    if (!F.Finite())
    {
        D.PeekGain = D.TradeGain = std::numeric_limits<double>::quiet_NaN();
        D.Reason = "invalid_input";
        return D;
    }
    D.PeekGain = TreeGain(kPeek, kPeekNodes, F);
    D.TradeGain = TreeGain(kTrade, kTradeNodes, F);
    D.Policy = PolicyChoice(D.PeekGain, D.TradeGain);
    const bool bRiseValid = F.X[RiseM] >= 0.;
    const bool bPeek = bPeekOk && bRiseValid, bTrade = bTradeOk && F.X[TradeStepM] >= 0.;
    const double Peek = bPeek ? D.PeekGain : -std::numeric_limits<double>::infinity();
    const double Trade = bTrade ? D.TradeGain : -std::numeric_limits<double>::infinity();
    D.Choice = PolicyChoice(Peek, Trade);
    if (D.Choice != EChoice::Hold) D.Reason = "gain";
    else if (D.Policy == EChoice::Peek) D.Reason = !bRiseValid ? "rise_invalid" : "peek_unavailable";
    else if (D.Policy == EChoice::Trade) D.Reason = F.X[TradeStepM] < 0. ? "trade_step_invalid" : "trade_unavailable";
    else D.Reason = "below_min_gain";
    return D;
}
} // namespace CanyonVictorRidgeChoice
