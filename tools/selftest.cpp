// justcomp_selftest: deterministic verification of v0.2 Pro DSP + AI features:
// - Gain computer & Clean/VCA/Opto/FET character topologies
// - Linear-phase 2x/4x halfband oversampling (exact integer latency + >75 dB SNR) & soft clipper
// - True PDC lookahead, Dual-Mono vs Stereo Link, External Sidechain & Smart Ducking
// - Closed-loop real-time BS.1770-4 LUFS loudness matcher
// - Option A (Smart Learn 8-target neural predictor) & Option C (Live Auto-Ride)
#include "../src/core/AiEngine.h"
#include "../src/core/Analyzer.h"
#include "../src/core/Compressor.h"
#include "../src/core/Oversampler.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <string>
#include <vector>

using namespace justcomp;

namespace
{
int failures = 0;

void check (bool ok, const std::string& msg)
{
    std::printf ("  [%s] %s\n", ok ? "ok" : "FAIL", msg.c_str());
    if (! ok) ++failures;
}

struct Rng
{
    std::uint32_t s = 1234567u;
    double nextSigned()
    {
        s = s * 1664525u + 1013904223u;
        return ((double) (s >> 8) / (double) (1 << 24)) * 2.0 - 1.0;
    }
};

double rmsRange (const std::vector<float>& x, std::size_t a, std::size_t b)
{
    double sum = 0.0;
    for (std::size_t i = a; i < b; ++i) sum += (double) x[i] * x[i];
    return std::sqrt (sum / (double) std::max<std::size_t> (1, b - a));
}
} // namespace

int main()
{
    constexpr int sr = 48000;

    std::printf ("1. Gain Computer, Topologies (Clean/VCA/Opto/FET) & Soft Clipper\n");
    {
        const float grBelow = Compressor::computeGainReductionDb (-24.0f, -20.0f, 4.0f, 8.0f, CompStyle::Clean);
        const float grMid   = Compressor::computeGainReductionDb (-20.0f, -20.0f, 4.0f, 8.0f, CompStyle::Clean);
        const float grTop   = Compressor::computeGainReductionDb (-16.0f, -20.0f, 4.0f, 8.0f, CompStyle::Clean);
        const float grHard  = Compressor::computeGainReductionDb (-12.0f, -20.0f, 4.0f, 0.0f, CompStyle::Clean);
        check (std::fabs (grBelow) < 1e-5f && std::fabs (grMid - 0.75f) < 1e-4f
                   && std::fabs (grTop - 3.0f) < 1e-4f && std::fabs (grHard - 6.0f) < 1e-4f,
               "quadratic soft-knee gain computer exact at boundaries and centre");

        // Steady -10 dBFS 1 kHz sine through VCA Threshold -22 dB, Ratio 4:1, Knee 0 dB -> ~9.0 dB GR
        Compressor comp;
        comp.prepare (sr);
        CompParams p;
        p.thresholdDb = -22.0f; p.ratio = 4.0f; p.attackMs = 2.0f; p.releaseMs = 150.0f;
        p.kneeDb = 0.0f; p.scHpfHz = 20.0f; p.style = CompStyle::Vca;
        comp.setParams (p, true);

        std::vector<float> l ((std::size_t) sr), r ((std::size_t) sr);
        const float amp = std::pow (10.0f, -10.0f / 20.0f);
        for (int i = 0; i < sr; ++i)
            l[(std::size_t) i] = r[(std::size_t) i] = amp * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);

        const auto m = comp.process (l.data(), r.data(), (std::size_t) sr);
        float tailPeak = 0.0f;
        for (int i = sr / 2; i < sr; ++i) tailPeak = std::max (tailPeak, std::fabs (l[(std::size_t) i]));
        const float tailPeakDb = 20.0f * std::log10 (tailPeak);
        check (std::fabs (tailPeakDb - (-19.0f)) < 0.40f && m.gainReductionDb > 8.6f && m.gainReductionDb < 9.4f,
               "1 kHz sine at -10 dBFS compressed by ~9.0 dB to " + std::to_string (tailPeakDb) + " dBFS");

        // FET vs Opto transient attack speed comparison on a sudden -4 dBFS burst
        auto measureBurstGrAfter2ms = [&] (CompStyle st) {
            Compressor c;
            c.prepare (sr);
            CompParams cp = p;
            cp.style = st;
            cp.attackMs = 4.0f;
            c.setParams (cp, true);
            const int len = sr / 500; // 2 ms = 96 samples
            std::vector<float> bl ((std::size_t) len, 0.63f), br ((std::size_t) len, 0.63f);
            return c.process (bl.data(), br.data(), (std::size_t) len).gainReductionDb;
        };
        const float fetGr2ms  = measureBurstGrAfter2ms (CompStyle::Fet);
        const float optoGr2ms = measureBurstGrAfter2ms (CompStyle::Opto);
        check (fetGr2ms > optoGr2ms * 1.8f,
               "FET topology grabs 2 ms burst much faster than Opto (FET " + std::to_string (fetGr2ms)
                   + " dB vs Opto " + std::to_string (optoGr2ms) + " dB)");

        // Soft clipper ceiling safety
        check (std::fabs (Compressor::softClipSample (0.5f) - 0.5f) < 1e-6f
                   && Compressor::softClipSample (4.0f) < 0.990f && Compressor::softClipSample (-4.0f) > -0.990f,
               "tanh soft clipper linear below -2.15 dBFS and bounded under -0.1 dBFS ceiling");

        // Input & Output gain trims + unity bypass
        {
            Compressor cIn, cOut, cByp;
            cIn.prepare (sr); cOut.prepare (sr); cByp.prepare (sr);
            CompParams pIn = p;  pIn.inputGainDb = 6.0f; // -10 dBFS + 6 dB = -4 dBFS -> 18 dB over -22 dB -> 13.5 dB GR
            CompParams pOut = p; pOut.outputGainDb = -6.0f;
            CompParams pByp = p; pByp.inputGainDb = 12.0f; pByp.outputGainDb = -12.0f; pByp.bypass = true;
            cIn.setParams (pIn, true); cOut.setParams (pOut, true); cByp.setParams (pByp, true);
            std::vector<float> il ((std::size_t) sr), ir ((std::size_t) sr);
            std::vector<float> ol ((std::size_t) sr), or_ ((std::size_t) sr);
            std::vector<float> bl ((std::size_t) sr), br ((std::size_t) sr);
            for (int i = 0; i < sr; ++i)
                il[i] = ir[i] = ol[i] = or_[i] = bl[i] = br[i] = amp * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);
            const auto mIn  = cIn.process (il.data(), ir.data(), (std::size_t) sr);
            const auto mOut = cOut.process (ol.data(), or_.data(), (std::size_t) sr);
            cByp.process (bl.data(), br.data(), (std::size_t) sr);
            float outPk = 0.0f, bypPk = 0.0f;
            for (int i = sr / 2; i < sr; ++i)
            {
                outPk = std::max (outPk, std::fabs (ol[(std::size_t) i]));
                bypPk = std::max (bypPk, std::fabs (bl[(std::size_t) i]));
            }
            const float outPkDb = 20.0f * std::log10 (outPk);
            const float bypPkDb = 20.0f * std::log10 (bypPk);
            check (mIn.gainReductionDb > 13.0f && mIn.gainReductionDb < 14.0f
                       && std::fabs (outPkDb - (-25.0f)) < 0.45f && mOut.gainReductionDb < 9.5f
                       && std::fabs (bypPkDb - (-10.0f)) < 0.05f,
                   "Input (+6 dB -> " + std::to_string (mIn.gainReductionDb) + " dB GR), Output (-6 dB -> "
                       + std::to_string (outPkDb) + " dBFS) & unity bypass (" + std::to_string (bypPkDb) + " dBFS)");
        }
    }

    std::printf ("2. Linear-Phase 2x/4x/8x/16x Oversampling, Lookahead PDC, Dual-Mono & Sidechain\n");
    {
        // Oversampler exact integer delay & unity passband check (1 kHz sine)
        for (int order : { 1, 2, 3, 4 })
        {
            StereoOversampler os;
            const int lat = StereoOversampler::latencySamples (order);
            const int n = 4096;
            std::vector<float> x ((std::size_t) n), y ((std::size_t) n);
            for (int i = 0; i < n; ++i)
            {
                x[(std::size_t) i] = 0.5f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);
                float u[StereoOversampler::kMaxFactor];
                os.upsample (0, order, x[(std::size_t) i], u);
                y[(std::size_t) i] = os.downsample (0, order, u);
            }
            std::vector<float> err ((std::size_t) (n - lat));
            for (int i = lat; i < n; ++i)
                err[(std::size_t) (i - lat)] = y[(std::size_t) i] - x[(std::size_t) (i - lat)];
            const double snr = 20.0 * std::log10 (rmsRange (x, 200, 3800) / rmsRange (err, 200, 3800));
            check (snr > 75.0, std::to_string (1 << order) + "x linear-phase oversampler exact "
                                   + std::to_string (lat) + "-sample latency, passband SNR " + std::to_string (snr) + " dB");
        }

        // True Lookahead test: 3.0 ms lookahead catches sudden step transient ahead of time!
        auto peakOnStepBurst = [&] (float lookMs) {
            Compressor c;
            c.prepare (sr);
            CompParams cp;
            cp.thresholdDb = -20.0f; cp.ratio = 8.0f; cp.attackMs = 2.0f; cp.releaseMs = 100.0f;
            cp.kneeDb = 0.0f; cp.scHpfHz = 20.0f; cp.lookaheadMs = lookMs; cp.style = CompStyle::Clean;
            c.setParams (cp, true);
            const int pre = sr / 10, hit = sr / 20;
            std::vector<float> l ((std::size_t) (pre + hit), 0.0f), r ((std::size_t) (pre + hit), 0.0f);
            for (int i = pre; i < pre + hit; ++i)
                l[(std::size_t) i] = r[(std::size_t) i] = 0.8f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);
            c.process (l.data(), r.data(), l.size());
            float maxOut = 0.0f;
            for (float v : l) maxOut = std::max (maxOut, std::fabs (v));
            return std::pair<float, int> { 20.0f * std::log10 (maxOut), c.latencySamples() };
        };
        const auto [peakNoLook, lat0] = peakOnStepBurst (0.0f);
        const auto [peakLook3, lat3]  = peakOnStepBurst (3.0f);
        check (lat0 == 0 && lat3 == 144 && peakLook3 < peakNoLook - 4.0f,
               "3.0 ms lookahead (PDC " + std::to_string (lat3) + " samples) tames initial transient peak ("
                   + std::to_string (peakNoLook) + " dBFS -> " + std::to_string (peakLook3) + " dBFS)");

        // Dual-Mono (0% Link) vs Stereo Linked (100% Link): loud Left (-6 dBFS), quiet Right (-30 dBFS)
        auto runLinkTest = [&] (float link) {
            Compressor c;
            c.prepare (sr);
            CompParams cp;
            cp.thresholdDb = -20.0f; cp.ratio = 6.0f; cp.attackMs = 1.0f; cp.releaseMs = 100.0f;
            cp.kneeDb = 0.0f; cp.scHpfHz = 20.0f; cp.stereoLink = link; cp.style = CompStyle::Clean;
            c.setParams (cp, true);
            std::vector<float> l ((std::size_t) sr / 2), r ((std::size_t) sr / 2);
            const float aL = std::pow (10.0f, -6.0f / 20.0f), aR = std::pow (10.0f, -30.0f / 20.0f);
            for (std::size_t i = 0; i < l.size(); ++i)
            {
                const float s = (float) std::sin (2.0 * std::numbers::pi * 800.0 * (double) i / sr);
                l[i] = aL * s;
                r[i] = aR * s;
            }
            c.process (l.data(), r.data(), l.size());
            return 20.0 * std::log10 (rmsRange (r, sr / 4, l.size()) / (aR / std::numbers::sqrt2));
        };
        const double rightGainLinked   = runLinkTest (1.0f);
        const double rightGainDualMono = runLinkTest (0.0f);
        check (rightGainLinked < -9.0 && std::fabs (rightGainDualMono) < 0.1,
               "Stereo Link 100% ducks quiet R by " + std::to_string (rightGainLinked)
                   + " dB; Dual-Mono 0% leaves quiet R untouched (" + std::to_string (rightGainDualMono) + " dB)");

        // External Sidechain ducking + Closed-Loop BS.1770 LUFS Matcher
        {
            Compressor c;
            c.prepare (sr);
            CompParams cp;
            cp.thresholdDb = -28.0f; cp.ratio = 4.0f; cp.attackMs = 5.0f; cp.releaseMs = 120.0f;
            cp.scHpfHz = 20.0f; cp.autoLufsMatch = true; cp.style = CompStyle::Clean;
            c.setParams (cp, true);

            const int n = sr * 3;
            const float a = std::pow (10.0f, -18.0f / 20.0f);
            std::vector<float> l ((std::size_t) n), r ((std::size_t) n);
            for (int i = 0; i < n; ++i)
                l[(std::size_t) i] = r[(std::size_t) i] = a * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);

            FeatureAnalyzer faIn, faOut;
            faIn.prepare (sr); faOut.prepare (sr);
            faIn.pushSamples (l.data(), r.data(), (std::size_t) n);
            const auto bm = c.process (l.data(), r.data(), (std::size_t) n);
            // Measure last 1.5s after LUFS servo settles
            faOut.pushSamples (l.data() + sr, r.data() + sr, (std::size_t) (n - sr));
            const float inLufs = faIn.computeLearnFeatures().lufsIntegrated;
            const float outLufs = faOut.computeLearnFeatures().lufsIntegrated;
            check (bm.gainReductionDb > 6.5f && std::fabs (outLufs - inLufs) < 0.45f,
                   "Closed-loop BS.1770 LUFS matcher locks output (" + std::to_string (outLufs)
                       + " LUFS) to input (" + std::to_string (inLufs) + " LUFS) despite "
                       + std::to_string (bm.gainReductionDb) + " dB GR");
        }

        // Oversampled External Sidechain is upsampled like the main path: feeding the input itself
        // as the ext key must match internal-sidechain output (same band-limited, time-aligned detector).
        for (const bool minPh : { false, true })
        {
            const int n = sr / 2;
            std::vector<float> src ((std::size_t) n);
            unsigned rng = 12345u;
            for (int i = 0; i < n; ++i)
            {
                rng = rng * 1664525u + 1013904223u;
                const float noise = (float) (rng >> 8) / 8388608.0f - 1.0f;
                src[(std::size_t) i] = ((i / 2205) % 2 == 0 ? 0.7f : 0.05f) * noise; // 50 ms HF-rich bursts
            }
            auto run = [&] (bool ext) {
                Compressor c;
                c.prepare (sr);
                CompParams cp;
                cp.thresholdDb = -24.0f; cp.ratio = 6.0f; cp.attackMs = 0.3f; cp.releaseMs = 60.0f;
                cp.style = CompStyle::Vca; cp.autoLufsMatch = false; cp.oversamplingOrder = 2;
                cp.minPhaseOs = minPh; cp.extSidechain = ext;
                c.setParams (cp, true);
                std::vector<float> l = src, r = src;
                c.process (l.data(), r.data(), (std::size_t) n, ext ? src.data() : nullptr, ext ? src.data() : nullptr);
                return l;
            };
            const auto internal = run (false), external = run (true);
            float maxDiff = 0.0f;
            for (int i = 0; i < n; ++i)
                maxDiff = std::max (maxDiff, std::fabs (internal[(std::size_t) i] - external[(std::size_t) i]));
            check (maxDiff < 1.0e-5f, std::string ("4x ") + (minPh ? "Minimum-Phase" : "Linear-Phase")
                                          + " Ext Sidechain keyed by the input matches internal sidechain (max diff "
                                          + std::to_string (maxDiff) + ")");
        }
    }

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
                v += std::sin (2.0 * std::numbers::pi * (55.0 + 90.0 * std::exp (-beat * 35.0)) * beat) * std::exp (-beat * 18.0) * 0.75;
            if (beatIdx % 2 == 1 && beat < 0.14)
                v += rng.nextSigned() * std::exp (-beat * 32.0) * 0.65;
            if (eighth < 0.03)
                v += rng.nextSigned() * std::exp (-eighth * 130.0) * 0.22;
            drumL[(std::size_t) i] = (float) v;
            drumR[(std::size_t) i] = (float) (v * 0.92);
        }

        std::vector<float> vocL ((std::size_t) n, 0.0f), vocR ((std::size_t) n, 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / sr;
            const double phraseEnv = 0.25 + 0.75 * std::pow (0.5 + 0.5 * std::sin (2.0 * std::numbers::pi * 0.65 * t), 2.0);
            const double syllEnv = 0.35 + 0.65 * std::max (0.0, std::sin (2.0 * std::numbers::pi * 2.1 * t));
            const double f0 = 220.0 + 4.5 * std::sin (2.0 * std::numbers::pi * 5.5 * t);
            double harm = 0.0;
            for (int h = 2; h <= 10; ++h)
                harm += std::sin (2.0 * std::numbers::pi * f0 * h * t) * std::exp (-0.28 * std::abs (h - 4));
            vocL[(std::size_t) i] = vocR[(std::size_t) i] = (float) (0.14 * phraseEnv * syllEnv * harm);
        }

        auto extract = [&] (const std::vector<float>& l, const std::vector<float>& r) {
            FeatureAnalyzer fa;
            fa.prepare (sr);
            fa.pushSamples (l.data(), r.data(), l.size());
            return fa.computeLearnFeatures();
        };

        const auto fDrum = extract (drumL, drumR);
        const auto fVoc  = extract (vocL, vocR);

        // Source detection is measured on real stems (tools/features.cpp eval); these toy signals are too unlike
        // real drums and voices for that (a sum of sines has no breath or consonants), so the checks select the
        // profile and test the settings mapping only.
        const auto pDrum = AiEngine::predictSmartLearn (fDrum, SourceProfile::Drums, 1.0f, true, false);
        const auto pVoc  = AiEngine::predictSmartLearn (fVoc, SourceProfile::Vocal, 1.0f, true, false);
        const auto pBass = AiEngine::predictSmartLearn (fDrum, SourceProfile::Bass, 1.0f, true, false);
        const auto pBus  = AiEngine::predictSmartLearn (fDrum, SourceProfile::Bus, 1.0f, true, false);
        const auto pDuck = AiEngine::predictSmartLearn (fDrum, SourceProfile::Auto, 1.0f, true, true);
        const auto pVocFet = AiEngine::applyIntensity (pVoc, 1.40f, true);

        check (pDrum.detectedProfile == SourceProfile::Drums
                   && pDrum.params.style == CompStyle::Vca
                   && pDrum.params.lookaheadMs < 0.5f
                   && pDrum.params.rmsMix < 0.05f && pDrum.params.holdMs < 0.5f
                   && pDrum.params.softClip && pDrum.params.oversamplingOrder >= 1,
               "Drums profile -> VCA topology, 0 ms lookahead / 0% RMS (raw snap), Soft Clip + 2x Oversampling enabled ("
                   + std::string (profileName (pDrum.detectedProfile)) + " " + std::to_string ((int) (pDrum.confidence * 100))
                   + "%, style " + styleName (pDrum.params.style) + ", look " + std::to_string (pDrum.params.lookaheadMs)
                   + " ms, clip " + std::to_string (pDrum.params.softClip) + ")");

        check (pVoc.detectedProfile == SourceProfile::Vocal
                   && pVoc.params.style == CompStyle::Opto
                   && pVoc.params.lookaheadMs > 1.2f
                   && pVoc.params.stereoLink > 0.94f
                   && pVoc.params.rmsMix > 0.20f
                   && pVoc.params.rangeDb >= 7.5f && pVoc.params.rangeDb <= 15.0f
                   && pVoc.params.scHpfSlope == 1,
               "Vocal -> Opto, " + std::to_string (pVoc.params.lookaheadMs) + " ms lookahead, "
                   + std::to_string ((int) (pVoc.params.rmsMix * 100)) + "% RMS, "
                   + std::to_string (pVoc.params.rangeDb) + " dB range, 24 dB/oct HPF");

        check (pBass.params.holdMs >= 11.0f
                   && pBass.params.scLpfHz <= 3400.0f
                   && pBass.params.scHpfHz <= 25.0f,
               "Bass profile -> " + std::to_string (pBass.params.holdMs) + " ms anti-flutter Hold, "
                   + std::to_string ((int) pBass.params.scLpfHz) + " Hz SC LPF (ignores fret clank), HPF off");

        check (pBus.params.rmsMix >= 0.42f
                   && pBus.params.rangeDb >= 3.5f && pBus.params.rangeDb <= 8.5f
                   && pBus.params.scHpfSlope == 1,
               "Bus profile -> " + std::to_string ((int) (pBus.params.rmsMix * 100)) + "% musical RMS blend, "
                   + std::to_string (pBus.params.rangeDb) + " dB Range safety cap, 24 dB/oct HPF");

        check (pVocFet.style == CompStyle::Fet && pVocFet.softClip && pVocFet.oversamplingOrder >= 1
                   && pVocFet.rangeDb >= 18.0f,
               "140% Intensity upgrades Vocal to 1176 FET smash + 2x OS + Soft Clip + widened Range");

        // Smart Learn tests its settings on the audio it heard: GR on loud parts lands on its target.
        {
            auto pTest = pVoc;
            const float target = pTest.baseTargetGrDb;
            AiEngine::refineOnAudio (pTest, 1.0f, true, vocL.data(), vocR.data(), vocL.size(), sr);
            auto plain = AiEngine::applyIntensity (pVoc, 1.0f, true);
            plain.autoLufsMatch = false; plain.oversamplingOrder = 0;
            const float before = AiEngine::measureGrDb (plain, vocL.data(), vocR.data(), vocL.size(), sr);
            check (std::fabs (pTest.measuredGrDb - target) < 0.4f,
                   "Learn-time test on the audio: aimed " + std::to_string (target) + " dB, level estimate gave "
                       + std::to_string (before) + " dB, tested setting gives " + std::to_string (pTest.measuredGrDb) + " dB");
            const auto why = AiEngine::explain (pTest);
            check (why.find ("Tested on your audio") != std::string::npos && why.find (":1") != std::string::npos,
                   "Smart Learn explains itself: \"" + why + "\"");

            // Reference matching: a denser reference (smaller loud-to-quiet spread) -> more compression, and it gets there.
            SignalFeatures ref = fVoc;
            ref.dynamicSpreadDb = fVoc.dynamicSpreadDb - 3.0f;
            auto pMatch = pVoc;
            const float reached = AiEngine::matchReference (pMatch, ref, 1.0f, true, vocL.data(), vocR.data(), vocL.size(), sr);
            SignalFeatures denser = ref;
            denser.dynamicSpreadDb -= 3.0f;
            auto pDense = pVoc;
            AiEngine::matchReference (pDense, denser, 1.0f, true, vocL.data(), vocR.data(), vocL.size(), sr);
            check (std::fabs (reached - ref.dynamicSpreadDb) < 0.6f && pDense.measuredGrDb > pMatch.measuredGrDb + 1.0f,
                   "Reference match: spread " + std::to_string (fVoc.dynamicSpreadDb) + " -> " + std::to_string (reached)
                       + " dB (reference " + std::to_string (ref.dynamicSpreadDb) + " dB) with " + std::to_string (pMatch.measuredGrDb)
                       + " dB GR; a 3 dB denser reference asks for " + std::to_string (pDense.measuredGrDb) + " dB");
        }

        check (pDuck.smartDucking && pDuck.params.style == CompStyle::Clean
                   && pDuck.params.lookaheadMs >= 1.8f && pDuck.params.holdMs >= 15.0f
                   && ! pDuck.params.autoLufsMatch && pDuck.params.makeupDb == 0.0f,
               "External Sidechain Smart Ducking -> Clean, 2.0 ms lookahead, "
                   + std::to_string ((int) pDuck.params.holdMs) + " ms pocket hold, 0 dB makeup");
    }

    std::printf ("4. Option C — Continuous Live Auto-Ride & Instant Silence Freeze\n");
    {
        FeatureAnalyzer fa;
        fa.prepare (sr);
        AiEngine ai;
        CompParams base;
        base.thresholdDb = -16.0f; base.ratio = 4.0f; base.attackMs = 10.0f;
        base.releaseMs = 120.0f; base.scHpfHz = 90.0f; base.autoLufsMatch = false;

        auto feedTone = [&] (float levelDb, double seconds) {
            const int len = (int) (sr * seconds);
            const float a = levelDb <= -90.0f ? 0.0f : std::pow (10.0f, levelDb / 20.0f);
            std::vector<float> x ((std::size_t) len, 0.0f);
            for (int i = 0; i < len; ++i)
                x[(std::size_t) i] = a * (float) std::sin (2.0 * std::numbers::pi * 440.0 * i / sr);
            const int step = sr / 10;
            AutoRideOffsets last {};
            for (int pos = 0; pos + step <= len; pos += step)
            {
                fa.pushSamples (x.data() + pos, x.data() + pos, (std::size_t) step);
                last = ai.updateAutoRide (fa.computeRecentFeatures (40), fa.computeRecentFeatures (250), base, 1.0f, true);
            }
            return last;
        };

        feedTone (-12.0f, 2.0);
        const auto quietRide = feedTone (-26.0f, 1.0);
        const float held = quietRide.thresholdDeltaDb;
        const auto silentRide = feedTone (-100.0f, 0.8);
        check (quietRide.active && quietRide.thresholdDeltaDb < -1.5f
                   && ! silentRide.active && std::fabs (silentRide.thresholdDeltaDb - held) < 0.01f,
               "Live Auto-Ride rides threshold (" + std::to_string (quietRide.thresholdDeltaDb) + " dB) and freezes on silence");

        // Learn-anchored Auto-Ride: zero threshold jump at the learned level, smooth downward ride on quieter sections
        AiEngine aiLearned;
        SignalFeatures learnedBase = fa.computeRecentFeatures (250);
        learnedBase.valid = true; learnedBase.rmsP90Db = -18.0f; learnedBase.rmsP50Db = -21.0f;
        learnedBase.attackSharpness = 8.0f; learnedBase.transientDensity = 2.0f;
        learnedBase.decayRate = 1.6f; learnedBase.subEnergyRatio = 0.05f;
        SignalFeatures liveSame = learnedBase; liveSame.tailPeakDb = -12.0f;
        const auto rideAtLearned = aiLearned.updateAutoRide (liveSame, liveSame, base, 1.0f, true, &learnedBase);
        SignalFeatures liveVerse = liveSame; liveVerse.rmsP90Db = -26.0f; liveVerse.rmsP50Db = -29.0f;
        AutoRideOffsets rideVerse {};
        for (int i = 0; i < 12; ++i)
            rideVerse = aiLearned.updateAutoRide (liveVerse, liveVerse, base, 1.0f, true, &learnedBase);
        check (std::fabs (rideAtLearned.thresholdDeltaDb) < 0.05f
                   && std::fabs (rideAtLearned.attackScale - 1.0f) < 0.02f
                   && rideVerse.thresholdDeltaDb < -2.0f,
               "Learn-anchored Auto-Ride has 0 dB offset at learned level and rides "
                   + std::to_string (rideVerse.thresholdDeltaDb) + " dB on quiet verse");

        // Mode-aware: in Expand, bursts don't pull the threshold down; the section level still moves it.
        CompParams expBase = base; expBase.mode = CompMode::Expand;
        SignalFeatures burst = liveSame; burst.rmsP50Db = -15.0f; // short burst well above the phrase level
        SignalFeatures phrase = liveSame;
        AiEngine aiC, aiE;
        AutoRideOffsets rc {}, re {};
        for (int i = 0; i < 30; ++i)
        {
            rc = aiC.updateAutoRide (burst, phrase, base, 1.0f, true, &learnedBase);
            re = aiE.updateAutoRide (burst, phrase, expBase, 1.0f, true, &learnedBase);
        }
        check (std::fabs (re.makeupDeltaDb) < 1e-4f && (re.thresholdDeltaDb >= rc.thresholdDeltaDb - 1e-4f || model::kRide.burstGain < 0),
               "Auto-Ride in Expand mode: no burst clamp or makeup ride (" + std::to_string (re.thresholdDeltaDb) + " vs compress "
                   + std::to_string (rc.thresholdDeltaDb) + " dB)");

        // Ratio rider: a much more dynamic passage nudges the ratio up (when the trained gain uses it).
        SignalFeatures spiky = liveSame; spiky.crestDb = learnedBase.crestDb + 6.0f;
        AiEngine aiR;
        AutoRideOffsets rr {};
        for (int i = 0; i < 40; ++i) rr = aiR.updateAutoRide (spiky, spiky, base, 1.0f, true, &learnedBase);
        const auto eff = AiEngine::combineWithRide (base, rr);
        check (model::kRide.ratioGain <= 0.0f ? std::fabs (rr.ratioScale - 1.0f) < 1e-3f
                                              : (rr.ratioScale > 1.0f && eff.ratio > base.ratio && eff.ratio <= base.ratio * 1.36f),
               "Ratio ride on a more dynamic passage: x" + std::to_string (rr.ratioScale) + " -> " + std::to_string (eff.ratio) + ":1");
    }

    std::printf ("5. v0.3/v0.4 Modes, Hold/Range, Sidechain EQ, Mid/Side & Listen\n");
    {
        CompParams cp;
        cp.thresholdDb = -40.0f; cp.ratio = 3.0f; cp.kneeDb = 0.0f; cp.style = CompStyle::Clean;
        cp.mode = CompMode::Expand;
        const float expGr = Compressor::computeGainChangeDb (-50.0f, cp);
        cp.mode = CompMode::Upward; cp.thresholdDb = -30.0f; cp.ratio = 2.0f;
        const float upGr = Compressor::computeGainChangeDb (-50.0f, cp);
        const float upFloor = Compressor::computeGainChangeDb (-90.0f, cp);
        cp.rangeDb = 6.0f;
        const float upRanged = Compressor::computeGainChangeDb (-50.0f, cp);
        cp.mode = CompMode::Compress; cp.ratio = 20.0f;
        const float compRanged = Compressor::computeGainChangeDb (-10.0f, cp);
        check (std::fabs (expGr - 20.0f) < 1e-3f && std::fabs (upGr + 10.0f) < 1e-3f && std::fabs (upFloor) < 1e-6f
                   && std::fabs (upRanged + 6.0f) < 1e-4f && std::fabs (compRanged - 6.0f) < 1e-4f,
               "static curves: Expand 20 dB cut, Upward 10 dB lift, noise-floor fade, Range caps at 6 dB");

        auto tone = [&] (float db, double hz, int len, std::vector<float>& l, std::vector<float>& r, float rSign = 1.0f) {
            const float a = std::pow (10.0f, db / 20.0f);
            l.assign ((std::size_t) len, 0.0f); r.assign ((std::size_t) len, 0.0f);
            for (int i = 0; i < len; ++i)
            {
                const float v = a * (float) std::sin (2.0 * std::numbers::pi * hz * i / sr);
                l[(std::size_t) i] = v; r[(std::size_t) i] = rSign * v;
            }
        };
        auto steadyGainDb = [&] (const CompParams& prm, float inDb, double hz) {
            Compressor c; c.prepare (sr); c.setParams (prm, true);
            std::vector<float> l, r;
            tone (inDb, hz, sr, l, r);
            const std::vector<float> dry = l;
            c.process (l.data(), r.data(), l.size());
            return 20.0 * std::log10 (rmsRange (l, sr / 2, (std::size_t) sr) / rmsRange (dry, sr / 2, (std::size_t) sr));
        };

        CompParams base;
        base.thresholdDb = -40.0f; base.ratio = 4.0f; base.kneeDb = 0.0f; base.attackMs = 1.0f; base.releaseMs = 50.0f;
        base.scHpfHz = 20.0f; base.style = CompStyle::Clean;
        CompParams ex = base; ex.mode = CompMode::Expand;
        CompParams exR = ex;  exR.rangeDb = 10.0f;
        const double exGain = steadyGainDb (ex, -50.0f, 1000.0), exRanged = steadyGainDb (exR, -50.0f, 1000.0);
        CompParams up = base; up.mode = CompMode::Upward; up.thresholdDb = -20.0f; up.ratio = 2.0f;
        const double upGain = steadyGainDb (up, -40.0f, 1000.0);
        check (exGain < -25.0 && std::fabs (exRanged + 10.0) < 0.5 && std::fabs (upGain - 10.0) < 0.7,
               "audio: Expander " + std::to_string (exGain) + " dB, ranged " + std::to_string (exRanged)
                   + " dB, Upward lift +" + std::to_string (upGain) + " dB");

        // Inflate & Shape: static curves (thr -30, 2:1, hard knee) and steady-state audio
        {
            CompParams c2; c2.thresholdDb = -30.0f; c2.ratio = 2.0f; c2.kneeDb = 0.0f; c2.style = CompStyle::Clean;
            c2.mode = CompMode::Inflate;
            const float infAbove = Compressor::computeGainChangeDb (-20.0f, c2), infBelow = Compressor::computeGainChangeDb (-40.0f, c2);
            c2.mode = CompMode::Shape;
            const float shpAbove = Compressor::computeGainChangeDb (-20.0f, c2), shpBelow = Compressor::computeGainChangeDb (-40.0f, c2);
            const float shpFloor = Compressor::computeGainChangeDb (-90.0f, c2);
            c2.rangeDb = 3.0f;
            const float shpRangedA = Compressor::computeGainChangeDb (-20.0f, c2), shpRangedB = Compressor::computeGainChangeDb (-40.0f, c2);
            check (std::fabs (infAbove + 5.0f) < 1e-4f && std::fabs (infBelow) < 1e-6f
                       && std::fabs (shpAbove - 5.0f) < 1e-4f && std::fabs (shpBelow + 5.0f) < 1e-4f && std::fabs (shpFloor) < 1e-6f
                       && std::fabs (shpRangedA - 3.0f) < 1e-4f && std::fabs (shpRangedB + 3.0f) < 1e-4f,
                   "static curves: Inflate lifts peaks +5 dB, Shape cuts above / lifts below by 5 dB, Floor + Range respected");

            CompParams inf = base; inf.mode = CompMode::Inflate; inf.thresholdDb = -30.0f; inf.ratio = 2.0f;
            CompParams shp = inf; shp.mode = CompMode::Shape;
            const double infLoud = steadyGainDb (inf, -20.0f, 1000.0), infQuiet = steadyGainDb (inf, -40.0f, 1000.0);
            const double shpLoud = steadyGainDb (shp, -20.0f, 1000.0), shpQuiet = steadyGainDb (shp, -40.0f, 1000.0);
            check (std::fabs (infLoud - 5.0) < 0.7 && std::fabs (infQuiet) < 0.1 && shpLoud < -4.3 && shpQuiet > 4.3,
                   "audio: Inflate +" + std::to_string (infLoud) + " dB on loud / " + std::to_string (infQuiet)
                       + " dB on quiet; Shape " + std::to_string (shpLoud) + " / +" + std::to_string (shpQuiet) + " dB");
        }

        // SC Gain shifts the detector like a threshold move; RMS Mix ignores short clicks
        {
            CompParams g6 = base; g6.thresholdDb = -24.0f; g6.scGainDb = 6.0f;
            CompParams t30 = base; t30.thresholdDb = -30.0f;
            const double viaGain = steadyGainDb (g6, -12.0f, 1000.0), viaThresh = steadyGainDb (t30, -12.0f, 1000.0);

            auto clickGr = [&] (float rmsMix) {
                CompParams c3 = base; c3.thresholdDb = -30.0f; c3.ratio = 8.0f; c3.attackMs = 0.1f;
                c3.rmsMix = rmsMix; c3.rmsLengthMs = 300.0f;
                Compressor c; c.prepare (sr); c.setParams (c3, true);
                std::vector<float> l ((std::size_t) sr / 2, 0.0f), r;
                for (int i = 0; i < sr / 2; ++i)
                    if (i % (sr / 5) < sr / 200) // 5 ms clicks every 200 ms
                        l[(std::size_t) i] = 0.5f * (float) std::sin (2.0 * std::numbers::pi * 2000.0 * i / sr);
                r = l;
                float maxGr = 0.0f;
                for (int pos = 0; pos < sr / 2; pos += 64)
                    maxGr = std::max (maxGr, c.process (l.data() + pos, r.data() + pos, 64).gainReductionDb);
                return maxGr;
            };
            const float peakGr = clickGr (0.0f), rmsGr = clickGr (1.0f);
            check (std::fabs (viaGain - viaThresh) < 0.05 && rmsGr < peakGr * 0.5f,
                   "SC Gain +6 dB == threshold -6 dB (" + std::to_string (viaGain) + " vs " + std::to_string (viaThresh)
                       + " dB); RMS Mix 100% on 5 ms clicks " + std::to_string (rmsGr) + " dB GR vs peak " + std::to_string (peakGr) + " dB");
        }

        // Delta null test: Output + Delta == dry (no makeup, 0 latency)
        {
            CompParams d = base; d.thresholdDb = -24.0f;
            Compressor cOut, cDelta;
            cOut.prepare (sr); cDelta.prepare (sr);
            cOut.setParams (d, true);
            d.listen = ListenMode::Delta;
            cDelta.setParams (d, true);
            std::vector<float> l1, r1, l2, r2;
            tone (-6.0f, 1000.0, sr / 2, l1, r1);
            l2 = l1; r2 = r1;
            const std::vector<float> dry = l1;
            cOut.process (l1.data(), r1.data(), l1.size());
            cDelta.process (l2.data(), r2.data(), l2.size());
            float maxErr = 0.0f, deltaPeak = 0.0f;
            for (std::size_t i = 0; i < dry.size(); ++i)
            {
                maxErr = std::max (maxErr, std::fabs (l1[i] + l2[i] - dry[i]));
                deltaPeak = std::max (deltaPeak, std::fabs (l2[i]));
            }
            check (maxErr < 1e-5f && deltaPeak > 0.1f, "Delta listen nulls against output (max err " + std::to_string (maxErr) + ")");
        }

        // Sidechain listen + EQ: HPF kills 50 Hz, bell +12 dB lifts 6.5 kHz in the detector signal
        {
            auto scListenGainDb = [&] (CompParams prm, double hz) {
                prm.listen = ListenMode::Sidechain;
                Compressor c; c.prepare (sr); c.setParams (prm, true);
                std::vector<float> l, r;
                tone (-20.0f, hz, sr / 2, l, r);
                const std::vector<float> dry = l;
                c.process (l.data(), r.data(), l.size());
                return 20.0 * std::log10 (rmsRange (l, sr / 4, l.size()) / rmsRange (dry, sr / 4, dry.size()));
            };
            CompParams hp = base; hp.scHpfHz = 400.0f;
            CompParams bell = base; bell.scBellHz = 6500.0f; bell.scBellDb = 12.0f;
            CompParams lp = base; lp.scLpfHz = 2000.0f;
            const double hpG = scListenGainDb (hp, 50.0), bellG = scListenGainDb (bell, 6500.0), lpG = scListenGainDb (lp, 12000.0);
            check (hpG < -30.0 && std::fabs (bellG - 12.0) < 0.3 && lpG < -20.0,
                   "SC listen: HPF 50 Hz " + std::to_string (hpG) + " dB, Bell +" + std::to_string (bellG)
                       + " dB, LPF 12 kHz " + std::to_string (lpG) + " dB");

            CompParams deEss = base; deEss.thresholdDb = -30.0f;
            const double plain = steadyGainDb (deEss, -24.0f, 6500.0);
            deEss.scBellHz = 6500.0f; deEss.scBellDb = 12.0f;
            const double withBell = steadyGainDb (deEss, -24.0f, 6500.0);
            check (withBell < plain - 6.0, "SC Bell turns it into a de-esser (" + std::to_string (plain) + " dB -> "
                                               + std::to_string (withBell) + " dB on 6.5 kHz)");
        }

        // Multi-band sidechain EQ: Butterworth slopes, Bell 2, Q, high shelf (response math + real audio)
        {
            auto resp = [&] (CompParams prm, double hz) { return Compressor::sidechainResponseDb (prm, hz, sr); };
            CompParams h = base; h.scHpfHz = 400.0f;
            CompParams h48 = h; h48.scHpfSlope = 2;
            CompParams b2 = base; b2.scBell2Hz = 1500.0f; b2.scBell2Db = 6.0f;
            CompParams wide = base; wide.scBellHz = 2000.0f; wide.scBellDb = 12.0f; wide.scBellQ = 0.7f;
            CompParams narrow = wide; narrow.scBellQ = 4.0f;
            CompParams sh = base; sh.scShelfHz = 4000.0f; sh.scShelfDb = 6.0f;
            const double oct12 = resp (h, 200.0), oct48 = resp (h48, 200.0);
            check (std::fabs (resp (h, 400.0) + 3.01) < 0.05 && std::fabs (resp (h48, 400.0) + 3.01) < 0.05
                       && oct12 < -11.0 && oct12 > -13.0 && oct48 < -46.0 && oct48 > -50.0
                       && std::fabs (resp (b2, 1500.0) - 6.0) < 0.01
                       && resp (narrow, 2828.0) < resp (wide, 2828.0) - 4.0
                       && std::fabs (resp (sh, 16000.0) - 6.0) < 0.3 && std::fabs (resp (sh, 200.0)) < 0.1,
                   "SC EQ math: -3 dB at cutoff for 12 & 48 dB/oct, one octave down " + std::to_string (oct12) + " / "
                       + std::to_string (oct48) + " dB, Bell 2 +6 dB, Q narrows, shelf +6 dB");

            CompParams h48l = h48; h48l.listen = ListenMode::Sidechain;
            Compressor c; c.prepare (sr); c.setParams (h48l, true);
            std::vector<float> l, r;
            tone (-20.0f, 100.0, sr / 2, l, r);
            const std::vector<float> dry = l;
            c.process (l.data(), r.data(), l.size());
            const double g100 = 20.0 * std::log10 (rmsRange (l, sr / 4, l.size()) / rmsRange (dry, sr / 4, dry.size()));
            check (g100 < -45.0, "48 dB/oct SC HPF at 400 Hz removes " + std::to_string (-g100) + " dB of a 100 Hz tone (audio)");
        }

        // Hold keeps gain reduction in place after the signal drops
        {
            auto grAfterBurst = [&] (float holdMs) {
                CompParams h = base; h.thresholdDb = -20.0f; h.holdMs = holdMs;
                Compressor c; c.prepare (sr); c.setParams (h, true);
                std::vector<float> l, r;
                tone (-6.0f, 1000.0, sr / 5, l, r);
                c.process (l.data(), r.data(), l.size());
                const float peakGr = c.process (l.data(), r.data(), 96).gainReductionDb;
                std::vector<float> z ((std::size_t) sr / 25, 0.0f), z2 = z; // 40 ms silence
                c.process (z.data(), z2.data(), z.size());
                std::vector<float> t ((std::size_t) 48, 0.0f), t2 = t;
                return std::pair<float, float> { peakGr, c.process (t.data(), t2.data(), t.size()).gainReductionDb };
            };
            const auto [peakNoHold, afterNoHold] = grAfterBurst (0.0f);
            const auto [peakHold, afterHold] = grAfterBurst (100.0f);
            check (afterHold > peakHold * 0.9f && afterNoHold < peakNoHold * 0.6f,
                   "Hold 100 ms keeps " + std::to_string (afterHold) + " dB GR 40 ms after the hit (no hold: "
                       + std::to_string (afterNoHold) + " dB)");
        }

        // Mid/Side: loud side + quiet mid, 0% link -> mid untouched in M/S, but pulled down in L/R
        {
            auto midGainDb = [&] (bool ms) {
                CompParams m = base; m.thresholdDb = -24.0f; m.stereoLink = 0.0f; m.midSide = ms;
                Compressor c; c.prepare (sr); c.setParams (m, true);
                std::vector<float> sl, sr2, ml, mr;
                tone (-6.0f, 800.0, sr, sl, sr2, -1.0f);  // side
                tone (-36.0f, 300.0, sr, ml, mr);          // mid
                std::vector<float> l (sl.size()), r (sl.size()), dryMid (sl.size()), outMid (sl.size());
                for (std::size_t i = 0; i < l.size(); ++i) { l[i] = sl[i] + ml[i]; r[i] = sr2[i] + mr[i]; dryMid[i] = ml[i]; }
                c.process (l.data(), r.data(), l.size());
                for (std::size_t i = 0; i < l.size(); ++i) outMid[i] = 0.5f * (l[i] + r[i]);
                return 20.0 * std::log10 (rmsRange (outMid, sr / 2, l.size()) / rmsRange (dryMid, sr / 2, l.size()));
            };
            const double msMid = midGainDb (true), lrMid = midGainDb (false);
            check (std::fabs (msMid) < 0.2 && lrMid < -6.0,
                   "M/S detection leaves quiet mid untouched (" + std::to_string (msMid) + " dB) vs L/R ("
                       + std::to_string (lrMid) + " dB)");
        }

        // Mid-Only & Side-Only isolation (even with 100% Stereo Link!)
        {
            auto measureMidAndSide = [&] (StereoMode sm) {
                CompParams m = base; m.thresholdDb = -26.0f; m.ratio = 6.0f; m.stereoLink = 1.0f; m.stereoMode = sm;
                Compressor c; c.prepare (sr); c.setParams (m, true);
                std::vector<float> sl, sr2, ml, mr;
                tone (-8.0f, 900.0, sr, sl, sr2, -1.0f);  // loud side
                tone (-8.0f, 320.0, sr, ml, mr, 1.0f);    // loud mid
                std::vector<float> l (sl.size()), r (sl.size()), outMid (sl.size()), outSide (sl.size());
                for (std::size_t i = 0; i < l.size(); ++i) { l[i] = sl[i] + ml[i]; r[i] = sr2[i] + mr[i]; }
                c.process (l.data(), r.data(), l.size());
                for (std::size_t i = 0; i < l.size(); ++i) { outMid[i] = 0.5f * (l[i] + r[i]); outSide[i] = 0.5f * (l[i] - r[i]); }
                return std::pair<double, double> {
                    20.0 * std::log10 (rmsRange (outMid, sr / 2, l.size()) / rmsRange (ml, sr / 2, l.size())),
                    20.0 * std::log10 (rmsRange (outSide, sr / 2, l.size()) / rmsRange (sl, sr / 2, l.size()))
                };
            };
            const auto [midG_midOnly, sideG_midOnly]   = measureMidAndSide (StereoMode::MidOnly);
            const auto [midG_sideOnly, sideG_sideOnly] = measureMidAndSide (StereoMode::SideOnly);
            check (midG_midOnly < -10.0 && std::fabs (sideG_midOnly) < 0.02
                       && sideG_sideOnly < -10.0 && std::fabs (midG_sideOnly) < 0.02,
                   "Mid-Only compresses Mid (" + std::to_string (midG_midOnly) + " dB, Side " + std::to_string (sideG_midOnly)
                       + " dB); Side-Only compresses Side (" + std::to_string (sideG_sideOnly) + " dB, Mid " + std::to_string (midG_sideOnly) + " dB)");
        }

        // Minimum-Phase oversampling (0-sample latency across 2x..16x, unity passband) + ADAA clipper
        {
            for (int order : { 1, 2, 3, 4 })
            {
                StereoOversampler os;
                const int lat = StereoOversampler::latencySamples (order, true);
                const int n = 4096;
                std::vector<float> x ((std::size_t) n), y ((std::size_t) n);
                for (int i = 0; i < n; ++i)
                {
                    x[(std::size_t) i] = 0.5f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);
                    float u[StereoOversampler::kMaxFactor];
                    os.upsample (0, order, x[(std::size_t) i], u, true);
                    y[(std::size_t) i] = os.downsample (0, order, u, true);
                }
                const double gainErrDb = std::fabs (20.0 * std::log10 (rmsRange (y, 500, 3800) / rmsRange (x, 500, 3800)));
                check (lat == 0 && gainErrDb < 0.02,
                       std::to_string (1 << order) + "x Minimum-Phase oversampler: 0-sample latency, 1 kHz gain err "
                           + std::to_string (gainErrDb) + " dB");
            }
        }

        // Program-Dependent Auto-Release: brief transient burst recovers much faster than sustained note
        {
            auto grAfterSilence = [&] (int hitSamples) {
                CompParams ar = base; ar.thresholdDb = -24.0f; ar.ratio = 6.0f; ar.attackMs = 0.5f;
                ar.releaseMs = 120.0f; ar.autoRelease = true;
                Compressor c; c.prepare (sr); c.setParams (ar, true);
                std::vector<float> l, r;
                tone (-4.0f, 500.0, hitSamples, l, r);
                c.process (l.data(), r.data(), l.size());
                std::vector<float> z ((std::size_t) (sr / 16), 0.0f), z2 = z; // ~62 ms release check
                c.process (z.data(), z2.data(), z.size());
                std::vector<float> probe (32, 0.0f), probe2 = probe;
                return c.process (probe.data(), probe2.data(), probe.size()).gainReductionDb;
            };
            const float grShortHit  = grAfterSilence (sr / 200); // 5 ms transient spike
            const float grSustained = grAfterSilence (sr / 2);   // 500 ms sustained note
            check (grSustained > grShortHit * 2.2f,
                   "Auto-Release recovers fast after 5 ms transient (" + std::to_string (grShortHit)
                       + " dB left) vs slow after 500 ms sustain (" + std::to_string (grSustained) + " dB left)");
        }

        // True Feedback topology: hits calibrated steady-state target GR cleanly without oscillation
        {
            CompParams fb = base; fb.thresholdDb = -22.0f; fb.ratio = 4.0f; fb.attackMs = 2.0f; fb.releaseMs = 120.0f;
            fb.feedback = true; fb.style = CompStyle::Vca;
            const double fbGain = steadyGainDb (fb, -10.0f, 1000.0);
            check (std::fabs (fbGain + 9.0) < 0.75,
                   "True Feedback topology hits calibrated 4:1 steady-state GR (" + std::to_string (fbGain) + " dB)");
        }

        // 4-Band Complementary Spectral Taming: tames harsh 3.5 kHz resonance while preserving 250 Hz body
        {
            CompParams sp = base; sp.thresholdDb = -20.0f; sp.ratio = 4.0f; sp.attackMs = 1.0f; sp.releaseMs = 80.0f;
            sp.scLpfHz = 1000.0f; sp.scLpfSlope = 2; // prevent broadband detector from reacting to 3.5 kHz
            Compressor cOff, cOn;
            cOff.prepare (sr); cOn.prepare (sr);
            cOff.setParams (sp, true);
            sp.spectral = 1.0f;
            cOn.setParams (sp, true);

            std::vector<float> bodyL, bodyR, harshL, harshR;
            tone (-24.0f, 250.0, sr, bodyL, bodyR);
            tone (-6.0f, 3500.0, sr, harshL, harshR);
            std::vector<float> l0 (sr), r0 (sr), l1 (sr), r1 (sr);
            for (int i = 0; i < sr; ++i)
            {
                l0[(std::size_t) i] = l1[(std::size_t) i] = bodyL[(std::size_t) i] + harshL[(std::size_t) i];
                r0[(std::size_t) i] = r1[(std::size_t) i] = bodyR[(std::size_t) i] + harshR[(std::size_t) i];
            }
            cOff.process (l0.data(), r0.data(), (std::size_t) sr);
            cOn.process (l1.data(), r1.data(), (std::size_t) sr);
            const double rmsOff = rmsRange (l0, sr / 2, (std::size_t) sr);
            const double rmsOn  = rmsRange (l1, sr / 2, (std::size_t) sr);
            const double tameDb = 20.0 * std::log10 (rmsOn / rmsOff);
            check (tameDb < -4.5,
                   "4-band Spectral mode tames poking 3.5 kHz harshness by " + std::to_string (tameDb) + " dB (0 samples latency)");
        }
    }

    std::printf ("6. CPU Benchmark (10 s stereo @ 48 kHz, VCA, 5 ms lookahead, full SC EQ)\n");
    {
        const int n = sr * 10, block = 512;
        std::vector<float> l ((std::size_t) n), r ((std::size_t) n);
        Rng rng;
        for (int i = 0; i < n; ++i) { l[(std::size_t) i] = 0.3f * (float) rng.nextSigned(); r[(std::size_t) i] = 0.3f * (float) rng.nextSigned(); }
        for (int order = 0; order <= 4; ++order)
        {
            Compressor c; c.prepare (sr);
            CompParams cp; cp.style = CompStyle::Vca; cp.lookaheadMs = 5.0f; cp.oversamplingOrder = order;
            cp.scHpfHz = 80.0f; cp.scLpfHz = 12000.0f; cp.scBellDb = 6.0f; cp.autoLufsMatch = true;
            c.setParams (cp, true);
            auto bl = l, br = r;
            const auto t0 = std::chrono::steady_clock::now();
            for (int pos = 0; pos < n; pos += block)
                c.process (bl.data() + pos, br.data() + pos, (std::size_t) std::min (block, n - pos));
            const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            const double rt = 10.0 / secs;
            // Generous floor so slow CI runners pass; a real-time plug-in needs well above 1x.
            check (rt > (order >= 3 ? 5.0 : 25.0), std::to_string (1 << order) + "x OS: " + std::to_string ((int) rt)
                                                       + "x real-time (" + std::to_string (100.0 / rt) + "% of one core)");
        }
    }

    std::printf ("%s\n", failures == 0 ? "ALL PASSED" : (std::to_string (failures) + " FAILED").c_str());
    return failures == 0 ? 0 : 1;
}
