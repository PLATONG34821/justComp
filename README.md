# justComp

justComp is an open-source VST3 and Audio Unit compressor plug-in with local AI assistance. Play your track and press **Learn**: it listens to 15 seconds of audio, identifies the instrument or mix (**12 sources**: vocals, drums, bass, full mix, guitar, keys, synth, strings, horns, organ, pad, or woodwinds), dials in the compressor, tests those settings on your audio, and explains its choices in one sentence. Everything runs locally and offline on your computer; no audio is uploaded.

<p align="center"><img src="docs/screenshots/3-learned-scope.png" width="600" alt="justComp on the Main page after Smart Learn"></p>

justComp is part of the [justAudio](https://github.com/PLATONG34821/justAudio) **just** family alongside [justEq](https://github.com/PLATONG34821/justEq) and [justStem](https://github.com/PLATONG34821/justStem) (listed under the vendor **just** in your DAW).

## Features

- **Smart Learn:** listens to 15 seconds of active audio (silence is skipped; press **Finish** early after 3 seconds), classifies 12 sources, sets up the compressor, verifies the result on your audio, and explains why in plain English
- **Auto-Ride:** continuously adapts threshold, attack, release, ratio, and sidechain HPF as the track changes, freezing during silence
- **Match Reference:** load a reference track (`WAV`, `AIFF`, `FLAC`, `MP3`, or `Ogg`) and match its loud-to-quiet spread on your learned audio
- **One-click warnings:** detects clipping, over-compression, and bass pumping above the display, each with a direct fix
- **5 modes & 7 topologies:** Compress, Expand (gate), Upward, Inflate, and Shape modes across Clean, VCA, Opto, FET, Mastering, Punch, and Vari-Mu characters, with optional Feedback detection, Auto-Release, and Peak / RMS release and crest controls
- **Spectral:** 16-band zero-latency dynamic EQ to tame resonances (or duck only the frequencies an external sidechain occupies) with Low / High bounds, Tilt, Selectivity, and live cut metering
- **Color:** pre/post Drive stage (Tube, Diode, Tape, Transformer), anti-aliased soft clipper, and a true-peak ceiling limiter
- **Sidechain & routing:** 5-band sidechain EQ (HPF, LPF, two bells, high shelf) with live spectrum, external sidechain (with Smart Ducking when learned), MIDI note trigger, tempo-synced pumping and Release Sync, L/R, M/S, Mid Only, or Side Only processing, 0–100% stereo link, and mono up to 7.1.2 surround (LFE excluded from the linked detector)
- **Output & workflow:** ±24 dB Input and Output trims, −20 to +20 ms lookahead, 1x–16x oversampling (Linear or zero-latency Minimum phase), BS.1770 LUFS auto-makeup, Output / Delta / Sidechain listen, Undo / Redo, A/B compare, and 26 factory presets plus user presets

| Learning | AI | Auto-Ride |
|:---:|:---:|:---:|
| <img src="docs/screenshots/2-learning.png" width="260" alt="Smart Learn listening to 15 seconds of audio"> | <img src="docs/screenshots/9-ai-page.png" width="260" alt="AI page showing source, intensity, explanation and Match Reference"> | <img src="docs/screenshots/4-autoride-scope.png" width="260" alt="Main page with Auto-Ride riding threshold and timing"> |
| **Dynamics** | **Sidechain** | **Output** |
| <img src="docs/screenshots/8-shape-curve.png" width="260" alt="Dynamics page showing the Shape transfer curve"> | <img src="docs/screenshots/7-sidechain-eq.png" width="260" alt="Sidechain EQ with the live detector spectrum"> | <img src="docs/screenshots/1b-output-page.png" width="260" alt="Output page with oversampling, phase, listen, trims and lookahead"> |
| **Spectral** | **Color** | **Release** |
| <img src="docs/screenshots/10-spectral-page.png" width="260" alt="Spectral page with the live band cuts drawn on the spectrum"> | <img src="docs/screenshots/11-color-page.png" width="260" alt="Color page with drive, character, soft clip and true-peak ceiling"> | <img src="docs/screenshots/12-dynamics-page.png" width="260" alt="Dynamics page with hold, range, floor, RMS and Peak / RMS release"> |

## Install

Download a release from [GitHub Releases](https://github.com/PLATONG34821/justComp/releases) (VST3 on all platforms, plus AU on macOS), then rescan plug-ins in your DAW. All Smart Learn weights are built in, so no separate model download is needed.

- **macOS installer (recommended):** open `justComp-<version>-macOS.pkg` (for example `justComp-0.0.2-macOS.pkg`) to install VST3 and AU for all users or your user account. If macOS blocks an unnotarized build, open **System Settings → Privacy & Security** and click **Open Anyway**.
- **Manual install (zips):** extract the archive and copy the bundle into your system or user plug-in folder:

| OS | Format / File | Install path |
|---|---|---|
| **macOS** | `justComp.vst3` (VST3)<br>`justComp.component` (AU) | `~/Library/Audio/Plug-Ins/VST3/`<br>`~/Library/Audio/Plug-Ins/Components/` |
| **Windows** | `justComp.vst3` (VST3) | `C:\Program Files\Common Files\VST3\` |
| **Linux** | `justComp.vst3` (VST3) | `~/.vst3/` |

If you install manually from a macOS zip and the build is not notarized, clear the quarantine attribute once after copying:

```sh
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/justComp.vst3 ~/Library/Audio/Plug-Ins/Components/justComp.component
```

**Verify downloads (`SHA256SUMS`):** download `SHA256SUMS` from the release next to your installer or zip and verify it:
- **macOS:** `shasum -a 256 -c --ignore-missing SHA256SUMS`
- **Linux:** `sha256sum -c --ignore-missing SHA256SUMS`
- **Windows (PowerShell):** compare `(Get-FileHash <archive>.zip).Hash` against its line in `SHA256SUMS`

**Update check:** justComp checks GitHub at most once a day for a newer release tag and sends no user or audio data. Set `JUSTCOMP_NO_UPDATE_CHECK=1` in your environment to disable it.

## Supported and tested

| Platform | Formats | Tested / CI |
|---|---|---|
| **macOS 12+ (Apple Silicon)** | VST3, AU | Builds, automated tests, `pluginval` (strictness 10), and `auval` on macOS 15 (CI) and locally |
| **Windows 10+ (x64)** | VST3 | Builds, automated tests, and `pluginval` (strictness 10) on Windows Server 2022 (CI) |
| **Linux (x64, glibc)** | VST3 | Builds, automated tests, and `pluginval` (strictness 10) on Ubuntu 24.04 (CI) |

Intel Macs are not supported. Report DAW or platform compatibility results in [Issues](https://github.com/PLATONG34821/justComp/issues).

## How to use

1. **Insert justComp** on an audio track or bus and start playback. On [Main](docs/screenshots/1-idle.png), drag the **Threshold** label on the scope to set the trigger level. Adjust **Ratio**, **Attack**, **Release** and **Mix** by ear, or use Learn.
2. **Press Learn.** It listens to 15 seconds of active audio (pauses are ignored), or click **Finish** after 3 seconds. Open the **AI** tab to inspect the detected source, confidence, and explanation; if needed, change **Source** or **Goal** and run **Learn** again.
3. **Toggle Auto-Ride** to let justComp keep adapting as the arrangement shifts, and adjust **Intensity** on the **AI** tab for lighter or heavier action.
4. **Optional — Match Reference:** after learning, open the **AI** tab and choose a reference song to match its dynamic spread on your track.
5. **Check warnings:** if a warning pill appears above the display, click it to apply the suggested fix.
6. **Fine-tune on Main.** Click [More](docs/screenshots/1c-full-controls.png) for Knee, Makeup, Release Sync and Feedback. **Less** hides those controls without resetting them. The other tabs remain available in both views.

**Quick tips:**
- Drag any knob vertically (`Shift` + drag for fine control), double-click a knob to reset it, or click its readout once to type a value (`Enter` to apply, `Esc` to cancel).
- Click the hero display on **Main** to toggle between the rolling scope and the transfer curve, or use the **Scope / Curve / EQ** pills.
- On the **Sidechain** spectrum, drag filter nodes directly, scroll to adjust Q or slope, and double-click a node to toggle it on or off.

## Contributing

Bug reports, ideas, and pull requests are welcome:

- **Bugs & feature requests:** open an [issue](https://github.com/PLATONG34821/justComp/issues) with your OS, DAW, justComp version (`0.0.2`), steps to reproduce, and what happened.
- **Development guide:** see [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) for build steps, tests, code layout, and training instructions.
- **Suite guidelines:** see [justAudio CONTRIBUTING.md](https://github.com/PLATONG34821/justAudio/blob/main/CONTRIBUTING.md) and [SECURITY.md](https://github.com/PLATONG34821/justAudio/blob/main/SECURITY.md) for suite conventions, shared-file syncing, and private security reporting.

## License

justComp is licensed under the GNU Affero General Public License v3.0 ([LICENSE](LICENSE)). Third-party dependency and asset notices are listed in [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md#third-party-licences).

The built-in Smart Learn weights were trained on MUSDB18-HQ (non-commercial use only) and Slakh2100 (CC BY 4.0); if you redistribute justComp commercially, retrain the model on data whose licence permits commercial use.

The audio shown in the screenshots is a synthetic demo.
