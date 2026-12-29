#include "PluginProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
juce::String analyzeReferenceFeatures (const juce::File& file, const std::atomic<bool>* cancel,
                                       justcomp::SignalFeatures& outRef)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr) return "Couldn't read " + file.getFileName() + ".";
    if (!std::isfinite (reader->sampleRate) || reader->sampleRate < 8000.0 || reader->sampleRate > 384000.0)
        return "Unsupported reference sample rate.";
    if (reader->numChannels == 0) return "Couldn't read " + file.getFileName() + ".";

    // Skip a possible quiet intro: analyse from 20 % in (stream in small chunks to avoid large heap peaks).
    const juce::int64 total = std::max<juce::int64> (0, reader->lengthInSamples);
    const juce::int64 start = total > (juce::int64) (reader->sampleRate * 40.0) ? total / 5 : 0;
    const juce::int64 len = std::min<juce::int64> (std::max<juce::int64> (0, total - start),
                                                   (juce::int64) (reader->sampleRate * 60.0));
    if (len <= 0) return "The reference is silent.";

    constexpr int kChunk = 4096;
    const int chCount = (int) std::max (2u, reader->numChannels);
    juce::AudioBuffer<float> buf (chCount, kChunk);
    justcomp::FeatureAnalyzer fa;
    fa.prepare (reader->sampleRate);

    for (juce::int64 pos = 0; pos < len;)
    {
        if (cancel != nullptr && cancel->load (std::memory_order_acquire)) return {};
        const int nRead = (int) std::min<juce::int64> (kChunk, len - pos);
        buf.clear();
        if (!reader->read (&buf, 0, nRead, start + pos, true, true)) break;
        const float* lPtr = buf.getReadPointer (0);
        const float* rPtr = reader->numChannels > 1 ? buf.getReadPointer (1) : lPtr;
        fa.pushSamples (lPtr, rPtr, (std::size_t) nRead);
        pos += nRead;
    }
    if (cancel != nullptr && cancel->load (std::memory_order_acquire)) return {};
    outRef = fa.computeLearnFeatures();
    if (!outRef.valid) return "The reference is silent.";
    return {};
}

juce::String formatMatchExplanation (const juce::File& file, const justcomp::SignalFeatures& ref,
                                     const justcomp::AiPrediction& pred, float reached)
{
    auto text = juce::String ("Matched ") + file.getFileNameWithoutExtension() + ": loud-to-quiet spread " +
                juce::String (reached, 1) + " dB (reference " + juce::String (ref.dynamicSpreadDb, 1) +
                " dB, yours was " + juce::String (pred.learnedFeatures.dynamicSpreadDb, 1) + " dB), " +
                juce::String (pred.measuredGrDb, 1) + " dB of compression on loud parts.";
    if (std::fabs (reached - ref.dynamicSpreadDb) > 1.0f)
        text << (reached < ref.dynamicSpreadDb
                     ? " Your track is already denser than the reference, so this is as light as it goes."
                     : " The reference is denser than this compressor can get your track.");
    return text;
}
} // namespace

juce::String justCompProcessor::matchReference (const juce::File& file)
{
    justcomp::AiPrediction pred;
    std::vector<float> l, r;
    double learnedSr = 48000.0;
    {
        const juce::ScopedLock sl (stateLock);
        if (!hasLearned.load (std::memory_order_acquire) || learnAudioL.empty() || learnedPrediction.smartDucking)
            return "Press Learn on your track first, then match.";
        pred = learnedPrediction;
        l = learnAudioL;
        r = learnAudioR;
        learnedSr = learnAudioRate;
    }

    justcomp::SignalFeatures ref;
    if (const auto err = analyzeReferenceFeatures (file, nullptr, ref); err.isNotEmpty()) return err;

    const float intensity = pIntensity->load (std::memory_order_relaxed) * 0.01f;
    const bool autoMakeup = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;
    pred.goal = (justcomp::AiGoal) std::clamp ((int) std::round (pAiGoal->load (std::memory_order_relaxed)), 0, 4);
    const float reached =
        justcomp::AiEngine::matchReference (pred, ref, intensity, autoMakeup, l.data(), r.data(), l.size(), learnedSr);
    if (reached < 0.0f) return "Learned audio is too short to match a reference.";
    const auto text = formatMatchExplanation (file, ref, pred, reached);
    {
        const juce::ScopedLock sl (stateLock);
        learnedPrediction = pred;
        lastExplanation = text;
    }
    applyCompParamsToHost (pred.params);
    sendChangeMessage();
    return text;
}

void justCompProcessor::matchReferenceAsync (const juce::File& file, std::function<void (juce::String)> onDone)
{
    const auto matchGen = refMatchGeneration.fetch_add (1, std::memory_order_acq_rel) + 1;
    refMatchCancel.store (true, std::memory_order_release);
    if (refMatchThread.joinable()) refMatchThread.join();
    refMatchCancel.store (false, std::memory_order_release);

    justcomp::AiPrediction pred;
    std::vector<float> l, r;
    double learnedSr = 48000.0;
    const auto learnGen = learnGeneration.load (std::memory_order_acquire);
    const auto stGen = stateGeneration.load (std::memory_order_acquire);
    {
        const juce::ScopedLock sl (stateLock);
        if (!hasLearned.load (std::memory_order_acquire) || learnAudioL.empty() || learnedPrediction.smartDucking)
        {
            if (onDone) onDone ("Press Learn on your track first, then match.");
            return;
        }
        pred = learnedPrediction;
        l = learnAudioL;
        r = learnAudioR;
        learnedSr = learnAudioRate;
    }

    const float intensity = pIntensity->load (std::memory_order_relaxed) * 0.01f;
    const bool autoMakeup = pAutoMakeup->load (std::memory_order_relaxed) > 0.5f;
    pred.goal = (justcomp::AiGoal) std::clamp ((int) std::round (pAiGoal->load (std::memory_order_relaxed)), 0, 4);

    refMatchThread = std::thread (
        [this, file, pred, audioL = std::move (l), audioR = std::move (r), learnedSr, intensity, autoMakeup, learnGen,
         stGen, matchGen, cb = std::move (onDone)]() mutable
        {
            juce::ScopedNoDenormals noDenormals;
            justcomp::SignalFeatures ref;
            juce::String err = analyzeReferenceFeatures (file, &refMatchCancel, ref);
            if (refMatchCancel.load (std::memory_order_acquire)) return;
            juce::String msg = err;
            if (err.isEmpty())
            {
                const float reached = justcomp::AiEngine::matchReference (
                    pred, ref, intensity, autoMakeup, audioL.data(), audioR.data(), audioL.size(), learnedSr,
                    &refMatchCancel);
                if (refMatchCancel.load (std::memory_order_acquire)) return;
                if (reached < 0.0f)
                {
                    err = "Learned audio is too short to match a reference.";
                    msg = err;
                }
                else
                {
                    msg = formatMatchExplanation (file, ref, pred, reached);
                }
            }

            auto doneCb = std::make_shared<std::function<void (juce::String)>> (std::move (cb));
            messageBridge.post (
                [this, learnGen, stGen, matchGen, pred, err, msg, doneCb]
                {
                    if (matchGen != refMatchGeneration.load (std::memory_order_acquire) ||
                        learnGen != learnGeneration.load (std::memory_order_acquire) ||
                        stGen != stateGeneration.load (std::memory_order_acquire) ||
                        !hasLearned.load (std::memory_order_acquire))
                        return;
                    if (err.isEmpty())
                    {
                        undoManager.beginNewTransaction ("Match reference");
                        {
                            const juce::ScopedLock sl (stateLock);
                            learnedPrediction = pred;
                            lastExplanation = msg;
                        }
                        applyCompParamsToHost (pred.params);
                        sendChangeMessage();
                    }
                    if (*doneCb) (*doneCb) (msg);
                });
        });
}
