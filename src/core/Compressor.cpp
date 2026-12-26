#include "Compressor.h"
#include "AnalysisMath.h"
#include "Analyzer.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <type_traits>
#include <xsimd/xsimd.hpp>

namespace justcomp
{
namespace
{
using analysis::clampf;

constexpr float minFloorLin = 1.0e-6f;

inline float linToDb (float lin) { return 20.0f * std::log10 (std::max (lin, minFloorLin)); }

inline float dbToLin (float db) { return std::pow (10.0f, db * 0.05f); }

inline float sanitizeSample (float x) noexcept
{
    return std::isfinite (x) ? std::clamp (x, -1.0e6f, 1.0e6f) : 0.0f;
}

inline void smoothClampSq (float& state, float alpha, float instSq) noexcept
{
    const float next = alpha * state + (1.0f - alpha) * instSq;
    state = std::isfinite (next) ? std::clamp (next, 0.0f, 1.0e14f) : 0.0f;
}

inline float updatePeakHold (float state, float absX, float releaseAlpha) noexcept
{
    const float clamped = std::isfinite (absX) ? std::min (absX, 1.0e7f) : 0.0f;
    const float decayed = releaseAlpha * state + (1.0f - releaseAlpha) * clamped;
    const float next = clamped >= state ? clamped : decayed;
    return std::isfinite (next) ? std::clamp (next, 0.0f, 1.0e7f) : 0.0f;
}

// 16 half-octave spectral bands: band 0 = 80 Hz LS/LP, bands 1..14 = symmetric bells/BP, band 15 = 9.62 kHz HS/HP.
constexpr std::array<double, Compressor::kSpectralBands> kSpecCenters{ 80.0,   95.0,   133.0,  187.0,  264.0,  372.0,
                                                                       523.0,  737.0,  1038.0, 1462.0, 2059.0, 2900.0,
                                                                       4085.0, 5754.0, 8105.0, 9620.0 };
constexpr double kSpecBellQ = 2.871;            // exact 1/2-octave Q = sqrt(sqrt(2)) / (sqrt(2) - 1)
constexpr double kSpecBellK = 1.0 / kSpecBellQ; // ~0.34831

// ITU-R BS.1770-4 Annex 2 48-tap 4x polyphase FIR true-peak coefficients (4 phases x 12 taps).
constexpr float kTpCoeffs[4][12]{
    { 0.001708984375f, -0.0291748046875f, -0.0189208984375f, -0.00830078125f, 0.0361328125f, 0.90234375f,
      0.12353515625f, -0.0235595703125f, -0.0010986328125f, 0.0084228515625f, -0.0029296875f, 0.0001220703125f },
    { 0.000732421875f, -0.01416015625f, -0.0294189453125f, 0.044921875f, 0.451904296875f, 0.68896484375f,
      -0.1943359375f, 0.0472412109375f, -0.00634765625f, -0.00244140625f, 0.00244140625f, -0.00048828125f },
    { -0.00048828125f, 0.00244140625f, -0.00244140625f, -0.00634765625f, 0.0472412109375f, -0.1943359375f,
      0.68896484375f, 0.451904296875f, 0.044921875f, -0.0294189453125f, -0.01416015625f, 0.000732421875f },
    { 0.0001220703125f, -0.0029296875f, 0.0084228515625f, -0.0010986328125f, -0.0235595703125f, 0.12353515625f,
      0.90234375f, 0.0361328125f, -0.00830078125f, -0.0189208984375f, -0.0291748046875f, 0.001708984375f }
};
constexpr auto kMeterTaps = []
{
    std::array<std::array<float, 4>, 12> taps{};
    for (std::size_t i = 0; i < taps.size(); ++i)
        for (std::size_t phase = 0; phase < 4; ++phase)
            taps[i][phase] = kTpCoeffs[phase][i];
    return taps;
}();

template <std::size_t Taps, class Batch = xsimd::make_sized_batch_t<float, 4>>
float interSamplePeak (const std::array<std::array<float, 4>, Taps>& taps, const float* newest) noexcept
{
    if constexpr (std::is_void_v<Batch>)
    {
        std::array<float, 4> sum{};
        for (std::size_t i = 0; i < Taps; ++i)
            for (std::size_t phase = 0; phase < 4; ++phase)
                sum[phase] += taps[i][phase] * *(newest - i);
        return std::max ({ std::fabs (sum[0]), std::fabs (sum[1]), std::fabs (sum[2]), std::fabs (sum[3]) });
    }
    else
    {
        Batch sum (0.0f);
        for (std::size_t i = 0; i < Taps; ++i)
            sum += Batch::load_unaligned (taps[i].data()) * Batch (*(newest - i));
        return xsimd::reduce_max (xsimd::abs (sum));
    }
}
} // namespace

float Compressor::TruePeakChannel::processSample (float x) noexcept
{
    hist[(std::size_t) pos] = hist[(std::size_t) pos + 12] = x;
    const float maxAbs = std::max (std::fabs (x), interSamplePeak (kMeterTaps, hist.data() + pos + 12));
    pos = (pos + 1) % 12;
    return maxAbs;
}

void Compressor::prepare (double sampleRate, int maxChannels)
{
    sr = std::isfinite (sampleRate) ? std::clamp (sampleRate, 8000.0, 768000.0) : 48000.0;
    paramSmoothCoeff = std::exp (-1.0f / (float) (0.020 * sr));

    // Pre-allocate power-of-two circular buffers for max lookahead at max oversampling (zero RT allocs).
    const int maxLookSamples =
        juce::nextPowerOfTwo (std::max (64, (int) std::ceil (kMaxLookaheadSec * sr * StereoOversampler::kMaxFactor) + 64));
    lookDelayL.assign ((std::size_t) maxLookSamples, 0.0f);
    lookDelayR.assign ((std::size_t) maxLookSamples, 0.0f);
    scLookDelayL.assign ((std::size_t) maxLookSamples, 0.0f);
    scLookDelayR.assign ((std::size_t) maxLookSamples, 0.0f);
    lookDelayMask = maxLookSamples - 1;

    const juce::dsp::ProcessSpec stSpec{ sr, 1, 2 };
    const int maxDryAlign = (int) std::ceil (kMaxLookaheadSec * sr) + 128;
    dryAlign.setMaximumDelayInSamples (maxDryAlign);
    dryAlign.prepare (stSpec);
    surroundDryAlign.setMaximumDelayInSamples (maxDryAlign);
    surroundDryAlign.prepare ({ sr, 1, static_cast<juce::uint32> (std::clamp (maxChannels, 1, kMaxSurroundCh)) });

    if (maxChannels > 2)
    {
        const int nCh = std::min (maxChannels, kMaxSurroundCh);
        surround.resize ((std::size_t) nCh);
        // Surround lookahead runs at the 1x base rate before upsampling.
        const int maxSurLookSamples = (int) std::ceil (kMaxLookaheadSec * sr) + 64;
        const juce::dsp::ProcessSpec surLookSpec{ sr, 1, static_cast<juce::uint32> (nCh) };
        surroundLookDelay.setMaximumDelayInSamples (maxSurLookSamples);
        surroundLookDelay.prepare (surLookSpec);
        surroundScLookDelay.setMaximumDelayInSamples (maxSurLookSamples);
        surroundScLookDelay.prepare (surLookSpec);
        surOs.assign ((std::size_t) ((nCh + 1) / 2), StereoOversampler{});
        surScOs.assign ((std::size_t) ((nCh + 1) / 2), StereoOversampler{});
        surDryOs.assign ((std::size_t) ((nCh + 1) / 2), StereoOversampler{});
    }
    else
    {
        surround.clear();
        surOs.clear();
        surScOs.clear();
        surDryOs.clear();
    }

    for (int b = 0; b < kSpectralBands; ++b)
    {
        const double fc = std::min (kSpecCenters[(std::size_t) b], 0.44 * sr);
        const double g = std::tan (std::numbers::pi * fc / sr);
        specBaseG[(std::size_t) b] = g;
        const bool isEdge = (b == 0 || b == kSpectralBands - 1);
        const double k = isEdge ? std::numbers::sqrt2 : kSpecBellK;
        const double a1 = 1.0 / (1.0 + g * (g + k));
        const double a2 = g * a1;
        const double a3 = g * a2;

        // Detector: band 0 = 2-pole LP, bands 1..14 = 0 dB-peak BP (m1 = k), band 15 = 2-pole HP.
        if (b == 0)
            specDetCoeffs[(std::size_t) b] = { g, k, a1, a2, a3, 0.0, 0.0, 1.0 };
        else if (b == kSpectralBands - 1)
            specDetCoeffs[(std::size_t) b] = { g, k, a1, a2, a3, 1.0, -k, -1.0 };
        else
            specDetCoeffs[(std::size_t) b] = { g, k, a1, a2, a3, 0.0, k, 0.0 };

        // Unity EQ pass-through (A = 1.0 -> m0 = 1, m1 = 0, m2 = 0 -> exact y = x).
        specUnityEqCoeffs[(std::size_t) b] = { g, k, a1, a2, a3, 1.0, 0.0, 0.0 };
    }
    specEnvAlpha = std::exp (-1.0f / std::max (1.0f, (float) (0.008 * sr)));
    mastSideHpAlpha = (float) std::exp (-2.0 * std::numbers::pi * 120.0 / sr);
    tpRelCoeff = (float) (1.0 - std::exp (-1.0 / (0.060 * sr))); // 60 ms true-peak ceiling recovery
    specWeightsValid = false;

    setupLufsFilters (sr);

    cachedAttackMs = -1.0f;
    cachedReleaseMs = -1.0f;
    cachedBallisticsRate = -1.0;
    lastScRate = -1.0;
    surScRate = -1.0;
    specScRate = -1.0;
    reset();
}

void Compressor::setupLufsFilters (double baseSr)
{
    const auto kw = kWeightingCoefficients (baseSr);
    auto setBq = [] (Biquad& b, const std::array<double, 5>& c)
    {
        b.b0 = c[0];
        b.b1 = c[1];
        b.b2 = c[2];
        b.a1 = c[3];
        b.a2 = c[4];
        b.reset();
    };
    setBq (kwInShelfL, kw[0]);
    setBq (kwInShelfR, kw[0]);
    setBq (kwInHpL, kw[1]);
    setBq (kwInHpR, kw[1]);
    setBq (kwOutShelfL, kw[0]);
    setBq (kwOutShelfR, kw[0]);
    setBq (kwOutHpL, kw[1]);
    setBq (kwOutHpR, kw[1]);
    setBq (kwFinalShelfL, kw[0]);
    setBq (kwFinalShelfR, kw[0]);
    setBq (kwFinalHpL, kw[1]);
    setBq (kwFinalHpR, kw[1]);
    for (auto& sc : surround)
    {
        setBq (sc.kwFinalShelf, kw[0]);
        setBq (sc.kwFinalHp, kw[1]);
        setBq (sc.kwInShelf, kw[0]);
        setBq (sc.kwInHp, kw[1]);
        setBq (sc.kwOutShelf, kw[0]);
        setBq (sc.kwOutHp, kw[1]);
    }
}

void Compressor::reset()
{
    for (auto& b : scSecL)
        b.reset();
    for (auto& b : scSecR)
        b.reset();
    for (auto& b : specScSecL)
        b.reset();
    for (auto& b : specScSecR)
        b.reset();
    tpLimiter.reset();
    for (auto& o : surOs)
        o.reset();
    for (auto& o : surScOs)
        o.reset();
    for (auto& o : surDryOs)
        o.reset();
    surLufsInPower = 1.0e-6;
    surLufsCompPower = 1.0e-6;
    surLufsSeeded = false;
    surRecentCompPeak = 0.1f;
    env[0].reset();
    env[1].reset();
    specCh[0].reset (specUnityEqCoeffs);
    specCh[1].reset (specUnityEqCoeffs);
    tp[0].reset();
    tp[1].reset();
    oversampler.reset();
    scOversampler.reset();
    dryAlignOs.reset();
    prevLookActive = prevScLookActive = prevDryDelayActive = false;
    prevTpActive = prevExtScOsActive = prevDryOsActive = false;
    prevSpectralActive = prevSurSpectralActive = false;
    prevSpecStereoMode = target.stereoMode;
    prevSurLookActive = prevSurScLookActive = prevSurDryDelayActive = false;
    prevSurExtScOsActive = prevSurDryOsActive = false;
    lastUsedSurround = false;
    std::fill (lookDelayL.begin(), lookDelayL.end(), 0.0f);
    std::fill (lookDelayR.begin(), lookDelayR.end(), 0.0f);
    std::fill (scLookDelayL.begin(), scLookDelayL.end(), 0.0f);
    std::fill (scLookDelayR.begin(), scLookDelayR.end(), 0.0f);
    lookWritePos = 0;
    surroundLookDelay.reset();
    surroundScLookDelay.reset();
    dryAlign.reset();
    surroundDryAlign.reset();
    specControlCounter = 0;
    cachedSpecGr = { 0.0f, 0.0f };
    mastSideHpState = 0.0f;

    kwInShelfL.reset();
    kwInShelfR.reset();
    kwInHpL.reset();
    kwInHpR.reset();
    kwOutShelfL.reset();
    kwOutShelfR.reset();
    kwOutHpL.reset();
    kwOutHpR.reset();
    kwFinalShelfL.reset();
    kwFinalShelfR.reset();
    kwFinalHpL.reset();
    kwFinalHpR.reset();
    lufsInPower = 1.0e-6;
    lufsCompPower = 1.0e-6;
    outLufsPower = 1.0e-10;
    surOutLufsPower = 1.0e-10;
    lufsSeeded = false;
    recentCompPeak = 0.1f;
    lufsTrimDb = 0.0f;

    for (auto& sc : surround)
        sc.resetState (specUnityEqCoeffs);

    sThresholdDb = target.thresholdDb;
    sRatio = target.ratio;
    sAttackMs = target.attackMs;
    sReleaseMs = target.releaseMs;
    sKneeDb = target.kneeDb;
    sInputGainDb = target.inputGainDb;
    sMakeupDb = target.makeupDb;
    sOutputGainDb = target.outputGainDb;
    sClipCeilingDb = target.clipCeilingDb;
    sMix = target.mix;
    sStereoLink = target.stereoLink;
    sSpectral = target.spectral;
    sBypassMix = target.bypass ? 0.0f : 1.0f;
    sDriveDb = target.driveDb;
}

void Compressor::setParams (const CompParams& p, bool snap)
{
    target.thresholdDb = clampf (p.thresholdDb, -60.0f, 0.0f);
    target.ratio = clampf (p.ratio, 1.0f, 100.0f);
    target.attackMs = clampf (p.attackMs, 0.01f, 250.0f);
    target.releaseMs = clampf (p.releaseMs, 5.0f, 2500.0f);
    target.kneeDb = clampf (p.kneeDb, 0.0f, 60.0f);
    target.scHpfHz = clampf (p.scHpfHz, 20.0f, 400.0f);
    target.inputGainDb = clampf (p.inputGainDb, -24.0f, 24.0f);
    target.makeupDb = clampf (p.makeupDb, -12.0f, 24.0f);
    target.outputGainDb = clampf (p.outputGainDb, -24.0f, 24.0f);
    target.mix = clampf (p.mix, 0.0f, 1.0f);
    target.style = (CompStyle) std::clamp ((int) p.style, 0, kNumStyles - 1);
    target.lookaheadMs = clampf (p.lookaheadMs, -20.0f, 20.0f);
    target.stereoLink = clampf (p.stereoLink, 0.0f, 1.0f);
    target.oversamplingOrder = std::clamp (p.oversamplingOrder, 0, StereoOversampler::kMaxOrder);
    target.softClip = p.softClip;
    target.clipCeilingDb = clampf (p.clipCeilingDb, -12.0f, 0.0f);
    target.autoLufsMatch = p.autoLufsMatch;
    target.extSidechain = p.extSidechain;
    target.midiSidechain = p.midiSidechain;
    target.bypass = p.bypass;
    target.mode = p.mode;
    target.holdMs = clampf (p.holdMs, 0.0f, 500.0f);
    target.rangeDb = clampf (p.rangeDb, 0.0f, 48.0f);
    target.floorDb = clampf (p.floorDb, -96.0f, -30.0f);
    target.rmsMix = clampf (p.rmsMix, 0.0f, 1.0f);
    target.rmsLengthMs = clampf (p.rmsLengthMs, 1.0f, 300.0f);
    target.scGainDb = clampf (p.scGainDb, -24.0f, 24.0f);
    target.scLpfHz = clampf (p.scLpfHz, 1000.0f, 20000.0f);
    target.scBellHz = clampf (p.scBellHz, 100.0f, 12000.0f);
    target.scBellDb = clampf (p.scBellDb, -18.0f, 18.0f);
    target.scBellQ = clampf (p.scBellQ, 0.3f, 8.0f);
    target.scHpfSlope = std::clamp (p.scHpfSlope, 0, 2);
    target.scLpfSlope = std::clamp (p.scLpfSlope, 0, 2);
    target.scBell2Hz = clampf (p.scBell2Hz, 40.0f, 16000.0f);
    target.scBell2Db = clampf (p.scBell2Db, -18.0f, 18.0f);
    target.scBell2Q = clampf (p.scBell2Q, 0.3f, 8.0f);
    target.scShelfHz = clampf (p.scShelfHz, 1000.0f, 16000.0f);
    target.scShelfDb = clampf (p.scShelfDb, -18.0f, 18.0f);
    target.stereoMode = (p.stereoMode == StereoMode::LR && p.midSide) ? StereoMode::MS : p.stereoMode;
    target.midSide = (target.stereoMode != StereoMode::LR);
    target.listen = p.listen;
    target.autoRelease = p.autoRelease;
    target.feedback = p.feedback;
    target.spectral = clampf (p.spectral, 0.0f, 1.0f);
    target.minPhaseOs = p.minPhaseOs;
    target.driveDb = clampf (p.driveDb, 0.0f, 24.0f);
    target.character = (Character) std::clamp ((int) p.character, 0, kNumCharacters - 1);
    target.drivePre = p.drivePre;
    target.truePeakCeiling = p.truePeakCeiling;
    target.specLowHz = clampf (p.specLowHz, 20.0f, 2000.0f);
    target.specHighHz = clampf (p.specHighHz, 1000.0f, 20000.0f);
    target.specTiltDb = clampf (p.specTiltDb, -3.0f, 3.0f);
    target.specSelectivity = clampf (p.specSelectivity, 0.0f, 1.0f);
    target.peakReleaseMs = clampf (p.peakReleaseMs, 0.0f, 1000.0f);
    target.rmsReleaseMs = clampf (p.rmsReleaseMs, 0.0f, 5000.0f);
    target.crestDb = clampf (p.crestDb, 2.0f, 20.0f);
    crestThresholdLin = dbToLin (target.crestDb);
    if (!specWeightsValid || !juce::isWithin (target.specLowHz, specWeightsFor.specLowHz, 0.01f) ||
        !juce::isWithin (target.specHighHz, specWeightsFor.specHighHz, 0.01f) ||
        !juce::isWithin (target.specTiltDb, specWeightsFor.specTiltDb, 1.0e-4f) ||
        !juce::isWithin (target.specSelectivity, specWeightsFor.specSelectivity, 1.0e-4f))
        updateSpectralWeights();

    if (target.lookaheadMs >= 0.0f)
    {
        activeLookaheadSamplesBase = (int) std::round (target.lookaheadMs * 0.001 * sr);
        activeNegLookaheadSamplesBase = 0;
    }
    else
    {
        activeLookaheadSamplesBase = 0;
        activeNegLookaheadSamplesBase = (int) std::round (-target.lookaheadMs * 0.001 * sr);
    }

    if (target.oversamplingOrder != lastOsOrder || target.minPhaseOs != lastMinPhaseOs)
    {
        lastOsOrder = target.oversamplingOrder;
        lastMinPhaseOs = target.minPhaseOs;
        oversampler.reset();
        scOversampler.reset();
        dryAlignOs.reset();
        std::fill (lookDelayL.begin(), lookDelayL.end(), 0.0f);
        std::fill (lookDelayR.begin(), lookDelayR.end(), 0.0f);
        std::fill (scLookDelayL.begin(), scLookDelayL.end(), 0.0f);
        std::fill (scLookDelayR.begin(), scLookDelayR.end(), 0.0f);
        lookWritePos = 0;
        for (auto& o : surOs)
            o.reset();
        for (auto& o : surScOs)
            o.reset();
        for (auto& o : surDryOs)
            o.reset();
    }
    if (target.character != lastCharacter)
    {
        lastCharacter = target.character;
        for (auto& e : env)
        {
            e.driveAn = {};
            e.drivePrevU = 0.0f;
        }
        for (auto& sc : surround)
        {
            sc.env.driveAn = {};
            sc.env.drivePrevU = 0.0f;
        }
    }
    if (target.style != lastStyle)
    {
        lastStyle = target.style;
        for (auto& e : env)
            e.colour = {};
        for (auto& sc : surround)
            sc.env.colour = {};
    }

    if (snap)
    {
        sThresholdDb = target.thresholdDb;
        sRatio = target.ratio;
        sAttackMs = target.attackMs;
        sReleaseMs = target.releaseMs;
        sKneeDb = target.kneeDb;
        sInputGainDb = target.inputGainDb;
        sMakeupDb = target.makeupDb;
        sOutputGainDb = target.outputGainDb;
        sClipCeilingDb = target.clipCeilingDb;
        sMix = target.mix;
        sStereoLink = target.stereoLink;
        sSpectral = target.spectral;
        sBypassMix = target.bypass ? 0.0f : 1.0f;
        sDriveDb = target.driveDb;
    }
}

int Compressor::latencyFor (const CompParams& p, double sampleRate)
{
    const double safeSr = std::isfinite (sampleRate) ? std::clamp (sampleRate, 8000.0, 768000.0) : 48000.0;
    const int look = p.lookaheadMs > 0.0f ? (int) std::round (std::min (p.lookaheadMs, 20.0f) * 0.001 * safeSr) : 0;
    const int os = StereoOversampler::latencySamples (std::clamp (p.oversamplingOrder, 0, StereoOversampler::kMaxOrder),
                                                      p.minPhaseOs);
    return look + os + (p.softClip && p.truePeakCeiling ? kTpLimiterLatency : 0);
}

int Compressor::latencySamples() const { return latencyFor (target, sr); }

const std::array<double, 16>& Compressor::spectralBandCentres() { return kSpecCenters; }

std::array<float, 16> Compressor::spectralCutsDb() const
{
    std::array<float, 16> out{};
    if (sSpectral <= 0.001f) return out;
    auto take = [&out] (const SpectralChannel& sp)
    {
        for (std::size_t b = 0; b < out.size(); ++b)
            out[b] = std::max (out[b], -juce::Decibels::gainToDecibels (sp.gainLin[b], -60.0f));
    };
    if (!lastUsedSurround || surround.empty())
    {
        if (target.stereoMode != StereoMode::SideOnly) take (specCh[0]);
        if (target.stereoMode != StereoMode::MidOnly) take (specCh[1]);
    }
    else
    {
        for (const auto& sc : surround)
            take (sc.spec);
    }
    return out;
}

namespace
{
// 4x inter-sample interpolator for the true-peak ceiling: phases p = 1..3 sit p/4 of a sample past age 8.
constexpr int kIspTaps = 16;
struct IspTable
{
    std::array<std::array<float, 4>, kIspTaps> h{};
    IspTable()
    {
        constexpr int W = kIspTaps;
        constexpr double beta = 6.5;
        const double norm = juce::dsp::SpecialFunctions::besselI0 (beta);
        for (int p = 1; p <= 3; ++p)
        {
            double sum = 0.0, raw[W];
            for (int k = 0; k < W; ++k)
            {
                const double d = W / 2.0 - k - p / 4.0;
                const double r = d / (W / 2.0);
                raw[k] = std::sin (std::numbers::pi * d) / (std::numbers::pi * d) *
                         juce::dsp::SpecialFunctions::besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / norm;
                sum += raw[k];
            }
            for (int k = 0; k < W; ++k)
                h[(std::size_t) k][(std::size_t) (p - 1)] = (float) (raw[k] / sum);
        }
    }
};
const IspTable kIsp;
} // namespace

void Compressor::TruePeakLimiter::reset()
{
    for (auto& h : hist)
        h.fill (0.0f);
    histPos = 0;
    for (auto& d : delay)
        d.fill (0.0f);
    req.fill (1.0f);
    held.fill (1.0f);
    relState = 1.0f;
    pos = 0;
    heldPos = 0;
}

void Compressor::TruePeakLimiter::process (float* frame, int numCh, float ceilLin, float relCoeff,
                                           float amount) noexcept
{
    // Required gain for the newest 16-sample detector window, then a min over every window touching the output
    // sample, a release ramp, and an 8-sample average (each averaged gain still covers its windows, so no overshoot).
    static_assert (kTaps == kIspTaps);
    float peak = 0.0f;
    for (int ch = 0; ch < numCh; ++ch)
    {
        auto& h = hist[(std::size_t) ch];
        h[(std::size_t) histPos] = h[(std::size_t) histPos + kTaps] = frame[ch];
        peak = std::max ({ peak, std::fabs (frame[ch]), interSamplePeak (kIsp.h, h.data() + histPos + kTaps) });
        delay[(std::size_t) ch][(std::size_t) pos] = frame[ch];
    }
    histPos = (histPos + 1) & (kTaps - 1);
    const float ceilTarget = ceilLin * 0.977237f; // 0.2 dB margin for the 4x grid's residual under-read
    req[(std::size_t) pos] = peak > ceilTarget ? ceilTarget / peak : 1.0f;
    float h = 1.0f;
    for (int k = 0; k < kWindow; ++k)
        h = std::min (h, req[(std::size_t) ((pos - k + kRing) & (kRing - 1))]);
    relState = std::min (h, relState + (1.0f - relState) * relCoeff);
    held[(std::size_t) heldPos] = relState;
    heldPos = (heldPos + 1) % kSmooth;
    float sum = 0.0f;
    for (float v : held)
        sum += v;
    const float g = 1.0f - amount * (1.0f - std::min (1.0f, sum / (float) kSmooth));
    const int rd = (pos - kTpLimiterLatency + kRing) & (kRing - 1);
    for (int ch = 0; ch < numCh; ++ch)
        frame[ch] = delay[(std::size_t) ch][(std::size_t) rd] * g;
    pos = (pos + 1) & (kRing - 1);
}

namespace
{
enum class ScFilter
{
    HighPass,
    LowPass,
    Bell,
    HighShelf
};

/** 64-bit Cytomic TPT SVF coefficient designer (matched Nyquist behavior without frequency cramping). */
template <typename Coeffs>
Coeffs designScSvf (ScFilter type, double hz, double q, double gainDb, double rate)
{
    const double fc = std::min (hz, 0.49 * rate);
    double g = std::tan (std::numbers::pi * fc / rate);
    double k = 1.0 / q;
    double m0 = 1.0, m1 = 0.0, m2 = 0.0;

    if (type == ScFilter::HighPass)
    {
        m0 = 1.0;
        m1 = -k;
        m2 = -1.0;
    }
    else if (type == ScFilter::LowPass)
    {
        m0 = 0.0;
        m1 = 0.0;
        m2 = 1.0;
    }
    else if (type == ScFilter::Bell)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        k = 1.0 / (q * A);
        m0 = 1.0;
        m1 = k * (A * A - 1.0);
        m2 = 0.0;
    }
    else // HighShelf
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        g = g * std::sqrt (A);
        m0 = A * A;
        m1 = k * A * (1.0 - A);
        m2 = 1.0 - A * A;
    }

    const double a1 = 1.0 / (1.0 + g * (g + k));
    const double a2 = g * a1;
    const double a3 = g * a2;
    return { g, k, a1, a2, a3, m0, m1, m2 };
}

constexpr double kScPassQ = 0.70710678118654752; // Butterworth 2nd order

template <typename Coeffs>
double svfMagDb (const Coeffs& c, double hz, double rate)
{
    const double w = std::tan (std::numbers::pi * std::min (hz, 0.499 * rate) / rate);
    const double u = w / std::max (c.g, 1.0e-9);
    const double u2 = u * u;
    const double nr = c.m0 * (1.0 - u2) + c.m2;
    const double ni = (c.m0 * c.k + c.m1) * u;
    const double dr = 1.0 - u2;
    const double di = c.k * u;
    return 10.0 * std::log10 (std::max (1.0e-30, (nr * nr + ni * ni) / (dr * dr + di * di)));
}

inline double logCosh (double v)
{
    const double a = std::fabs (v);
    return a + std::log1p (std::exp (-2.0 * a)) - 0.6931471805599453;
}

// Drive-stage shapers f(u) (slope 1 at 0, so quiet audio passes at unity) and their antiderivatives F(u) for ADAA.
// (Tube and Transformer use the analog component models instead.)
constexpr double kDiodePos = 1.0, kDiodeNeg = 0.45;

inline double charShape (Character c, double u)
{
    switch (c)
    {
    case Character::Diode:
        return u >= 0.0 ? u / (1.0 + kDiodePos * u) : u / (1.0 - kDiodeNeg * u);
    default:
        return std::tanh (u);
    }
}

inline double charAntideriv (Character c, double u)
{
    switch (c)
    {
    case Character::Diode:
        return u >= 0.0 ? u / kDiodePos - std::log1p (kDiodePos * u) / (kDiodePos * kDiodePos)
                        : -u / kDiodeNeg - std::log1p (-kDiodeNeg * u) / (kDiodeNeg * kDiodeNeg);
    default:
        return logCosh (u);
    }
}
} // namespace

int Compressor::designSidechain (const CompParams& p, double rate, std::array<SvfCoeffs, kMaxScSections>& out)
{
    int n = 0;
    // Butterworth cascade of `order` (2, 4, 8): section k gets Q = 1 / (2 cos((2k - 1) pi / (2 order))).
    auto addPass = [&] (ScFilter type, float hz, int slope)
    {
        const int order = 2 << std::clamp (slope, 0, 2);
        for (int k = 1; k <= order / 2; ++k)
            out[(size_t) n++] = designScSvf<SvfCoeffs> (
                type, hz, 1.0 / (2.0 * std::cos ((2 * k - 1) * std::numbers::pi / (2.0 * order))), 0.0, rate);
    };
    if (p.scHpfHz > 20.5f) addPass (ScFilter::HighPass, p.scHpfHz, p.scHpfSlope);
    if (p.scLpfHz < 19500.0f && p.scLpfHz < 0.48 * rate) addPass (ScFilter::LowPass, p.scLpfHz, p.scLpfSlope);
    if (std::fabs (p.scBellDb) > 0.05f)
        out[(size_t) n++] = designScSvf<SvfCoeffs> (ScFilter::Bell, p.scBellHz, p.scBellQ, p.scBellDb, rate);
    if (std::fabs (p.scBell2Db) > 0.05f)
        out[(size_t) n++] = designScSvf<SvfCoeffs> (ScFilter::Bell, p.scBell2Hz, p.scBell2Q, p.scBell2Db, rate);
    if (std::fabs (p.scShelfDb) > 0.05f)
        out[(size_t) n++] = designScSvf<SvfCoeffs> (ScFilter::HighShelf, p.scShelfHz, kScPassQ, p.scShelfDb, rate);
    return n;
}

bool Compressor::scEqNeedsUpdate (double rate) const
{
    const auto& a = target;
    const auto& b = scDesigned;
    const auto hzTol = juce::relativeTolerance (0.001f);
    return std::fabs (rate - lastScRate) > 1.0 || !juce::approximatelyEqual (a.scHpfHz, b.scHpfHz, hzTol) ||
           !juce::approximatelyEqual (a.scLpfHz, b.scLpfHz, hzTol) || a.scHpfSlope != b.scHpfSlope ||
           a.scLpfSlope != b.scLpfSlope || !juce::approximatelyEqual (a.scBellHz, b.scBellHz, hzTol) ||
           !juce::isWithin (a.scBellDb, b.scBellDb, 0.02f) || !juce::isWithin (a.scBellQ, b.scBellQ, 0.005f) ||
           !juce::approximatelyEqual (a.scBell2Hz, b.scBell2Hz, hzTol) ||
           !juce::isWithin (a.scBell2Db, b.scBell2Db, 0.02f) || !juce::isWithin (a.scBell2Q, b.scBell2Q, 0.005f) ||
           !juce::approximatelyEqual (a.scShelfHz, b.scShelfHz, hzTol) ||
           !juce::isWithin (a.scShelfDb, b.scShelfDb, 0.02f);
}

void Compressor::updateSidechainFilters (double effectiveSr)
{
    std::array<SvfCoeffs, kMaxScSections> coeffs;
    const int n = designSidechain (target, effectiveSr, coeffs);

    const bool oldLpfActive = scDesigned.scLpfHz < 19500.0f && scDesigned.scLpfHz < 0.48 * lastScRate;
    const bool newLpfActive = target.scLpfHz < 19500.0f && target.scLpfHz < 0.48 * effectiveSr;
    const bool layoutChanged = n != scSections || target.scHpfSlope != scDesigned.scHpfSlope ||
                               target.scLpfSlope != scDesigned.scLpfSlope ||
                               (scDesigned.scHpfHz > 20.5f) != (target.scHpfHz > 20.5f) ||
                               oldLpfActive != newLpfActive ||
                               (std::fabs (scDesigned.scBellDb) > 0.05f) != (std::fabs (target.scBellDb) > 0.05f) ||
                               (std::fabs (scDesigned.scBell2Db) > 0.05f) != (std::fabs (target.scBell2Db) > 0.05f) ||
                               (std::fabs (scDesigned.scShelfDb) > 0.05f) != (std::fabs (target.scShelfDb) > 0.05f);
    for (int i = 0; i < n; ++i)
    {
        scSecL[(size_t) i].c = coeffs[(size_t) i];
        scSecR[(size_t) i].c = coeffs[(size_t) i];
        if (layoutChanged)
        {
            scSecL[(size_t) i].reset();
            scSecR[(size_t) i].reset();
        }
        for (auto& sc : surround)
        {
            sc.scSec[(size_t) i].c = coeffs[(size_t) i];
            if (layoutChanged) sc.scSec[(size_t) i].reset();
        }
    }
    scSections = n;
    scDesigned = target;
    lastScRate = effectiveSr;
    surScRate = effectiveSr;

    // The same EQ at the base rate keys the 16-band spectral ducking detector (which runs before oversampling).
    const int nBase = std::fabs (effectiveSr - sr) < 1.0 ? n : designSidechain (target, sr, specScCoeffs);
    if (std::fabs (effectiveSr - sr) < 1.0) specScCoeffs = coeffs;
    const bool baseLayoutChanged = layoutChanged || nBase != specScSections || std::fabs (specScRate - sr) > 1.0;
    for (int i = 0; i < nBase; ++i)
    {
        for (auto* f : { &specScSecL[(size_t) i], &specScSecR[(size_t) i] })
        {
            f->c = specScCoeffs[(size_t) i];
            if (baseLayoutChanged) f->reset();
        }
        for (auto& sc : surround)
        {
            sc.specScSec[(size_t) i].c = specScCoeffs[(size_t) i];
            if (baseLayoutChanged) sc.specScSec[(size_t) i].reset();
        }
    }
    specScSections = nBase;
    specScRate = sr;
}

Compressor::SidechainCurve Compressor::buildSidechainCurve (const CompParams& p, double sampleRate)
{
    SidechainCurve curve;
    curve.sampleRate = std::isfinite (sampleRate) ? std::clamp (sampleRate, 8000.0, 768000.0) : 48000.0;
    std::array<SvfCoeffs, kMaxScSections> coeffs;
    curve.count = designSidechain (p, curve.sampleRate, coeffs);
    for (int i = 0; i < curve.count; ++i)
        curve.sections[(size_t) i] = { coeffs[(size_t) i].g, coeffs[(size_t) i].k, coeffs[(size_t) i].m0,
                                       coeffs[(size_t) i].m1, coeffs[(size_t) i].m2 };
    return curve;
}

float Compressor::SidechainCurve::responseDb (double freqHz) const noexcept
{
    double db = 0.0;
    for (int i = 0; i < count; ++i)
        db += svfMagDb (sections[(size_t) i], freqHz, sampleRate);
    return (float) db;
}

float Compressor::sidechainResponseDb (const CompParams& p, double freqHz, double sampleRate)
{
    return buildSidechainCurve (p, sampleRate).responseDb (freqHz);
}

float Compressor::computeGainReductionDb (float inputDb, float thresholdDb, float ratio, float kneeDb, CompStyle style)
{
    if (ratio <= 1.0001f) return 0.0f;

    float effKnee = kneeDb;
    if (style == CompStyle::Opto)
        effKnee = std::min (60.0f, kneeDb * 1.30f + 1.5f);
    else if (style == CompStyle::Mastering)
        effKnee = std::min (60.0f, kneeDb * 1.25f);
    else if (style == CompStyle::Vca)
        effKnee = kneeDb * 0.80f;
    else if (style == CompStyle::Punch)
        effKnee = kneeDb * 0.75f;
    else if (style == CompStyle::Fet)
        effKnee = kneeDb * 0.55f;
    else if (style == CompStyle::VariMu)
        effKnee = std::min (60.0f, kneeDb * 1.5f + 4.0f);

    float slope = ratio >= 99.5f ? 1.0f : (1.0f - (1.0f / ratio));
    const float over = inputDb - thresholdDb;

    // Variable-mu: the tube's gain slope (ratio) grows with how hard it is driven, from ~45% to 100% of the set ratio.
    if (style == CompStyle::VariMu)
    {
        const float halfKnee = 0.5f * effKnee;
        const float drive = clampf ((over + halfKnee) / (18.0f + halfKnee), 0.0f, 1.0f);
        const float gr = computeGainReductionDb (inputDb, thresholdDb, ratio, effKnee, CompStyle::Clean);
        return gr * (0.45f + 0.55f * drive);
    }

    // FET feedback-like high-over limiting curve: gently approaches brickwall ceiling on hot peaks.
    if (style == CompStyle::Fet && over > 6.0f)
    {
        const float extra = std::min (0.18f, (over - 6.0f) * 0.012f) * (1.0f - slope);
        slope += extra;
    }

    if (effKnee <= 0.01f) return over > 0.0f ? slope * over : 0.0f;

    const float halfKnee = 0.5f * effKnee;
    if (over <= -halfKnee) return 0.0f;
    if (over >= halfKnee) return slope * over;

    const float x = over + halfKnee;
    return slope * (x * x) / (2.0f * effKnee);
}

float Compressor::computeGainChangeDb (float inputDb, const CompParams& p)
{
    auto kneeAmount = [&p] (float dist, float slope)
    {
        const float halfKnee = 0.5f * p.kneeDb;
        if (p.kneeDb <= 0.01f) return dist > 0.0f ? slope * dist : 0.0f;
        if (dist >= halfKnee) return slope * dist;
        if (dist > -halfKnee) return slope * (dist + halfKnee) * (dist + halfKnee) / (2.0f * p.kneeDb);
        return 0.0f;
    };
    const float over = inputDb - p.thresholdDb;
    const float lift = p.ratio >= 99.5f ? 1.0f : (1.0f - 1.0f / std::max (1.0f, p.ratio));
    const float floorFade = clampf ((inputDb - p.floorDb) / 12.0f, 0.0f, 1.0f);

    float g = 0.0f;
    switch (p.mode)
    {
    case CompMode::Compress:
        g = computeGainReductionDb (inputDb, p.thresholdDb, p.ratio, p.kneeDb, p.style);
        break;
    case CompMode::Expand:
        g = kneeAmount (-over, std::max (0.0f, p.ratio - 1.0f));
        break;
    case CompMode::Upward:
        g = -kneeAmount (-over, lift) * floorFade;
        break;
    case CompMode::Inflate:
        g = -kneeAmount (over, lift);
        break;
    case CompMode::Shape:
        g = computeGainReductionDb (inputDb, p.thresholdDb, p.ratio, p.kneeDb, p.style) -
            kneeAmount (-over, lift) * floorFade;
        break;
    }

    const float boostCap = std::min (p.rangeDb, 24.0f);
    const float cutCap = p.rangeDb >= 47.95f ? 120.0f : p.rangeDb;
    return clampf (g, -boostCap, cutCap);
}

float Compressor::estimateAutoMakeupDb (float thresholdDb, float ratio, float kneeDb, float refLevelDb)
{
    const float grAtRef = computeGainReductionDb (refLevelDb, thresholdDb, ratio, kneeDb, CompStyle::Clean);
    return clampf (grAtRef * 0.68f, 0.0f, 18.0f);
}

float Compressor::softClipSample (float x, float ceilingDb)
{
    const float scale = std::fabs (ceilingDb + 0.1f) < 1.0e-4f ? 1.0f : dbToLin (ceilingDb) / 0.989f;
    const float knee = 0.78f * scale;
    const float ceilVal = 0.989f * scale;
    const float span = ceilVal - knee;
    const float ax = std::fabs (x);
    if (ax <= knee) return x;
    const float pushed = knee + span * std::tanh ((ax - knee) / span);
    return x >= 0.0f ? pushed : -pushed;
}

float Compressor::softClipAdaa (float x, ChannelEnvelope& e, float ceilingDb) noexcept
{
    const double scale = std::fabs (ceilingDb + 0.1f) < 1.0e-4f ? 1.0 : (double) dbToLin (ceilingDb) / 0.989;
    const double knee = 0.78 * scale;
    const double span = (0.989 - 0.78) * scale;
    auto antideriv = [knee, span] (double v) -> double
    {
        constexpr double ln2 = 0.6931471805599453;
        const double av = std::fabs (v);
        if (av <= knee) return 0.5 * v * v;
        const double z = (av - knee) / span;
        const double logCosh = z + std::log1p (std::exp (-2.0 * z)) - ln2;
        return knee * av - 0.5 * knee * knee + span * span * logCosh;
    };
    // Residual ADAA: only the clipped part (f(x) - x) is antialiased, so audio below the knee is passed bit-exact
    // with no half-sample delay -- it stays phase-aligned with the dry path at any Mix.
    auto& prev = e.clipPrevX;
    const double p = prev;
    prev = x;
    if (std::fabs ((double) x) <= knee && std::fabs (p) <= knee) return x;
    const double dx = (double) x - p;
    if (std::fabs (dx) > 1.0e-5) return (float) ((antideriv (x) - antideriv (p)) / dx + 0.5 * dx);
    const float m = (float) (0.5 * ((double) x + p));
    return x + (softClipSample (m, ceilingDb) - m);
}

// ---------------------------------------------------------------------------------------------------------------
// Analog component models. Each is small-signal unity gain, so colour grows with level the way hardware does.

float Compressor::gainCell (float x, float cellAmount, float c2, float c3, AnalogState& st, bool useAdaa) noexcept
{
    // Gain-cell distortion that grows with gain reduction (a FET or vari-mu tube is pushed further from its linear
    // region the more it attenuates): d(v) = a (c2 v^2 + c3 v^3), argument clamped to +-2 and continued linearly.
    const double a2 = cellAmount * c2, a3 = cellAmount * c3;
    auto d = [a2, a3] (double v)
    {
        const double c = std::clamp (v, -2.0, 2.0);
        return a2 * c * c + a3 * c * c * c;
    };
    auto D = [a2, a3, &d] (double v)
    {
        const double c = std::clamp (v, -2.0, 2.0);
        return a2 * c * c * c / 3.0 + 0.25 * a3 * c * c * c * c + d (c) * (v - c);
    };
    const double p = st.cellPrev;
    st.cellPrev = x;
    if (cellAmount <= 1.0e-4f) return x;
    if (!useAdaa) return x + (float) d (x);
    const double dx = (double) x - p;
    if (std::fabs (dx) > 1.0e-5) return x + (float) ((D (x) - D (p)) / dx);
    return x + (float) d (0.5 * ((double) x + p));
}

float Compressor::tubeStage (float x, AnalogState& st, float kT, float kPos, float kNeg, float sag,
                             bool useAdaa) const noexcept
{
    // Triode / push-pull stage: f(w) = tanh(k w) / k with a harder positive side when kPos > kNeg (grid conduction
    // -> mostly 2nd harmonic; kPos == kNeg -> push-pull, mostly 3rd). Grid conduction charges the coupling cap and
    // shifts the bias negative (recovering over ~150 ms): the stage gets more asymmetric and a touch quieter right
    // after loud hits -- the program-dependent "bloom" of tube gear.
    const double w = (double) kT * x + st.tubeBias;
    auto f = [kPos, kNeg] (double v)
    {
        const double k = v >= 0.0 ? kPos : kNeg;
        return std::tanh (k * v) / k;
    };
    auto F = [kPos, kNeg] (double v)
    {
        const double k = v >= 0.0 ? kPos : kNeg;
        return logCosh (k * v) / (k * k);
    };
    double y = 0.0;
    if (useAdaa)
    {
        const double p = st.tubePrevW, dw = w - p;
        y = std::fabs (dw) > 1.0e-6 ? (F (w) - F (p)) / dw + 0.5 * dw : w + f (0.5 * (w + p)) - 0.5 * (w + p);
    }
    else
    {
        y = f (w);
    }
    st.tubePrevW = (float) w;
    st.tubeBias = st.tubeBias * tubeRel - (w > 0.0 ? tubeCharge * sag * (float) w : 0.0f);
    return (float) ((y - st.tubeBias) / kT); // the bias offset itself is removed by the coupling-cap DC block
}

float Compressor::transformer (float x, AnalogState& st, float core, float hyst) const noexcept
{
    // Output transformer: the core flux is the (leaky) integral of the voltage, so lows push it much harder than highs.
    // The excess magnetising current (core saturation + a small hysteresis loop) drops across the source impedance.
    // phi = 1 at 0 dBFS / 40 Hz.
    constexpr float hw = 0.05f; // hysteresis width (flux units)
    st.phi = st.phi * xfLeak + xfInt * x;
    st.play = clampf (st.play, st.phi - hw, st.phi + hw);
    const float h = core * (st.phi - std::tanh (st.phi)) + hyst * (st.phi - st.play);
    return x - h;
}

namespace
{
// FET attenuator circuit (1176-style topology): Vin -> Rs -> drain node; JFET from drain to ground in parallel with the
// next stage's input (Rl); gate = control voltage + k * drain voltage. Values are chosen to land in the original's
// published "< 0.5 % THD with limiting" range, not copied from a schematic.
constexpr double kFetRs = 47.0e3, kFetRl = 1.0e6;  // series resistor, next-stage load (ohms)
constexpr double kFetBeta = 1.3e-3, kFetVp = -1.5; // JFET transconductance (A/V^2), pinch-off (V)
constexpr double kFetK = 0.5 * (1.0 - 0.06); // drain-to-gate feedback: 0.5 would cancel the square-law term exactly
constexpr double kFetVfs = 0.0085;           // volts at the FET input for digital full scale
constexpr double kFetG0 = 1.0 / (1.0 + kFetRs / kFetRl);
} // namespace

float Compressor::fetAttenuator (float x, float gain) noexcept
{
    // Shichman-Hodges JFET, symmetric in drain/source: Id = beta [max(0, Vgs - Vp)^2 - max(0, Vgd - Vp)^2]
    // (covers the triode region and pinch-off on either half-wave). Small-signal conductance is 2 beta (Vc - Vp), so the
    // control voltage is set from the gain the compressor's gain computer asked for; the circuit then adds its own
    // distortion: the residual square-law term (feedback k is not exactly 0.5) and pinch-off on peaks at light GR.
    if (gain >= 0.9999f) return x; // FET biased far past pinch-off: open circuit, the divider alone (normalised out)
    const double g = std::max (1.0e-4, (double) gain);
    const double G = (1.0 / (g * kFetG0) - 1.0 - kFetRs / kFetRl) / kFetRs;
    const double vc = kFetVp + G / (2.0 * kFetBeta);
    const double vin = (double) x * kFetVfs;
    auto id = [vc] (double v, double& dId)
    {
        const double gs = std::max (0.0, vc + kFetK * v - kFetVp), gd = std::max (0.0, vc - (1.0 - kFetK) * v - kFetVp);
        dId = 2.0 * kFetBeta * (gs * kFetK + gd * (1.0 - kFetK));
        return kFetBeta * (gs * gs - gd * gd);
    };
    // KCL at the drain: (vin - v) / Rs = Id(v) + v / Rl. Monotonic in v, so Newton from the linear solution converges fast.
    double v = vin / (1.0 + kFetRs * (G + 1.0 / kFetRl));
    for (int it = 0; it < 8; ++it)
    {
        double dId = 0.0;
        const double f = (vin - v) / kFetRs - id (v, dId) - v / kFetRl;
        const double df = -1.0 / kFetRs - dId - 1.0 / kFetRl;
        const double step = f / df;
        v -= step;
        if (std::fabs (step) < 1.0e-12) break;
    }
    return (float) (v / (kFetG0 * kFetVfs));
}

float Compressor::dcBlock (float x, AnalogState& st) const noexcept
{
    const float out = x - st.dcX + dcBlockAlpha * st.dcY;
    st.dcX = x;
    st.dcY = out;
    return out;
}

float Compressor::saturateStyle (float x, float preGainX, int, ChannelEnvelope& e, CompStyle style, float grDb,
                                 bool useAdaa) noexcept
{
    if (style == CompStyle::Clean || style == CompStyle::Mastering) return x; // bit-pure digital paths

    // How hard the gain cell is working: 0 at no gain reduction, -> 1 at deep reduction.
    const float cell = grDb > 0.0f ? 1.0f - dbToLin (-grDb) : 0.0f;
    auto& st = e.colour;
    float y = x;
    switch (style)
    {
    case CompStyle::Vca: // log/antilog VCA (low, odd) -> console output transformer
        y = gainCell (y, cell, 0.0f, -0.020f, st, useAdaa);
        y = transformer (y, st, 0.040f, 0.0020f);
        break;
    case CompStyle::Punch: // hotter VCA bus amp -> transformer
        y = gainCell (y, cell, 0.004f, -0.028f, st, useAdaa);
        y = transformer (y, st, 0.050f, 0.0020f);
        break;
    case CompStyle::Opto: // the light-dependent resistor is linear: colour comes from the triode make-up stage + iron
        y = tubeStage (y, st, 0.30f, 1.6f, 0.7f, 0.30f, useAdaa);
        y = transformer (y, st, 0.050f, 0.0025f);
        break;
    case CompStyle::Fet: // FET attenuator circuit (solved per sample) -> class-A line amp -> transformer
        // The attenuator circuit replaces the plain gain multiply using pre-gain audio (avoids 0/0 underflow).
        if (grDb > 0.0f)
        {
            const float g = dbToLin (-grDb);
            if (g >= 1.0e-4f)
                y = fetAttenuator (preGainX, g);
            else
                y = fetAttenuator (preGainX, 1.0e-4f) * (g / 1.0e-4f);
        }
        y = tubeStage (y, st, 0.15f, 1.3f, 0.9f, 0.10f, useAdaa);
        y = transformer (y, st, 0.060f, 0.0025f);
        break;
    case CompStyle::VariMu: // remote-cutoff tube cell (odd, strong with GR) -> push-pull output stage -> iron
        y = gainCell (y, cell, 0.008f, -0.250f, st, useAdaa);
        y = tubeStage (y, st, 0.30f, 1.0f, 1.0f, 0.0f, useAdaa); // push-pull: both halves sag alike, no asymmetry
        y = transformer (y, st, 0.070f, 0.0030f);
        break;
    default:
        break;
    }
    return dcBlock (y, st);
}

float Compressor::driveStage (float x, ChannelEnvelope& e, bool useAdaa) noexcept
{
    if (driveK <= 0.0f)
    {
        e.drivePrevU = 0.0f;
        e.driveAn = {};
        return x;
    }
    const Character ch = target.character;
    const double k = driveK;
    const double u = k * (double) x;
    double yu = 0.0;
    if (ch == Character::Transformer)
    {
        // Same iron model as the styles, driven hard: lows saturate the core, highs pass clean.
        yu = transformer ((float) u, e.driveAn, 0.25f, 0.004f);
    }
    else if (ch == Character::Tube)
    {
        // Triode with grid conduction and bias sag (unity small-signal gain in the scaled domain).
        yu = tubeStage ((float) u, e.driveAn, 1.0f, 1.6f, 0.7f, 0.35f, useAdaa);
    }
    else if (useAdaa)
    {
        // Residual ADAA in the scaled domain: quiet audio stays at unity gain and phase.
        const double p = e.drivePrevU;
        const double du = u - p;
        if (std::fabs (du) > 1.0e-6)
            yu = (charAntideriv (ch, u) - charAntideriv (ch, p)) / du + 0.5 * du;
        else
        {
            const double m = 0.5 * (u + p);
            yu = u + charShape (ch, m) - m;
        }
    }
    else
    {
        yu = charShape (ch, u);
    }
    e.drivePrevU = (float) u;

    float y = (float) (yu / k);
    if (ch != Character::Tape) y = dcBlock (y, e.driveAn);
    const float amount = std::min (1.0f, sDriveDb); // fade in over the first dB so 0 -> 0.1 dB is seamless
    return x + amount * (y - x);
}

namespace
{
// Mild perceptual tilt for internal dynamic resonance taming (external ducking uses flat bands).
constexpr float kIntTiltW[Compressor::kSpectralBands]{ 0.55f, 0.60f, 0.65f, 0.72f, 0.80f, 0.88f, 0.96f, 1.04f,
                                                       1.12f, 1.20f, 1.28f, 1.35f, 1.42f, 1.48f, 1.54f, 1.60f };
} // namespace

void Compressor::updateSpectralWeights()
{
    specWeightsFor = target;
    specWeightsValid = true;
    const float sel = target.specSelectivity;
    specPokeOffsetDb = 0.5f + 4.0f * sel; // how far a band must poke above the average before it is treated
    specEqKScale = 1.5f - sel;            // bell bandwidth: broad (0) .. narrow (1)
    for (int b = 0; b < kSpectralBands; ++b)
    {
        const float fc = (float) kSpecCenters[(std::size_t) b];
        const float tiltDb = target.specTiltDb * std::log2 (fc / 1000.0f);
        specDetWeight[(std::size_t) b] = 2.0f * std::pow (10.0f, 0.1f * tiltDb);
        // Bands outside [low, high] fade out over half an octave.
        float w = 1.0f;
        if (fc < target.specLowHz) w = clampf (1.0f - 2.0f * std::log2 (target.specLowHz / fc), 0.0f, 1.0f);
        if (fc > target.specHighHz)
            w = std::min (w, clampf (1.0f - 2.0f * std::log2 (fc / target.specHighHz), 0.0f, 1.0f));
        specCutWeight[(std::size_t) b] = w;
    }
}

void Compressor::spectralDetect (SpectralChannel& sp, double detIn, bool extSpectralDuck) noexcept
{
    // 16-band 64-bit Cytomic TPT SVF detector bank (2-pole LP / 0 dB-peak BP / 2-pole HP).
    for (int b = 0; b < kSpectralBands; ++b)
    {
        const auto bi = (std::size_t) b;
        const auto& dc = specDetCoeffs[bi];
        const double v3 = detIn - sp.detIc2[bi];
        const double v1 = dc.a1 * sp.detIc1[bi] + dc.a2 * v3;
        const double v2 = sp.detIc2[bi] + dc.a2 * sp.detIc1[bi] + dc.a3 * v3;
        sp.detIc1[bi] = 2.0 * v1 - sp.detIc1[bi];
        sp.detIc2[bi] = 2.0 * v2 - sp.detIc2[bi];
        const float bandVal = (float) (dc.m0 * detIn + dc.m1 * v1 + dc.m2 * v2);
        const float w = extSpectralDuck ? specDetWeight[bi] : specDetWeight[bi] * kIntTiltW[b];
        smoothClampSq (sp.envSq[bi], specEnvAlpha, w * bandVal * bandVal);
    }
}

float Compressor::spectralUpdateTargets (SpectralChannel& sp, bool extSpectralDuck) noexcept
{
    const float capDb = std::min (extSpectralDuck ? 24.0f : 12.0f, target.rangeDb);
    const float slope = sRatio >= 99.5f ? 1.0f : (1.0f - 1.0f / std::max (1.25f, sRatio));

    float bandDb[kSpectralBands];
    float avgDb = 0.0f;
    for (int b = 0; b < kSpectralBands; ++b)
    {
        bandDb[b] = 10.0f * std::log10 (std::max (sp.envSq[(std::size_t) b], 1.0e-12f));
        avgDb += bandDb[b];
    }
    avgDb /= (float) kSpectralBands;

    float chMaxCut = 0.0f;
    for (int b = 0; b < kSpectralBands; ++b)
    {
        const auto bi = (std::size_t) b;
        float cutDb = 0.0f;
        if (extSpectralDuck)
        {
            cutDb = computeGainReductionDb (bandDb[b], sThresholdDb, sRatio, sKneeDb, CompStyle::Clean) * sSpectral;
        }
        else
        {
            const float pokeDb = std::max (0.0f, bandDb[b] - (avgDb + specPokeOffsetDb));
            const float overThr = std::max (0.0f, bandDb[b] - (sThresholdDb - 6.0f));
            cutDb = std::min (pokeDb, overThr) * slope * sSpectral * 1.45f;
        }
        cutDb = clampf (cutDb * specCutWeight[bi], 0.0f, capDb);
        chMaxCut = std::max (chMaxCut, cutDb);
        const float tgtLin = dbToLin (-cutDb);
        const float c4 = tgtLin < sp.gainLin[bi] ? specAttC4 : specRelC4;
        sp.gainLin[bi] = c4 * sp.gainLin[bi] + (1.0f - c4) * tgtLin;

        const double G = (double) clampf (sp.gainLin[bi], 0.06f, 1.0f);
        if (G > 0.9995)
        {
            sp.eqSvf[bi].c = specUnityEqCoeffs[bi];
            continue;
        }
        const double A = std::sqrt (G);
        const double g0 = specBaseG[bi];
        if (b == 0)
        {
            const double g = g0 / std::sqrt (A);
            const double k = std::numbers::sqrt2;
            const double a1 = 1.0 / (1.0 + g * (g + k));
            sp.eqSvf[0].c = { g, k, a1, g * a1, g * g * a1, 1.0, k * (A - 1.0), A * A - 1.0 };
        }
        else if (b == kSpectralBands - 1)
        {
            const double g = g0 * std::sqrt (A);
            const double k = std::numbers::sqrt2;
            const double a1 = 1.0 / (1.0 + g * (g + k));
            sp.eqSvf[bi].c = { g, k, a1, g * a1, g * g * a1, A * A, k * A * (1.0 - A), 1.0 - A * A };
        }
        else
        {
            const double g = g0;
            const double k = kSpecBellK * (double) specEqKScale / A;
            const double a1 = 1.0 / (1.0 + g * (g + k));
            sp.eqSvf[bi].c = { g, k, a1, g * a1, g * g * a1, 1.0, k * (A * A - 1.0), 0.0 };
        }
    }
    return chMaxCut;
}

float Compressor::spectralApply (SpectralChannel& sp, float x) noexcept
{
    // Zero-latency cascaded 64-bit Cytomic TPT SVF dynamic EQ.
    double y = (double) x;
    for (auto& f : sp.eqSvf)
        y = f.process (y);
    return (float) y;
}

float Compressor::processSpectralStereo (float& xL, float& xR, float scL, float scR, bool extSpectralDuck,
                                         bool updateTargets, float& grL, float& grR) noexcept
{
    grL = 0.0f;
    grR = 0.0f;
    if (sSpectral <= 0.001f) return 0.0f;

    const StereoMode stMode = target.stereoMode;
    const bool msEncode = (stMode != StereoMode::LR);
    float sig[2]{ xL, xR };
    float sc[2]{ scL, scR };
    if (msEncode)
    {
        sig[0] = 0.5f * (xL + xR);
        sig[1] = 0.5f * (xL - xR);
        sc[0] = 0.5f * (scL + scR);
        sc[1] = 0.5f * (scL - scR);
    }

    for (int ch = 0; ch < 2; ++ch)
    {
        if ((stMode == StereoMode::MidOnly && ch == 1) || (stMode == StereoMode::SideOnly && ch == 0)) continue;
        auto& sp = specCh[ch];
        spectralDetect (sp, (double) (extSpectralDuck ? sc[ch] : sig[ch]), extSpectralDuck);
        if (updateTargets) (ch == 0 ? grL : grR) = spectralUpdateTargets (sp, extSpectralDuck);
        sig[ch] = spectralApply (sp, sig[ch]);
    }

    if (msEncode)
    {
        xL = sig[0] + sig[1];
        xR = sig[0] - sig[1];
    }
    else
    {
        xL = sig[0];
        xR = sig[1];
    }
    return std::max (grL, grR);
}

void Compressor::updateBallistics (double rate, CompStyle style)
{
    cachedRmsLengthMs = target.rmsLengthMs;
    longRmsAlpha = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * target.rmsLengthMs * rate)));
    cachedAttackMs = sAttackMs;
    cachedReleaseMs = sReleaseMs;
    cachedBallisticsRate = rate;
    cachedStyle = style;
    cachedPeakRelMs = target.peakReleaseMs;
    cachedRmsRelMs = target.rmsReleaseMs;

    const float attScale = style == CompStyle::Fet      ? 0.22f
                           : style == CompStyle::Opto   ? 1.35f
                           : style == CompStyle::VariMu ? 1.60f
                           : style == CompStyle::Punch  ? 1.15f
                                                        : 1.0f;
    const float relScale = style == CompStyle::Fet ? 0.72f : style == CompStyle::VariMu ? 1.30f : 1.0f;
    const float slowRelMs = style == CompStyle::Opto     ? std::max (900.0f, sReleaseMs * 5.0f)
                            : style == CompStyle::VariMu ? std::max (600.0f, sReleaseMs * 4.0f)
                                                         : sReleaseMs * 3.5f;

    attackCoeff = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * std::max (0.01f, sAttackMs * attScale) * rate)));
    releaseCoeff = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * sReleaseMs * relScale * rate)));
    slowAttackCoeff = std::exp (-1.0f / std::max (1.0f, (float) (0.025 * rate)));
    slowReleaseCoeff = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * slowRelMs * rate)));
    tailReleaseCoeff = std::exp (-1.0f / std::max (1.0f, (float) (2.500 * rate)));
    // Peak (fast) / RMS (slow) release stages of the crest-switched release: set directly, or derived from Release.
    const float peakRelMs = target.peakReleaseMs >= 1.0f ? target.peakReleaseMs : std::max (8.0f, sReleaseMs * 0.35f);
    const float mastRmsMs = target.rmsReleaseMs >= 1.0f ? target.rmsReleaseMs : std::max (200.0f, sReleaseMs * 2.2f);
    const float autoRmsMs = target.rmsReleaseMs >= 1.0f ? target.rmsReleaseMs : std::max (380.0f, sReleaseMs * 5.5f);
    mastFastRelCoeff = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * peakRelMs * rate)));
    mastSlowRelCoeff = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * mastRmsMs * rate)));
    autoFastRelCoeff = mastFastRelCoeff;
    autoSlowRelCoeff = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * autoRmsMs * rate)));
    detReleaseAlpha = std::exp (-1.0f / std::max (1.0f, (float) (0.0025 * rate)));
    const double rmsWinSec = style == CompStyle::Opto ? 0.012 : style == CompStyle::VariMu ? 0.010 : 0.005;
    rmsAlpha = std::exp (-1.0f / std::max (1.0f, (float) (rmsWinSec * rate)));

    const double safeRate = std::max (8000.0, rate);
    dcBlockAlpha = (float) std::exp (-2.0 * std::numbers::pi * 5.0 / safeRate);
    optoDetAlpha = (float) std::exp (-2.0 * std::numbers::pi * 1200.0 / safeRate);
    punchOnsetInc = 1.0f / std::max (1.0f, (float) (0.0015 * safeRate));
    punchOnsetDecay = (float) std::exp (-1.0 / std::max (1.0, 0.040 * safeRate));
    const float optoScale = (float) (48000.0 / safeRate);
    optoChargeUp = 0.0004f * optoScale;
    optoChargeDown = -0.00015f * optoScale;
    autoChargeUp = (float) (1.0 - std::exp (-1.0 / std::max (1.0, 0.065 * safeRate)));
    autoChargeFast = (float) (1.0 - std::exp (-1.0 / std::max (1.0, 0.015 * safeRate)));
    autoChargeIdle = (float) std::exp (-1.0 / std::max (1.0, 0.350 * safeRate));
    mastSideHpAlpha = (float) std::exp (-2.0 * std::numbers::pi * 120.0 / safeRate);
    xfLeak = (float) std::exp (-2.0 * std::numbers::pi * 3.0 / safeRate); // flux integrator leak (3 Hz)
    xfInt = (float) (2.0 * std::numbers::pi * 40.0 / safeRate);           // phi = 1 at 0 dBFS, 40 Hz
    tubeRel = (float) std::exp (-1.0 / (0.150 * safeRate));               // grid-leak bias recovery
    tubeCharge = (float) (1.0 - std::exp (-1.0 / (0.0005 * safeRate)));   // grid conduction charging
    // Spectral control loop updates every 4 base-rate samples.
    const float specAttC = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * std::max (0.1f, sAttackMs) * sr)));
    const float specRelC = std::exp (-1.0f / std::max (1.0f, (float) (0.001 * std::max (5.0f, sReleaseMs) * sr)));
    specAttC4 = specAttC * specAttC * specAttC * specAttC;
    specRelC4 = specRelC * specRelC * specRelC * specRelC;
}

void Compressor::smoothSampleParams (float c, float oneMinusC, float targetActive) noexcept
{
    sThresholdDb = c * sThresholdDb + oneMinusC * target.thresholdDb;
    sRatio = c * sRatio + oneMinusC * target.ratio;
    sAttackMs = c * sAttackMs + oneMinusC * target.attackMs;
    sReleaseMs = c * sReleaseMs + oneMinusC * target.releaseMs;
    sKneeDb = c * sKneeDb + oneMinusC * target.kneeDb;
    sInputGainDb = c * sInputGainDb + oneMinusC * target.inputGainDb;
    sMakeupDb = c * sMakeupDb + oneMinusC * target.makeupDb;
    sOutputGainDb = c * sOutputGainDb + oneMinusC * target.outputGainDb;
    sClipCeilingDb = c * sClipCeilingDb + oneMinusC * target.clipCeilingDb;
    sMix = c * sMix + oneMinusC * target.mix;
    sStereoLink = c * sStereoLink + oneMinusC * target.stereoLink;
    sSpectral = c * sSpectral + oneMinusC * target.spectral;
    sBypassMix = c * sBypassMix + oneMinusC * targetActive;
    sDriveDb = c * sDriveDb + oneMinusC * target.driveDb;
    driveK = sDriveDb > 0.001f ? 0.25f * dbToLin (sDriveDb) : 0.0f;
}

void Compressor::stepLufsServo (double pIn, double pCp, float compPeak, bool useExt, double lufsAlpha, float peakDecay,
                                float trimSmooth, double& inPow, double& compPow, bool& seeded,
                                float& recentPeak) noexcept
{
    if (target.listen != ListenMode::Output) return;
    if (target.autoLufsMatch && !useExt)
    {
        recentPeak = std::max (compPeak, recentPeak * peakDecay);
        if (pIn > 6.3e-6) // > -52 LUFS gate
        {
            if (!seeded)
            {
                inPow = pIn;
                compPow = std::max (pCp, 1.0e-9);
                seeded = true;
            }
            else
            {
                inPow = lufsAlpha * inPow + (1.0 - lufsAlpha) * pIn;
                compPow = lufsAlpha * compPow + (1.0 - lufsAlpha) * std::max (pCp, 1.0e-9);
            }
            float desiredDb = (float) (10.0 * std::log10 ((inPow + 1.0e-9) / (compPow + 1.0e-9)));
            const float clipHead = target.softClip ? (sClipCeilingDb + 1.9f) : -0.4f;
            desiredDb = clampf (std::min (desiredDb, std::max (0.0f, clipHead - linToDb (recentPeak))), -6.0f, 18.0f);
            lufsTrimDb = trimSmooth * lufsTrimDb + (1.0f - trimSmooth) * desiredDb;
        }
    }
    else
    {
        lufsTrimDb = trimSmooth * lufsTrimDb;
    }
}

float Compressor::computeDynamicGrSample (int, ChannelEnvelope& e, float detDb, float rmsLin, const CompParams& curve,
                                          int holdSamples, bool fbActive, float fbSlopeScale) noexcept
{
    const CompStyle style = curve.style;
    const CompMode mode = curve.mode;
    float rawGr = computeGainChangeDb (detDb, curve);
    if (fbActive && rawGr > 0.0f)
    {
        const float cutCap = curve.rangeDb >= 47.95f ? 48.0f : curve.rangeDb;
        rawGr = std::min (cutCap, rawGr * fbSlopeScale);
    }

    const bool expanding = mode == CompMode::Expand || mode == CompMode::Inflate;
    const bool attackPhase = expanding ? rawGr < e.fastGrDb : rawGr > e.fastGrDb;

    // Punch topology: brief S-curve transient onset hold-off (~1.5 ms) so crisp attacks crack through before clamping.
    float effAttack = attackCoeff;
    if (style == CompStyle::Punch)
    {
        if (attackPhase && std::fabs (rawGr - e.fastGrDb) > 1.5f)
        {
            e.punchOnset = std::min (1.0f, e.punchOnset + punchOnsetInc);
            const float s = e.punchOnset * e.punchOnset;
            effAttack = 1.0f - (1.0f - attackCoeff) * (0.12f + 0.88f * s);
        }
        else
        {
            e.punchOnset *= punchOnsetDecay;
        }
    }

    const bool masteringAuto = (style == CompStyle::Mastering);
    const float fastRel = target.autoRelease ? autoFastRelCoeff : masteringAuto ? mastFastRelCoeff : releaseCoeff;
    const float slowRel = target.autoRelease ? autoSlowRelCoeff : masteringAuto ? mastSlowRelCoeff : slowReleaseCoeff;

    if (attackPhase)
    {
        e.fastGrDb = effAttack * e.fastGrDb + (1.0f - effAttack) * rawGr;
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

    if (style == CompStyle::Opto)
    {
        const bool tailAtt = expanding ? rawGr < e.optoTailGrDb : rawGr > e.optoTailGrDb;
        if (tailAtt)
            e.optoTailGrDb = slowAttackCoeff * e.optoTailGrDb + (1.0f - slowAttackCoeff) * rawGr;
        else if (e.holdLeft <= 0)
            e.optoTailGrDb = tailReleaseCoeff * e.optoTailGrDb + (1.0f - tailReleaseCoeff) * rawGr;
    }

    if (target.autoRelease || masteringAuto)
    {
        if (std::fabs (rawGr) > 0.5f)
        {
            const float crestRatio = (e.peakHold + 1.0e-5f) / (rmsLin + 1.0e-5f);
            if (crestRatio > crestThresholdLin)
                e.autoRelCharge += autoChargeFast * (0.06f - e.autoRelCharge);
            else
                e.autoRelCharge += autoChargeUp * (0.82f - e.autoRelCharge);
        }
        else
        {
            e.autoRelCharge *= autoChargeIdle;
        }
        e.autoRelCharge = clampf (e.autoRelCharge, 0.0f, 0.85f);
        return (1.0f - e.autoRelCharge) * e.fastGrDb + e.autoRelCharge * e.slowGrDb;
    }

    if (style == CompStyle::Opto)
    {
        // 3-stage optical T4B memory cell: fast + slow + long 2.5 s tail under sustained compression.
        const float charge = std::fabs (rawGr) > 1.0f ? optoChargeUp : optoChargeDown;
        e.optoMemory = clampf (e.optoMemory + charge, 0.15f, 0.46f);
        const float fastSlow = (1.0f - e.optoMemory) * e.fastGrDb + e.optoMemory * e.slowGrDb;
        const float tailMix = clampf ((e.optoMemory - 0.15f) * 0.80f, 0.0f, 0.25f);
        return (1.0f - tailMix) * fastSlow + tailMix * e.optoTailGrDb;
    }

    if (style == CompStyle::VariMu) return 0.72f * e.fastGrDb + 0.28f * e.slowGrDb; // slow tube bloom

    return 0.86f * e.fastGrDb + 0.14f * e.slowGrDb;
}

void Compressor::processSingleSampleAtRate (float dryL, float dryR, float scInL, float scInR, double rate, float makeupLin,
                                            bool applyPostDrive, float& rawCompL, float& rawCompR, float& wetL,
                                            float& wetR, float& detDbOut, float& grDbOutL, float& grDbOutR,
                                            float& scOutL, float& scOutR, bool extDuckSpectralActive)
{
    const CompStyle style = target.style;
    const CompMode mode = target.mode;
    const StereoMode stMode = target.stereoMode;
    const bool msEncode = (stMode != StereoMode::LR);

    if (scEqNeedsUpdate (rate)) updateSidechainFilters (rate);

    if (msEncode)
    {
        const float m = 0.5f * (dryL + dryR), s = 0.5f * (dryL - dryR);
        dryL = m;
        dryR = s;
        const float sm = 0.5f * (scInL + scInR), ss = 0.5f * (scInL - scInR);
        scInL = sm;
        scInR = ss;
    }

    if (std::fabs (sAttackMs - cachedAttackMs) > 0.02f || std::fabs (sReleaseMs - cachedReleaseMs) > 0.1f ||
        std::fabs (rate - cachedBallisticsRate) > 1.0 || style != cachedStyle ||
        target.rmsLengthMs != cachedRmsLengthMs || target.peakReleaseMs != cachedPeakRelMs ||
        target.rmsReleaseMs != cachedRmsRelMs)
    {
        updateBallistics (rate, style);
    }

    // 1. Positive lookahead delays main audio; negative lookahead delays sidechain instead.
    const int osFactor = 1 << target.oversamplingOrder;
    const int lookSamples = activeLookaheadSamplesBase * osFactor;
    const int negLookSamples = activeNegLookaheadSamplesBase * osFactor;
    float delayedL = dryL, delayedR = dryR;
    if (lookSamples > 0)
    {
        lookDelayL[(std::size_t) lookWritePos] = dryL;
        lookDelayR[(std::size_t) lookWritePos] = dryR;
        const int readPos = (lookWritePos - lookSamples) & lookDelayMask;
        delayedL = lookDelayL[(std::size_t) readPos];
        delayedR = lookDelayR[(std::size_t) readPos];
    }
    if (negLookSamples > 0)
    {
        scLookDelayL[(std::size_t) lookWritePos] = scInL;
        scLookDelayR[(std::size_t) lookWritePos] = scInR;
        const int readPos = (lookWritePos - negLookSamples) & lookDelayMask;
        scInL = scLookDelayL[(std::size_t) readPos];
        scInR = scLookDelayR[(std::size_t) readPos];
    }
    if (lookSamples > 0 || negLookSamples > 0) lookWritePos = (lookWritePos + 1) & lookDelayMask;

    // True Feedback topology: feed 85% z^-1 compressed output (+ 15% transient feedforward) into detector.
    const bool fbActive = target.feedback && !target.extSidechain && !target.midiSidechain &&
                          (mode == CompMode::Compress || mode == CompMode::Shape);
    if (fbActive)
    {
        scInL = 0.85f * env[0].fbPrevOut + 0.15f * scInL;
        scInR = 0.85f * env[1].fbPrevOut + 0.15f * scInR;
    }

    // 2. 64-bit SVF Sidechain EQ: HPF -> LPF -> bell -> bell 2 -> high shelf. A MIDI trigger is a held DC
    //    gate, not audio: filtering it (an HPF especially) would turn held notes into clicks, so it skips the EQ.
    double scLd = (double) scInL, scRd = (double) scInR;
    if (!midiKeyActive)
        for (int i = 0; i < scSections; ++i)
        {
            scLd = scSecL[(size_t) i].process (scLd);
            scRd = scSecR[(size_t) i].process (scRd);
        }
    float scL = (float) scLd, scR = (float) scRd;

    // Mastering style: 120 Hz HPF on stereo difference signal keeps off-center bass out of the detector.
    if (style == CompStyle::Mastering && stMode == StereoMode::LR)
    {
        const float diff = 0.5f * (scL - scR);
        mastSideHpState += (1.0f - mastSideHpAlpha) * (diff - mastSideHpState);
        const float hpDiff = diff - mastSideHpState;
        const float mid = 0.5f * (scL + scR);
        scL = mid + hpDiff;
        scR = mid - hpDiff;
    }

    if (target.scGainDb != 0.0f)
    {
        const float g = dbToLin (target.scGainDb);
        scL *= g;
        scR *= g;
    }
    const float scCh[2]{ scL, scR };
    if (stMode == StereoMode::MidOnly)
    {
        scOutL = scL;
        scOutR = scL;
    }
    else if (stMode == StereoMode::SideOnly)
    {
        scOutL = scR;
        scOutR = -scR;
    }
    else if (msEncode)
    {
        scOutL = scL + scR;
        scOutR = scL - scR;
    }
    else
    {
        scOutL = scL;
        scOutR = scR;
    }

    // 3. Per-channel level detection
    float detLin[2], rmsCh[2];
    for (int ch = 0; ch < 2; ++ch)
    {
        auto& e = env[ch];
        float xDet = scCh[ch];
        if (style == CompStyle::Opto)
        {
            // Gentle +2.5 dB HF photocell sensitivity above ~1.2 kHz.
            e.optoDetLp += (1.0f - optoDetAlpha) * (xDet - e.optoDetLp);
            xDet = xDet + 0.33f * (xDet - e.optoDetLp);
        }
        const float absX = std::fabs (xDet);
        e.peakHold = updatePeakHold (e.peakHold, absX, detReleaseAlpha);
        smoothClampSq (e.rmsSq, rmsAlpha, 2.0f * xDet * xDet);
        const float rmsLin = std::sqrt (e.rmsSq);
        rmsCh[ch] = rmsLin;

        if (style == CompStyle::Opto)
            detLin[ch] = 0.35f * e.peakHold + 0.65f * rmsLin;
        else if (style == CompStyle::VariMu)
            detLin[ch] = 0.30f * e.peakHold + 0.70f * rmsLin;
        else if (style == CompStyle::Clean || style == CompStyle::Mastering)
            detLin[ch] = 0.65f * e.peakHold + 0.35f * rmsLin;
        else
            detLin[ch] = e.peakHold;

        if (target.rmsMix > 0.0f)
        {
            smoothClampSq (e.longRmsSq, longRmsAlpha, 2.0f * scCh[ch] * scCh[ch]);
            detLin[ch] = (1.0f - target.rmsMix) * detLin[ch] + target.rmsMix * std::sqrt (e.longRmsSq);
        }
    }

    const float linkAmt = (stMode == StereoMode::MidOnly || stMode == StereoMode::SideOnly) ? 0.0f : sStereoLink;
    const float linkedLin = std::max (detLin[0], detLin[1]);
    const float effLinL = linkAmt * linkedLin + (1.0f - linkAmt) * detLin[0];
    const float effLinR = linkAmt * linkedLin + (1.0f - linkAmt) * detLin[1];
    const float detDb[2]{ linToDb (effLinL), linToDb (effLinR) };
    detDbOut = stMode == StereoMode::MidOnly    ? detDb[0]
               : stMode == StereoMode::SideOnly ? detDb[1]
                                                : std::max (detDb[0], detDb[1]);

    // 4. Gain computer + style / Auto-Release / Feedback ballistics per channel
    CompParams curve = target;
    curve.thresholdDb = sThresholdDb;
    curve.ratio = sRatio;
    curve.kneeDb = sKneeDb;
    const int holdSamples = (int) (target.holdMs * 0.001 * rate);
    const float effRatioSlope = sRatio >= 99.5f ? 1.0f : (1.0f - 1.0f / std::max (1.001f, sRatio));
    const float fbSlopeScale = fbActive ? 1.0f / std::max (0.08f, 1.0f - 0.85f * effRatioSlope) : 1.0f;

    float grCh[2]{ 0.0f, 0.0f };
    for (int ch = 0; ch < 2; ++ch)
    {
        if ((stMode == StereoMode::MidOnly && ch == 1) || (stMode == StereoMode::SideOnly && ch == 0))
        {
            env[ch].fastGrDb = 0.0f;
            env[ch].slowGrDb = 0.0f;
            env[ch].optoTailGrDb = 0.0f;
            continue;
        }
        grCh[ch] =
            computeDynamicGrSample (ch, env[ch], detDb[ch], rmsCh[ch], curve, holdSamples, fbActive, fbSlopeScale);
        if (extDuckSpectralActive) grCh[ch] *= (1.0f - sSpectral);
    }

    // 5. Optional pre-compressor Drive, broadband gain + ADAA analog saturation (residual ADAA keeps the dry
    //    signal phase-aligned, so it runs at 1x for every Mix setting).
    const bool useAdaa = (target.oversamplingOrder == 0);
    if (target.drivePre)
    {
        if (stMode != StereoMode::SideOnly) delayedL = driveStage (delayedL, env[0], useAdaa);
        if (stMode != StereoMode::MidOnly) delayedR = driveStage (delayedR, env[1], useAdaa);
    }
    const float compL = delayedL * dbToLin (-grCh[0]);
    const float compR = delayedR * dbToLin (-grCh[1]);

    env[0].fbPrevOut = clampf (compL, -4.0f, 4.0f);
    env[1].fbPrevOut = clampf (compR, -4.0f, 4.0f);

    grDbOutL = grCh[0];
    grDbOutR = grCh[1];

    const float styleL =
        stMode == StereoMode::SideOnly ? delayedL : saturateStyle (compL, delayedL, 0, env[0], style, grCh[0], useAdaa);
    const float styleR =
        stMode == StereoMode::MidOnly ? delayedR : saturateStyle (compR, delayedR, 1, env[1], style, grCh[1], useAdaa);

    if (msEncode)
    {
        rawCompL = styleL + styleR;
        rawCompR = styleL - styleR;
    }
    else
    {
        rawCompL = styleL;
        rawCompR = styleR;
    }

    float outChL = stMode == StereoMode::SideOnly ? styleL : styleL * makeupLin;
    float outChR = stMode == StereoMode::MidOnly ? styleR : styleR * makeupLin;
    if (applyPostDrive)
    {
        if (stMode != StereoMode::SideOnly) outChL = driveStage (outChL, env[0], useAdaa);
        if (stMode != StereoMode::MidOnly) outChR = driveStage (outChR, env[1], useAdaa);
    }

    if (msEncode)
    {
        wetL = outChL + outChR;
        wetR = outChL - outChR;
    }
    else
    {
        wetL = outChL;
        wetR = outChR;
    }
}

BlockMeters Compressor::process (float* left, float* right, std::size_t numSamples, const float* extScLeft,
                                 const float* extScRight)
{
    BlockMeters m{};
    if (numSamples == 0 || left == nullptr) return m;
    lastUsedSurround = false;

    const float c = paramSmoothCoeff;
    const float oneMinusC = 1.0f - c;
    const float targetActive = target.bypass ? 0.0f : 1.0f;
    const int osOrder = target.oversamplingOrder;
    const double osRate = sr * (double) (1 << osOrder);
    if (scEqNeedsUpdate (osRate)) updateSidechainFilters (osRate);

    const bool tpOn = target.softClip && target.truePeakCeiling;
    const int totalDryDelay = latencySamples() - (tpOn ? kTpLimiterLatency : 0); // the limiter delays dry and wet alike
    midiKeyActive = target.midiSidechain && extScLeft != nullptr;
    const bool useExtBlock = (target.extSidechain || target.midiSidechain) && extScLeft != nullptr;

    const bool lookActive = activeLookaheadSamplesBase > 0;
    const bool scLookActive = activeNegLookaheadSamplesBase > 0;
    const bool dryDelayActive = totalDryDelay > 0;
    const bool extScOsActive = useExtBlock && osOrder > 0;
    if (lookActive && !prevLookActive)
    {
        std::fill (lookDelayL.begin(), lookDelayL.end(), 0.0f);
        std::fill (lookDelayR.begin(), lookDelayR.end(), 0.0f);
    }
    if (scLookActive && !prevScLookActive)
    {
        std::fill (scLookDelayL.begin(), scLookDelayL.end(), 0.0f);
        std::fill (scLookDelayR.begin(), scLookDelayR.end(), 0.0f);
    }
    if (dryDelayActive && !prevDryDelayActive) dryAlign.reset();
    dryAlign.setDelay ((float) totalDryDelay);
    if (tpOn && !prevTpActive) tpLimiter.reset();
    if (extScOsActive && !prevExtScOsActive) scOversampler.reset();
    prevLookActive = lookActive;
    prevScLookActive = scLookActive;
    prevDryDelayActive = dryDelayActive;
    prevTpActive = tpOn;
    prevExtScOsActive = extScOsActive;

    const double lufsAlpha = std::exp (-1.0 / (0.90 * sr));
    const double outLufsAlpha = std::exp (-1.0 / (0.40 * sr)); // 400 ms short-term BS.1770 loudness meter
    const float peakDecay = std::exp (-1.0f / (float) (0.60 * sr));
    const float trimSmooth = std::exp (-1.0f / (float) (0.35 * sr));

    float inPeakL = 0.0f, inPeakR = 0.0f, outPeakL = 0.0f, outPeakR = 0.0f;
    float detPeakDb = -100.0f, maxGrDb = 0.0f, maxGrDbL = 0.0f, maxGrDbR = 0.0f;
    float truePeak = 0.0f;

    for (std::size_t i = 0; i < numSamples; ++i)
    {
        smoothSampleParams (c, oneMinusC, targetActive);
        if (std::fabs (sAttackMs - cachedAttackMs) > 0.02f || std::fabs (sReleaseMs - cachedReleaseMs) > 0.1f ||
            std::fabs (osRate - cachedBallisticsRate) > 1.0 || target.style != cachedStyle ||
            target.rmsLengthMs != cachedRmsLengthMs || target.peakReleaseMs != cachedPeakRelMs ||
            target.rmsReleaseMs != cachedRmsRelMs)
            updateBallistics (osRate, target.style);

        const float rawInL = sanitizeSample (left[i]);
        const float rawInR = right != nullptr ? sanitizeSample (right[i]) : rawInL;
        const float inGainLin = std::fabs (sInputGainDb) < 1.0e-4f ? 1.0f : dbToLin (sInputGainDb);
        const float inL = rawInL * inGainLin;
        const float inR = rawInR * inGainLin;
        inPeakL = std::max (inPeakL, std::fabs (inL));
        inPeakR = std::max (inPeakR, std::fabs (inR));

        const bool useExt = (target.extSidechain || target.midiSidechain) && extScLeft != nullptr;
        const float scBaseL = useExt ? sanitizeSample (extScLeft[i]) : inL;
        const float scBaseR = useExt ? (extScRight != nullptr ? sanitizeSample (extScRight[i]) : scBaseL) : inR;
        const bool spectralActive = sSpectral > 0.001f;
        const bool extDuckSpectral = (target.extSidechain && !target.midiSidechain && extScLeft != nullptr && spectralActive);

        // 16-band zero-latency complementary spectral taming / external-sidechain spectral ducking at 1x base rate.
        // Ducking listens to the external key through the same sidechain EQ and gain as the broadband detector.
        float procInL = inL, procInR = inR;
        const bool updateSpec = (specControlCounter++ & 3) == 0;
        if (spectralActive)
        {
            if (target.stereoMode != prevSpecStereoMode)
            {
                if (target.stereoMode == StereoMode::MidOnly) specCh[1].reset (specUnityEqCoeffs);
                if (target.stereoMode == StereoMode::SideOnly) specCh[0].reset (specUnityEqCoeffs);
                prevSpecStereoMode = target.stereoMode;
            }
            float keyL = scBaseL, keyR = scBaseR;
            if (extDuckSpectral)
            {
                double kl = (double) keyL, kr = (double) keyR;
                for (int s = 0; s < specScSections; ++s)
                {
                    kl = specScSecL[(size_t) s].process (kl);
                    kr = specScSecR[(size_t) s].process (kr);
                }
                const float g = target.scGainDb != 0.0f ? dbToLin (target.scGainDb) : 1.0f;
                keyL = (float) kl * g;
                keyR = (float) kr * g;
            }
            float sgL = cachedSpecGr[0], sgR = cachedSpecGr[1];
            processSpectralStereo (procInL, procInR, keyL, keyR, extDuckSpectral, updateSpec, sgL, sgR);
            if (updateSpec)
            {
                cachedSpecGr[0] = sgL;
                cachedSpecGr[1] = sgR;
            }
        }
        else
        {
            if (prevSpectralActive)
            {
                specCh[0].reset (specUnityEqCoeffs);
                specCh[1].reset (specUnityEqCoeffs);
            }
            cachedSpecGr = { 0.0f, 0.0f };
        }
        prevSpectralActive = spectralActive;
        const float scInL = useExt ? scBaseL : procInL;
        const float scInR = useExt ? scBaseR : procInR;

        // Delay raw input by the processing latency so Bypass stays unity and Mix/Delta stay phase-aligned.
        float alignedRawL = rawInL, alignedRawR = rawInR;
        if (totalDryDelay > 0)
        {
            dryAlign.pushSample (0, rawInL);
            dryAlign.pushSample (1, rawInR);
            alignedRawL = dryAlign.popSample (0);
            alignedRawR = dryAlign.popSample (1);
        }
        float alignedDryL = alignedRawL * inGainLin;
        float alignedDryR = alignedRawR * inGainLin;
        const bool minPh = target.minPhaseOs;
        const bool delta = target.listen == ListenMode::Delta;
        const bool dryOsNeeded =
            minPh && osOrder > 0 && (sMix < 0.9999f || delta || target.bypass || sBypassMix < 0.9999f);
        if (dryOsNeeded && !prevDryOsActive) dryAlignOs.reset();
        prevDryOsActive = dryOsNeeded;
        if (dryOsNeeded)
        {
            alignedDryL = dryAlignOs.passThrough (0, osOrder, alignedDryL, true);
            alignedDryR = dryAlignOs.passThrough (1, osOrder, alignedDryR, true);
        }

        float rawCompL = 0.0f, rawCompR = 0.0f;
        float wetL = 0.0f, wetR = 0.0f;
        float sampleDetDb = -100.0f, sampleGrL = 0.0f, sampleGrR = 0.0f;
        float scOutL = 0.0f, scOutR = 0.0f;
        const float makeupLin = delta ? 1.0f : dbToLin (sMakeupDb + lufsTrimDb);
        const bool adaa = (osOrder == 0);
        const bool applyPostDrive = !target.drivePre;

        auto applyClip = [&] (float& wL, float& wR)
        {
            if (target.softClip && !delta)
            {
                wL = adaa ? softClipAdaa (wL, env[0], sClipCeilingDb) : softClipSample (wL, sClipCeilingDb);
                wR = adaa ? softClipAdaa (wR, env[1], sClipCeilingDb) : softClipSample (wR, sClipCeilingDb);
            }
        };

        if (osOrder == 0)
        {
            processSingleSampleAtRate (procInL, procInR, scInL, scInR, sr, makeupLin, applyPostDrive, rawCompL,
                                       rawCompR, wetL, wetR, sampleDetDb, sampleGrL, sampleGrR, scOutL, scOutR,
                                       extDuckSpectral);
            applyClip (wetL, wetR);
        }
        else
        {
            constexpr int maxF = StereoOversampler::kMaxFactor;
            const int factor = 1 << osOrder;
            float upL[maxF], upR[maxF], outL[maxF], outR[maxF], scUpL[maxF], scUpR[maxF];
            oversampler.upsample (0, osOrder, procInL, upL, minPh);
            oversampler.upsample (1, osOrder, procInR, upR, minPh);
            if (useExt)
            {
                scOversampler.upsample (0, osOrder, scInL, scUpL, minPh);
                scOversampler.upsample (1, osOrder, scInR, scUpR, minPh);
            }
            float rawCompSumL = 0.0f, rawCompSumR = 0.0f;
            const bool scListen = target.listen == ListenMode::Sidechain;
            for (int k = 0; k < factor; ++k)
            {
                float rcL = 0.0f, rcR = 0.0f, wL = 0.0f, wR = 0.0f;
                float dDb = -100.0f, gL = 0.0f, gR = 0.0f, sL = 0.0f, sR = 0.0f;
                processSingleSampleAtRate (upL[k], upR[k], useExt ? scUpL[k] : upL[k], useExt ? scUpR[k] : upR[k],
                                           osRate, makeupLin, applyPostDrive, rcL, rcR, wL, wR, dDb, gL, gR, sL, sR,
                                           extDuckSpectral);
                rawCompSumL += rcL;
                rawCompSumR += rcR;
                applyClip (wL, wR);
                outL[k] = scListen ? sL : wL;
                outR[k] = scListen ? sR : wR;
                sampleDetDb = std::max (sampleDetDb, dDb);
                if (std::fabs (gL) > std::fabs (sampleGrL)) sampleGrL = gL;
                if (std::fabs (gR) > std::fabs (sampleGrR)) sampleGrR = gR;
            }
            const float invF = 1.0f / (float) factor;
            rawCompL = rawCompSumL * invF;
            rawCompR = rawCompSumR * invF;
            const float downL = oversampler.downsample (0, osOrder, outL, minPh);
            const float downR = oversampler.downsample (1, osOrder, outR, minPh);
            if (scListen)
            {
                scOutL = downL;
                scOutR = downR;
            }
            else
            {
                wetL = downL;
                wetR = downR;
            }
        }

        const float totGrL = (sampleGrL >= 0.0f ? sampleGrL + cachedSpecGr[0] : sampleGrL) * sBypassMix;
        const float totGrR = (sampleGrR >= 0.0f ? sampleGrR + cachedSpecGr[1] : sampleGrR) * sBypassMix;
        const float totGr = std::fabs (totGrL) >= std::fabs (totGrR) ? totGrL : totGrR;

        detPeakDb = std::max (detPeakDb, sampleDetDb);
        if (std::fabs (totGr) > std::fabs (maxGrDb)) maxGrDb = totGr;
        if (std::fabs (totGrL) > std::fabs (maxGrDbL)) maxGrDbL = totGrL;
        if (std::fabs (totGrR) > std::fabs (maxGrDbR)) maxGrDbR = totGrR;

        // Closed-loop real-time BS.1770 LUFS loudness matcher (disabled when ducking via Ext Sidechain / MIDI).
        double pIn = 0.0, pCp = 0.0;
        if (target.listen == ListenMode::Output && target.autoLufsMatch && !useExt)
        {
            const float kwInL = kwInHpL.process (kwInShelfL.process (alignedDryL));
            const float kwInR = kwInHpR.process (kwInShelfR.process (alignedDryR));
            const float kwCpL = kwOutHpL.process (kwOutShelfL.process (rawCompL));
            const float kwCpR = kwOutHpR.process (kwOutShelfR.process (rawCompR));
            pIn = (double) kwInL * kwInL + (double) kwInR * kwInR;
            pCp = (double) kwCpL * kwCpL + (double) kwCpR * kwCpR;
        }
        stepLufsServo (pIn, pCp, std::max (std::fabs (rawCompL), std::fabs (rawCompR)), useExt, lufsAlpha, peakDecay,
                       trimSmooth, lufsInPower, lufsCompPower, lufsSeeded, recentCompPeak);

        const float outGainLin = std::fabs (sOutputGainDb) < 1.0e-4f ? 1.0f : dbToLin (sOutputGainDb);
        const float procL = ((1.0f - sMix) * alignedDryL + sMix * wetL) * outGainLin;
        const float procR = ((1.0f - sMix) * alignedDryR + sMix * wetR) * outGainLin;
        float finalL = (1.0f - sBypassMix) * alignedRawL + sBypassMix * procL;
        float finalR = (1.0f - sBypassMix) * alignedRawR + sBypassMix * procR;
        if (delta)
        {
            const float wetMix = sMix * sBypassMix;
            finalL = wetMix * (alignedDryL - wetL);
            finalR = wetMix * (alignedDryR - wetR);
        }
        else if (target.listen == ListenMode::Sidechain)
        {
            finalL = scOutL;
            finalR = scOutR;
        }

        if (tpOn)
        {
            float frame[2]{ finalL, finalR };
            const float amount = target.listen == ListenMode::Output ? sBypassMix : 0.0f;
            tpLimiter.process (frame, 2, dbToLin (sClipCeilingDb), tpRelCoeff, amount);
            finalL = frame[0];
            finalR = frame[1];
        }

        left[i] = finalL;
        if (right != nullptr) right[i] = finalR;

        outPeakL = std::max (outPeakL, std::fabs (finalL));
        outPeakR = std::max (outPeakR, std::fabs (finalR));
        truePeak = std::max (truePeak, std::max (tp[0].processSample (finalL), tp[1].processSample (finalR)));

        const float kwFL = kwFinalHpL.process (kwFinalShelfL.process (finalL));
        const float kwFR = kwFinalHpR.process (kwFinalShelfR.process (finalR));
        const double pOut = (double) kwFL * kwFL + (double) kwFR * kwFR;
        outLufsPower = outLufsAlpha * outLufsPower + (1.0 - outLufsAlpha) * pOut;
    }

    m.inputPeakDbL = linToDb (inPeakL);
    m.inputPeakDbR = linToDb (inPeakR);
    m.inputPeakDb = std::max (m.inputPeakDbL, m.inputPeakDbR);
    m.outputPeakDbL = linToDb (outPeakL);
    m.outputPeakDbR = linToDb (outPeakR);
    m.outputPeakDb = std::max (m.outputPeakDbL, m.outputPeakDbR);
    m.outputTruePeakDb = linToDb (truePeak);
    const float rawOutLufs = -0.691f + 10.0f * (float) std::log10 (std::max (outLufsPower, 1.0e-12));
    m.outputLufs = rawOutLufs < -69.0f ? -70.0f : rawOutLufs;
    m.detectorDb = detPeakDb;
    m.gainReductionDbL = maxGrDbL;
    m.gainReductionDbR = maxGrDbR;
    m.gainReductionDb = maxGrDb;
    m.autoLufsTrimDb = lufsTrimDb;
    return m;
}

BlockMeters Compressor::processMulti (float* const* channels, int numChannels, std::size_t numSamples,
                                      const float* const* extScChannels, int numExtScChannels, int lfeChannel)
{
    BlockMeters m{};
    if (numSamples == 0 || numChannels <= 0 || channels == nullptr) return m;
    if (numChannels <= 2)
    {
        return process (channels[0], numChannels > 1 ? channels[1] : nullptr, numSamples,
                        (numExtScChannels > 0 && extScChannels != nullptr) ? extScChannels[0] : nullptr,
                        (numExtScChannels > 1 && extScChannels != nullptr) ? extScChannels[1] : nullptr);
    }

    const int nCh = std::min (numChannels, (int) surround.size());
    if (nCh <= 0) return m;
    lastUsedSurround = true;
    const int lfe = (lfeChannel >= 0 && lfeChannel < nCh) ? lfeChannel : -1;

    const int osOrder = target.oversamplingOrder;
    const int factor = 1 << osOrder;
    const double osRate = sr * (double) factor;
    const bool minPh = target.minPhaseOs;
    const bool adaa = (osOrder == 0);

    if (scEqNeedsUpdate (osRate) || std::fabs (osRate - surScRate) > 1.0) updateSidechainFilters (osRate);

    const float c = paramSmoothCoeff;
    const float oneMinusC = 1.0f - c;
    const float targetActive = target.bypass ? 0.0f : 1.0f;
    const double lufsAlpha = std::exp (-1.0 / (0.90 * sr));
    const double outLufsAlpha = std::exp (-1.0 / (0.40 * sr));
    const float peakDecay = std::exp (-1.0f / (float) (0.60 * sr));
    const float trimSmooth = std::exp (-1.0f / (float) (0.35 * sr));
    const bool useExt =
        (target.extSidechain || target.midiSidechain) && extScChannels != nullptr && numExtScChannels > 0;
    midiKeyActive = target.midiSidechain && useExt;
    const bool fbActive = target.feedback && !target.extSidechain && !target.midiSidechain &&
                          (target.mode == CompMode::Compress || target.mode == CompMode::Shape);
    const bool delta = target.listen == ListenMode::Delta;
    const bool tpOn = target.softClip && target.truePeakCeiling;
    const int totalDryDelay = latencySamples() - (tpOn ? kTpLimiterLatency : 0);
    const int holdSamples = (int) (target.holdMs * 0.001 * osRate);
    const bool separateSc = useExt || activeLookaheadSamplesBase > 0 || activeNegLookaheadSamplesBase > 0 || fbActive;

    const bool surLookActive = activeLookaheadSamplesBase > 0;
    const bool surScLookActive = activeNegLookaheadSamplesBase > 0;
    const bool surDryDelayActive = totalDryDelay > 0;
    const bool surExtScOsActive = separateSc && factor > 1;
    if (surLookActive && !prevSurLookActive) surroundLookDelay.reset();
    surroundLookDelay.setDelay ((float) activeLookaheadSamplesBase);
    if (surScLookActive && !prevSurScLookActive) surroundScLookDelay.reset();
    surroundScLookDelay.setDelay ((float) activeNegLookaheadSamplesBase);
    if (surDryDelayActive && !prevSurDryDelayActive) surroundDryAlign.reset();
    surroundDryAlign.setDelay ((float) totalDryDelay);
    if (tpOn && !prevTpActive) tpLimiter.reset();
    if (surExtScOsActive && !prevSurExtScOsActive)
        for (auto& o : surScOs)
            o.reset();
    prevSurLookActive = surLookActive;
    prevSurScLookActive = surScLookActive;
    prevSurDryDelayActive = surDryDelayActive;
    prevTpActive = tpOn;
    prevSurExtScOsActive = surExtScOsActive;

    // BS.1770-4 / BS.2051 channel weights: LFE excluded, bed surrounds +1.5 dB, front/overhead 1.0.
    // Supported layouts: LCR (3), Quad (4: Ls/Rs at 2..3), 5.0/7.0 (Ls..Rrs at 3..6), 5.1/7.1/7.1.2 (Ls..Rrs at 4..7).
    const int firstSur = lfe >= 0 ? 4 : (nCh == 4 ? 2 : 3);
    const int lastSur = std::min (nCh - 1, lfe >= 0 ? 7 : 6);
    auto lufsWeight = [lfe, nCh, firstSur, lastSur] (int ch)
    {
        if (ch == lfe) return 0.0;
        return (nCh >= 4 && ch >= firstSur && ch <= lastSur) ? 1.41253754 : 1.0;
    };

    float inPeakAll = 0.0f, outPeakAll = 0.0f, inPeakL = 0.0f, inPeakR = 0.0f;
    float outPeakL = 0.0f, outPeakR = 0.0f, detPeakDb = -100.0f, maxGrDb = 0.0f;
    float maxGrL = 0.0f, maxGrR = 0.0f, truePeak = 0.0f;

    constexpr int maxF = StereoOversampler::kMaxFactor;
    float upMain[kMaxSurroundCh][maxF], upSc[kMaxSurroundCh][maxF], outOs[kMaxSurroundCh][maxF];

    for (std::size_t i = 0; i < numSamples; ++i)
    {
        smoothSampleParams (c, oneMinusC, targetActive);

        if (std::fabs (sAttackMs - cachedAttackMs) > 0.02f || std::fabs (sReleaseMs - cachedReleaseMs) > 0.1f ||
            std::fabs (osRate - cachedBallisticsRate) > 1.0 || target.style != cachedStyle ||
            target.rmsLengthMs != cachedRmsLengthMs || target.peakReleaseMs != cachedPeakRelMs ||
            target.rmsReleaseMs != cachedRmsRelMs)
            updateBallistics (osRate, target.style);

        const float inGainLin = std::fabs (sInputGainDb) < 1.0e-4f ? 1.0f : dbToLin (sInputGainDb);
        const float makeupLin = delta ? 1.0f : dbToLin (sMakeupDb + lufsTrimDb);
        const float outGainLin = std::fabs (sOutputGainDb) < 1.0e-4f ? 1.0f : dbToLin (sOutputGainDb);
        const float scGainLin = target.scGainDb != 0.0f ? dbToLin (target.scGainDb) : 1.0f;
        const bool specOn = sSpectral > 0.001f;
        const bool extDuck = specOn && target.extSidechain && !target.midiSidechain && useExt;
        const bool updateSpec = (specControlCounter++ & 3) == 0;

        float rawIn[kMaxSurroundCh]{};
        float specGr[kMaxSurroundCh]{};
        float mainIn[kMaxSurroundCh]{}, scIn[kMaxSurroundCh]{};

        // 1. Input, spectral (base rate), lookahead / negative lookahead (base rate)
        for (int ch = 0; ch < nCh; ++ch)
        {
            auto& sc = surround[(std::size_t) ch];
            rawIn[ch] = sanitizeSample (channels[ch][i]);
            const float inVal = rawIn[ch] * inGainLin;
            inPeakAll = std::max (inPeakAll, std::fabs (inVal));
            if (ch == 0) inPeakL = std::max (inPeakL, std::fabs (inVal));
            if (ch == 1) inPeakR = std::max (inPeakR, std::fabs (inVal));

            float scBase = inVal;
            if (useExt)
            {
                const float v = extScChannels[std::min (ch, numExtScChannels - 1)][i];
                scBase = sanitizeSample (v);
            }

            float proc = inVal;
            if (specOn)
            {
                double key = (double) (extDuck ? scBase : inVal);
                if (extDuck)
                {
                    for (int s = 0; s < specScSections; ++s)
                        key = sc.specScSec[(std::size_t) s].process (key);
                    key *= scGainLin;
                }
                spectralDetect (sc.spec, key, extDuck);
                if (updateSpec) sc.specGrCache = spectralUpdateTargets (sc.spec, extDuck);
                proc = spectralApply (sc.spec, inVal);
            }
            else
            {
                if (prevSurSpectralActive) sc.spec.reset (specUnityEqCoeffs);
                sc.specGrCache = 0.0f;
            }
            specGr[ch] = sc.specGrCache;

            float scVal = useExt ? scBase : proc;
            float delayed = proc;
            if (activeLookaheadSamplesBase > 0)
            {
                surroundLookDelay.pushSample (ch, proc);
                delayed = surroundLookDelay.popSample (ch);
            }
            if (activeNegLookaheadSamplesBase > 0)
            {
                surroundScLookDelay.pushSample (ch, scVal);
                scVal = surroundScLookDelay.popSample (ch);
            }
            mainIn[ch] = delayed;
            scIn[ch] = scVal;
        }
        prevSurSpectralActive = specOn;
        if (surLookActive)
            for (int ch = nCh; ch < (int) surround.size(); ++ch)
            {
                surroundLookDelay.pushSample (ch, 0.0f);
                (void) surroundLookDelay.popSample (ch);
            }
        if (surScLookActive)
            for (int ch = nCh; ch < (int) surround.size(); ++ch)
            {
                surroundScLookDelay.pushSample (ch, 0.0f);
                (void) surroundScLookDelay.popSample (ch);
            }

        // 2. Upsample (one stereo oversampler per channel pair)
        for (int ch = 0; ch < nCh; ++ch)
        {
            if (factor == 1)
            {
                upMain[ch][0] = mainIn[ch];
                upSc[ch][0] = scIn[ch];
                continue;
            }
            surOs[(std::size_t) (ch >> 1)].upsample (ch & 1, osOrder, mainIn[ch], upMain[ch], minPh);
            if (separateSc)
                surScOs[(std::size_t) (ch >> 1)].upsample (ch & 1, osOrder, scIn[ch], upSc[ch], minPh);
            else
                std::copy_n (upMain[ch], factor, upSc[ch]);
        }

        // 3. Detector + gain computer + saturation at the oversampled rate
        CompParams curve = target;
        curve.thresholdDb = sThresholdDb;
        curve.ratio = sRatio;
        curve.kneeDb = sKneeDb;
        const float effRatioSlope = sRatio >= 99.5f ? 1.0f : (1.0f - 1.0f / std::max (1.001f, sRatio));
        const float fbSlopeScale = fbActive ? 1.0f / std::max (0.08f, 1.0f - 0.85f * effRatioSlope) : 1.0f;

        const bool scListen = target.listen == ListenMode::Sidechain;
        float rawComp[kMaxSurroundCh]{}, grVis[kMaxSurroundCh]{};
        for (int k = 0; k < factor; ++k)
        {
            float detLin[kMaxSurroundCh]{}, rmsCh[kMaxSurroundCh]{}, scStep[kMaxSurroundCh]{};
            float maxDetLin = 0.0f;
            for (int ch = 0; ch < nCh; ++ch)
            {
                auto& sc = surround[(std::size_t) ch];
                auto& e = sc.env;
                float scVal = upSc[ch][k];
                if (fbActive) scVal = 0.85f * e.fbPrevOut + 0.15f * scVal;
                if (!midiKeyActive)
                {
                    double sd = (double) scVal;
                    for (int s = 0; s < scSections; ++s)
                        sd = sc.scSec[(std::size_t) s].process (sd);
                    scVal = (float) sd;
                }
                scVal *= scGainLin;
                scStep[ch] = scVal;

                float xDet = scVal;
                if (target.style == CompStyle::Opto)
                {
                    e.optoDetLp += (1.0f - optoDetAlpha) * (xDet - e.optoDetLp);
                    xDet = xDet + 0.33f * (xDet - e.optoDetLp);
                }
                const float absX = std::fabs (xDet);
                e.peakHold = updatePeakHold (e.peakHold, absX, detReleaseAlpha);
                smoothClampSq (e.rmsSq, rmsAlpha, 2.0f * xDet * xDet);
                rmsCh[ch] = std::sqrt (e.rmsSq);

                if (target.style == CompStyle::Opto)
                    detLin[ch] = 0.35f * e.peakHold + 0.65f * rmsCh[ch];
                else if (target.style == CompStyle::VariMu)
                    detLin[ch] = 0.30f * e.peakHold + 0.70f * rmsCh[ch];
                else if (target.style == CompStyle::Clean || target.style == CompStyle::Mastering)
                    detLin[ch] = 0.65f * e.peakHold + 0.35f * rmsCh[ch];
                else
                    detLin[ch] = e.peakHold;

                if (target.rmsMix > 0.0f)
                {
                    smoothClampSq (e.longRmsSq, longRmsAlpha, 2.0f * scVal * scVal);
                    detLin[ch] = (1.0f - target.rmsMix) * detLin[ch] + target.rmsMix * std::sqrt (e.longRmsSq);
                }
                if (ch != lfe) // sub-bass hits on the LFE must not duck dialogue and surrounds
                    maxDetLin = std::max (maxDetLin, detLin[ch]);
            }

            for (int ch = 0; ch < nCh; ++ch)
            {
                auto& sc = surround[(std::size_t) ch];
                const float link = ch == lfe ? 0.0f : sStereoLink;
                const float effLin = link * maxDetLin + (1.0f - link) * detLin[ch];
                const float dDb = linToDb (effLin);
                detPeakDb = std::max (detPeakDb, dDb);

                float gr =
                    computeDynamicGrSample (ch, sc.env, dDb, rmsCh[ch], curve, holdSamples, fbActive, fbSlopeScale);
                if (extDuck) gr *= (1.0f - sSpectral);
                float x = upMain[ch][k];
                if (target.drivePre) x = driveStage (x, sc.env, adaa);
                const float comp = x * dbToLin (-gr);
                sc.env.fbPrevOut = clampf (comp, -4.0f, 4.0f);
                if (std::fabs (gr) > std::fabs (grVis[ch])) grVis[ch] = gr;

                const float styled = saturateStyle (comp, x, ch, sc.env, target.style, gr, adaa);
                rawComp[ch] += styled;
                float wet = styled * makeupLin;
                if (!target.drivePre) wet = driveStage (wet, sc.env, adaa);
                if (target.softClip && !delta)
                    wet = adaa ? softClipAdaa (wet, sc.env, sClipCeilingDb) : softClipSample (wet, sClipCeilingDb);
                outOs[ch][k] = scListen ? scStep[ch] : wet;
            }
        }
        const float invSurFactor = 1.0f / (float) factor;
        for (int ch = 0; ch < nCh; ++ch)
            rawComp[ch] *= invSurFactor;

        // 4. Downsample, loudness match, mix / bypass / listen
        const bool surDryOsNeeded =
            minPh && osOrder > 0 && (sMix < 0.9999f || delta || target.bypass || sBypassMix < 0.9999f);
        if (surDryOsNeeded && !prevSurDryOsActive)
            for (auto& o : surDryOs)
                o.reset();
        prevSurDryOsActive = surDryOsNeeded;

        float frame[kMaxSurroundCh]{};
        double pIn = 0.0, pCp = 0.0;
        float compPeak = 0.0f;
        for (int ch = 0; ch < nCh; ++ch)
        {
            auto& sc = surround[(std::size_t) ch];
            const float wet = factor == 1
                                  ? outOs[ch][0]
                                  : surOs[(std::size_t) (ch >> 1)].downsample (ch & 1, osOrder, outOs[ch], minPh);

            float alignedRaw = rawIn[ch];
            if (totalDryDelay > 0)
            {
                surroundDryAlign.pushSample (ch, rawIn[ch]);
                alignedRaw = surroundDryAlign.popSample (ch);
            }
            float alignedDry = alignedRaw * inGainLin;
            if (surDryOsNeeded)
                alignedDry = surDryOs[(std::size_t) (ch >> 1)].passThrough (ch & 1, osOrder, alignedDry, true);

            if (target.autoLufsMatch && !useExt && target.listen == ListenMode::Output)
            {
                const double w = lufsWeight (ch);
                const float kIn = sc.kwInHp.process (sc.kwInShelf.process (alignedDry));
                const float kCp = sc.kwOutHp.process (sc.kwOutShelf.process (rawComp[ch]));
                pIn += w * (double) kIn * kIn;
                pCp += w * (double) kCp * kCp;
                compPeak = std::max (compPeak, std::fabs (rawComp[ch]));
            }

            float finalV = (1.0f - sBypassMix) * alignedRaw +
                           sBypassMix * (((1.0f - sMix) * alignedDry + sMix * wet) * outGainLin);
            if (delta)
                finalV = (sMix * sBypassMix) * (alignedDry - wet);
            else if (scListen)
                finalV = wet;
            frame[ch] = finalV;

            const float gVis = (grVis[ch] >= 0.0f ? grVis[ch] + specGr[ch] : grVis[ch]) * sBypassMix;
            if (std::fabs (gVis) > std::fabs (maxGrDb)) maxGrDb = gVis;
            if (ch == 0 && std::fabs (gVis) > std::fabs (maxGrL)) maxGrL = gVis;
            if (ch == 1 && std::fabs (gVis) > std::fabs (maxGrR)) maxGrR = gVis;
        }

        // Keep temporarily absent channels aligned with the current frame.
        if (surDryDelayActive)
            for (int ch = nCh; ch < (int) surround.size(); ++ch)
            {
                surroundDryAlign.pushSample (ch, 0.0f);
                (void) surroundDryAlign.popSample (ch);
            }

        // Closed-loop BS.1770 loudness matcher over the weighted channel sum (same servo as stereo).
        stepLufsServo (pIn, pCp, compPeak, useExt, lufsAlpha, peakDecay, trimSmooth, surLufsInPower, surLufsCompPower,
                       surLufsSeeded, surRecentCompPeak);

        if (tpOn)
            tpLimiter.process (frame, nCh, dbToLin (sClipCeilingDb), tpRelCoeff,
                               target.listen == ListenMode::Output ? sBypassMix : 0.0f);

        double kwPowerSum = 0.0;
        for (int ch = 0; ch < nCh; ++ch)
        {
            auto& sc = surround[(std::size_t) ch];
            const float finalV = frame[ch];
            channels[ch][i] = finalV;
            const float absOut = std::fabs (finalV);
            outPeakAll = std::max (outPeakAll, absOut);
            if (ch == 0) outPeakL = std::max (outPeakL, absOut);
            if (ch == 1) outPeakR = std::max (outPeakR, absOut);
            truePeak = std::max (truePeak, sc.tp.processSample (finalV));
            const float kwF = sc.kwFinalHp.process (sc.kwFinalShelf.process (finalV));
            kwPowerSum += lufsWeight (ch) * (double) kwF * kwF;
        }
        surOutLufsPower = outLufsAlpha * surOutLufsPower + (1.0 - outLufsAlpha) * kwPowerSum;
    }

    m.inputPeakDbL = linToDb (inPeakL);
    m.inputPeakDbR = linToDb (inPeakR);
    m.inputPeakDb = linToDb (inPeakAll);
    m.outputPeakDbL = linToDb (outPeakL);
    m.outputPeakDbR = linToDb (outPeakR);
    m.outputPeakDb = linToDb (outPeakAll);
    m.outputTruePeakDb = linToDb (truePeak);
    const float rawOutLufs = -0.691f + 10.0f * (float) std::log10 (std::max (surOutLufsPower, 1.0e-12));
    m.outputLufs = rawOutLufs < -69.0f ? -70.0f : rawOutLufs;
    m.detectorDb = detPeakDb;
    m.gainReductionDbL = maxGrL;
    m.gainReductionDbR = maxGrR;
    m.gainReductionDb = maxGrDb;
    m.autoLufsTrimDb = lufsTrimDb;
    return m;
}
} // namespace justcomp
