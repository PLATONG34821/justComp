# justComp

AI-assisted studio compressor plug-in (**VST3**, **AU**, **LV2**, and **Standalone**) built with **JUCE 8** and **C++20**, styled in the dark automotive-dashboard interface of sibling project `justStem`.

## Highlights (v0.2)

- **Option A — 15-Second Smart Learn:** Listens to 15 s of playing audio (pauses don't count; **Finish** early after 3 s), analyzes it (or an **External Sidechain** trigger) via a lock-free analyzer FIFO, classifies the source (`Vocal / Drums / Bass / Bus`), and configures **18 DSP parameters** (**Threshold, Ratio, Attack, Release, Knee, Hold, Range, RMS Mix & Length, Sidechain HPF + Slope, Sidechain LPF, Sidechain High Shelf, Character Style, Lookahead, Stereo Link %, Soft Clipper, and Oversampling**) while resetting leftover preset bands cleanly. Includes **Smart Ducking** when `Ext SC` is active.
- **Option C — Live Auto-Ride:** Continuously compares a 400 ms short-term window against the learned 15 s track baseline (or a 2.5 s phrase window when unlearned) on a background thread, smoothly riding threshold, transient attack/release ballistics, and sidechain HPF while freezing immediately on silence.
- **Pro DSP Audio Engine:**
  - **4 Character Topologies:** `Clean` (mastering/bus), `VCA` (punchy console snap + odd-order warmth), `Opto` (dual-stage T4B optical LDR memory + 2nd-order tube warmth), and `FET` (ultra-fast 1176-style grab & ratio bite).
  - **True PDC Lookahead (`0–20 ms`)** + **Linear-Phase Halfband Oversampling (`1x / 2x / 4x / 8x / 16x`)** with exact integer DAW latency reporting (0 / 15 / 23 / 27 / 29 samples).
  - **Continuous Stereo Link (`0% Dual-Mono .. 100% Stereo`)**, **External Sidechain Bus**, **Oversampled `tanh` Soft Clipper**, and **Closed-Loop Real-Time ITU-R BS.1770-4 LUFS Loudness Matcher**.
- **v0.3 Detector & Workflow:**
  - **5 Modes:** `Compress`, `Expand` (downward expander / gate), `Upward` (lifts quiet detail, noise-floor protected), `Inflate` (upward expansion: pushes peaks up for punch) and `Shape` (compresses above + lifts below threshold), with **Hold (0–500 ms)**, **Range (0–48 dB)** and **Floor** (noise floor Upward never lifts).
  - **Detector:** **RMS Mix** blends a 1–300 ms RMS window into the style's detector; **SC Gain** (±24 dB) trims the detector input.
  - **Sidechain EQ (5 bands):** HPF + LPF (12 / 24 / 48 dB/oct Butterworth), two bells (±18 dB, Q 0.3–8) and a high shelf, edited in the live **SC EQ spectrum view** (pre/post-EQ detector spectrum; drag nodes, wheel = Q / slope, double-click = off), plus **L/R or Mid/Side** detection & processing.
  - **Listen modes:** `Output`, `Delta` (hear only what is changed — nulls exactly against the output) and `SC` (hear the filtered detector).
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
python3 scripts/train_model.py --data data/features.csv                # retrain -> src/core/ModelWeights.h
```

`data/` is git-ignored: the audio is never committed, only the trained weights. MUSDB18-HQ is licensed for
non-commercial use only; if you redistribute justComp commercially, retrain on data whose license allows it.
The settings predictor still learns hand-written engineering rules (`rule_targets()` in `scripts/train_model.py`),
now evaluated on real measured features rather than invented ones.
