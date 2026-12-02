// Compile with tools/mech-ai/canyon_gym_c_api.cpp and Source/MechPrototype/ChassisModel.cpp.
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <vector>

extern "C" {
struct FCanyonGymHandle;
FCanyonGymHandle* canyon_gym_create_with_geometry(const char*, const char*, std::uint64_t);
void canyon_gym_destroy(FCanyonGymHandle*);
int canyon_gym_token_count();
int canyon_gym_token_dim();
int canyon_gym_token_types();
int canyon_gym_tokens_v1(FCanyonGymHandle*, float*, unsigned char*, int);
int canyon_gym_obs_dim();
int canyon_gym_obs_dim_v2();
int canyon_gym_obs_dim_v3();
int canyon_gym_max_team_size_v3();
void canyon_gym_reset(FCanyonGymHandle*, int, int, float*);
void canyon_gym_reset_v2(FCanyonGymHandle*, int, int, float*);
int canyon_gym_reset_v3(FCanyonGymHandle*, int, int, float*, int);
int canyon_gym_step_v2(FCanyonGymHandle*, const float*, const int*, float*, float*, int*);
int canyon_gym_step_v3(FCanyonGymHandle*, const float*, const int*, float*, float*, int*, int);
}

int main()
{
    auto* Gym = canyon_gym_create_with_geometry(nullptr, nullptr, 42);
    assert(Gym && canyon_gym_obs_dim() == 92 && canyon_gym_obs_dim_v2() == 93);
    assert(canyon_gym_obs_dim_v3() == 99 && canyon_gym_max_team_size_v3() == 12);
    constexpr float Guard = -112233.f;
    for (int Version : {1, 2})
    {
        const int Width = Version == 1 ? canyon_gym_obs_dim() : canyon_gym_obs_dim_v2();
        std::vector<float> OldBuffer(8 * Width + 1, Guard);
        (Version == 1 ? canyon_gym_reset : canyon_gym_reset_v2)(Gym, 12, 1, OldBuffer.data());
        assert(OldBuffer.back() == Guard && OldBuffer[8 * Width - 1] != Guard);
    }
    constexpr int N = 24;
    std::vector<float> Obs(N * canyon_gym_obs_dim_v3() + 1, Guard);
    std::array<float, N * 4> Controls{};
    std::array<int, N * 3> Choices{};
    std::vector<float> Reward(N + 1, Guard);
    int Winner = -3;
    assert(canyon_gym_reset_v3(Gym, 12, 1, Obs.data(), N - 1) == -1 && Obs.front() == Guard);
    assert(canyon_gym_reset_v3(Gym, 12, 1, Obs.data(), N) == 0);
    assert(Obs.back() == Guard && Obs[Obs.size() - 2] != Guard);
    const auto Before = Obs;
    assert(canyon_gym_step_v2(Gym, Controls.data(), Choices.data(), Obs.data(), Reward.data(), &Winner) == -1);
    assert(canyon_gym_step_v3(Gym, Controls.data(), Choices.data(), Obs.data(), Reward.data(), &Winner, N - 1) == -1);
    assert(Obs == Before && Winner == -3 && Reward.front() == Guard);
    assert(canyon_gym_step_v3(Gym, Controls.data(), Choices.data(), Obs.data(), Reward.data(), &Winner, N) == 0);
    assert(Obs.back() == Guard && Reward.back() == Guard && Winner == -1);
    assert(std::all_of(Reward.begin(), Reward.end() - 1, [](float R){ return std::isfinite(R) && R != Guard; }));

    // Token observations: guarded buffers, a capacity check, and a self token for every living agent.
    const int TC = canyon_gym_token_count(), TD = canyon_gym_token_dim();
    assert(TC == 33 && TD == 40 && canyon_gym_token_types() == 5);
    std::vector<float> Tokens(static_cast<std::size_t>(N * TC * TD) + 1, Guard);
    std::vector<unsigned char> Mask(static_cast<std::size_t>(N * TC) + 1, 7);
    assert(canyon_gym_tokens_v1(Gym, Tokens.data(), Mask.data(), N - 1) == -1 && Tokens.front() == Guard && Mask.front() == 7);
    assert(canyon_gym_tokens_v1(Gym, Tokens.data(), Mask.data(), N) == N);
    assert(Tokens.back() == Guard && Mask.back() == 7);
    for (int I = 0; I < N; ++I) assert(Mask[static_cast<std::size_t>(I * TC)] == 1 && Tokens[static_cast<std::size_t>(I * TC * TD)] == 1.f);
    canyon_gym_destroy(Gym);
}
