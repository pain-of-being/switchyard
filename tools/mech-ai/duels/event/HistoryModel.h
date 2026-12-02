#pragma once
#include "History.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace TacticalModel
{
class Model
{
    static constexpr int F = 117, E = 8, T = 21, H = 19;
    struct Layer
    {
        int inputs = 0, outputs = 0;
        std::vector<float> w, b;
        void Read(std::istream &in, int a, int c)
        {
            inputs = a;
            outputs = c;
            w.resize(a * c);
            b.resize(c);
            in.read(reinterpret_cast<char *>(w.data()), w.size() * sizeof(float));
            in.read(reinterpret_cast<char *>(b.data()), b.size() * sizeof(float));
            for (float v : w)
                if (!std::isfinite(v))
                    throw std::runtime_error("Nonfinite history model weight");
            for (float v : b)
                if (!std::isfinite(v))
                    throw std::runtime_error("Nonfinite history model bias");
        }
        void Eval(const float *x, float *out) const
        {
            std::copy(b.begin(), b.end(), out);
            for (int i = 0; i < inputs; i++)
                for (int j = 0; j < outputs; j++)
                    out[j] += x[i] * w[i * outputs + j];
        }
    };
    int kind = -1;
    std::array<float, F> mean{}, scale{};
    Layer embed, hidden, output, z, r, c;
    static float sigmoid(float x)
    {
        return 1.f / (1.f + std::exp(-std::clamp(x, -30.f, 30.f)));
    }

  public:
    void Load(const std::string &path)
    {
        std::ifstream in(path, std::ios::binary);
        in.exceptions(std::ios::badbit | std::ios::failbit);
        char magic[8];
        int32_t hdr[4];
        in.read(magic, 8);
        in.read(reinterpret_cast<char *>(hdr), 16);
        kind = hdr[0];
        if (std::memcmp(magic, "CNHIST01", 8) || kind < 0 || kind > 2 || hdr[1] != F || hdr[2] != T ||
            hdr[3] != (kind == 2 ? 10 : 6))
            throw std::runtime_error("Invalid tactical history model: " + path);
        in.read(reinterpret_cast<char *>(mean.data()), F * sizeof(float));
        in.read(reinterpret_cast<char *>(scale.data()), F * sizeof(float));
        for (float v : mean)
            if (!std::isfinite(v))
                throw std::runtime_error("Invalid history feature mean");
        for (float v : scale)
            if (!std::isfinite(v) || v <= 0)
                throw std::runtime_error("Invalid history feature scale");
        embed.Read(in, kind == 0 ? 99 : F, E);
        if (kind == 2)
        {
            z.Read(in, E + H, H);
            r.Read(in, E + H, H);
            c.Read(in, E + H, H);
        }
        else
            hidden.Read(in, kind == 0 ? E : T * E, kind == 0 ? 144 : 10);
        output.Read(in, kind == 2 ? H : hidden.outputs, 4);
        if (in.peek() != std::char_traits<char>::eof())
            throw std::runtime_error("Trailing tactical model data");
    }
    template <class Frames> std::array<float, 5> Predict(const Frames &hist) const
    {
        if (kind < 0)
            throw std::runtime_error("Missing tactical history model");
        std::array<float, T * E> em{};
        std::array<float, H> h{}, g{}, reset{}, candidate{};
        std::array<float, E + H> u{}, v{};
        for (int t = (kind == 0 ? T - 1 : 0); t < T; t++)
        {
            const auto frame = hist.Get(t);
            if (!frame.mask)
                continue;
            std::array<float, F> x{};
            x[0] = 1.f;
            x[1] = frame.actionMask ? 1.f : 0.f;
            for (int j = 0; j < 99; j++)
                x[2 + j] = std::clamp((frame.obs[j] - mean[2 + j]) / scale[2 + j], -5.f, 5.f);
            if (frame.actionMask)
            {
                const auto &a = frame.previous;
                const float cont[] = {a.MoveForward, a.MoveStrafe, a.TorsoTwist, a.JumpJet};
                for (int i = 0; i < 4; i++)
                    x[101 + i] = std::clamp((cont[i] - mean[101 + i]) / scale[101 + i], -5.f, 5.f);
                x.at(105 + a.TargetChoice) = 1.f;
                x.at(109 + a.AimChoice) = 1.f;
                x.at(112 + a.FireChoice) = 1.f;
            }
            float *et = &em[t * E];
            embed.Eval(x.data() + (kind == 0 ? 2 : 0), et);
            for (int i = 0; i < E; i++)
                et[i] = std::tanh(et[i]);
            if (kind != 2)
                continue;
            std::copy(et, et + E, u.begin());
            std::copy(h.begin(), h.end(), u.begin() + E);
            z.Eval(u.data(), g.data());
            r.Eval(u.data(), reset.data());
            v = u;
            for (int j = 0; j < H; j++)
                v[E + j] *= sigmoid(reset[j]);
            c.Eval(v.data(), candidate.data());
            for (int j = 0; j < H; j++)
                h[j] += (1 - sigmoid(g[j])) * (std::tanh(candidate[j]) - h[j]);
        }
        std::array<float, 5> out{};
        if (kind == 2)
            output.Eval(h.data(), out.data() + 1);
        else
        {
            std::array<float, 144> mixed{};
            hidden.Eval(em.data() + (kind == 0 ? (T - 1) * E : 0), mixed.data());
            for (int j = 0; j < hidden.outputs; j++)
                mixed[j] = std::tanh(mixed[j]);
            output.Eval(mixed.data(), out.data() + 1);
        }
        return out;
    }
    int Choose(const BranchHistory::Buffer &h, const std::array<bool, 5> &legal) const
    {
        const auto scores = Predict(h);
        if (!legal[0])
            throw std::runtime_error("Continue must be legal");
        int best = 0;
        for (int j = 1; j < 5; j++)
            if (legal[j] && scores[j] > scores[best])
                best = j;
        return best;
    }
};
} // namespace TacticalModel
