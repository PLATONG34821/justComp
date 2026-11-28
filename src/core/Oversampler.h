#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>
#include <vector>

namespace justcomp
{
/** Linear-phase symmetric Kaiser-windowed halfband FIR 2x stage (31 taps, 8 non-zero odd pairs).
    Zero phase distortion, > 88 dB stopband attenuation, and exact 15-sample roundtrip delay. */
class HalfbandStage2x
{
public:
    static constexpr int kPairs = 8;               // k = 0..7 -> taps +/-1, +/-3, ..., +/-15
    static constexpr int kTaps = 4 * kPairs - 1;   // 31 taps (centre index = 15)
    static constexpr int kLatencySamples = 15;     // (15 + 15) / 2 = 15 input-rate samples

    HalfbandStage2x() { initCoeffs(); reset(); }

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

        // Sub-sample 2n hits the 8 symmetric odd-distance tap pairs around tap 15.
        float acc = 0.0f;
        for (int k = 0; k < kPairs; ++k)
        {
            const float a = upHist[(std::size_t) ((upPos + 16 - (kPairs - 1 - k)) & 15)];
            const float b = upHist[(std::size_t) ((upPos + 16 - (kPairs + k)) & 15)];
            acc += coeffs2x[(std::size_t) k] * (a + b);
        }
        out0 = acc;

        // Sub-sample 2n+1 hits only the centre tap (2 * 0.5 = 1.0) at x[n - 7].
        out1 = upHist[(std::size_t) ((upPos + 16 - (kPairs - 1)) & 15)];
        upPos = (upPos + 1) & 15;
    }

    /** Filter and downsample 2 high-rate samples (in0 at 2n, in1 at 2n+1) -> 1 base-rate sample. */
    float downsample (float in0, float in1)
    {
        downHist[(std::size_t) downPos] = in0;
        downPos = (downPos + 1) & 31;
        downHist[(std::size_t) downPos] = in1;

        // Evaluate 31-tap symmetric halfband FIR centred at age 16 (offsets 1..31 from downPos),
        // giving an exact integer roundtrip delay of 15 base-rate samples.
        float acc = 0.5f * downHist[(std::size_t) ((downPos + 32 - 16) & 31)];
        for (int k = 0; k < kPairs; ++k)
        {
            const int d = 2 * k + 1;
            const float a = downHist[(std::size_t) ((downPos + 32 - (16 - d)) & 31)];
            const float b = downHist[(std::size_t) ((downPos + 32 - (16 + d)) & 31)];
            acc += coeffs[(std::size_t) k] * (a + b);
        }
        downPos = (downPos + 1) & 31;
        return acc;
    }

private:
    static double besselI0 (double x)
    {
        double sum = 1.0, term = 1.0;
        const double halfSq = 0.25 * x * x;
        for (int k = 1; k < 28; ++k)
        {
            term *= halfSq / ((double) k * (double) k);
            sum += term;
            if (term < 1.0e-15 * sum) break;
        }
        return sum;
    }

    void initCoeffs()
    {
        constexpr double beta = 8.6; // ~88 dB stopband attenuation
        const double invI0 = 1.0 / besselI0 (beta);
        double pairSum = 0.0;
        double raw[kPairs];
        for (int k = 0; k < kPairs; ++k)
        {
            const int n = 2 * k + 1;
            const double ratio = (double) n / (double) (2 * kPairs);
            const double win = besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - ratio * ratio))) * invI0;
            const double sinc = ((k & 1) ? -1.0 : 1.0) / (std::numbers::pi * (double) n);
            raw[k] = sinc * win;
            pairSum += raw[k];
        }
        // Normalize so 0.5 + 2 * sum(coeffs) == 1.0 exactly (0.000 dB DC gain).
        const double norm = 0.25 / pairSum;
        for (int k = 0; k < kPairs; ++k)
        {
            coeffs[(std::size_t) k] = (float) (raw[k] * norm);
            coeffs2x[(std::size_t) k] = (float) (2.0 * raw[k] * norm);
        }
    }

    std::array<float, kPairs> coeffs {};
    std::array<float, kPairs> coeffs2x {};
    std::array<float, 16> upHist {};
    std::array<float, 32> downHist {};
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
        upS0.fill (0.0f); upS1.fill (0.0f);
        dnS0.fill (0.0f); dnS1.fill (0.0f);
    }

    void upsample (float x, float& out0, float& out1)
    {
        out0 = runBranch (x, a0, upS0);
        out1 = runBranch (x, a1, upS1);
    }

    float downsample (float in0, float in1)
    {
        return 0.5f * (runBranch (in0, a1, dnS1) + runBranch (in1, a0, dnS0));
    }

private:
    static constexpr std::array<float, kCells> a0 {
        0.03668150f, 0.27463176f, 0.56109870f, 0.76974183f
    };
    static constexpr std::array<float, kCells> a1 {
        0.13654762f, 0.42313862f, 0.67754005f, 0.88955181f
    };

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

    std::array<float, kCells> upS0 {}, upS1 {}, dnS0 {}, dnS1 {};
};

/** Stereo 1x / 2x / 4x / 8x / 16x oversampler supporting both Linear-Phase FIR (exact integer PDC latency,
    zero phase shift for parallel Dry/Wet) and Minimum-Phase polyphase IIR (0-sample latency, zero pre-ringing). */
class StereoOversampler
{
public:
    static constexpr int kMaxOrder = 4;
    static constexpr int kMaxFactor = 1 << kMaxOrder;

    void reset()
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < kMaxOrder; ++s)
            {
                stages[s][ch].reset();
                minStages[s][ch].reset();
                align[s][ch] = 0.0f;
            }
    }

    /** Exact base-rate integer latency for order 0 (1x) .. 4 (16x); Minimum-Phase mode has 0-sample latency. */
    static int latencySamples (int order, bool minPhase = false)
    {
        if (minPhase || order <= 0)
            return 0;
        static constexpr int lat[kMaxOrder + 1] { 0, 15, 23, 27, 29 };
        return lat[order > kMaxOrder ? kMaxOrder : order];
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
                else
                    stages[s][ch].upsample (cur[i], next[2 * i], next[2 * i + 1]);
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
                                   : stages[s][ch].downsample (cur[2 * i], cur[2 * i + 1]);
            }
            if (! minPhase && s > 0)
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

private:
    HalfbandStage2x stages[kMaxOrder][2];
    MinPhaseHalfbandStage2x minStages[kMaxOrder][2];
    float align[kMaxOrder][2] {};
};
} // namespace justcomp
