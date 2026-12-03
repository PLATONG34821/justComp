// Build the justcomp_oversampling_bench target in Release to compare the stereo 4x FIR paths.
#include "../src/core/Oversampler.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace
{
constexpr int sampleRate = 44100, channels = 2, order = 2, factor = 1 << order;
constexpr int maxBlock = 1024;
using InputBlock = juce::dsp::AudioBlock<const float>;
using OutputBlock = juce::dsp::AudioBlock<float>;

float saturate (float sample) { return sample - 0.25f * sample * sample * sample; }

template <typename Oversampler>
struct SamplePath
{
    void reset() { oversampler.reset(); }
    float latency() const { return static_cast<float> (Oversampler::latencySamples (order)); }

    void process (InputBlock in, OutputBlock out, bool nonlinear)
    {
        for (std::size_t frame = 0; frame < in.getNumSamples(); ++frame)
            for (int channel = 0; channel < channels; ++channel)
            {
                float highRate[factor];
                oversampler.upsample (channel, order, in.getChannelPointer (channel)[frame], highRate);
                if (nonlinear)
                    for (auto& sample : highRate) sample = saturate (sample);
                out.getChannelPointer (channel)[frame] = oversampler.downsample (channel, order, highRate);
            }
    }

    Oversampler oversampler;
};

struct JucePath
{
    JucePath() { oversampler.initProcessing (maxBlock); }
    void reset() { oversampler.reset(); }
    float latency() const { return oversampler.getLatencyInSamples(); }

    void process (InputBlock in, OutputBlock out, bool nonlinear)
    {
        auto highRate = oversampler.processSamplesUp (in);
        if (nonlinear)
            for (std::size_t channel = 0; channel < highRate.getNumChannels(); ++channel)
            {
                auto* samples = highRate.getChannelPointer (channel);
                for (std::size_t i = 0; i < highRate.getNumSamples(); ++i) samples[i] = saturate (samples[i]);
            }
        oversampler.processSamplesDown (out);
    }

    juce::dsp::Oversampling<float> oversampler{channels, order, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple,
                                               true, true};
};

template <typename Path>
void render (Path& path, const juce::AudioBuffer<float>& input, juce::AudioBuffer<float>& output, int blockSize,
             bool nonlinear)
{
    const InputBlock in (input);
    const OutputBlock out (output);
    const auto frames = input.getNumSamples();
    for (int pos = 0; pos < frames; pos += blockSize)
    {
        const auto count = std::min (blockSize, frames - pos);
        path.process (in.getSubBlock (pos, count), out.getSubBlock (pos, count), nonlinear);
    }
}

void fillTone (juce::AudioBuffer<float>& buffer, int hz)
{
    const double phaseStep = 2.0 * std::numbers::pi * hz / sampleRate;
    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        buffer.setSample (0, i, static_cast<float> (0.85 * std::sin (phaseStep * i)));
        buffer.setSample (1, i, static_cast<float> (0.65 * std::cos (phaseStep * i)));
    }
}

// Measure a bin over one steady-state second with an integer number of cycles.
double toneAmplitude (const juce::AudioBuffer<float>& buffer, int hz)
{
    const auto* data = buffer.getReadPointer (0, buffer.getNumSamples() - sampleRate);
    const auto phaseStep = 2.0 * std::numbers::pi * hz / sampleRate;
    double re = 0, im = 0;
    for (int i = 0; i < sampleRate; ++i)
    {
        re += data[i] * std::cos (phaseStep * i);
        im += data[i] * std::sin (phaseStep * i);
    }
    return 2.0 * std::hypot (re, im) / sampleRate;
}

double decibels (double amplitude) { return 20.0 * std::log10 (std::max (1.0e-15, amplitude)); }

struct Timing
{
    double milliseconds = 0;
    double checksum = 0;
};

template <typename Path>
Timing timePath (Path& path, const juce::AudioBuffer<float>& input, juce::AudioBuffer<float>& output, int blockSize)
{
    std::array<double, 7> times{};
    Timing result;
    render (path, input, output, blockSize, true); // warm-up
    for (auto& elapsed : times)
    {
        path.reset();
        const auto start = std::chrono::steady_clock::now();
        render (path, input, output, blockSize, true);
        elapsed = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count();
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < output.getNumSamples(); ++i) result.checksum += std::abs (output.getSample (c, i));
    }
    std::sort (times.begin(), times.end());
    result.milliseconds = times[times.size() / 2];
    return result;
}

template <typename Path>
int impulseDelay (Path& path, juce::AudioBuffer<float>& input, juce::AudioBuffer<float>& output)
{
    input.clear();
    input.setSample (0, 0, 1.0f);
    path.reset();
    render (path, input, output, 256, false);
    const auto* impulse = output.getReadPointer (0);
    const auto* end = impulse + maxBlock;
    return static_cast<int> (std::max_element (impulse, end) - impulse);
}
} // namespace

int main()
{
    // A 250 ms lead-in lets both filters settle before measuring the output spectrum.
    juce::AudioBuffer<float> input (channels, sampleRate + sampleRate / 4), output (channels, input.getNumSamples());
    SamplePath<justcomp::ScalarStereoOversampler> current;
    JucePath juce;

    SamplePath<justcomp::SimdStereoOversampler> simd;
#if !JUCE_USE_SIMD
    std::puts ("JUCE SIMD is unavailable on this platform. The SIMD candidate uses the scalar fallback.");
#endif
    const auto impulseMatches = [&] (auto& path, const char* label)
    {
        const auto measured = impulseDelay (path, input, output);
        std::printf ("%s latency: %.2f samples reported, %d measured\n", label, path.latency(), measured);
        return std::abs (static_cast<float> (measured) - path.latency()) < 0.1f;
    };
    std::printf ("Stereo 4x FIR, %d Hz (current, JUCE, JUCE SIMD)\n", sampleRate);
    const bool currentLatency = impulseMatches (current, "Current");
    const bool juceLatency = impulseMatches (juce, "JUCE");
    const bool simdLatency = impulseMatches (simd, "JUCE SIMD");

    const auto aliasDb = [&] (auto& path, int tone, int alias)
    {
        path.reset();
        render (path, input, output, 256, true);
        return decibels (toneAmplitude (output, alias) / toneAmplitude (output, tone));
    };
    for (int tone : {11000, 18000})
    {
        const int alias = std::abs (sampleRate - 3 * tone); // where the unfiltered cubic harmonic would fold
        fillTone (input, tone);
        std::printf ("%d Hz tone, %d Hz alias (dBc): %.2f, %.2f, %.2f\n", tone, alias,
                     aliasDb (current, tone, alias), aliasDb (juce, tone, alias), aliasDb (simd, tone, alias));
    }

    fillTone (input, 20000);
    const auto gain = [&] (auto& path)
    {
        path.reset();
        render (path, input, output, 256, false);
        return decibels (toneAmplitude (output, 20000) / 0.85);
    };
    std::printf ("20 kHz round-trip gain (dB): %.4f, %.4f, %.4f\n", gain (current), gain (juce), gain (simd));

    juce::Random random (42);
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < input.getNumSamples(); ++i) input.setSample (c, i, 2.0f * random.nextFloat() - 1.0f);
    bool parity = true;
    for (int stageCount = 0; stageCount <= justcomp::StereoOversampler::kMaxOrder; ++stageCount)
    {
        current.reset();
        simd.reset();
        float maxError = 0.0f;
        for (int frame = 0; frame < input.getNumSamples(); ++frame)
            for (int c = 0; c < input.getNumChannels(); ++c)
            {
                float a[justcomp::StereoOversampler::kMaxFactor], b[justcomp::StereoOversampler::kMaxFactor];
                const float sample = input.getSample (c, frame);
                current.oversampler.upsample (c, stageCount, sample, a);
                simd.oversampler.upsample (c, stageCount, sample, b);
                for (int i = 0; i < (1 << stageCount); ++i)
                {
                    a[i] = saturate (a[i]);
                    b[i] = saturate (b[i]);
                }
                const float scalar = current.oversampler.downsample (c, stageCount, a);
                const float vector = simd.oversampler.downsample (c, stageCount, b);
                parity = parity && std::isfinite (scalar) && std::isfinite (vector);
                maxError = std::max (maxError, std::abs (scalar - vector));
            }
        parity = parity && maxError < 2.0e-6f;
        std::printf ("%dx FIR maximum SIMD sample error vs scalar on stereo noise: %.3g\n", 1 << stageCount,
                     maxError);
    }

    fillTone (input, 11000);
    const double duration = static_cast<double> (input.getNumSamples()) / sampleRate;
    const auto valid = [] (Timing timing) { return std::isfinite (timing.checksum) && timing.checksum > 0.0; };
    bool timingsValid = true;
    for (int block : {64, 256, maxBlock})
    {
        const auto a = timePath (current, input, output, block);
        const auto b = timePath (juce, input, output, block);
        const auto c = timePath (simd, input, output, block);
        timingsValid = timingsValid && valid (a) && valid (b) && valid (c);
        std::printf ("Block %d median processing time per audio second (ms): %.3f, %.3f, %.3f\n", block,
                     a.milliseconds / duration, b.milliseconds / duration, c.milliseconds / duration);
    }
    return timingsValid && currentLatency && juceLatency && simdLatency && parity ? 0 : 1;
}
