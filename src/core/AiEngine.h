#pragma once

#include "Analyzer.h"
#include "Compressor.h"

#include <array>

namespace justcomp
{
enum class SourceProfile : int
{
    Auto = 0,
    Vocal = 1,
    Drums = 2,
    Bass = 3,
    Bus = 4
};

inline const char* profileName (SourceProfile p)
{
    switch (p)
    {
        case SourceProfile::Auto:  return "Auto";
        case SourceProfile::Vocal: return "Vocal";
        case SourceProfile::Drums: return "Drums";
        case SourceProfile::Bass:  return "Bass";
        case SourceProfile::Bus:   return "Bus";
    }
    return "Auto";
}

struct AiPrediction
{
    CompParams params {};
    SignalFeatures learnedFeatures {}; // 15 s track baseline used to anchor Auto-Ride when available
    SourceProfile detectedProfile = SourceProfile::Vocal;
    float confidence = 0.0f;
    std::array<float, 4> classProbs {};
    float baseTargetGrDb = 5.0f;
    float referenceLevelDb = -16.0f;
    float peakCeilingDb = -6.0f;
    bool smartDucking = false; // true when learned from an External Sidechain trigger
};

struct AutoRideOffsets
{
    float thresholdDeltaDb = 0.0f; // [-5.0, +5.0] dB
    float attackScale = 1.0f;      // [0.65, 1.60]x
    float releaseScale = 1.0f;     // [0.65, 1.50]x
    float scHpfDeltaHz = 0.0f;     // [0.0, +60.0] Hz
    float makeupDeltaDb = 0.0f;    // [-2.5, +2.5] dB
    bool active = false;
};

/** v0.2 Embedded neural inference engine:
    - Option A (`predictSmartLearn`): 15-second Smart Learn predicting threshold, ratio, attack,
      release, knee, SC HPF, lookahead, stereo link, character style (Clean/VCA/Opto/FET),
      and soft clipper — plus dedicated Smart Ducking when External Sidechain is active.
    - Option C (`updateAutoRide`): continuous live dynamics rider with instant silence freeze. */
class AiEngine
{
public:
    static AiPrediction predictSmartLearn (const SignalFeatures& features,
                                           SourceProfile selectedProfile,
                                           float intensity = 1.0f,
                                           bool autoMakeup = true,
                                           bool extSidechain = false);

    static CompParams applyIntensity (const AiPrediction& base, float intensity, bool autoMakeup);

    static std::array<float, 4> classify (const SignalFeatures& features, SourceProfile& topOut, float& confOut);

    AutoRideOffsets updateAutoRide (const SignalFeatures& shortTerm400ms,
                                    const SignalFeatures& phrase2500ms,
                                    const CompParams& baseParams,
                                    float intensity = 1.0f,
                                    bool autoMakeup = true,
                                    const SignalFeatures* learnedBaseline = nullptr);

    void resetAutoRide() { rideState = {}; }

    static CompParams combineWithRide (const CompParams& base, const AutoRideOffsets& ride);

private:
    AutoRideOffsets rideState {};
};
} // namespace justcomp
