#include "Compressor.h"
#include "Analyzer.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace justcomp
{
namespace
{
constexpr float minFloorLin = 1.0e-6f;

inline float linToDb (float lin)
{
    return 20.0f * std::log10 (std::max (lin, minFloorLin));
}

inline float dbToLin (float db)
{
    return std::pow (10.0f, db * 0.05f);
}

inline float clampf (float v, float lo, float hi)
{
    return std::max (lo, std::min (hi, v));
}

int nextPow2 (int v)
{
    int p = 64;
    while (p < v) p <<= 1;
    return p;
}
} // namespace

void Compressor::prepare (double sampleRate)
{
    sr = std::max (8000.0, sampleRate);
    paramSmoothCoeff = std::exp (-1.0f / (float) (0.020 * sr));

    // Pre-allocate power-of-two circular buffers for max lookahead at max oversampling (zero RT allocs).
    const int maxLookSamples = nextPow2 ((int) std::ceil (kMaxLookaheadSec * sr * StereoOversampler::kMaxFactor) + 64);
    lookDelayL.assign ((std::size_t) maxLookSamples, 0.0f);
    lookDelayR.assign ((std::size_t) maxLookSamples, 0.0f);
    lookDelayMask = maxLookSamples - 1;

    const int maxDryAlign = nextPow2 ((int) std::ceil (kMaxLookaheadSec * sr)
                                      + StereoOversampler::latencySamples (StereoOversampler::kMaxOrder) + 1);
    dryAlignL.assign ((std::size_t) maxDryAlign, 0.0f);
    dryAlignR.assign ((std::size_t) maxDryAlign, 0.0f);
    dryAlignMask = maxDryAlign - 1;

    setupLufsFilters (sr);

    cachedAttackMs = -1.0f;
    cachedReleaseMs = -1.0f;
    cachedBallisticsRate = -1.0;
    lastScRate = -1.0;
    reset();
}

void Compressor::setupLufsFilters (double baseSr)
{
    const auto kw = kWeightingCoefficients (baseSr);
    auto setBq = [] (Biquad& b, const std::array<double, 5>& c) {
        b.b0 = (float) c[0]; b.b1 = (float) c[1]; b.b2 = (float) c[2];
        b.a1 = (float) c[3]; b.a2 = (float) c[4];
        b.reset();
    };
    setBq (kwInShelfL, kw[0]);  setBq (kwInShelfR, kw[0]);
    setBq (kwInHpL, kw[1]);     setBq (kwInHpR, kw[1]);
    setBq (kwOutShelfL, kw[0]); setBq (kwOutShelfR, kw[0]);
    setBq (kwOutHpL, kw[1]);    setBq (kwOutHpR, kw[1]);
}

void Compressor::reset()
{
    for (auto& b : scSecL) b.reset();
    for (auto& b : scSecR) b.reset();
    env[0].reset();
    env[1].reset();
    oversampler.reset();
    scOversampler.reset();
    std::fill (lookDelayL.begin(), lookDelayL.end(), 0.0f);
    std::fill (lookDelayR.begin(), lookDelayR.end(), 0.0f);
    std::fill (dryAlignL.begin(), dryAlignL.end(), 0.0f);
    std::fill (dryAlignR.begin(), dryAlignR.end(), 0.0f);
    lookWritePos = 0;
    dryAlignWrite = 0;

    kwInShelfL.reset(); kwInShelfR.reset(); kwInHpL.reset(); kwInHpR.reset();
    kwOutShelfL.reset(); kwOutShelfR.reset(); kwOutHpL.reset(); kwOutHpR.reset();
    lufsInPower = 1.0e-6;
    lufsCompPower = 1.0e-6;
    lufsSeeded = false;
    recentCompPeak = 0.1f;
    lufsTrimDb = 0.0f;

    sThresholdDb = target.thresholdDb;
    sRatio = target.ratio;
    sAttackMs = target.attackMs;
    sReleaseMs = target.releaseMs;
    sKneeDb = target.kneeDb;
    sInputGainDb = target.inputGainDb;
    sMakeupDb = target.makeupDb;
    sOutputGainDb = target.outputGainDb;
    sMix = target.mix;
    sStereoLink = target.stereoLink;
    sSpectral = target.spectral;
    sBypassMix = target.bypass ? 0.0f : 1.0f;
}

void Compressor::setParams (const CompParams& p, bool snap)
{
    target.thresholdDb       = clampf (p.thresholdDb, -48.0f, 0.0f);
    target.ratio             = clampf (p.ratio, 1.0f, 20.0f);
    target.attackMs          = clampf (p.attackMs, 0.1f, 100.0f);
    target.releaseMs         = clampf (p.releaseMs, 10.0f, 1000.0f);
    target.kneeDb            = clampf (p.kneeDb, 0.0f, 18.0f);
    target.scHpfHz           = clampf (p.scHpfHz, 20.0f, 400.0f);
    target.inputGainDb       = clampf (p.inputGainDb, -24.0f, 24.0f);
    target.makeupDb          = clampf (p.makeupDb, -12.0f, 24.0f);
    target.outputGainDb      = clampf (p.outputGainDb, -24.0f, 24.0f);
    target.mix               = clampf (p.mix, 0.0f, 1.0f);
    target.style             = p.style;
    target.lookaheadMs       = clampf (p.lookaheadMs, 0.0f, 20.0f);
    target.stereoLink        = clampf (p.stereoLink, 0.0f, 1.0f);
    target.oversamplingOrder = std::clamp (p.oversamplingOrder, 0, StereoOversampler::kMaxOrder);
    target.softClip          = p.softClip;
    target.autoLufsMatch     = p.autoLufsMatch;
    target.extSidechain      = p.extSidechain;
    target.bypass            = p.bypass;
    target.mode              = p.mode;
    target.holdMs            = clampf (p.holdMs, 0.0f, 500.0f);
    target.rangeDb           = clampf (p.rangeDb, 0.0f, 48.0f);
    target.floorDb           = clampf (p.floorDb, -96.0f, -30.0f);
    target.rmsMix            = clampf (p.rmsMix, 0.0f, 1.0f);
    target.rmsLengthMs       = clampf (p.rmsLengthMs, 1.0f, 300.0f);
    target.scGainDb          = clampf (p.scGainDb, -24.0f, 24.0f);
    target.scLpfHz           = clampf (p.scLpfHz, 1000.0f, 20000.0f);
    target.scBellHz          = clampf (p.scBellHz, 100.0f, 12000.0f);
    target.scBellDb          = clampf (p.scBellDb, -18.0f, 18.0f);
    target.scBellQ           = clampf (p.scBellQ, 0.3f, 8.0f);
    target.scHpfSlope        = std::clamp (p.scHpfSlope, 0, 2);
    target.scLpfSlope        = std::clamp (p.scLpfSlope, 0, 2);
    target.scBell2Hz         = clampf (p.scBell2Hz, 40.0f, 16000.0f);
    target.scBell2Db         = clampf (p.scBell2Db, -18.0f, 18.0f);
    target.scBell2Q          = clampf (p.scBell2Q, 0.3f, 8.0f);
    target.scShelfHz         = clampf (p.scShelfHz, 1000.0f, 16000.0f);
    target.scShelfDb         = clampf (p.scShelfDb, -18.0f, 18.0f);
    target.stereoMode        = (p.stereoMode == StereoMode::LR && p.midSide) ? StereoMode::MS : p.stereoMode;
    target.midSide           = (target.stereoMode != StereoMode::LR);
    target.listen            = p.listen;
    target.autoRelease       = p.autoRelease;
    target.feedback          = p.feedback;
    target.spectral          = clampf (p.spectral, 0.0f, 1.0f);
    target.minPhaseOs        = p.minPhaseOs;

    activeLookaheadSamplesBase = (int) std::round (target.lookaheadMs * 0.001 * sr);

    if (target.oversamplingOrder != lastOsOrder || target.minPhaseOs != lastMinPhaseOs)
    {
        lastOsOrder = target.oversamplingOrder;
        lastMinPhaseOs = target.minPhaseOs;
        oversampler.reset();
        scOversampler.reset();
    }

    if (snap)
    {
        sThresholdDb = target.thresholdDb;
        sRatio       = target.ratio;
        sAttackMs    = target.attackMs;
        sReleaseMs   = target.releaseMs;
        sKneeDb      = target.kneeDb;
        sInputGainDb = target.inputGainDb;
        sMakeupDb    = target.makeupDb;
        sOutputGainDb = target.outputGainDb;
        sMix         = target.mix;
        sStereoLink  = target.stereoLink;
        sSpectral    = target.spectral;
        sBypassMix   = target.bypass ? 0.0f : 1.0f;
    }
}

int Compressor::latencySamples() const
{
    return activeLookaheadSamplesBase + StereoOversampler::latencySamples (target.oversamplingOrder, target.minPhaseOs);
}

namespace
{
enum class ScFilter { HighPass, LowPass, Bell, HighShelf };

/** RBJ cookbook biquad, normalised by a0: { b0, b1, b2, a1, a2 }. */
std::array<double, 5> designScBiquad (ScFilter type, double hz, double q, double gainDb, double rate)
{
    const double fc = std::min (hz, 0.45 * rate);
    const double w0 = 2.0 * std::numbers::pi * fc / rate;
    const double cosw = std::cos (w0);
    const double alpha = std::sin (w0) / (2.0 * q);
    double b0, b1, b2, a0, a1, a2;
    if (type == ScFilter::HighPass)
    {
        b0 = (1.0 + cosw) * 0.5; b1 = -(1.0 + cosw); b2 = b0;
        a0 = 1.0 + alpha; a1 = -2.0 * cosw; a2 = 1.0 - alpha;
    }
    else if (type == ScFilter::LowPass)
    {
        b0 = (1.0 - cosw) * 0.5; b1 = 1.0 - cosw; b2 = b0;
        a0 = 1.0 + alpha; a1 = -2.0 * cosw; a2 = 1.0 - alpha;
    }
    else if (type == ScFilter::Bell)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        b0 = 1.0 + alpha * A; b1 = -2.0 * cosw; b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A; a1 = -2.0 * cosw; a2 = 1.0 - alpha / A;
    }
    else // high shelf
    {
        const double A = std::pow (10.0, gainDb / 40.0), sqA = 2.0 * std::sqrt (A) * alpha;
        b0 = A * ((A + 1.0) + (A - 1.0) * cosw + sqA);
        b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw);
        b2 = A * ((A + 1.0) + (A - 1.0) * cosw - sqA);
        a0 = (A + 1.0) - (A - 1.0) * cosw + sqA;
        a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosw);
        a2 = (A + 1.0) - (A - 1.0) * cosw - sqA;
    }
    return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
}

constexpr double kScPassQ = 0.70710678118654752; // Butterworth 2nd order

double biquadMagDb (const std::array<double, 5>& c, double hz, double rate)
{
    const double w = 2.0 * std::numbers::pi * hz / rate;
    const double cw = std::cos (w), sw = std::sin (w), c2 = std::cos (2.0 * w), s2 = std::sin (2.0 * w);
    const double nr = c[0] + c[1] * cw + c[2] * c2, ni = -(c[1] * sw + c[2] * s2);
    const double dr = 1.0 + c[3] * cw + c[4] * c2, di = -(c[3] * sw + c[4] * s2);
    return 10.0 * std::log10 (std::max (1.0e-30, (nr * nr + ni * ni) / (dr * dr + di * di)));
}

bool closeTo (float a, float b, float tol) { return std::fabs (a - b) <= tol; }
bool nearHz (float a, float b) { return std::fabs (a - b) <= 0.001f * std::max (a, b); }
} // namespace

int Compressor::designSidechain (const CompParams& p, double rate, std::array<std::array<double, 5>, kMaxScSections>& out)
{
    int n = 0;
    // Butterworth cascade of `order` (2, 4, 8): section k gets Q = 1 / (2 cos((2k - 1) pi / (2 order))).
    auto addPass = [&] (ScFilter type, float hz, int slope) {
        const int order = 2 << std::clamp (slope, 0, 2);
        for (int k = 1; k <= order / 2; ++k)
            out[(size_t) n++] = designScBiquad (type, hz, 1.0 / (2.0 * std::cos ((2 * k - 1) * std::numbers::pi / (2.0 * order))), 0.0, rate);
    };
    if (p.scHpfHz > 20.5f)
        addPass (ScFilter::HighPass, p.scHpfHz, p.scHpfSlope);
    if (p.scLpfHz < 19500.0f && p.scLpfHz < 0.45 * rate)
        addPass (ScFilter::LowPass, p.scLpfHz, p.scLpfSlope);
    if (std::fabs (p.scBellDb) > 0.05f)
        out[(size_t) n++] = designScBiquad (ScFilter::Bell, p.scBellHz, p.scBellQ, p.scBellDb, rate);
    if (std::fabs (p.scBell2Db) > 0.05f)
        out[(size_t) n++] = designScBiquad (ScFilter::Bell, p.scBell2Hz, p.scBell2Q, p.scBell2Db, rate);
    if (std::fabs (p.scShelfDb) > 0.05f)
        out[(size_t) n++] = designScBiquad (ScFilter::HighShelf, p.scShelfHz, kScPassQ, p.scShelfDb, rate);
    return n;
}

bool Compressor::scEqNeedsUpdate (double rate) const
{
    const auto& a = target;
    const auto& b = scDesigned;
    return std::fabs (rate - lastScRate) > 1.0
        || ! nearHz (a.scHpfHz, b.scHpfHz) || ! nearHz (a.scLpfHz, b.scLpfHz)
        || a.scHpfSlope != b.scHpfSlope || a.scLpfSlope != b.scLpfSlope
        || ! nearHz (a.scBellHz, b.scBellHz) || ! closeTo (a.scBellDb, b.scBellDb, 0.02f) || ! closeTo (a.scBellQ, b.scBellQ, 0.005f)
        || ! nearHz (a.scBell2Hz, b.scBell2Hz) || ! closeTo (a.scBell2Db, b.scBell2Db, 0.02f) || ! closeTo (a.scBell2Q, b.scBell2Q, 0.005f)
        || ! nearHz (a.scShelfHz, b.scShelfHz) || ! closeTo (a.scShelfDb, b.scShelfDb, 0.02f);
}

void Compressor::updateSidechainFilters (double effectiveSr)
{
    std::array<std::array<double, 5>, kMaxScSections> coeffs;
    const int n = designSidechain (target, effectiveSr, coeffs);

    // Section layout changed (a band switched on/off or a slope changed): old filter state no longer lines up.
    const bool layoutChanged = n != scSections || target.scHpfSlope != scDesigned.scHpfSlope || target.scLpfSlope != scDesigned.scLpfSlope
                            || (scDesigned.scHpfHz > 20.5f) != (target.scHpfHz > 20.5f)
                            || (std::fabs (scDesigned.scBellDb) > 0.05f) != (std::fabs (target.scBellDb) > 0.05f)
                            || (std::fabs (scDesigned.scBell2Db) > 0.05f) != (std::fabs (target.scBell2Db) > 0.05f);
    for (int i = 0; i < n; ++i)
        for (auto* b : { &scSecL[(size_t) i], &scSecR[(size_t) i] })
        {
            const auto& c = coeffs[(size_t) i];
            b->b0 = (float) c[0]; b->b1 = (float) c[1]; b->b2 = (float) c[2];
            b->a1 = (float) c[3]; b->a2 = (float) c[4];
            if (layoutChanged) b->reset();
        }
    scSections = n;
    scDesigned = target;
    lastScRate = effectiveSr;
}

float Compressor::sidechainResponseDb (const CompParams& p, double freqHz, double sampleRate)
{
    std::array<std::array<double, 5>, kMaxScSections> coeffs;
    const int n = designSidechain (p, sampleRate, coeffs);
    double db = 0.0;
    for (int i = 0; i < n; ++i)
        db += biquadMagDb (coeffs[(size_t) i], freqHz, sampleRate);
    return (float) db;
}

float Compressor::computeGainReductionDb (float inputDb, float thresholdDb, float ratio, float kneeDb, CompStyle style)
{
    if (ratio <= 1.0001f)
        return 0.0f;

    // Style knee shaping: Opto widens knee (+30%) for creamy optical onset; VCA/FET tighten knee.
    float effKnee = kneeDb;
    if (style == CompStyle::Opto)
        effKnee = std::min (22.0f, kneeDb * 1.30f + 1.5f);
    else if (style == CompStyle::Vca)
        effKnee = kneeDb * 0.80f;
    else if (style == CompStyle::Fet)
        effKnee = kneeDb * 0.55f;

    float slope = 1.0f - (1.0f / ratio);
    const float over = inputDb - thresholdDb;

    // FET feedback-like high-over limiting curve: gently approaches brickwall ceiling on hot peaks.
    if (style == CompStyle::Fet && over > 6.0f)
    {
        const float extra = std::min (0.18f, (over - 6.0f) * 0.012f) * (1.0f - slope);
        slope += extra;
    }

    if (effKnee <= 0.01f)
        return over > 0.0f ? slope * over : 0.0f;

    const float halfKnee = 0.5f * effKnee;
    if (over <= -halfKnee)
        return 0.0f;
    if (over >= halfKnee)
        return slope * over;

    const float x = over + halfKnee;
    return slope * (x * x) / (2.0f * effKnee);
}

float Compressor::computeGainChangeDb (float inputDb, const CompParams& p)
{
    // Soft-knee amount for a signed distance into the active region (dist > 0 = past the threshold).
    auto kneeAmount = [&p] (float dist, float slope) {
        const float halfKnee = 0.5f * p.kneeDb;
        if (p.kneeDb <= 0.01f) return dist > 0.0f ? slope * dist : 0.0f;
        if (dist >= halfKnee)  return slope * dist;
        if (dist > -halfKnee)  return slope * (dist + halfKnee) * (dist + halfKnee) / (2.0f * p.kneeDb);
        return 0.0f;
    };
    const float over = inputDb - p.thresholdDb;
    const float lift = 1.0f - 1.0f / std::max (1.0f, p.ratio); // same "strength" scale as compression
    // Noise-floor protection for anything that lifts quiet material: none at Floor, full from Floor + 12 dB.
    const float floorFade = clampf ((inputDb - p.floorDb) / 12.0f, 0.0f, 1.0f);

    float g = 0.0f;
    switch (p.mode)
    {
        case CompMode::Compress: g = computeGainReductionDb (inputDb, p.thresholdDb, p.ratio, p.kneeDb, p.style); break;
        case CompMode::Expand:   g = kneeAmount (-over, std::max (0.0f, p.ratio - 1.0f)); break;
        case CompMode::Upward:   g = -kneeAmount (-over, lift) * floorFade; break;
        case CompMode::Inflate:  g = -kneeAmount (over, lift); break; // upward expansion: peaks get pushed up
        case CompMode::Shape:    // pull everything toward the threshold: compress above, lift below
            g = computeGainReductionDb (inputDb, p.thresholdDb, p.ratio, p.kneeDb, p.style)
              - kneeAmount (-over, lift) * floorFade;
            break;
    }

    // Range caps the cut; boosts are always capped at 24 dB so silence/peaks can't run away.
    const float boostCap = std::min (p.rangeDb, 24.0f);
    const float cutCap = p.rangeDb >= 47.95f ? 1.0e9f : p.rangeDb;
    return clampf (g, -boostCap, cutCap);
}

float Compressor::estimateAutoMakeupDb (float thresholdDb, float ratio, float kneeDb, float refLevelDb)
{
    const float grAtRef = computeGainReductionDb (refLevelDb, thresholdDb, ratio, kneeDb, CompStyle::Clean);
    return clampf (grAtRef * 0.68f, 0.0f, 18.0f);
}

float Compressor::softClipSample (float x)
{
    // Linear up to +/- 0.78 (-2.15 dBFS), then smooth C1 tanh saturation asymptotically approaching +/- 0.989 (-0.1 dBFS).
    constexpr float knee = 0.78f;
    constexpr float ceilVal = 0.989f;
    constexpr float span = ceilVal - knee;
    const float ax = std::fabs (x);
    if (ax <= knee)
        return x;
    const float pushed = knee + span * std::tanh ((ax - knee) / span);
    return x >= 0.0f ? pushed : -pushed;
}

float Compressor::softClipAdaa (float x, int ch) noexcept
{
    // 1st-order Anti-Derivative Anti-Aliasing (ADAA) for softClipSample using exact overflow-safe antiderivative.
    auto antideriv = [] (double v) -> double {
        constexpr double knee = 0.78, span = 0.989 - 0.78, ln2 = 0.6931471805599453;
        const double av = std::fabs (v);
        if (av <= knee)
            return 0.5 * v * v;
        const double z = (av - knee) / span;
        const double logCosh = z + std::log1p (std::exp (-2.0 * z)) - ln2;
        return knee * av - 0.5 * knee * knee + span * span * logCosh;
    };
    auto& prev = env[ch].clipPrevX;
    const double dx = (double) x - (double) prev;
    const float y = std::fabs (dx) > 1.0e-5
                  ? (float) ((antideriv (x) - antideriv (prev)) / dx)
                  : softClipSample (0.5f * (x + prev));
    prev = x;
    return y;
}

float Compressor::saturateStyle (float x, int ch, CompStyle style, float grDb, bool useAdaa) noexcept
{
    auto& e = env[ch];
    grDb = std::fabs (grDb); // upward boost drives the character stage too
    if (style == CompStyle::Clean || grDb < 0.05f)
    {
        e.satPrevX = x;
        return x;
    }

    const float drive = std::min (1.0f, grDb * 0.08f);
    if (style == CompStyle::Opto)
    {
        // Tube-stage gentle asymmetrical 2nd-order warmth (+ 1st-order ADAA at 1x) + 5 Hz DC blocker
        const float k2 = 0.024f * drive;
        float y = 0.0f;
        if (useAdaa && std::fabs (x - e.satPrevX) > 1.0e-5f)
        {
            auto f2 = [k2] (double v) {
                const double c = std::clamp (v, -2.0, 2.0);
                return 0.5 * v * v + (k2 / 3.0) * c * c * c + (std::fabs (v) > 2.0 ? k2 * 4.0 * (std::fabs (v) - 2.0) : 0.0);
            };
            y = (float) ((f2 (x) - f2 (e.satPrevX)) / ((double) x - (double) e.satPrevX));
        }
        else
        {
            const float m = useAdaa ? 0.5f * (x + e.satPrevX) : x;
            const float cm = clampf (m, -2.0f, 2.0f);
            y = m + k2 * (cm * cm);
        }
        e.satPrevX = x;
        const float out = y - e.dcBlockX + dcBlockAlpha * e.dcBlockY;
        e.dcBlockX = y;
        e.dcBlockY = out;
        return out;
    }

    // VCA / FET odd-order saturation (+ 1st-order ADAA at 1x)
    const float k3 = (style == CompStyle::Vca ? 0.028f : 0.045f) * drive;
    float out = 0.0f;
    if (useAdaa && std::fabs (x - e.satPrevX) > 1.0e-5f)
    {
        auto f3 = [k3] (double v) {
            const double av = std::fabs (v);
            if (av <= 2.0)
                return 0.5 * v * v - 0.25 * k3 * v * v * v * v;
            return 0.5 * v * v - 4.0 * k3 - 8.0 * k3 * (av - 2.0);
        };
        out = (float) ((f3 (x) - f3 (e.satPrevX)) / ((double) x - (double) e.satPrevX));
    }
    else
    {
        const float m = useAdaa ? 0.5f * (x + e.satPrevX) : x;
        const float cm = clampf (m, -2.0f, 2.0f);
        out = m - k3 * (cm * cm * cm);
    }
    e.satPrevX = x;
    return out;
}

float Compressor::processSpectral (float x, int ch, float& extraGrDb) noexcept
{
    extraGrDb = 0.0f;
    if (sSpectral <= 0.001f)
        return x;

    auto& e = env[ch];
    // 4-band algebraically complementary zero-latency TPT crossover (180 Hz, 950 Hz, 4.2 kHz):
    // b0 + b1 + b2 + b3 == x identically when band gains are 1.0.
    const float v1 = specAlpha1 * (x - e.specLp1); const float lp1 = v1 + e.specLp1; e.specLp1 = lp1 + v1;
    const float v2 = specAlpha2 * (x - e.specLp2); const float lp2 = v2 + e.specLp2; e.specLp2 = lp2 + v2;
    const float v3 = specAlpha3 * (x - e.specLp3); const float lp3 = v3 + e.specLp3; e.specLp3 = lp3 + v3;

    const float bands[4] { lp1, lp2 - lp1, lp3 - lp2, x - lp3 };
    static constexpr float pinkWeightSq[4] { 1.0f, 2.0f, 4.5f, 9.0f }; // ~3 dB/oct pink balance

    float bandDb[4];
    for (int b = 0; b < 4; ++b)
    {
        e.specEnvSq[(std::size_t) b] = specEnvAlpha * e.specEnvSq[(std::size_t) b]
                                     + (1.0f - specEnvAlpha) * (2.0f * bands[b] * bands[b] * pinkWeightSq[b]);
        bandDb[b] = 10.0f * std::log10 (std::max (e.specEnvSq[(std::size_t) b], 1.0e-12f));
    }
    const float avgDb = 0.25f * (bandDb[0] + bandDb[1] + bandDb[2] + bandDb[3]);
    const float slope = 1.0f - 1.0f / std::max (1.25f, sRatio);
    const float capDb = std::min (12.0f, target.rangeDb);

    float sum = 0.0f;
    for (int b = 0; b < 4; ++b)
    {
        // Only tame bands poking above both the track's instantaneous spectral balance and threshold.
        const float pokeDb = std::max (0.0f, bandDb[b] - (avgDb + 2.5f));
        const float overThr = std::max (0.0f, bandDb[b] - (sThresholdDb - 6.0f));
        const float cutDb = clampf (std::min (pokeDb, overThr) * slope * sSpectral * 1.45f, 0.0f, capDb);
        extraGrDb = std::max (extraGrDb, cutDb);
        const float tgtLin = dbToLin (-cutDb);
        const float coeff = tgtLin < e.specGainLin[(std::size_t) b] ? attackCoeff : releaseCoeff;
        e.specGainLin[(std::size_t) b] = coeff * e.specGainLin[(std::size_t) b] + (1.0f - coeff) * tgtLin;
        sum += e.specGainLin[(std::size_t) b] * bands[b];
    }
    return sum;
}

void Compressor::processSingleSampleAtRate (float dryL, float dryR, float scInL, float scInR,
                                            double rate, float& wetL, float& wetR,
                                            float& detDbOut, float& grDbOut, float& scOutL, float& scOutR)
{
    const CompStyle style = target.style;
    const CompMode mode = target.mode;
    const StereoMode stMode = target.stereoMode;
    const bool msEncode = (stMode != StereoMode::LR);

    if (scEqNeedsUpdate (rate))
        updateSidechainFilters (rate);

    if (msEncode)
    {
        const float m = 0.5f * (dryL + dryR), s = 0.5f * (dryL - dryR);
        dryL = m; dryR = s;
        const float sm = 0.5f * (scInL + scInR), ss = 0.5f * (scInL - scInR);
        scInL = sm; scInR = ss;
    }

    if (std::fabs (sAttackMs - cachedAttackMs) > 0.02f
        || std::fabs (sReleaseMs - cachedReleaseMs) > 0.1f
        || std::fabs (rate - cachedBallisticsRate) > 1.0
        || style != cachedStyle
        || target.rmsLengthMs != cachedRmsLengthMs)
    {
        cachedRmsLengthMs = target.rmsLengthMs;
        longRmsAlpha = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * target.rmsLengthMs * rate)));
        cachedAttackMs = sAttackMs;
        cachedReleaseMs = sReleaseMs;
        cachedBallisticsRate = rate;
        cachedStyle = style;

        // Style time-constant scaling (FET grabs ~4x faster; Opto has gentler optical onset & 1.2s slow LDR tail).
        const float attScale = style == CompStyle::Fet ? 0.30f : (style == CompStyle::Opto ? 1.35f : 1.0f);
        const float relScale = style == CompStyle::Fet ? 0.75f : 1.0f;
        const float slowRelMs = style == CompStyle::Opto ? std::max (900.0f, sReleaseMs * 5.0f) : sReleaseMs * 3.5f;

        attackCoeff      = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * std::max (0.05f, sAttackMs * attScale) * rate)));
        releaseCoeff     = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * sReleaseMs * relScale * rate)));
        slowAttackCoeff  = std::exp (-1.0f / std::max (1.0f, (float) (0.025 * rate)));
        slowReleaseCoeff = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * slowRelMs * rate)));
        autoFastRelCoeff = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * std::max (12.0f, sReleaseMs * 0.35f) * rate)));
        autoSlowRelCoeff = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * std::max (380.0f, sReleaseMs * 5.5f) * rate)));
        detReleaseAlpha  = std::exp (-1.0f / std::max (1.0f, (float) (0.0025 * rate)));
        const double rmsWinSec = style == CompStyle::Opto ? 0.012 : 0.005;
        rmsAlpha         = std::exp (-1.0f / std::max (1.0f, (float) (rmsWinSec * rate)));

        auto tptG = [rate] (double hz) {
            const double g = std::tan (std::numbers::pi * std::min (hz, 0.44 * rate) / rate);
            return (float) (g / (1.0 + g));
        };
        specAlpha1 = tptG (180.0);
        specAlpha2 = tptG (950.0);
        specAlpha3 = tptG (4200.0);
        specEnvAlpha = std::exp (-1.0f / std::max (1.0f, (float) (0.008 * rate)));
        const double safeRate = std::max (8000.0, rate);
        dcBlockAlpha   = (float) std::exp (-2.0 * std::numbers::pi * 5.0 / safeRate);
        const float optoScale = (float) (48000.0 / safeRate);
        optoChargeUp   =  0.0004f  * optoScale;
        optoChargeDown = -0.00015f * optoScale;
        autoChargeUp   = (float) (1.0 - std::exp (-1.0 / std::max (1.0, 0.065 * safeRate)));
        autoChargeFast = (float) (1.0 - std::exp (-1.0 / std::max (1.0, 0.015 * safeRate)));
        autoChargeIdle = (float) std::exp (-1.0 / std::max (1.0, 0.350 * safeRate));
    }

    // 1. Delay main audio by lookahead samples (at current `rate`) while detector sees undelayed sidechain.
    const int osFactor = 1 << target.oversamplingOrder;
    const int lookSamples = activeLookaheadSamplesBase * osFactor;
    float delayedL = dryL, delayedR = dryR;
    if (lookSamples > 0)
    {
        lookDelayL[(std::size_t) lookWritePos] = dryL;
        lookDelayR[(std::size_t) lookWritePos] = dryR;
        const int readPos = (lookWritePos - lookSamples) & lookDelayMask;
        delayedL = lookDelayL[(std::size_t) readPos];
        delayedR = lookDelayR[(std::size_t) readPos];
        lookWritePos = (lookWritePos + 1) & lookDelayMask;
    }

    // True Feedback topology: feed 85% z^-1 compressed output (+ 15% transient feedforward) into detector.
    const bool fbActive = target.feedback && ! target.extSidechain
                       && (mode == CompMode::Compress || mode == CompMode::Shape);
    if (fbActive)
    {
        scInL = 0.85f * env[0].fbPrevOut + 0.15f * scInL;
        scInR = 0.85f * env[1].fbPrevOut + 0.15f * scInR;
    }

    // 2. Sidechain EQ: HPF -> LPF -> bell -> bell 2 -> high shelf
    float scL = scInL, scR = scInR;
    for (int i = 0; i < scSections; ++i)
    {
        scL = scSecL[(size_t) i].process (scL);
        scR = scSecR[(size_t) i].process (scR);
    }
    if (target.scGainDb != 0.0f)
    {
        const float g = dbToLin (target.scGainDb);
        scL *= g;
        scR *= g;
    }
    const float scCh[2] { scL, scR };
    if (stMode == StereoMode::MidOnly)       { scOutL = scL; scOutR = scL; }
    else if (stMode == StereoMode::SideOnly) { scOutL = scR; scOutR = -scR; }
    else if (msEncode)                       { scOutL = scL + scR; scOutR = scL - scR; }
    else                                     { scOutL = scL; scOutR = scR; }

    // 3. Per-channel level detection (supports continuous 0..100% Stereo Link + Mid/Side isolation!)
    float detLin[2], rmsCh[2];
    for (int ch = 0; ch < 2; ++ch)
    {
        auto& e = env[ch];
        const float absX = std::fabs (scCh[ch]);
        e.peakHold = absX >= e.peakHold ? absX : detReleaseAlpha * e.peakHold + (1.0f - detReleaseAlpha) * absX;
        e.rmsSq = rmsAlpha * e.rmsSq + (1.0f - rmsAlpha) * (2.0f * scCh[ch] * scCh[ch]);
        const float rmsLin = std::sqrt (e.rmsSq);
        rmsCh[ch] = rmsLin;

        if (style == CompStyle::Opto)
            detLin[ch] = 0.35f * e.peakHold + 0.65f * rmsLin;
        else if (style == CompStyle::Clean)
            detLin[ch] = 0.65f * e.peakHold + 0.35f * rmsLin;
        else
            detLin[ch] = e.peakHold; // VCA & FET preserve exact peak reference calibration

        if (target.rmsMix > 0.0f)
        {
            // Sine-calibrated (x2) so a steady tone reads the same in peak and RMS.
            e.longRmsSq = longRmsAlpha * e.longRmsSq + (1.0f - longRmsAlpha) * (2.0f * scCh[ch] * scCh[ch]);
            detLin[ch] = (1.0f - target.rmsMix) * detLin[ch] + target.rmsMix * std::sqrt (e.longRmsSq);
        }
    }

    const float linkAmt = (stMode == StereoMode::MidOnly || stMode == StereoMode::SideOnly) ? 0.0f : sStereoLink;
    const float linkedLin = std::max (detLin[0], detLin[1]);
    const float effLinL = linkAmt * linkedLin + (1.0f - linkAmt) * detLin[0];
    const float effLinR = linkAmt * linkedLin + (1.0f - linkAmt) * detLin[1];
    const float detDb[2] { linToDb (effLinL), linToDb (effLinR) };
    detDbOut = stMode == StereoMode::MidOnly ? detDb[0]
             : stMode == StereoMode::SideOnly ? detDb[1]
             : std::max (detDb[0], detDb[1]);

    // 4. Gain computer + style / Auto-Release / Feedback ballistics per channel
    CompParams curve = target;
    curve.thresholdDb = sThresholdDb;
    curve.ratio = sRatio;
    curve.kneeDb = sKneeDb;
    const int holdSamples = (int) (target.holdMs * 0.001 * rate);
    const float fbSlopeScale = fbActive
        ? 1.0f / std::max (0.08f, 1.0f - 0.85f * (1.0f - 1.0f / std::max (1.001f, sRatio)))
        : 1.0f;

    float grCh[2] { 0.0f, 0.0f };
    for (int ch = 0; ch < 2; ++ch)
    {
        if ((stMode == StereoMode::MidOnly && ch == 1) || (stMode == StereoMode::SideOnly && ch == 0))
        {
            env[ch].fastGrDb = 0.0f;
            env[ch].slowGrDb = 0.0f;
            continue;
        }

        auto& e = env[ch];
        float rawGr = computeGainChangeDb (detDb[ch], curve);
        if (fbActive && rawGr > 0.0f)
        {
            const float cutCap = curve.rangeDb >= 47.95f ? 48.0f : curve.rangeDb;
            rawGr = std::min (cutCap, rawGr * fbSlopeScale);
        }

        const bool expanding = mode == CompMode::Expand || mode == CompMode::Inflate;
        const bool attackPhase = expanding ? rawGr < e.fastGrDb : rawGr > e.fastGrDb;
        const float fastRel = target.autoRelease ? autoFastRelCoeff : releaseCoeff;
        const float slowRel = target.autoRelease ? autoSlowRelCoeff : slowReleaseCoeff;

        if (attackPhase)
        {
            e.fastGrDb = attackCoeff * e.fastGrDb + (1.0f - attackCoeff) * rawGr;
            e.holdLeft = holdSamples;
        }
        else if (e.holdLeft > 0)
            --e.holdLeft;
        else
            e.fastGrDb = fastRel * e.fastGrDb + (1.0f - fastRel) * rawGr;

        const bool slowAttackPhase = expanding ? rawGr < e.slowGrDb : rawGr > e.slowGrDb;
        if (slowAttackPhase)
            e.slowGrDb = slowAttackCoeff * e.slowGrDb + (1.0f - slowAttackCoeff) * rawGr;
        else if (e.holdLeft <= 0)
            e.slowGrDb = slowRel * e.slowGrDb + (1.0f - slowRel) * rawGr;

        if (target.autoRelease)
        {
            // Dual Peak/RMS program-dependent release: high-crest transient spikes stay fast; sustained
            // low-crest notes build inertia up to 82% slow stage so bass & vocals glide out distortion-free.
            if (std::fabs (rawGr) > 0.5f)
            {
                const float crestRatio = (e.peakHold + 1.0e-5f) / (rmsCh[ch] + 1.0e-5f);
                if (crestRatio > 2.3f)
                    e.autoRelCharge += autoChargeFast * (0.06f - e.autoRelCharge);
                else
                    e.autoRelCharge += autoChargeUp * (0.82f - e.autoRelCharge);
            }
            else
            {
                e.autoRelCharge *= autoChargeIdle;
            }
            e.autoRelCharge = clampf (e.autoRelCharge, 0.0f, 0.85f);
            grCh[ch] = (1.0f - e.autoRelCharge) * e.fastGrDb + e.autoRelCharge * e.slowGrDb;
        }
        else if (style == CompStyle::Opto)
        {
            // Optical T4B memory cell: longer compression builds slow-release proportion up to 45%.
            const float charge = std::fabs (rawGr) > 1.0f ? optoChargeUp : optoChargeDown;
            e.optoMemory = clampf (e.optoMemory + charge, 0.15f, 0.46f);
            grCh[ch] = (1.0f - e.optoMemory) * e.fastGrDb + e.optoMemory * e.slowGrDb;
        }
        else
        {
            grCh[ch] = 0.86f * e.fastGrDb + 0.14f * e.slowGrDb;
        }
    }

    // 5. Apply broadband gain + optional 4-band complementary spectral taming + ADAA analog saturation
    const bool useAdaa = (target.oversamplingOrder == 0 && sMix > 0.999f);
    float specGrL = 0.0f, specGrR = 0.0f;
    float compL = delayedL * dbToLin (-grCh[0]);
    float compR = delayedR * dbToLin (-grCh[1]);
    if (stMode != StereoMode::SideOnly) compL = processSpectral (compL, 0, specGrL);
    if (stMode != StereoMode::MidOnly)  compR = processSpectral (compR, 1, specGrR);

    env[0].fbPrevOut = clampf (compL, -4.0f, 4.0f);
    env[1].fbPrevOut = clampf (compR, -4.0f, 4.0f);

    const float totGr0 = grCh[0] >= 0.0f ? grCh[0] + specGrL : grCh[0];
    const float totGr1 = grCh[1] >= 0.0f ? grCh[1] + specGrR : grCh[1];
    grDbOut = stMode == StereoMode::MidOnly ? totGr0
            : stMode == StereoMode::SideOnly ? totGr1
            : (std::fabs (totGr0) >= std::fabs (totGr1) ? totGr0 : totGr1);

    wetL = stMode == StereoMode::SideOnly ? delayedL : saturateStyle (compL, 0, style, totGr0, useAdaa);
    wetR = stMode == StereoMode::MidOnly  ? delayedR : saturateStyle (compR, 1, style, totGr1, useAdaa);
    if (msEncode)
    {
        const float m = wetL, s = wetR;
        wetL = m + s;
        wetR = m - s;
    }
}

BlockMeters Compressor::process (float* left, float* right, std::size_t numSamples,
                                 const float* extScLeft, const float* extScRight)
{
    BlockMeters m {};
    if (numSamples == 0)
        return m;

    const float c = paramSmoothCoeff;
    const float oneMinusC = 1.0f - c;
    const float targetActive = target.bypass ? 0.0f : 1.0f;
    const int osOrder = target.oversamplingOrder;
    const double osRate = sr * (double) (1 << osOrder);
    const int totalDryDelay = latencySamples();

    // Closed-loop LUFS integrator alpha (~1.0 s window, gated at -52 LUFS)
    const double lufsAlpha = std::exp (-1.0 / (0.90 * sr));
    const float peakDecay = std::exp (-1.0f / (float) (0.60 * sr));
    const float trimSmooth = std::exp (-1.0f / (float) (0.35 * sr));

    float inPeak = 0.0f, outPeak = 0.0f, detPeakDb = -100.0f, maxGrDb = 0.0f;

    for (std::size_t i = 0; i < numSamples; ++i)
    {
        sThresholdDb = c * sThresholdDb + oneMinusC * target.thresholdDb;
        sRatio       = c * sRatio       + oneMinusC * target.ratio;
        sAttackMs    = c * sAttackMs    + oneMinusC * target.attackMs;
        sReleaseMs   = c * sReleaseMs   + oneMinusC * target.releaseMs;
        sKneeDb      = c * sKneeDb      + oneMinusC * target.kneeDb;
        sInputGainDb = c * sInputGainDb + oneMinusC * target.inputGainDb;
        sMakeupDb    = c * sMakeupDb    + oneMinusC * target.makeupDb;
        sOutputGainDb = c * sOutputGainDb + oneMinusC * target.outputGainDb;
        sMix         = c * sMix         + oneMinusC * target.mix;
        sStereoLink  = c * sStereoLink  + oneMinusC * target.stereoLink;
        sSpectral    = c * sSpectral    + oneMinusC * target.spectral;
        sBypassMix   = c * sBypassMix   + oneMinusC * targetActive;

        const float rawInL = std::isfinite (left[i]) ? left[i] : 0.0f;
        const float rawInR = right != nullptr ? (std::isfinite (right[i]) ? right[i] : 0.0f) : rawInL;
        const float inGainLin = std::fabs (sInputGainDb) < 1.0e-4f ? 1.0f : dbToLin (sInputGainDb);
        const float inL = rawInL * inGainLin;
        const float inR = rawInR * inGainLin;
        inPeak = std::max (inPeak, std::max (std::fabs (inL), std::fabs (inR)));

        const bool useExt = target.extSidechain && extScLeft != nullptr;
        const float scBaseL = useExt ? (std::isfinite (extScLeft[i]) ? extScLeft[i] : 0.0f) : inL;
        const float scBaseR = useExt ? (extScRight != nullptr ? (std::isfinite (extScRight[i]) ? extScRight[i] : 0.0f) : scBaseL) : inR;

        // Delay raw input by exact `latencySamples()` so Bypass stays unity and Mix/Delta stay phase-aligned.
        float alignedRawL = rawInL, alignedRawR = rawInR;
        if (totalDryDelay > 0)
        {
            dryAlignL[(std::size_t) dryAlignWrite] = rawInL;
            dryAlignR[(std::size_t) dryAlignWrite] = rawInR;
            const int rPos = (dryAlignWrite - totalDryDelay) & dryAlignMask;
            alignedRawL = dryAlignL[(std::size_t) rPos];
            alignedRawR = dryAlignR[(std::size_t) rPos];
            dryAlignWrite = (dryAlignWrite + 1) & dryAlignMask;
        }
        const float alignedDryL = alignedRawL * inGainLin;
        const float alignedDryR = alignedRawR * inGainLin;

        float rawCompL = 0.0f, rawCompR = 0.0f;
        float wetL = 0.0f, wetR = 0.0f;
        float sampleDetDb = -100.0f, sampleGrDb = 0.0f;
        float scOutL = 0.0f, scOutR = 0.0f;
        const bool delta = target.listen == ListenMode::Delta;
        const float makeupLin = delta ? 1.0f : dbToLin (sMakeupDb + lufsTrimDb);

        const bool minPh = target.minPhaseOs;
        const bool clipAdaa = (osOrder == 0 && sMix > 0.999f);
        auto applyStage = [&] (float cL, float cR, float& wL, float& wR) {
            wL = cL * makeupLin;
            wR = cR * makeupLin;
            if (target.softClip && ! delta)
            {
                wL = clipAdaa ? softClipAdaa (wL, 0) : softClipSample (wL);
                wR = clipAdaa ? softClipAdaa (wR, 1) : softClipSample (wR);
            }
        };

        if (osOrder == 0)
        {
            processSingleSampleAtRate (inL, inR, scBaseL, scBaseR, sr, rawCompL, rawCompR, sampleDetDb, sampleGrDb, scOutL, scOutR);
            applyStage (rawCompL, rawCompR, wetL, wetR);
        }
        else // 2x..16x linear-phase FIR or 0-latency minimum-phase polyphase IIR oversampling
        {
            constexpr int maxF = StereoOversampler::kMaxFactor;
            const int factor = 1 << osOrder;
            float upL[maxF], upR[maxF], outL[maxF], outR[maxF], scUpL[maxF], scUpR[maxF];
            oversampler.upsample (0, osOrder, inL, upL, minPh);
            oversampler.upsample (1, osOrder, inR, upR, minPh);
            if (useExt)
            {
                scOversampler.upsample (0, osOrder, scBaseL, scUpL, minPh);
                scOversampler.upsample (1, osOrder, scBaseR, scUpR, minPh);
            }
            for (int k = 0; k < factor; ++k)
            {
                float cL = 0.0f, cR = 0.0f, dDb = -100.0f, gDb = 0.0f;
                processSingleSampleAtRate (upL[k], upR[k],
                                           useExt ? scUpL[k] : upL[k], useExt ? scUpR[k] : upR[k],
                                           osRate, cL, cR, dDb, gDb, scOutL, scOutR);
                if (k == factor - 1) { rawCompL = cL; rawCompR = cR; }
                applyStage (cL, cR, outL[k], outR[k]);
                sampleDetDb = std::max (sampleDetDb, dDb);
                if (std::fabs (gDb) > std::fabs (sampleGrDb)) sampleGrDb = gDb;
            }
            wetL = oversampler.downsample (0, osOrder, outL, minPh);
            wetR = oversampler.downsample (1, osOrder, outR, minPh);
        }

        detPeakDb = std::max (detPeakDb, sampleDetDb);
        if (std::fabs (sampleGrDb * sBypassMix) > std::fabs (maxGrDb))
            maxGrDb = sampleGrDb * sBypassMix;

        // Closed-loop real-time BS.1770 LUFS loudness matcher (disabled when ducking via Ext Sidechain).
        if (target.listen != ListenMode::Output)
        {
            // Monitoring: freeze the loudness servo so switching back doesn't jump.
        }
        else if (target.autoLufsMatch && ! useExt)
        {
            const float kwInL = kwInHpL.process (kwInShelfL.process (alignedDryL));
            const float kwInR = kwInHpR.process (kwInShelfR.process (alignedDryR));
            const float kwCpL = kwOutHpL.process (kwOutShelfL.process (rawCompL));
            const float kwCpR = kwOutHpR.process (kwOutShelfR.process (rawCompR));

            const double pIn = (double) kwInL * kwInL + (double) kwInR * kwInR;
            const double pCp = (double) kwCpL * kwCpL + (double) kwCpR * kwCpR;
            recentCompPeak = std::max (std::max (std::fabs (rawCompL), std::fabs (rawCompR)), recentCompPeak * peakDecay);

            if (pIn > 6.3e-6) // > -52 LUFS gate
            {
                if (! lufsSeeded)
                {
                    lufsInPower = pIn;
                    lufsCompPower = std::max (pCp, 1.0e-9);
                    lufsSeeded = true;
                }
                else
                {
                    lufsInPower   = lufsAlpha * lufsInPower   + (1.0 - lufsAlpha) * pIn;
                    lufsCompPower = lufsAlpha * lufsCompPower + (1.0 - lufsAlpha) * std::max (pCp, 1.0e-9);
                }
                float desiredDb = (float) (10.0 * std::log10 ((lufsInPower + 1.0e-9) / (lufsCompPower + 1.0e-9)));
                const float maxHeadroomDb = (target.softClip ? 1.8f : -0.4f) - linToDb (recentCompPeak);
                desiredDb = clampf (std::min (desiredDb, std::max (0.0f, maxHeadroomDb)), -6.0f, 18.0f);
                lufsTrimDb = trimSmooth * lufsTrimDb + (1.0f - trimSmooth) * desiredDb;
            }
        }
        else
        {
            lufsTrimDb = trimSmooth * lufsTrimDb;
        }

        const float outGainLin = std::fabs (sOutputGainDb) < 1.0e-4f ? 1.0f : dbToLin (sOutputGainDb);
        const float procL = ((1.0f - sMix) * alignedDryL + sMix * wetL) * outGainLin;
        const float procR = ((1.0f - sMix) * alignedDryR + sMix * wetR) * outGainLin;
        float finalL = (1.0f - sBypassMix) * alignedRawL + sBypassMix * procL;
        float finalR = (1.0f - sBypassMix) * alignedRawR + sBypassMix * procR;
        if (delta)
        {
            // What the processor changed (pre-makeup / pre-output): dry - output.
            const float wetMix = sMix * sBypassMix;
            finalL = wetMix * (alignedDryL - wetL);
            finalR = wetMix * (alignedDryR - wetR);
        }
        else if (target.listen == ListenMode::Sidechain)
        {
            finalL = scOutL;
            finalR = scOutR;
        }

        left[i] = finalL;
        if (right != nullptr)
            right[i] = finalR;

        outPeak = std::max (outPeak, std::max (std::fabs (finalL), std::fabs (finalR)));
    }

    m.inputPeakDb = linToDb (inPeak);
    m.outputPeakDb = linToDb (outPeak);
    m.detectorDb = detPeakDb;
    m.gainReductionDb = maxGrDb;
    m.autoLufsTrimDb = lufsTrimDb;
    return m;
}
} // namespace justcomp
