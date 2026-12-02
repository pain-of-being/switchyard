// Token observation (CanyonTokenObservation.h): knowledge limits, agreement with Observe(), stable enemy slots and
// coverage at 1v1, 2v2, 8v8 and 12v12, on matches flown by the v1 teacher.
//
//   c++ -std=c++20 -O2 -ISource/MechPrototype tests/canyon_token_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon_token_tests
//   /tmp/canyon_token_tests        (from the project root: the map path is relative)
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#define private public
#include "MechNeuralPilot.h"
#include "CanyonTokenObservation.h"
#undef private

using namespace CanyonAI2017;

namespace
{
int Failures = 0;
int Checks = 0;

void Check(bool Condition, const char* What, int Size, int Step, int Mech)
{
    ++Checks;
    if (!Condition && Failures++ < 25) std::printf("FAIL: %s (size %d, step %d, mech %d)\n", What, Size, Step, Mech);
}

bool Near(float A, float B, float Tol = 1e-4f) { return std::fabs(A - B) <= Tol; }

struct FCoverage
{
    double Steps = 0., ObserveAllies = 0., ObserveEnemies = 0., TokenAllies = 0., TokenEnemies = 0., StaleEnemies = 0.;
};

void CheckPilot(const FCanyonArenaSim& Sim, int I, int Size, int Step, FCoverage& Cov)
{
    const auto& Mechs = Sim.GetMechs();
    const auto& Self = Mechs[static_cast<std::size_t>(I)];
    std::array<float, kTokenCount * kTokenDim> Tok{};
    std::array<uint8_t, kTokenCount> Mask{};
    ObserveTokens(Sim, I, Tok.data(), Mask.data());
    std::array<float, kObsDim> Obs{};
    Sim.Observe(I, Obs.data());
    auto At = [&](int Token, int Field) { return Tok[static_cast<std::size_t>(Token * kTokenDim + Field)]; };
    const double Now = Sim.GetTime();

    // Fixed tokens and the type one-hot.
    Check(Mask[kSelfToken] && Mask[kContextToken], "self and context present", Size, Step, I);
    for (int T = 0; T < kTerrainTokens; ++T) Check(Mask[kFirstTerrainToken + T] == 1, "terrain present", Size, Step, I);
    for (int T = 0; T < kTokenCount; ++T)
    {
        float Sum = 0.f;
        for (int K = 0; K < kTokenTypes; ++K) Sum += At(T, K);
        Check(Mask[T] ? Near(Sum, 1.f) : Near(Sum, 0.f), "one type per real token, none on padding", Size, Step, I);
        if (!Mask[T])
            for (int K = 0; K < kTokenDim; ++K) Check(At(T, K) == 0.f, "padding is zero", Size, Step, I);
    }

    // Self, terrain and squad fields are Observe's values.
    for (int K = 0; K < 30; ++K) Check(Near(At(kSelfToken, kTokenFeature + K), Obs[K]), "self == Observe[0..29]", Size, Step, I);
    for (int R = 0; R < kTerrainTokens; ++R)
        Check(Near(At(kFirstTerrainToken + R, kTokenFeature + 2), Obs[30 + 2 * R]) &&
              Near(At(kFirstTerrainToken + R, kTokenFeature + 3), Obs[31 + 2 * R]), "terrain == Observe[30..45]", Size, Step, I);
    for (int K = 0; K < 6; ++K) Check(Near(At(kContextToken, kTokenFeature + K), Obs[93 + K]), "squad == Observe[93..98]", Size, Step, I);

    // Allies: exactly the teammates with a fix, nearest first; the first three agree with Observe's lance block.
    int Fixes = 0;
    for (const auto& Other : Mechs) Fixes += Sim.FriendlyFix(Self, Other) ? 1 : 0;
    int AllyTokens = 0;
    for (int S = 0; S < kAllyTokens; ++S) AllyTokens += Mask[kFirstAllyToken + S];
    Check(AllyTokens == std::min(Fixes, kAllyTokens), "one ally token per friendly fix", Size, Step, I);
    for (int S = 1; S < AllyTokens; ++S)
        Check(At(kFirstAllyToken + S, AllyField::Distance) + 1e-6f >= At(kFirstAllyToken + S - 1, AllyField::Distance),
              "allies sorted nearest first", Size, Step, I);
    // Allies at exactly the same distance (shared radio markers) can fill Observe's three slots in a different order, so
    // each Observe slot must match some ally token with the same geometry, flags and health.
    for (int S = 0; S < std::min(AllyTokens, 3); ++S)
    {
        const int Base = 46 + S * 7;
        Check(Obs[Base] == 1.f, "Observe fills as many ally slots", Size, Step, I);
        Check(Near(At(kFirstAllyToken + S, AllyField::Distance), Obs[Base + 1]), "ally distances agree slot by slot", Size, Step, I);
        bool bMatched = false;
        for (int U = 0; U < AllyTokens && !bMatched; ++U)
        {
            const int T = kFirstAllyToken + U;
            const bool bHealth = At(T, AllyField::HealthKnown) == 1.f ? Near(At(T, AllyField::Health), Obs[Base + 3]) : Near(Obs[Base + 3], .75f);
            bMatched = Near(At(T, AllyField::Distance), Obs[Base + 1]) && Near(At(T, AllyField::Bearing), Obs[Base + 2]) &&
                       At(T, AllyField::InFireCone) == Obs[Base + 4] && At(T, AllyField::BlockingBack) == Obs[Base + 5] &&
                       At(T, AllyField::SharesTarget) == Obs[Base + 6] && bHealth;
        }
        Check(bMatched, "each Observe ally slot matches an ally token (geometry, flags, health)", Size, Step, I);
    }

    // Enemies: a token only for a known contact, in its own seat's slot, built from the delayed track.
    int Slot = 0, Known = 0, Stale = 0;
    for (const auto& E : Mechs)
    {
        if (E.Team == Self.Team) continue;
        const int T = kFirstEnemyToken + Slot++;
        const std::size_t J = static_cast<std::size_t>(E.Index);
        const double Age = Now - Self.LastEnemySeenTime[J];
        const bool bKnown = Self.EnemySeenDirect[J] || Self.EnemySpottedByAlly[J] || Age < kContactMemorySec;
        Check(Mask[T] == (bKnown ? 1 : 0), "enemy token present exactly when the contact is known", Size, Step, I);
        if (!Mask[T]) continue;
        ++Known;
        Stale += (!Self.EnemySeenDirect[J] && !Self.EnemySpottedByAlly[J] && Age >= 12.) ? 1 : 0;
        const FVec Rel = Self.DelayedEnemyPos[J] - Self.Position;
        Check(Near(At(T, EnemyField::Distance), static_cast<float>(std::clamp(std::max(100., Length2D(Rel)) / 100000., 0., 1.5))),
              "enemy distance comes from the delayed track", Size, Step, I);
        Check(At(T, EnemyField::Identified) == (Sim.HasIdentifiedContact(Self, E.Index) ? 1.f : 0.f), "identified flag", Size, Step, I);
        if (At(T, EnemyField::Identified) == 0.f) Check(At(T, EnemyField::Tonnage) == 0.f, "no tonnage before identification", Size, Step, I);
        Check(At(T, EnemyField::Paperdoll) == (Sim.HasScannedPaperdoll(Self, E.Index) ? 1.f : 0.f), "paperdoll flag", Size, Step, I);
        if (At(T, EnemyField::Paperdoll) == 0.f)
            for (int R = 0; R < 8; ++R) Check(At(T, EnemyField::FirstRegion + R) == 0.f, "no damage before a scan", Size, Step, I);
    }

    // Observe's primary contact matches its own token.
    const int Primary = Sim.ChoosePrimaryObservedEnemy(Self, Sim.AlliedFocusTarget(Self));
    if (Primary >= 0)
    {
        int PSlot = 0;
        for (const auto& E : Mechs)
        {
            if (E.Team == Self.Team) continue;
            if (E.Index == Primary) break;
            ++PSlot;
        }
        const int T = kFirstEnemyToken + PSlot;
        Check(Mask[T] == 1, "Observe's primary contact has a token", Size, Step, I);
        Check(At(T, EnemyField::SeenDirect) == Obs[67] && At(T, EnemyField::SpottedByAlly) == Obs[68] &&
              At(T, EnemyField::AllyFocus) == Obs[69], "primary flags == Observe", Size, Step, I);
        Check(Near(At(T, EnemyField::Distance), Obs[71]) && Near(At(T, EnemyField::Bearing), Obs[72]) &&
              Near(At(T, EnemyField::Height), Obs[73]), "primary geometry == Observe", Size, Step, I);
        if (Obs[70] < 1.5f) Check(Near(At(T, EnemyField::Age), Obs[70]), "primary age == Observe below its cap", Size, Step, I);
        if (At(T, EnemyField::Paperdoll) == 1.f)
            for (int R = 0; R < 8; ++R) Check(Near(At(T, EnemyField::FirstRegion + R), Obs[76 + R]), "primary paperdoll == Observe", Size, Step, I);
    }

    Cov.Steps += 1.;
    for (int S = 0; S < 3; ++S) Cov.ObserveAllies += Obs[46 + S * 7] == 1.f ? 1. : 0.;
    Cov.ObserveEnemies += (Primary >= 0 ? 1. : 0.) + (Obs[91] == 1.f ? 1. : 0.);
    Cov.TokenAllies += AllyTokens;
    Cov.TokenEnemies += Known;
    Cov.StaleEnemies += Stale;
}
}

int main()
{
    FCanyonMap Map;
    if (!Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin"))
    {
        std::printf("cannot load Content/CanyonAI/canyon_tactical_map.bin (run from the project root)\n");
        return 2;
    }
    Check(kTokenCount == 33 && kTokenDim >= EnemyField::FirstRegion + 8, "layout", 0, 0, 0);
    for (const int Size : {1, 2, 8, 12})
    {
        FCoverage Cov;
        for (uint64_t Seed = 1; Seed <= 3; ++Seed)
        {
            FCanyonArenaSim Sim(&Map, Seed * 7919 + static_cast<uint64_t>(Size));
            Sim.ResetMatch(Size, Seed % 2 == 1);
            const int N = static_cast<int>(Sim.GetMechs().size());
            std::vector<FTacticalAction> Acts(static_cast<std::size_t>(N));
            for (int Step = 0; Step < 600 && !Sim.IsDone(); ++Step)
            {
                for (int I = 0; I < N; ++I)
                    if (Sim.GetMechs()[static_cast<std::size_t>(I)].Alive())
                    {
                        if (Step % 5 == 0) CheckPilot(Sim, I, Size, Step, Cov);
                        Acts[static_cast<std::size_t>(I)] = FCanyonHeuristicTeacher::Decide(Sim, I, Sim.GetTime());
                    }
                Sim.Step(Acts);
            }
        }
        std::printf("%2dv%-2d  per decision: allies Observe %.2f -> tokens %.2f | enemies Observe %.2f -> tokens %.2f (%.2f remembered >12 s)\n",
                    Size, Size, Cov.ObserveAllies / Cov.Steps, Cov.TokenAllies / Cov.Steps, Cov.ObserveEnemies / Cov.Steps,
                    Cov.TokenEnemies / Cov.Steps, Cov.StaleEnemies / Cov.Steps);
    }
    std::printf("%s: %d checks, %d failures\n", Failures ? "FAILED" : "passed", Checks, Failures);
    return Failures ? 1 : 0;
}
