#pragma once
// Auto-Ride coefficients, tuned on real music by `justcomp_features ride-train` (MUSDB18-HQ, 354 train stems).
// Held-out test loss 0.960978 (previous 0.971624, 1.0 = Auto-Ride off; mean of section-GR and output spread ratios).

namespace justcomp::model
{
struct RideCoeffs
{
    float driftGain;  // threshold follows section level vs the learned / expected level (dB per dB)
    float burstGain;  // extra compression on short bursts above the 2.5 s phrase level (dB per dB)
    float smooth;     // one-pole smoothing per 80 ms update (0 = instant, 1 = frozen)
    float sharpNorm;  // attack-sharpness difference that counts as "much more transient"
    float transNorm;  // onset-density difference that counts as "much more transient"
    float decayNorm;  // decay-rate difference that counts as "much more sustained"
    float subNorm;    // sub-energy-ratio difference that counts as "much more sustained"
    float ratioGain;  // ratio rises by this fraction when a passage is "much more dynamic" (crest) than the baseline
    float crestNorm;  // crest-factor difference (dB) that counts as "much more dynamic"
};

inline constexpr RideCoeffs kRide { 0.42f, -0.2f, 0.88f, 11.9848f, 7.53333f, 1.81305f, 0.513287f, 0.3f, 8.39181f };
} // namespace justcomp::model
