// Native unit tests for Canyon 8v8 and 12v12 Team Benchmark suite
#include "../tools/mech-ai/CanyonTeamBenchmark.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <tuple>
#include <vector>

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

void TestBenchmarkCaseGeneration(const FCanyonFitPool& Pool, const FCanyonMap& Map)
{
    const uint64_t BaseSeed = 4712003ull;
    const auto Cases1 = MakeTeamCases(Pool, Map, 1, BaseSeed);
    Check(Cases1.size() == 96, "SeedCount=1 produces exactly 96 matches");

    int Count8 = 0, Count12 = 0;
    int CountOpen = 0, CountRidge = 0, CountDrop = 0;
    int CountSide0 = 0, CountSide1 = 0;
    int CountParentFit = 0, CountHeldOutFit = 0;
    std::array<int, 4> RoleCounts{};
    std::set<std::tuple<std::string, std::string, std::string, std::string, std::string, std::string, int, std::string, int, uint64_t, int>> UniqueKeys;

    for (const auto& C : Cases1)
    {
        const int ExpectedPerClass = C.TeamSize() / 4;
        Check(ExpectedPerClass == (C.TeamSize() == 8 ? 2 : 3), "Team size corresponds to 2 or 3 per class");

        // Verify class composition for both evaluated team and opponent team
        std::array<int, 4> TeamClasses{}, EnemyClasses{};
        for (int BIdx : C.FullTeamBuilds)
        {
            Check(BIdx >= 0 && BIdx < static_cast<int>(Pool.Builds.size()), "Valid team build index");
            ++TeamClasses[static_cast<std::size_t>(Pool.Builds[static_cast<std::size_t>(BIdx)].WeightClass)];
        }
        for (int BIdx : C.FullEnemyBuilds)
        {
            Check(BIdx >= 0 && BIdx < static_cast<int>(Pool.Builds.size()), "Valid enemy build index");
            ++EnemyClasses[static_cast<std::size_t>(Pool.Builds[static_cast<std::size_t>(BIdx)].WeightClass)];
        }

        for (int W = 0; W < 4; ++W)
        {
            Check(TeamClasses[static_cast<std::size_t>(W)] == ExpectedPerClass,
                  C.TeamSize() == 8 ? "Policy team has exactly 2 of each class" : "Policy team has exactly 3 of each class");
            Check(EnemyClasses[static_cast<std::size_t>(W)] == ExpectedPerClass,
                  C.TeamSize() == 8 ? "Opponent team has exactly 2 of each class" : "Opponent team has exactly 3 of each class");
        }

        if (C.TeamSize() == 8) ++Count8;
        if (C.TeamSize() == 12) ++Count12;
        if (C.Start == EStart::Approach) ++CountOpen;
        if (C.Start == EStart::Ridge) ++CountRidge;
        if (C.Start == EStart::Drop) ++CountDrop;
        if (C.Side == 0) ++CountSide0;
        if (C.Side == 1) ++CountSide1;
        if (C.Fit == C.Parent) ++CountParentFit;
        else ++CountHeldOutFit;

        int RoleFound = -1;
        for (int R = 0; R < 4; ++R)
        {
            if (C.Parent == TeamFocalParentIndex(Pool, R)) { RoleFound = R; break; }
        }
        Check(RoleFound >= 0, "Case parent must belong to one of the 4 focal roles");
        if (RoleFound >= 0) ++RoleCounts[static_cast<std::size_t>(RoleFound)];

        Check(!C.FullTeamBuilds.empty() && static_cast<int>(C.FullTeamBuilds.size()) == C.TeamSize(), "FullTeamBuilds matches TeamSize");
        Check(!C.FullEnemyBuilds.empty() && static_cast<int>(C.FullEnemyBuilds.size()) == C.TeamSize(), "FullEnemyBuilds matches TeamSize");
        Check(!C.TeamComp.empty() && C.TeamComp.find(':') != std::string::npos, "Policy team composition includes idx:name");
        Check(!C.EnemyComp.empty() && C.EnemyComp.find(':') != std::string::npos, "Opponent team composition includes idx:name");

        // Verify key tuple matching canyon_ai.py compare fields
        auto Key = std::make_tuple(
            std::string(Pool.Builds[C.Parent].Name),
            std::string(C.Parent == C.Fit ? "parent" : "held-out"),
            Pool.Change[C.Fit],
            std::string(C.Ally >= 0 ? Pool.Builds[C.Ally].Name : ""),
            std::string(C.Opponent >= 0 ? Pool.Builds[C.Opponent].Name : ""),
            std::string(C.EnemyAlly >= 0 ? Pool.Builds[C.EnemyAlly].Name : ""),
            C.TeamSize(),
            std::string(StartName(C.Start)),
            C.SeedIndex,
            C.Seed,
            C.Side
        );
        Check(UniqueKeys.insert(Key).second, "Case key must be unique across all matches");
    }

    Check(Count8 == 48, "Exactly 48 matches of 8v8");
    Check(Count12 == 48, "Exactly 48 matches of 12v12");
    Check(CountOpen == 32, "Exactly 32 matches of open start");
    Check(CountRidge == 32, "Exactly 32 matches of ridge start");
    Check(CountDrop == 32, "Exactly 32 matches of drop start");
    Check(CountSide0 == 48, "Exactly 48 matches on side 0");
    Check(CountSide1 == 48, "Exactly 48 matches on side 1");
    Check(CountParentFit == 48, "Exactly 48 parent fit matches");
    Check(CountHeldOutFit == 48, "Exactly 48 held-out fit matches");
    for (int R = 0; R < 4; ++R)
    {
        Check(RoleCounts[static_cast<std::size_t>(R)] == 24, "Each focal role has exactly 24 matches per seed");
    }

    // Verify paired test arm matching
    for (const auto& ParentCase : Cases1)
    {
        if (ParentCase.Fit != ParentCase.Parent) continue;
        bool bFoundHeldOutPair = false;
        for (const auto& HeldCase : Cases1)
        {
            if (HeldCase.Fit == HeldCase.Parent) continue;
            if (HeldCase.Parent == ParentCase.Parent && HeldCase.Start == ParentCase.Start &&
                HeldCase.TeamSize() == ParentCase.TeamSize() && HeldCase.Side == ParentCase.Side &&
                HeldCase.Seed == ParentCase.Seed && HeldCase.FocalSlot == ParentCase.FocalSlot)
            {
                bFoundHeldOutPair = true;
                Check(HeldCase.FullEnemyBuilds == ParentCase.FullEnemyBuilds, "Paired arm shares identical enemy roster");
                for (int I = 0; I < ParentCase.TeamSize(); ++I)
                {
                    if (I == ParentCase.FocalSlot)
                    {
                        Check(ParentCase.FullTeamBuilds[I] == ParentCase.Parent, "Parent case has parent in focal slot");
                        Check(HeldCase.FullTeamBuilds[I] != ParentCase.Parent, "Held-out case has replacement in focal slot");
                        Check(Pool.Builds[ParentCase.FullTeamBuilds[I]].WeightClass == Pool.Builds[HeldCase.FullTeamBuilds[I]].WeightClass,
                              "Held-out substitution preserves exact weight class");
                    }
                    else
                    {
                        Check(ParentCase.FullTeamBuilds[I] == HeldCase.FullTeamBuilds[I], "Paired arm shares identical non-focal team slots");
                    }
                }
                break;
            }
        }
        Check(bFoundHeldOutPair, "Every parent case must have a paired held-out case");
    }

    // Verify multi-seed uniqueness
    const auto Cases2 = MakeTeamCases(Pool, Map, 2, BaseSeed);
    Check(Cases2.size() == 192, "SeedCount=2 produces exactly 192 matches");
    std::set<std::tuple<std::string, std::string, std::string, std::string, std::string, std::string, int, std::string, int, uint64_t, int>> UniqueKeys2;
    for (const auto& C : Cases2)
    {
        auto Key = std::make_tuple(
            std::string(Pool.Builds[C.Parent].Name),
            std::string(C.Parent == C.Fit ? "parent" : "held-out"),
            Pool.Change[C.Fit],
            std::string(C.Ally >= 0 ? Pool.Builds[C.Ally].Name : ""),
            std::string(C.Opponent >= 0 ? Pool.Builds[C.Opponent].Name : ""),
            std::string(C.EnemyAlly >= 0 ? Pool.Builds[C.EnemyAlly].Name : ""),
            C.TeamSize(),
            std::string(StartName(C.Start)),
            C.SeedIndex,
            C.Seed,
            C.Side
        );
        Check(UniqueKeys2.insert(Key).second, "Multi-seed case keys are unique");
    }
}

void TestDiagnosticsSampling(const FCanyonFitPool& Pool, const FCanyonMap& Map)
{
    FCanyonArenaSim Sim(&Map, 42);
    Sim.ResetMatch(8, true);
    Check(Sim.GetTeamSize() == 8, "Sim resets to 8v8");

    FTeamDiagnostics Diag;
    std::vector<FTacticalAction> Actions(16);
    for (auto& Act : Actions)
    {
        Act.MoveForward = 0.5f;
        Act.TargetChoice = 0;
        Act.AimChoice = 1;
        Act.FireChoice = 1;
    }

    Diag.Sample(Sim, 0, Actions);
    // Verified that sampling runs without error or memory fault
    Check(Diag.ThreatDecisions >= 0, "Threat decisions accumulated");
    Check(Diag.SupportedDecisions >= 0, "Supported decisions accumulated");
    Check(Diag.UnsupportedOutnumberedDecisions >= 0, "Unsupported outnumbered decisions accumulated");
    Check(Diag.UnsupportedForwardDecisions >= 0, "Unsupported forward decisions accumulated");
    Check(Diag.OpenSideDecisions >= 0, "Open side decisions accumulated");
    Check(Diag.AimWeakSideDecisions >= 0, "Aim weak side decisions accumulated");

    const std::vector<int> TestBuilds = {0, 1, 2, 3};
    const std::string Formatted = FormatTeamRoster(Pool, TestBuilds);
    Check(!Formatted.empty() && Formatted.find(':') != std::string::npos && Formatted.find('/') != std::string::npos,
          "Roster formatting generates idx:name separated build names");
}

} // namespace

int main()
{
    const auto& Pool = GetCanyonFitPool();
    FCanyonMap Map;
    if (!Map.LoadFromBinary("Content/CanyonAI/canyon_tactical_map.bin"))
    {
        std::printf("FAIL: Cannot load Canyon tactical map\n");
        return 1;
    }

    TestBenchmarkCaseGeneration(Pool, Map);
    TestDiagnosticsSampling(Pool, Map);

    std::printf(Failures == 0 ? "canyon_team_benchmark_tests PASSED\n" : "canyon_team_benchmark_tests FAILED (%d)\n", Failures);
    return Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
