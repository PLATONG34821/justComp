#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace justcomp
{
/** 14-dimensional audio descriptor extracted from a window of stereo audio.
    Shared identically between Python training (`scripts/train_model.py`),
    15-second Smart Learn (Option A), and Continuous Live Auto-Ride (Option C). */
struct SignalFeatures
{
    static constexpr std::size_t kDim = 14;

    float lufsIntegrated = -24.0f; // 0: BS.1770 K-weighted loudness (LUFS)
    float peakDb = -12.0f;         // 1: sample peak (dBFS)
    float rmsP90Db = -16.0f;       // 2: 90th percentile 10 ms frame RMS (dBFS)
    float rmsP50Db = -20.0f;       // 3: median 10 ms frame RMS (dBFS)
    float rmsP10Db = -28.0f;       // 4: 10th percentile gated frame RMS (dBFS)
    float crestDb = 10.0f;         // 5: peakDb - overall RMS dB
    float dynamicSpreadDb = 8.0f;  // 6: rmsP90Db - rmsP10Db
    float transientDensity = 2.0f; // 7: detected onsets per second
    float attackSharpness = 3.0f;  // 8: mean positive dB step on onset frames (dB / 10 ms)
    float decayRate = 1.5f;        // 9: mean negative dB step after peaks (dB / 10 ms)
    float subEnergyRatio = 0.25f;  // 10: fraction of broadband energy < 120 Hz
    float midEnergyRatio = 0.50f;  // 11: fraction of broadband energy 250 - 3500 Hz
    float highEnergyRatio = 0.15f; // 12: fraction of broadband energy > 4000 Hz
    float stereoWidth = 0.10f;     // 13: sideEnergy / (midEnergy + sideEnergy + eps)

    float tailPeakDb = -100.0f;    // peak of the latest 80 ms (instant silence gate for Auto-Ride)
    bool valid = false;            // false when signal is silent (< -58 dBFS)

    std::array<float, kDim> toVector() const
    {
        return {
            lufsIntegrated, peakDb, rmsP90Db, rmsP50Db, rmsP10Db,
            crestDb, dynamicSpreadDb, transientDensity, attackSharpness, decayRate,
            subEnergyRatio, midEnergyRatio, highEnergyRatio, stereoWidth
        };
    }
};

/** Exact ITU-R BS.1770-4 K-weighting biquad coefficients for arbitrary sample rate:
    stage 0 = high-shelf, stage 1 = RLB high-pass, each {b0, b1, b2, a1, a2}. */
std::array<std::array<double, 5>, 2> kWeightingCoefficients (double sampleRate);

/** Streaming 10 ms frame analyzer supporting both:
    - Smart Learn (Option A): accumulate ~3.0 s of active audio and summarize.
    - Live Auto-Ride (Option C): rolling ring of 10 ms frames queried over short (400 ms)
      and phrase (2.5 s) windows with zero real-time thread blocking. */
class FeatureAnalyzer
{
public:
    struct FrameStats
    {
        float kWeightedMeanSq = 0.0f; // L^2 + R^2 after K-weighting
        float rawMeanSq = 0.0f;       // 0.5 * (L^2 + R^2)
        float peakLin = 0.0f;
        float subSq = 0.0f;
        float midSq = 0.0f;
        float highSq = 0.0f;
        float midChanSq = 0.0f;
        float sideChanSq = 0.0f;
    };

    void prepare (double sampleRate);
    void reset();

    /** Push stereo samples from a background/analyzer worker; returns how many new 10 ms frames completed. */
    int pushSamples (const float* left, const float* right, std::size_t numSamples);

    /** Number of active (non-silent > -58 dBFS) 10 ms frames collected since resetLearn().
        Silent frames are skipped entirely, so pauses neither count nor dilute the analysis. */
    int activeLearnFrames() const { return (int) learnFrames.size(); }
    static constexpr std::size_t kMaxLearnFrames = 1500; // 15 s of active audio
    void resetLearn();
    SignalFeatures computeLearnFeatures() const;

    /** Rolling window features over the most recent `windowFrames` (1 frame = 10 ms). */
    SignalFeatures computeRecentFeatures (int windowFrames) const;

    /** Instantaneous short-term loudness / peak from recent frames for UI readouts. */
    float recentLufs (int windowFrames = 40) const;
    float recentPeakDb (int windowFrames = 15) const;

private:
    struct BiquadD
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;
        void reset() { z1 = z2 = 0.0; }
        double process (double x)
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    void setupFilters();
    void commitFrame();
    static SignalFeatures summarize (const FrameStats* frames, std::size_t count);

    double sr = 48000.0;
    int samplesPerFrame = 480; // 10 ms
    int sampleCountInFrame = 0;
    FrameStats current {};

    BiquadD kwShelfL, kwShelfR, kwHpL, kwHpR;
    BiquadD lpSub, bpMidHp, bpMidLp, hpHigh;

    // Rolling ring buffer of 400 frames (4.0 seconds) for Live Auto-Ride & metering
    static constexpr std::size_t kRingSize = 400;
    std::array<FrameStats, kRingSize> ring {};
    std::size_t ringWrite = 0;
    std::size_t ringFilled = 0;

    // Smart Learn buffer: active frames only (up to kMaxLearnFrames)
    std::vector<FrameStats> learnFrames;
};
} // namespace justcomp
