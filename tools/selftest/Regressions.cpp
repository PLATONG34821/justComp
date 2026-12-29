#include "../../src/core/AiEngine.h"
#include "../../src/core/Analyzer.h"
#include "../../src/core/Compressor.h"
#include "../Check.h"
#include "Checks.h"
#include "Signals.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

namespace justcomp::tests
{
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
            check (target.attackMs == 250.0f && target.mix == 1.0f && target.ratio == 100.0f &&
                       target.lookaheadMs == 20.0f,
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
                maxErrMidOnly =
                    std::max (maxErrMidOnly, std::max ((double) std::fabs (l[(std::size_t) i] - inL[(std::size_t) i]),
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
            check (std::fabs (mixDropDb) < 0.3 && deltaDb < -60.0, "MinPhase 4x OS aligns dry path for Mix=50% (drop " +
                                                                       std::to_string (mixDropDb) + " dB) & Delta (" +
                                                                       std::to_string (deltaDb) + " dBFS)");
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
            check (std::fabs (gr1x - gr4x) < 0.8f, "Mastering 120 Hz side HPF consistent between 1x (" +
                                                       std::to_string (gr1x) + " dB) and 4x (" + std::to_string (gr4x) +
                                                       " dB)");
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
                       std::to_string (atmosSur - atmosFront) + " dB / top " + std::to_string (atmosTop - atmosFront) +
                       " dB / LFE " + std::to_string (atmosLfe) + " LUFS)");
        }
    }
}
} // namespace justcomp::tests
