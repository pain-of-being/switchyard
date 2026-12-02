#pragma once
#include "../DuelFits.h"
#include "CanyonTeacherV2.h"
#include "MechNeuralPilot.h"
#include <atomic>
#include <filesystem>
#include <future>
#include <sstream>

namespace CanyonDuels
{
static_assert(kObsDim == 99, "The event and history model schemas require 99 pilot observations");

inline uint64_t Mix64(uint64_t X)
{
    X += 0x9E3779B97F4A7C15ull;
    X = (X ^ (X >> 30)) * 0xBF58476D1CE4E5B9ull;
    X = (X ^ (X >> 27)) * 0x94D049BB133111EBull;
    return X ^ (X >> 31);
}

template <typename Work> void ParallelFor(int Count, int Threads, Work Task)
{
    std::atomic<int> Next{0};
    std::vector<std::future<void>> Workers;
    for (int W = 0; W < std::min(Count, Threads); ++W)
        Workers.push_back(std::async(std::launch::async, [&] {
            for (int I; (I = Next.fetch_add(1)) < Count;)
                Task(I);
        }));
    for (auto &Worker : Workers)
        Worker.get();
}
} // namespace CanyonDuels
