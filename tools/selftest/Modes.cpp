#include "../../src/core/AiEngine.h"
#include "../../src/core/Analyzer.h"
#include "../../src/core/Compressor.h"
#include "../../src/core/Oversampler.h"
#include "../Check.h"
#include "Checks.h"
#include "Signals.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace justcomp::tests
{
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
} // namespace justcomp::tests
