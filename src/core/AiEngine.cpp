#include "AiEngine.h"
#include "ModelWeights.h"

#include <algorithm>
#include <cmath>

namespace justcomp
{
namespace
{
inline float silu (float x) { return x / (1.0f + std::exp (-x)); }
inline float sigmoid (float x) { return 1.0f / (1.0f + std::exp (-x)); }
inline float clampf (float v, float lo, float hi) { return std::max (lo, std::min (hi, v)); }

std::array<float, model::kFeatDim> normalizeFeatures (const SignalFeatures& f)
{
    const auto raw = f.toVector();
    std::array<float, model::kFeatDim> z {};
    for (std::size_t i = 0; i < model::kFeatDim; ++i)
        z[i] = clampf ((raw[i] - model::kFeatMean[i]) / std::max (model::kFeatStd[i], 1.0e-5f), -4.0f, 4.0f);
    return z;
}

float solveThresholdForTargetGr (float refDb, float desiredGrDb, float ratio, float kneeDb, CompStyle style)
{
    if (ratio <= 1.01f || desiredGrDb <= 0.05f)
        return clampf (refDb, -46.0f, -1.0f);

    float effKnee = kneeDb;
    if (style == CompStyle::Opto) effKnee = std::min (22.0f, kneeDb * 1.30f + 1.5f);
    else if (style == CompStyle::Vca) effKnee = kneeDb * 0.80f;
    else if (style == CompStyle::Fet) effKnee = kneeDb * 0.55f;

    const float slope = 1.0f - (1.0f / ratio);
    const float halfKnee = 0.5f * effKnee;
    const float grAtKneeTop = slope * halfKnee;

    float over = 0.0f;
    if (effKnee <= 0.05f || desiredGrDb >= grAtKneeTop)
        over = desiredGrDb / slope;
    else
        over = std::sqrt (2.0f * effKnee * desiredGrDb / slope) - halfKnee;

    return clampf (refDb - over, -46.0f, -1.0f);
}

CompStyle selectStyleForSource (SourceProfile profile, const SignalFeatures& f, float intensity)
{
    if (intensity >= 1.35f && (profile == SourceProfile::Vocal || profile == SourceProfile::Drums))
        return CompStyle::Fet; // High-intensity smash -> 1176 FET grit & snap

    switch (profile)
    {
        case SourceProfile::Vocal:
            return CompStyle::Opto; // Silky T4B optical leveler + gentle 2nd harmonic warmth
        case SourceProfile::Drums:
            return CompStyle::Vca;  // Punchy console VCA snap
        case SourceProfile::Bass:
            return f.attackSharpness >= 4.8f ? CompStyle::Vca : CompStyle::Opto;
        case SourceProfile::Bus:
        case SourceProfile::Auto:
            return f.crestDb > 10.8f ? CompStyle::Vca : CompStyle::Clean;
    }
    return CompStyle::Vca;
}
} // namespace

std::array<float, 4> AiEngine::classify (const SignalFeatures& features, SourceProfile& topOut, float& confOut)
{
    const auto z = normalizeFeatures (features);

    std::array<float, model::kClsHidden> h {};
    for (int o = 0; o < model::kClsHidden; ++o)
    {
        float acc = model::kClsB1[(std::size_t) o];
        const std::size_t row = (std::size_t) o * model::kFeatDim;
        for (int i = 0; i < model::kFeatDim; ++i)
            acc += model::kClsW1[row + (std::size_t) i] * z[(std::size_t) i];
        h[(std::size_t) o] = silu (acc);
    }

    std::array<float, model::kNumClasses> logits {};
    float maxLogit = -1.0e9f;
    for (int c = 0; c < model::kNumClasses; ++c)
    {
        float acc = model::kClsB2[(std::size_t) c];
        const std::size_t row = (std::size_t) c * model::kClsHidden;
        for (int i = 0; i < model::kClsHidden; ++i)
            acc += model::kClsW2[row + (std::size_t) i] * h[(std::size_t) i];
        logits[(std::size_t) c] = acc;
        maxLogit = std::max (maxLogit, acc);
    }

    std::array<float, 4> probs {};
    float sumExp = 0.0f;
    for (int c = 0; c < 4; ++c)
    {
        probs[(std::size_t) c] = std::exp (logits[(std::size_t) c] - maxLogit);
        sumExp += probs[(std::size_t) c];
    }
    int bestIdx = 0;
    for (int c = 0; c < 4; ++c)
    {
        probs[(std::size_t) c] /= std::max (sumExp, 1.0e-9f);
        if (probs[(std::size_t) c] > probs[(std::size_t) bestIdx])
            bestIdx = c;
    }

    static constexpr SourceProfile mapIdx[4] {
        SourceProfile::Vocal, SourceProfile::Drums, SourceProfile::Bass, SourceProfile::Bus
    };
    topOut = mapIdx[bestIdx];
    confOut = probs[(std::size_t) bestIdx];
    return probs;
}

AiPrediction AiEngine::predictSmartLearn (const SignalFeatures& features,
                                          SourceProfile selectedProfile,
                                          float intensity,
                                          bool autoMakeup,
                                           bool extSidechain)
{
    AiPrediction pred {};
    pred.smartDucking = extSidechain;

    if (! features.valid)
    {
        pred.detectedProfile = selectedProfile == SourceProfile::Auto ? SourceProfile::Bus : selectedProfile;
        pred.params = {};
        return pred;
    }

    pred.learnedFeatures = features;
    pred.classProbs = classify (features, pred.detectedProfile, pred.confidence);
    pred.referenceLevelDb = 0.65f * features.rmsP90Db + 0.35f * features.peakDb;
    pred.peakCeilingDb = features.peakDb;

    // Dedicated External Sidechain Smart Ducking mode (e.g. Kick ducking Bass/Synth):
    // Times fast lookahead ducking + pocket hold to the external trigger without boosting makeup!
    if (extSidechain)
    {
        pred.baseTargetGrDb        = clampf (5.0f + 0.15f * (features.crestDb - 10.0f), 4.5f, 8.0f);
        pred.params.mode           = CompMode::Compress;
        pred.params.style          = CompStyle::Clean;
        pred.params.ratio          = 4.5f;
        pred.params.attackMs       = clampf (3.5f - 0.18f * features.attackSharpness, 1.0f, 4.0f);
        pred.params.releaseMs      = clampf (135.0f - 8.5f * features.transientDensity - 7.0f * features.decayRate, 50.0f, 155.0f);
        pred.params.holdMs         = clampf (32.0f - 2.0f * features.transientDensity, 15.0f, 40.0f);
        pred.params.rangeDb        = 18.0f;
        pred.params.rmsMix         = 0.0f;
        pred.params.rmsLengthMs    = 20.0f;
        pred.params.kneeDb         = 3.5f;
        pred.params.scHpfHz        = 20.0f; // Off so sub-heavy kicks trigger ducking cleanly
        pred.params.scHpfSlope     = 0;
        pred.params.scLpfHz        = features.subEnergyRatio > 0.35f
                                       ? clampf (2200.0f - 1200.0f * features.subEnergyRatio, 1000.0f, 2500.0f)
                                       : 20000.0f; // Ignore hi-hat/snare bleed when triggered by a kick/drum bus
        pred.params.scShelfHz      = 8000.0f;
        pred.params.scShelfDb      = 0.0f;
        pred.params.lookaheadMs    = 2.0f;  // Carve pocket 2 ms ahead of kick transient!
        pred.params.stereoLink     = 1.0f;
        pred.params.softClip       = false;
        pred.params.extSidechain   = true;
        pred.params.autoLufsMatch  = false;
        pred.params.makeupDb       = 0.0f;
        pred.params.mix            = 1.0f;
        pred.params = applyIntensity (pred, intensity, false);
        return pred;
    }

    std::array<float, 4> cond = pred.classProbs;
    if (selectedProfile != SourceProfile::Auto)
    {
        cond = { 0.0f, 0.0f, 0.0f, 0.0f };
        const int idx = std::clamp ((int) selectedProfile - 1, 0, 3);
        cond[(std::size_t) idx] = 1.0f;
        pred.detectedProfile = selectedProfile;
        pred.confidence = 1.0f;
    }

    const auto z = normalizeFeatures (features);
    std::array<float, model::kRegIn> regIn {};
    for (int i = 0; i < model::kFeatDim; ++i)
        regIn[(std::size_t) i] = z[(std::size_t) i];
    for (int c = 0; c < 4; ++c)
        regIn[(std::size_t) (model::kFeatDim + c)] = cond[(std::size_t) c];

    std::array<float, model::kRegHidden1> h1 {};
    for (int o = 0; o < model::kRegHidden1; ++o)
    {
        float acc = model::kRegB1[(std::size_t) o];
        const std::size_t row = (std::size_t) o * model::kRegIn;
        for (int i = 0; i < model::kRegIn; ++i)
            acc += model::kRegW1[row + (std::size_t) i] * regIn[(std::size_t) i];
        h1[(std::size_t) o] = silu (acc);
    }

    std::array<float, model::kRegHidden2> h2 {};
    for (int o = 0; o < model::kRegHidden2; ++o)
    {
        float acc = model::kRegB2[(std::size_t) o];
        const std::size_t row = (std::size_t) o * model::kRegHidden1;
        for (int i = 0; i < model::kRegHidden1; ++i)
            acc += model::kRegW2[row + (std::size_t) i] * h1[(std::size_t) i];
        h2[(std::size_t) o] = silu (acc);
    }

    std::array<float, model::kRegOut> u {};
    for (int o = 0; o < model::kRegOut; ++o)
    {
        float acc = model::kRegB3[(std::size_t) o];
        const std::size_t row = (std::size_t) o * model::kRegHidden2;
        for (int i = 0; i < model::kRegHidden2; ++i)
            acc += model::kRegW3[row + (std::size_t) i] * h2[(std::size_t) i];
        u[(std::size_t) o] = sigmoid (acc);
    }

    // Denormalize 14 Regressor MLP outputs (matching scripts/train_model.py):
    pred.baseTargetGrDb       = 1.5f + u[0] * 8.5f;               // [1.5 .. 10.0] dB
    pred.params.ratio         = 1.2f + u[1] * 8.8f;               // [1.2 .. 10.0] : 1
    pred.params.attackMs      = 0.5f * std::pow (120.0f, u[2]);   // [0.5 .. 60.0] ms
    pred.params.releaseMs     = 25.0f * std::pow (16.0f, u[3]);   // [25.0 .. 400.0] ms
    pred.params.kneeDb        = u[4] * 16.0f;                     // [0.0 .. 16.0] dB
    pred.params.scHpfHz       = 20.0f + u[5] * 180.0f;            // [20.0 .. 200.0] Hz
    pred.params.lookaheadMs   = u[6] < 0.08f ? 0.0f : u[6] * 6.0f; // [0.0 .. 6.0] ms (0 on punchy drums!)
    pred.params.stereoLink    = clampf (0.40f + u[7] * 0.60f, 0.40f, 1.0f);
    pred.params.holdMs        = u[8] < 0.04f ? 0.0f : u[8] * 60.0f; // [0.0 .. 60.0] ms (anti-flutter on bass)
    pred.params.rmsMix        = u[9] < 0.04f ? 0.0f : clampf (u[9], 0.0f, 1.0f);
    pred.params.rmsLengthMs   = 5.0f * std::pow (30.0f, u[10]);   // [5.0 .. 150.0] ms
    pred.params.rangeDb       = 3.0f + u[11] * 45.0f;             // [3.0 .. 48.0] dB max GR safety cap
    pred.params.scLpfHz       = u[12] > 0.95f ? 20000.0f : 1000.0f * std::pow (20.0f, u[12]);
    pred.params.scShelfDb     = u[13] < 0.08f ? 0.0f : u[13] * 6.0f;
    pred.params.scShelfHz     = pred.params.scShelfDb > 0.0f ? 6000.0f : 8000.0f;
    pred.params.scHpfSlope    = (pred.detectedProfile == SourceProfile::Vocal
                                 || pred.detectedProfile == SourceProfile::Bus) ? 1 : 0; // 24 dB/oct on Vocal/Bus
    pred.params.mode          = CompMode::Compress;
    pred.params.style         = selectStyleForSource (pred.detectedProfile, features, intensity);
    pred.params.softClip      = (pred.detectedProfile == SourceProfile::Drums || features.peakDb > -3.5f);
    pred.params.oversamplingOrder = (pred.params.softClip || pred.params.style == CompStyle::Fet) ? 1 : 0; // auto 2x OS when saturating/clipping!
    pred.params.mix           = 1.0f;
    pred.params.bypass        = false;

    pred.params = applyIntensity (pred, intensity, autoMakeup);
    return pred;
}

CompParams AiEngine::applyIntensity (const AiPrediction& base, float intensity, bool autoMakeup)
{
    CompParams p = base.params;
    const float k = clampf (intensity, 0.5f, 1.5f);
    p.rangeDb = clampf (base.params.rangeDb * k, 3.0f, 48.0f);

    // Upgrade vocal/drums style to aggressive FET at >= 135% intensity, restore base style below.
    if (! base.smartDucking && k >= 1.35f
        && (base.detectedProfile == SourceProfile::Vocal || base.detectedProfile == SourceProfile::Drums))
    {
        p.style = CompStyle::Fet;
        p.softClip = true;
        p.oversamplingOrder = std::max (p.oversamplingOrder, 1);
        p.rangeDb = std::max (p.rangeDb, 18.0f);
    }

    const float desiredGr = clampf (base.baseTargetGrDb * k, 0.8f, 16.0f);
    p.ratio = clampf (1.0f + (base.params.ratio - 1.0f) * (0.35f + 0.65f * k), 1.15f, 20.0f);
    p.thresholdDb = solveThresholdForTargetGr (base.referenceLevelDb, desiredGr, p.ratio, p.kneeDb, p.style);

    if (base.smartDucking)
    {
        p.autoLufsMatch = false;
        p.makeupDb = 0.0f;
    }
    else
    {
        // Closed-loop BS.1770 LUFS matcher handles real-time loudness lock when autoMakeup is ON,
        // keeping manual `makeupDb` trim at 0.0 dB so the user can add +/- trim without double-boosting!
        p.autoLufsMatch = autoMakeup;
        p.makeupDb = 0.0f;
    }
    return p;
}

AutoRideOffsets AiEngine::updateAutoRide (const SignalFeatures& shortTerm,
                                          const SignalFeatures& phrase,
                                          const CompParams& baseParams,
                                          float intensity,
                                          bool autoMakeup,
                                          const SignalFeatures* learnedBaseline)
{
    const float k = clampf (intensity, 0.5f, 1.5f);

    if (! shortTerm.valid || shortTerm.rmsP90Db < -52.0f || shortTerm.tailPeakDb < -52.0f)
    {
        rideState.active = false;
        rideState.attackScale  = 0.92f * rideState.attackScale  + 0.08f * 1.0f;
        rideState.releaseScale = 0.92f * rideState.releaseScale + 0.08f * 1.0f;
        return rideState;
    }

    rideState.active = true;
    const bool useLearned = (learnedBaseline != nullptr && learnedBaseline->valid);
    const float baselineDb = phrase.valid ? phrase.rmsP50Db
                                          : (useLearned ? learnedBaseline->rmsP50Db : shortTerm.rmsP50Db);
    const float levelDiffDb = shortTerm.rmsP50Db - baselineDb;

    // Anchor threshold sweet-spot to Smart Learn's measured p90 level when available (zero jump when
    // enabling Auto-Ride after Learn), falling back to baseParams.thresholdDb + 4 dB for manual presets.
    const float expectedActiveDb = useLearned ? learnedBaseline->rmsP90Db : (baseParams.thresholdDb + 4.0f);
    const float driftFromSweetSpot = clampf (shortTerm.rmsP90Db - expectedActiveDb, -10.0f, 10.0f);
    const float phraseBurst = clampf (levelDiffDb, -8.0f, 8.0f);
    const float targetThreshDelta = clampf ((0.42f * driftFromSweetSpot - 0.18f * phraseBurst) * k, -5.0f, 5.0f);

    // Compare short-term transients/sub against the track's learned baseline (or 2.5 s phrase + real dataset mean).
    const float refSharp = useLearned ? learnedBaseline->attackSharpness
                         : (phrase.valid ? 0.7f * phrase.attackSharpness + 0.3f * model::kFeatMean[8] : model::kFeatMean[8]);
    const float refTrans = useLearned ? learnedBaseline->transientDensity
                         : (phrase.valid ? 0.7f * phrase.transientDensity + 0.3f * model::kFeatMean[7] : model::kFeatMean[7]);
    const float refDecay = useLearned ? learnedBaseline->decayRate
                         : (phrase.valid ? 0.7f * phrase.decayRate + 0.3f * model::kFeatMean[9] : model::kFeatMean[9]);
    const float refSub   = useLearned ? learnedBaseline->subEnergyRatio
                         : (phrase.valid ? 0.7f * phrase.subEnergyRatio + 0.3f * model::kFeatMean[10] : model::kFeatMean[10]);

    const float transientIndex = clampf ((shortTerm.attackSharpness - refSharp) / 5.5f
                                         + (shortTerm.transientDensity - refTrans) / 5.5f, -0.6f, 1.0f);
    const float targetAttackScale = clampf (1.0f + 0.45f * transientIndex * k, 0.65f, 1.60f);

    const float sustainIndex = clampf ((refDecay - shortTerm.decayRate) / 1.6f
                                       + (shortTerm.subEnergyRatio - refSub) * 1.1f, -0.6f, 1.0f);
    const float targetReleaseScale = clampf (1.0f + 0.35f * sustainIndex - 0.22f * std::max (0.0f, transientIndex),
                                             0.65f, 1.50f);

    const float targetHpfDelta = baseParams.scHpfHz > 30.0f
        ? clampf ((shortTerm.subEnergyRatio - refSub) * 160.0f * k, 0.0f, 60.0f)
        : 0.0f;

    // When closed-loop LUFS matching is off, still provide gentle threshold-ride makeup compensation;
    // when closed-loop LUFS matching is ON, Compressor's BS.1770 servo handles gain directly!
    const float targetMakeupDelta = (autoMakeup && ! baseParams.autoLufsMatch && ! baseParams.extSidechain)
        ? clampf (-targetThreshDelta * (1.0f - 1.0f / std::max (1.1f, baseParams.ratio)) * 0.55f, -2.5f, 2.5f)
        : 0.0f;

    constexpr float smooth = 0.74f;
    rideState.thresholdDeltaDb = smooth * rideState.thresholdDeltaDb + (1.0f - smooth) * targetThreshDelta;
    rideState.attackScale      = smooth * rideState.attackScale      + (1.0f - smooth) * targetAttackScale;
    rideState.releaseScale     = smooth * rideState.releaseScale     + (1.0f - smooth) * targetReleaseScale;
    rideState.scHpfDeltaHz     = smooth * rideState.scHpfDeltaHz     + (1.0f - smooth) * targetHpfDelta;
    rideState.makeupDeltaDb    = smooth * rideState.makeupDeltaDb    + (1.0f - smooth) * targetMakeupDelta;
    return rideState;
}

CompParams AiEngine::combineWithRide (const CompParams& base, const AutoRideOffsets& ride)
{
    if (! ride.active
        && std::fabs (ride.thresholdDeltaDb) < 0.05f
        && std::fabs (ride.attackScale - 1.0f) < 0.02f
        && std::fabs (ride.releaseScale - 1.0f) < 0.02f)
    {
        return base;
    }

    CompParams p = base;
    p.thresholdDb = clampf (base.thresholdDb + ride.thresholdDeltaDb, -48.0f, 0.0f);
    p.attackMs    = clampf (base.attackMs * ride.attackScale, 0.1f, 100.0f);
    p.releaseMs   = clampf (base.releaseMs * ride.releaseScale, 10.0f, 1000.0f);
    p.scHpfHz     = clampf (base.scHpfHz + ride.scHpfDeltaHz, 20.0f, 400.0f);
    p.makeupDb    = clampf (base.makeupDb + ride.makeupDeltaDb, -12.0f, 24.0f);
    return p;
}
} // namespace justcomp
