// justcomp_features: turns real multitrack stems into Smart Learn training data, and scores the built-in model.
//
//   justcomp_features extract <musdb18hq_root> <out.csv>
//       For every song in <root>/train and <root>/test, runs vocals / drums / bass / mixture through the same
//       FeatureAnalyzer Smart Learn uses, cutting each stem into windows of active (non-silent) audio exactly like
//       Learn does (5 s and 15 s windows), and writes one CSV row per window:
//       split,song,stem,label,window_s,f0..f25 (see SignalFeatures::toVector)
//   justcomp_features eval <features.csv> [split]
//       Classifies every row of `split` (default "test") with the model compiled into this build and prints
//       accuracy and a confusion matrix.
//   justcomp_features extract-slakh <slakh2100_flac_redux> <metadata_root> <out.csv>
//       Same for Slakh2100 instrument stems (Guitar, Keys, Synth, Strings, Horns, Organ, Pad, Woodwinds, plus more
//       Drums / Bass), labelled
//       from each track's metadata.yaml; at most 6 windows of each length per stem.
//   justcomp_features learn-check <musdb18hq_root>
//       Smart Learn on the first 15 s of each stem, then checks how close the rest of the song comes to the compression
//       it aimed for: with the threshold from the level estimate alone vs. after testing the settings on those 15 s.
//   justcomp_features ride-train <musdb18hq_root> [out_header]
//       Tunes Auto-Ride on real music: for every train stem, Smart Learn runs on the first 15 s, then the real
//       compressor plays 90 s with Auto-Ride. Each coefficient set is scored on (a) how evenly the song is
//       compressed section to section and (b) how even the output level stays, both relative to Auto-Ride off.
//       The best set is checked on the test songs and written to src/core/RideWeights.h.
//
// Labels: 0 Vocal, 1 Drums, 2 Bass, 3 Bus (= full mixture), 4 Guitar, 5 Keys, 6 Synth (leads), 7 Strings, 8 Horns (brass),
//         9 Organ, 10 Pad, 11 Woodwinds (Slakh2100).
// MUSDB18-HQ's "other" stem has no matching class and is skipped.
#include "../src/core/AiEngine.h"
#include "../src/core/Analyzer.h"

#include "WavReader.h"

#include <CLI/CLI.hpp>
#include <csv.hpp>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace justcomp;

namespace
{
struct Stereo
{
    double sampleRate = 0.0;
    std::vector<float> left, right;
};

// Minimal RIFF/WAVE reader: PCM 16/24/32-bit or IEEE float 32-bit, mono or stereo.
bool readWav (const fs::path& path, Stereo& out)
{
    return tools::readWavFile (path, out.sampleRate, out.left, out.right,
                               { .maxChannels = 2, .minSampleRate = 1.0, .maxSampleRate = 4294967295.0 });
}

bool readFlac (const fs::path& path, Stereo& out)
{
    const auto utf8 = path.u8string();
    const juce::File file (juce::String::fromUTF8 (reinterpret_cast<const char*> (utf8.c_str())));
    auto stream = file.createInputStream();
    if (stream == nullptr) return false;
    juce::FlacAudioFormat format;
    const std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (stream.release(), true));
    if (reader == nullptr || reader->numChannels == 0 || reader->numChannels > 2 ||
        reader->sampleRate <= 0 || reader->lengthInSamples <= 0 ||
        reader->lengthInSamples > (512LL << 20) / (2LL * reader->numChannels))
        return false;

    out.left.resize (static_cast<std::size_t> (reader->lengthInSamples));
    out.right.resize (out.left.size());
    float* channels[]{ out.left.data(), out.right.data() };
    if (! reader->read (channels, 2, 0, static_cast<int> (out.left.size()))) return false;
    if (reader->numChannels == 1) std::copy (out.left.begin(), out.left.end(), out.right.begin());
    out.sampleRate = reader->sampleRate;
    return true;
}

std::string featurePrefix (const std::string& split, const std::string& song, const std::string& stem, int label)
{
    std::ostringstream out;
    csv::make_csv_writer (out).write_row (split, song, stem, label);
    auto prefix = out.str();
    prefix.resize (prefix.find_last_not_of ("\r\n") + 1);
    return prefix;
}

// Cuts one stem into 5 s and 15 s windows of active audio (like Learn) and returns one CSV row per window.
// maxPerSize > 0 keeps at most that many windows of each length, spread over the stem.
std::vector<std::string> windowRows (const Stereo& audio, const std::string& prefix, int maxPerSize = 0)
{
    std::vector<std::string> rows;
    for (int windowFrames : { 500, 1500 }) // 5 s and 15 s of active audio (Finish early / full Learn)
    {
        std::vector<std::string> these;
        FeatureAnalyzer fa;
        fa.prepare (audio.sampleRate);
        const std::size_t block = 512;
        for (std::size_t pos = 0; pos < audio.left.size(); pos += block)
        {
            const std::size_t n = std::min (block, audio.left.size() - pos);
            fa.pushSamples (audio.left.data() + pos, audio.right.data() + pos, n);
            if (fa.activeLearnFrames() >= windowFrames)
            {
                const auto f = fa.computeLearnFeatures();
                if (f.valid)
                {
                    std::ostringstream line;
                    line << prefix << ',' << windowFrames / 100;
                    for (float v : f.toVector())
                        line << ',' << v;
                    these.push_back (line.str());
                }
                fa.resetLearn();
            }
        }
        const std::size_t keep = maxPerSize > 0 ? std::min (these.size(), (std::size_t) maxPerSize) : these.size();
        for (std::size_t k = 0; k < keep; ++k)
            rows.push_back (these[k * these.size() / std::max<std::size_t> (1, keep)]);
    }
    return rows;
}

int extract (const fs::path& root, const fs::path& outCsv, bool otherOnly = false)
{
    std::ofstream out (outCsv);
    out << "split,song,stem,label,window_s";
    for (std::size_t i = 0; i < SignalFeatures::kDim; ++i)
        out << ",f" << i;
    out << "\n";

    // "other" (guitars, keys, synths, strings... mixed together, no single label) is only used as a check: label -1.
    const std::vector<std::pair<const char*, int>> stems =
        otherOnly ? std::vector<std::pair<const char*, int>>{ { "other", -1 } }
                  : std::vector<std::pair<const char*, int>>{
                        { "vocals", 0 }, { "drums", 1 }, { "bass", 2 }, { "mixture", 3 }
                    };
    int rows = 0;

    for (const char* split : { "train", "test" })
    {
        const auto dir = root / split;
        if (!fs::is_directory (dir))
        {
            std::fprintf (stderr, "missing %s\n", dir.string().c_str());
            return 1;
        }
        std::vector<fs::path> songs;
        for (const auto& e : fs::directory_iterator (dir))
            if (e.is_directory()) songs.push_back (e.path());
        std::sort (songs.begin(), songs.end());

        for (const auto& song : songs)
        {
            for (auto [stem, label] : stems)
            {
                Stereo audio;
                if (!readWav (song / (std::string (stem) + ".wav"), audio))
                {
                    std::fprintf (stderr, "skip %s/%s.wav\n", song.filename().string().c_str(), stem);
                    continue;
                }
                const auto prefix = featurePrefix (split, song.filename().string(), stem, label);
                for (const auto& row : windowRows (audio, prefix))
                {
                    out << row << "\n";
                    ++rows;
                }
            }
            std::printf ("%s/%s: %d rows so far\n", split, song.filename().string().c_str(), rows);
            std::fflush (stdout);
        }
    }
    std::printf ("wrote %d rows to %s\n", rows, outCsv.string().c_str());
    return 0;
}

int eval (const fs::path& csv, const std::string& wantSplit)
{
    std::ifstream in (csv);
    if (!in)
    {
        std::fprintf (stderr, "Cannot read features: %s\n", csv.string().c_str());
        return 1;
    }
    csv::CSVReader reader (in, csv::CSVFormat{});
    int confusion[kNumProfiles][kNumProfiles]{};
    std::array<int, kNumProfiles> unlabelled{}; // predictions for label -1 rows (MUSDB "other")
    int unlabelledTotal = 0;
    std::map<int, std::array<int, 2>> byWindow; // window_s -> {correct, total}
    int total = 0, correct = 0;

    for (const auto& row : reader)
    {
        constexpr std::size_t firstFeature = 5;
        if (row.size() != firstFeature + SignalFeatures::kDim || row[0].get_sv() != wantSplit) continue;
        int label = -1, windowS = 0;
        if (!row[3].try_get (label) || !row[4].try_get (windowS)) continue;

        std::array<float, SignalFeatures::kDim> v{};
        std::size_t column = firstFeature;
        if (!std::all_of (v.begin(), v.end(), [&] (float& x) { return row[column++].try_get (x); })) continue;

        const auto f = SignalFeatures::fromVector (v);

        SourceProfile top{};
        float conf = 0.0f;
        AiEngine::classify (f, top, conf);
        const int pred = (int) top - 1;
        if (pred < 0 || pred >= kNumProfiles) continue;
        if (label < 0)
        {
            ++unlabelled[(std::size_t) pred];
            ++unlabelledTotal;
            continue;
        }
        if (label >= kNumProfiles) continue;
        ++confusion[label][pred];
        ++total;
        auto& w = byWindow[windowS];
        ++w[1];
        if (pred == label)
        {
            ++correct;
            ++w[0];
        }
    }

    const char* names[kNumProfiles]{ "Vocal", "Drums",   "Bass",  "Bus",   "Guitar", "Keys",
                                     "Synth", "Strings", "Horns", "Organ", "Pad",    "Wind" };
    if (unlabelledTotal > 0)
    {
        std::printf ("unlabelled rows ('%s'): %d, predicted as:\n", wantSplit.c_str(), unlabelledTotal);
        for (int c = 0; c < kNumProfiles; ++c)
            std::printf ("  %-8s %5.1f%%\n", names[c], 100.0 * unlabelled[(std::size_t) c] / unlabelledTotal);
    }
    if (total == 0)
        return unlabelledTotal > 0 ? 0 : (std::fprintf (stderr, "no rows for split '%s'\n", wantSplit.c_str()), 1);
    std::printf ("accuracy on '%s': %.1f%% (%d / %d)\n", wantSplit.c_str(), 100.0 * correct / total, correct, total);
    for (auto& [w, c] : byWindow)
        std::printf ("  %2d s windows: %.1f%% (%d / %d)\n", w, 100.0 * c[0] / c[1], c[0], c[1]);
    std::printf ("confusion (rows = truth, cols = predicted):\n         ");
    for (auto* n : names)
        std::printf ("%8s", n);
    std::printf ("\n");
    for (int r = 0; r < kNumProfiles; ++r)
    {
        std::printf ("  %-7s", names[r]);
        for (int c = 0; c < kNumProfiles; ++c)
            std::printf ("%8d", confusion[r][c]);
        std::printf ("\n");
    }
    return 0;
}
// ---------------------------------------------------------------------------------------------------------------
// Auto-Ride training

constexpr std::size_t kBlock = 512;

struct RideStem
{
    fs::path file;
    CompParams base;         // Smart Learn's settings after testing them on the first 15 s
    CompParams untestedBase; // the same before that test (threshold from the level estimate only)
    float target = 0.0f;     // GR on loud parts Smart Learn aimed for
    SignalFeatures learned;
    std::vector<std::pair<std::size_t, std::array<SignalFeatures, 2>>>
        ticks; // block index it applies from, {400 ms, 2.5 s}
    std::array<std::vector<float>, 5>
        rawDiffs; // calibration: sharpness, density, decay, sub, crest vs learned baseline
};

// Same 90 s excerpt for both passes: starts 30 s in so intros don't dominate.
bool readExcerpt (const fs::path& file, Stereo& a)
{
    if (!readWav (file, a)) return false;
    const std::size_t start = (std::size_t) (30.0 * a.sampleRate), len = (std::size_t) (90.0 * a.sampleRate);
    if (a.left.size() < start + len / 2) return false;
    const std::size_t end = std::min (a.left.size(), start + len);
    a.left = std::vector<float> (a.left.begin() + (long) start, a.left.begin() + (long) end);
    a.right = std::vector<float> (a.right.begin() + (long) start, a.right.begin() + (long) end);
    return true;
}

// Learn on the excerpt's first 15 s of active audio, then record what Auto-Ride sees every 80 ms (like the plug-in).
bool prepareStem (RideStem& st)
{
    Stereo a;
    if (!readExcerpt (st.file, a)) return false;
    FeatureAnalyzer learn;
    learn.prepare (a.sampleRate);
    for (std::size_t pos = 0; pos < a.left.size() && learn.activeLearnFrames() < 1500; pos += kBlock)
        learn.pushSamples (a.left.data() + pos, a.right.data() + pos, std::min (kBlock, a.left.size() - pos));
    if (learn.activeLearnFrames() < 1000) return false; // mostly silent stem (e.g. no vocals here)
    const auto feat = learn.computeLearnFeatures();
    if (!feat.valid) return false;
    auto pred = AiEngine::predictSmartLearn (feat, SourceProfile::Auto, 1.0f, false, false);
    const std::size_t learnLen = std::min (a.left.size(), (std::size_t) (15.0 * a.sampleRate));
    AiEngine::refineOnAudio (pred, 1.0f, false, a.left.data(), a.right.data(), learnLen, a.sampleRate);
    st.base = AiEngine::applyIntensity (pred, 1.0f, false);
    st.target = pred.baseTargetGrDb;
    auto untested = pred;
    untested.thresholdTrimDb = 0.0f;
    st.untestedBase = AiEngine::applyIntensity (untested, 1.0f, false);
    st.learned = pred.learnedFeatures;
    if (!st.learned.valid) return false;

    FeatureAnalyzer fa;
    fa.prepare (a.sampleRate);
    int frames = 0;
    for (std::size_t b = 0, pos = 0; pos < a.left.size(); ++b, pos += kBlock)
    {
        frames += fa.pushSamples (a.left.data() + pos, a.right.data() + pos, std::min (kBlock, a.left.size() - pos));
        if (frames < 8) continue;
        frames = 0;
        const auto sf = fa.computeRecentFeatures (40), pf = fa.computeRecentFeatures (250);
        st.ticks.push_back ({ b + 1, { sf, pf } });
        if (sf.valid && sf.rmsP90Db > -52.0f)
        {
            st.rawDiffs[0].push_back (sf.attackSharpness - st.learned.attackSharpness);
            st.rawDiffs[1].push_back (sf.transientDensity - st.learned.transientDensity);
            st.rawDiffs[2].push_back (st.learned.decayRate - sf.decayRate);
            st.rawDiffs[3].push_back (sf.subEnergyRatio - st.learned.subEnergyRatio);
            st.rawDiffs[4].push_back (sf.crestDb - st.learned.crestDb);
        }
    }
    return true;
}

struct RideScore
{
    float sectionGrSpread = 0, outputSpread = 0;
    bool ok = false;
};

float stddev (const std::vector<float>& v)
{
    if (v.size() < 2) return 0.0f;
    double m = 0, q = 0;
    for (float x : v)
        m += x;
    m /= (double) v.size();
    for (float x : v)
        q += (x - m) * (x - m);
    return (float) std::sqrt (q / (double) v.size());
}

float percentile (std::vector<float> v, float p)
{
    if (v.empty()) return 0.0f;
    const auto k = (std::size_t) std::clamp (p * (float) (v.size() - 1), 0.0f, (float) (v.size() - 1));
    std::nth_element (v.begin(), v.begin() + (long) k, v.end());
    return v[k];
}

// Plays the excerpt through the real compressor. coeffs == nullptr means Auto-Ride off.
RideScore scoreStem (const RideStem& st, const Stereo& a, const model::RideCoeffs* coeffs)
{
    Compressor comp;
    comp.prepare (a.sampleRate);
    comp.setParams (st.base, true);
    AiEngine ai;
    if (coeffs) ai.setRideCoeffs (*coeffs);
    AutoRideOffsets ride{};
    std::size_t t = 0;
    std::array<float, kBlock> l{}, r{};
    std::vector<float> gr, inDb, outDb;
    for (std::size_t b = 0, pos = 0; pos + kBlock <= a.left.size(); ++b, pos += kBlock)
    {
        for (; t < st.ticks.size() && st.ticks[t].first <= b; ++t)
            if (coeffs)
                ride =
                    ai.updateAutoRide (st.ticks[t].second[0], st.ticks[t].second[1], st.base, 1.0f, false, &st.learned);
        comp.setParams (coeffs ? AiEngine::combineWithRide (st.base, ride) : st.base, false);
        std::copy_n (a.left.data() + pos, kBlock, l.data());
        std::copy_n (a.right.data() + pos, kBlock, r.data());
        double ein = 0, eout = 0;
        for (std::size_t i = 0; i < kBlock; ++i)
            ein += 0.5 * (l[i] * l[i] + r[i] * r[i]);
        const auto m = comp.process (l.data(), r.data(), kBlock);
        for (std::size_t i = 0; i < kBlock; ++i)
            eout += 0.5 * (l[i] * l[i] + r[i] * r[i]);
        gr.push_back (m.gainReductionDb);
        inDb.push_back ((float) (10.0 * std::log10 (ein / kBlock + 1e-12)));
        outDb.push_back ((float) (10.0 * std::log10 (eout / kBlock + 1e-12)));
    }

    // (a) compression amount per 3 s section, (b) output level per 400 ms; active audio only, after a 2.5 s warm-up.
    auto windows = [&] (double seconds, auto&& emit)
    {
        const std::size_t w = std::max<std::size_t> (1, (std::size_t) (seconds * a.sampleRate / kBlock));
        const std::size_t warm = (std::size_t) (2.5 * a.sampleRate / kBlock);
        for (std::size_t s = warm; s + w <= gr.size(); s += w)
        {
            double g = 0, eo = 0;
            std::size_t active = 0;
            for (std::size_t i = s; i < s + w; ++i)
                if (inDb[i] > -45.0f)
                {
                    ++active;
                    g += gr[i];
                    eo += std::pow (10.0, outDb[i] / 10.0);
                }
            if (active * 2 >= w)
                emit ((float) (g / (double) active), (float) (10.0 * std::log10 (eo / (double) active)));
        }
    };
    std::vector<float> sectionGr, outLevel;
    windows (3.0, [&] (float g, float) { sectionGr.push_back (g); });
    windows (0.4, [&] (float, float o) { outLevel.push_back (o); });
    RideScore sc;
    sc.ok = sectionGr.size() >= 6 && outLevel.size() >= 40;
    sc.sectionGrSpread = stddev (sectionGr);
    sc.outputSpread = percentile (outLevel, 0.9f) - percentile (outLevel, 0.1f);
    return sc;
}

std::vector<RideStem> listStems (const fs::path& root, const char* split)
{
    std::vector<RideStem> out;
    std::vector<fs::path> songs;
    for (const auto& e : fs::directory_iterator (root / split))
        if (e.is_directory()) songs.push_back (e.path());
    std::sort (songs.begin(), songs.end());
    for (const auto& song : songs)
        for (const char* stem : { "vocals", "drums", "bass", "mixture" })
        {
            RideStem st;
            st.file = song / (std::string (stem) + ".wav");
            out.push_back (std::move (st));
        }
    return out;
}

template <typename Fn>
void parallelFor (std::size_t n, Fn&& fn)
{
    std::atomic<std::size_t> next{ 0 };
    std::vector<std::thread> pool;
    for (unsigned k = 0; k < std::max (1u, std::thread::hardware_concurrency()); ++k)
        pool.emplace_back (
            [&]
            {
                for (std::size_t i; (i = next++) < n;)
                    fn (i);
            });
    for (auto& th : pool)
        th.join();
}

// Relative loss over stems: mean of (spread / spread with Auto-Ride off) for both measures. Off = 1.0, lower is better.
struct Totals
{
    double gr = 0, out = 0;
    int n = 0;
};

std::vector<Totals> scoreConfigs (const std::vector<RideStem>& stems, const std::vector<model::RideCoeffs>& configs,
                                  std::vector<Totals>* absolute = nullptr)
{
    std::vector<Totals> rel (configs.size()), abs (configs.size() + 1);
    std::mutex mx;
    std::atomic<int> done{ 0 };
    parallelFor (stems.size(),
                 [&] (std::size_t i)
                 {
                     Stereo a;
                     if (!readExcerpt (stems[i].file, a)) return;
                     const auto off = scoreStem (stems[i], a, nullptr);
                     if (!off.ok || off.sectionGrSpread < 0.05f || off.outputSpread < 0.5f) return;
                     std::vector<RideScore> s;
                     for (const auto& c : configs)
                         s.push_back (scoreStem (stems[i], a, &c));
                     const std::lock_guard<std::mutex> lk (mx);
                     for (std::size_t c = 0; c < configs.size(); ++c)
                     {
                         rel[c].gr += s[c].sectionGrSpread / off.sectionGrSpread;
                         rel[c].out += s[c].outputSpread / off.outputSpread;
                         ++rel[c].n;
                         abs[c + 1].gr += s[c].sectionGrSpread;
                         abs[c + 1].out += s[c].outputSpread;
                         ++abs[c + 1].n;
                     }
                     abs[0].gr += off.sectionGrSpread;
                     abs[0].out += off.outputSpread;
                     ++abs[0].n;
                     if (++done % 40 == 0)
                     {
                         std::printf ("  %d stems scored\n", done.load());
                         std::fflush (stdout);
                     }
                 });
    if (absolute) *absolute = abs;
    return rel;
}

double loss (const Totals& t) { return t.n ? 0.5 * (t.gr + t.out) / t.n : 1e9; }

// Does testing the settings on the 15 s Learn heard make the rest of the song get the compression Learn aimed for?
int learnCheck (const fs::path& root)
{
    for (const char* split : { "train", "test" })
    {
        auto stems = listStems (root, split);
        std::vector<std::array<float, 3>> res (stems.size(), { -1.0f, 0.0f, 0.0f });
        parallelFor (stems.size(),
                     [&] (std::size_t i)
                     {
                         if (!prepareStem (stems[i])) return;
                         Stereo a;
                         if (!readExcerpt (stems[i].file, a)) return;
                         const auto skip = (std::size_t) (15.0 * a.sampleRate);
                         if (a.left.size() < skip + (std::size_t) (20.0 * a.sampleRate)) return;
                         const std::size_t n = a.left.size() - skip;
                         res[i] = { stems[i].target,
                                    AiEngine::measureGrDb (stems[i].untestedBase, a.left.data() + skip,
                                                           a.right.data() + skip, n, a.sampleRate),
                                    AiEngine::measureGrDb (stems[i].base, a.left.data() + skip, a.right.data() + skip,
                                                           n, a.sampleRate) };
                     });
        double errBefore = 0, errAfter = 0;
        int count = 0, closeBefore = 0, closeAfter = 0;
        for (const auto& r : res)
        {
            if (r[0] < 0.0f) continue;
            ++count;
            errBefore += std::fabs (r[1] - r[0]);
            errAfter += std::fabs (r[2] - r[0]);
            closeBefore += std::fabs (r[1] - r[0]) <= 1.0f;
            closeAfter += std::fabs (r[2] - r[0]) <= 1.0f;
        }
        if (count == 0) continue;
        std::printf ("%s (%d stems), rest of the song after the 15 s Learn heard:\n"
                     "  level estimate only:  off target by %.2f dB on average, within 1 dB on %.0f%% of stems\n"
                     "  tested on the audio:  off target by %.2f dB on average, within 1 dB on %.0f%% of stems\n",
                     split, count, errBefore / count, 100.0 * closeBefore / count, errAfter / count,
                     100.0 * closeAfter / count);
    }
    return 0;
}

int rideTrain (const fs::path& root, const fs::path& header)
{
    std::setvbuf (stdout, nullptr, _IOLBF, 0);
    auto prepare = [&] (const char* split)
    {
        auto stems = listStems (root, split);
        std::vector<char> ok (stems.size(), 0);
        parallelFor (stems.size(), [&] (std::size_t i) { ok[i] = prepareStem (stems[i]); });
        std::vector<RideStem> kept;
        for (std::size_t i = 0; i < stems.size(); ++i)
            if (ok[i]) kept.push_back (std::move (stems[i]));
        std::printf ("%s: %zu usable stems\n", split, kept.size());
        return kept;
    };
    const auto train = prepare ("train");

    // 1. Calibrate the transient / sustain detectors: a 95th-percentile difference on real music = "much more".
    model::RideCoeffs base = model::kRide;
    {
        std::array<std::vector<float>, 5> all;
        for (const auto& st : train)
            for (int k = 0; k < 5; ++k)
                for (float v : st.rawDiffs[(std::size_t) k])
                    all[(std::size_t) k].push_back (std::fabs (v));
        float* norms[]{ &base.sharpNorm, &base.transNorm, &base.decayNorm, &base.subNorm, &base.crestNorm };
        for (int k = 0; k < 5; ++k)
            *norms[k] = std::max (1.0e-3f, percentile (all[(std::size_t) k], 0.95f));
        std::printf ("calibrated: sharp %.3f  density %.3f  decay %.3f  sub %.4f  crest %.2f  (current: %.3f %.3f %.3f "
                     "%.4f %.2f)\n",
                     base.sharpNorm, base.transNorm, base.decayNorm, base.subNorm, base.crestNorm,
                     model::kRide.sharpNorm, model::kRide.transNorm, model::kRide.decayNorm, model::kRide.subNorm,
                     model::kRide.crestNorm);
    }

    // 2. Grid-search the threshold rider on the train songs.
    std::vector<model::RideCoeffs> grid{ model::kRide };
    // Round 2 (round 1 searched drift 0..1, burst -0.1..0.5, smooth 0.6..0.88 and picked 0.42 / -0.1 / 0.88):
    // widen past the edges round 1 hit and add the ratio rider.
    for (float d : { 0.3f, 0.42f, 0.55f })
        for (float bu : { -0.3f, -0.2f, -0.1f })
            for (float sm : { 0.88f, 0.94f })
                for (float rg : { 0.0f, 0.15f, 0.3f })
                {
                    auto c = base;
                    c.driftGain = d;
                    c.burstGain = bu;
                    c.smooth = sm;
                    c.ratioGain = rg;
                    grid.push_back (c);
                }
    std::printf ("scoring %zu settings on train...\n", grid.size());
    const auto rel = scoreConfigs (train, grid);
    std::size_t best = 1;
    for (std::size_t c = 1; c < grid.size(); ++c)
        if (loss (rel[c]) < loss (rel[best])) best = c;
    const auto& b = grid[best];
    std::printf ("train loss (1.00 = Auto-Ride off): current %.3f, best %.3f (drift %.2f, burst %.2f, smooth %.2f, "
                 "ratio %.2f)\n",
                 loss (rel[0]), loss (rel[best]), b.driftGain, b.burstGain, b.smooth, b.ratioGain);

    // 3. Held-out check on the test songs.
    const auto test = prepare ("test");
    std::vector<Totals> abs;
    const auto relTest = scoreConfigs (test, { model::kRide, b }, &abs);
    std::printf ("test songs (%d stems):            section GR spread   output spread   loss\n", abs[0].n);
    const char* names[]{ "Auto-Ride off", "current", "trained" };
    for (int c = 0; c < 3; ++c)
    {
        const int denom = std::max (1, abs[(std::size_t) c].n);
        std::printf ("  %-14s                 %5.2f dB          %5.2f dB      %.3f\n", names[c],
                     abs[(std::size_t) c].gr / denom, abs[(std::size_t) c].out / denom,
                     c == 0 ? 1.0 : loss (relTest[(std::size_t) c - 1]));
    }

    std::ofstream h (header);
    h << "#pragma once\n// Auto-Ride coefficients, tuned on real music by `justcomp_features ride-train` (MUSDB18-HQ, "
      << train.size() << " train stems).\n// Held-out test loss " << loss (relTest[1]) << " (previous "
      << loss (relTest[0]) << ", 1.0 = Auto-Ride off; mean of section-GR and output spread ratios).\n\n"
      << "namespace justcomp::model\n{\nstruct RideCoeffs\n{\n"
      << "    float driftGain;  // threshold follows section level vs the learned / expected level (dB per dB)\n"
      << "    float burstGain;  // extra compression on short bursts above the 2.5 s phrase level (dB per dB)\n"
      << "    float smooth;     // one-pole smoothing per 80 ms update (0 = instant, 1 = frozen)\n"
      << "    float sharpNorm;  // attack-sharpness difference that counts as \"much more transient\"\n"
      << "    float transNorm;  // onset-density difference that counts as \"much more transient\"\n"
      << "    float decayNorm;  // decay-rate difference that counts as \"much more sustained\"\n"
      << "    float subNorm;    // sub-energy-ratio difference that counts as \"much more sustained\"\n"
      << "    float ratioGain;  // ratio rises by this fraction when a passage is \"much more dynamic\" (crest) than "
         "the baseline\n"
      << "    float crestNorm;  // crest-factor difference (dB) that counts as \"much more dynamic\"\n"
      << "};\n\ninline constexpr RideCoeffs kRide { " << b.driftGain << "f, " << b.burstGain << "f, " << b.smooth
      << "f, " << b.sharpNorm << "f, " << b.transNorm << "f, " << b.decayNorm << "f, " << b.subNorm << "f, "
      << b.ratioGain << "f, " << b.crestNorm << "f };\n"
      << "} // namespace justcomp::model\n";
    std::printf ("wrote %s\n", header.string().c_str());
    return 0;
}
// ---------------------------------------------------------------------------------------------------------------
// Slakh2100 (more instruments)

// Slakh inst_class -> justComp profile label (Vocal 0, Drums 1, Bass 2, Bus 3 come from MUSDB18-HQ).
int slakhLabel (const std::string& instClass)
{
    if (instClass == "Drums") return 1;
    if (instClass == "Bass") return 2;
    if (instClass == "Guitar") return 4;
    if (instClass == "Piano" || instClass == "Chromatic Percussion") return 5;
    if (instClass == "Synth Lead") return 6;
    if (instClass == "Strings" || instClass == "Strings (continued)") return 7;
    if (instClass == "Brass") return 8;
    if (instClass == "Organ") return 9;
    if (instClass == "Synth Pad") return 10;
    if (instClass == "Reed" || instClass == "Pipe") return 11;
    return -1; // sound effects, ethnic, percussive: no profile
}

// stem name (S00..) -> inst_class, from a Slakh metadata.yaml (only rendered stems).
std::map<std::string, std::string> readSlakhMeta (const fs::path& yaml)
{
    std::map<std::string, std::string> out;
    std::ifstream in (yaml);
    if (!in) return out;
    try
    {
        const auto stems = YAML::Load (in)["stems"];
        if (!stems || !stems.IsMap()) return out;
        for (const auto& entry : stems)
        {
            const auto& meta = entry.second;
            if (!meta.IsMap() || !meta["audio_rendered"].as<bool> (false)) continue;
            if (auto cls = meta["inst_class"].as<std::string> (std::string{}); !cls.empty())
                out.emplace (entry.first.as<std::string>(), std::move (cls));
        }
    }
    catch (const YAML::Exception& e)
    {
        std::fprintf (stderr, "Invalid Slakh metadata %s: %s\n", yaml.string().c_str(), e.what());
        return {};
    }
    return out;
}

int extractSlakh (const fs::path& audioRoot, const fs::path& metaRoot, const fs::path& outCsv)
{
    struct Job
    {
        std::string split, track, stem;
        int label;
        fs::path flac;
    };
    std::vector<Job> jobs;
    for (const char* dirName : { "train", "validation", "test" })
    {
        const auto dir = audioRoot / dirName;
        if (!fs::is_directory (dir)) continue;
        for (const auto& track : fs::directory_iterator (dir))
        {
            const auto meta = readSlakhMeta (metaRoot / dirName / track.path().filename() / "metadata.yaml");
            for (const auto& f : fs::directory_iterator (track.path() / "stems"))
            {
                const auto it = meta.find (f.path().stem().string());
                const int label = it == meta.end() ? -1 : slakhLabel (it->second);
                if (label >= 0 && f.path().extension() == ".flac")
                    jobs.push_back ({ std::string (dirName) == "test" ? "test" : "train",
                                      track.path().filename().string(), f.path().stem().string(), label, f.path() });
            }
        }
    }
    std::printf ("%zu labelled stems\n", jobs.size());

    std::ofstream out (outCsv);
    out << "split,song,stem,label,window_s";
    for (std::size_t i = 0; i < SignalFeatures::kDim; ++i)
        out << ",f" << i;
    out << "\n";
    std::mutex mx;
    std::atomic<int> done{ 0 }, rows{ 0 };
    parallelFor (jobs.size(),
                 [&] (std::size_t i)
                 {
                     const auto& j = jobs[i];
                     Stereo audio;
                     if (readFlac (j.flac, audio))
                     {
                         const auto lines = windowRows (
                             audio, featurePrefix (j.split, "slakh_" + j.track, j.stem, j.label),
                             6);
                         const std::lock_guard<std::mutex> lk (mx);
                         for (const auto& l : lines)
                             out << l << "\n";
                         rows += (int) lines.size();
                     }
                     if (++done % 500 == 0)
                     {
                         std::printf ("  %d / %zu stems, %d rows\n", done.load(), jobs.size(), rows.load());
                         std::fflush (stdout);
                     }
                 });
    std::printf ("wrote %d rows to %s\n", rows.load(), outCsv.string().c_str());
    return 0;
}
} // namespace

int main (int argc, char** argv)
{
    CLI::App app{ "Extract training features and evaluate Smart Learn", "justcomp_features" };
    app.require_subcommand (1);
    std::string input, output, metadata, other, split = "test", rideHeader = "src/core/RideWeights.h";

    auto& extractCmd = *app.add_subcommand ("extract", "Extract MUSDB18-HQ features");
    extractCmd.add_option ("musdb18hq_root", input)->required();
    extractCmd.add_option ("out.csv", output)->required();
    extractCmd.add_option ("other", other)->check (CLI::IsMember ({ "other" }));
    auto& evalCmd = *app.add_subcommand ("eval", "Measure classifier accuracy");
    evalCmd.add_option ("features.csv", input)->required();
    evalCmd.add_option ("split", split);
    auto& slakh = *app.add_subcommand ("extract-slakh", "Extract labelled Slakh features");
    slakh.add_option ("slakh_root", input)->required();
    slakh.add_option ("metadata_root", metadata)->required();
    slakh.add_option ("out.csv", output)->required();
    auto& learn = *app.add_subcommand ("learn-check", "Check Smart Learn on stems");
    learn.add_option ("musdb18hq_root", input)->required();
    auto& ride = *app.add_subcommand ("ride-train", "Tune Auto-Ride on stems");
    ride.add_option ("musdb18hq_root", input)->required();
    ride.add_option ("out_header", rideHeader);

    try { app.parse (argc, app.ensure_utf8 (argv)); }
    catch (const CLI::ParseError& e) { return app.exit (e) == 0 ? 0 : 2; }

    const auto pathFromUtf8 = [] (const std::string& arg) { return fs::path (std::u8string (arg.begin(), arg.end())); };
    const auto root = pathFromUtf8 (input);
    if (extractCmd.parsed()) return extract (root, pathFromUtf8 (output), !other.empty());
    if (evalCmd.parsed()) return eval (root, split);
    if (slakh.parsed()) return extractSlakh (root, pathFromUtf8 (metadata), pathFromUtf8 (output));
    if (learn.parsed()) return learnCheck (root);
    return rideTrain (root, pathFromUtf8 (rideHeader));
}
