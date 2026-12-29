#include "PluginProcessor.h"
#include "StateParameters.h"
#include <algorithm>
#include <cmath>

void justCompProcessor::undo()
{
    if (undoManager.undo()) sendChangeMessage();
}

void justCompProcessor::redo()
{
    if (undoManager.redo()) sendChangeMessage();
}

void justCompProcessor::toggleAbSlot()
{
    abSlots[(std::size_t) activeAbSlot] = createStateTree();
    const int next = 1 - activeAbSlot;
    activeAbSlot = next;
    const auto& tree = abSlots[(std::size_t) next];
    if (!tree.isValid())
    {
        abSlots[(std::size_t) next] = createStateTree();
        sendChangeMessage();
        return;
    }

    suppressIntensityCallback.fetch_add (1, std::memory_order_acq_rel);
    invalidateLearn();
    undoManager.beginNewTransaction ("Switch A/B");
    {
        const juce::ScopedLock sl (stateLock);
        const bool sameLearned =
            (bool) tree.getProperty ("hasLearned", false) == hasLearned.load (std::memory_order_relaxed) &&
            tree.getProperty ("learnedExplanation", juce::String()).toString() == lastExplanation;
        restoreLearnedFromTree (tree, sameLearned);
    }
    for (auto* param : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (const auto child = tree.getChildWithProperty ("id", rp->paramID); child.hasProperty ("value"))
            {
                const float norm = rp->convertTo0to1 ((float) child.getProperty ("value"));
                if (std::abs (rp->getValue() - norm) > 1.0e-6f)
                    setParameterWithGesture (*rp, norm);
            }
    syncCurrentProgramFromPresetName();
    suppressIntensityCallback.fetch_sub (1, std::memory_order_acq_rel);
    sendChangeMessage();
}

void justCompProcessor::copyAbSlot()
{
    abSlots[(std::size_t) (1 - activeAbSlot)] = createStateTree();
    sendChangeMessage();
}

void justCompProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    copyXmlToBinary (*createStateXml(), destData);
}

juce::ValueTree justCompProcessor::createStateTree()
{
    auto tree = apvts.copyState();
    for (auto* param : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (auto child = tree.getChildWithProperty ("id", rp->paramID); child.isValid())
                child.setProperty ("value", rp->convertFrom0to1 (rp->getValue()), nullptr);
    {
        const juce::ScopedLock sl (stateLock);
        tree.setProperty ("stateVersion", kStateVersion, nullptr);
        tree.setProperty ("hasLearned", hasLearned.load (std::memory_order_relaxed), nullptr);
        tree.setProperty ("learnedSummary", lastSummary, nullptr);
        tree.setProperty ("learnedExplanation", lastExplanation, nullptr);
        tree.setProperty ("presetName", currentPreset.name, nullptr);
        if (hasLearned.load (std::memory_order_relaxed))
        {
            tree.setProperty ("ai_targetGr", learnedPrediction.baseTargetGrDb, nullptr);
            tree.setProperty ("ai_refDb", learnedPrediction.referenceLevelDb, nullptr);
            tree.setProperty ("ai_peakDb", learnedPrediction.peakCeilingDb, nullptr);
            tree.setProperty ("ai_ratio", learnedPrediction.params.ratio, nullptr);
            tree.setProperty ("ai_attack", learnedPrediction.params.attackMs, nullptr);
            tree.setProperty ("ai_release", learnedPrediction.params.releaseMs, nullptr);
            tree.setProperty ("ai_knee", learnedPrediction.params.kneeDb, nullptr);
            tree.setProperty ("ai_scHpf", learnedPrediction.params.scHpfHz, nullptr);
            tree.setProperty ("ai_lookahead", learnedPrediction.params.lookaheadMs, nullptr);
            tree.setProperty ("ai_link", learnedPrediction.params.stereoLink, nullptr);
            tree.setProperty ("ai_hold", learnedPrediction.params.holdMs, nullptr);
            tree.setProperty ("ai_range", learnedPrediction.params.rangeDb, nullptr);
            tree.setProperty ("ai_rmsMix", learnedPrediction.params.rmsMix, nullptr);
            tree.setProperty ("ai_rmsLen", learnedPrediction.params.rmsLengthMs, nullptr);
            tree.setProperty ("ai_scLpf", learnedPrediction.params.scLpfHz, nullptr);
            tree.setProperty ("ai_scHpfSlope", learnedPrediction.params.scHpfSlope, nullptr);
            tree.setProperty ("ai_scShelfHz", learnedPrediction.params.scShelfHz, nullptr);
            tree.setProperty ("ai_scShelfDb", learnedPrediction.params.scShelfDb, nullptr);
            tree.setProperty ("ai_style", (int) learnedPrediction.params.style, nullptr);
            tree.setProperty ("ai_autoRel", learnedPrediction.params.autoRelease, nullptr);
            tree.setProperty ("ai_feedback", learnedPrediction.params.feedback, nullptr);
            tree.setProperty ("ai_spectral", learnedPrediction.params.spectral, nullptr);
            tree.setProperty ("ai_softClip", learnedPrediction.params.softClip, nullptr);
            tree.setProperty ("ai_os", learnedPrediction.params.oversamplingOrder, nullptr);
            tree.setProperty ("ai_ducking", learnedPrediction.smartDucking, nullptr);
            tree.setProperty ("ai_profile", (int) learnedPrediction.detectedProfile, nullptr);
            tree.setProperty ("ai_conf", learnedPrediction.confidence, nullptr);
            tree.setProperty ("ai_featValid", learnedPrediction.learnedFeatures.valid, nullptr);
            tree.setProperty ("ai_lufs", learnedPrediction.learnedFeatures.lufsIntegrated, nullptr);
            tree.setProperty ("ai_peak", learnedPrediction.learnedFeatures.peakDb, nullptr);
            tree.setProperty ("ai_p90Db", learnedPrediction.learnedFeatures.rmsP90Db, nullptr);
            tree.setProperty ("ai_p50Db", learnedPrediction.learnedFeatures.rmsP50Db, nullptr);
            tree.setProperty ("ai_p10Db", learnedPrediction.learnedFeatures.rmsP10Db, nullptr);
            tree.setProperty ("ai_spread", learnedPrediction.learnedFeatures.dynamicSpreadDb, nullptr);
            tree.setProperty ("ai_sharp", learnedPrediction.learnedFeatures.attackSharpness, nullptr);
            tree.setProperty ("ai_trans", learnedPrediction.learnedFeatures.transientDensity, nullptr);
            tree.setProperty ("ai_decay", learnedPrediction.learnedFeatures.decayRate, nullptr);
            tree.setProperty ("ai_sub", learnedPrediction.learnedFeatures.subEnergyRatio, nullptr);
            tree.setProperty ("ai_crest", learnedPrediction.learnedFeatures.crestDb, nullptr);
            tree.setProperty ("ai_trim", learnedPrediction.thresholdTrimDb, nullptr);
            tree.setProperty ("ai_measuredGr", learnedPrediction.measuredGrDb, nullptr);
            tree.setProperty ("ai_goal", (int) learnedPrediction.goal, nullptr);

            const auto& base =
                learnedPrediction.hasBaseParams ? learnedPrediction.baseParams : learnedPrediction.params;
            tree.setProperty ("ai_hasBase", true, nullptr);
            tree.setProperty ("ai_base_thresh", base.thresholdDb, nullptr);
            tree.setProperty ("ai_base_makeup", base.makeupDb, nullptr);
            tree.setProperty ("ai_base_ratio", base.ratio, nullptr);
            tree.setProperty ("ai_base_attack", base.attackMs, nullptr);
            tree.setProperty ("ai_base_release", base.releaseMs, nullptr);
            tree.setProperty ("ai_base_knee", base.kneeDb, nullptr);
            tree.setProperty ("ai_base_scHpf", base.scHpfHz, nullptr);
            tree.setProperty ("ai_base_lookahead", base.lookaheadMs, nullptr);
            tree.setProperty ("ai_base_link", base.stereoLink, nullptr);
            tree.setProperty ("ai_base_hold", base.holdMs, nullptr);
            tree.setProperty ("ai_base_range", base.rangeDb, nullptr);
            tree.setProperty ("ai_base_rmsMix", base.rmsMix, nullptr);
            tree.setProperty ("ai_base_rmsLen", base.rmsLengthMs, nullptr);
            tree.setProperty ("ai_base_scLpf", base.scLpfHz, nullptr);
            tree.setProperty ("ai_base_scHpfSlope", base.scHpfSlope, nullptr);
            tree.setProperty ("ai_base_scShelfHz", base.scShelfHz, nullptr);
            tree.setProperty ("ai_base_scShelfDb", base.scShelfDb, nullptr);
            tree.setProperty ("ai_base_style", (int) base.style, nullptr);
            tree.setProperty ("ai_base_autoRel", base.autoRelease, nullptr);
            tree.setProperty ("ai_base_feedback", base.feedback, nullptr);
            tree.setProperty ("ai_base_spectral", base.spectral, nullptr);
            tree.setProperty ("ai_base_softClip", base.softClip, nullptr);
            tree.setProperty ("ai_base_os", base.oversamplingOrder, nullptr);
        }
    }
    return tree;
}

std::unique_ptr<juce::XmlElement> justCompProcessor::createStateXml()
{
    return createStateTree().createXml();
}

void justCompProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (xml != nullptr) applyStateXml (*xml, true);
}

void justCompProcessor::restoreLearnedFromTree (const juce::ValueTree& tree, bool keepLearnAudio)
{
    const bool learned = (bool) tree.getProperty ("hasLearned", false);
    lastSummary = tree.getProperty ("learnedSummary", juce::String()).toString();
    lastExplanation = tree.getProperty ("learnedExplanation", juce::String()).toString();
    if (!keepLearnAudio)
    {
        learnAudioL.clear(); // the audio itself isn't saved; Learn again to test or match
        learnAudioR.clear();
    }
    if (tree.hasProperty ("presetName")) currentPreset.name = tree.getProperty ("presetName").toString();
    if (learned)
    {
        learnedPrediction = {};
        auto finiteLimit = [] (float lo, float hi, float fallback, const juce::var& v) -> float
        {
            const float f = (float) v;
            return std::isfinite (f) ? juce::jlimit (lo, hi, f) : fallback;
        };
        auto restoreParams = [&] (justcomp::CompParams& dst, const juce::String& pfx, const justcomp::CompParams* fb)
        {
            auto prop = [&] (const char* name, float defVal) -> juce::var
            {
                const auto key = pfx + name;
                return tree.hasProperty (key) ? tree.getProperty (key) : juce::var (defVal);
            };
            dst.ratio = finiteLimit (1.0f, 100.0f, fb ? fb->ratio : 4.0f, prop ("ratio", fb ? fb->ratio : 4.0f));
            dst.attackMs =
                finiteLimit (0.01f, 250.0f, fb ? fb->attackMs : 10.0f, prop ("attack", fb ? fb->attackMs : 10.0f));
            dst.releaseMs =
                finiteLimit (5.0f, 2500.0f, fb ? fb->releaseMs : 120.0f, prop ("release", fb ? fb->releaseMs : 120.0f));
            dst.kneeDb = finiteLimit (0.0f, 60.0f, fb ? fb->kneeDb : 6.0f, prop ("knee", fb ? fb->kneeDb : 6.0f));
            dst.scHpfHz =
                finiteLimit (20.0f, 400.0f, fb ? fb->scHpfHz : 60.0f, prop ("scHpf", fb ? fb->scHpfHz : 60.0f));
            dst.lookaheadMs = finiteLimit (-20.0f, 20.0f, fb ? fb->lookaheadMs : 0.0f,
                                           prop ("lookahead", fb ? fb->lookaheadMs : 0.0f));
            dst.stereoLink =
                finiteLimit (0.0f, 1.0f, fb ? fb->stereoLink : 1.0f, prop ("link", fb ? fb->stereoLink : 1.0f));
            dst.holdMs = finiteLimit (0.0f, 500.0f, fb ? fb->holdMs : 0.0f, prop ("hold", fb ? fb->holdMs : 0.0f));
            dst.rangeDb = finiteLimit (0.0f, 48.0f, fb ? fb->rangeDb : 48.0f, prop ("range", fb ? fb->rangeDb : 48.0f));
            dst.rmsMix = finiteLimit (0.0f, 1.0f, fb ? fb->rmsMix : 0.0f, prop ("rmsMix", fb ? fb->rmsMix : 0.0f));
            dst.rmsLengthMs =
                finiteLimit (1.0f, 300.0f, fb ? fb->rmsLengthMs : 30.0f, prop ("rmsLen", fb ? fb->rmsLengthMs : 30.0f));
            dst.scLpfHz = finiteLimit (1000.0f, 20000.0f, fb ? fb->scLpfHz : 20000.0f,
                                       prop ("scLpf", fb ? fb->scLpfHz : 20000.0f));
            dst.scHpfSlope = juce::jlimit (0, 2, (int) tree.getProperty (pfx + "scHpfSlope", fb ? fb->scHpfSlope : 0));
            dst.scShelfHz = finiteLimit (1000.0f, 16000.0f, fb ? fb->scShelfHz : 8000.0f,
                                         prop ("scShelfHz", fb ? fb->scShelfHz : 8000.0f));
            dst.scShelfDb = finiteLimit (-18.0f, 18.0f, fb ? fb->scShelfDb : 0.0f,
                                         prop ("scShelfDb", fb ? fb->scShelfDb : 0.0f));
            dst.style = (justcomp::CompStyle) juce::jlimit (
                0, justcomp::kNumStyles - 1, (int) tree.getProperty (pfx + "style", fb ? (int) fb->style : 1));
            dst.autoRelease = (bool) tree.getProperty (pfx + "autoRel", fb ? fb->autoRelease : false);
            dst.feedback = (bool) tree.getProperty (pfx + "feedback", fb ? fb->feedback : false);
            dst.spectral =
                finiteLimit (0.0f, 1.0f, fb ? fb->spectral : 0.0f, prop ("spectral", fb ? fb->spectral : 0.0f));
            dst.softClip = (bool) tree.getProperty (pfx + "softClip", fb ? fb->softClip : false);
            dst.oversamplingOrder =
                juce::jlimit (0, 4, (int) tree.getProperty (pfx + "os", fb ? fb->oversamplingOrder : 0));
        };

        learnedPrediction.baseTargetGrDb =
            finiteLimit (0.5f, 16.0f, 5.0f, tree.getProperty ("ai_targetGr", 5.0));
        learnedPrediction.referenceLevelDb =
            finiteLimit (-60.0f, 0.0f, -16.0f, tree.getProperty ("ai_refDb", -16.0));
        learnedPrediction.peakCeilingDb =
            finiteLimit (-60.0f, 0.0f, -6.0f, tree.getProperty ("ai_peakDb", -6.0));
        restoreParams (learnedPrediction.params, "ai_", nullptr);
        if ((bool) tree.getProperty ("ai_hasBase", false) || tree.hasProperty ("ai_base_ratio"))
        {
            learnedPrediction.baseParams = learnedPrediction.params;
            restoreParams (learnedPrediction.baseParams, "ai_base_", &learnedPrediction.params);
            learnedPrediction.baseParams.thresholdDb = finiteLimit (
                -60.0f, 0.0f, learnedPrediction.params.thresholdDb,
                tree.getProperty ("ai_base_thresh", learnedPrediction.params.thresholdDb));
            learnedPrediction.baseParams.makeupDb = finiteLimit (
                -24.0f, 24.0f, learnedPrediction.params.makeupDb,
                tree.getProperty ("ai_base_makeup", learnedPrediction.params.makeupDb));
            learnedPrediction.hasBaseParams = true;
        }
        else
        {
            learnedPrediction.baseParams = learnedPrediction.params;
            learnedPrediction.hasBaseParams = true;
        }
        learnedPrediction.smartDucking = (bool) tree.getProperty ("ai_ducking", false);
        learnedPrediction.detectedProfile = (justcomp::SourceProfile) juce::jlimit (
            0, justcomp::kNumProfiles, (int) tree.getProperty ("ai_profile", 1));
        learnedPrediction.confidence = finiteLimit (0.0f, 1.0f, 0.9f, tree.getProperty ("ai_conf", 0.9));
        learnedPrediction.learnedFeatures.valid = (bool) tree.getProperty ("ai_featValid", false);
        learnedPrediction.learnedFeatures.lufsIntegrated =
            finiteLimit (-70.0f, 0.0f, -24.0f, tree.getProperty ("ai_lufs", -24.0));
        learnedPrediction.learnedFeatures.peakDb =
            finiteLimit (-70.0f, 6.0f, learnedPrediction.peakCeilingDb,
                         tree.getProperty ("ai_peak", learnedPrediction.peakCeilingDb));
        learnedPrediction.learnedFeatures.rmsP90Db =
            finiteLimit (-70.0f, 0.0f, learnedPrediction.referenceLevelDb,
                         tree.getProperty ("ai_p90Db", learnedPrediction.referenceLevelDb));
        learnedPrediction.learnedFeatures.rmsP50Db =
            finiteLimit (-70.0f, 0.0f, learnedPrediction.referenceLevelDb - 4.0f,
                         tree.getProperty ("ai_p50Db", learnedPrediction.referenceLevelDb - 4.0f));
        learnedPrediction.learnedFeatures.rmsP10Db =
            finiteLimit (-70.0f, 0.0f, learnedPrediction.learnedFeatures.rmsP90Db - 8.0f,
                         tree.getProperty ("ai_p10Db", learnedPrediction.learnedFeatures.rmsP90Db - 8.0f));
        learnedPrediction.learnedFeatures.dynamicSpreadDb =
            finiteLimit (0.0f, 40.0f,
                         std::max (0.0f, learnedPrediction.learnedFeatures.rmsP90Db -
                                             learnedPrediction.learnedFeatures.rmsP10Db),
                         tree.getProperty ("ai_spread",
                                           std::max (0.0f, learnedPrediction.learnedFeatures.rmsP90Db -
                                                               learnedPrediction.learnedFeatures.rmsP10Db)));
        learnedPrediction.learnedFeatures.attackSharpness =
            finiteLimit (0.0f, 40.0f, 7.0f, tree.getProperty ("ai_sharp", 7.0));
        learnedPrediction.learnedFeatures.transientDensity =
            finiteLimit (0.0f, 30.0f, 4.0f, tree.getProperty ("ai_trans", 4.0));
        learnedPrediction.learnedFeatures.decayRate =
            finiteLimit (0.0f, 20.0f, 2.0f, tree.getProperty ("ai_decay", 2.0));
        learnedPrediction.learnedFeatures.subEnergyRatio =
            finiteLimit (0.0f, 1.0f, 0.35f, tree.getProperty ("ai_sub", 0.35));
        learnedPrediction.learnedFeatures.crestDb = finiteLimit (0.0f, 40.0f, 10.0f, tree.getProperty ("ai_crest", 10.0));
        learnedPrediction.thresholdTrimDb =
            finiteLimit (-12.0f, 12.0f, 0.0f, tree.getProperty ("ai_trim", 0.0));
        learnedPrediction.measuredGrDb =
            finiteLimit (-1.0f, 60.0f, -1.0f, tree.getProperty ("ai_measuredGr", -1.0));
        learnedPrediction.goal = (justcomp::AiGoal) juce::jlimit (0, 4, (int) tree.getProperty ("ai_goal", 0));
    }
    hasLearned.store (learned, std::memory_order_release);
}

void justCompProcessor::applyStateXml (const juce::XmlElement& xml, bool snapDsp)
{
    if (!xml.hasTagName (apvts.state.getType())) return;

    auto tree = juce::ValueTree::fromXml (xml);
    justcomp::sanitizeStateParameters (*this, tree);
    suppressIntensityCallback.fetch_add (1, std::memory_order_acq_rel);
    invalidateLearn();
    const bool onMessageThread = juce::MessageManager::existsAndIsCurrentThread();
    std::uint64_t stGen = 0;
    {
        const juce::ScopedLock sl (stateLock);
        stGen = stateGeneration.fetch_add (1, std::memory_order_acq_rel) + 1;
        restoreLearnedFromTree (tree, false);
        if (!onMessageThread) justcomp::restoreStateParameters (*this, tree);
    }

    if (onMessageThread)
    {
        apvts.replaceState (tree);
        justcomp::restoreStateParameters (*this, apvts.state);
        syncCurrentProgramFromPresetName();
        suppressIntensityCallback.fetch_sub (1, std::memory_order_acq_rel);
        if (snapDsp) // host restore; signal audio thread to snap DSP without racing processBlock
        {
            snapDspRequested.store (true, std::memory_order_release);
            undoManager.clearUndoHistory();
        }
        const int lat = justcomp::Compressor::latencyFor (readBaseParams(), currentSampleRate.load());
        reportedLatency.store (lat, std::memory_order_relaxed);
        setLatencySamples (lat);
        sendChangeMessage();
        return;
    }

    suppressIntensityCallback.fetch_sub (1, std::memory_order_acq_rel);
    if (snapDsp) snapDspRequested.store (true, std::memory_order_release);
    latencyDirty.store (true, std::memory_order_release);

    messageBridge.post (
        [this, stGen, tree, snapDsp]
        {
            if (stGen != stateGeneration.load (std::memory_order_acquire)) return;
            suppressIntensityCallback.fetch_add (1, std::memory_order_acq_rel);
            apvts.replaceState (tree);
            justcomp::restoreStateParameters (*this, apvts.state);
            syncCurrentProgramFromPresetName();
            suppressIntensityCallback.fetch_sub (1, std::memory_order_acq_rel);
            if (snapDsp) undoManager.clearUndoHistory();
            latencyDirty.store (false, std::memory_order_release);
            const int lat = justcomp::Compressor::latencyFor (readBaseParams(), currentSampleRate.load());
            if (reportedLatency.exchange (lat, std::memory_order_relaxed) != lat) setLatencySamples (lat);
            sendChangeMessage();
        });
}
