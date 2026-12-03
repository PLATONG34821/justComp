# justComp

justComp is an open-source VST3 / AU compressor plug-in with a small AI built in. Play your track
and press **Learn**: it listens to 15 seconds of audio, identifies what it's hearing (**12 sources:
vocals, drums, bass, full mix, guitar, keys, synth, strings, horns, organ, pad or woodwinds**), sets
up the compressor, tests those settings on your audio, and tells you in one sentence what it chose
and why. Everything runs on your computer, and nothing is uploaded.

<p align="center"><img src="docs/screenshots/3-learned-scope.png" width="600" alt="justComp on the Main page after Smart Learn"></p>

justComp is part of the **just** family alongside [justEq](https://github.com/PLATONG34821/justEq)
and [justStem](https://github.com/PLATONG34821/justStem). In your DAW all three are listed under **just**.

## Features

- **Smart Learn:** listens to 15 seconds of audio (pauses don't count; **Finish** early after 3 seconds), identifies the source (12 kinds, from vocals and drums to organ, pads and woodwinds), sets up the compressor, verifies the result on your audio, and explains its choices
- **Auto-Ride:** keeps adjusting threshold, attack, release, ratio and the sidechain high-pass as the song changes, freezing on silence
- **Match Reference:** pick an audio file (WAV, AIFF, FLAC, MP3 or Ogg) and match its loud-to-quiet spread on your learned track
- **Warnings:** flags clipping, heavy squashing and bass pumping above the display, each with a one-click fix
- **5 modes & 7 styles:** Compress, Expand (gate), Upward, Inflate and Shape; Clean, VCA, Opto, FET, Mastering, Punch and Vari-Mu characters, with optional Feedback detection, Auto-Release and tunable Peak / RMS release and crest
- **Spectral:** 16-band zero-latency dynamic EQ that tames resonances (or ducks only the frequencies a sidechain key occupies), with Low / High range, Tilt and Selectivity, and its live band cuts drawn on the spectrum
- **Color:** Drive stage (Tube, Diode, Tape or Transformer) before or after the compressor, soft clipper, and a true-peak ceiling that keeps inter-sample peaks under the ceiling
- **Sidechain & routing:** 5-band sidechain EQ (HPF, LPF, two bells and a high shelf) with a live spectrum, external sidechain (with Smart Ducking when learned), MIDI note trigger, host tempo-synced pumping (1/1 to 1/16, triplets, phase) and Release Sync (release locked to note values), L/R, M/S, Mid Only or Side Only processing, 0–100% stereo link, and mono to 7.1.2 surround (the LFE stays out of the linked detector)
- **Output & workflow:** ±24 dB Input and Output trims, −20 to +20 ms lookahead, 1x–16x oversampling (Linear or zero-latency Minimum phase), automatic LUFS loudness matching, Output / Delta / Sidechain listen, Undo / Redo, A/B compare, and 26 factory presets plus your own

| Learning | AI | Auto-Ride |
|:---:|:---:|:---:|
| <img src="docs/screenshots/2-learning.png" width="260" alt="Smart Learn listening to 15 seconds of audio"> | <img src="docs/screenshots/9-ai-page.png" width="260" alt="AI page showing source, intensity, explanation and Match Reference"> | <img src="docs/screenshots/4-autoride-scope.png" width="260" alt="Main page with Auto-Ride riding threshold and timing"> |
| **Dynamics** | **Sidechain** | **Output** |
| <img src="docs/screenshots/8-shape-curve.png" width="260" alt="Dynamics page showing the Shape transfer curve"> | <img src="docs/screenshots/7-sidechain-eq.png" width="260" alt="Sidechain EQ with the live detector spectrum"> | <img src="docs/screenshots/1b-output-page.png" width="260" alt="Output page with oversampling, phase, listen, trims and lookahead"> |
| **Spectral** | **Color** | **Release** |
| <img src="docs/screenshots/10-spectral-page.png" width="260" alt="Spectral page with the live band cuts drawn on the spectrum"> | <img src="docs/screenshots/11-color-page.png" width="260" alt="Color page with drive, character, soft clip and true-peak ceiling"> | <img src="docs/screenshots/12-dynamics-page.png" width="260" alt="Dynamics page with hold, range, floor, RMS and Peak / RMS release"> |

## Install

Download from [Releases](https://github.com/PLATONG34821/justComp/releases), then rescan plug-ins in your DAW:

- **macOS (installer, recommended):** open `justComp-<version>-macOS.pkg` to install the VST3 and AU plug-ins, either for all users or for your account only. Because the installer isn't notarized yet, macOS will block it on first open—go to **System Settings → Privacy & Security** and click **Open Anyway**.
- **Manual install (zips):** unzip and copy the plug-in from the zip:

| | File | Copy to |
|---|---|---|
| **macOS** | `justComp.vst3` | `~/Library/Audio/Plug-Ins/VST3/` |
| | `justComp.component` (AU: Logic, GarageBand) | `~/Library/Audio/Plug-Ins/Components/` |
| **Windows** | `justComp.vst3` | `C:\Program Files\Common Files\VST3\` |
| **Linux** | `justComp.vst3` | `~/.vst3/` |

The Smart Learn weights are built in, so everything works offline right away with no separate model
download.

**Checking a download:** each release has a `SHA256SUMS` file. Download it next to the installer or
zip, then run `shasum -a 256 -c --ignore-missing SHA256SUMS` (macOS) or
`sha256sum -c --ignore-missing SHA256SUMS` (Linux); it should say `OK`. On Windows, compare
`(Get-FileHash <zip>).Hash` in PowerShell with the zip's line in the file.

**macOS (manual zip install only):** the builds aren't notarized yet, so run this once after copying:

```sh
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/justComp.vst3 ~/Library/Audio/Plug-Ins/Components/justComp.component
```

**Updates:** justComp checks GitHub once a day for a newer release and tells you when one is out.
Only the latest version number is downloaded; nothing about you or your music is sent. To turn it
off, set the environment variable `JUSTCOMP_NO_UPDATE_CHECK=1`.

## Supported and tested

| OS | Requirements | Tested |
|---|---|---|
| **macOS** | macOS 12+, Apple Silicon | Builds, automated tests, pluginval and auval on macOS 15 (CI) and locally |
| **Windows** | Windows 10+, x64 | Builds, automated tests and pluginval on Windows Server 2022 (CI) |
| **Linux** | x64, glibc | Builds, automated tests and pluginval on Ubuntu 24.04 (CI) |

Intel Macs aren't supported. Tried justComp in another DAW or OS? Please share how it went in
[Issues](https://github.com/PLATONG34821/justComp/issues).

## How to use

1. **Put justComp on a track** and play it.
2. **Press Learn.** It listens to 15 seconds of playing audio (pauses don't count), or press
   **Finish** after 3 seconds. Open the **AI** tab to see what it heard and why it chose its
   settings; if it guessed the source wrong, pick it under **Source** and press Learn again.
3. **Turn on Auto-Ride** to let it keep adjusting as the song changes, and turn **Intensity** (AI
   tab) up or down for heavier or lighter compression.
4. **Match Reference** (AI tab, after Learn): choose a song you like and justComp matches its
   loud-to-quiet spread on your track.
5. If a **warning** appears above the display, click it to apply the fix.
6. Fine-tune by hand across the **Main**, **Dynamics**, **Sidechain** and **Output** tabs. Drag a
   knob (Shift for fine), double-click to reset, or double-click its value to type one. On the
   Sidechain spectrum, drag nodes, scroll to change Q / slope, or double-click a node to turn it off.

## Contributing

Bug reports, ideas and pull requests are welcome.

- **Report a bug:** open an [issue](https://github.com/PLATONG34821/justComp/issues) with your OS,
  DAW and justComp version, what you did, and what happened.
- **Change the code:** fork, make a branch, and open a pull request. Build and test it first: see
  [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) for building, tests, model training and how the code is
  laid out. CI builds and tests every pull request on macOS, Windows and Linux.
- Keep pull requests focused on one change, and follow the style of the code around it.

## License

justComp is licensed under the GNU AGPL-3.0 (see `LICENSE`), like its sibling project
[justStem](https://github.com/PLATONG34821/justStem). Third-party licences are listed in
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md#third-party-licences). The built-in Smart Learn weights
were trained on MUSDB18-HQ (non-commercial use only) and Slakh2100 (CC BY 4.0); if you redistribute
justComp commercially, retrain on data whose licence allows it.

The audio in the screenshots is a synthetic demo.
