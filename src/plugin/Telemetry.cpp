#include "PluginProcessor.h"
#include <algorithm>

justCompProcessor::Telemetry justCompProcessor::getTelemetry() const
{
    Telemetry t;
    t.inputPeakDb = meterInPeakDb.load (std::memory_order_relaxed);
    t.outputPeakDb = meterOutPeakDb.load (std::memory_order_relaxed);
    t.inputPeakDbL = meterInPeakDbL.load (std::memory_order_relaxed);
    t.inputPeakDbR = meterInPeakDbR.load (std::memory_order_relaxed);
    t.outputPeakDbL = meterOutPeakDbL.load (std::memory_order_relaxed);
    t.outputPeakDbR = meterOutPeakDbR.load (std::memory_order_relaxed);
    t.outputTruePeakDb = meterOutTruePeakDb.load (std::memory_order_relaxed);
    t.detectorDb = meterDetectorDb.load (std::memory_order_relaxed);
    t.gainReductionDb = meterGrDb.load (std::memory_order_relaxed);
    t.gainReductionDbL = meterGrDbL.load (std::memory_order_relaxed);
    t.gainReductionDbR = meterGrDbR.load (std::memory_order_relaxed);
    t.gainIsBoost = meterGrBoost.load (std::memory_order_relaxed);
    t.autoLufsTrimDb = meterAutoLufsTrimDb.load (std::memory_order_relaxed);
    t.inputLufs = meterInLufs.load (std::memory_order_relaxed);
    t.outputLufs = meterOutLufs.load (std::memory_order_relaxed);
    t.outputLufsEst = t.outputLufs;
    t.crestDb = meterCrestDb.load (std::memory_order_relaxed);
    t.subRatio = meterSubRatio.load (std::memory_order_relaxed);
    t.latencySamples = reportedLatency.load (std::memory_order_relaxed);
    t.sampleRate = currentSampleRate.load (std::memory_order_relaxed);
    t.sidechainBusConnected = scBusAvailable.load (std::memory_order_relaxed);
    t.detectedProfile = (justcomp::SourceProfile) meterDetectedProfile.load (std::memory_order_relaxed);
    t.detectedConfidence = meterDetectedConf.load (std::memory_order_relaxed);
    for (std::size_t b = 0; b < t.spectralCutsDb.size(); ++b)
        t.spectralCutsDb[b] = meterSpecCutDb[b].load (std::memory_order_relaxed);
    t.tempoSync = pSyncRate->load (std::memory_order_relaxed) > 0.5f;

    t.learning = isLearning();
    t.waitingForAudio = waitingAudioState.load (std::memory_order_relaxed);
    t.learnProgress = learnProgressState.load (std::memory_order_acquire);

    t.baseParams = readBaseParams();
    if (pAutoRide->load (std::memory_order_relaxed) > 0.5f && !t.baseParams.bypass)
    {
        t.ride.thresholdDeltaDb = rideThreshDelta.load (std::memory_order_relaxed);
        t.ride.attackScale = rideAttackScale.load (std::memory_order_relaxed);
        t.ride.releaseScale = rideReleaseScale.load (std::memory_order_relaxed);
        t.ride.scHpfDeltaHz = rideScHpfDelta.load (std::memory_order_relaxed);
        t.ride.makeupDeltaDb = rideMakeupDelta.load (std::memory_order_relaxed);
        t.ride.ratioScale = rideRatioScale.load (std::memory_order_relaxed);
        t.ride.active = rideActive.load (std::memory_order_relaxed);
        t.effectiveParams = justcomp::AiEngine::combineWithRide (t.baseParams, t.ride);
    }
    else
    {
        t.effectiveParams = t.baseParams;
    }
    t.releaseSynced = applyReleaseSync (t.effectiveParams, hostBpm.load (std::memory_order_relaxed));

    return t;
}

void justCompProcessor::copySidechainHistory (std::array<float, kScHistory>& dest) const
{
    const int w = scRingWrite.load (std::memory_order_acquire);
    for (int i = 0; i < kScHistory; ++i)
        dest[(std::size_t) i] = scRing[(std::size_t) ((w + i) % kScHistory)].load (std::memory_order_relaxed);
}

void justCompProcessor::copyScopeHistory (std::array<ScopePoint, kScopePoints>& dest) const
{
    const int w = scopeWriteIdx.load (std::memory_order_acquire);
    for (int i = 0; i < kScopePoints; ++i)
    {
        const auto& slot = scopeRing[(std::size_t) ((w + i) % kScopePoints)];
        dest[(std::size_t) i] = { slot.inputDb.load (std::memory_order_relaxed),
                                  slot.outputDb.load (std::memory_order_relaxed),
                                  slot.grDb.load (std::memory_order_relaxed),
                                  slot.grDbR.load (std::memory_order_relaxed) };
    }
}

justCompProcessor::Warning justCompProcessor::currentWarning (const Telemetry& t)
{
    // ~60 Hz from the editor timer: slow average plus a 1 s min/max window of the gain reduction.
    const bool playing = t.inputLufs > -60.0f && !t.baseParams.bypass && !t.learning;
    const float gr = t.gainIsBoost ? 0.0f : t.gainReductionDb;
    warnGrAvg += 0.015f * (gr - warnGrAvg);
    warnGrMax = std::max (gr, warnGrMax - 0.125f);
    warnGrMin = std::min (gr, warnGrMin + 0.125f);

    Warning w;
    const auto& p = t.baseParams;
    if (!playing)
    {
    }
    else if (std::max (t.outputPeakDb, t.outputTruePeakDb) > -0.3f && !p.softClip)
        w = { "Output is clipping. Fix: turn on Soft Clip", "soft_clip", 1.0f };
    else if (warnGrAvg > 14.0f && p.mode == justcomp::CompMode::Compress)
        w = { "Squashing hard (" + juce::String (warnGrAvg, 0) + " dB). Fix: threshold +4 dB", "threshold",
              juce::jmin (0.0f, p.thresholdDb + 4.0f) };
    else if (t.subRatio > 0.35f && p.scHpfHz < 90.0f && warnGrMax - warnGrMin > 6.0f && !p.extSidechain)
        w = { "Bass is pumping the compressor. Fix: SC high-pass 120 Hz", "sc_hpf", 120.0f };

    if (w.paramId.isNotEmpty())
    {
        heldWarning = w;
        warnHoldTicks = 180;
    } // keep it up ~3 s so it doesn't flicker
    else if (warnHoldTicks > 0 && --warnHoldTicks == 0)
        heldWarning = {};
    return heldWarning;
}

void justCompProcessor::applyWarningFix (const Warning& w)
{
    if (auto* param = apvts.getParameter (w.paramId))
    {
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->convertTo0to1 (w.fixValue));
        param->endChangeGesture();
    }
    heldWarning = {};
    warnHoldTicks = 0;
    warnGrAvg = 0.0f;
}
