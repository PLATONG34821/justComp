#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace justcomp::tests
{
#if defined(_MSC_VER)
#define JUSTCOMP_NOINLINE __declspec (noinline)
#else
#define JUSTCOMP_NOINLINE __attribute__ ((noinline))
#endif

constexpr int sr = 48000;

struct Rng
{
    std::uint32_t s = 1234567u;
    double nextSigned()
    {
        s = s * 1664525u + 1013904223u;
        return ((double) (s >> 8) / (double) (1 << 24)) * 2.0 - 1.0;
    }
};

inline double rmsRange (const std::vector<float>& x, std::size_t a, std::size_t b)
{
    double sum = 0.0;
    for (std::size_t i = a; i < b; ++i)
        sum += (double) x[i] * x[i];
    return std::sqrt (sum / (double) std::max<std::size_t> (1, b - a));
}
} // namespace justcomp::tests
