#pragma once

#include <juce_dsp/juce_dsp.h>

#include "Oversampler.h"

#include <array>
#include <cstddef>
#include <vector>

namespace justcomp
{
/** Seven distinct analog/digital compression character topologies. */
enum class CompStyle : int
{
    Clean = 0, // Transparent modern mastering/bus with subtle upward micro-detail
    Vca = 1,   // Punchy console VCA (firm threshold snap, LF-weighted odd-order transformer warmth)
    Opto =
        2, // Tube-optical T4B leveler (3-stage LDR memory release, HF photocell weight, silky wide knee, 2nd-order tube warmth)
    Fet = 3,       // Aggressive 1176-style FET (ultra-fast peak grab, high-over ratio bite, asymmetric harmonic grit)
    Mastering = 4, // Bit-pure mastering dynamics (dual peak/RMS crest-controlled release, 120 Hz side HPF in L/R)
    Punch = 5,     // Console/bus punch (S-curve transient attack onset + crisp odd-order warmth)
    VariMu = 6     // Variable-mu tube (ratio rises with level, very wide knee, slow bloom, 2nd-order tube warmth)
};

constexpr int kNumStyles = 7;

inline const char* styleName (CompStyle s)
{
    switch (s)
    {
    case CompStyle::Clean:
        return "Clean";
    case CompStyle::Vca:
        return "VCA";
    case CompStyle::Opto:
        return "Opto";
    case CompStyle::Fet:
        return "FET";
    case CompStyle::Mastering:
        return "Mastering";
    case CompStyle::Punch:
        return "Punch";
    case CompStyle::VariMu:
        return "Vari-Mu";
    }
    return "VCA";
}

/** Dynamics direction: what happens to the signal relative to the threshold. */
enum class CompMode : int
{
    Compress = 0, // downward compression above threshold
    Expand = 1,   // downward expansion / gating below threshold
    Upward = 2,   // upward compression: lifts quiet material below threshold
    Inflate = 3,  // upward expansion: pushes peaks above threshold further up (punch)
    Shape = 4     // two-sided: compresses above and lifts below threshold (dense, "squash both ways")
};

inline const char* modeName (CompMode m)
{
    switch (m)
    {
    case CompMode::Compress:
        return "Compress";
    case CompMode::Expand:
        return "Expand";
    case CompMode::Upward:
        return "Upward";
    case CompMode::Inflate:
        return "Inflate";
    case CompMode::Shape:
        return "Shape";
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
    case StereoMode::LR:
        return "L/R";
    case StereoMode::MS:
        return "M/S";
    case StereoMode::MidOnly:
        return "MID ONLY";
    case StereoMode::SideOnly:
        return "SIDE ONLY";
    }
    return "L/R";
}

/** Flavor of the Drive (character) saturation stage. */
enum class Character : int
{
    Tube = 0,       // asymmetric triode: mostly 2nd harmonic
    Diode = 1,      // hard asymmetric diode clip: rich even + odd
    Tape = 2,       // symmetric soft tanh: smooth odd harmonics
    Transformer = 3 // saturates the lows only (core saturation), highs stay clean
};

constexpr int kNumCharacters = 4;

/** What the plug-in outputs: normal result, the removed/added difference, or the filtered detector signal. */
enum class ListenMode : int
{
    Output = 0,
    Delta = 1,
    Sidechain = 2
};

struct CompParams
{
    float thresholdDb = -18.0f; // [-60, 0] dB
    float ratio = 4.0f;         // [1, 100] : 1 (>= 99.5 = infinity:1 brickwall)
    float attackMs = 10.0f;     // [0.01, 250] ms
    float releaseMs = 120.0f;   // [5, 2500] ms
    float kneeDb = 6.0f;        // [0, 60] dB
    float scHpfHz = 60.0f;      // [20, 400] Hz (<= 20.5 Hz bypasses sidechain HPF)
    float inputGainDb = 0.0f;   // [-24, 24] dB pre-compressor input trim
    float makeupDb = 0.0f;      // [-12, 24] dB manual makeup / trim
    float outputGainDb = 0.0f;  // [-24, 24] dB post-mix output trim
    float mix = 1.0f;           // [0, 1] dry/wet

    // v0.2 Pro DSP capabilities
    CompStyle style = CompStyle::Vca;
    float lookaheadMs = 0.0f;    // [-20, 20] ms (>0 = PDC main delay, <0 = sidechain delay)
    float stereoLink = 1.0f;     // [0, 1] 0 = dual-mono, 1 = 100% stereo linked
    int oversamplingOrder = 0;   // 0 = 1x, 1 = 2x, 2 = 4x, 3 = 8x, 4 = 16x linear-phase halfband
    bool softClip = false;       // anti-aliased tanh output ceiling clipper
    float clipCeilingDb = -0.1f; // [-12, 0] dBFS adjustable soft-clipper ceiling
    bool autoLufsMatch = false;  // closed-loop real-time BS.1770 LUFS loudness matcher
    bool extSidechain = false;   // route external sidechain bus into detector
    bool midiSidechain = false;  // route MIDI note trigger buffer into detector
    bool bypass = false;

    // v0.3 detector & monitoring
    CompMode mode = CompMode::Compress;
    float holdMs = 0.0f;       // [0, 500] ms hold before release starts
    float rangeDb = 48.0f;     // [0, 48] dB max gain change (48 = unlimited cut; boosts are always capped at 24 dB)
    float rmsMix = 0.0f;       // [0, 1] blend of a long RMS detector into the style's own detector
    float rmsLengthMs = 30.0f; // [1, 300] ms RMS window for rmsMix
    float scGainDb = 0.0f;     // [-24, 24] dB detector input gain (after the sidechain EQ)
    float floorDb = -72.0f;    // [-96, -30] dBFS: Upward/Shape lift fades out below floor+12 dB so hiss is never lifted
    float scLpfHz = 20000.0f;  // [1000, 20000] Hz (>= 19.5 kHz bypasses sidechain LPF)
    float scBellHz = 3000.0f;  // [100, 12000] Hz sidechain bell centre
    float scBellDb = 0.0f;     // [-18, 18] dB sidechain bell gain (0 = off)
    float scBellQ = 1.2f;      // [0.3, 8] bell bandwidth
    int scHpfSlope = 0;        // 0 = 12, 1 = 24, 2 = 48 dB/oct (Butterworth cascade)
    int scLpfSlope = 0;        // 0 = 12, 1 = 24, 2 = 48 dB/oct
    float scBell2Hz = 1000.0f; // [40, 16000] Hz second bell
    float scBell2Db = 0.0f;    // [-18, 18] dB (0 = off)
    float scBell2Q = 1.2f;     // [0.3, 8]
    float scShelfHz = 8000.0f; // [1000, 16000] Hz high shelf corner
    float scShelfDb = 0.0f;    // [-18, 18] dB (0 = off)
    bool midSide = false;      // legacy convenience flag; synced with stereoMode when set
    StereoMode stereoMode = StereoMode::LR;
    ListenMode listen = ListenMode::Output;

    // Pro flagship capabilities: program-dependent Auto-Release, Feedback detector, Spectral taming/ducking, Min-Phase OS
    bool autoRelease = false; // dual peak/RMS program-dependent release across all styles
    bool feedback = false;    // route compressed output back into detector (classic hardware topology)
    float spectral = 0.0f;    // [0, 1] 16-band complementary zero-latency dynamic taming / spectral ducking
    bool minPhaseOs = false;  // true = 0-latency minimum-phase polyphase IIR oversampling, false = linear-phase FIR

    // Character drive stage
    float driveDb = 0.0f; // [0, 24] dB drive into the saturator (0 = off); small signals stay at unity gain
    Character character = Character::Tube;
    bool drivePre = false; // true = before the compressor's gain stage, false = after makeup (before the clipper)
    bool truePeakCeiling =
        false; // with Soft Clip: 4x true-peak limiter holds inter-sample peaks at the ceiling (+22 samples latency)

    // Spectral engine controls
    float specLowHz = 20.0f;      // [20, 2000] Hz: bands below are left alone
    float specHighHz = 20000.0f;  // [1000, 20000] Hz: bands above are left alone
    float specTiltDb = 0.0f;      // [-3, 3] dB/oct detector tilt (+ = treat the highs harder)
    float specSelectivity = 0.5f; // [0, 1] 0 = broad, gentle; 1 = only narrow resonances, narrow cuts

    // Mastering style / Auto-Release ballistics (0 = derived from Release)
    float peakReleaseMs = 0.0f; // [0, 1000] ms fast (transient) release stage
    float rmsReleaseMs = 0.0f;  // [0, 5000] ms slow (sustained) release stage
    float crestDb = 7.2f;       // [2, 20] dB: crest factor above which the fast stage takes over
};

struct BlockMeters
{
    float inputPeakDb = -100.0f;
    float outputPeakDb = -100.0f;
    float detectorDb = -100.0f;
    float gainReductionDb = 0.0f; // dB of attenuation (> 0), or upward boost (< 0) in Upward mode
    float autoLufsTrimDb = 0.0f;  // active closed-loop LUFS makeup offset
    float inputPeakDbL = -100.0f;
    float inputPeakDbR = -100.0f;
    float outputPeakDbL = -100.0f;
    float outputPeakDbR = -100.0f;
    float gainReductionDbL = 0.0f;
    float gainReductionDbR = 0.0f;
    float outputTruePeakDb = -100.0f;
    float outputLufs = -70.0f;
};

/** Studio-grade stereo/multi-channel compressor supporting:
    - 7 character topologies (Clean, VCA, Opto 3-stage LDR, FET, Mastering, Punch, Vari-Mu)
    - Compress / Expand / Upward / Inflate / Shape modes with Hold, Range and Floor
    - 64-bit SVF sidechain EQ (HPF/LPF/2xBell/Shelf), L/R or Mid/Side detection, Delta & Sidechain listen
    - True PDC lookahead (0..20 ms) and negative lookahead (-20..0 ms sidechain delay)
    - 1x..16x linear-phase or 0-latency minimum-phase oversampling + adjustable ADAA soft clipper
    - 16-band zero-latency complementary spectral taming & external-sidechain spectral ducking
    - Continuous Stereo Link, External Sidechain, MIDI trigger, Surround up to 7.1.2 (10 ch)
    - Closed-loop BS.1770-4 LUFS loudness matcher & 4x BS.1770-4 True Peak metering */
class Compressor
{
public:
    static constexpr int kMaxScSections = 11;         // 4 (HPF 48 dB/oct) + 4 (LPF) + bell + bell 2 + shelf
    static constexpr double kMaxLookaheadSec = 0.022; // 22 ms buffer ceiling (20 ms max lookahead)
    static constexpr int kSpectralBands = 16;
    static constexpr int kMaxSurroundCh = 10;    // up to 7.1.2 Atmos
    static constexpr int kTpLimiterLatency = 22; // true-peak ceiling lookahead (samples)

    void prepare (double sampleRate, int maxChannels = 2);
    void reset();

    void setParams (const CompParams& params, bool snap = false);
    const CompParams& targetParams() const { return target; }

    /** Total integer sample latency (positive lookahead + linear-phase oversampling + true-peak ceiling) for DAW PDC. */
    int latencySamples() const;

    /** The latency `latencySamples()` will report for `p` at `sampleRate`, without preparing a compressor. */
    static int latencyFor (const CompParams& p, double sampleRate);

    /** Current dynamic cut (dB, >= 0) of each spectral band, max over channels. Audio thread only. */
    std::array<float, 16> spectralCutsDb() const;

    /** Spectral band centre frequencies (Hz), for drawing. */
    static const std::array<double, 16>& spectralBandCentres();

    /** Process stereo audio in-place, optionally triggered by an external sidechain or MIDI trigger buffer. */
    BlockMeters process (float* left, float* right, std::size_t numSamples, const float* extScLeft = nullptr,
                         const float* extScRight = nullptr);

    /** Process multi-channel audio (mono..7.1.2 surround) in-place. `lfeChannel` (or -1) is excluded from
        the linked detector and the loudness meter, and compressed by its own detector only. */
    BlockMeters processMulti (float* const* channels, int numChannels, std::size_t numSamples,
                              const float* const* extScChannels = nullptr, int numExtScChannels = 0,
                              int lfeChannel = -1);

    /** Static soft-knee + style transfer curve: returns positive attenuation in dB (>= 0). */
    static float computeGainReductionDb (float inputDb, float thresholdDb, float ratio, float kneeDb,
                                         CompStyle style = CompStyle::Clean);

    /** Mode-aware static curve incl. range: positive = attenuation dB, negative = boost dB. */
    static float computeGainChangeDb (float inputDb, const CompParams& p);

    /** Magnitude response (dB) of the sidechain HPF + LPF + bell chain at `freqHz`, for drawing the EQ curve. */
    static float sidechainResponseDb (const CompParams& p, double freqHz, double sampleRate);

    struct SidechainCurve
    {
        struct Section
        {
            double g = 0.1, k = 1.4142135623730951;
            double m0 = 1.0, m1 = 0.0, m2 = 0.0;
        };
        std::array<Section, kMaxScSections> sections{};
        int count = 0;
        double sampleRate = 48000.0;
        float responseDb (double freqHz) const noexcept;
    };
    static SidechainCurve buildSidechainCurve (const CompParams& p, double sampleRate);

    /** Analytical initial makeup estimate used right when Smart Learn completes. */
    static float estimateAutoMakeupDb (float thresholdDb, float ratio, float kneeDb, float refLevelDb = -14.0f);

    /** Soft-knee tanh output ceiling clipper (engages smoothly toward `ceilingDb` dBFS). */
    static float softClipSample (float x, float ceilingDb = -0.1f);

private:
    struct Biquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;
        void reset() { z1 = z2 = 0.0; }
        float process (float x)
        {
            const double dx = (double) x;
            const double y = b0 * dx + z1;
            z1 = b1 * dx - a1 * y + z2;
            z2 = b2 * dx - a2 * y;
            if (std::fabs (z1) < 1.0e-25) z1 = 0.0;
            if (std::fabs (z2) < 1.0e-25) z2 = 0.0;
            return (float) y;
        }
    };

    struct SvfCoeffs
    {
        double g = 0.1, k = 1.4142135623730951;
        double a1 = 1.0, a2 = 0.0, a3 = 0.0;
        double m0 = 1.0, m1 = 0.0, m2 = 0.0;
    };

    struct DoubleSvf
    {
        SvfCoeffs c{};
        double ic1eq = 0.0, ic2eq = 0.0;
        void reset() { ic1eq = ic2eq = 0.0; }
        double process (double v0) noexcept
        {
            const double v3 = v0 - ic2eq;
            const double v1 = c.a1 * ic1eq + c.a2 * v3;
            const double v2 = ic2eq + c.a2 * ic1eq + c.a3 * v3;
            ic1eq = 2.0 * v1 - ic1eq;
            ic2eq = 2.0 * v2 - ic2eq;
            return c.m0 * v0 + c.m1 * v1 + c.m2 * v2;
        }
    };

    /** 4x ITU-R BS.1770-4 polyphase FIR true-peak detector (48 taps = 4 phases x 12 taps). */
    struct TruePeakChannel
    {
        std::array<float, 24> hist{};
        int pos = 0;
        void reset()
        {
            hist.fill (0.0f);
            pos = 0;
        }
        float processSample (float x) noexcept;
    };

    /** Per-channel state of the analog component models (gain cell, tube stage, output transformer). */
    struct AnalogState
    {
        float cellPrev = 0.0f;                   // gain-cell ADAA memory
        float tubePrevW = 0.0f, tubeBias = 0.0f; // tube grid voltage (ADAA) and grid-leak bias sag
        float phi = 0.0f, play = 0.0f;           // transformer core flux and hysteresis (play operator)
        float dcX = 0.0f, dcY = 0.0f;            // coupling-capacitor DC block
    };

    struct ChannelEnvelope
    {
        float peakHold = 0.0f;
        float rmsSq = 0.0f;
        float longRmsSq = 0.0f; // user RMS window (rmsLengthMs)
        float fastGrDb = 0.0f;
        float slowGrDb = 0.0f;
        float optoTailGrDb = 0.0f;  // 3rd long LDR release stage (~2.5 s)
        float optoMemory = 0.0f;    // charges under sustained compression in Opto mode
        float optoDetLp = 0.0f;     // Opto photocell HF emphasis 1-pole state
        float punchOnset = 0.0f;    // Punch S-curve transient onset hold-off state
        float autoRelCharge = 0.0f; // program-dependent / Mastering crest release inertia
        float fbPrevOut = 0.0f;     // z^-1 compressed sample for true feedback topology
        AnalogState colour{};       // style colour chain
        AnalogState driveAn{};      // Drive stage Tube / Transformer models
        float clipPrevX = 0.0f;     // ADAA state for output soft clipper
        float drivePrevU = 0.0f;    // ADAA state for the drive stage (pre-scaled domain)
        int holdLeft = 0; // samples left before release may start

        void reset() { *this = {}; }
    };

    struct SpectralChannel
    {
        std::array<double, kSpectralBands> detIc1{};
        std::array<double, kSpectralBands> detIc2{};
        std::array<DoubleSvf, kSpectralBands> eqSvf{};
        std::array<float, kSpectralBands> envSq{};
        std::array<float, kSpectralBands> gainLin{};

        void reset (const std::array<SvfCoeffs, kSpectralBands>& unityEq)
        {
            detIc1.fill (0.0);
            detIc2.fill (0.0);
            for (std::size_t b = 0; b < (std::size_t) kSpectralBands; ++b)
            {
                eqSvf[b].c = unityEq[b];
                eqSvf[b].reset();
            }
            envSq.fill (0.0f);
            gainLin.fill (1.0f);
        }
    };

    /** Linked true-peak ceiling limiter. Its 4x inter-sample peak detector is a 16-tap-per-phase Kaiser sinc
        (under-reads <= 0.3 dB up to 20 kHz; the BS.1770 meter filter misses up to 1.1 dB at fs/4), plus a 0.2 dB margin.
        16-sample detector support + 8-sample gain smoothing = 22 samples lookahead. */
    struct TruePeakLimiter
    {
        static constexpr int kTaps = 16, kSmooth = 8, kWindow = kSmooth + kTaps - 1, kRing = 32;
        std::array<std::array<float, 2 * kTaps>, kMaxSurroundCh> hist{};
        int histPos = 0;
        std::array<std::array<float, kRing>, kMaxSurroundCh> delay{};
        std::array<float, kRing> req{};
        std::array<float, kSmooth> held{};
        float relState = 1.0f;
        int pos = 0, heldPos = 0;
        void reset();
        /** Pushes one frame, returns the frame from `kTpLimiterLatency` samples ago limited to `ceilLin`. */
        void process (float* frame, int numCh, float ceilLin, float relCoeff, float amount) noexcept;
    };

    struct SurroundChannel
    {
        ChannelEnvelope env{};
        std::array<DoubleSvf, kMaxScSections> scSec{};
        TruePeakChannel tp{};
        Biquad kwFinalShelf{}, kwFinalHp{};
        Biquad kwInShelf{}, kwInHp{}, kwOutShelf{}, kwOutHp{};
        SpectralChannel spec{};
        float specGrCache = 0.0f;
        std::array<DoubleSvf, kMaxScSections> specScSec{};
        void resetState (const std::array<SvfCoeffs, kSpectralBands>& unityEq)
        {
            env.reset();
            spec.reset (unityEq);
            specGrCache = 0.0f;
            for (auto& s : specScSec)
                s.reset();
            for (auto& s : scSec)
                s.reset();
            tp.reset();
            kwFinalShelf.reset();
            kwFinalHp.reset();
            kwInShelf.reset();
            kwInHp.reset();
            kwOutShelf.reset();
            kwOutHp.reset();
        }
    };

    void updateBallistics (double rate, CompStyle style);
    void smoothSampleParams (float c, float oneMinusC, float targetActive) noexcept;
    void stepLufsServo (double pIn, double pCp, float compPeak, bool useExt, double lufsAlpha, float peakDecay,
                        float trimSmooth, double& inPow, double& compPow, bool& seeded, float& recentPeak) noexcept;
    void updateSidechainFilters (double effectiveSr);
    static int designSidechain (const CompParams& p, double rate, std::array<SvfCoeffs, kMaxScSections>& out);
    void setupLufsFilters (double baseSr);
    void processSingleSampleAtRate (float dryL, float dryR, float scInL, float scInR, double rate, float makeupLin,
                                    bool applyPostDrive, float& rawCompL, float& rawCompR, float& wetL, float& wetR,
                                    float& detDbOut, float& grDbOutL, float& grDbOutR, float& scOutL, float& scOutR,
                                    bool extDuckSpectralActive);
    float processSpectralStereo (float& xL, float& xR, float scL, float scR, bool extSpectralDuck, bool updateTargets,
                                 float& grL, float& grR) noexcept;
    void spectralDetect (SpectralChannel& sp, double detIn, bool extSpectralDuck) noexcept;
    float spectralUpdateTargets (SpectralChannel& sp, bool extSpectralDuck) noexcept;
    static float spectralApply (SpectralChannel& sp, float x) noexcept;
    void updateSpectralWeights();
    float driveStage (float x, ChannelEnvelope& e, bool useAdaa) noexcept;
    static float gainCell (float x, float cellAmount, float c2, float c3, AnalogState& st, bool useAdaa) noexcept;
    float tubeStage (float x, AnalogState& st, float kT, float kPos, float kNeg, float sag,
                     bool useAdaa) const noexcept;
    float transformer (float x, AnalogState& st, float core, float hyst) const noexcept;
    float dcBlock (float x, AnalogState& st) const noexcept;
    static float fetAttenuator (float x, float gain) noexcept;
    float computeDynamicGrSample (int ch, ChannelEnvelope& e, float detDb, float rmsLin, const CompParams& curve,
                                  int holdSamples, bool fbActive, float fbSlopeScale) noexcept;
    float saturateStyle (float x, float preGainX, int ch, ChannelEnvelope& e, CompStyle style, float grDb,
                         bool useAdaa) noexcept;
    float softClipAdaa (float x, ChannelEnvelope& e, float ceilingDb) noexcept;

    double sr = 48000.0;
    float paramSmoothCoeff = 0.99f;

    CompParams target{};
    float sThresholdDb = -18.0f;
    float sRatio = 4.0f;
    float sAttackMs = 10.0f;
    float sReleaseMs = 120.0f;
    float sKneeDb = 6.0f;
    float sInputGainDb = 0.0f;
    float sMakeupDb = 0.0f;
    float sOutputGainDb = 0.0f;
    float sClipCeilingDb = -0.1f;
    float sMix = 1.0f;
    float sStereoLink = 1.0f;
    float sSpectral = 0.0f;
    float sBypassMix = 1.0f;
    float sDriveDb = 0.0f;
    float driveK = 0.0f;        // per-sample drive scale (0 = stage off)
    bool midiKeyActive = false; // MIDI trigger is keying the detector this block (skips the SC EQ)

    float cachedAttackMs = -1.0f, cachedReleaseMs = -1.0f;
    double cachedBallisticsRate = -1.0;
    CompStyle cachedStyle = CompStyle::Vca;
    float attackCoeff = 0.99f, releaseCoeff = 0.999f, slowAttackCoeff = 0.999f, slowReleaseCoeff = 0.9997f;
    float tailReleaseCoeff = 0.99999f;
    float mastFastRelCoeff = 0.995f, mastSlowRelCoeff = 0.9998f;
    float autoFastRelCoeff = 0.995f, autoSlowRelCoeff = 0.9998f;
    float detReleaseAlpha = 0.99f, rmsAlpha = 0.99f, longRmsAlpha = 0.999f;
    float specEnvAlpha = 0.99f, specAttC4 = 0.95f, specRelC4 = 0.995f;
    float dcBlockAlpha = 0.9993f, optoChargeUp = 0.0004f, optoChargeDown = -0.00015f;
    float optoDetAlpha = 0.85f, punchOnsetInc = 0.015f, punchOnsetDecay = 0.999f;
    float mastSideHpAlpha = 0.985f, mastSideHpState = 0.0f;
    float autoChargeUp = 0.00032f, autoChargeFast = 0.00139f, autoChargeIdle = 0.99994f;
    float cachedRmsLengthMs = -1.0f;
    float cachedPeakRelMs = -1.0f, cachedRmsRelMs = -1.0f;
    float crestThresholdLin = 2.29f;
    float tpRelCoeff = 0.9995f;
    float xfLeak = 0.9996f, xfInt = 0.005f, tubeRel = 0.9999f, tubeCharge = 0.04f; // analog model rate coefficients
    std::array<float, kSpectralBands> specDetWeight{}, specCutWeight{};
    float specPokeOffsetDb = 2.5f, specEqKScale = 1.0f;
    CompParams specWeightsFor{};
    bool specWeightsValid = false;
    std::array<double, kSpectralBands> specBaseG{};
    std::array<SvfCoeffs, kSpectralBands> specDetCoeffs{};
    std::array<SvfCoeffs, kSpectralBands> specUnityEqCoeffs{};
    int specControlCounter = 0;
    std::array<float, 2> cachedSpecGr{ 0.0f, 0.0f };

    // Sidechain EQ: 64-bit Cytomic TPT SVF sections (HPF, LPF, 2 bells, high shelf); specScSec* is the same EQ at the
    // base rate for the external spectral-ducking detector.
    std::array<DoubleSvf, kMaxScSections> scSecL, scSecR, specScSecL, specScSecR;
    std::array<SvfCoeffs, kMaxScSections> specScCoeffs{};
    int specScSections = 0;
    double specScRate = -1.0;
    int scSections = 0;
    CompParams scDesigned{}; // sidechain fields the current sections were designed for
    double lastScRate = -1.0;
    bool scEqNeedsUpdate (double rate) const;

    ChannelEnvelope env[2];
    SpectralChannel specCh[2];
    TruePeakChannel tp[2];
    TruePeakLimiter tpLimiter;

    // Lookahead circular delay lines (main audio delay for >0 ms, sidechain delay for <0 ms)
    std::vector<float> lookDelayL, lookDelayR;
    std::vector<float> scLookDelayL, scLookDelayR;
    int lookDelayMask = 0;
    int lookWritePos = 0;
    int activeLookaheadSamplesBase = 0;
    int activeNegLookaheadSamplesBase = 0;

    // 1x..16x oversampler (main audio path + dry phase/delay alignment); scOversampler upsamples external sidechain
    StereoOversampler oversampler, scOversampler, dryAlignOs;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> dryAlign, surroundDryAlign;
    int lastOsOrder = 0;
    bool lastMinPhaseOs = false;
    Character lastCharacter = Character::Tube;
    CompStyle lastStyle = CompStyle::Vca;
    bool prevLookActive = false, prevScLookActive = false, prevDryDelayActive = false;
    bool prevTpActive = false, prevExtScOsActive = false, prevDryOsActive = false;
    bool prevSpectralActive = false, prevSurSpectralActive = false;
    StereoMode prevSpecStereoMode = StereoMode::LR;
    bool prevSurLookActive = false, prevSurScLookActive = false, prevSurDryDelayActive = false;
    bool prevSurExtScOsActive = false, prevSurDryOsActive = false;
    bool lastUsedSurround = false;

    // Closed-loop BS.1770 LUFS loudness matcher & real post-output short-term LUFS meter (runs at base 1x rate)
    Biquad kwInShelfL, kwInShelfR, kwInHpL, kwInHpR;
    Biquad kwOutShelfL, kwOutShelfR, kwOutHpL, kwOutHpR;
    Biquad kwFinalShelfL, kwFinalShelfR, kwFinalHpL, kwFinalHpR;
    double lufsInPower = 1.0e-6;
    double lufsCompPower = 1.0e-6;
    double outLufsPower = 1.0e-10;
    bool lufsSeeded = false;
    float recentCompPeak = 0.1f;
    float lufsTrimDb = 0.0f;

    // Surround channels (used when numChannels > 2 in processMulti; allocated only if prepare(..., maxChannels > 2))
    std::vector<SurroundChannel> surround;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> surroundLookDelay, surroundScLookDelay;
    std::vector<StereoOversampler> surOs, surScOs, surDryOs; // one stereo oversampler per channel pair
    double surLufsInPower = 1.0e-6, surLufsCompPower = 1.0e-6;
    bool surLufsSeeded = false;
    float surRecentCompPeak = 0.1f;
    double surScRate = -1.0;
    double surOutLufsPower = 1.0e-10;
};
} // namespace justcomp
