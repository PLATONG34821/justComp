# justComp

AI-assisted studio compressor plug-in (**VST3**, **AU**, **LV2**, and **Standalone**) built with **JUCE 8** and **C++20**, styled in the dark automotive-dashboard interface of sibling project `justStem`.

## Highlights (v0.2)

- **Option A — 15-Second Smart Learn:** Listens to 15 s of playing audio (pauses don't count; **Finish** early after 3 s), analyzes it (or an **External Sidechain** trigger) via a lock-free analyzer FIFO, classifies the source (`Vocal / Drums / Bass / Bus / Guitar / Keys / Synth / Strings / Horns`), and configures **21 DSP parameters** (**Threshold, Ratio, Attack, Release, Auto-Release, Feedback, Spectral, Knee, Hold, Range, RMS Mix & Length, Sidechain HPF + Slope, Sidechain LPF, Sidechain High Shelf, Character Style, Lookahead, Stereo Link %, Soft Clipper, and Oversampling**) while resetting leftover preset bands cleanly. Includes **Smart Ducking** when `Ext SC` is active.
- **Option C — Live Auto-Ride:** Continuously compares a 400 ms short-term window against the learned 15 s track baseline (or a 2.5 s phrase window when unlearned) on a background thread, smoothly riding threshold, transient attack/release ballistics, and sidechain HPF while freezing immediately on silence.
- **Pro DSP Audio Engine:**
  - **4 Character Topologies + True Feedback:** `Clean` (mastering/bus), `VCA` (punchy console snap + odd-order warmth), `Opto` (dual-stage T4B optical LDR memory + 2nd-order tube warmth), and `FET` (ultra-fast 1176-style grab & ratio bite), with switchable **Feed-Forward / Feedback** detection and **Program-Dependent Auto-Release**.
  - **Zero-Latency 4-Band Spectral Taming:** Complementary TPT crossover dynamically tames poking resonances, sibilance, and mud without FFT latency or transient smear.
  - **True PDC Lookahead (`0–20 ms`)** + **Linear-Phase FIR or 0-Latency Minimum-Phase IIR Oversampling (`1x / 2x / 4x / 8x / 16x`)** + **1st-Order ADAA** on saturation and the `tanh` **Soft Clipper**.
  - **Stereo / M-S / Mid-Only / Side-Only Routing**, **Continuous Stereo Link (`0–100%`)**, **External Sidechain Bus**, and **Closed-Loop Real-Time ITU-R BS.1770-4 LUFS Loudness Matcher**.
- **v0.3 Detector & Studio Workflow:**
  - **5 Modes:** `Compress`, `Expand` (downward expander / gate), `Upward` (lifts quiet detail, noise-floor protected), `Inflate` (upward expansion: pushes peaks up for punch) and `Shape` (compresses above + lifts below threshold), with **Hold (0–500 ms)**, **Range (0–48 dB)** and **Floor** (noise floor Upward never lifts).
  - **Detector:** **RMS Mix** blends a 1–300 ms RMS window into the style's detector; **SC Gain** (±24 dB) trims the detector input.
  - **Sidechain EQ (5 bands):** HPF + LPF (12 / 24 / 48 dB/oct Butterworth), two bells (±18 dB, Q 0.3–8) and a high shelf, edited in the live **SC EQ spectrum view** (pre/post-EQ detector spectrum; drag nodes, wheel = Q / slope, double-click = off), plus **L/R, M/S, Mid Only, or Side Only** detection & processing.
  - **Listen & Compare:** `Output`, `Delta` (hear only what is changed — nulls exactly against the output) and `SC` (hear the filtered detector), plus top-bar **Undo / Redo** and **A/B + Copy** comparison slots.
  - **Presets:** 13 factory presets exposed as host programs, plus user `.jcpreset` files (`~/Library/Audio/Presets/justComp`).

## Building & Testing

```sh
# Optional: re-train embedded neural weights -> src/core/ModelWeights.h
python3 scripts/train_model.py

# Configure & build (installs VST3 & AU into ~/Library/Audio/Plug-Ins/ on macOS)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build

# Run deterministic DSP + AI self-tests (incl. CPU benchmark), UI screenshot tests, and macOS AU validation
./build/justcomp_selftest
./build/justcomp_uitest_artefacts/Release/justcomp_uitest docs/screenshots
auval -v aufx Jc01 Jcmp

# Plug-in validation (https://github.com/Tracktion/pluginval) — passes strictness 10 incl. GUI tests
pluginval --strictness-level 10 --validate ~/Library/Audio/Plug-Ins/VST3/justComp.vst3
```

CI (`.github/workflows/build.yml`) builds macOS / Windows / Linux, runs the self-test and pluginval on every push.

## Training the Smart Learn model on real audio

The source detector (Vocal / Drums / Bass / Bus) is trained on real, labelled stems from
[MUSDB18-HQ](https://zenodo.org/records/3338373) (Rafii et al., 2019), using the same analyzer Smart Learn runs
inside the plug-in, and scored on songs it never saw during training:

```sh
cmake --build build --target justcomp_features
./build/justcomp_features extract data/musdb18hq data/features.csv   # stems -> Smart Learn features
./build/justcomp_features eval data/features.csv test                  # score the model built into the plug-in
python3 scripts/train_model.py --data data/features.csv data/slakh_features.csv   # retrain -> src/core/ModelWeights.h
```

**More instruments** come from [Slakh2100](https://zenodo.org/records/4599666) (Manilow et al., 2019, CC BY 4.0):
17,918 rendered guitar, keys, synth, strings, horns, drums and bass stems, labelled from each track's `metadata.yaml`
(`data/slakh/fetch.sh` downloads the 104 GB archive, `fetch_meta.sh` the labels; FLAC is decoded with macOS `afconvert`):

```sh
./build/justcomp_features extract-slakh data/slakh/slakh2100_flac_redux data/slakh/meta data/slakh_features.csv
./build/justcomp_features extract data/musdb18hq data/musdb_other.csv other   # real-recording check (unlabelled)
./build/justcomp_features eval data/musdb_other.csv test
```

The detector looks at 26 numbers per window: 14 about level, punch and coarse spectrum, plus 12 about tone (the share
of each of 8 octave bands, how fast that shape changes, zero-crossing rate and its spread, and level wobble around a
250 ms average). The tone numbers are what tell a voice from a violin or a trumpet:

| held-out test songs | 14 numbers | 26 numbers |
|---|---|---|
| all 9 sources, both datasets | 80.4 % | **88.8 %** |
| MUSDB18-HQ (real recordings: vocals, drums, bass, mix) | 88.3 % | **92.1 %** |
| real vocals recognised as Vocal | 85 % | **96 %** |
| Slakh2100 (rendered instruments) | 75.2 % | **86.7 %** |
| real "other" stems mistaken for a voice | 15.7 % | **5.7 %** |

Slakh's instruments are rendered from MIDI, dry and in mono, so they don't sound exactly like recordings. Training
randomises stereo width and level so neither can give the dataset away. On MUSDB's unlabelled "other" stems (real
guitars, keys and synths, often several at once) it answers a single instrument 37 % of the time and Bus 54 %.
Pick the Source by hand when it guesses wrong.

`data/` is git-ignored: the audio is never committed, only the trained weights. MUSDB18-HQ is licensed for
non-commercial use only; if you redistribute justComp commercially, retrain on data whose license allows it.
The settings predictor still learns hand-written engineering rules (`rule_targets()` in `scripts/train_model.py`),
now evaluated on real measured features rather than invented ones.

**Auto-Ride** is tuned on the same songs: for each stem Smart Learn runs, then the real compressor plays a 90 s
excerpt with Auto-Ride, and every candidate setting is scored on how evenly sections are compressed and how even the
output level stays (both relative to Auto-Ride off). The best setting is checked on the test songs and written to
`src/core/RideWeights.h` (two rounds, ~75 and ~45 min on 10 cores; round 2 added the ratio rider):

```sh
./build/justcomp_features ride-train data/musdb18hq      # -> src/core/RideWeights.h
```

| test songs (194 stems) | section GR spread | output spread | score (1.0 = off) |
|---|---|---|---|
| Auto-Ride off       | 0.89 dB | 5.23 dB | 1.000 |
| round 1             | 0.70 dB | 5.68 dB | 0.972 |
| round 2 (shipped)   | 0.67 dB | 5.68 dB | 0.961 |

Auto-Ride rides threshold, attack, release, SC HPF and ratio in every mode; the burst clamp and makeup follow only
in Compress / Shape, where the loud parts are the ones being turned down.

**Tested on your audio.** Smart Learn keeps the 15 s it heard and plays it through the real compressor, nudging the
threshold until loud parts get the compression it aimed for, then explains its choice in one line on the AI page.
Checked on the rest of each MUSDB18-HQ test song (the part Learn never heard):

```sh
./build/justcomp_features learn-check data/musdb18hq
```

| 199 test stems | average miss | within 1 dB of target |
|---|---|---|
| level estimate only | 1.70 dB | 35 % |
| tested on the audio | 1.14 dB | 68 % |

**Match Reference** (AI page) analyses a song you pick and sets the compression so your learned audio gets the same
loud-to-quiet spread. **Warnings** in the readout strip flag clipping, heavy squashing or bass pumping, with a
one-click fix.