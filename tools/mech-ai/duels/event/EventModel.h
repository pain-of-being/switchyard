#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace EventModel
{
class Model
{
    static constexpr int Features = 101, First = 16, Second = 8;
    std::array<float, Features> mean{}, scale{};
    std::array<float, Features * First> w1{};
    std::array<float, First> b1{};
    std::array<float, First * Second> w2{};
    std::array<float, Second> b2{};
    std::array<float, Second * 4> w3{};
    std::array<float, 4> b3{};
    bool ready = false;
    template <class A> static bool Read(FILE *f, A &a)
    {
        if (std::fread(a.data(), sizeof(float), a.size(), f) != a.size())
            return false;
        for (float v : a)
            if (!std::isfinite(v))
                return false;
        return true;
    }
    template <size_t N, size_t M>
    static std::array<float, M> Layer(const std::array<float, N> &x, const std::array<float, N * M> &weights,
                                      const std::array<float, M> &bias, bool nonlinear)
    {
        auto out = bias;
        for (size_t i = 0; i < N; i++)
            for (size_t j = 0; j < M; j++)
                out[j] += x[i] * weights[i * M + j];
        if (nonlinear)
            for (auto &v : out)
                v = std::tanh(v);
        return out;
    }

  public:
    bool Load(const char *path)
    {
        ready = false;
        FILE *f = std::fopen(path, "rb");
        if (!f)
            return false;
        char magic[8]{};
        ready = std::fread(magic, 1, 8, f) == 8 && std::memcmp(magic, "CNEVENT1", 8) == 0 && Read(f, mean) &&
                Read(f, scale) && Read(f, w1) && Read(f, b1) && Read(f, w2) && Read(f, b2) && Read(f, w3) &&
                Read(f, b3) && std::fgetc(f) == EOF;
        for (float v : scale)
            if (v <= 0)
                ready = false;
        std::fclose(f);
        return ready;
    }
    std::array<float, 5> Predict(const float *obs, int eventBits) const
    {
        std::array<float, 5> scores{};
        if (!ready || !eventBits)
            return scores;
        std::array<float, Features> x{};
        std::copy(obs, obs + 99, x.begin());
        x[99] = float((eventBits & 1) != 0);
        x[100] = float((eventBits & 2) != 0);
        for (int i = 0; i < Features; i++)
            x[i] = std::clamp((x[i] - mean[i]) / scale[i], -5.f, 5.f);
        const auto h1 = Layer(x, w1, b1, true);
        const auto h2 = Layer(h1, w2, b2, true);
        const auto out = Layer(h2, w3, b3, false);
        std::copy(out.begin(), out.end(), scores.begin() + 1);
        return scores;
    }
    int Choose(const float *obs, int eventBits, const std::array<bool, 5> &legal, float threshold) const
    {
        const auto scores = Predict(obs, eventBits);
        int best = 0;
        for (int i = 1; i < 5; i++)
            if (legal[i] && scores[i] > threshold && scores[i] > scores[best])
                best = i;
        return best;
    }
};
} // namespace EventModel
