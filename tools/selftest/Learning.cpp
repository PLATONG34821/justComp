#include "../../src/core/AiEngine.h"
#include "../../src/core/Analyzer.h"
#include "../../src/core/Compressor.h"
#include "../../src/core/RideWeights.h"
#include "../Check.h"
#include "Checks.h"
#include "Signals.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>
#include <vector>

namespace justcomp::tests
{
JUSTCOMP_NOINLINE void testSmartLearn()
{
    std::printf ("3. Option A — v0.2 AI Smart Learn (Styles, Lookahead, Stereo Link & Smart Ducking)\n");
    {
        const int n = sr * 4;
        Rng rng;

        std::vector<float> drumL ((std::size_t) n, 0.0f), drumR ((std::size_t) n, 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / sr, beat = std::fmod (t, 0.5), eighth = std::fmod (t, 0.25);
            const int beatIdx = (int) std::floor (t / 0.5);
            double v = 0.0;
            if (beatIdx % 2 == 0 && beat < 0.18)
                v += std::sin (2.0 * std::numbers::pi * (55.0 + 90.0 * std::exp (-beat * 35.0)) * beat) *
                     std::exp (-beat * 18.0) * 0.75;
            if (beatIdx % 2 == 1 && beat < 0.14) v += rng.nextSigned() * std::exp (-beat * 32.0) * 0.65;
            if (eighth < 0.03) v += rng.nextSigned() * std::exp (-eighth * 130.0) * 0.22;
            drumL[(std::size_t) i] = (float) v;
            drumR[(std::size_t) i] = (float) (v * 0.92);
        }

        std::vector<float> vocL ((std::size_t) n, 0.0f), vocR ((std::size_t) n, 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / sr;
            const double phraseEnv =
                0.25 + 0.75 * std::pow (0.5 + 0.5 * std::sin (2.0 * std::numbers::pi * 0.65 * t), 2.0);
            const double syllEnv = 0.35 + 0.65 * std::max (0.0, std::sin (2.0 * std::numbers::pi * 2.1 * t));
            const double f0 = 220.0 + 4.5 * std::sin (2.0 * std::numbers::pi * 5.5 * t);
            double harm = 0.0;
            for (int h = 2; h <= 10; ++h)
                harm += std::sin (2.0 * std::numbers::pi * f0 * h * t) * std::exp (-0.28 * std::abs (h - 4));
            vocL[(std::size_t) i] = vocR[(std::size_t) i] = (float) (0.14 * phraseEnv * syllEnv * harm);
        }

        auto extract = [&] (const std::vector<float>& l, const std::vector<float>& r)
        {
            FeatureAnalyzer fa;
            fa.prepare (sr);
            fa.pushSamples (l.data(), r.data(), l.size());
            return fa.computeLearnFeatures();
        };

        const auto fDrum = extract (drumL, drumR);
        const auto fVoc = extract (vocL, vocR);

        // Source detection is measured on real stems (tools/features.cpp eval); these toy signals are too unlike
        // real drums and voices for that (a sum of sines has no breath or consonants), so the checks select the
        // profile and test the settings mapping only.
        const auto pDrum = AiEngine::predictSmartLearn (fDrum, SourceProfile::Drums, 1.0f, true, false);
        const auto pVoc = AiEngine::predictSmartLearn (fVoc, SourceProfile::Vocal, 1.0f, true, false);
        const auto pBass = AiEngine::predictSmartLearn (fDrum, SourceProfile::Bass, 1.0f, true, false);
        const auto pBus = AiEngine::predictSmartLearn (fDrum, SourceProfile::Bus, 1.0f, true, false);
        const auto pDuck = AiEngine::predictSmartLearn (fDrum, SourceProfile::Auto, 1.0f, true, true);
        const auto pVocFet = AiEngine::applyIntensity (pVoc, 1.40f, true);

        check (pDrum.detectedProfile == SourceProfile::Drums &&
                   (pDrum.params.style == CompStyle::Vca || pDrum.params.style == CompStyle::Punch) &&
                   pDrum.params.lookaheadMs < 0.5f && pDrum.params.rmsMix < 0.05f && pDrum.params.holdMs < 0.5f &&
                   pDrum.params.softClip && pDrum.params.oversamplingOrder >= 1,
               "Drums profile -> VCA / Punch topology, 0 ms lookahead / 0% RMS (raw snap), Soft Clip + 2x Oversampling "
               "enabled (" +
                   std::string (profileName (pDrum.detectedProfile)) + " " +
                   std::to_string ((int) (pDrum.confidence * 100)) + "%, style " + styleName (pDrum.params.style) +
                   ", look " + std::to_string (pDrum.params.lookaheadMs) + " ms, clip " +
                   std::to_string (pDrum.params.softClip) + ")");

        check (pVoc.detectedProfile == SourceProfile::Vocal && pVoc.params.style == CompStyle::Opto &&
                   pVoc.params.lookaheadMs > 1.2f && pVoc.params.stereoLink > 0.94f && pVoc.params.rmsMix > 0.20f &&
                   pVoc.params.rangeDb >= 7.5f && pVoc.params.rangeDb <= 15.0f && pVoc.params.scHpfSlope == 1,
               "Vocal -> Opto, " + std::to_string (pVoc.params.lookaheadMs) + " ms lookahead, " +
                   std::to_string ((int) (pVoc.params.rmsMix * 100)) + "% RMS, " +
                   std::to_string (pVoc.params.rangeDb) + " dB range, 24 dB/oct HPF");

        check (pBass.params.holdMs >= 11.0f && pBass.params.scLpfHz <= 3400.0f && pBass.params.scHpfHz <= 25.0f,
               "Bass profile -> " + std::to_string (pBass.params.holdMs) + " ms anti-flutter Hold, " +
                   std::to_string ((int) pBass.params.scLpfHz) + " Hz SC LPF (ignores fret clank), HPF off");

        check (pBus.params.rmsMix >= 0.42f && pBus.params.rangeDb >= 3.5f && pBus.params.rangeDb <= 8.5f &&
                   pBus.params.scHpfSlope == 1,
               "Bus profile -> " + std::to_string ((int) (pBus.params.rmsMix * 100)) + "% musical RMS blend, " +
                   std::to_string (pBus.params.rangeDb) + " dB Range safety cap, 24 dB/oct HPF");

        check (pVocFet.style == CompStyle::Fet && pVocFet.softClip && pVocFet.oversamplingOrder >= 1 &&
                   pVocFet.rangeDb >= 18.0f,
               "140% Intensity upgrades Vocal to 1176 FET smash + 2x OS + Soft Clip + widened Range");

        // Smart Learn tests its settings on the audio it heard: GR on loud parts lands on its target.
        {
            auto pTest = pVoc;
            const float target = pTest.baseTargetGrDb;
            AiEngine::refineOnAudio (pTest, 1.0f, true, vocL.data(), vocR.data(), vocL.size(), sr);
            auto plain = AiEngine::applyIntensity (pVoc, 1.0f, true);
            plain.autoLufsMatch = false;
            plain.oversamplingOrder = 0;
            const float before = AiEngine::measureGrDb (plain, vocL.data(), vocR.data(), vocL.size(), sr);
            check (std::fabs (pTest.measuredGrDb - target) < 0.4f,
                   "Learn-time test on the audio: aimed " + std::to_string (target) + " dB, level estimate gave " +
                       std::to_string (before) + " dB, tested setting gives " + std::to_string (pTest.measuredGrDb) +
                       " dB");
            const auto why = AiEngine::explain (pTest);
            check (why.find ("Tested on your audio") != std::string::npos && why.find (":1") != std::string::npos,
                   "Smart Learn explains itself: \"" + why + "\"");

            // Reference matching: a denser reference (smaller loud-to-quiet spread) -> more compression, and it gets there.
            SignalFeatures ref = fVoc;
            ref.dynamicSpreadDb = fVoc.dynamicSpreadDb - 3.0f;
            auto pMatch = pVoc;
            const float reached =
                AiEngine::matchReference (pMatch, ref, 1.0f, true, vocL.data(), vocR.data(), vocL.size(), sr);
            SignalFeatures denser = ref;
            denser.dynamicSpreadDb -= 3.0f;
            auto pDense = pVoc;
            AiEngine::matchReference (pDense, denser, 1.0f, true, vocL.data(), vocR.data(), vocL.size(), sr);
            check (std::fabs (reached - ref.dynamicSpreadDb) < 0.6f && pDense.measuredGrDb > pMatch.measuredGrDb + 1.0f,
                   "Reference match: spread " + std::to_string (fVoc.dynamicSpreadDb) + " -> " +
                       std::to_string (reached) + " dB (reference " + std::to_string (ref.dynamicSpreadDb) +
                       " dB) with " + std::to_string (pMatch.measuredGrDb) +
                       " dB GR; a 3 dB denser reference asks for " + std::to_string (pDense.measuredGrDb) + " dB");
        }

        check (pDuck.smartDucking && pDuck.params.style == CompStyle::Clean && pDuck.params.lookaheadMs >= 1.8f &&
                   pDuck.params.holdMs >= 15.0f && !pDuck.params.autoLufsMatch && pDuck.params.makeupDb == 0.0f,
               "External Sidechain Smart Ducking -> Clean, 2.0 ms lookahead, " +
                   std::to_string ((int) pDuck.params.holdMs) + " ms pocket hold, 0 dB makeup");
    }
}

JUSTCOMP_NOINLINE void testAutoRide()
{
    std::printf ("4. Option C — Continuous Live Auto-Ride & Instant Silence Freeze\n");
    {
        FeatureAnalyzer fa;
        fa.prepare (sr);
        AiEngine ai;
        CompParams base;
        base.thresholdDb = -16.0f;
        base.ratio = 4.0f;
        base.attackMs = 10.0f;
        base.releaseMs = 120.0f;
        base.scHpfHz = 90.0f;
        base.autoLufsMatch = false;

        auto feedTone = [&] (float levelDb, double seconds)
        {
            const int len = (int) (sr * seconds);
            const float a = levelDb <= -90.0f ? 0.0f : std::pow (10.0f, levelDb / 20.0f);
            std::vector<float> x ((std::size_t) len, 0.0f);
            for (int i = 0; i < len; ++i)
                x[(std::size_t) i] = a * (float) std::sin (2.0 * std::numbers::pi * 440.0 * i / sr);
            const int step = sr / 10;
            AutoRideOffsets last{};
            for (int pos = 0; pos + step <= len; pos += step)
            {
                fa.pushSamples (x.data() + pos, x.data() + pos, (std::size_t) step);
                last =
                    ai.updateAutoRide (fa.computeRecentFeatures (40), fa.computeRecentFeatures (250), base, 1.0f, true);
            }
            return last;
        };

        feedTone (-12.0f, 2.0);
        const auto quietRide = feedTone (-26.0f, 1.0);
        const float held = quietRide.thresholdDeltaDb;
        const auto silentRide = feedTone (-100.0f, 0.8);
        check (quietRide.active && quietRide.thresholdDeltaDb < -1.5f && !silentRide.active &&
                   std::fabs (silentRide.thresholdDeltaDb - held) < 0.01f,
               "Live Auto-Ride rides threshold (" + std::to_string (quietRide.thresholdDeltaDb) +
                   " dB) and freezes on silence");

        // Learn-anchored Auto-Ride: zero threshold jump at the learned level, smooth downward ride on quieter sections
        AiEngine aiLearned;
        SignalFeatures learnedBase = fa.computeRecentFeatures (250);
        learnedBase.valid = true;
        learnedBase.rmsP90Db = -18.0f;
        learnedBase.rmsP50Db = -21.0f;
        learnedBase.attackSharpness = 8.0f;
        learnedBase.transientDensity = 2.0f;
        learnedBase.decayRate = 1.6f;
        learnedBase.subEnergyRatio = 0.05f;
        SignalFeatures liveSame = learnedBase;
        liveSame.tailPeakDb = -12.0f;
        const auto rideAtLearned = aiLearned.updateAutoRide (liveSame, liveSame, base, 1.0f, true, &learnedBase);
        SignalFeatures liveVerse = liveSame;
        liveVerse.rmsP90Db = -26.0f;
        liveVerse.rmsP50Db = -29.0f;
        AutoRideOffsets rideVerse{};
        for (int i = 0; i < 12; ++i)
            rideVerse = aiLearned.updateAutoRide (liveVerse, liveVerse, base, 1.0f, true, &learnedBase);
        check (std::fabs (rideAtLearned.thresholdDeltaDb) < 0.05f &&
                   std::fabs (rideAtLearned.attackScale - 1.0f) < 0.02f && rideVerse.thresholdDeltaDb < -2.0f,
               "Learn-anchored Auto-Ride has 0 dB offset at learned level and rides " +
                   std::to_string (rideVerse.thresholdDeltaDb) + " dB on quiet verse");

        // Mode-aware: in Expand, bursts don't pull the threshold down; the section level still moves it.
        CompParams expBase = base;
        expBase.mode = CompMode::Expand;
        SignalFeatures burst = liveSame;
        burst.rmsP50Db = -15.0f; // short burst well above the phrase level
        SignalFeatures phrase = liveSame;
        AiEngine aiC, aiE;
        AutoRideOffsets rc{}, re{};
        for (int i = 0; i < 30; ++i)
        {
            rc = aiC.updateAutoRide (burst, phrase, base, 1.0f, true, &learnedBase);
            re = aiE.updateAutoRide (burst, phrase, expBase, 1.0f, true, &learnedBase);
        }
        check (std::fabs (re.makeupDeltaDb) < 1e-4f &&
                   (model::kRide.burstGain >= 0.0f ? re.thresholdDeltaDb >= rc.thresholdDeltaDb - 1e-4f
                                                   : re.thresholdDeltaDb <= rc.thresholdDeltaDb + 1e-4f),
               "Auto-Ride in Expand mode: no burst clamp or makeup ride (" + std::to_string (re.thresholdDeltaDb) +
                   " vs compress " + std::to_string (rc.thresholdDeltaDb) + " dB)");

        // Ratio rider: a much more dynamic passage nudges the ratio up (when the trained gain uses it).
        SignalFeatures spiky = liveSame;
        spiky.crestDb = learnedBase.crestDb + 6.0f;
        AiEngine aiR;
        AutoRideOffsets rr{};
        for (int i = 0; i < 40; ++i)
            rr = aiR.updateAutoRide (spiky, spiky, base, 1.0f, true, &learnedBase);
        const auto eff = AiEngine::combineWithRide (base, rr);
        check (model::kRide.ratioGain <= 0.0f
                   ? std::fabs (rr.ratioScale - 1.0f) < 1e-3f
                   : (rr.ratioScale > 1.0f && eff.ratio > base.ratio && eff.ratio <= base.ratio * 1.36f),
               "Ratio ride on a more dynamic passage: x" + std::to_string (rr.ratioScale) + " -> " +
                   std::to_string (eff.ratio) + ":1");
    }
}
} // namespace justcomp::tests
