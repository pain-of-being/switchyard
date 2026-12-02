// Exact-fit fine tuning using the shared Canyon PPO update and a frozen policy for the other seats.
#define main TrainFullRoster
#include "train_canyon_mappo.cpp"
#undef main
#include <iostream>
#include <string_view>
using namespace CanyonTrainer;

struct FFixture
{
    uint64_t Seed;
    int Size, Team, Seat;
    std::vector<int> Fits;
};

FFixture MakeFixture(const std::vector<FCuratedBuild>& Roster, int Fit, uint64_t PhaseSeed, int Index)
{
    FFixture F{};
    F.Seed = Mix64(PhaseSeed + static_cast<uint64_t>(Index / 2));
    F.Size = (Index / 2) % 2 == 0 ? 8 : 12;
    F.Team = Index % 2;
    const int Count = F.Size / 4;
    F.Seat = F.Team * F.Size + Count * static_cast<int>(Roster[Fit].WeightClass) + (Index / 4) % Count;
    FRandom Rng(Mix64(F.Seed));
    for (int Team = 0; Team < 2; ++Team)
    {
        for (int Class = 0; Class < 4; ++Class)
        {
            std::vector<int> Choices;
            for (int R = 0; R < static_cast<int>(Roster.size()); ++R)
                if (static_cast<int>(Roster[R].WeightClass) == Class && !Roster[R].Loadout.SameChassis(Roster[Fit].Loadout))
                    Choices.push_back(R);
            for (int I = 0; I < Count; ++I)
            {
                const auto J = Rng.Next() % Choices.size();
                F.Fits.push_back(Choices[J]);
                Choices.erase(Choices.begin() + J);
            }
        }
    }
    // Swap intact physical lineups and the focal slot between the two legs.
    const int Position = F.Seat % F.Size;
    F.Fits[Position] = Fit;
    if (F.Team == 1)
        std::swap_ranges(F.Fits.begin(), F.Fits.begin() + F.Size, F.Fits.begin() + F.Size);
    return F;
}

struct FResult
{
    double Score = 0., Damage = 0., Friendly = 0., TeamMargin = 0., Spot = 0., Seconds = 0.;
    bool Alive = false;
    std::vector<FTransition> Rollout;
};

FResult Fly(const FCanyonMap& Map, const std::vector<FCuratedBuild>& Roster, const FFixture& F,
            const FNeuralPolicyWeights& Base, const FNeuralPolicyWeights& Focal, bool Train, double MatchSeconds)
{
    FCanyonArenaSim Sim(&Map, F.Seed, Roster);
    if (!Sim.ResetSkirmishMatch(F.Size, F.Seed, &F.Fits))
        throw std::runtime_error("Skirmish requires the surveyed Canyon landing positions");
    Sim.SetMatchSeconds(MatchSeconds);
    FRandom Rng(Mix64(F.Seed + static_cast<uint64_t>(F.Team)));
    FResult Result;
    std::vector<FTacticalAction> Actions(F.Fits.size());
    while (!Sim.IsDone())
    {
        const bool Learning = Train && Sim.GetMechs()[F.Seat].Alive();
        FTransition T;
        for (const auto& M : Sim.GetMechs())
        {
            if (!M.Alive()) continue;
            if (Learning && M.Index == F.Seat)
            {
                Sim.Observe(M.Index, T.Obs.data());
                BuildCentralizedCriticInput(CriticGlobals(Sim)[F.Team], T.Obs.data(), T.CriticObs.data());
                T.Value = Focal.ForwardCritic(T.CriticObs.data());
                T.Action = Focal.Act(T.Obs.data(), false, &Rng, &T.OldLogProb);
                Actions[M.Index] = T.Action;
            }
            else
            {
                std::array<float, kObsDim> Obs{};
                Sim.Observe(M.Index, Obs.data());
                Actions[M.Index] = (M.Index == F.Seat ? Focal : Base).Act(Obs.data(), true);
            }
        }
        const auto Rewards = Sim.Step(Actions);
        if (Learning)
        {
            T.Reward = Rewards.Total[F.Seat];
            T.bTerminal = !Sim.GetMechs()[F.Seat].Alive() || Sim.IsDone();
            Result.Rollout.push_back(T);
        }
    }
    float Gae = 0.f, Next = 0.f;
    for (auto I = Result.Rollout.rbegin(); I != Result.Rollout.rend(); ++I)
    {
        Gae = I->Reward + .99f * Next - I->Value + .99f * .95f * Gae;
        I->Advantage = Gae;
        I->Return = Gae + I->Value;
        Next = I->Value;
    }
    const auto& M = Sim.GetMechs()[F.Seat];
    const int Winner = Sim.WinningTeam();
    Result.Score = Winner < 0 ? .5 : Winner == F.Team ? 1. : 0.;
    Result.Damage = M.EnemyDamageDealt;
    Result.Friendly = M.FriendlyDamageDealt;
    Result.Spot = M.SpotAssistDamage;
    Result.Seconds = Sim.GetTime();
    Result.Alive = M.Alive();
    for (const auto& Walker : Sim.GetMechs())
        Result.TeamMargin += (Walker.Team == F.Team ? 1. : -1.) * Walker.EnemyDamageDealt;
    return Result;
}

int main(int argc, char** argv)
{
    if (argc != 12) throw std::runtime_error("focal MAP GEOMETRY INIT OUTPUT FIT ITERS GAMES THREADS VALIDATION TEST SECONDS");
    const std::filesystem::path Output(argv[4]);
    const std::string_view Name(argv[5]);
    const int Iterations = std::stoi(argv[6]), Episodes = std::stoi(argv[7]), Threads = std::stoi(argv[8]);
    const int ValidationGames = std::stoi(argv[9]), TestGames = std::stoi(argv[10]), Seconds = std::stoi(argv[11]);
    if (Iterations < 1 || Threads < 1 || Seconds < 5 || Episodes < 4 || Episodes % 4 ||
        ValidationGames < 4 || ValidationGames % 4 || TestGames < 4 || TestGames % 4)
        throw std::runtime_error("use game counts divisible by four and at least five seconds per match");
    const auto& Roster = GetCurated2017Roster();
    const auto Found = std::find_if(Roster.begin(), Roster.end(), [Name](const auto& B) { return B.Name == Name; });
    if (Found == Roster.end()) throw std::runtime_error("exact fit not found");
    const int Fit = static_cast<int>(Found - Roster.begin());
    FCanyonMap Map;
    if (!Map.LoadFromBinary(argv[1])) throw std::runtime_error("map");
    Map.Geometry = FCanyonGeometryDB::Load(argv[2]);
    for (const auto& B : Roster)
        if (!Map.Geometry || !Map.Geometry->Find(B.Loadout)) throw std::runtime_error(std::string("missing geometry: ") + B.Name);
    FNeuralPolicyWeights Base;
    if (!Base.LoadBinary(argv[3])) throw std::runtime_error("weights");
    if (!std::filesystem::create_directory(Output)) throw std::runtime_error("choose a new output directory");
    FNeuralPolicyWeights Policy = Base, Selected = Base;
    FPolicyOptimizer Opt(Policy);
    auto Save = [&](const FNeuralPolicyWeights& W, const std::string& Filename)
    {
        std::string Error;
        if (!SavePolicyVerified(W, (Output / Filename).string(), Error)) throw std::runtime_error(Error);
    };
    auto Evaluate = [&](const char* Split, int Iter, uint64_t Seed, int Count, const FNeuralPolicyWeights& W)
    {
        std::vector<FResult> Results(Count);
        ParallelFor(Count, Threads, [&](int I) {
            Results[I] = Fly(Map, Roster, MakeFixture(Roster, Fit, Seed, I), Base, W, false, Seconds);
        });
        std::ofstream File(Output / (std::string(Split) + "-" + std::to_string(Iter) + ".csv"));
        File << "index,seed,size,side,seat,start,score,damage,friendly,spot,team_margin,alive,seconds\n";
        std::pair<double,double> Rank{};
        for (int I = 0; I < Count; ++I)
        {
            const auto F = MakeFixture(Roster, Fit, Seed, I);
            const auto& R = Results[I];
            Rank.first += R.Score;
            Rank.second += R.TeamMargin;
            File << I << ',' << F.Seed << ',' << F.Size << ',' << F.Team << ',' << F.Seat << ",skirmish"
                 << ',' << R.Score << ',' << R.Damage << ',' << R.Friendly << ',' << R.Spot << ',' << R.TeamMargin
                 << ',' << R.Alive << ',' << R.Seconds << '\n';
        }
        std::cout << Split << ' ' << Iter << ' ' << Rank.first << '/' << Count << " team margin " << Rank.second / Count << std::endl;
        return Rank;
    };
    const auto DeployFit = Name;
    std::cout << "Fit " << Fit << ' ' << DeployFit << " with " << Roster.size() << " frozen builds and Elite aim" << std::endl;
    const uint64_t TrainSeed = Mix64(734219281 + Fit), ValSeed = Mix64(775502361 + Fit), TestSeed = Mix64(818782891 + Fit);
    auto Best = Evaluate("validation", 0, ValSeed, ValidationGames, Base);
    int SelectedIter = 0;
    std::size_t Seen = 0;
    for (int Iter = 1; Iter <= Iterations; ++Iter)
    {
        std::vector<FResult> Results(Episodes);
        ParallelFor(Episodes, Threads, [&](int I) {
            const int Index = (Iter - 1) * Episodes + I;
            Results[I] = Fly(Map, Roster, MakeFixture(Roster, Fit, TrainSeed, Index), Base, Policy, true, Seconds);
        });
        std::vector<FTransition> Batch;
        for (auto& R : Results)
            Batch.insert(Batch.end(), R.Rollout.begin(), R.Rollout.end());
        if (Batch.size() < 256) throw std::runtime_error("too few focal decisions");
        Seen += Batch.size();
        RunPpoUpdate(Policy, Opt, Batch, Mix64(TrainSeed + static_cast<uint64_t>(Iter)), true);
        std::cout << "Training iteration " << Iter << " focal decisions " << Batch.size() << " cumulative " << Seen << std::endl;
        if (Iter % 2 == 0 || Iter == Iterations)
        {
            Save(Policy, "iteration-" + std::to_string(Iter) + ".bin");
            const auto Rank = Evaluate("validation", Iter, ValSeed, ValidationGames, Policy);
            if (Rank > Best)
            {
                Best = Rank;
                Selected = Policy;
                SelectedIter = Iter;
            }
        }
    }
    Save(Selected, "selected.bin");
    Evaluate("examination", 0, TestSeed, TestGames, Base);
    Evaluate("examination", SelectedIter == 0 ? -1 : SelectedIter, TestSeed, TestGames, Selected);
    std::ofstream(Output / "receipt.txt") << Name << '\n' << SelectedIter << '\n' << Seen << '\n';
}
