#pragma once

#include "Oversampler.h"

#include <array>
#include <cstddef>
#include <vector>

namespace justcomp
{
/** Four distinct analog/digital compression character topologies. */
enum class CompStyle : int
{
    Clean = 0, // Transparent modern mastering/bus with subtle upward micro-detail
    Vca   = 1, // Punchy console VCA (firm threshold snap, odd-order transformer warmth)
    Opto  = 2, // Tube-optical T4B leveler (nonlinear LDR memory release, silky wide knee, 2nd-order tube warmth)
    Fet   = 3  // Aggressive 1176-style FET (ultra-fast peak grab, high-over ratio bite, harmonic grit)
};

inline const char* styleName (CompStyle s)
{
    switch (s)
    {
        case CompStyle::Clean: return "Clean";
        case CompStyle::Vca:   return "VCA";
        case CompStyle::Opto:  return "Opto";
        case CompStyle::Fet:   return "FET";
    }
    return "VCA";
}

/** Dynamics direction: what happens to the signal relative to the threshold. */
enum class CompMode : int
{
    Compress = 0, // downward compression above threshold
    Expand   = 1, // downward expansion / gating below threshold
    Upward   = 2, // upward compression: lifts quiet material below threshold
    Inflate  = 3, // upward expansion: pushes peaks above threshold further up (punch)
    Shape    = 4  // two-sided: compresses above and lifts below threshold (dense, "squash both ways")
};

inline const char* modeName (CompMode m)
{
    switch (m)
    {
        case CompMode::Compress: return "Compress";
        case CompMode::Expand:   return "Expand";
        case CompMode::Upward:   return "Upward";
        case CompMode::Inflate:  return "Inflate";
        case CompMode::Shape:    return "Shape";
    }
    return "Compress";
}

/** Channel routing: Left/Right, Mid/Side, Mid-only (sides untouched), or Side-only (mid untouched). */
enum class StereoMode : int
{
    LR = 0,
    MS = 1,
    MidOnly = 2,
    SideOnly = 3
};

inline const char* stereoModeName (StereoMode m)
{
    switch (m)
    {
        case StereoMode::LR:       return "L/R";
        case StereoMode::MS:       return "M/S";
        case StereoMode::MidOnly:  return "MID ONLY";
        case StereoMode::SideOnly: return "SIDE ONLY";
    }
    return "L/R";
}

/** What the plug-in outputs: normal result, the removed/added difference, or the filtered detector signal. */
enum class ListenMode : int
{
    Output = 0,
    Delta = 1,
    Sidechain = 2
};

struct CompParams
{
    float thresholdDb = -18.0f;  // [-48, 0] dB
    float ratio = 4.0f;          // [1, 20] : 1
    float attackMs = 10.0f;      // [0.1, 100] ms
    float releaseMs = 120.0f;    // [10, 1000] ms
    float kneeDb = 6.0f;         // [0, 18] dB
    float scHpfHz = 60.0f;       // [20, 400] Hz (<= 20.5 Hz bypasses sidechain HPF)
    float inputGainDb = 0.0f;    // [-24, 24] dB pre-compressor input trim
    float makeupDb = 0.0f;       // [-12, 24] dB manual makeup / trim
    float outputGainDb = 0.0f;   // [-24, 24] dB post-mix output trim
    float mix = 1.0f;            // [0, 1] dry/wet

    // v0.2 Pro DSP capabilities
    CompStyle style = CompStyle::Vca;
    float lookaheadMs = 0.0f;    // [0, 20] ms true delay-compensated lookahead
    float stereoLink = 1.0f;     // [0, 1] 0 = dual-mono, 1 = 100% stereo linked
    int oversamplingOrder = 0;   // 0 = 1x, 1 = 2x, 2 = 4x, 3 = 8x, 4 = 16x linear-phase halfband
    bool softClip = false;       // anti-aliased tanh output ceiling clipper
    bool autoLufsMatch = false;  // closed-loop real-time BS.1770 LUFS loudness matcher
    bool extSidechain = false;   // route external sidechain bus into detector
    bool bypass = false;

    // v0.3 detector & monitoring
    CompMode mode = CompMode::Compress;
    float holdMs = 0.0f;         // [0, 500] ms hold before release starts
    float rangeDb = 48.0f;       // [0, 48] dB max gain change (48 = unlimited cut; boosts are always capped at 24 dB)
    float rmsMix = 0.0f;         // [0, 1] blend of a long RMS detector into the style's own detector
    float rmsLengthMs = 30.0f;   // [1, 300] ms RMS window for rmsMix
    float scGainDb = 0.0f;       // [-24, 24] dB detector input gain (after the sidechain EQ)
    float floorDb = -72.0f;      // [-96, -30] dBFS: Upward/Shape lift fades out below floor+12 dB so hiss is never lifted
    float scLpfHz = 20000.0f;    // [1000, 20000] Hz (>= 19.5 kHz bypasses sidechain LPF)
    float scBellHz = 3000.0f;    // [100, 12000] Hz sidechain bell centre
    float scBellDb = 0.0f;       // [-18, 18] dB sidechain bell gain (0 = off)
    float scBellQ = 1.2f;        // [0.3, 8] bell bandwidth
    int scHpfSlope = 0;          // 0 = 12, 1 = 24, 2 = 48 dB/oct (Butterworth cascade)
    int scLpfSlope = 0;          // 0 = 12, 1 = 24, 2 = 48 dB/oct
    float scBell2Hz = 1000.0f;   // [40, 16000] Hz second bell
    float scBell2Db = 0.0f;      // [-18, 18] dB (0 = off)
    float scBell2Q = 1.2f;       // [0.3, 8]
    float scShelfHz = 8000.0f;   // [1000, 16000] Hz high shelf corner
    float scShelfDb = 0.0f;      // [-18, 18] dB (0 = off)
    bool midSide = false;        // legacy convenience flag; synced with stereoMode when set
    StereoMode stereoMode = StereoMode::LR;
    ListenMode listen = ListenMode::Output;

    // Pro flagship capabilities: program-dependent Auto-Release, Feedback detector, Spectral taming, Min-Phase OS
    bool autoRelease = false;    // dual peak/RMS program-dependent release across all styles
    bool feedback = false;       // route compressed output back into detector (classic hardware topology)
    float spectral = 0.0f;       // [0, 1] 4-band complementary zero-latency dynamic resonance taming
    bool minPhaseOs = false;     // true = 0-latency minimum-phase polyphase IIR oversampling, false = linear-phase FIR
};

struct BlockMeters
{
    float inputPeakDb = -100.0f;
    float outputPeakDb = -100.0f;
    float detectorDb = -100.0f;
    float gainReductionDb = 0.0f; // dB of attenuation (> 0), or upward boost (< 0) in Upward mode
    float autoLufsTrimDb = 0.0f;  // active closed-loop LUFS makeup offset
};

/** Studio-grade stereo/dual-mono compressor supporting:
    - 4 character topologies (Clean, VCA, Opto LDR memory, FET fast feedback-curve)
    - Compress / Expand / Upward / Inflate / Shape modes with Hold, Range and Floor
    - Sidechain HPF + LPF + bell EQ, L/R or Mid/Side detection, Delta & Sidechain listen
    - True PDC lookahead (0..20 ms) with pre-smoothed transient anticipation
    - 1x .. 16x linear-phase halfband oversampling + oversampled tanh soft clipper
    - Continuous Stereo Link (0% Dual-Mono .. 100% Stereo) & External Sidechain input
    - Closed-loop real-time ITU-R BS.1770-4 LUFS loudness matcher */
class Compressor
{
public:
    static constexpr int kMaxScSections = 11; // 4 (HPF 48 dB/oct) + 4 (LPF) + bell + bell 2 + shelf
    static constexpr double kMaxLookaheadSec = 0.022; // 22 ms buffer ceiling (20 ms max lookahead)

    void prepare (double sampleRate);
    void reset();

    void setParams (const CompParams& params, bool snap = false);
    const CompParams& targetParams() const { return target; }

    /** Total integer sample latency (lookahead + oversampling) for DAW PDC reporting. */
    int latencySamples() const;

    /** Process stereo audio in-place, optionally triggered by an external sidechain bus. */
    BlockMeters process (float* left, float* right, std::size_t numSamples,
                         const float* extScLeft = nullptr, const float* extScRight = nullptr);

    /** Static soft-knee + style transfer curve: returns positive attenuation in dB (>= 0). */
    static float computeGainReductionDb (float inputDb, float thresholdDb, float ratio, float kneeDb,
                                         CompStyle style = CompStyle::Clean);

    /** Mode-aware static curve incl. range: positive = attenuation dB, negative = boost dB. */
    static float computeGainChangeDb (float inputDb, const CompParams& p);

    /** Magnitude response (dB) of the sidechain HPF + LPF + bell chain at `freqHz`, for drawing the EQ curve. */
    static float sidechainResponseDb (const CompParams& p, double freqHz, double sampleRate);

    /** Analytical initial makeup estimate used right when Smart Learn completes. */
    static float estimateAutoMakeupDb (float thresholdDb, float ratio, float kneeDb, float refLevelDb = -14.0f);

    /** Soft-knee tanh output ceiling clipper (engages smoothly above -1.5 dBFS toward -0.1 dBFS). */
    static float softClipSample (float x);

private:
    struct Biquad
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
        void reset() { z1 = z2 = 0.0f; }
        float process (float x)
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    struct ChannelEnvelope
    {
        float peakHold = 0.0f;
        float rmsSq = 0.0f;
        float longRmsSq = 0.0f;  // user RMS window (rmsLengthMs)
        float fastGrDb = 0.0f;
        float slowGrDb = 0.0f;
        float optoMemory = 0.0f; // charges under sustained compression in Opto mode
        float autoRelCharge = 0.0f; // program-dependent release inertia (0 = fast transient, 1 = slow sustain)
        float fbPrevOut = 0.0f;  // z^-1 compressed sample for true feedback topology
        float satPrevX = 0.0f;   // ADAA state for style saturator
        float clipPrevX = 0.0f;  // ADAA state for output soft clipper
        float specLp1 = 0.0f, specLp2 = 0.0f, specLp3 = 0.0f; // 4-band complementary TPT crossover state
        std::array<float, 4> specEnvSq {};
        std::array<float, 4> specGainLin { 1.0f, 1.0f, 1.0f, 1.0f };
        int holdLeft = 0;        // samples left before release may start
        float dcBlockX = 0.0f, dcBlockY = 0.0f;

        void reset()
        {
            *this = {};
            specGainLin = { 1.0f, 1.0f, 1.0f, 1.0f };
        }
    };

    void updateSidechainFilters (double effectiveSr);
    static int designSidechain (const CompParams& p, double rate, std::array<std::array<double, 5>, kMaxScSections>& out);
    void setupLufsFilters (double baseSr);
    void processSingleSampleAtRate (float dryL, float dryR, float scInL, float scInR,
                                    double rate, float& wetL, float& wetR,
                                    float& detDbOut, float& grDbOut, float& scOutL, float& scOutR);
    float saturateStyle (float x, int ch, CompStyle style, float grDb, bool useAdaa) noexcept;
    float softClipAdaa (float x, int ch) noexcept;
    float processSpectral (float x, int ch, float& extraGrDb) noexcept;

    double sr = 48000.0;
    float paramSmoothCoeff = 0.99f;

    CompParams target {};
    float sThresholdDb = -18.0f;
    float sRatio = 4.0f;
    float sAttackMs = 10.0f;
    float sReleaseMs = 120.0f;
    float sKneeDb = 6.0f;
    float sInputGainDb = 0.0f;
    float sMakeupDb = 0.0f;
    float sOutputGainDb = 0.0f;
    float sMix = 1.0f;
    float sStereoLink = 1.0f;
    float sSpectral = 0.0f;
    float sBypassMix = 1.0f;

    float cachedAttackMs = -1.0f, cachedReleaseMs = -1.0f;
    double cachedBallisticsRate = -1.0;
    CompStyle cachedStyle = CompStyle::Vca;
    float attackCoeff = 0.99f, releaseCoeff = 0.999f, slowAttackCoeff = 0.999f, slowReleaseCoeff = 0.9997f;
    float autoFastRelCoeff = 0.995f, autoSlowRelCoeff = 0.9998f;
    float detReleaseAlpha = 0.99f, rmsAlpha = 0.99f, longRmsAlpha = 0.999f;
    float specAlpha1 = 0.02f, specAlpha2 = 0.1f, specAlpha3 = 0.35f, specEnvAlpha = 0.99f;
    float dcBlockAlpha = 0.9993f, optoChargeUp = 0.0004f, optoChargeDown = -0.00015f;
    float autoChargeUp = 0.00032f, autoChargeFast = 0.00139f, autoChargeIdle = 0.99994f;
    float cachedRmsLengthMs = -1.0f;

    // Sidechain EQ: cascaded biquad sections (HPF, LPF, 2 bells, high shelf)
    std::array<Biquad, kMaxScSections> scSecL, scSecR;
    int scSections = 0;
    CompParams scDesigned {};   // sidechain fields the current sections were designed for
    double lastScRate = -1.0;
    bool scEqNeedsUpdate (double rate) const;

    ChannelEnvelope env[2];

    // Lookahead circular delay line (at oversampled rate up to 4x)
    std::vector<float> lookDelayL, lookDelayR;
    int lookDelayMask = 0;
    int lookWritePos = 0;
    int activeLookaheadSamplesBase = 0;

    // 1x..16x oversampler (main audio path + dry delay alignment); scOversampler upsamples the external sidechain
    // through matching filters so the detector sees it band-limited and time-aligned with the main path.
    StereoOversampler oversampler, scOversampler;
    std::vector<float> dryAlignL, dryAlignR;
    int dryAlignMask = 0;
    int dryAlignWrite = 0;
    int lastOsOrder = 0;
    bool lastMinPhaseOs = false;

    // Closed-loop BS.1770 LUFS loudness matcher (runs at base 1x rate)
    Biquad kwInShelfL, kwInShelfR, kwInHpL, kwInHpR;
    Biquad kwOutShelfL, kwOutShelfR, kwOutHpL, kwOutHpR;
    double lufsInPower = 1.0e-6;
    double lufsCompPower = 1.0e-6;
    bool lufsSeeded = false;
    float recentCompPeak = 0.1f;
    float lufsTrimDb = 0.0f;
};
} // namespace justcomp
