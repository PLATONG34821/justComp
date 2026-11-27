// justcomp_features: turns real multitrack stems into Smart Learn training data, and scores the built-in model.
//
//   justcomp_features extract <musdb18hq_root> <out.csv>
//       For every song in <root>/train and <root>/test, runs vocals / drums / bass / mixture through the same
//       FeatureAnalyzer Smart Learn uses, cutting each stem into windows of active (non-silent) audio exactly like
//       Learn does (5 s and 15 s windows), and writes one CSV row per window:
//       split,song,stem,label,window_s,f0..f13
//   justcomp_features eval <features.csv> [split]
//       Classifies every row of `split` (default "test") with the model compiled into this build and prints
//       accuracy and a confusion matrix.
//
// Labels: 0 Vocal, 1 Drums, 2 Bass, 3 Bus (= full mixture). The "other" stem has no matching class and is skipped.
#include "../src/core/AiEngine.h"
#include "../src/core/Analyzer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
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
    std::ifstream in (path, std::ios::binary);
    if (! in) return false;
    char riff[12];
    if (! in.read (riff, 12) || std::memcmp (riff, "RIFF", 4) != 0 || std::memcmp (riff + 8, "WAVE", 4) != 0)
        return false;

    std::uint16_t format = 0, channels = 0, bits = 0;
    std::uint32_t rate = 0;
    while (in)
    {
        char id[4];
        std::uint32_t size = 0;
        if (! in.read (id, 4) || ! in.read (reinterpret_cast<char*> (&size), 4))
            return false;
        if (std::memcmp (id, "fmt ", 4) == 0)
        {
            std::vector<char> fmt (size);
            in.read (fmt.data(), size);
            std::memcpy (&format, fmt.data(), 2);
            std::memcpy (&channels, fmt.data() + 2, 2);
            std::memcpy (&rate, fmt.data() + 4, 4);
            std::memcpy (&bits, fmt.data() + 14, 2);
            if (format == 0xFFFE && size >= 26) // WAVE_FORMAT_EXTENSIBLE: real format is the sub-format's first 2 bytes
                std::memcpy (&format, fmt.data() + 24, 2);
        }
        else if (std::memcmp (id, "data", 4) == 0)
        {
            if (channels < 1 || channels > 2 || rate == 0 || ! (format == 1 || format == 3))
                return false;
            const int bytesPer = bits / 8;
            const std::size_t frames = size / (std::size_t) (bytesPer * channels);
            std::vector<unsigned char> raw (size);
            in.read (reinterpret_cast<char*> (raw.data()), size);
            out.sampleRate = rate;
            out.left.resize (frames);
            out.right.resize (frames);
            auto sample = [&] (std::size_t idx) -> float {
                const unsigned char* p = raw.data() + idx * (std::size_t) bytesPer;
                if (format == 3 && bits == 32) { float f; std::memcpy (&f, p, 4); return f; }
                if (bits == 16) { std::int16_t v; std::memcpy (&v, p, 2); return (float) v / 32768.0f; }
                if (bits == 24) { std::int32_t v = (p[0] << 8) | (p[1] << 16) | (p[2] << 24); return (float) (v >> 8) / 8388608.0f; }
                if (bits == 32) { std::int32_t v; std::memcpy (&v, p, 4); return (float) ((double) v / 2147483648.0); }
                return 0.0f;
            };
            for (std::size_t f = 0; f < frames; ++f)
            {
                out.left[f] = sample (f * channels);
                out.right[f] = sample (f * channels + (channels - 1));
            }
            return true;
        }
        else
        {
            in.seekg (size + (size & 1), std::ios::cur);
        }
    }
    return false;
}

int extract (const fs::path& root, const fs::path& outCsv)
{
    std::ofstream out (outCsv);
    out << "split,song,stem,label,window_s";
    for (std::size_t i = 0; i < SignalFeatures::kDim; ++i) out << ",f" << i;
    out << "\n";

    const std::pair<const char*, int> stems[] { { "vocals", 0 }, { "drums", 1 }, { "bass", 2 }, { "mixture", 3 } };
    const int windows[] { 500, 1500 }; // 5 s and 15 s of active audio (Finish early / full Learn)
    int rows = 0;

    for (const char* split : { "train", "test" })
    {
        const auto dir = root / split;
        if (! fs::is_directory (dir)) { std::fprintf (stderr, "missing %s\n", dir.string().c_str()); return 1; }
        std::vector<fs::path> songs;
        for (const auto& e : fs::directory_iterator (dir))
            if (e.is_directory()) songs.push_back (e.path());
        std::sort (songs.begin(), songs.end());

        for (const auto& song : songs)
        {
            for (auto [stem, label] : stems)
            {
                Stereo audio;
                if (! readWav (song / (std::string (stem) + ".wav"), audio))
                {
                    std::fprintf (stderr, "skip %s/%s.wav\n", song.filename().string().c_str(), stem);
                    continue;
                }
                for (int windowFrames : windows)
                {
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
                                out << split << ',' << '"' << song.filename().string() << '"' << ',' << stem << ','
                                    << label << ',' << windowFrames / 100;
                                for (float v : f.toVector()) out << ',' << v;
                                out << "\n";
                                ++rows;
                            }
                            fa.resetLearn();
                        }
                    }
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
    std::string line;
    std::getline (in, line); // header
    int confusion[4][4] {};
    std::map<int, std::array<int, 2>> byWindow; // window_s -> {correct, total}
    int total = 0, correct = 0;

    while (std::getline (in, line))
    {
        // split,"song",stem,label,window_s,f0..f13  (song is quoted and may contain commas)
        const auto q1 = line.find ('"'), q2 = line.find ('"', q1 + 1);
        const std::string split = line.substr (0, q1 - 1);
        if (split != wantSplit) continue;
        std::stringstream rest (line.substr (q2 + 2));
        std::string tok;
        std::getline (rest, tok, ','); // stem
        std::getline (rest, tok, ','); const int label = std::stoi (tok);
        std::getline (rest, tok, ','); const int windowS = std::stoi (tok);
        std::array<float, SignalFeatures::kDim> v {};
        for (auto& x : v) { std::getline (rest, tok, ','); x = std::stof (tok); }

        SignalFeatures f;
        f.lufsIntegrated = v[0]; f.peakDb = v[1]; f.rmsP90Db = v[2]; f.rmsP50Db = v[3]; f.rmsP10Db = v[4];
        f.crestDb = v[5]; f.dynamicSpreadDb = v[6]; f.transientDensity = v[7]; f.attackSharpness = v[8];
        f.decayRate = v[9]; f.subEnergyRatio = v[10]; f.midEnergyRatio = v[11]; f.highEnergyRatio = v[12];
        f.stereoWidth = v[13]; f.valid = true;

        SourceProfile top {};
        float conf = 0.0f;
        AiEngine::classify (f, top, conf);
        const int pred = (int) top - 1;
        ++confusion[label][pred];
        ++total;
        auto& w = byWindow[windowS];
        ++w[1];
        if (pred == label) { ++correct; ++w[0]; }
    }

    if (total == 0) { std::fprintf (stderr, "no rows for split '%s'\n", wantSplit.c_str()); return 1; }
    std::printf ("accuracy on '%s': %.1f%% (%d / %d)\n", wantSplit.c_str(), 100.0 * correct / total, correct, total);
    for (auto& [w, c] : byWindow)
        std::printf ("  %2d s windows: %.1f%% (%d / %d)\n", w, 100.0 * c[0] / c[1], c[0], c[1]);
    const char* names[4] { "Vocal", "Drums", "Bass", "Bus" };
    std::printf ("confusion (rows = truth, cols = predicted):\n        ");
    for (auto* n : names) std::printf ("%7s", n);
    std::printf ("\n");
    for (int r = 0; r < 4; ++r)
    {
        std::printf ("  %-6s", names[r]);
        for (int c = 0; c < 4; ++c) std::printf ("%7d", confusion[r][c]);
        std::printf ("\n");
    }
    return 0;
}
} // namespace

int main (int argc, char** argv)
{
    if (argc >= 4 && std::string (argv[1]) == "extract")
        return extract (argv[2], argv[3]);
    if (argc >= 3 && std::string (argv[1]) == "eval")
        return eval (argv[2], argc >= 4 ? argv[3] : "test");
    std::fprintf (stderr, "usage:\n  justcomp_features extract <musdb18hq_root> <out.csv>\n  justcomp_features eval <features.csv> [split]\n");
    return 2;
}
