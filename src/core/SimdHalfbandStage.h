#pragma once

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <cstddef>
#include <cstring>
#include <numeric>

namespace justcomp
{
#if JUCE_USE_SIMD
/** Same halfband filter as the scalar stage. Mirrored rings let SIMD read the samples in order. */
template <int Pairs, typename ScalarStage>
class SimdHalfbandStage2x
{
public:
    static constexpr int kLatencySamples = ScalarStage::kLatencySamples;

    void reset()
    {
        up = {};
        down = {};
        centre.fill (0.0f);
    }

    void upsample (float x, float& even, float& odd)
    {
        up.push (x);
        const auto* history = up.history();
        even = 2.0f * dot (history);
        odd = history[pairs];
    }

    float downsample (float even, float odd)
    {
        centre[down.next] = odd;
        const float centreTap = centre[(down.next + length - pairs) & mask];
        down.push (even);
        return 0.5f * centreTap + dot (down.history());
    }

private:
    static constexpr std::size_t pairs = Pairs, length = 2 * pairs, mask = length - 1;

    struct MirroredHistory
    {
        void push (float sample)
        {
            data[next] = data[next + length] = sample;
            next = (next + 1) & mask;
        }

        const float* history() const { return data.data() + next; }

        std::array<float, 2 * length> data{};
        std::size_t next = 0;
    };

    // The two sides of the symmetric filter use the same coefficients in opposite order.
    using Batch = juce::dsp::SIMDRegister<float>;
    static const std::array<float, length>& taps()
    {
        alignas (alignof (Batch)) static const std::array<float, length> w = []
        {
            const ScalarStage original;
            std::array<float, length> weights{};
            for (std::size_t i = 0; i < pairs; ++i)
            {
                weights[pairs - 1 - i] = original.coefficients()[i];
                weights[pairs + i] = original.coefficients()[i];
            }
            return weights;
        }();
        return w;
    }

    static float dot (const float* data)
    {
        const auto& w = taps();
        constexpr auto width = Batch::size();
        if constexpr (length % (2 * width) != 0)
        {
            return std::inner_product (w.begin(), w.end(), data, 0.0f);
        }
        else
        {
            Batch sum1{}, sum2{};
            for (std::size_t i = 0; i < length; i += 2 * width)
            {
                // A mirrored history starts at any sample, so load it without an alignment assumption.
                Batch::vSIMDType first, second;
                std::memcpy (&first, data + i, sizeof first);
                std::memcpy (&second, data + i + width, sizeof second);
                sum1 = Batch::multiplyAdd (sum1, Batch::fromNative (first), Batch::fromRawArray (w.data() + i));
                sum2 = Batch::multiplyAdd (sum2, Batch::fromNative (second), Batch::fromRawArray (w.data() + i + width));
            }
            return (sum1 + sum2).sum();
        }
    }

    MirroredHistory up, down;
    std::array<float, length> centre{};
};
#endif
} // namespace justcomp
