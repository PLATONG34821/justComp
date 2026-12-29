#include "PluginProcessor.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

void justCompProcessor::startLearn()
{
    {
        const juce::ScopedLock lock (learnLock);
        learnThreadCancel.store (false, std::memory_order_release);
        learnStartPosition.store (fifoWritePosition.load (std::memory_order_acquire), std::memory_order_relaxed);
        learnProgressState.store (0.0f, std::memory_order_relaxed);
        waitingAudioState.store (true, std::memory_order_relaxed);
        learnFinishRequested.store (false, std::memory_order_relaxed);
        learningState.store (true, std::memory_order_release);
        learnApplying.store (false, std::memory_order_release);
        learnGeneration.fetch_add (1, std::memory_order_release);
    }
    notify();
    sendChangeMessage();
}

void justCompProcessor::cancelLearn()
{
    invalidateLearn();
    sendChangeMessage();
}

void justCompProcessor::invalidateLearn()
{
    learnThreadCancel.store (true, std::memory_order_release);
    const juce::ScopedLock lock (learnLock);
    learningState.store (false, std::memory_order_release);
    learnApplying.store (false, std::memory_order_release);
    learnFinishRequested.store (false, std::memory_order_relaxed);
    waitingAudioState.store (false, std::memory_order_relaxed);
    learnProgressState.store (0.0f, std::memory_order_relaxed);
    learnGeneration.fetch_add (1, std::memory_order_release);
}

void justCompProcessor::finishLearn()
{
    {
        const juce::ScopedLock lock (learnLock);
        if (!learningState.load (std::memory_order_relaxed)) return;
        learnFinishRequested.store (true, std::memory_order_release);
    }
    notify();
}

void justCompProcessor::setParameterWithGesture (juce::RangedAudioParameter& param, float normalized)
{
    // A host can load a preset from inside a Learn parameter's gesture or value callback.
    const bool hasGesture = activeLearnGesture.load (std::memory_order_acquire) == &param;
    if (!hasGesture) param.beginChangeGesture();
    param.setValueNotifyingHost (normalized);
    if (!hasGesture) param.endChangeGesture();
}

void justCompProcessor::applyCompParamsToHost (const justcomp::CompParams& p,
                                               std::optional<std::uint64_t> generation, bool resetNeutral,
                                               bool smartDucking)
{
    const auto isCurrent = [&]
    {
        return !generation || (*generation == learnGeneration.load (std::memory_order_acquire) &&
                               suppressIntensityCallback.load (std::memory_order_acquire) == 0);
    };
    if (!isCurrent()) return;
    if (resetNeutral) undoManager.beginNewTransaction ("Smart Learn");

    const auto setParam = [&] (const char* id, float plainValue)
    {
        if (!isCurrent()) return;
        if (auto* param = apvts.getParameter (id))
        {
            const float norm = param->convertTo0to1 (plainValue);
            if (!generation)
            {
                setParameterWithGesture (*param, norm);
                return;
            }

            const auto previous = activeLearnGesture.exchange (param, std::memory_order_acq_rel);
            const bool ownGesture = previous != param;
            if (ownGesture) param->beginChangeGesture();
            bool wroteValue = false;
            {
                const juce::ScopedLock lock (learnLock);
                if (isCurrent())
                {
                    // The plain JUCE parameters used by this processor only store the value here.
                    // Serialize the write with invalidation, then let JUCE notify listeners outside the lock.
                    param->setValue (norm);
                    wroteValue = true;
                }
            }
            if (wroteValue)
            {
                const auto notifiedValue = param->getValue();
                param->sendValueChangedMessageToListeners (notifiedValue);
                // A reentrant preset load can change the parameter before all listeners have seen this event.
                const auto currentValue = param->getValue();
                if (!isCurrent() && !juce::approximatelyEqual (currentValue, notifiedValue))
                    param->sendValueChangedMessageToListeners (currentValue);
            }
            if (ownGesture) param->endChangeGesture();
            activeLearnGesture.store (previous, std::memory_order_release);
        }
    };

    if (smartDucking) setParam ("auto_makeup", 0.0f);
    setParam ("threshold", p.thresholdDb);
    setParam ("ratio", p.ratio);
    setParam ("attack", p.attackMs);
    setParam ("release", p.releaseMs);
    setParam ("knee", p.kneeDb);
    setParam ("sc_hpf", p.scHpfHz);
    setParam ("makeup", p.makeupDb);
    setParam ("mode", 0.0f); // Smart Learn targets assume downward compression
    setParam ("style", (float) (int) p.style);
    setParam ("lookahead", p.lookaheadMs);
    setParam ("stereo_link", p.stereoLink * 100.0f);
    setParam ("soft_clip", p.softClip ? 1.0f : 0.0f);
    setParam ("oversampling", (float) p.oversamplingOrder);
    setParam ("hold", p.holdMs);
    setParam ("range", p.rangeDb);
    setParam ("rms_mix", p.rmsMix * 100.0f);
    setParam ("rms_length", p.rmsLengthMs);
    setParam ("sc_lpf", p.scLpfHz);
    setParam ("sc_hpf_slope", (float) p.scHpfSlope);
    setParam ("sc_shelf_freq", p.scShelfHz);
    setParam ("sc_shelf_gain", p.scShelfDb);
    setParam ("auto_release", p.autoRelease ? 1.0f : 0.0f);
    setParam ("feedback", p.feedback ? 1.0f : 0.0f);
    setParam ("spectral", p.spectral * 100.0f);
    if (resetNeutral)
    {
        // Clear any leftover preset settings (M/S, parallel mix, narrow SC bells, Delta/SC listen).
        setParam ("mix", 100.0f);
        setParam ("stereo_mode", 0.0f);
        setParam ("os_phase", 0.0f);
        setParam ("floor", -72.0f);
        setParam ("sc_gain", 0.0f);
        setParam ("sc_lpf_slope", 0.0f);
        setParam ("sc_bell_freq", 3000.0f);
        setParam ("sc_bell_gain", 0.0f);
        setParam ("sc_bell_q", 1.2f);
        setParam ("sc_bell2_freq", 1000.0f);
        setParam ("sc_bell2_gain", 0.0f);
        setParam ("sc_bell2_q", 1.2f);
        setParam ("listen", 0.0f);
        setParam ("clip_ceiling", -0.1f);
        setParam ("tp_ceiling", 0.0f);
        setParam ("midi_sc", 0.0f);
        setParam ("sync_rate", 0.0f);
        setParam ("release_sync", 0.0f);
        setParam ("drive", 0.0f);
        setParam ("drive_pos", 0.0f);
        setParam ("spec_low", 20.0f);
        setParam ("spec_high", 20000.0f);
        setParam ("spec_tilt", 0.0f);
        setParam ("spec_select", 50.0f);
        setParam ("peak_release", 0.0f);
        setParam ("rms_release", 0.0f);
        setParam ("crest", 7.2f);
    }
    if (pBypass->load (std::memory_order_relaxed) > 0.5f) setParam ("bypass", 0.0f);
}

void justCompProcessor::parameterChanged (const juce::String& parameterID, float)
{
    const bool onMessageThread = juce::MessageManager::existsAndIsCurrentThread();
    if (parameterID == "lookahead" || parameterID == "oversampling" || parameterID == "os_phase" ||
        parameterID == "soft_clip" || parameterID == "tp_ceiling")
    {
        if (onMessageThread)
        {
            const int totalLat =
                justcomp::Compressor::latencyFor (readBaseParams(), currentSampleRate.load (std::memory_order_relaxed));
            if (reportedLatency.exchange (totalLat, std::memory_order_relaxed) != totalLat)
                setLatencySamples (totalLat);
        }
        else
        {
            latencyDirty.store (true, std::memory_order_release);
        }
        return;
    }

    if (parameterID == "auto_ride")
    {
        if (pAutoRide->load (std::memory_order_relaxed) <= 0.5f)
        {
            rideThreshDelta.store (0.0f, std::memory_order_relaxed);
            rideAttackScale.store (1.0f, std::memory_order_relaxed);
            rideReleaseScale.store (1.0f, std::memory_order_relaxed);
            rideScHpfDelta.store (0.0f, std::memory_order_relaxed);
            rideMakeupDelta.store (0.0f, std::memory_order_relaxed);
            rideRatioScale.store (1.0f, std::memory_order_relaxed);
            rideActive.store (false, std::memory_order_relaxed);
        }
        return;
    }

    const auto generation = learnGeneration.load (std::memory_order_acquire);
    if (suppressIntensityCallback.load (std::memory_order_relaxed) > 0 ||
        !hasLearned.load (std::memory_order_acquire))
        return;

    if (!onMessageThread)
    {
        aiIntensityDirty.store (true, std::memory_order_release);
        return;
    }

    messageBridge.post ([this, generation] { applyIntensityUpdate (generation); });
}

void justCompProcessor::applyIntensityUpdate (std::uint64_t generation)
{
    justcomp::AiPrediction copy;
    {
        const juce::ScopedLock lock (learnLock);
        if (generation != learnGeneration.load (std::memory_order_relaxed) ||
            suppressIntensityCallback.load (std::memory_order_acquire) > 0 ||
            !hasLearned.load (std::memory_order_acquire))
            return;
        const juce::ScopedLock sl (stateLock);
        copy = learnedPrediction;
    }
    const float intensity = pIntensity->load (std::memory_order_relaxed) * 0.01f;
    const bool autoMakeup = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;
    const auto goal =
        (justcomp::AiGoal) std::clamp ((int) std::round (pAiGoal->load (std::memory_order_relaxed)), 0, 4);
    const auto updated = justcomp::AiEngine::applyIntensity (copy, intensity, autoMakeup, goal);
    applyCompParamsToHost (updated, generation);
    sendChangeMessage();
}

void justCompProcessor::handleDispatchTick()
{
    if (latencyDirty.exchange (false, std::memory_order_acq_rel))
    {
        const int totalLat =
            justcomp::Compressor::latencyFor (readBaseParams(), currentSampleRate.load (std::memory_order_relaxed));
        if (reportedLatency.exchange (totalLat, std::memory_order_relaxed) != totalLat) setLatencySamples (totalLat);
    }
    if (aiIntensityDirty.exchange (false, std::memory_order_acq_rel))
    {
        if (suppressIntensityCallback.load (std::memory_order_acquire) == 0 &&
            hasLearned.load (std::memory_order_acquire))
            applyIntensityUpdate (learnGeneration.load (std::memory_order_acquire));
    }
}

void justCompProcessor::run()
{
    juce::ScopedNoDenormals noDenormals;
    std::vector<float> tempL (4096), tempR (4096);
    justcomp::FeatureAnalyzer learnAnalyzer;
    std::vector<float> learnAudioPendingL, learnAudioPendingR;
    std::uint64_t fifoReadPosition = 0;
    std::uint64_t captureGeneration = 0;
    std::uint64_t captureStartPosition = 0;
    double captureRate = 48000.0;
    int framesSinceRide = 0;
    int framesSinceClassify = 0;

    while (!threadShouldExit())
    {
        const bool reconfigured = analyzerNeedsPrepare.exchange (false, std::memory_order_acq_rel);
        if (reconfigured)
        {
            // Drain stale stream samples on the reader thread instead of resetting the FIFO from prepareToPlay.
            if (const int stale = audioFifo.getNumReady(); stale > 0)
            {
                const auto drained = audioFifo.read (stale);
                fifoReadPosition += (std::uint64_t) (drained.blockSize1 + drained.blockSize2);
            }
            captureRate = currentSampleRate.load (std::memory_order_relaxed);
            analyzer.prepare (captureRate);
            aiEngine.resetAutoRide();
        }

        const auto generation = learnGeneration.load (std::memory_order_acquire);
        if (reconfigured || captureGeneration != generation)
        {
            captureGeneration = generation;
            captureStartPosition = learnStartPosition.load (std::memory_order_relaxed);
            learnAudioPendingL.clear();
            learnAudioPendingR.clear();
            if (learningState.load (std::memory_order_acquire))
            {
                learnAnalyzer.prepare (captureRate);
                learnAudioPendingL.reserve ((std::size_t) (15.5 * captureRate));
                learnAudioPendingR.reserve ((std::size_t) (15.5 * captureRate));
            }
        }

        const bool finishNow = learningState.load (std::memory_order_acquire) &&
                               learnFinishRequested.load (std::memory_order_acquire) &&
                               learnAnalyzer.activeLearnFrames() >= kLearnFramesMin;

        int ready = audioFifo.getNumReady();
        if (ready <= 0 && !finishNow)
        {
            wait (25);
            continue;
        }

        int completedFrames = 0;
        int completedLearnFrames = 0;
        while (ready > 0 && !threadShouldExit() && generation == learnGeneration.load (std::memory_order_acquire))
        {
            const int chunk = std::min (ready, (int) tempL.size());
            std::size_t samples = 0;
            std::uint64_t firstPosition = 0;
            {
                const auto scope = audioFifo.read (chunk);
                if (scope.blockSize1 > 0)
                {
                    std::copy_n (fifoL.data() + scope.startIndex1, scope.blockSize1, tempL.data());
                    std::copy_n (fifoR.data() + scope.startIndex1, scope.blockSize1, tempR.data());
                }
                if (scope.blockSize2 > 0)
                {
                    std::copy_n (fifoL.data() + scope.startIndex2, scope.blockSize2, tempL.data() + scope.blockSize1);
                    std::copy_n (fifoR.data() + scope.startIndex2, scope.blockSize2, tempR.data() + scope.blockSize1);
                }
                samples = (std::size_t) (scope.blockSize1 + scope.blockSize2);
                firstPosition = fifoReadPosition;
                fifoReadPosition += samples;
            }
            completedFrames += analyzer.pushSamples (tempL.data(), tempR.data(), samples);
            ready = audioFifo.getNumReady();

            // The rolling analyzer sees the full stream. Learn starts at the sample boundary recorded by Start.
            if (learningState.load (std::memory_order_relaxed) &&
                generation == learnGeneration.load (std::memory_order_acquire) &&
                fifoReadPosition > captureStartPosition)
            {
                const auto offset = (std::size_t) (std::max (captureStartPosition, firstPosition) - firstPosition);
                const auto captureSamples = samples - offset;
                const auto* left = tempL.data() + offset;
                const auto* right = tempR.data() + offset;
                completedLearnFrames += learnAnalyzer.pushSamples (left, right, captureSamples);

                // Retain the audible portion to test the candidate compressor settings afterwards.
                if (learnAudioPendingL.size() < (std::size_t) (15.0 * captureRate) && captureSamples > 0)
                {
                    const auto mmL = juce::FloatVectorOperations::findMinAndMax (left, captureSamples);
                    const auto mmR = juce::FloatVectorOperations::findMinAndMax (right, captureSamples);
                    const float peak = std::max ({ std::fabs (mmL.getStart()), std::fabs (mmL.getEnd()),
                                                   std::fabs (mmR.getStart()), std::fabs (mmR.getEnd()) });
                    if (peak > juce::Decibels::decibelsToGain (-58.0f))
                    {
                        learnAudioPendingL.insert (learnAudioPendingL.end(), left, left + captureSamples);
                        learnAudioPendingR.insert (learnAudioPendingR.end(), right, right + captureSamples);
                    }
                }
            }
        }

        if (completedFrames <= 0 && completedLearnFrames <= 0 && !finishNow) continue;

        meterInLufs.store (analyzer.recentLufs (60), std::memory_order_relaxed);

        framesSinceClassify += completedFrames;
        if (framesSinceClassify >= 25)
        {
            framesSinceClassify = 0;
            const auto recent = analyzer.computeRecentFeatures (200);
            if (recent.valid)
            {
                justcomp::SourceProfile top = justcomp::SourceProfile::Auto;
                float conf = 0.0f;
                justcomp::AiEngine::classify (recent, top, conf);
                meterCrestDb.store (recent.crestDb, std::memory_order_relaxed);
                meterSubRatio.store (recent.subEnergyRatio, std::memory_order_relaxed);
                meterDetectedProfile.store ((int) top, std::memory_order_relaxed);
                meterDetectedConf.store (conf, std::memory_order_relaxed);
            }
        }

        // Option A: Smart Learn state machine (15 s of active audio, or Finish after 3 s)
        bool completeLearn = false;
        if (learningState.load (std::memory_order_acquire))
        {
            const juce::ScopedLock lock (learnLock);
            if (generation == learnGeneration.load (std::memory_order_relaxed) &&
                learningState.load (std::memory_order_relaxed))
            {
                const int activeFrames = learnAnalyzer.activeLearnFrames();
                const bool silentNow = learnAnalyzer.recentPeakDb (20) < -58.0f;
                completeLearn = activeFrames >= kLearnFramesNeeded ||
                                (activeFrames >= kLearnFramesMin && learnFinishRequested.load (std::memory_order_relaxed));
                if (completeLearn)
                {
                    // Keep isLearning() true until the message thread applies this session's result.
                    learnApplying.store (true, std::memory_order_release);
                    learningState.store (false, std::memory_order_release);
                    learnFinishRequested.store (false, std::memory_order_relaxed);
                }
                waitingAudioState.store (silentNow && !completeLearn, std::memory_order_relaxed);
                learnProgressState.store (completeLearn ? 1.0f : (float) activeFrames / (float) kLearnFramesNeeded,
                                          std::memory_order_release);
            }
        }

        if (completeLearn && generation == learnGeneration.load (std::memory_order_acquire))
        {
            const auto feat = learnAnalyzer.computeLearnFeatures();
            const auto selProfile = (justcomp::SourceProfile) std::clamp ((int) std::round (pProfile->load()), 0,
                                                                          justcomp::kNumProfiles);
            const float intensity = pIntensity->load (std::memory_order_relaxed) * 0.01f;
            const bool autoMakeup = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;
            const int syncIdx = std::clamp ((int) std::round (pSyncRate->load (std::memory_order_relaxed)), 0, 7);
            const bool midiActive = pMidiSc->load (std::memory_order_relaxed) > 0.5f || syncIdx > 0;
            const bool extSc = pExtSc->load (std::memory_order_relaxed) > 0.5f &&
                               scBusAvailable.load (std::memory_order_relaxed) && !midiActive;
            const auto goal =
                (justcomp::AiGoal) std::clamp ((int) std::round (pAiGoal->load (std::memory_order_relaxed)), 0, 4);

            auto pred = justcomp::AiEngine::predictSmartLearn (feat, selProfile, intensity, autoMakeup, extSc, goal);
            justcomp::AiEngine::refineOnAudio (pred, intensity, autoMakeup, learnAudioPendingL.data(),
                                               learnAudioPendingR.data(), learnAudioPendingL.size(), captureRate,
                                               &learnThreadCancel);
            if (threadShouldExit() || generation != learnGeneration.load (std::memory_order_acquire)) continue;

            const auto sep = juce::String::fromUTF8 ("  \xc2\xb7  ");
            const auto source = pred.smartDucking ? juce::String ("Smart Duck")
                                                 : juce::String (justcomp::profileName (pred.detectedProfile));
            const auto summary = source + sep + justcomp::styleName (pred.params.style) + sep +
                                 juce::String (feat.lufsIntegrated, 1) + " LUFS";
            const auto explanation = juce::String (justcomp::AiEngine::explain (pred));
            auto pendingL = std::make_shared<std::vector<float>> (std::move (learnAudioPendingL));
            auto pendingR = std::make_shared<std::vector<float>> (std::move (learnAudioPendingR));
            messageBridge.post (
                [this, generation, pred, summary, explanation, rate = captureRate, pendingL, pendingR]
                {
                    applyCompParamsToHost (pred.params, generation, true, pred.smartDucking);

                    {
                        const juce::ScopedLock lock (learnLock);
                        if (generation != learnGeneration.load (std::memory_order_relaxed) ||
                            suppressIntensityCallback.load (std::memory_order_acquire) > 0)
                            return;
                        const juce::ScopedLock sl (stateLock);
                        learnedPrediction = pred;
                        learnAudioL.swap (*pendingL);
                        learnAudioR.swap (*pendingR);
                        learnAudioRate = rate;
                        lastExplanation = explanation;
                        lastSummary = summary;
                        hasLearned.store (true, std::memory_order_release);
                        meterDetectedProfile.store ((int) pred.detectedProfile, std::memory_order_relaxed);
                        meterDetectedConf.store (pred.confidence, std::memory_order_relaxed);
                        learnApplying.store (false, std::memory_order_release);
                    }
                    sendChangeMessage();
                });
        }

        // Option C: Continuous Live Auto-Ride (~every 80 ms)
        framesSinceRide += completedFrames;
        if (framesSinceRide >= 8)
        {
            framesSinceRide = 0;
            if (pAutoRide->load (std::memory_order_relaxed) > 0.5f)
            {
                const auto shortF = analyzer.computeRecentFeatures (40);
                const auto phraseF = analyzer.computeRecentFeatures (250);
                const auto base = readBaseParams();
                const float intensity = pIntensity->load (std::memory_order_relaxed) * 0.01f;
                const bool autoMakeup = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;

                justcomp::SignalFeatures learnedFeat{};
                if (hasLearned.load (std::memory_order_acquire))
                {
                    justcomp::AiPrediction lp;
                    {
                        const juce::ScopedLock sl (stateLock);
                        lp = learnedPrediction;
                    }
                    const auto goal = (justcomp::AiGoal) std::clamp (
                        (int) std::round (pAiGoal->load (std::memory_order_relaxed)), 0, 4);
                    const float expectedThresh =
                        justcomp::AiEngine::applyIntensity (lp, intensity, autoMakeup, goal).thresholdDb;
                    if (!lp.smartDucking && lp.learnedFeatures.valid &&
                        std::fabs (base.thresholdDb - expectedThresh) < 6.0f)
                    {
                        learnedFeat = lp.learnedFeatures;
                    }
                }

                const auto offsets = aiEngine.updateAutoRide (shortF, phraseF, base, intensity, autoMakeup,
                                                              learnedFeat.valid ? &learnedFeat : nullptr);
                rideThreshDelta.store (offsets.thresholdDeltaDb, std::memory_order_relaxed);
                rideAttackScale.store (offsets.attackScale, std::memory_order_relaxed);
                rideReleaseScale.store (offsets.releaseScale, std::memory_order_relaxed);
                rideScHpfDelta.store (offsets.scHpfDeltaHz, std::memory_order_relaxed);
                rideMakeupDelta.store (offsets.makeupDeltaDb, std::memory_order_relaxed);
                rideRatioScale.store (offsets.ratioScale, std::memory_order_relaxed);
                rideActive.store (offsets.active, std::memory_order_relaxed);
            }
            else
            {
                aiEngine.resetAutoRide();
                rideActive.store (false, std::memory_order_relaxed);
            }
        }
    }
}

juce::String justCompProcessor::statusLine() const
{
    const juce::ScopedLock sl (stateLock);
    return lastSummary;
}

juce::String justCompProcessor::explanation() const
{
    const juce::ScopedLock sl (stateLock);
    return lastExplanation;
}
