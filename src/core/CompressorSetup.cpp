#include "Compressor.h"
#include "AnalysisMath.h"
#include "CompressorMath.h"
#include "Loudness.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace justcomp
{
using analysis::clampf;
using namespace compressor_math;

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
} // namespace justcomp
