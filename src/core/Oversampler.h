#pragma once

#include <juce_dsp/juce_dsp.h>

#if defined(JUSTCOMP_SIMD_FIR_AVAILABLE)
#include "SimdHalfbandStage.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <type_traits>
#include <utility>
#include <vector>

namespace justcomp
{
/** Linear-phase symmetric Kaiser-windowed halfband FIR 2x stage with (4 * Pairs - 1) taps.
    Pairs = 32 (127 taps, stage 1): flat to 0.0005 dB at 20 kHz and >89 dB image rejection above 24.1 kHz at 44.1 kHz.
    Pairs = 8 (31 taps, later stages): their input is already band-limited, so 31 taps stay as flat with >90 dB rejection.
    Exact integer roundtrip delay of (2 * Pairs - 1) input-rate samples. */
template <int Pairs>
class ScalarHalfbandStage2x
{
    static_assert (Pairs >= 2 && (Pairs & (Pairs - 1)) == 0, "Pairs must be a power of two (ring-buffer masks)");

public:
    static constexpr int kPairs = Pairs;
    static constexpr int kTaps = 4 * kPairs - 1;
    static constexpr int kLatencySamples = 2 * kPairs - 1;

    ScalarHalfbandStage2x() { reset(); }

    const auto& coefficients() const { return table().coeffs; }

    void reset()
    {
        upHist.fill (0.0f);
        downHist.fill (0.0f);
        upPos = 0;
        downPos = 0;
    }

    /** Upsample 1 input sample -> 2 high-rate samples (out0 at 2n, out1 at 2n+1). */
    void upsample (float x, float& out0, float& out1)
    {
        upHist[(std::size_t) upPos] = x;

        // Sub-sample 2n hits the symmetric odd-distance tap pairs around the centre tap.
        const auto& coeffs2x = table().coeffs2x;
        float acc = 0.0f;
        for (int k = 0; k < kPairs; ++k)
        {
            const float a = upHist[(std::size_t) ((upPos + kUpLen - (kPairs - 1 - k)) & kUpMask)];
            const float b = upHist[(std::size_t) ((upPos + kUpLen - (kPairs + k)) & kUpMask)];
            acc += coeffs2x[(std::size_t) k] * (a + b);
        }
        out0 = acc;

        // Sub-sample 2n+1 hits only the centre tap (2 * 0.5 = 1.0) at x[n - (Pairs - 1)].
        out1 = upHist[(std::size_t) ((upPos + kUpLen - (kPairs - 1)) & kUpMask)];
        upPos = (upPos + 1) & kUpMask;
    }

    /** Filter and downsample 2 high-rate samples (in0 at 2n, in1 at 2n+1) -> 1 base-rate sample. */
    float downsample (float in0, float in1)
    {
        downHist[(std::size_t) downPos] = in0;
        downPos = (downPos + 1) & kDownMask;
        downHist[(std::size_t) downPos] = in1;

        // Evaluate the symmetric halfband FIR centred at age 2 * Pairs (offsets 1..4 * Pairs - 1 from downPos),
        // giving an exact integer roundtrip delay of (2 * Pairs - 1) input-rate samples.
        const auto& coeffs = table().coeffs;
        constexpr int centre = 2 * kPairs;
        float acc = 0.5f * downHist[(std::size_t) ((downPos + kDownLen - centre) & kDownMask)];
        for (int k = 0; k < kPairs; ++k)
        {
            const int d = 2 * k + 1;
            const float a = downHist[(std::size_t) ((downPos + kDownLen - (centre - d)) & kDownMask)];
            const float b = downHist[(std::size_t) ((downPos + kDownLen - (centre + d)) & kDownMask)];
            acc += coeffs[(std::size_t) k] * (a + b);
        }
        downPos = (downPos + 1) & kDownMask;
        return acc;
    }

private:
    static constexpr int kUpLen = 2 * kPairs, kUpMask = kUpLen - 1;
    static constexpr int kDownLen = 4 * kPairs, kDownMask = kDownLen - 1;

    struct Table
    {
        std::array<float, kPairs> coeffs{};
        std::array<float, kPairs> coeffs2x{};
    };

    static Table makeTable()
    {
        Table t;
        constexpr double beta = kPairs >= 32 ? 9.0 : 8.6; // ~89 dB / ~88 dB stopband attenuation
        const double invI0 = 1.0 / juce::dsp::SpecialFunctions::besselI0 (beta);
        double pairSum = 0.0;
        double raw[kPairs];
        for (int k = 0; k < kPairs; ++k)
        {
            const int n = 2 * k + 1;
            const double ratio = (double) n / (double) (2 * kPairs);
            const double win =
                juce::dsp::SpecialFunctions::besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - ratio * ratio))) * invI0;
            const double sinc = ((k & 1) ? -1.0 : 1.0) / (std::numbers::pi * (double) n);
            raw[k] = sinc * win;
            pairSum += raw[k];
        }
        // Normalize so 0.5 + 2 * sum(coeffs) == 1.0 exactly (0.000 dB DC gain).
        const double norm = 0.25 / pairSum;
        for (int k = 0; k < kPairs; ++k)
        {
            t.coeffs[(std::size_t) k] = (float) (raw[k] * norm);
            t.coeffs2x[(std::size_t) k] = (float) (2.0 * raw[k] * norm);
        }
        return t;
    }

    static const Table& table()
    {
        static const Table t = makeTable();
        return t;
    }
    std::array<float, kUpLen> upHist{};
    std::array<float, kDownLen> downHist{};
    int upPos = 0, downPos = 0;
};

/** Minimum-phase 8th-order polyphase allpass IIR halfband 2x stage (4 1st-order allpass cells per branch).
    Zero integer base-rate latency, zero pre-ringing on sharp drum transients, and ~85 dB stopband rejection. */
class MinPhaseHalfbandStage2x
{
public:
    static constexpr int kCells = 4;

    void reset()
    {
        upS0.fill (0.0f);
        upS1.fill (0.0f);
        dnS0.fill (0.0f);
        dnS1.fill (0.0f);
    }

    void upsample (float x, float& out0, float& out1)
    {
        out0 = runBranch (x, a0, upS0);
        out1 = runBranch (x, a1, upS1);
    }

    float downsample (float in0, float in1) { return 0.5f * (runBranch (in0, a1, dnS1) + runBranch (in1, a0, dnS0)); }

private:
    static constexpr std::array<float, kCells> a0{ 0.03668150f, 0.27463176f, 0.56109870f, 0.76974183f };
    static constexpr std::array<float, kCells> a1{ 0.13654762f, 0.42313862f, 0.67754005f, 0.88955181f };

    static float runBranch (float x, const std::array<float, kCells>& a, std::array<float, kCells>& s)
    {
        for (int i = 0; i < kCells; ++i)
        {
            const float y = a[(std::size_t) i] * x + s[(std::size_t) i];
            s[(std::size_t) i] = x - a[(std::size_t) i] * y;
            x = y;
        }
        return x;
    }

    std::array<float, kCells> upS0{}, upS1{}, dnS0{}, dnS1{};
};

/** Stereo 1x / 2x / 4x / 8x / 16x oversampler supporting both Linear-Phase FIR (exact integer PDC latency,
    zero phase shift for parallel Dry/Wet) and Minimum-Phase polyphase IIR (0-sample latency, zero pre-ringing). */
template <bool UseSimd>
class StereoOversamplerFor
{
public:
    static constexpr int kMaxOrder = 4;
    static constexpr int kMaxFactor = 1 << kMaxOrder;

    void reset()
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            first[ch].reset();
            for (int s = 0; s < kMaxOrder; ++s)
            {
                if (s > 0) rest[s - 1][ch].reset();
                minStages[s][ch].reset();
                align[s][ch] = 0.0f;
            }
        }
    }

    /** Exact base-rate integer latency for order 0 (1x) .. 4 (16x); Minimum-Phase mode has 0-sample latency. */
    static int latencySamples (int order, bool minPhase = false)
    {
        if (minPhase || order <= 0) return 0;
        // Stage 1 roundtrip + later 31-tap stages (15 samples at 2x/4x/8x, each padded by one sample -> 8, 4, 2).
        static constexpr int later[kMaxOrder + 1]{ 0, 0, 8, 12, 14 };
        return FirstStage::kLatencySamples + later[order > kMaxOrder ? kMaxOrder : order];
    }

    /** 1 base-rate sample -> (1 << order) high-rate samples in `out`. */
    void upsample (int ch, int order, float in, float* out, bool minPhase = false)
    {
        float a[kMaxFactor], b[kMaxFactor];
        a[0] = in;
        float* cur = a;
        float* next = b;
        for (int s = 0, n = 1; s < order; ++s, n <<= 1)
        {
            for (int i = 0; i < n; ++i)
            {
                if (minPhase)
                    minStages[s][ch].upsample (cur[i], next[2 * i], next[2 * i + 1]);
                else if (s == 0)
                    first[ch].upsample (cur[i], next[2 * i], next[2 * i + 1]);
                else
                    rest[s - 1][ch].upsample (cur[i], next[2 * i], next[2 * i + 1]);
            }
            std::swap (cur, next);
        }
        for (int i = 0; i < (1 << order); ++i)
            out[i] = cur[i];
    }

    /** (1 << order) high-rate samples -> 1 base-rate sample. */
    float downsample (int ch, int order, const float* in, bool minPhase = false)
    {
        float a[kMaxFactor], b[kMaxFactor];
        for (int i = 0; i < (1 << order); ++i)
            a[i] = in[i];
        float* cur = a;
        float* next = b;
        for (int s = order - 1; s >= 0; --s)
        {
            const int n = 1 << s; // output samples at this stage's input rate
            for (int i = 0; i < n; ++i)
            {
                next[i] = minPhase ? minStages[s][ch].downsample (cur[2 * i], cur[2 * i + 1])
                          : s == 0 ? first[ch].downsample (cur[2 * i], cur[2 * i + 1])
                                   : rest[s - 1][ch].downsample (cur[2 * i], cur[2 * i + 1]);
            }
            if (!minPhase && s > 0)
            {
                const float last = next[n - 1];
                for (int i = n - 1; i > 0; --i)
                    next[i] = next[i - 1];
                next[0] = align[s][ch];
                align[s][ch] = last;
            }
            std::swap (cur, next);
        }
        return cur[0];
    }

    /** Run 1 base-rate sample through the upsample -> downsample chain (e.g. phase-align dry path). */
    float passThrough (int ch, int order, float in, bool minPhase = false)
    {
        if (order <= 0) return in;
        float up[kMaxFactor];
        upsample (ch, order, in, up, minPhase);
        return downsample (ch, order, up, minPhase);
    }

private:
    template <int Pairs>
#if defined(JUSTCOMP_SIMD_FIR_AVAILABLE) && JUCE_USE_SIMD
    using FirStage = std::conditional_t<UseSimd, SimdHalfbandStage2x<Pairs, ScalarHalfbandStage2x<Pairs>>,
                                        ScalarHalfbandStage2x<Pairs>>;
#else
    using FirStage = ScalarHalfbandStage2x<Pairs>;
#endif

    using FirstStage = FirStage<32>;
    FirstStage first[2];
    FirStage<8> rest[kMaxOrder - 1][2];
    MinPhaseHalfbandStage2x minStages[kMaxOrder][2];
    float align[kMaxOrder][2]{};
};
using ScalarStereoOversampler = StereoOversamplerFor<false>;
using SimdStereoOversampler = StereoOversamplerFor<true>;
#if defined(JUSTCOMP_USE_SIMD_FIR)
using StereoOversampler = SimdStereoOversampler;
#else
using StereoOversampler = ScalarStereoOversampler;
#endif
} // namespace justcomp
