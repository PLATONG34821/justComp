#include "AnalyzerChecks.h"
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

#include "Check.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

using namespace justcomp;

namespace
{

#if defined(_MSC_VER)
#define JUSTCOMP_NOINLINE __declspec(noinline)
#else
#define JUSTCOMP_NOINLINE __attribute__ ((noinline))
#endif

constexpr int sr = 48000;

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
    for (std::size_t i = a; i < b; ++i)
        sum += (double) x[i] * x[i];
    return std::sqrt (sum / (double) std::max<std::size_t> (1, b - a));
}

JUSTCOMP_NOINLINE void testGainAndTopologies()
{
    std::printf ("1. Gain Computer, Topologies (Clean/VCA/Opto/FET) & Soft Clipper\n");
    {
        const float grBelow = Compressor::computeGainReductionDb (-24.0f, -20.0f, 4.0f, 8.0f, CompStyle::Clean);
        const float grMid = Compressor::computeGainReductionDb (-20.0f, -20.0f, 4.0f, 8.0f, CompStyle::Clean);
        const float grTop = Compressor::computeGainReductionDb (-16.0f, -20.0f, 4.0f, 8.0f, CompStyle::Clean);
        const float grHard = Compressor::computeGainReductionDb (-12.0f, -20.0f, 4.0f, 0.0f, CompStyle::Clean);
        check (std::fabs (grBelow) < 1e-5f && std::fabs (grMid - 0.75f) < 1e-4f && std::fabs (grTop - 3.0f) < 1e-4f &&
                   std::fabs (grHard - 6.0f) < 1e-4f,
               "quadratic soft-knee gain computer exact at boundaries and centre");

        // Steady -10 dBFS 1 kHz sine through VCA Threshold -22 dB, Ratio 4:1, Knee 0 dB -> ~9.0 dB GR
        Compressor comp;
        comp.prepare (sr);
        CompParams p;
        p.thresholdDb = -22.0f;
        p.ratio = 4.0f;
        p.attackMs = 2.0f;
        p.releaseMs = 150.0f;
        p.kneeDb = 0.0f;
        p.scHpfHz = 20.0f;
        p.style = CompStyle::Vca;
        comp.setParams (p, true);

        std::vector<float> l ((std::size_t) sr), r ((std::size_t) sr);
        const float amp = std::pow (10.0f, -10.0f / 20.0f);
        for (int i = 0; i < sr; ++i)
            l[(std::size_t) i] = r[(std::size_t) i] = amp * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);

        const auto m = comp.process (l.data(), r.data(), (std::size_t) sr);
        float tailPeak = 0.0f;
        for (int i = sr / 2; i < sr; ++i)
            tailPeak = std::max (tailPeak, std::fabs (l[(std::size_t) i]));
        const float tailPeakDb = 20.0f * std::log10 (tailPeak);
        check (std::fabs (tailPeakDb - (-19.0f)) < 0.40f && m.gainReductionDb > 8.6f && m.gainReductionDb < 9.4f,
               "1 kHz sine at -10 dBFS compressed by ~9.0 dB to " + std::to_string (tailPeakDb) + " dBFS");

        // FET vs Opto transient attack speed comparison on a sudden -4 dBFS burst
        auto measureBurstGrAfter2ms = [&] (CompStyle st)
        {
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
        const float fetGr2ms = measureBurstGrAfter2ms (CompStyle::Fet);
        const float optoGr2ms = measureBurstGrAfter2ms (CompStyle::Opto);
        check (fetGr2ms > optoGr2ms * 1.8f, "FET topology grabs 2 ms burst much faster than Opto (FET " +
                                                std::to_string (fetGr2ms) + " dB vs Opto " +
                                                std::to_string (optoGr2ms) + " dB)");

        // Soft clipper ceiling safety
        check (std::fabs (Compressor::softClipSample (0.5f) - 0.5f) < 1e-6f &&
                   Compressor::softClipSample (4.0f) < 0.990f && Compressor::softClipSample (-4.0f) > -0.990f,
               "tanh soft clipper linear below -2.15 dBFS and bounded under -0.1 dBFS ceiling");

        // Input & Output gain trims + unity bypass
        {
            Compressor cIn, cOut, cByp;
            cIn.prepare (sr);
            cOut.prepare (sr);
            cByp.prepare (sr);
            CompParams pIn = p;
            pIn.inputGainDb = 6.0f; // -10 dBFS + 6 dB = -4 dBFS -> 18 dB over -22 dB -> 13.5 dB GR
            CompParams pOut = p;
            pOut.outputGainDb = -6.0f;
            CompParams pByp = p;
            pByp.inputGainDb = 12.0f;
            pByp.outputGainDb = -12.0f;
            pByp.bypass = true;
            cIn.setParams (pIn, true);
            cOut.setParams (pOut, true);
            cByp.setParams (pByp, true);
            std::vector<float> il ((std::size_t) sr), ir ((std::size_t) sr);
            std::vector<float> ol ((std::size_t) sr), or_ ((std::size_t) sr);
            std::vector<float> bl ((std::size_t) sr), br ((std::size_t) sr);
            for (int i = 0; i < sr; ++i)
                il[i] = ir[i] = ol[i] = or_[i] = bl[i] = br[i] =
                    amp * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);
            const auto mIn = cIn.process (il.data(), ir.data(), (std::size_t) sr);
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
            check (mIn.gainReductionDb > 13.0f && mIn.gainReductionDb < 14.0f &&
                       std::fabs (outPkDb - (-25.0f)) < 0.45f && mOut.gainReductionDb < 9.5f &&
                       std::fabs (bypPkDb - (-10.0f)) < 0.05f,
                   "Input (+6 dB -> " + std::to_string (mIn.gainReductionDb) + " dB GR), Output (-6 dB -> " +
                       std::to_string (outPkDb) + " dBFS) & unity bypass (" + std::to_string (bypPkDb) + " dBFS)");
        }
    }
}

JUSTCOMP_NOINLINE void testOversamplingAndSidechain()
{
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
            check (snr > 75.0, std::to_string (1 << order) + "x linear-phase oversampler exact " +
                                   std::to_string (lat) + "-sample latency, passband SNR " + std::to_string (snr) +
                                   " dB");
        }

#if defined(JUSTCOMP_SIMD_FIR_AVAILABLE)
        // Verify SIMD halfband FIR stays within floating-point tolerance of scalar reference across 2x..16x.
        {
            ScalarStereoOversampler scalar;
            SimdStereoOversampler simd;
            float maxDiff = 0.0f;
            bool ok = true;
            std::uint32_t seed = 42u;
            for (int order : { 1, 2, 3, 4 })
            {
                scalar.reset();
                simd.reset();
                for (int frame = 0; frame < 1024; ++frame)
                {
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        seed = seed * 1664525u + 1013904223u;
                        const float x = (float) ((double) (seed >> 8) / (double) (1u << 23) - 1.0);
                        float a[StereoOversampler::kMaxFactor], b[StereoOversampler::kMaxFactor];
                        scalar.upsample (ch, order, x, a);
                        simd.upsample (ch, order, x, b);
                        for (int k = 0; k < (1 << order); ++k)
                        {
                            a[k] -= 0.25f * a[k] * a[k] * a[k];
                            b[k] -= 0.25f * b[k] * b[k] * b[k];
                        }
                        const float ya = scalar.downsample (ch, order, a);
                        const float yb = simd.downsample (ch, order, b);
                        ok = ok && std::isfinite (ya) && std::isfinite (yb);
                        maxDiff = std::max (maxDiff, std::abs (ya - yb));
                    }
                }
            }
            check (ok && maxDiff < 2.0e-6f,
                   "SIMD linear-phase 2x..16x FIR matches scalar (max diff " + std::to_string (maxDiff) + ")");
        }
#endif

        // True Lookahead test: 3.0 ms lookahead catches sudden step transient ahead of time!
        auto peakOnStepBurst = [&] (float lookMs)
        {
            Compressor c;
            c.prepare (sr);
            CompParams cp;
            cp.thresholdDb = -20.0f;
            cp.ratio = 8.0f;
            cp.attackMs = 2.0f;
            cp.releaseMs = 100.0f;
            cp.kneeDb = 0.0f;
            cp.scHpfHz = 20.0f;
            cp.lookaheadMs = lookMs;
            cp.style = CompStyle::Clean;
            c.setParams (cp, true);
            const int pre = sr / 10, hit = sr / 20;
            std::vector<float> l ((std::size_t) (pre + hit), 0.0f), r ((std::size_t) (pre + hit), 0.0f);
            for (int i = pre; i < pre + hit; ++i)
                l[(std::size_t) i] = r[(std::size_t) i] =
                    0.8f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);
            c.process (l.data(), r.data(), l.size());
            float maxOut = 0.0f;
            for (float v : l)
                maxOut = std::max (maxOut, std::fabs (v));
            return std::pair<float, int>{ 20.0f * std::log10 (maxOut), c.latencySamples() };
        };
        const auto [peakNoLook, lat0] = peakOnStepBurst (0.0f);
        const auto [peakLook3, lat3] = peakOnStepBurst (3.0f);
        check (lat0 == 0 && lat3 == 144 && peakLook3 < peakNoLook - 4.0f,
               "3.0 ms lookahead (PDC " + std::to_string (lat3) + " samples) tames initial transient peak (" +
                   std::to_string (peakNoLook) + " dBFS -> " + std::to_string (peakLook3) + " dBFS)");

        // Dual-Mono (0% Link) vs Stereo Linked (100% Link): loud Left (-6 dBFS), quiet Right (-30 dBFS)
        auto runLinkTest = [&] (float link)
        {
            Compressor c;
            c.prepare (sr);
            CompParams cp;
            cp.thresholdDb = -20.0f;
            cp.ratio = 6.0f;
            cp.attackMs = 1.0f;
            cp.releaseMs = 100.0f;
            cp.kneeDb = 0.0f;
            cp.scHpfHz = 20.0f;
            cp.stereoLink = link;
            cp.style = CompStyle::Clean;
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
        const double rightGainLinked = runLinkTest (1.0f);
        const double rightGainDualMono = runLinkTest (0.0f);
        check (rightGainLinked < -9.0 && std::fabs (rightGainDualMono) < 0.1,
               "Stereo Link 100% ducks quiet R by " + std::to_string (rightGainLinked) +
                   " dB; Dual-Mono 0% leaves quiet R untouched (" + std::to_string (rightGainDualMono) + " dB)");

        // External Sidechain ducking + Closed-Loop BS.1770 LUFS Matcher
        {
            Compressor c;
            c.prepare (sr);
            CompParams cp;
            cp.thresholdDb = -28.0f;
            cp.ratio = 4.0f;
            cp.attackMs = 5.0f;
            cp.releaseMs = 120.0f;
            cp.scHpfHz = 20.0f;
            cp.autoLufsMatch = true;
            cp.style = CompStyle::Clean;
            c.setParams (cp, true);

            const int n = sr * 3;
            const float a = std::pow (10.0f, -18.0f / 20.0f);
            std::vector<float> l ((std::size_t) n), r ((std::size_t) n);
            for (int i = 0; i < n; ++i)
                l[(std::size_t) i] = r[(std::size_t) i] =
                    a * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);

            FeatureAnalyzer faIn, faOut;
            faIn.prepare (sr);
            faOut.prepare (sr);
            faIn.pushSamples (l.data(), r.data(), (std::size_t) n);
            const auto bm = c.process (l.data(), r.data(), (std::size_t) n);
            // Measure last 1.5s after LUFS servo settles
            faOut.pushSamples (l.data() + sr, r.data() + sr, (std::size_t) (n - sr));
            const float inLufs = faIn.computeLearnFeatures().lufsIntegrated;
            const float outLufs = faOut.computeLearnFeatures().lufsIntegrated;
            check (bm.gainReductionDb > 6.5f && std::fabs (outLufs - inLufs) < 0.45f,
                   "Closed-loop BS.1770 LUFS matcher locks output (" + std::to_string (outLufs) + " LUFS) to input (" +
                       std::to_string (inLufs) + " LUFS) despite " + std::to_string (bm.gainReductionDb) + " dB GR");
        }

        // Oversampled External Sidechain is upsampled like the main path: feeding the input itself
        // as the ext key must match internal-sidechain output (same band-limited, time-aligned detector).
        for (const auto& [order, minPh] : { std::pair{ 1, false }, { 2, false }, { 3, false }, { 4, false }, { 2, true } })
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
            auto run = [&] (bool ext)
            {
                Compressor c;
                c.prepare (sr);
                CompParams cp;
                cp.thresholdDb = -24.0f;
                cp.ratio = 6.0f;
                cp.attackMs = 0.3f;
                cp.releaseMs = 60.0f;
                cp.style = CompStyle::Vca;
                cp.autoLufsMatch = false;
                cp.oversamplingOrder = order;
                cp.mix = minPh ? 1.0f : 0.5f;
                cp.minPhaseOs = minPh;
                cp.extSidechain = ext;
                c.setParams (cp, true);
                std::vector<float> l = src, r = src;
                c.process (l.data(), r.data(), (std::size_t) n, ext ? src.data() : nullptr, ext ? src.data() : nullptr);
                return l;
            };
            const auto internal = run (false), external = run (true);
            float maxDiff = 0.0f;
            for (int i = 0; i < n; ++i)
                maxDiff = std::max (maxDiff, std::fabs (internal[(std::size_t) i] - external[(std::size_t) i]));
            check (maxDiff < 1.0e-5f, std::to_string (1 << order) +
                                          (minPh ? "x Minimum-Phase" : "x Linear-Phase Mix 50%") +
                                          " Ext Sidechain matches internal sidechain (max diff " +
                                          std::to_string (maxDiff) + ")");
        }
    }
}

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

JUSTCOMP_NOINLINE void testModesAndListen()
{
    std::printf ("5. v0.3/v0.4 Modes, Hold/Range, Sidechain EQ, Mid/Side & Listen\n");
    {
        CompParams cp;
        cp.thresholdDb = -40.0f;
        cp.ratio = 3.0f;
        cp.kneeDb = 0.0f;
        cp.style = CompStyle::Clean;
        cp.mode = CompMode::Expand;
        const float expGr = Compressor::computeGainChangeDb (-50.0f, cp);
        cp.mode = CompMode::Upward;
        cp.thresholdDb = -30.0f;
        cp.ratio = 2.0f;
        const float upGr = Compressor::computeGainChangeDb (-50.0f, cp);
        const float upFloor = Compressor::computeGainChangeDb (-90.0f, cp);
        cp.rangeDb = 6.0f;
        const float upRanged = Compressor::computeGainChangeDb (-50.0f, cp);
        cp.mode = CompMode::Compress;
        cp.ratio = 20.0f;
        const float compRanged = Compressor::computeGainChangeDb (-10.0f, cp);
        check (std::fabs (expGr - 20.0f) < 1e-3f && std::fabs (upGr + 10.0f) < 1e-3f && std::fabs (upFloor) < 1e-6f &&
                   std::fabs (upRanged + 6.0f) < 1e-4f && std::fabs (compRanged - 6.0f) < 1e-4f,
               "static curves: Expand 20 dB cut, Upward 10 dB lift, noise-floor fade, Range caps at 6 dB");

        auto tone = [&] (float db, double hz, int len, std::vector<float>& l, std::vector<float>& r, float rSign = 1.0f)
        {
            const float a = std::pow (10.0f, db / 20.0f);
            l.assign ((std::size_t) len, 0.0f);
            r.assign ((std::size_t) len, 0.0f);
            for (int i = 0; i < len; ++i)
            {
                const float v = a * (float) std::sin (2.0 * std::numbers::pi * hz * i / sr);
                l[(std::size_t) i] = v;
                r[(std::size_t) i] = rSign * v;
            }
        };
        auto steadyGainDb = [&] (const CompParams& prm, float inDb, double hz)
        {
            Compressor c;
            c.prepare (sr);
            c.setParams (prm, true);
            std::vector<float> l, r;
            tone (inDb, hz, sr, l, r);
            const std::vector<float> dry = l;
            c.process (l.data(), r.data(), l.size());
            return 20.0 *
                   std::log10 (rmsRange (l, sr / 2, (std::size_t) sr) / rmsRange (dry, sr / 2, (std::size_t) sr));
        };

        CompParams base;
        base.thresholdDb = -40.0f;
        base.ratio = 4.0f;
        base.kneeDb = 0.0f;
        base.attackMs = 1.0f;
        base.releaseMs = 50.0f;
        base.scHpfHz = 20.0f;
        base.style = CompStyle::Clean;
        CompParams ex = base;
        ex.mode = CompMode::Expand;
        CompParams exR = ex;
        exR.rangeDb = 10.0f;
        const double exGain = steadyGainDb (ex, -50.0f, 1000.0), exRanged = steadyGainDb (exR, -50.0f, 1000.0);
        CompParams up = base;
        up.mode = CompMode::Upward;
        up.thresholdDb = -20.0f;
        up.ratio = 2.0f;
        const double upGain = steadyGainDb (up, -40.0f, 1000.0);
        check (exGain < -25.0 && std::fabs (exRanged + 10.0) < 0.5 && std::fabs (upGain - 10.0) < 0.7,
               "audio: Expander " + std::to_string (exGain) + " dB, ranged " + std::to_string (exRanged) +
                   " dB, Upward lift +" + std::to_string (upGain) + " dB");

        // Inflate & Shape: static curves (thr -30, 2:1, hard knee) and steady-state audio
        {
            CompParams c2;
            c2.thresholdDb = -30.0f;
            c2.ratio = 2.0f;
            c2.kneeDb = 0.0f;
            c2.style = CompStyle::Clean;
            c2.mode = CompMode::Inflate;
            const float infAbove = Compressor::computeGainChangeDb (-20.0f, c2),
                        infBelow = Compressor::computeGainChangeDb (-40.0f, c2);
            c2.mode = CompMode::Shape;
            const float shpAbove = Compressor::computeGainChangeDb (-20.0f, c2),
                        shpBelow = Compressor::computeGainChangeDb (-40.0f, c2);
            const float shpFloor = Compressor::computeGainChangeDb (-90.0f, c2);
            c2.rangeDb = 3.0f;
            const float shpRangedA = Compressor::computeGainChangeDb (-20.0f, c2),
                        shpRangedB = Compressor::computeGainChangeDb (-40.0f, c2);
            check (std::fabs (infAbove + 5.0f) < 1e-4f && std::fabs (infBelow) < 1e-6f &&
                       std::fabs (shpAbove - 5.0f) < 1e-4f && std::fabs (shpBelow + 5.0f) < 1e-4f &&
                       std::fabs (shpFloor) < 1e-6f && std::fabs (shpRangedA - 3.0f) < 1e-4f &&
                       std::fabs (shpRangedB + 3.0f) < 1e-4f,
                   "static curves: Inflate lifts peaks +5 dB, Shape cuts above / lifts below by 5 dB, Floor + Range "
                   "respected");

            CompParams inf = base;
            inf.mode = CompMode::Inflate;
            inf.thresholdDb = -30.0f;
            inf.ratio = 2.0f;
            CompParams shp = inf;
            shp.mode = CompMode::Shape;
            const double infLoud = steadyGainDb (inf, -20.0f, 1000.0), infQuiet = steadyGainDb (inf, -40.0f, 1000.0);
            const double shpLoud = steadyGainDb (shp, -20.0f, 1000.0), shpQuiet = steadyGainDb (shp, -40.0f, 1000.0);
            check (std::fabs (infLoud - 5.0) < 0.7 && std::fabs (infQuiet) < 0.1 && shpLoud < -4.3 && shpQuiet > 4.3,
                   "audio: Inflate +" + std::to_string (infLoud) + " dB on loud / " + std::to_string (infQuiet) +
                       " dB on quiet; Shape " + std::to_string (shpLoud) + " / +" + std::to_string (shpQuiet) + " dB");
        }

        // SC Gain shifts the detector like a threshold move; RMS Mix ignores short clicks
        {
            CompParams g6 = base;
            g6.thresholdDb = -24.0f;
            g6.scGainDb = 6.0f;
            CompParams t30 = base;
            t30.thresholdDb = -30.0f;
            const double viaGain = steadyGainDb (g6, -12.0f, 1000.0), viaThresh = steadyGainDb (t30, -12.0f, 1000.0);

            auto clickGr = [&] (float rmsMix)
            {
                CompParams c3 = base;
                c3.thresholdDb = -30.0f;
                c3.ratio = 8.0f;
                c3.attackMs = 0.1f;
                c3.rmsMix = rmsMix;
                c3.rmsLengthMs = 300.0f;
                Compressor c;
                c.prepare (sr);
                c.setParams (c3, true);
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
                   "SC Gain +6 dB == threshold -6 dB (" + std::to_string (viaGain) + " vs " +
                       std::to_string (viaThresh) + " dB); RMS Mix 100% on 5 ms clicks " + std::to_string (rmsGr) +
                       " dB GR vs peak " + std::to_string (peakGr) + " dB");
        }

        // Delta null test: Output + Delta == dry (no makeup, 0 latency)
        {
            CompParams d = base;
            d.thresholdDb = -24.0f;
            Compressor cOut, cDelta;
            cOut.prepare (sr);
            cDelta.prepare (sr);
            cOut.setParams (d, true);
            d.listen = ListenMode::Delta;
            cDelta.setParams (d, true);
            std::vector<float> l1, r1, l2, r2;
            tone (-6.0f, 1000.0, sr / 2, l1, r1);
            l2 = l1;
            r2 = r1;
            const std::vector<float> dry = l1;
            cOut.process (l1.data(), r1.data(), l1.size());
            cDelta.process (l2.data(), r2.data(), l2.size());
            float maxErr = 0.0f, deltaPeak = 0.0f;
            for (std::size_t i = 0; i < dry.size(); ++i)
            {
                maxErr = std::max (maxErr, std::fabs (l1[i] + l2[i] - dry[i]));
                deltaPeak = std::max (deltaPeak, std::fabs (l2[i]));
            }
            check (maxErr < 1e-5f && deltaPeak > 0.1f,
                   "Delta listen nulls against output (max err " + std::to_string (maxErr) + ")");
        }

        // Sidechain listen + EQ: HPF kills 50 Hz, bell +12 dB lifts 6.5 kHz in the detector signal
        {
            auto scListenGainDb = [&] (CompParams prm, double hz)
            {
                prm.listen = ListenMode::Sidechain;
                Compressor c;
                c.prepare (sr);
                c.setParams (prm, true);
                std::vector<float> l, r;
                tone (-20.0f, hz, sr / 2, l, r);
                const std::vector<float> dry = l;
                c.process (l.data(), r.data(), l.size());
                return 20.0 * std::log10 (rmsRange (l, sr / 4, l.size()) / rmsRange (dry, sr / 4, dry.size()));
            };
            CompParams hp = base;
            hp.scHpfHz = 400.0f;
            CompParams bell = base;
            bell.scBellHz = 6500.0f;
            bell.scBellDb = 12.0f;
            CompParams lp = base;
            lp.scLpfHz = 2000.0f;
            const double hpG = scListenGainDb (hp, 50.0), bellG = scListenGainDb (bell, 6500.0),
                         lpG = scListenGainDb (lp, 12000.0);
            check (hpG < -30.0 && std::fabs (bellG - 12.0) < 0.3 && lpG < -20.0,
                   "SC listen: HPF 50 Hz " + std::to_string (hpG) + " dB, Bell +" + std::to_string (bellG) +
                       " dB, LPF 12 kHz " + std::to_string (lpG) + " dB");

            CompParams deEss = base;
            deEss.thresholdDb = -30.0f;
            const double plain = steadyGainDb (deEss, -24.0f, 6500.0);
            deEss.scBellHz = 6500.0f;
            deEss.scBellDb = 12.0f;
            const double withBell = steadyGainDb (deEss, -24.0f, 6500.0);
            check (withBell < plain - 6.0, "SC Bell turns it into a de-esser (" + std::to_string (plain) + " dB -> " +
                                               std::to_string (withBell) + " dB on 6.5 kHz)");
        }

        // Multi-band sidechain EQ: Butterworth slopes, Bell 2, Q, high shelf (response math + real audio)
        {
            auto resp = [&] (CompParams prm, double hz) { return Compressor::sidechainResponseDb (prm, hz, sr); };
            CompParams h = base;
            h.scHpfHz = 400.0f;
            CompParams h48 = h;
            h48.scHpfSlope = 2;
            CompParams b2 = base;
            b2.scBell2Hz = 1500.0f;
            b2.scBell2Db = 6.0f;
            CompParams wide = base;
            wide.scBellHz = 2000.0f;
            wide.scBellDb = 12.0f;
            wide.scBellQ = 0.7f;
            CompParams narrow = wide;
            narrow.scBellQ = 4.0f;
            CompParams sh = base;
            sh.scShelfHz = 4000.0f;
            sh.scShelfDb = 6.0f;
            const double oct12 = resp (h, 200.0), oct48 = resp (h48, 200.0);
            check (std::fabs (resp (h, 400.0) + 3.01) < 0.05 && std::fabs (resp (h48, 400.0) + 3.01) < 0.05 &&
                       oct12 < -11.0 && oct12 > -13.0 && oct48 < -46.0 && oct48 > -50.0 &&
                       std::fabs (resp (b2, 1500.0) - 6.0) < 0.01 &&
                       resp (narrow, 2828.0) < resp (wide, 2828.0) - 4.0 &&
                       std::fabs (resp (sh, 16000.0) - 6.0) < 0.3 && std::fabs (resp (sh, 200.0)) < 0.1,
                   "SC EQ math: -3 dB at cutoff for 12 & 48 dB/oct, one octave down " + std::to_string (oct12) + " / " +
                       std::to_string (oct48) + " dB, Bell 2 +6 dB, Q narrows, shelf +6 dB");

            CompParams h48l = h48;
            h48l.listen = ListenMode::Sidechain;
            Compressor c;
            c.prepare (sr);
            c.setParams (h48l, true);
            std::vector<float> l, r;
            tone (-20.0f, 100.0, sr / 2, l, r);
            const std::vector<float> dry = l;
            c.process (l.data(), r.data(), l.size());
            const double g100 = 20.0 * std::log10 (rmsRange (l, sr / 4, l.size()) / rmsRange (dry, sr / 4, dry.size()));
            check (g100 < -45.0,
                   "48 dB/oct SC HPF at 400 Hz removes " + std::to_string (-g100) + " dB of a 100 Hz tone (audio)");
        }

        // Hold keeps gain reduction in place after the signal drops
        {
            auto grAfterBurst = [&] (float holdMs)
            {
                CompParams h = base;
                h.thresholdDb = -20.0f;
                h.holdMs = holdMs;
                Compressor c;
                c.prepare (sr);
                c.setParams (h, true);
                std::vector<float> l, r;
                tone (-6.0f, 1000.0, sr / 5, l, r);
                c.process (l.data(), r.data(), l.size());
                const float peakGr = c.process (l.data(), r.data(), 96).gainReductionDb;
                std::vector<float> z ((std::size_t) sr / 25, 0.0f), z2 = z; // 40 ms silence
                c.process (z.data(), z2.data(), z.size());
                std::vector<float> t ((std::size_t) 48, 0.0f), t2 = t;
                return std::pair<float, float>{ peakGr, c.process (t.data(), t2.data(), t.size()).gainReductionDb };
            };
            const auto [peakNoHold, afterNoHold] = grAfterBurst (0.0f);
            const auto [peakHold, afterHold] = grAfterBurst (100.0f);
            check (afterHold > peakHold * 0.9f && afterNoHold < peakNoHold * 0.6f,
                   "Hold 100 ms keeps " + std::to_string (afterHold) +
                       " dB GR 40 ms after the hit (no hold: " + std::to_string (afterNoHold) + " dB)");
        }

        // Mid/Side: loud side + quiet mid, 0% link -> mid untouched in M/S, but pulled down in L/R
        {
            auto midGainDb = [&] (bool ms)
            {
                CompParams m = base;
                m.thresholdDb = -24.0f;
                m.stereoLink = 0.0f;
                m.midSide = ms;
                Compressor c;
                c.prepare (sr);
                c.setParams (m, true);
                std::vector<float> sl, sr2, ml, mr;
                tone (-6.0f, 800.0, sr, sl, sr2, -1.0f); // side
                tone (-36.0f, 300.0, sr, ml, mr);        // mid
                std::vector<float> l (sl.size()), r (sl.size()), dryMid (sl.size()), outMid (sl.size());
                for (std::size_t i = 0; i < l.size(); ++i)
                {
                    l[i] = sl[i] + ml[i];
                    r[i] = sr2[i] + mr[i];
                    dryMid[i] = ml[i];
                }
                c.process (l.data(), r.data(), l.size());
                for (std::size_t i = 0; i < l.size(); ++i)
                    outMid[i] = 0.5f * (l[i] + r[i]);
                return 20.0 * std::log10 (rmsRange (outMid, sr / 2, l.size()) / rmsRange (dryMid, sr / 2, l.size()));
            };
            const double msMid = midGainDb (true), lrMid = midGainDb (false);
            check (std::fabs (msMid) < 0.2 && lrMid < -6.0, "M/S detection leaves quiet mid untouched (" +
                                                                std::to_string (msMid) + " dB) vs L/R (" +
                                                                std::to_string (lrMid) + " dB)");
        }

        // Mid-Only & Side-Only isolation (even with 100% Stereo Link!)
        {
            auto measureMidAndSide = [&] (StereoMode sm)
            {
                CompParams m = base;
                m.thresholdDb = -26.0f;
                m.ratio = 6.0f;
                m.stereoLink = 1.0f;
                m.stereoMode = sm;
                Compressor c;
                c.prepare (sr);
                c.setParams (m, true);
                std::vector<float> sl, sr2, ml, mr;
                tone (-8.0f, 900.0, sr, sl, sr2, -1.0f); // loud side
                tone (-8.0f, 320.0, sr, ml, mr, 1.0f);   // loud mid
                std::vector<float> l (sl.size()), r (sl.size()), outMid (sl.size()), outSide (sl.size());
                for (std::size_t i = 0; i < l.size(); ++i)
                {
                    l[i] = sl[i] + ml[i];
                    r[i] = sr2[i] + mr[i];
                }
                c.process (l.data(), r.data(), l.size());
                for (std::size_t i = 0; i < l.size(); ++i)
                {
                    outMid[i] = 0.5f * (l[i] + r[i]);
                    outSide[i] = 0.5f * (l[i] - r[i]);
                }
                return std::pair<double, double>{
                    20.0 * std::log10 (rmsRange (outMid, sr / 2, l.size()) / rmsRange (ml, sr / 2, l.size())),
                    20.0 * std::log10 (rmsRange (outSide, sr / 2, l.size()) / rmsRange (sl, sr / 2, l.size()))
                };
            };
            const auto [midG_midOnly, sideG_midOnly] = measureMidAndSide (StereoMode::MidOnly);
            const auto [midG_sideOnly, sideG_sideOnly] = measureMidAndSide (StereoMode::SideOnly);
            check (midG_midOnly < -10.0 && std::fabs (sideG_midOnly) < 0.02 && sideG_sideOnly < -10.0 &&
                       std::fabs (midG_sideOnly) < 0.02,
                   "Mid-Only compresses Mid (" + std::to_string (midG_midOnly) + " dB, Side " +
                       std::to_string (sideG_midOnly) + " dB); Side-Only compresses Side (" +
                       std::to_string (sideG_sideOnly) + " dB, Mid " + std::to_string (midG_sideOnly) + " dB)");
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
                const double gainErrDb =
                    std::fabs (20.0 * std::log10 (rmsRange (y, 500, 3800) / rmsRange (x, 500, 3800)));
                check (lat == 0 && gainErrDb < 0.02,
                       std::to_string (1 << order) + "x Minimum-Phase oversampler: 0-sample latency, 1 kHz gain err " +
                           std::to_string (gainErrDb) + " dB");
            }
        }

        // Program-Dependent Auto-Release: brief transient burst recovers much faster than sustained note
        {
            auto grAfterSilence = [&] (int hitSamples)
            {
                CompParams ar = base;
                ar.thresholdDb = -24.0f;
                ar.ratio = 6.0f;
                ar.attackMs = 0.5f;
                ar.releaseMs = 120.0f;
                ar.autoRelease = true;
                Compressor c;
                c.prepare (sr);
                c.setParams (ar, true);
                std::vector<float> l, r;
                tone (-4.0f, 500.0, hitSamples, l, r);
                c.process (l.data(), r.data(), l.size());
                std::vector<float> z ((std::size_t) (sr / 16), 0.0f), z2 = z; // ~62 ms release check
                c.process (z.data(), z2.data(), z.size());
                std::vector<float> probe (32, 0.0f), probe2 = probe;
                return c.process (probe.data(), probe2.data(), probe.size()).gainReductionDb;
            };
            const float grShortHit = grAfterSilence (sr / 200); // 5 ms transient spike
            const float grSustained = grAfterSilence (sr / 2);  // 500 ms sustained note
            check (grSustained > grShortHit * 2.2f,
                   "Auto-Release recovers fast after 5 ms transient (" + std::to_string (grShortHit) +
                       " dB left) vs slow after 500 ms sustain (" + std::to_string (grSustained) + " dB left)");
        }

        // True Feedback topology: hits calibrated steady-state target GR cleanly without oscillation
        {
            CompParams fb = base;
            fb.thresholdDb = -22.0f;
            fb.ratio = 4.0f;
            fb.attackMs = 2.0f;
            fb.releaseMs = 120.0f;
            fb.feedback = true;
            fb.style = CompStyle::Vca;
            const double fbGain = steadyGainDb (fb, -10.0f, 1000.0);
            check (std::fabs (fbGain + 9.0) < 0.75,
                   "True Feedback topology hits calibrated 4:1 steady-state GR (" + std::to_string (fbGain) + " dB)");
        }

        // 4-Band Complementary Spectral Taming -> 16-Band Complementary Spectral Taming: tames harsh 3.5 kHz resonance while preserving 250 Hz body
        {
            CompParams sp = base;
            sp.thresholdDb = -20.0f;
            sp.ratio = 4.0f;
            sp.attackMs = 1.0f;
            sp.releaseMs = 80.0f;
            sp.scLpfHz = 1000.0f;
            sp.scLpfSlope = 2; // prevent broadband detector from reacting to 3.5 kHz
            Compressor cOff, cOn;
            cOff.prepare (sr);
            cOn.prepare (sr);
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
            const double rmsOn = rmsRange (l1, sr / 2, (std::size_t) sr);
            const double tameDb = 20.0 * std::log10 (rmsOn / rmsOff);
            check (tameDb < -4.5, "16-band Spectral mode tames poking 3.5 kHz harshness by " + std::to_string (tameDb) +
                                      " dB (0 samples latency)");
        }

        // Flagship DSP: widened ranges (-58 dB, inf:1, 0.02 ms, 2000 ms, 48 dB knee), negative lookahead,
        // adjustable clip ceiling, Mastering & Punch topologies, 16-band spectral ducking, 4x True Peak, output LUFS, 5.1 surround
        {
            // Brickwall inf:1 ratio (100:1) at -58 dB threshold
            CompParams bw = base;
            bw.thresholdDb = -58.0f;
            bw.ratio = 100.0f;
            bw.kneeDb = 0.0f;
            bw.attackMs = 0.02f;
            const double bwOut = steadyGainDb (bw, -40.0f, 1000.0) - 40.0;
            check (std::fabs (bwOut - (-58.0)) < 0.75,
                   "Widened -58 dB threshold & inf:1 ratio clamps -40 dBFS tone to " + std::to_string (bwOut) +
                       " dBFS");

            // Negative lookahead (-5 ms): 0 PDC latency and lets transient peak through hotter than 0 ms lookahead
            auto stepBurstPeak = [&] (float lookMs)
            {
                Compressor c;
                c.prepare (sr);
                CompParams cp = base;
                cp.thresholdDb = -24.0f;
                cp.ratio = 8.0f;
                cp.attackMs = 1.0f;
                cp.lookaheadMs = lookMs;
                c.setParams (cp, true);
                const int pre = sr / 20, hit = sr / 40;
                std::vector<float> l ((std::size_t) (pre + hit), 0.0f), r ((std::size_t) (pre + hit), 0.0f);
                for (int i = pre; i < pre + hit; ++i)
                    l[(std::size_t) i] = r[(std::size_t) i] =
                        0.8f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);
                c.process (l.data(), r.data(), l.size());
                float pk = 0.0f;
                for (float v : l)
                    pk = std::max (pk, std::fabs (v));
                return std::pair<float, int>{ 20.0f * std::log10 (pk), c.latencySamples() };
            };
            const auto [pk0, lat0] = stepBurstPeak (0.0f);
            const auto [pkNeg, latNeg] = stepBurstPeak (-5.0f);
            check (latNeg == 0 && pkNeg > pk0 + 0.5f,
                   "Negative lookahead (-5 ms) reports 0 PDC latency & lets transient crack (" +
                       std::to_string (pkNeg) + " dBFS vs " + std::to_string (pk0) + " dBFS)");

            // Adjustable soft-clipper ceiling (-6.0 dBFS)
            check (std::fabs (Compressor::softClipSample (0.25f, -6.0f) - 0.25f) < 1.0e-5f &&
                       20.0f * std::log10 (Compressor::softClipSample (2.0f, -6.0f)) <= -6.0f,
                   "Adjustable Soft Clip ceiling (-6.0 dBFS) stays linear at -12 dBFS and bounds +6 dBFS input");

            // Mastering topology: 0 harmonic distortion + dual peak/RMS release recovers faster after short transient than sustain
            {
                auto mastAfter = [&] (int hitSamples)
                {
                    CompParams mp = base;
                    mp.style = CompStyle::Mastering;
                    mp.thresholdDb = -24.0f;
                    mp.ratio = 4.0f;
                    mp.attackMs = 0.5f;
                    mp.releaseMs = 120.0f;
                    Compressor c;
                    c.prepare (sr);
                    c.setParams (mp, true);
                    std::vector<float> l, r;
                    tone (-4.0f, 500.0, hitSamples, l, r);
                    c.process (l.data(), r.data(), l.size());
                    std::vector<float> z ((std::size_t) (sr / 16), 0.0f), z2 = z;
                    c.process (z.data(), z2.data(), z.size());
                    std::vector<float> pr (32, 0.0f), pr2 = pr;
                    return c.process (pr.data(), pr2.data(), pr.size()).gainReductionDb;
                };
                const float gShort = mastAfter (sr / 200), gLong = mastAfter (sr / 2);
                check (gLong > gShort * 1.8f, "Mastering topology crest release: short hit " + std::to_string (gShort) +
                                                  " dB vs sustain " + std::to_string (gLong) + " dB");
            }

            // Punch topology: S-curve onset lets initial 1.5 ms transient punch hotter than Clean
            {
                auto peak1ms = [&] (CompStyle st)
                {
                    Compressor c;
                    c.prepare (sr);
                    CompParams cp = base;
                    cp.style = st;
                    cp.thresholdDb = -24.0f;
                    cp.ratio = 10.0f;
                    cp.attackMs = 0.5f;
                    c.setParams (cp, true);
                    const int len = sr / 600; // ~1.6 ms burst
                    std::vector<float> l ((std::size_t) len, 0.7f), r ((std::size_t) len, 0.7f);
                    c.process (l.data(), r.data(), l.size());
                    return 20.0 * std::log10 (rmsRange (l, 0, l.size()));
                };
                const double cleanPk = peak1ms (CompStyle::Clean), punchPk = peak1ms (CompStyle::Punch);
                check (punchPk > cleanPk + 0.4, "Punch S-curve attack lets initial transient punch hotter (" +
                                                    std::to_string (punchPk) + " dBFS vs Clean " +
                                                    std::to_string (cleanPk) + " dBFS)");
            }

            // 16-band External-Sidechain Spectral Ducking: 2 kHz sidechain ducks 2 kHz on main while sparing 150 Hz
            {
                CompParams sd = base;
                sd.extSidechain = true;
                sd.spectral = 1.0f;
                sd.thresholdDb = -26.0f;
                sd.ratio = 8.0f;
                sd.attackMs = 1.0f;
                sd.releaseMs = 80.0f;
                sd.scHpfHz = 20.0f;
                Compressor c;
                c.prepare (sr);
                c.setParams (sd, true);
                std::vector<float> lowL, lowR, hiL, hiR, scL, scR;
                tone (-12.0f, 150.0, sr, lowL, lowR);
                tone (-12.0f, 2000.0, sr, hiL, hiR);
                tone (-10.0f, 2000.0, sr, scL, scR);
                std::vector<float> mixL (sr), mixR (sr);
                for (int i = 0; i < sr; ++i)
                {
                    mixL[(std::size_t) i] = lowL[(std::size_t) i] + hiL[(std::size_t) i];
                    mixR[(std::size_t) i] = lowR[(std::size_t) i] + hiR[(std::size_t) i];
                }
                c.process (mixL.data(), mixR.data(), (std::size_t) sr, scL.data(), scR.data());
                // Goertzel-style correlation to measure 150 Hz and 2000 Hz output amplitudes separately
                auto binDb = [&] (double hz)
                {
                    double re = 0.0, im = 0.0;
                    const int start = sr / 2, len = sr / 2;
                    for (int i = 0; i < len; ++i)
                    {
                        const double ph = 2.0 * std::numbers::pi * hz * (start + i) / sr;
                        re += mixL[(std::size_t) (start + i)] * std::cos (ph);
                        im += mixL[(std::size_t) (start + i)] * std::sin (ph);
                    }
                    const double amp = 2.0 * std::hypot (re, im) / len;
                    return 20.0 * std::log10 (std::max (amp, 1.0e-7));
                };
                const double out150 = binDb (150.0), out2k = binDb (2000.0);
                check (out2k < -18.5 && std::fabs (out150 - (-12.0)) < 1.2,
                       "16-band Spectral Ducking carves 2 kHz (" + std::to_string (out2k) +
                           " dBFS) while preserving 150 Hz (" + std::to_string (out150) + " dBFS)");
            }

            // 4x True Peak (dBTP) & real measured BS.1770 Output LUFS
            {
                Compressor c;
                c.prepare (sr);
                CompParams tpP = base;
                tpP.bypass = true;
                tpP.softClip = false;
                c.setParams (tpP, true);
                std::vector<float> l (sr, 0.0f), r (sr, 0.0f);
                // fs/4 Nyquist-adjacent sequence [0.8, 0.8, -0.8, -0.8] produces inter-sample peaks ~+3 dB higher
                for (int i = 0; i < 4096; ++i)
                    l[(std::size_t) i] = r[(std::size_t) i] = ((i & 2) ? -0.8f : 0.8f);
                const auto bmTp = c.process (l.data(), r.data(), 4096);
                check (bmTp.outputTruePeakDb > bmTp.outputPeakDb + 1.5f,
                       "4x BS.1770 True Peak detects inter-sample overshoot (" +
                           std::to_string (bmTp.outputTruePeakDb) + " dBTP vs " + std::to_string (bmTp.outputPeakDb) +
                           " dBFS)");

                c.reset();
                tone (-18.0f, 1000.0, sr * 2, l, r);
                const auto bmLufs = c.process (l.data(), r.data(), (std::size_t) (sr * 2));
                check (std::fabs (bmLufs.outputLufs - (-18.0f)) < 1.0f,
                       "Real BS.1770 Output LUFS measures -18 dBFS 1 kHz stereo sine at " +
                           std::to_string (bmLufs.outputLufs) + " LUFS");
            }

            // 5.1 Surround bus processing (6 channels): 100% link vs 0% unlinked
            {
                auto run51 = [&] (float link)
                {
                    Compressor c;
                    c.prepare (sr, 6);
                    CompParams cp = base;
                    cp.thresholdDb = -20.0f;
                    cp.ratio = 6.0f;
                    cp.attackMs = 1.0f;
                    cp.stereoLink = link;
                    cp.style = CompStyle::Clean;
                    c.setParams (cp, true);
                    const int len = sr / 2;
                    std::vector<std::vector<float>> bufs (6, std::vector<float> ((std::size_t) len, 0.0f));
                    const float aLoud = std::pow (10.0f, -6.0f / 20.0f), aQuiet = std::pow (10.0f, -34.0f / 20.0f);
                    for (int i = 0; i < len; ++i)
                    {
                        const float s = (float) std::sin (2.0 * std::numbers::pi * 800.0 * i / sr);
                        bufs[0][(std::size_t) i] = aLoud * s;
                        for (int ch = 1; ch < 6; ++ch)
                            bufs[(std::size_t) ch][(std::size_t) i] = aQuiet * s;
                    }
                    float* ptrs[6]{ bufs[0].data(), bufs[1].data(), bufs[2].data(),
                                    bufs[3].data(), bufs[4].data(), bufs[5].data() };
                    c.processMulti (ptrs, 6, (std::size_t) len);
                    return 20.0 *
                           std::log10 (rmsRange (bufs[5], sr / 4, (std::size_t) len) / (aQuiet / std::numbers::sqrt2));
                };
                const double surLinked = run51 (1.0f), surDual = run51 (0.0f);
                check (surLinked < -9.0 && std::fabs (surDual) < 0.15,
                       "5.1 surround processMulti: linked ducks LS/RS (" + std::to_string (surLinked) +
                           " dB), unlinked spares quiet ch (" + std::to_string (surDual) + " dB)");
            }

            // AiGoal variations
            {
                FeatureAnalyzer fa;
                fa.prepare (sr);
                std::vector<float> l, r;
                tone (-14.0f, 300.0, sr * 2, l, r);
                fa.pushSamples (l.data(), r.data(), l.size());
                const auto feat = fa.computeLearnFeatures();
                const auto pTrans =
                    AiEngine::predictSmartLearn (feat, SourceProfile::Bus, 1.0f, true, false, AiGoal::Transparent);
                const auto pPunch =
                    AiEngine::predictSmartLearn (feat, SourceProfile::Drums, 1.0f, true, false, AiGoal::Punchy);
                const auto pWarm =
                    AiEngine::predictSmartLearn (feat, SourceProfile::Vocal, 1.0f, true, false, AiGoal::Warm);
                check (pTrans.params.style == CompStyle::Mastering && pPunch.params.style == CompStyle::Punch &&
                           pPunch.params.lookaheadMs == 0.0f && pWarm.params.feedback,
                       "AiGoal selects Mastering (Transparent), Punch w/ 0 ms lookahead (Punchy), and feedback (Warm)");
            }
        }
    }
}

JUSTCOMP_NOINLINE void testAuditFixes()
{
    std::printf (
        "7. Audit fixes: MIDI/SC EQ, ducking key EQ, surround parity, residual ADAA, Drive, spectral controls,\n"
        "   true-peak ceiling, Vari-Mu, Peak/RMS release & crest, AI styles\n");
    {
        auto sine = [&] (float db, double hz, int n, double phase = 0.0)
        {
            std::vector<float> v ((std::size_t) n);
            const float a = std::pow (10.0f, db / 20.0f);
            for (int i = 0; i < n; ++i)
                v[(std::size_t) i] = a * (float) std::sin (2.0 * std::numbers::pi * hz * i / sr + phase);
            return v;
        };
        // Goertzel magnitude (dB re full-scale sine) of x[a..b) at hz
        auto toneDb = [&] (const std::vector<float>& x, std::size_t a, std::size_t b, double hz)
        {
            const double w = 2.0 * std::numbers::pi * hz / sr, cw = 2.0 * std::cos (w);
            double s1 = 0.0, s2 = 0.0;
            for (std::size_t i = a; i < b; ++i)
            {
                const double s0 = x[i] + cw * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const double mag = std::sqrt (s1 * s1 + s2 * s2 - cw * s1 * s2) * 2.0 / (double) (b - a);
            return 20.0 * std::log10 (mag + 1.0e-12);
        };
        CompParams plain;
        plain.autoLufsMatch = false;
        plain.style = CompStyle::Clean;
        plain.scHpfHz = 20.0f;
        plain.kneeDb = 0.0f;

        // 1. A held MIDI note keeps the compressor clamped even with an 120 Hz 48 dB/oct SC HPF (the trigger skips the EQ).
        {
            Compressor c;
            c.prepare (sr);
            CompParams cp = plain;
            cp.midiSidechain = true;
            cp.scHpfHz = 120.0f;
            cp.scHpfSlope = 2;
            cp.thresholdDb = -18.0f;
            cp.ratio = 8.0f;
            cp.attackMs = 1.0f;
            cp.releaseMs = 40.0f;
            c.setParams (cp, true);
            const int n = sr / 2;
            auto l = sine (-12.0f, 500.0, n), r = l;
            std::vector<float> trig ((std::size_t) n, 0.0f);
            std::fill (trig.begin() + sr / 20, trig.begin() + 9 * sr / 20, 1.0f); // note held 50..450 ms
            float grLate = 0.0f;
            for (int pos = 0; pos < n; pos += 480)
            {
                const auto bm = c.process (l.data() + pos, r.data() + pos, 480, trig.data() + pos, trig.data() + pos);
                if (pos >= 4 * sr / 10 && pos < 9 * sr / 20) grLate = std::max (grLate, bm.gainReductionDb);
            }
            check (grLate > 12.0f, "Held MIDI note still ducks after 350 ms with a 120 Hz SC HPF (" +
                                       std::to_string (grLate) + " dB GR)");
        }

        // 2. External spectral ducking listens through the sidechain EQ: an SC LPF at 1 kHz stops a 4 kHz key from carving.
        {
            auto duckDb = [&] (float lpfHz)
            {
                Compressor c;
                c.prepare (sr);
                CompParams cp = plain;
                cp.extSidechain = true;
                cp.spectral = 1.0f;
                cp.thresholdDb = -30.0f;
                cp.ratio = 6.0f;
                cp.attackMs = 2.0f;
                cp.releaseMs = 80.0f;
                cp.scLpfHz = lpfHz;
                cp.scLpfSlope = 2;
                c.setParams (cp, true);
                auto l = sine (-18.0f, 4000.0, sr), r = l;
                const auto key = sine (-6.0f, 4000.0, sr);
                c.process (l.data(), r.data(), l.size(), key.data(), key.data());
                return toneDb (l, sr / 2, (std::size_t) sr, 4000.0) + 18.0;
            };
            const double open = duckDb (20000.0f), filtered = duckDb (1000.0f);
            check (open < -6.0 && filtered > open + 6.0,
                   "Spectral ducking follows the SC EQ: 4 kHz key carves " + std::to_string (open) +
                       " dB, behind a 1 kHz SC LPF only " + std::to_string (filtered) + " dB");
        }

        // 3. Surround: LFE excluded from the linked detector; oversampling, spectral and auto-LUFS now run in 5.1 too.
        {
            const int n = sr;
            auto run51 = [&] (CompParams cp, int lfe, std::vector<std::vector<float>>& ch)
            {
                Compressor c;
                c.prepare (sr, 6);
                c.setParams (cp, true);
                float* ptrs[6];
                for (int k = 0; k < 6; ++k)
                    ptrs[k] = ch[(std::size_t) k].data();
                justcomp::BlockMeters bm{};
                for (int pos = 0; pos < n; pos += 512)
                {
                    float* p2[6];
                    for (int k = 0; k < 6; ++k)
                        p2[k] = ptrs[k] + pos;
                    bm = c.processMulti (p2, 6, (std::size_t) std::min (512, n - pos), nullptr, 0, lfe);
                }
                return std::pair<int, justcomp::BlockMeters>{ c.latencySamples(), bm };
            };
            auto make = [&]
            {
                std::vector<std::vector<float>> ch (6, std::vector<float> ((std::size_t) n, 0.0f));
                ch[2] = sine (-24.0f, 1000.0, n); // quiet centre dialogue
                ch[3] = sine (-3.0f, 50.0, n);    // loud LFE
                return ch;
            };
            CompParams cp = plain;
            cp.thresholdDb = -20.0f;
            cp.ratio = 6.0f;
            cp.stereoLink = 1.0f;
            auto withLfe = make(), noLfe = make();
            run51 (cp, 3, withLfe);
            run51 (cp, -1, noLfe);
            const double cWith = toneDb (withLfe[2], n / 2, (std::size_t) n, 1000.0) + 24.0;
            const double cNo = toneDb (noLfe[2], n / 2, (std::size_t) n, 1000.0) + 24.0;
            check (std::fabs (cWith) < 0.2 && cNo < -6.0, "5.1: LFE no longer ducks the centre (" +
                                                              std::to_string (cWith) + " dB vs " +
                                                              std::to_string (cNo) + " dB when linked)");

            // Check both dry/wet alignment and reported latency on the 5.1 path at every FIR rate.
            for (int order : { 1, 2, 3, 4 })
            {
                CompParams os = plain;
                os.thresholdDb = 0.0f;
                os.oversamplingOrder = order;
                os.mix = 0.5f;
                std::vector<std::vector<float>> imp (6, std::vector<float> ((std::size_t) n, 0.0f));
                imp[0][1000] = 0.5f;
                const auto lat = run51 (os, 3, imp).first;
                int peakAt = 0;
                for (int i = 0; i < n; ++i)
                    if (std::fabs (imp[0][(std::size_t) i]) > std::fabs (imp[0][(std::size_t) peakAt])) peakAt = i;
                check (lat == StereoOversampler::latencySamples (order) && peakAt == 1000 + lat,
                       "5.1 " + std::to_string (1 << order) + "x Mix 50%: impulse arrives at the reported " +
                           std::to_string (lat) + "-sample latency");
            }

            // Auto-LUFS keeps 5.1 loudness matched while compressing; spectral tames a poking band.
            CompParams lu = plain;
            lu.thresholdDb = -30.0f;
            lu.ratio = 4.0f;
            lu.autoLufsMatch = true;
            auto loud = make();
            for (int k : { 0, 1 })
                loud[(std::size_t) k] = sine (-12.0f, 700.0, n);
            const auto [latLu, bmLu] = run51 (lu, 3, loud);
            check (bmLu.autoLufsTrimDb > 3.0f,
                   "5.1 closed-loop auto-LUFS makes up " + std::to_string (bmLu.autoLufsTrimDb) + " dB");
        }

        // 4. Residual ADAA: at 1x with Mix 50% the clipper and saturators stay bit-transparent (no half-sample comb)
        //    below the knee, and still cut aliasing when clipping hard.
        {
            auto run15k = [&] (CompStyle style)
            {
                Compressor c;
                c.prepare (sr);
                CompParams cp = plain;
                cp.style = style;
                cp.thresholdDb = 0.0f;
                cp.softClip = true;
                cp.mix = 0.5f;
                c.setParams (cp, true);
                auto l = sine (-6.0f, 15000.0, sr / 4), r = l;
                c.process (l.data(), r.data(), l.size());
                return l;
            };
            const auto ref = sine (-6.0f, 15000.0, sr / 4);
            const auto clean = run15k (CompStyle::Clean);
            float maxErr = 0.0f;
            for (std::size_t i = 0; i < clean.size(); ++i)
                maxErr = std::max (maxErr, std::fabs (clean[i] - ref[i]));
            // A half-sample comb at 50% Mix would dip 15 kHz by ~1.1 dB; FET's always-on tube/iron colour must not.
            const double fetDb = toneDb (run15k (CompStyle::Fet), ref.size() / 2, ref.size(), 15000.0) + 6.0;
            check (maxErr < 1.0e-6f && std::fabs (fetDb) < 0.05,
                   "Mix 50% at 1x: clipper passes 15 kHz below the knee bit-exact (max error " +
                       std::to_string (maxErr) + "), FET colour keeps it at " + std::to_string (fetDb) +
                       " dB (no half-sample comb)");

            auto aliasDb = [&] (bool adaa)
            {
                // 7 kHz at +6 dB into the clipper: the 7th harmonic (49 kHz) folds to 1 kHz at 48 kHz.
                Compressor cc;
                cc.prepare (sr);
                CompParams p2 = plain;
                p2.thresholdDb = 0.0f;
                p2.softClip = true;
                p2.mix = adaa ? 0.5f : 1.0f;
                cc.setParams (p2, true);
                auto x = sine (6.0f, 7000.0, sr / 2), y = x;
                const auto dry = x;
                if (adaa)
                    cc.process (x.data(), y.data(), x.size());
                else // plain sample-by-sample clipper, half dry, as the old path did at Mix < 100%
                    for (std::size_t i = 0; i < x.size(); ++i)
                        x[i] = 0.5f * dry[i] + 0.5f * Compressor::softClipSample (dry[i]);
                return toneDb (x, x.size() / 2, x.size(), 1000.0);
            };
            const double withAdaa = aliasDb (true), without = aliasDb (false);
            check (withAdaa < without - 6.0, "Mix 50% ADAA lowers the 1 kHz alias of a clipped 7 kHz tone from " +
                                                 std::to_string (without) + " to " + std::to_string (withAdaa) + " dB");
        }

        // 5. Drive: off = bit exact, quiet audio stays at unity, loud audio gets the flavor's harmonics.
        {
            auto driveRun = [&] (float driveDb, Character ch, float levelDb, double hz, std::vector<float>& out)
            {
                Compressor c;
                c.prepare (sr);
                CompParams cp = plain;
                cp.thresholdDb = 0.0f;
                cp.driveDb = driveDb;
                cp.character = ch;
                c.setParams (cp, true);
                out = sine (levelDb, hz, sr / 2);
                auto r = out;
                c.process (out.data(), r.data(), out.size());
            };
            std::vector<float> o;
            driveRun (0.0f, Character::Tube, -6.0f, 1000.0, o);
            const auto ref = sine (-6.0f, 1000.0, sr / 2);
            float err = 0.0f;
            for (std::size_t i = 0; i < o.size(); ++i)
                err = std::max (err, std::fabs (o[i] - ref[i]));
            driveRun (18.0f, Character::Tube, -40.0f, 1000.0, o);
            const double quiet = toneDb (o, o.size() / 2, o.size(), 1000.0) + 40.0;
            driveRun (18.0f, Character::Tube, -3.0f, 1000.0, o);
            const double tubeH2 =
                toneDb (o, o.size() / 2, o.size(), 2000.0) - toneDb (o, o.size() / 2, o.size(), 1000.0);
            driveRun (18.0f, Character::Tape, -3.0f, 1000.0, o);
            const double tapeH2 =
                toneDb (o, o.size() / 2, o.size(), 2000.0) - toneDb (o, o.size() / 2, o.size(), 1000.0);
            const double tapeH3 =
                toneDb (o, o.size() / 2, o.size(), 3000.0) - toneDb (o, o.size() / 2, o.size(), 1000.0);
            driveRun (18.0f, Character::Transformer, -3.0f, 5000.0, o);
            const double xfHigh =
                toneDb (o, o.size() / 2, o.size(), 15000.0) - toneDb (o, o.size() / 2, o.size(), 5000.0);
            driveRun (18.0f, Character::Transformer, -3.0f, 60.0, o);
            const double xfLow = toneDb (o, o.size() / 2, o.size(), 180.0) - toneDb (o, o.size() / 2, o.size(), 60.0);
            check (err == 0.0f && std::fabs (quiet) < 0.1 && tubeH2 > -40.0 && tapeH3 > tapeH2 + 20.0 &&
                       xfLow > xfHigh + 20.0,
                   "Drive: off is bit-exact, -40 dBFS stays at " + std::to_string (quiet) + " dB, Tube H2 " +
                       std::to_string (tubeH2) + " dB, Tape H3 " + std::to_string (tapeH3) + " dB (H2 " +
                       std::to_string (tapeH2) + "), Transformer lows " + std::to_string (xfLow) + " dB vs highs " +
                       std::to_string (xfHigh) + " dB");
        }

        // 6. Spectral Low/High range and tilt; live band cuts are reported for the display.
        {
            auto tame = [&] (float lo, float hi, float tilt, std::array<float, 16>* cuts)
            {
                Compressor c;
                c.prepare (sr);
                CompParams cp = plain;
                cp.thresholdDb = -20.0f;
                cp.ratio = 4.0f;
                cp.attackMs = 1.0f;
                cp.releaseMs = 80.0f;
                cp.scLpfHz = 1000.0f;
                cp.scLpfSlope = 2;
                cp.spectral = 1.0f;
                cp.specLowHz = lo;
                cp.specHighHz = hi;
                cp.specTiltDb = tilt;
                c.setParams (cp, true);
                auto l = sine (-24.0f, 250.0, sr), h = sine (-6.0f, 3500.0, sr);
                for (std::size_t i = 0; i < l.size(); ++i)
                    l[i] += h[i];
                auto r = l;
                c.process (l.data(), r.data(), l.size());
                if (cuts != nullptr) *cuts = c.spectralCutsDb();
                return toneDb (l, l.size() / 2, l.size(), 3500.0) + 6.0;
            };
            std::array<float, 16> cuts{};
            const double full = tame (20.0f, 20000.0f, 0.0f, &cuts);
            const double capped = tame (20.0f, 1500.0f, 0.0f, nullptr);
            const double tiltUp = tame (20.0f, 20000.0f, 3.0f, nullptr),
                         tiltDown = tame (20.0f, 20000.0f, -3.0f, nullptr);
            const float maxCut = *std::max_element (cuts.begin(), cuts.end());
            const auto band = std::distance (cuts.begin(), std::max_element (cuts.begin(), cuts.end()));
            check (full < -4.0 && capped > -0.5 && tiltUp < tiltDown - 1.0 && maxCut > 3.0f &&
                       Compressor::spectralBandCentres()[(std::size_t) band] > 2500.0,
                   "Spectral: 3.5 kHz cut " + std::to_string (full) + " dB, High = 1.5 kHz leaves it (" +
                       std::to_string (capped) + " dB), tilt +3/-3 gives " + std::to_string (tiltUp) + " / " +
                       std::to_string (tiltDown) + " dB, band display peaks at " +
                       std::to_string ((int) Compressor::spectralBandCentres()[(std::size_t) band]) + " Hz");
        }

        // 7. True-peak ceiling: inter-sample peaks held at the ceiling (measured by an independent 16x oversampler).
        {
            auto truePeakAfter = [&] (bool tpOn, int& latency, bool noise = false)
            {
                Compressor c;
                c.prepare (sr);
                CompParams cp = plain;
                cp.thresholdDb = 0.0f;
                cp.softClip = true;
                cp.clipCeilingDb = -1.0f;
                cp.truePeakCeiling = tpOn;
                c.setParams (cp, true);
                latency = c.latencySamples();
                // 12 kHz at 45 degrees: samples sit at 0.707 of the waveform's real peak (+3 dB inter-sample overs).
                auto l = sine (1.0f, 12000.0, sr / 2, std::numbers::pi / 4.0), r = l;
                if (noise) // hot bursts with sudden level jumps, band-limited to 18 kHz like real programme
                {
                    Rng rng;
                    const double w = 2.0 * std::numbers::pi * 18000.0 / sr, cw = std::cos (w),
                                 al = std::sin (w) / std::numbers::sqrt2;
                    const double b0 = (1.0 - cw) / 2.0 / (1.0 + al), b1 = 2.0 * b0, a1 = -2.0 * cw / (1.0 + al),
                                 a2 = (1.0 - al) / (1.0 + al);
                    double z[3][2]{};
                    for (std::size_t i = 0; i < l.size(); ++i)
                    {
                        double v = rng.nextSigned() * ((i / 1200) % 3 == 0 ? 2.5 : 0.5);
                        for (auto& st : z)
                        {
                            const double y = b0 * v + st[0];
                            st[0] = b1 * v - a1 * y + st[1];
                            st[1] = b0 * v - a2 * y;
                            v = y;
                        }
                        l[i] = (float) v;
                    }
                    r = l;
                }
                c.process (l.data(), r.data(), l.size());
                StereoOversampler os;
                float pk = 0.0f;
                for (std::size_t i = 0; i < l.size(); ++i)
                {
                    float u[StereoOversampler::kMaxFactor];
                    os.upsample (0, 4, l[i], u);
                    if (i > l.size() / 4)
                        for (float v : u)
                            pk = std::max (pk, std::fabs (v));
                }
                return 20.0f * std::log10 (pk);
            };
            int latOff = 0, latOn = 0, latNoise = 0;
            const float tpOff = truePeakAfter (false, latOff), tpOn = truePeakAfter (true, latOn);
            const float tpNoise = truePeakAfter (true, latNoise, true);
            check (tpNoise < -0.9f, "True-peak ceiling on hot 18 kHz band-limited noise bursts: " +
                                        std::to_string (tpNoise) + " dBTP (ceiling -1 dB)");
            check (tpOff > 0.0f && tpOn < -0.5f && latOn == latOff + Compressor::kTpLimiterLatency,
                   "True-peak ceiling -1 dB: sample clipper alone lets " + std::to_string (tpOff) +
                       " dBTP through, TP ceiling holds " + std::to_string (tpOn) + " dBTP (+" +
                       std::to_string (latOn - latOff) + " samples latency)");
        }

        // 8. Vari-Mu: the ratio rises with level.
        {
            auto gr = [] (float over)
            { return Compressor::computeGainReductionDb (over, 0.0f, 4.0f, 6.0f, CompStyle::VariMu); };
            const float lowSlope = (gr (8.0f) - gr (4.0f)) / 4.0f, highSlope = (gr (30.0f) - gr (24.0f)) / 6.0f;
            const float cleanAt6 = Compressor::computeGainReductionDb (6.0f, 0.0f, 4.0f, 6.0f, CompStyle::Clean);
            check (highSlope > lowSlope * 1.15f && gr (6.0f) < 0.8f * cleanAt6 &&
                       gr (30.0f) <
                           Compressor::computeGainReductionDb (30.0f, 0.0f, 4.0f, 6.0f, CompStyle::Clean) + 0.01f,
                   "Vari-Mu slope rises from " + std::to_string (lowSlope) + " to " + std::to_string (highSlope) +
                       " dB/dB with level");
        }

        // 9. Mastering Peak / RMS release: a short Peak release recovers faster after a transient burst.
        {
            auto grAfterBurst = [&] (float peakRel, float rmsRel)
            {
                Compressor c;
                c.prepare (sr);
                CompParams cp = plain;
                cp.style = CompStyle::Mastering;
                cp.thresholdDb = -30.0f;
                cp.ratio = 4.0f;
                cp.attackMs = 0.5f;
                cp.releaseMs = 200.0f;
                cp.peakReleaseMs = peakRel;
                cp.rmsReleaseMs = rmsRel;
                c.setParams (cp, true);
                std::vector<float> l ((std::size_t) sr, 0.001f), r;
                Rng rng;
                for (int i = 0; i < sr / 10; ++i)
                    l[(std::size_t) i] = 0.9f * (float) rng.nextSigned() * (i % 2400 < 120 ? 1.0f : 0.05f);
                r = l;
                float g = 0.0f;
                for (int pos = 0; pos < sr; pos += 480)
                {
                    const auto bm = c.process (l.data() + pos, r.data() + pos, 480);
                    if (pos == sr / 10 + 4800) g = bm.gainReductionDb; // 100 ms after the burst
                }
                return g;
            };
            const float fast = grAfterBurst (15.0f, 2000.0f), slow = grAfterBurst (400.0f, 2000.0f);
            check (fast < slow - 2.0f, "Peak Release 15 ms vs 400 ms: " + std::to_string (fast) + " vs " +
                                           std::to_string (slow) + " dB GR left 100 ms after a transient burst");
        }

        // 10. Smart Learn picks the newer styles itself (dense mix -> Mastering, slow-decay bus -> Vari-Mu).
        {
            SignalFeatures dense;
            dense.valid = true;
            dense.crestDb = 8.0f;
            SignalFeatures sustained;
            sustained.valid = true;
            sustained.crestDb = 12.0f;
            sustained.transientDensity = 2.0f;
            sustained.decayRate = 1.2f;
            const auto pDense = AiEngine::predictSmartLearn (dense, SourceProfile::Bus);
            const auto pSus = AiEngine::predictSmartLearn (sustained, SourceProfile::Bus);
            check (pDense.params.style == CompStyle::Mastering && pSus.params.style == CompStyle::VariMu,
                   std::string ("Smart Learn on a bus: dense -> ") + styleName (pDense.params.style) +
                       ", sustained -> " + styleName (pSus.params.style));
        }

        // 11. Smart Learn's dry-run threshold solve lands on target in far fewer passes (timed on 15 s of audio).
        {
            const int n = sr * 15;
            std::vector<float> l ((std::size_t) n), r;
            Rng rng;
            for (int i = 0; i < n; ++i)
                l[(std::size_t) i] = 0.3f * (float) rng.nextSigned() * (0.3f + 0.7f * (float) ((i / 4800) % 3 == 0));
            r = l;
            FeatureAnalyzer fa;
            fa.prepare (sr);
            fa.pushSamples (l.data(), r.data(), l.size());
            auto pred = AiEngine::predictSmartLearn (fa.computeLearnFeatures(), SourceProfile::Bus);
            // Time one pass of the audio through the compressor on this machine, so the check holds on any CPU:
            // the old bisection took 13 passes, the solver must land in fewer than 8.
            auto onePass = pred.params;
            onePass.autoLufsMatch = false;
            const auto tp = std::chrono::steady_clock::now();
            AiEngine::measureGrDb (onePass, l.data(), r.data(), l.size(), sr);
            const double passSecs = std::chrono::duration<double> (std::chrono::steady_clock::now() - tp).count();
            const auto t0 = std::chrono::steady_clock::now();
            AiEngine::refineOnAudio (pred, 1.0f, true, l.data(), r.data(), l.size(), sr);
            const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            const float target = std::clamp (pred.baseTargetGrDb, 0.8f, 16.0f);
            check (std::fabs (pred.measuredGrDb - target) < 0.35f && secs < 8.0 * passSecs,
                   "Learn dry-run solve: " + std::to_string (pred.measuredGrDb) + " dB measured vs " +
                       std::to_string (target) + " dB target in " + std::to_string (secs / passSecs).substr (0, 4) +
                       " passes' time (old bisection: 13)");
        }
    }
}

JUSTCOMP_NOINLINE void testAnalogModels()
{
    std::printf ("8. Analog component models (gain cells, tube stages, output transformer)\n");
    {
        // Harmonics (dB re fundamental) and THD of a 1 s tone through a style, with optional gain reduction.
        struct Thd
        {
            double h2, h3, thd;
        };
        auto measure = [&] (CompStyle style, float levelDb, double hz, float thrDb)
        {
            Compressor c;
            c.prepare (sr);
            CompParams p;
            p.style = style;
            p.autoLufsMatch = false;
            p.thresholdDb = thrDb;
            p.ratio = 4.0f;
            p.kneeDb = 0.0f;
            p.attackMs = 10.0f;
            p.releaseMs = 200.0f;
            p.scHpfHz = 20.0f;
            c.setParams (p, true);
            std::vector<float> l ((std::size_t) sr), r;
            const float a = std::pow (10.0f, levelDb / 20.0f);
            for (int i = 0; i < sr; ++i)
                l[(std::size_t) i] = a * (float) std::sin (2.0 * std::numbers::pi * hz * i / sr);
            r = l;
            c.process (l.data(), r.data(), l.size());
            auto bin = [&] (double f)
            {
                const double w = 2.0 * std::numbers::pi * f / sr, cw = 2.0 * std::cos (w);
                double s1 = 0.0, s2 = 0.0;
                for (std::size_t i = l.size() / 2; i < l.size(); ++i)
                {
                    const double s0 = l[i] + cw * s1 - s2;
                    s2 = s1;
                    s1 = s0;
                }
                return 20.0 * std::log10 (std::sqrt (s1 * s1 + s2 * s2 - cw * s1 * s2) + 1.0e-12);
            };
            const double f0 = bin (hz);
            Thd t{ bin (2 * hz) - f0, bin (3 * hz) - f0, 0.0 };
            double sum = 0.0;
            for (int k = 2; k <= 5; ++k)
                sum += std::pow (10.0, (bin (k * hz) - f0) / 10.0);
            t.thd = 100.0 * std::sqrt (sum);
            return t;
        };
        auto pct = [] (double v) { return std::to_string (v).substr (0, 5) + "%"; };

        const auto vcaLow = measure (CompStyle::Vca, -6.0f, 40.0, 0.0f),
                   vcaMid = measure (CompStyle::Vca, -6.0f, 1000.0, 0.0f);
        check (vcaLow.thd > 0.03 && vcaMid.thd < 0.005 && vcaLow.h3 > vcaLow.h2 + 20.0,
               "VCA: output iron colours the lows only (40 Hz " + pct (vcaLow.thd) + ", 1 kHz " + pct (vcaMid.thd) +
                   ", odd harmonics)");

        // FET attenuator circuit (solved per sample): the FET is barely on at light GR, so peaks pinch it off -> most
        // distortion there, cleaner as it turns on harder; mostly 2nd harmonic; within the original's < 0.5 % spec.
        const auto fet0 = measure (CompStyle::Fet, -6.0f, 1000.0, 0.0f);
        const auto fetLight = measure (CompStyle::Fet, -6.0f, 1000.0, -10.0f),
                   fetDeep = measure (CompStyle::Fet, -6.0f, 1000.0, -30.0f);
        double worst = 0.0;
        for (double hz : { 100.0, 1000.0, 10000.0 })
            for (float thr : { -10.0f, -14.0f, -20.0f, -30.0f })
                worst = std::max (worst, measure (CompStyle::Fet, -6.0f, hz, thr).thd);
        check (fetLight.thd > 2.0 * fet0.thd && fetDeep.thd < 0.5 * fetLight.thd && fetLight.h2 > fetLight.h3 + 20.0 &&
                   worst < 0.5,
               "FET circuit: " + pct (fet0.thd) + " idle, " + pct (fetLight.thd) + " at light GR, " +
                   pct (fetDeep.thd) + " at deep GR (mostly 2nd); worst case " + pct (worst) +
                   " with limiting (spec < 0.5%)");
        {
            Compressor c;
            c.prepare (sr);
            CompParams p;
            p.style = CompStyle::Fet;
            p.autoLufsMatch = false;
            p.thresholdDb = -26.0f;
            p.ratio = 4.0f;
            p.kneeDb = 0.0f;
            p.attackMs = 10.0f;
            p.releaseMs = 300.0f;
            p.scHpfHz = 20.0f;
            c.setParams (p, true);
            std::vector<float> l ((std::size_t) sr), r;
            for (int i = 0; i < sr; ++i)
                l[(std::size_t) i] = 0.25f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);
            r = l;
            const auto bm = c.process (l.data(), r.data(), l.size());
            const double outDb = 20.0 * std::log10 (rmsRange (l, l.size() / 2, l.size()) * std::sqrt (2.0));
            const double err = outDb - (-12.04 - bm.gainReductionDb);
            check (std::fabs (err) < 0.1, "FET circuit applies the requested " +
                                              std::to_string (bm.gainReductionDb).substr (0, 4) + " dB GR to within " +
                                              std::to_string (err).substr (0, 5) + " dB");
        }

        const auto optoQuiet = measure (CompStyle::Opto, -18.0f, 1000.0, 0.0f),
                   optoHot = measure (CompStyle::Opto, -6.0f, 1000.0, 0.0f);
        check (optoHot.h2 > optoHot.h3 + 10.0 && optoHot.thd > 4.0 * optoQuiet.thd && optoQuiet.thd < 0.1,
               "Opto: triode make-up stage, 2nd-harmonic dominant and level-dependent (" + pct (optoQuiet.thd) +
                   " at -18 dBFS, " + pct (optoHot.thd) + " at -6 dBFS)");

        const auto mu0 = measure (CompStyle::VariMu, -6.0f, 1000.0, 0.0f),
                   muGr = measure (CompStyle::VariMu, -6.0f, 1000.0, -16.0f);
        check (mu0.h3 > mu0.h2 + 20.0 && muGr.thd > mu0.thd,
               "Vari-Mu: push-pull stage is odd-harmonic (H3 " + std::to_string ((int) mu0.h3) + " dB vs H2 " +
                   std::to_string ((int) mu0.h2) + " dB) and distortion rises with GR (" + pct (mu0.thd) + " -> " +
                   pct (muGr.thd) + ")");

        const auto clean = measure (CompStyle::Clean, -6.0f, 40.0, 0.0f),
                   mast = measure (CompStyle::Mastering, -6.0f, 40.0, 0.0f);
        check (clean.thd < 1.0e-4 && mast.thd < 1.0e-4, "Clean and Mastering stay digitally pure (no analog colour)");
    }
}

JUSTCOMP_NOINLINE void testCpuBenchmark()
{
    std::printf ("6. CPU Benchmark (10 s stereo @ 48 kHz, VCA, 5 ms lookahead, full SC EQ)\n");
    {
        const int n = sr * 10, block = 512;
        std::vector<float> l ((std::size_t) n), r ((std::size_t) n);
        Rng rng;
        for (int i = 0; i < n; ++i)
        {
            l[(std::size_t) i] = 0.3f * (float) rng.nextSigned();
            r[(std::size_t) i] = 0.3f * (float) rng.nextSigned();
        }
        for (int order = 0; order <= 4; ++order)
        {
            Compressor c;
            c.prepare (sr);
            CompParams cp;
            cp.style = CompStyle::Vca;
            cp.lookaheadMs = 5.0f;
            cp.oversamplingOrder = order;
            cp.scHpfHz = 80.0f;
            cp.scLpfHz = 12000.0f;
            cp.scBellDb = 6.0f;
            cp.autoLufsMatch = true;
            c.setParams (cp, true);
            auto bl = l, br = r;
            const auto t0 = std::chrono::steady_clock::now();
            for (int pos = 0; pos < n; pos += block)
                c.process (bl.data() + pos, br.data() + pos, (std::size_t) std::min (block, n - pos));
            const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            const double rt = 10.0 / secs;
            // Generous floor that scales with the oversampling factor, so slow CI runners pass; real time needs 1x.
            check (rt > 30.0 / (double) (1 << order), std::to_string (1 << order) +
                                                          "x OS: " + std::to_string ((int) rt) + "x real-time (" +
                                                          std::to_string (100.0 / rt) + "% of one core)");
        }
    }
}

JUSTCOMP_NOINLINE void testAuditRegressions()
{
    std::printf ("7. Audit Regression Checks\n");
    {
        {
            Compressor c;
            c.prepare (sr);
            CompParams p;
            p.attackMs = p.mix = p.ratio = p.lookaheadMs = std::numeric_limits<float>::quiet_NaN();
            c.setParams (p, true);
            const auto& target = c.targetParams();
            check (target.attackMs == 250.0f && target.mix == 1.0f && target.ratio == 100.0f
                       && target.lookaheadMs == 20.0f,
                   "NaN compressor parameters retain the finite upper-bound fallback");
        }

        // 7a. Expand + FET + silence (zero NaN poison and full gate attenuation + clean recovery)
        {
            Compressor c;
            c.prepare (sr);
            CompParams p;
            p.mode = CompMode::Expand;
            p.style = CompStyle::Fet;
            p.thresholdDb = -18.0f;
            p.ratio = 20.0f;
            p.rangeDb = 48.0f;
            p.autoLufsMatch = false;
            c.setParams (p, true);

            std::vector<float> l (4096, 0.0f), r (4096, 0.0f);
            c.process (l.data(), r.data(), l.size());
            bool allFin = std::all_of (l.begin(), l.end(), [] (float x) { return std::isfinite (x); }) &&
                          std::all_of (r.begin(), r.end(), [] (float x) { return std::isfinite (x); });
            for (int i = 0; i < (int) l.size(); ++i)
            {
                const float s = 0.25f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr);
                l[(std::size_t) i] = s;
                r[(std::size_t) i] = s;
            }
            const auto bm = c.process (l.data(), r.data(), l.size());
            allFin = allFin && std::isfinite (bm.outputPeakDb) &&
                     std::all_of (l.begin(), l.end(), [] (float x) { return std::isfinite (x); });
            const double outRms = rmsRange (l, 2048, l.size());
            check (allFin && outRms > 0.05, "Expand + FET + silence: finite output and clean audio recovery");
        }

        // 7b. Smart Learn non-default intensity & goal: non-destructive baseParams + applyIntensity idempotency
        {
            const std::size_t n15 = (std::size_t) sr * 15;
            std::vector<float> vocL (n15), vocR (n15);
            FeatureAnalyzer fa;
            fa.prepare (sr);
            for (std::size_t i = 0; i < n15; ++i)
            {
                const double env = (i / (sr / 4)) % 2 == 0 ? 0.35 : 0.08;
                const float s = (float) (env * std::sin (2.0 * std::numbers::pi * 440.0 * i / sr));
                vocL[i] = vocR[i] = s;
            }
            fa.pushSamples (vocL.data(), vocR.data(), n15);
            const auto feat = fa.computeLearnFeatures();
            auto pred = AiEngine::predictSmartLearn (feat, SourceProfile::Vocal, 1.4f, true, false, AiGoal::Punchy);
            AiEngine::refineOnAudio (pred, 1.4f, true, vocL.data(), vocR.data(), n15, sr);
            const auto pFirst = pred.params;
            const auto pIdem = AiEngine::applyIntensity (pred, 1.4f, true, AiGoal::Punchy);
            (void) AiEngine::applyIntensity (pred, 0.5f, true, AiGoal::Transparent);
            const auto pRestored = AiEngine::applyIntensity (pred, 1.4f, true, AiGoal::Punchy);
            check (pred.hasBaseParams && std::fabs (pFirst.ratio - pIdem.ratio) < 1e-4f &&
                       std::fabs (pFirst.thresholdDb - pIdem.thresholdDb) < 1e-4f &&
                       std::fabs (pFirst.ratio - pRestored.ratio) < 1e-4f &&
                       std::fabs (pFirst.attackMs - pRestored.attackMs) < 1e-4f &&
                       std::fabs (pFirst.thresholdDb - pRestored.thresholdDb) < 1e-4f,
                   "Smart Learn baseParams prevents applyIntensity compounding across goal/intensity changes");
        }

        // 7c. MidOnly / SideOnly leave untouched channel bit-clean (ignoring makeup, auto_makeup & post-drive)
        {
            Compressor c;
            c.prepare (sr);
            CompParams p;
            p.thresholdDb = -40.0f;
            p.ratio = 8.0f;
            p.makeupDb = 9.0f;
            p.autoLufsMatch = true;
            p.driveDb = 12.0f;
            p.drivePre = false;
            p.softClip = false;
            p.stereoMode = StereoMode::MidOnly;
            p.midSide = true;
            c.setParams (p, true);
            std::vector<float> l (4096), r (4096), inL (4096), inR (4096);
            for (int i = 0; i < 4096; ++i)
            {
                const float s = 0.2f * (float) std::sin (2.0 * std::numbers::pi * 500.0 * i / sr);
                inL[(std::size_t) i] = l[(std::size_t) i] = s;
                inR[(std::size_t) i] = r[(std::size_t) i] = -s; // pure Side
            }
            c.process (l.data(), r.data(), l.size());
            double maxErrMidOnly = 0.0;
            for (int i = 0; i < 4096; ++i)
                maxErrMidOnly = std::max (maxErrMidOnly,
                                          std::max ((double) std::fabs (l[(std::size_t) i] - inL[(std::size_t) i]),
                                                    (double) std::fabs (r[(std::size_t) i] - inR[(std::size_t) i])));

            p.stereoMode = StereoMode::SideOnly;
            c.setParams (p, true);
            for (int i = 0; i < 4096; ++i)
                inL[(std::size_t) i] = inR[(std::size_t) i] = l[(std::size_t) i] = r[(std::size_t) i] =
                    0.2f * (float) std::sin (2.0 * std::numbers::pi * 500.0 * i / sr); // pure Mid
            c.process (l.data(), r.data(), l.size());
            double maxErrSideOnly = 0.0;
            for (int i = 0; i < 4096; ++i)
                maxErrSideOnly = std::max (maxErrSideOnly,
                                           std::max ((double) std::fabs (l[(std::size_t) i] - inL[(std::size_t) i]),
                                                     (double) std::fabs (r[(std::size_t) i] - inR[(std::size_t) i])));
            check (maxErrMidOnly < 1.0e-5 && maxErrSideOnly < 1.0e-5,
                   "MidOnly & SideOnly isolate untouched channel from makeup/auto-makeup/post-drive (err " +
                       std::to_string (std::max (maxErrMidOnly, maxErrSideOnly)) + ")");
        }

        // 7d. Minimum-phase oversampling parallel mix & Delta null cleanly at unity
        {
            Compressor c;
            c.prepare (sr);
            CompParams p;
            p.oversamplingOrder = 2; // 4x
            p.minPhaseOs = true;
            p.ratio = 1.0f;
            p.autoLufsMatch = false;
            p.softClip = false;
            p.mix = 0.5f;
            c.setParams (p, true);
            std::vector<float> l (8192), r (8192), dry (8192);
            for (int i = 0; i < 8192; ++i)
                l[(std::size_t) i] = r[(std::size_t) i] = dry[(std::size_t) i] =
                    0.25f * (float) std::sin (2.0 * std::numbers::pi * 9500.0 * i / sr);
            c.process (l.data(), r.data(), l.size());
            const double mixDropDb =
                20.0 * std::log10 (rmsRange (l, 2048, l.size()) / std::max (1e-9, rmsRange (dry, 2048, dry.size())));

            p.mix = 1.0f;
            p.listen = ListenMode::Delta;
            c.setParams (p, true);
            l = r = dry;
            c.process (l.data(), r.data(), l.size());
            const double deltaDb = 20.0 * std::log10 (std::max (1e-9, rmsRange (l, 2048, l.size())));
            check (std::fabs (mixDropDb) < 0.3 && deltaDb < -60.0,
                   "MinPhase 4x OS aligns dry path for Mix=50% (drop " + std::to_string (mixDropDb) +
                       " dB) & Delta (" + std::to_string (deltaDb) + " dBFS)");
        }

        // 7e. Mastering 120 Hz Side HPF invariant across oversampling rates
        {
            auto grAt100HzSide = [&] (int osOrder)
            {
                Compressor c;
                c.prepare (sr);
                CompParams p;
                p.style = CompStyle::Mastering;
                p.oversamplingOrder = osOrder;
                p.thresholdDb = -26.0f;
                p.ratio = 8.0f;
                p.attackMs = 1.0f;
                p.releaseMs = 120.0f;
                p.scHpfHz = 20.0f;
                p.autoLufsMatch = false;
                c.setParams (p, true);
                std::vector<float> l (sr), r (sr);
                for (int i = 0; i < sr; ++i)
                {
                    const float s = 0.35f * (float) std::sin (2.0 * std::numbers::pi * 100.0 * i / sr);
                    l[(std::size_t) i] = s;
                    r[(std::size_t) i] = -s;
                }
                return c.process (l.data(), r.data(), l.size()).gainReductionDb;
            };
            const float gr1x = grAt100HzSide (0), gr4x = grAt100HzSide (2);
            check (std::fabs (gr1x - gr4x) < 0.8f,
                   "Mastering 120 Hz side HPF consistent between 1x (" + std::to_string (gr1x) + " dB) and 4x (" +
                       std::to_string (gr4x) + " dB)");
        }

        // 7f. Off -> On transition resets delay/oversampler/limiter buffers + NaN recovery + spectralCutsDb() routing
        {
            Compressor c;
            c.prepare (sr, 6);
            CompParams p;
            p.lookaheadMs = 10.0f;
            p.oversamplingOrder = 1;
            p.softClip = true;
            p.truePeakCeiling = true;
            p.spectral = 1.0f;
            p.thresholdDb = -24.0f;
            c.setParams (p, true);
            std::vector<float> l (4096), r (4096);
            for (int i = 0; i < 4096; ++i)
            {
                const float s = 0.5f * (float) std::sin (2.0 * std::numbers::pi * 800.0 * i / sr);
                l[(std::size_t) i] = r[(std::size_t) i] = s;
            }
            c.process (l.data(), r.data(), l.size());
            const auto cuts = c.spectralCutsDb();
            float maxCut = 0.0f;
            for (float v : cuts)
                maxCut = std::max (maxCut, v);

            p.lookaheadMs = 0.0f;
            p.oversamplingOrder = 0;
            p.truePeakCeiling = false;
            c.setParams (p, false);
            std::fill (l.begin(), l.end(), 0.0f);
            std::fill (r.begin(), r.end(), 0.0f);
            c.process (l.data(), r.data(), l.size());

            p.lookaheadMs = 10.0f;
            p.oversamplingOrder = 1;
            p.truePeakCeiling = true;
            c.setParams (p, false);
            std::fill (l.begin(), l.end(), 0.0f);
            std::fill (r.begin(), r.end(), 0.0f);
            c.process (l.data(), r.data(), l.size());
            float maxLeaked = 0.0f;
            for (float v : l)
                maxLeaked = std::max (maxLeaked, std::fabs (v));

            // Inject NaN/Inf then normal sine
            l[0] = std::numeric_limits<float>::quiet_NaN();
            r[0] = std::numeric_limits<float>::infinity();
            for (std::size_t i = 1; i < l.size(); ++i)
                l[i] = r[i] = 0.25f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * (double) i / sr);
            c.process (l.data(), r.data(), l.size());
            bool recovered = std::all_of (l.begin(), l.end(), [] (float x) { return std::isfinite (x); }) &&
                             std::all_of (r.begin(), r.end(), [] (float x) { return std::isfinite (x); });
            check (maxCut > 0.1f && maxLeaked < 1.0e-4f && recovered,
                   "spectralCutsDb active after 6ch prepare + zero stale delay leak (" + std::to_string (maxLeaked) +
                       ") + NaN recovery");
        }

        // 13c. Huge finite spike (1e20f) must not latch detector rmsSq/longRmsSq/envSq at +inf
        {
            justcomp::Compressor c;
            c.prepare ((double) sr, 2);
            justcomp::CompParams p;
            p.thresholdDb = -10.0f;
            p.ratio = 4.0f;
            p.attackMs = 5.0f;
            p.releaseMs = 40.0f;
            p.rmsMix = 0.5f;
            p.spectral = 1.0f;
            p.scGainDb = 24.0f;
            p.extSidechain = true;
            c.setParams (p, true);

            std::vector<float> l (1024, 1.0e20f), r (1024, 1.0e20f), scl (1024, 1.0e20f), scr (1024, 1.0e20f);
            (void) c.process (l.data(), r.data(), l.size(), scl.data(), scr.data());
            bool finiteAfterSpike = std::all_of (l.begin(), l.end(), [] (float x) { return std::isfinite (x); }) &&
                                    std::all_of (r.begin(), r.end(), [] (float x) { return std::isfinite (x); });

            justcomp::BlockMeters meters{};
            for (int blk = 0; blk < 128; ++blk)
            {
                for (std::size_t i = 0; i < l.size(); ++i)
                {
                    // -60 dBFS signal (even +24 dB SC gain = -36 dBFS, well below -10 dB threshold)
                    const float s = 0.001f * (float) std::sin (2.0 * std::numbers::pi * 440.0 * (double) i / sr);
                    l[i] = r[i] = scl[i] = scr[i] = s;
                }
                meters = c.process (l.data(), r.data(), l.size(), scl.data(), scr.data());
                finiteAfterSpike = finiteAfterSpike &&
                                   std::all_of (l.begin(), l.end(), [] (float x) { return std::isfinite (x); }) &&
                                   std::all_of (r.begin(), r.end(), [] (float x) { return std::isfinite (x); });
            }
            const auto cutsAfter = c.spectralCutsDb();
            const float maxSpecAfter = *std::max_element (cutsAfter.begin(), cutsAfter.end());
            check (finiteAfterSpike && std::isfinite (meters.gainReductionDb) && meters.gainReductionDb < 0.1f &&
                       std::isfinite (maxSpecAfter) && maxSpecAfter < 0.1f,
                   "Huge 1e20f finite spike does not latch detector/spectral envelopes at +inf (GR recovered to " +
                       std::to_string (meters.gainReductionDb) + " dB, spec " + std::to_string (maxSpecAfter) + " dB)");
        }
    }
}

JUSTCOMP_NOINLINE void testExtraRegressions()
{
    // 13d. Spectral telemetry clears when disabled or in MidOnly on pure Side, lookahead+OS order switch stays clean,
    // hot +24 dB FET converges, and Quad / 5.0 / 7.1.2 surround LUFS weights follow BS.1770-4 / BS.2051.
    {
        std::vector<float> l (4096), r (4096);
        {
            // Spectral telemetry clear + MidOnly Side isolation
            Compressor c;
            c.prepare (sr);
            CompParams sp;
            sp.spectral = 1.0f;
            sp.thresholdDb = -24.0f;
            sp.ratio = 6.0f;
            sp.autoLufsMatch = false;
            c.setParams (sp, true);
            for (std::size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 0.5f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * (double) i / sr);
            c.process (l.data(), r.data(), l.size());
            const auto cutsOn = c.spectralCutsDb();
            const float maxOn = *std::max_element (cutsOn.begin(), cutsOn.end());

            sp.spectral = 0.0f;
            c.setParams (sp, true);
            c.process (l.data(), r.data(), 512);
            const auto cutsOff = c.spectralCutsDb();
            const float maxOff = *std::max_element (cutsOff.begin(), cutsOff.end());

            sp.spectral = 1.0f;
            sp.stereoMode = StereoMode::MidOnly;
            c.setParams (sp, true);
            for (std::size_t i = 0; i < l.size(); ++i)
            {
                const float s = 0.5f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * (double) i / sr);
                l[i] = s;
                r[i] = -s; // pure Side
            }
            c.process (l.data(), r.data(), l.size());
            const auto cutsMidOnly = c.spectralCutsDb();
            const float maxMidOnlySide = *std::max_element (cutsMidOnly.begin(), cutsMidOnly.end());
            check (maxOn > 0.1f && maxOff < 1.0e-5f && maxMidOnlySide < 1.0e-5f,
                   "spectralCutsDb resets when Spectral=0 (" + std::to_string (maxOff) +
                       " dB) and ignores Side in MidOnly (" + std::to_string (maxMidOnlySide) + " dB)");
        }

        {
            // Lookahead + oversampling order switch stays clean without leaking stale delay audio
            Compressor cOs;
            cOs.prepare (sr);
            CompParams osP;
            osP.lookaheadMs = 10.0f;
            osP.oversamplingOrder = 1; // 2x
            osP.autoLufsMatch = false;
            cOs.setParams (osP, true);
            for (std::size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 0.6f * (float) std::sin (2.0 * std::numbers::pi * 600.0 * (double) i / sr);
            cOs.process (l.data(), r.data(), l.size());
            osP.oversamplingOrder = 2; // 4x
            cOs.setParams (osP, false);
            std::fill (l.begin(), l.end(), 0.0f);
            std::fill (r.begin(), r.end(), 0.0f);
            cOs.process (l.data(), r.data(), l.size());
            float leak = 0.0f;
            bool osFin = true;
            for (std::size_t i = 0; i < l.size(); ++i)
            {
                osFin = osFin && std::isfinite (l[i]) && std::isfinite (r[i]);
                leak = std::max (leak, std::max (std::fabs (l[i]), std::fabs (r[i])));
            }
            check (osFin && leak < 1.0e-3f,
                   "Lookahead + OS order change clears lookahead delay cleanly (leak " + std::to_string (leak) + ")");
        }

        {
            // Hot +24 dB FET Newton solver convergence
            Compressor cFet;
            cFet.prepare (sr);
            CompParams fetP;
            fetP.style = CompStyle::Fet;
            fetP.thresholdDb = -24.0f;
            fetP.ratio = 20.0f;
            fetP.attackMs = 0.2f;
            fetP.releaseMs = 50.0f;
            fetP.autoLufsMatch = false;
            cFet.setParams (fetP, true);
            for (std::size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 16.0f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * (double) i / sr);
            const auto fm = cFet.process (l.data(), r.data(), l.size());
            bool fetOk = std::isfinite (fm.gainReductionDb);
            float fetMax = 0.0f;
            for (std::size_t i = 0; i < l.size(); ++i)
            {
                fetOk = fetOk && std::isfinite (l[i]) && std::isfinite (r[i]);
                fetMax = std::max (fetMax, std::fabs (l[i]));
            }
            check (fetOk && fetMax < 20.0f && fm.gainReductionDb > 10.0f,
                   "Hot +24 dBFS FET stays finite and controlled (peak " + std::to_string (fetMax) + ", GR " +
                       std::to_string (fm.gainReductionDb) + " dB)");
        }

        {
            // Quad (4 ch), 5.0 (5 ch), and 7.1.2 (10 ch) BS.1770-4 / BS.2051 surround LUFS weights
            auto measureSingleChLufs = [&] (int nCh, int activeCh, int lfeCh = -1)
            {
                Compressor cs;
                cs.prepare (sr, nCh);
                CompParams cp;
                cp.bypass = true;
                cp.autoLufsMatch = false;
                cp.softClip = false;
                cs.setParams (cp, true);
                const std::size_t len = (std::size_t) sr * 2;
                std::vector<std::vector<float>> bufs ((std::size_t) nCh, std::vector<float> (len, 0.0f));
                const float amp = std::pow (10.0f, -18.0f / 20.0f);
                for (std::size_t i = 0; i < len; ++i)
                    bufs[(std::size_t) activeCh][i] =
                        amp * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * (double) i / sr);
                std::vector<float*> ptrs ((std::size_t) nCh);
                for (int ch = 0; ch < nCh; ++ch)
                    ptrs[(std::size_t) ch] = bufs[(std::size_t) ch].data();
                return cs.processMulti (ptrs.data(), nCh, len, nullptr, 0, lfeCh).outputLufs;
            };
            const float quadFront = measureSingleChLufs (4, 0), quadSur = measureSingleChLufs (4, 2);
            const float five0Front = measureSingleChLufs (5, 0), five0Sur = measureSingleChLufs (5, 3);
            const float atmosFront = measureSingleChLufs (10, 0, 3), atmosLfe = measureSingleChLufs (10, 3, 3),
                        atmosSur = measureSingleChLufs (10, 4, 3), atmosTop = measureSingleChLufs (10, 8, 3);
            check (std::fabs ((quadSur - quadFront) - 1.5f) < 0.25f &&
                       std::fabs ((five0Sur - five0Front) - 1.5f) < 0.25f &&
                       std::fabs ((atmosSur - atmosFront) - 1.5f) < 0.25f &&
                       std::fabs (atmosTop - atmosFront) < 0.25f && atmosLfe <= -69.0f,
                   "Surround LUFS weights (Quad +" + std::to_string (quadSur - quadFront) + " dB, 5.0 +" +
                       std::to_string (five0Sur - five0Front) + " dB, 7.1.2 sur +" +
                       std::to_string (atmosSur - atmosFront) + " dB / top " +
                       std::to_string (atmosTop - atmosFront) + " dB / LFE " + std::to_string (atmosLfe) + " LUFS)");
        }
    }
}
} // namespace

int main()
{
    checkAnalyzerRecovery<justcomp::FeatureAnalyzer>();
    testGainAndTopologies();
    testOversamplingAndSidechain();
    testSmartLearn();
    testAutoRide();
    testModesAndListen();
    testAuditFixes();
    testAnalogModels();
    testCpuBenchmark();
    testAuditRegressions();
    testExtraRegressions();
    return finishChecks();
}
