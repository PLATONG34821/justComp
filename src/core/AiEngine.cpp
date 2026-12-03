#include "AiEngine.h"
#include "ModelWeights.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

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
    std::array<float, model::kFeatDim> z{};
    for (std::size_t i = 0; i < model::kFeatDim; ++i)
        z[i] = clampf ((raw[i] - model::kFeatMean[i]) / std::max (model::kFeatStd[i], 1.0e-5f), -4.0f, 4.0f);
    return z;
}

float solveThresholdForTargetGr (float refDb, float desiredGrDb, float ratio, float kneeDb, CompStyle style)
{
    if (ratio <= 1.01f || desiredGrDb <= 0.05f) return clampf (refDb, -58.0f, -1.0f);

    // Invert the real static curve (every style's knee, FET bite and Vari-Mu's rising ratio): GR grows with `over`.
    float lo = -60.0f, hi = 120.0f;
    for (int i = 0; i < 40; ++i)
    {
        const float over = 0.5f * (lo + hi);
        if (Compressor::computeGainReductionDb (over, 0.0f, ratio, kneeDb, style) < desiredGrDb)
            lo = over;
        else
            hi = over;
    }
    return clampf (refDb - 0.5f * (lo + hi), -58.0f, -1.0f);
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
        // Sharp, sparse hits want Punch's transient onset hold-off; dense loops the VCA's firm grab.
        return f.attackSharpness >= 14.0f && f.transientDensity < 6.0f ? CompStyle::Punch : CompStyle::Vca;
    case SourceProfile::Bass:
        return f.attackSharpness >= 4.8f ? CompStyle::Vca : CompStyle::Opto;
    case SourceProfile::Guitar:
        return CompStyle::Opto; // LA-2A-style evening of strums and lines
    case SourceProfile::Keys:
        return CompStyle::Clean; // transparent: piano/organ tone stays untouched
    case SourceProfile::Synth:
        return CompStyle::Vca;
    case SourceProfile::Strings:
        return CompStyle::Opto;
    case SourceProfile::Horns:
        return f.crestDb > 12.0f ? CompStyle::Fet : CompStyle::Opto; // 1176 on spiky brass
    case SourceProfile::Organ:
        return CompStyle::Opto; // steady levelling under sustained chords
    case SourceProfile::Pad:
        return CompStyle::VariMu; // slow, level-dependent glue that never breathes
    case SourceProfile::Woodwinds:
        return CompStyle::Opto; // smooth on breathy, dynamic lines
    case SourceProfile::Bus:
    case SourceProfile::Auto:
        // Dense, finished mixes get the bit-pure Mastering detector; dynamic mixes a VCA bus grab;
        // slow, sustained programme the Vari-Mu's gentle level-dependent glue.
        if (f.crestDb <= 9.0f) return CompStyle::Mastering;
        if (f.crestDb > 10.8f && f.transientDensity > 4.0f) return CompStyle::Vca;
        return f.decayRate < 1.6f ? CompStyle::VariMu : CompStyle::Clean;
    }
    return CompStyle::Vca;
}
} // namespace

std::array<float, kNumProfiles> AiEngine::classify (const SignalFeatures& features, SourceProfile& topOut,
                                                    float& confOut)
{
    const auto z = normalizeFeatures (features);

    std::array<float, model::kClsHidden> h{};
    for (int o = 0; o < model::kClsHidden; ++o)
    {
        float acc = model::kClsB1[(std::size_t) o];
        const std::size_t row = (std::size_t) o * model::kFeatDim;
        for (int i = 0; i < model::kFeatDim; ++i)
            acc += model::kClsW1[row + (std::size_t) i] * z[(std::size_t) i];
        h[(std::size_t) o] = silu (acc);
    }

    std::array<float, model::kNumClasses> logits{};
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

    static_assert (model::kNumClasses == kNumProfiles, "retrain: scripts/train_model.py must match SourceProfile");
    std::array<float, kNumProfiles> probs{};
    float sumExp = 0.0f;
    for (int c = 0; c < kNumProfiles; ++c)
    {
        probs[(std::size_t) c] = std::exp (logits[(std::size_t) c] - maxLogit);
        sumExp += probs[(std::size_t) c];
    }
    int bestIdx = 0;
    for (int c = 0; c < kNumProfiles; ++c)
    {
        probs[(std::size_t) c] /= std::max (sumExp, 1.0e-9f);
        if (probs[(std::size_t) c] > probs[(std::size_t) bestIdx]) bestIdx = c;
    }

    topOut = (SourceProfile) (bestIdx + 1);
    confOut = probs[(std::size_t) bestIdx];
    return probs;
}

AiPrediction AiEngine::predictSmartLearn (const SignalFeatures& features, SourceProfile selectedProfile,
                                          float intensity, bool autoMakeup, bool extSidechain, AiGoal goal)
{
    AiPrediction pred{};
    pred.smartDucking = extSidechain;
    pred.goal = goal;

    if (!features.valid)
    {
        pred.detectedProfile = selectedProfile == SourceProfile::Auto ? SourceProfile::Bus : selectedProfile;
        pred.baseParams = {};
        pred.hasBaseParams = true;
        pred.params = {};
        return pred;
    }

    pred.learnedFeatures = features;
    pred.classProbs = classify (features, pred.detectedProfile, pred.confidence);
    pred.referenceLevelDb = 0.65f * features.rmsP90Db + 0.35f * features.peakDb;
    pred.peakCeilingDb = features.peakDb;

    // Dedicated External Sidechain Smart Ducking mode (e.g. Kick ducking Bass/Synth):
    // Times fast lookahead ducking + pocket hold to the external trigger without boosting makeup,
    // and enables 50% hybrid spectral ducking to carve only colliding frequencies cleanly!
    if (extSidechain)
    {
        pred.baseTargetGrDb = clampf (5.0f + 0.15f * (features.crestDb - 10.0f), 4.5f, 8.0f);
        auto& bp = pred.baseParams;
        bp.mode = CompMode::Compress;
        bp.style = CompStyle::Clean;
        bp.ratio = 4.5f;
        bp.attackMs = clampf (3.5f - 0.18f * features.attackSharpness, 1.0f, 4.0f);
        bp.releaseMs = clampf (135.0f - 8.5f * features.transientDensity - 7.0f * features.decayRate, 50.0f, 155.0f);
        bp.holdMs = clampf (32.0f - 2.0f * features.transientDensity, 15.0f, 40.0f);
        bp.rangeDb = 18.0f;
        bp.rmsMix = 0.0f;
        bp.rmsLengthMs = 20.0f;
        bp.kneeDb = 3.5f;
        bp.scHpfHz = 20.0f; // Off so sub-heavy kicks trigger ducking cleanly
        bp.scHpfSlope = 0;
        bp.scLpfHz = features.subEnergyRatio > 0.35f
                         ? clampf (2200.0f - 1200.0f * features.subEnergyRatio, 1000.0f, 2500.0f)
                         : 20000.0f; // Ignore hi-hat/snare bleed when triggered by a kick/drum bus
        bp.scShelfHz = 8000.0f;
        bp.scShelfDb = 0.0f;
        bp.lookaheadMs = 2.0f; // Carve pocket 2 ms ahead of kick transient!
        bp.stereoLink = 1.0f;
        bp.softClip = false;
        bp.extSidechain = true;
        bp.autoLufsMatch = false;
        bp.makeupDb = 0.0f;
        bp.spectral = 0.50f;
        bp.mix = 1.0f;
        pred.hasBaseParams = true;
        pred.params = applyIntensity (pred, intensity, false, goal);
        return pred;
    }

    std::array<float, kNumProfiles> cond = pred.classProbs;
    if (selectedProfile != SourceProfile::Auto)
    {
        cond = {};
        const int idx = std::clamp ((int) selectedProfile - 1, 0, kNumProfiles - 1);
        cond[(std::size_t) idx] = 1.0f;
        pred.detectedProfile = selectedProfile;
        pred.confidence = 1.0f;
    }

    const auto z = normalizeFeatures (features);
    // The settings predictor sees the base features only (what its rules are written in), then the class.
    static_assert (model::kFeatDim == (int) SignalFeatures::kDim &&
                       model::kRegIn == (int) SignalFeatures::kBaseDim + kNumProfiles,
                   "retrain: scripts/train_model.py must match SignalFeatures");
    std::array<float, model::kRegIn> regIn{};
    for (int i = 0; i < (int) SignalFeatures::kBaseDim; ++i)
        regIn[(std::size_t) i] = z[(std::size_t) i];
    for (int c = 0; c < kNumProfiles; ++c)
        regIn[(std::size_t) ((int) SignalFeatures::kBaseDim + c)] = cond[(std::size_t) c];

    std::array<float, model::kRegHidden1> h1{};
    for (int o = 0; o < model::kRegHidden1; ++o)
    {
        float acc = model::kRegB1[(std::size_t) o];
        const std::size_t row = (std::size_t) o * model::kRegIn;
        for (int i = 0; i < model::kRegIn; ++i)
            acc += model::kRegW1[row + (std::size_t) i] * regIn[(std::size_t) i];
        h1[(std::size_t) o] = silu (acc);
    }

    std::array<float, model::kRegHidden2> h2{};
    for (int o = 0; o < model::kRegHidden2; ++o)
    {
        float acc = model::kRegB2[(std::size_t) o];
        const std::size_t row = (std::size_t) o * model::kRegHidden1;
        for (int i = 0; i < model::kRegHidden1; ++i)
            acc += model::kRegW2[row + (std::size_t) i] * h1[(std::size_t) i];
        h2[(std::size_t) o] = silu (acc);
    }

    std::array<float, model::kRegOut> u{};
    for (int o = 0; o < model::kRegOut; ++o)
    {
        float acc = model::kRegB3[(std::size_t) o];
        const std::size_t row = (std::size_t) o * model::kRegHidden2;
        for (int i = 0; i < model::kRegHidden2; ++i)
            acc += model::kRegW3[row + (std::size_t) i] * h2[(std::size_t) i];
        u[(std::size_t) o] = sigmoid (acc);
    }

    // Denormalize 14 Regressor MLP outputs (matching scripts/train_model.py) into intensity-invariant baseParams:
    auto& bp = pred.baseParams;
    pred.baseTargetGrDb = 1.5f + u[0] * 8.5f;              // [1.5 .. 10.0] dB
    bp.ratio = 1.2f + u[1] * 8.8f;                         // [1.2 .. 10.0] : 1
    bp.attackMs = 0.5f * std::pow (120.0f, u[2]);          // [0.5 .. 60.0] ms
    bp.releaseMs = 25.0f * std::pow (16.0f, u[3]);         // [25.0 .. 400.0] ms
    bp.kneeDb = u[4] * 16.0f;                              // [0.0 .. 16.0] dB
    bp.scHpfHz = 20.0f + u[5] * 180.0f;                    // [20.0 .. 200.0] Hz
    bp.lookaheadMs = u[6] < 0.08f ? 0.0f : u[6] * 6.0f;    // [0.0 .. 6.0] ms (0 on punchy drums!)
    bp.stereoLink = clampf (0.40f + u[7] * 0.60f, 0.40f, 1.0f);
    bp.holdMs = u[8] < 0.04f ? 0.0f : u[8] * 60.0f; // [0.0 .. 60.0] ms (anti-flutter on bass)
    bp.rmsMix = u[9] < 0.04f ? 0.0f : clampf (u[9], 0.0f, 1.0f);
    bp.rmsLengthMs = 5.0f * std::pow (30.0f, u[10]); // [5.0 .. 150.0] ms
    bp.rangeDb = 3.0f + u[11] * 45.0f;               // [3.0 .. 48.0] dB max GR safety cap
    bp.scLpfHz = u[12] > 0.95f ? 20000.0f : 1000.0f * std::pow (20.0f, u[12]);
    bp.scShelfDb = u[13] < 0.08f ? 0.0f : u[13] * 6.0f;
    bp.scShelfHz = bp.scShelfDb > 0.0f ? 6000.0f : 8000.0f;
    bp.scHpfSlope = (pred.detectedProfile == SourceProfile::Vocal || pred.detectedProfile == SourceProfile::Bus ||
                     pred.detectedProfile == SourceProfile::Horns || pred.detectedProfile == SourceProfile::Woodwinds)
                        ? 1
                        : 0; // 24 dB/oct on Vocal/Bus/Horns/Woodwinds
    bp.mode = CompMode::Compress;
    bp.style = selectStyleForSource (pred.detectedProfile, features, 1.0f);
    bp.autoRelease = (pred.detectedProfile != SourceProfile::Drums); // Program-dependent release on Vocal/Bass/Bus
    bp.feedback = (bp.style == CompStyle::Opto || bp.style == CompStyle::Fet);
    bp.spectral = pred.detectedProfile == SourceProfile::Vocal ? 0.25f
                  : pred.detectedProfile == SourceProfile::Bus ? 0.20f
                  : pred.detectedProfile == SourceProfile::Bass ? 0.12f
                  : pred.detectedProfile == SourceProfile::Guitar || pred.detectedProfile == SourceProfile::Horns ||
                          pred.detectedProfile == SourceProfile::Woodwinds
                      ? 0.18f
                  : pred.detectedProfile == SourceProfile::Organ ? 0.12f
                  : pred.detectedProfile == SourceProfile::Synth ? 0.10f
                                                                 : 0.0f;
    bp.softClip = (pred.detectedProfile == SourceProfile::Drums || features.peakDb > -3.5f);
    bp.oversamplingOrder = (bp.softClip || bp.style == CompStyle::Fet) ? 1 : 0; // auto 2x OS when saturating/clipping!
    bp.mix = 1.0f;
    bp.bypass = false;

    pred.hasBaseParams = true;
    pred.params = applyIntensity (pred, intensity, autoMakeup, goal);
    return pred;
}

CompParams AiEngine::applyIntensity (const AiPrediction& base, float intensity, bool autoMakeup, AiGoal goal)
{
    const CompParams& src = base.hasBaseParams ? base.baseParams : base.params;
    CompParams p = src;
    const float k = clampf (intensity, 0.5f, 1.5f);
    p.rangeDb = clampf (src.rangeDb * k, 3.0f, 48.0f);
    p.spectral = clampf (src.spectral * k, 0.0f, 1.0f);

    const float desiredGr = clampf (base.baseTargetGrDb * k, 0.8f, 16.0f);
    p.ratio = clampf (1.0f + (src.ratio - 1.0f) * (0.35f + 0.65f * k), 1.15f, 100.0f);

    if (!base.smartDucking)
    {
        switch (goal)
        {
        case AiGoal::Balanced:
            if (k >= 1.35f &&
                (base.detectedProfile == SourceProfile::Vocal || base.detectedProfile == SourceProfile::Drums))
            {
                p.style = CompStyle::Fet;
                p.feedback = true;
                p.softClip = true;
                p.oversamplingOrder = std::max (p.oversamplingOrder, 1);
                p.rangeDb = std::max (p.rangeDb, 18.0f);
            }
            break;

        case AiGoal::Transparent:
            p.style = (base.detectedProfile == SourceProfile::Bus || base.detectedProfile == SourceProfile::Auto)
                          ? CompStyle::Mastering
                          : CompStyle::Clean;
            p.ratio = clampf (1.0f + (p.ratio - 1.0f) * 0.80f, 1.15f, 100.0f);
            p.kneeDb = clampf (p.kneeDb + 4.0f, 0.0f, 60.0f);
            p.autoRelease = true;
            p.feedback = false;
            if (base.peakCeilingDb < -1.0f) p.softClip = false;
            break;

        case AiGoal::Punchy:
            p.style = (base.detectedProfile == SourceProfile::Drums || base.detectedProfile == SourceProfile::Bus)
                          ? CompStyle::Punch
                          : CompStyle::Vca;
            p.attackMs = clampf (p.attackMs * 1.35f, 1.5f, 250.0f);
            p.lookaheadMs = 0.0f;
            p.rmsMix = 0.0f;
            break;

        case AiGoal::Warm:
            p.style = (k >= 1.35f && base.detectedProfile == SourceProfile::Drums) ? CompStyle::Fet : CompStyle::Opto;
            p.feedback = true;
            p.oversamplingOrder = std::max (p.oversamplingOrder, 1);
            break;

        case AiGoal::Glue:
            p.style = (base.detectedProfile == SourceProfile::Bus || base.detectedProfile == SourceProfile::Strings)
                          ? CompStyle::Mastering
                          : CompStyle::Vca;
            p.ratio = clampf (p.ratio, 1.5f, 3.2f);
            p.kneeDb = clampf (p.kneeDb + 3.0f, 0.0f, 60.0f);
            p.autoRelease = true;
            p.rmsMix = std::max (p.rmsMix, 0.45f);
            break;
        }
    }

    p.thresholdDb = clampf (solveThresholdForTargetGr (base.referenceLevelDb, desiredGr, p.ratio, p.kneeDb, p.style) +
                                base.thresholdTrimDb,
                            -60.0f, 0.0f);

    if (base.smartDucking)
    {
        p.autoLufsMatch = false;
        p.makeupDb = 0.0f;
    }
    else
    {
        p.autoLufsMatch = autoMakeup;
        p.makeupDb = 0.0f;
    }
    return p;
}

AutoRideOffsets AiEngine::updateAutoRide (const SignalFeatures& shortTerm, const SignalFeatures& phrase,
                                          const CompParams& baseParams, float intensity, bool autoMakeup,
                                          const SignalFeatures* learnedBaseline)
{
    const float k = clampf (intensity, 0.5f, 1.5f);

    if (!shortTerm.valid || shortTerm.rmsP90Db < -52.0f || shortTerm.tailPeakDb < -52.0f)
    {
        rideState.active = false;
        rideState.attackScale = 0.92f * rideState.attackScale + 0.08f * 1.0f;
        rideState.releaseScale = 0.92f * rideState.releaseScale + 0.08f * 1.0f;
        rideState.ratioScale = 0.92f * rideState.ratioScale + 0.08f * 1.0f;
        return rideState;
    }

    rideState.active = true;
    const bool useLearned = (learnedBaseline != nullptr && learnedBaseline->valid);
    const float baselineDb =
        phrase.valid ? phrase.rmsP50Db : (useLearned ? learnedBaseline->rmsP50Db : shortTerm.rmsP50Db);
    const float levelDiffDb = shortTerm.rmsP50Db - baselineDb;

    // Anchor threshold sweet-spot to Smart Learn's measured p90 level when available (zero jump when
    // enabling Auto-Ride after Learn), falling back to baseParams.thresholdDb + 4 dB for manual presets.
    const float expectedActiveDb = useLearned ? learnedBaseline->rmsP90Db : (baseParams.thresholdDb + 4.0f);
    const float driftFromSweetSpot = clampf (shortTerm.rmsP90Db - expectedActiveDb, -10.0f, 10.0f);
    const float phraseBurst = clampf (levelDiffDb, -8.0f, 8.0f);
    // Every mode works relative to the threshold, so following the section level keeps its action steady.
    // Clamping down harder on short bursts only makes sense when the mode turns loud parts down.
    const bool cutsPeaks = baseParams.mode == CompMode::Compress || baseParams.mode == CompMode::Shape;
    const float burstTerm = cutsPeaks ? coeffs.burstGain * phraseBurst : 0.0f;
    const float targetThreshDelta = clampf ((coeffs.driftGain * driftFromSweetSpot - burstTerm) * k, -5.0f, 5.0f);

    // Compare short-term transients/sub against the track's learned baseline (or 2.5 s phrase + real dataset mean).
    const float refSharp =
        useLearned ? learnedBaseline->attackSharpness
                   : (phrase.valid ? 0.7f * phrase.attackSharpness + 0.3f * model::kFeatMean[8] : model::kFeatMean[8]);
    const float refTrans =
        useLearned ? learnedBaseline->transientDensity
                   : (phrase.valid ? 0.7f * phrase.transientDensity + 0.3f * model::kFeatMean[7] : model::kFeatMean[7]);
    const float refDecay =
        useLearned ? learnedBaseline->decayRate
                   : (phrase.valid ? 0.7f * phrase.decayRate + 0.3f * model::kFeatMean[9] : model::kFeatMean[9]);
    const float refSub =
        useLearned ? learnedBaseline->subEnergyRatio
                   : (phrase.valid ? 0.7f * phrase.subEnergyRatio + 0.3f * model::kFeatMean[10] : model::kFeatMean[10]);

    const float transientIndex = clampf ((shortTerm.attackSharpness - refSharp) / coeffs.sharpNorm +
                                             (shortTerm.transientDensity - refTrans) / coeffs.transNorm,
                                         -0.6f, 1.0f);
    const float targetAttackScale = clampf (1.0f + 0.45f * transientIndex * k, 0.65f, 1.60f);

    const float sustainIndex = clampf ((refDecay - shortTerm.decayRate) / coeffs.decayNorm +
                                           (shortTerm.subEnergyRatio - refSub) / coeffs.subNorm,
                                       -0.6f, 1.0f);
    const float targetReleaseScale =
        clampf (1.0f + 0.35f * sustainIndex - 0.22f * std::max (0.0f, transientIndex), 0.65f, 1.50f);

    const float targetHpfDelta =
        baseParams.scHpfHz > 30.0f ? clampf ((shortTerm.subEnergyRatio - refSub) * 160.0f * k, 0.0f, 60.0f) : 0.0f;

    // When closed-loop LUFS matching is off, still provide gentle threshold-ride makeup compensation;
    // when closed-loop LUFS matching is ON, Compressor's BS.1770 servo handles gain directly!
    // More dynamic passage than the baseline (higher crest) -> a little more ratio, less dynamic -> a little less.
    const float refCrest = useLearned ? learnedBaseline->crestDb : (phrase.valid ? phrase.crestDb : shortTerm.crestDb);
    const float crestIndex = clampf ((shortTerm.crestDb - refCrest) / coeffs.crestNorm, -1.0f, 1.0f);
    const float targetRatioScale = clampf (1.0f + coeffs.ratioGain * crestIndex * k, 0.75f, 1.35f);

    const float targetMakeupDelta =
        (cutsPeaks && autoMakeup && !baseParams.autoLufsMatch && !baseParams.extSidechain)
            ? clampf (-targetThreshDelta * (1.0f - 1.0f / std::max (1.1f, baseParams.ratio)) * 0.55f, -2.5f, 2.5f)
            : 0.0f;

    const float smooth = coeffs.smooth;
    rideState.thresholdDeltaDb = smooth * rideState.thresholdDeltaDb + (1.0f - smooth) * targetThreshDelta;
    rideState.attackScale = smooth * rideState.attackScale + (1.0f - smooth) * targetAttackScale;
    rideState.releaseScale = smooth * rideState.releaseScale + (1.0f - smooth) * targetReleaseScale;
    rideState.scHpfDeltaHz = smooth * rideState.scHpfDeltaHz + (1.0f - smooth) * targetHpfDelta;
    rideState.makeupDeltaDb = smooth * rideState.makeupDeltaDb + (1.0f - smooth) * targetMakeupDelta;
    rideState.ratioScale = smooth * rideState.ratioScale + (1.0f - smooth) * targetRatioScale;
    return rideState;
}

CompParams AiEngine::combineWithRide (const CompParams& base, const AutoRideOffsets& ride)
{
    if (!ride.active && std::fabs (ride.thresholdDeltaDb) < 0.05f && std::fabs (ride.attackScale - 1.0f) < 0.02f &&
        std::fabs (ride.releaseScale - 1.0f) < 0.02f && std::fabs (ride.ratioScale - 1.0f) < 0.01f)
    {
        return base;
    }

    CompParams p = base;
    p.thresholdDb = clampf (base.thresholdDb + ride.thresholdDeltaDb, -60.0f, 0.0f);
    p.attackMs = clampf (base.attackMs * ride.attackScale, 0.01f, 250.0f);
    p.releaseMs = clampf (base.releaseMs * ride.releaseScale, 5.0f, 2500.0f);
    p.scHpfHz = clampf (base.scHpfHz + ride.scHpfDeltaHz, 20.0f, 400.0f);
    p.makeupDb = clampf (base.makeupDb + ride.makeupDeltaDb, -12.0f, 24.0f);
    p.ratio = clampf (1.0f + (base.ratio - 1.0f) * ride.ratioScale, 1.0f, 100.0f);
    return p;
}

// ---------------------------------------------------------------------------------------------------------------
// Testing settings on the learned audio

namespace
{
constexpr std::size_t kTestBlock = 512;

// The settings as they would play, minus things that would blur the measurement or cost time.
CompParams testable (const AiPrediction& pred, float intensity, bool autoMakeup)
{
    auto p = AiEngine::applyIntensity (pred, intensity, autoMakeup, pred.goal);
    p.autoLufsMatch = false;
    p.oversamplingOrder = 0;
    p.listen = ListenMode::Output;
    p.bypass = false;
    p.mix = 1.0f;
    return p;
}

// Solves pred.thresholdTrimDb in [-12, +12] dB so that `measure` (monotonic in threshold) reaches `target`.
// `measureRises` says whether measure grows as the threshold goes up. Illinois false position: each step is a full
// pass of the learned audio through the compressor, and this lands within 0.1 dB in ~4-6 passes instead of 13.
template <typename Measure>
float solveTrim (AiPrediction& pred, float target, bool measureRises, const std::atomic<bool>* cancel,
                 Measure&& measure)
{
    auto cancelled = [cancel] { return cancel != nullptr && cancel->load (std::memory_order_relaxed); };
    auto eval = [&] (float trim)
    {
        pred.thresholdTrimDb = trim;
        return (measure() - target) * (measureRises ? 1.0f : -1.0f);
    };
    float a = -12.0f, b = 12.0f;
    float fa = eval (a);
    if (cancelled()) return target;
    float fb = eval (b); // f rises with the trim
    if (cancelled()) return target;
    if (fa >= 0.0f)
    {
        pred.thresholdTrimDb = a;
        return measure();
    }
    if (fb <= 0.0f)
    {
        pred.thresholdTrimDb = b;
        return measure();
    }
    int side = 0;
    for (int i = 0; i < 10; ++i)
    {
        if (cancelled()) return target;
        const float t = (a * fb - b * fa) / (fb - fa);
        const float ft = eval (t);
        if (cancelled()) return target;
        if (std::fabs (ft) < 0.1f || b - a < 0.05f) return ft * (measureRises ? 1.0f : -1.0f) + target;
        if (ft < 0.0f)
        {
            a = t;
            fa = ft;
            if (side == -1) fb *= 0.5f;
            side = -1;
        }
        else
        {
            b = t;
            fb = ft;
            if (side == 1) fa *= 0.5f;
            side = 1;
        }
    }
    return eval (0.5f * (a + b)) * (measureRises ? 1.0f : -1.0f) + target;
}
} // namespace

float AiEngine::measureGrDb (const CompParams& p, const float* left, const float* right, std::size_t numSamples,
                             double sampleRate, const std::atomic<bool>* cancel)
{
    Compressor comp;
    comp.prepare (sampleRate);
    comp.setParams (p, true);
    std::array<float, kTestBlock> l{}, r{};
    std::vector<float> gr;
    const std::size_t warm = (std::size_t) (0.3 * sampleRate);
    for (std::size_t pos = 0; pos + kTestBlock <= numSamples; pos += kTestBlock)
    {
        if (cancel != nullptr && cancel->load (std::memory_order_relaxed)) return 0.0f;
        std::copy_n (left + pos, kTestBlock, l.data());
        std::copy_n (right + pos, kTestBlock, r.data());
        double e = 0.0;
        for (std::size_t i = 0; i < kTestBlock; ++i)
            e += 0.5 * (l[i] * l[i] + r[i] * r[i]);
        const auto m = comp.process (l.data(), r.data(), kTestBlock);
        if (pos >= warm && 10.0 * std::log10 (e / kTestBlock + 1.0e-12) > -50.0)
            gr.push_back (std::fabs (m.gainReductionDb));
    }
    if (gr.empty()) return 0.0f;
    const auto k = (std::size_t) (0.8 * (double) (gr.size() - 1));
    std::nth_element (gr.begin(), gr.begin() + (long) k, gr.end());
    return gr[k];
}

void AiEngine::refineOnAudio (AiPrediction& pred, float intensity, bool autoMakeup, const float* left,
                              const float* right, std::size_t numSamples, double sampleRate,
                              const std::atomic<bool>* cancel)
{
    if (pred.smartDucking || numSamples < (std::size_t) (2.0 * sampleRate)) return;
    if (cancel != nullptr && cancel->load (std::memory_order_relaxed)) return;
    const float target = clampf (pred.baseTargetGrDb * clampf (intensity, 0.5f, 1.5f), 0.8f, 16.0f);
    const float measured = solveTrim (
        pred, target, false, cancel,
        [&] { return measureGrDb (testable (pred, intensity, autoMakeup), left, right, numSamples, sampleRate, cancel); });
    if (cancel != nullptr && cancel->load (std::memory_order_relaxed)) return;
    pred.measuredGrDb = measured;
    pred.params = applyIntensity (pred, intensity, autoMakeup, pred.goal);
}

float AiEngine::matchReference (AiPrediction& pred, const SignalFeatures& reference, float intensity, bool autoMakeup,
                                const float* left, const float* right, std::size_t numSamples, double sampleRate,
                                const std::atomic<bool>* cancel)
{
    if (!reference.valid || numSamples < (std::size_t) (2.0 * sampleRate)) return -1.0f;
    auto cancelled = [cancel] { return cancel != nullptr && cancel->load (std::memory_order_relaxed); };
    if (cancelled()) return -1.0f;
    std::vector<float> l (numSamples), r (numSamples);
    auto spreadAfter = [&]
    {
        const auto p = testable (pred, intensity, autoMakeup);
        Compressor comp;
        comp.prepare (sampleRate);
        comp.setParams (p, true);
        std::copy_n (left, numSamples, l.data());
        std::copy_n (right, numSamples, r.data());
        FeatureAnalyzer fa;
        fa.prepare (sampleRate);
        for (std::size_t pos = 0; pos < numSamples; pos += kTestBlock)
        {
            if (cancelled()) return reference.dynamicSpreadDb;
            const std::size_t n = std::min (kTestBlock, numSamples - pos);
            comp.process (l.data() + pos, r.data() + pos, n);
            fa.pushSamples (l.data() + pos, r.data() + pos, n);
        }
        return fa.computeLearnFeatures().dynamicSpreadDb;
    };
    float reached = solveTrim (pred, reference.dynamicSpreadDb, true, cancel, spreadAfter);
    for (int step = 0; step < 3 && !cancelled() && reached > reference.dynamicSpreadDb + 0.5f; ++step)
    {
        auto& bp = pred.hasBaseParams ? pred.baseParams : pred.params;
        if (bp.rangeDb < 47.0f)
            bp.rangeDb = 48.0f;
        else
            bp.ratio = std::min (100.0f, bp.ratio * 1.6f);
        reached = solveTrim (pred, reference.dynamicSpreadDb, true, cancel, spreadAfter);
    }
    if (cancelled()) return -1.0f;
    pred.params = applyIntensity (pred, intensity, autoMakeup, pred.goal);
    pred.measuredGrDb = measureGrDb (testable (pred, intensity, autoMakeup), left, right, numSamples, sampleRate, cancel);
    return reached;
}

std::string AiEngine::explain (const AiPrediction& pred)
{
    if (!pred.learnedFeatures.valid) return {};
    const auto& p = pred.params;
    const auto& f = pred.learnedFeatures;
    char buf[320];
    if (pred.smartDucking)
    {
        std::snprintf (buf, sizeof buf,
                       "Ducking to the sidechain: %.1f ms lookahead and %.0f ms hold carve a pocket, "
                       "%.0f ms release lets it come back between hits.",
                       p.lookaheadMs, p.holdMs, p.releaseMs);
        return buf;
    }
    const char* why = pred.detectedProfile == SourceProfile::Vocal       ? "smooth, even level"
                      : pred.detectedProfile == SourceProfile::Drums     ? "punch with the hits kept sharp"
                      : pred.detectedProfile == SourceProfile::Bass      ? "a steady low end"
                      : pred.detectedProfile == SourceProfile::Guitar    ? "even strums with the pick attack kept"
                      : pred.detectedProfile == SourceProfile::Keys      ? "gentle control that keeps the tone natural"
                      : pred.detectedProfile == SourceProfile::Synth     ? "a solid, upfront synth"
                      : pred.detectedProfile == SourceProfile::Strings   ? "smooth swells without pumping"
                      : pred.detectedProfile == SourceProfile::Horns     ? "tamed blasts with the bite kept"
                      : pred.detectedProfile == SourceProfile::Organ     ? "a steady organ level that still swells"
                      : pred.detectedProfile == SourceProfile::Pad       ? "a smooth, wide pad that stays put"
                      : pred.detectedProfile == SourceProfile::Woodwinds ? "even lines with the breath kept natural"
                                                                         : "glue without squashing";
    const char* attack = p.attackMs < 3.0f    ? "fast attack"
                         : p.attackMs < 15.0f ? "medium attack"
                                              : "slow attack (lets hits through)";
    const char* knee = p.kneeDb >= 8.0f ? "soft knee" : p.kneeDb >= 3.0f ? "medium knee" : "hard knee";
    int n = std::snprintf (buf, sizeof buf, "Aiming for %s: %.1f:1, %s, %s, %.0f ms release (%s %.0f dB crest).", why,
                           p.ratio, attack, knee, p.releaseMs,
                           f.crestDb > 12.0f  ? "very dynamic,"
                           : f.crestDb > 8.0f ? "dynamic,"
                                              : "already dense,",
                           f.crestDb);
    if (pred.measuredGrDb >= 0.0f && n > 0 && n < (int) sizeof buf)
        std::snprintf (buf + n, sizeof buf - (std::size_t) n, " Tested on your audio: %.1f dB on loud parts.",
                       pred.measuredGrDb);
    return buf;
}
} // namespace justcomp
