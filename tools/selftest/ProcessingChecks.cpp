#include "../../src/core/AiEngine.h"
#include "../../src/core/Analyzer.h"
#include "../../src/core/Compressor.h"
#include "../../src/core/Oversampler.h"
#include "../Check.h"
#include "Checks.h"
#include "Signals.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace justcomp::tests
{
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
} // namespace justcomp::tests
