# Developing justComp

## Building

**Prerequisites:**
- **CMake ≥ 3.28**, **Ninja**, and a **C++20** compiler
- **macOS:** Xcode Command Line Tools (`xcode-select --install`) and Ninja (`brew install ninja`)
- **Windows:** Visual Studio 2022 with C++ Desktop tools (run from an x64 Developer Command Prompt)
- **Linux:** GCC or Clang, `libcurl4-openssl-dev`, `xvfb` (for headless UI/host tests), and JUCE X11/ALSA/JACK/OpenGL/FreeType/Fontconfig packages (see [`.github/workflows/build.yml`](../.github/workflows/build.yml))

CMake automatically fetches pinned **JUCE 8.0.15** and verifies its SHA-256 hash. Smart Learn and Auto-Ride weights are compiled directly into `src/core/ModelWeights.h` and `src/core/RideWeights.h`, so Python is not required to build the plug-in.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Pass `-DJUSTCOMP_INSTALL_PLUGINS=OFF` to skip copying built plug-ins into your user plug-in folders:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DJUSTCOMP_INSTALL_PLUGINS=OFF
cmake --build build
```

The linear-phase FIR uses JUCE SIMD where supported, with a scalar fallback. Configure with
`-DJUSTCOMP_USE_SIMD_FIR=OFF` to select the scalar implementation explicitly.

**Build outputs (`0.0.2`):**
- **VST3 (all platforms):** `build/justComp_artefacts/Release/VST3/justComp.vst3`
- **AU (macOS):** `build/justComp_artefacts/Release/AU/justComp.component`
- **Developer tools:** `build/justcomp_selftest`, `build/justcomp_features`, `build/justcomp_uitest_artefacts/Release/justcomp_uitest`, `build/justcomp_host_test_artefacts/Release/justcomp_host_test`

When `JUSTCOMP_INSTALL_PLUGINS=ON` (default), macOS builds are ad-hoc signed and installed to `~/Library/Audio/Plug-Ins/VST3/` and `~/Library/Audio/Plug-Ins/Components/`, and Linux builds are installed to `~/.vst3/`. On Windows, copy `justComp.vst3` to `C:\Program Files\Common Files\VST3\` with administrator privileges.

## Testing

Set `JUSTCOMP_DATA_DIR` to an absolute temporary path so tests do not touch your user presets or update-check cache (setting `JUSTCOMP_DATA_DIR` also disables automatic update checks; you can also set `JUSTCOMP_NO_UPDATE_CHECK=1`).

```sh
# 1. Core DSP and AI self-test
./build/justcomp_selftest

# 2. Headless UI & processor test (writes Retina PNGs into docs/screenshots/)
JUSTCOMP_DATA_DIR=/tmp/justcomp-test ./build/justcomp_uitest_artefacts/Release/justcomp_uitest docs/screenshots

# 3. Host-level VST3 check through JUCE's plug-in host (omit --vst3 on macOS to test installed VST3 + AU)
JUSTCOMP_DATA_DIR=/tmp/justcomp-test ./build/justcomp_host_test_artefacts/Release/justcomp_host_test --vst3 build/justComp_artefacts/Release/VST3/justComp.vst3

# 4. External validators
pluginval --strictness-level 10 --validate-in-process --validate build/justComp_artefacts/Release/VST3/justComp.vst3
auval -v aumf Jc01 Cvtl   # macOS only
```

On headless Linux, prefix `justcomp_uitest`, `justcomp_host_test`, and `pluginval` with `xvfb-run -a`.

| Target | What it checks |
|---|---|
| `justcomp_selftest` | Deterministic DSP & AI suite: gain computer, all 7 topologies (`Clean`, `VCA`, `Opto`, `FET`, `Mastering`, `Punch`, `Vari-Mu`), 2x–16x Linear and Minimum-Phase oversampling, lookahead PDC, soft clipper, stereo link & M/S routing, external sidechain & Smart Ducking, 16-band spectral taming, BS.1770-4 LUFS auto-makeup, Smart Learn, Auto-Ride, and a CPU benchmark |
| `justcomp_uitest` | Instantiates the real processor and editor without a DAW, captures PNG screenshots, and checks window geometry, oversampling PDC latency, Smart Learn (silence gating, 3 s early Finish, 15 s completion), Auto-Ride, factory & user presets, Undo / Redo, A/B compare, DAW state recall, warnings, and version comparison |
| `justcomp_host_test` | Loads the built plug-in through JUCE's real plug-in host (`--vst3` for an uninstalled bundle; installed VST3 + AU on macOS when omitted) and verifies parameter parity across formats, finite audio & steady latency, full session recall, malformed/empty state resilience, and editor open/close/reopen |
| `justcomp_features` | Developer CLI for dataset feature extraction (`extract`, `extract-slakh`), evaluating the compiled Smart Learn model (`eval`), verifying `refineOnAudio` (`learn-check`), and tuning Auto-Ride (`ride-train`) |
| `pluginval` | Tracktion strictness-level 10 host validation across macOS, Windows, and Linux in CI |
| `auval` | Apple Audio Unit validation (`aumf Jc01 Cvtl`) on macOS |

## Code layout

| Path | Purpose |
|---|---|
| `src/core/` | Real-time DSP, feature analyzer, and embedded AI (`Compressor.{h,cpp}` (processing), `CompressorSetup.cpp` (preparation and parameter changes), `CompressorMath.h`, `SidechainEq.cpp`, `Oversampler.h`, `SimdHalfbandStage.h`, `FeatureAnalyzer.{h,cpp}`, `Analyzer.{h,cpp}`, `AnalysisMath.h`, `Loudness.h`, `SourceProfile.h`, `DenseLayer.h`, `SmartLearnRegressor.h`, `AiEngine.{h,cpp}`, `ModelWeights.h`, `RideWeights.h`; uses `juce_dsp`, `Eigen`, `RTNeural`, and `xsimd`) |
| `src/io/` | JUCE filesystem and network helpers: `SupportPaths.h` (`JUSTCOMP_DATA_DIR`, `JUSTCOMP_NO_UPDATE_CHECK`), `UpdateCheck.{h,cpp}` (once-a-day GitHub release tag check) |
| `src/plugin/` | `PluginProcessor.h` declares the processor. `PluginProcessor.cpp` handles host lifecycle, audio blocks and lock-free FIFOs. Other processor methods live in `ParameterLayout.cpp` (APVTS parameters), `SmartLearn.cpp` (analyzer worker and host updates), `ReferenceMatch.cpp`, `Telemetry.cpp` (meters and warnings), `ProcessorState.cpp` (serialization, Undo/Redo and A/B), and `Presets.cpp` (26 factory presets and `.jcpreset`). UI and helpers: `PluginEditor.{h,cpp}` (900 × 566 window, 7 tabs: Main, Dynamics, Spectral, Sidechain, Color, Output, AI), `MessageBridge.h`, `StateParameters.h`, `PresetSelection.h`, and `ui/` (`ThemeCore`, `ThemeButtons`, `EditorHeader`, `EditorLayout`, `LearnPanel`, `Theme`, `Gauge`, `ParameterWidgets`, `PresetMenu`, `Widgets`) |
| `tools/` | Unshipped test and dataset tools: `selftest.cpp` (runner), `selftest/` (checks grouped by feature and signal helpers), `uitest.cpp`, `host_test.cpp`, `features.cpp`, `WavReader.h`, `AnalyzerChecks.h`, `StateChecks.h`, `Check.h`, `UiTest.h` |
| `scripts/` | Python training and dataset scripts: `train_model.py` (generates `src/core/ModelWeights.h`) and `relabel_slakh.py` (relabels older Slakh CSVs to 12 classes) |
| `resources/` | Embedded `Inter` font files (`resources/fonts/*.ttf`) and third-party license texts (`resources/fonts/OFL-LICENSE.txt`, `resources/icons/PHOSPHOR-LICENSE.txt`) |
| `docs/` | This guide (`DEVELOPMENT.md`) and UI test screenshots (`screenshots/`) |
| `cmake/` | Build and packaging helpers: `SuitePlatform.cmake` (platform defaults & macOS minimum version), `SuiteSetup.cmake` (JUCE 8.0.15 FetchContent, compiler policy), `SuiteCore.cmake` (`Eigen` & `xsimd`), `SuiteTargets.cmake` (fonts, `Neargye/semver`, and compile definitions), `SuiteCli.cmake`, `SuitePackaging.cmake` (licenses, macOS ad-hoc signing & local install) |
| `.github/` | GitHub Actions workflows: `workflows/build.yml` (CI build, tests, `pluginval`, `auval`, zips, `.pkg`, draft release with `SHA256SUMS`) and `workflows/notify-justaudio.yml` |

## Where files go

| What | macOS | Windows | Linux |
|---|---|---|---|
| **User presets** (`.jcpreset` XML) | `~/Library/Audio/Presets/justComp/` | `%APPDATA%\Audio\Presets\justComp\` | `~/.config/Audio/Presets/justComp/` |
| **Support data** (`update-check.json`, `update-dismissed.txt`) | `~/Library/Application Support/justComp/` | `%APPDATA%\justComp\` | `~/.config/justComp/` |
| **VST3 plug-in** | `~/Library/Audio/Plug-Ins/VST3/justComp.vst3` (or `/Library/Audio/Plug-Ins/VST3/` via `.pkg`) | `C:\Program Files\Common Files\VST3\justComp.vst3` | `~/.vst3/justComp.vst3` |
| **AU plug-in** | `~/Library/Audio/Plug-Ins/Components/justComp.component` (or `/Library/Audio/Plug-Ins/Components/` via `.pkg`) | — | — |

- **`JUSTCOMP_DATA_DIR`:** when set to an absolute directory path, presets go to `<JUSTCOMP_DATA_DIR>/presets`, support data goes to `<JUSTCOMP_DATA_DIR>/support`, and update checks are turned off.
- **DAW session state & `stateVersion`:** DAW projects store all parameter values, `stateVersion` (`kStateVersion = 1` in `PluginProcessor.h`; older sessions without it read as `0`), and the learned AI state (profile, confidence, base/predicted parameters, target GR, explanation). The 15 s audio buffer is not saved in sessions, so press **Learn** again if you want to re-test settings or run **Match Reference** after reopening a project.
- **Uninstalling:** deleting the `.vst3` / `.component` bundles removes the plug-in without deleting user presets or the `justComp` support folder; remove those directories manually if you want a clean wipe.

## Under the hood

- **Smart Learn:** buffers up to 15 s of active audio (`> −58 dBFS`; silent frames are skipped, **Finish** unlocks after 3 s) over a lock-free SPSC FIFO. A 26-feature analyzer drives a neural classifier across 12 profiles (`Vocal`, `Drums`, `Bass`, `Bus`, `Guitar`, `Keys`, `Synth`, `Strings`, `Horns`, `Organ`, `Pad`, `Woodwinds`) and a parameter predictor MLP (`14 base features + 12 class probabilities → 14 parameters`), plus source-conditioned settings (style, auto-release, feedback, spectral amount, SC HPF slope, soft clip, oversampling). When `Ext SC` is enabled, Smart Learn switches to **Smart Ducking**.
- **Tested on your audio (`AiEngine::refineOnAudio`):** plays the captured 15 s buffer through the actual `Compressor` and adjusts the threshold until loud parts (80th percentile of active blocks) hit the target gain reduction, then writes a one-line explanation for the **AI** tab.
- **Match Reference:** analyzes a user-chosen audio file (`WAV`, `AIFF`, `FLAC`, `MP3`, or `Ogg`, skipping quiet intros) and searches for the threshold that matches its loud-to-quiet spread (`dynamicSpreadDb`) on the learned audio.
- **Live Auto-Ride:** compares a 400 ms short-term window against the 15 s learned baseline (or a 2.5 s rolling window when unlearned) on the background analyzer thread, smoothly modulating threshold, attack, release, ratio, makeup, and sidechain HPF while freezing on silence.
- **DSP engine:**
  - **7 topologies:** `Clean`, `VCA`, `Opto` (3-stage LDR memory + 2nd-order warmth), `FET` (1176-style Newton-solved Shichman–Hodges JFET attenuator circuit model), `Mastering` (bit-pure crest-switched dual release), `Punch` (S-curve transient onset), and `Vari-Mu` (level-dependent ratio + tube bloom). Coloured styles use physics-based component models (gain cell, triode with grid-leak sag, saturating output transformer core); `Clean` and `Mastering` stay bit-pure.
  - **5 modes:** `Compress`, `Expand`, `Upward` (with `Floor` gating so noise isn't lifted), `Inflate`, and `Shape`, plus `Hold` (0–500 ms), `Range` (0–48 dB), peak/RMS blend (`RMS Mix` + `RMS Length`), Feed-Forward / Feedback detection, and program-dependent `Auto-Release`.
  - **Spectral & sidechain:** 16-band zero-latency 64-bit TPT SVF dynamic spectral taming / external spectral ducking (`Low`, `High`, `Tilt`, `Selectivity`); 5-band 64-bit SVF sidechain EQ (`HPF`, `LPF` 12/24/48 dB/oct, two bells, high shelf); `L/R`, `M/S`, `Mid Only`, `Side Only`; 0–100% stereo link; external sidechain, MIDI note trigger, and host tempo-synced trigger / Release Sync; mono up to 7.1.2 surround (LFE detected independently and excluded from linked detector and loudness).
  - **Output stages:** −20 to +20 ms lookahead (positive = PDC main delay, negative = sidechain delay); 1x–16x Linear-Phase FIR or 0-latency Minimum-Phase IIR oversampling; 1st-order ADAA on Drive (`Tube`, `Diode`, `Tape`, `Transformer`, pre or post) and the `tanh` soft clipper; 4x 16-tap Kaiser sinc true-peak ceiling limiter (22 samples lookahead); closed-loop ITU-R BS.1770-4 LUFS loudness matching; `Output` / `Delta` / `Sidechain` listen.

### Training the Smart Learn model

Smart Learn's source classifier and parameter predictor are trained on [MUSDB18-HQ](https://zenodo.org/records/3338373) (`Vocal`, `Drums`, `Bass`, `Bus`) and [Slakh2100](https://zenodo.org/records/4599666) (`Guitar`, `Keys`, `Synth`, `Strings`, `Horns`, `Organ`, `Pad`, `Woodwinds`, plus additional `Drums` and `Bass`). `extract-slakh` decodes Slakh `.flac` stems directly with JUCE and keeps their original sample precision. `data/` is git-ignored; only the generated C++ headers (`src/core/ModelWeights.h` and `src/core/RideWeights.h`) are committed.

```sh
cmake --build build --target justcomp_features

# Extract 26-dim features from MUSDB18-HQ and Slakh2100
./build/justcomp_features extract data/musdb18hq data/features.csv
./build/justcomp_features extract-slakh data/slakh/slakh2100_flac_redux data/slakh/meta data/slakh_features.csv

# Optional: relabel older Slakh feature CSVs to the 12-class layout without re-decoding audio
uv run scripts/relabel_slakh.py data/slakh/meta data/slakh_features.csv data/slakh_features12.csv

# Evaluate the compiled-in model on held-out test rows
./build/justcomp_features eval data/features.csv test

# Retrain classifier + settings predictor -> src/core/ModelWeights.h (PyTorch via uv)
uv run scripts/train_model.py --data data/features.csv data/slakh_features.csv

# Verify refineOnAudio on unseen song remainders, or tune Auto-Ride -> src/core/RideWeights.h
./build/justcomp_features learn-check data/musdb18hq
./build/justcomp_features ride-train data/musdb18hq
```

Held-out test results for the shipped 12-source, 26-feature model:

| Held-out test songs | 9 sources, 14 features | 9 sources, 26 features | **12 sources (shipped)** |
|---|---|---|---|
| All sources, both datasets | 80.4 % | 88.8 % | **87.6 %** |
| MUSDB18-HQ (vocals, drums, bass, mix) | 88.3 % | 92.1 % | **89.9 %** |
| Real vocals recognised as Vocal | 85 % | 96 % | **93 %** |
| Slakh2100 (rendered instruments) | 75.2 % | 86.7 % | **86.1 %** |
| Real "other" stems mistaken for Vocal | 15.7 % | 5.7 % | **6.5 %** |

**Auto-Ride** (`ride-train`, 194 test stems) and **Tested on your audio** (`learn-check`, 199 test stems):

| Metric | Baseline (off / level estimate) | Shipped |
|---|---|---|
| Auto-Ride section GR spread | 0.89 dB | **0.67 dB** |
| Auto-Ride score (`1.000` = off) | 1.000 | **0.961** |
| `refineOnAudio` average miss | 1.70 dB | **1.14 dB** |
| `refineOnAudio` within 1 dB of target | 35 % | **68 %** |

## Third-party licences

- **[JUCE](https://juce.com) (8.0.15):** AGPL-3.0 / commercial
- **[Eigen](https://gitlab.com/libeigen/eigen/-/releases/5.0.1) (5.0.1):** MPL 2.0 (source link and license notices bundled under `Eigen/`)
- **[RTNeural](https://github.com/jatinchowdhury18/RTNeural):** BSD-3-Clause (`RTNeural-LICENSE.txt` bundled)
- **[xsimd](https://github.com/xtensor-stack/xsimd/tree/14.2.0) (14.2.0):** BSD-3-Clause (`xsimd-LICENSE.txt` bundled)
- **[Neargye semver](https://github.com/Neargye/semver/tree/v1.0.1) (1.0.1):** MIT (`Neargye-semver-LICENSE.txt` bundled)
- **[Inter](https://rsms.me/inter/) font** (embedded in `resources/fonts/`): SIL Open Font License 1.1 — [`resources/fonts/OFL-LICENSE.txt`](../resources/fonts/OFL-LICENSE.txt)
- **[Phosphor Icons](https://phosphoricons.com)** (path data in `src/plugin/ui/ThemeCore.cpp` and `src/plugin/ui/Theme.cpp`): MIT — [`resources/icons/PHOSPHOR-LICENSE.txt`](../resources/icons/PHOSPHOR-LICENSE.txt)
- **[MUSDB18-HQ](https://zenodo.org/records/3338373)** (training data for Smart Learn & Auto-Ride, not bundled): non-commercial use only
- **[Slakh2100](https://zenodo.org/records/4599666)** (training data for Smart Learn, not bundled): CC BY 4.0
- **Developer and training tools only (not bundled):** [CLI11 (2.7.2)](https://github.com/CLIUtils/CLI11/tree/v2.7.2) (BSD-3-Clause), [csv-parser (5.6.0)](https://github.com/vincentlaucsb/csv-parser/tree/v5.6.0) (MIT), [yaml-cpp (0.9.0)](https://github.com/jbeder/yaml-cpp/tree/yaml-cpp-0.9.0) (MIT), [PyTorch (2.15.0)](https://pytorch.org/) (BSD-3-Clause), and [PyYAML (6.0.3)](https://pyyaml.org/) (MIT)

## Shared files

Files common to every **just** plug-in live under [`justAudio/shared/`](https://github.com/PLATONG34821/justAudio/tree/main/shared) and are marked at the top with a sync header (`SupportPaths.h`, `UpdateCheck.{h,cpp}`, `SourceProfile.h`, `DenseLayer.h`, `FeatureAnalyzer.{h,cpp}`, `AnalysisMath.h`, `Loudness.h`, `MessageBridge.h`, `StateParameters.h`, `PresetSelection.h`, `ThemeCore.{h,cpp}`, `ThemeButtons.{h,cpp}`, `Gauge.{h,cpp}`, `ParameterWidgets.{h,cpp}`, `PresetMenu.h`, `EditorHeader.*`, `EditorLayout.h`, `LearnPanel.*`, `tools/Check.h`, `tools/UiTest.h`, `tools/EditorChecks.h`, `tools/WavReader.h`, `tools/AnalyzerChecks.h`, `tools/StateChecks.h`, `tools/host_test.cpp`, `cmake/*.cmake`, `.github/workflows/build.yml`, `.clang-format`, `.editorconfig`, and others).

Edit those files in `justAudio/shared/`, then sync and verify from the `justAudio` root before committing:

```sh
python3 shared/sync.py
python3 shared/sync.py --check
```

Suite-wide naming, plug-in codes (`Cvtl` / `Jc01` / `aumf` / `com.justcomp.justcomp`), saved-state rules, and release checklists are documented in [justAudio `CONVENTIONS.md`](https://github.com/PLATONG34821/justAudio/blob/main/CONVENTIONS.md).
