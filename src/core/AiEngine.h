#pragma once

#include "Analyzer.h"
#include "Compressor.h"
#include "RideWeights.h"

#include <array>
#include <cstddef>
#include <string>

namespace justcomp
{
enum class SourceProfile : int
{
    Auto = 0,
    Vocal = 1,
    Drums = 2,
    Bass = 3,
    Bus = 4,
    Guitar = 5,
    Keys = 6,      // piano, mallets
    Synth = 7,     // synth leads
    Strings = 8,
    Horns = 9,     // brass
    Organ = 10,
    Pad = 11,      // synth pads
    Woodwinds = 12 // sax, flute, clarinet
};

constexpr int kNumProfiles = 12; // detectable sources (everything but Auto)

enum class AiGoal : int
{
    Balanced    = 0,
    Transparent = 1,
    Punchy      = 2,
    Warm        = 3,
    Glue        = 4
};

inline const char* goalName (AiGoal g)
{
    switch (g)
    {
        case AiGoal::Balanced:    return "Balanced";
        case AiGoal::Transparent: return "Transparent";
        case AiGoal::Punchy:      return "Punchy";
        case AiGoal::Warm:        return "Warm";
        case AiGoal::Glue:        return "Glue";
    }
    return "Balanced";
}

inline const char* profileName (SourceProfile p)
{
    switch (p)
    {
        case SourceProfile::Auto:  return "Auto";
        case SourceProfile::Vocal: return "Vocal";
        case SourceProfile::Drums: return "Drums";
        case SourceProfile::Bass:  return "Bass";
        case SourceProfile::Bus:   return "Bus";
        case SourceProfile::Guitar:  return "Guitar";
        case SourceProfile::Keys:    return "Keys";
        case SourceProfile::Synth:   return "Synth";
        case SourceProfile::Strings: return "Strings";
        case SourceProfile::Horns:   return "Horns";
        case SourceProfile::Organ:     return "Organ";
        case SourceProfile::Pad:       return "Pad";
        case SourceProfile::Woodwinds: return "Woodwinds";
    }
    return "Auto";
}

struct AiPrediction
{
    CompParams params {};
    SignalFeatures learnedFeatures {}; // 15 s track baseline used to anchor Auto-Ride when available
    SourceProfile detectedProfile = SourceProfile::Vocal;
    float confidence = 0.0f;
    std::array<float, kNumProfiles> classProbs {};
    float baseTargetGrDb = 5.0f;
    float referenceLevelDb = -16.0f;
    float peakCeilingDb = -6.0f;
    bool smartDucking = false; // true when learned from an External Sidechain trigger
    float thresholdTrimDb = 0.0f;  // correction found by testing the settings on the learned audio itself
    float measuredGrDb = -1.0f;    // compression those settings really gave on that audio (-1 = not tested)
    AiGoal goal = AiGoal::Balanced;
};

struct AutoRideOffsets
{
    float thresholdDeltaDb = 0.0f; // [-5.0, +5.0] dB
    float attackScale = 1.0f;      // [0.65, 1.60]x
    float releaseScale = 1.0f;     // [0.65, 1.50]x
    float scHpfDeltaHz = 0.0f;     // [0.0, +60.0] Hz
    float makeupDeltaDb = 0.0f;    // [-2.5, +2.5] dB
    float ratioScale = 1.0f;       // [0.75, 1.35]x
    bool active = false;
};

/** v0.2 Embedded neural inference engine:
    - Option A (`predictSmartLearn`): 15-second Smart Learn predicting threshold, ratio, attack,
      release, knee, SC HPF, lookahead, stereo link, character style (all 7, incl. Mastering / Punch / Vari-Mu),
      and soft clipper — plus dedicated Smart Ducking when External Sidechain is active.
    - Option C (`updateAutoRide`): continuous live dynamics rider with instant silence freeze. */
class AiEngine
{
public:
    static AiPrediction predictSmartLearn (const SignalFeatures& features,
                                           SourceProfile selectedProfile,
                                           float intensity = 1.0f,
                                           bool autoMakeup = true,
                                           bool extSidechain = false,
                                           AiGoal goal = AiGoal::Balanced);

    static CompParams applyIntensity (const AiPrediction& base, float intensity, bool autoMakeup,
                                      AiGoal goal = AiGoal::Balanced);

    /** Plays `numSamples` of learned audio through the real compressor and nudges the threshold until the
        compression on loud parts matches what Smart Learn aimed for (instead of trusting the level estimate). */
    static void refineOnAudio (AiPrediction& pred, float intensity, bool autoMakeup,
                               const float* left, const float* right, std::size_t numSamples, double sampleRate);

    /** Reference matching: nudges the threshold until the learned audio, once compressed, has the same loud-to-quiet
        spread (dynamicSpreadDb) as the reference. Returns the spread reached, or -1 when nothing was learned. */
    static float matchReference (AiPrediction& pred, const SignalFeatures& reference, float intensity, bool autoMakeup,
                                 const float* left, const float* right, std::size_t numSamples, double sampleRate);

    /** GR on loud parts (80th percentile of active 512-sample blocks) for `p` on the given audio. */
    static float measureGrDb (const CompParams& p, const float* left, const float* right, std::size_t numSamples, double sampleRate);

    /** One plain sentence on what Smart Learn chose and why. */
    static std::string explain (const AiPrediction& pred);

    static std::array<float, kNumProfiles> classify (const SignalFeatures& features, SourceProfile& topOut, float& confOut);

    AutoRideOffsets updateAutoRide (const SignalFeatures& shortTerm400ms,
                                    const SignalFeatures& phrase2500ms,
                                    const CompParams& baseParams,
                                    float intensity = 1.0f,
                                    bool autoMakeup = true,
                                    const SignalFeatures* learnedBaseline = nullptr);

    void resetAutoRide() { rideState = {}; }
    void setRideCoeffs (const model::RideCoeffs& c) { coeffs = c; } // for training only

    static CompParams combineWithRide (const CompParams& base, const AutoRideOffsets& ride);

private:
    AutoRideOffsets rideState {};
    model::RideCoeffs coeffs = model::kRide;
};
} // namespace justcomp
