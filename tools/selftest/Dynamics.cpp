#include "../../src/core/Analyzer.h"
#include "../../src/core/Compressor.h"
#include "../../src/core/Oversampler.h"
#include "../Check.h"
#include "Checks.h"
#include "Signals.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace justcomp::tests
{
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
        for (const auto& [order, minPh] :
             { std::pair{ 1, false }, { 2, false }, { 3, false }, { 4, false }, { 2, true } })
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
            check (maxDiff < 1.0e-5f,
                   std::to_string (1 << order) + (minPh ? "x Minimum-Phase" : "x Linear-Phase Mix 50%") +
                       " Ext Sidechain matches internal sidechain (max diff " + std::to_string (maxDiff) + ")");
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
} // namespace justcomp::tests
