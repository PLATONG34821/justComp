#!/usr/bin/env python3
"""
Train justComp's embedded neural models and export `src/core/ModelWeights.h`.

  python3 scripts/train_model.py --data data/features.csv data/slakh_features.csv   # real stems (tools/features.cpp)
  python3 scripts/train_model.py                            # synthetic fallback

Standard library only. The classifier learns from real labelled stems when --data is given; the settings
predictor learns the hand-written rules in rule_targets(), applied to real measured features.
  1. Source Classifier MLP:  26 features -> 64 (SiLU) -> 12 Softmax
     {Vocal, Drums, Bass, Bus, Guitar, Keys, Synth, Strings, Horns, Organ, Pad, Woodwinds}
  2. Parameter Predictor MLP: (14 base features + 12 class probs) -> 40 (SiLU) -> 40 (SiLU) -> 14 Sigmoid
     Outputs: [targetGrDb, ratio, logAttackMs, logReleaseMs, kneeDb, scHpfHz, lookaheadMs, stereoLink,
               holdMs, rmsMix, logRmsLengthMs, rangeDb, logScLpfHz, scShelfDb]
"""

from __future__ import annotations
import math
import pathlib
import random

FEAT_DIM = 26   # SignalFeatures::toVector(): 14 base + 8 octave-band shape + flux, zcr mean/spread, modulation
BASE_DIM = 14   # the settings predictor (and its rules) use only these
NUM_CLASSES = 12  # 0 Vocal, 1 Drums, 2 Bass, 3 Bus, 4 Guitar, 5 Keys, 6 Synth, 7 Strings, 8 Horns, 9 Organ, 10 Pad, 11 Woodwinds
CLS_H = 64
REG_IN = BASE_DIM + NUM_CLASSES
REG_H1 = 40
REG_H2 = 40
REG_OUT = 14


def clamp(v: float, lo: float, hi: float) -> float:
    return lo if v < lo else (hi if v > hi else v)


def silu(x: float) -> float:
    if x < -20.0:
        return 0.0
    if x > 20.0:
        return x
    return x / (1.0 + math.exp(-x))


def d_silu(x: float) -> float:
    if x < -20.0:
        return 0.0
    if x > 20.0:
        return 1.0
    s = 1.0 / (1.0 + math.exp(-x))
    return s * (1.0 + x * (1.0 - s))


def sigmoid(x: float) -> float:
    if x < -20.0:
        return 0.0
    if x > 20.0:
        return 1.0
    return 1.0 / (1.0 + math.exp(-x))


def rule_targets(cls: int, feats: list[float]) -> list[float]:
    """Engineering rules: features of one source -> 14 normalised parameter targets.
    Ratio / attack / release ranges follow published starting points (MusicRadar & bonedo cheat sheets, Dummies,
    Waves / UA / Native Instruments bus-compression guides, iZotope guitar compression; checked 2026-11), scaled
    within each range by how dynamic and transient the measured source is.
    Used as the settings teacher for both synthetic and real (measured) feature vectors."""
    crest, spread = feats[5], feats[6]
    trans_density, attack_sharp, decay_rate = feats[7], feats[8], feats[9]
    sub_ratio, mid_ratio, high_ratio, stereo_w = feats[10], feats[11], feats[12], feats[13]

    if cls == 0:  # VOCAL: Opto + 1.8..3.8 ms lookahead + syllable RMS blend + sibilance shelf + range cap
        target_gr = clamp(3.8 + 0.22 * spread + 0.10 * (crest - 10.0), 3.5, 8.2)
        ratio = clamp(2.8 + 0.12 * spread, 2.8, 5.2)
        attack_ms = clamp(13.5 - 0.55 * (crest - 9.0) - 0.35 * (attack_sharp - 3.0), 3.0, 15.0)
        release_ms = clamp(155.0 - 14.0 * trans_density - 12.0 * (decay_rate - 1.2), 65.0, 175.0)
        knee_db = clamp(8.5 + 0.25 * spread, 8.0, 14.0)
        sc_hpf = clamp(90.0 + 220.0 * sub_ratio, 85.0, 140.0)
        lookahead_ms = clamp(1.8 + 0.22 * (crest - 9.0), 1.8, 3.8)
        stereo_link = 1.00
        hold_ms = 0.0
        rms_mix = clamp(0.42 - 0.015 * (attack_sharp - 7.8), 0.25, 0.55)
        rms_len = clamp(32.0 - 2.5 * (trans_density - 2.0), 20.0, 48.0)
        range_db = clamp(8.5 + 0.16 * spread, 8.0, 14.0)
        sc_lpf = 20000.0
        sc_shelf_db = clamp((high_ratio - 0.030) * 55.0, 0.0, 4.5)
    elif cls == 1:  # DRUMS: VCA snap + 0 ms lookahead + 0% RMS mix (pure peak) + 0 ms hold
        target_gr = clamp(3.8 + 0.16 * (crest - 13.0), 3.8, 6.8)
        ratio = clamp(3.8 + 0.15 * (crest - 13.0), 3.6, 6.5)
        attack_ms = clamp(19.0 + 1.3 * (attack_sharp - 6.0) + 0.6 * (crest - 14.0), 18.0, 42.0)
        release_ms = clamp(105.0 - 6.5 * trans_density - 4.0 * (decay_rate - 2.5), 35.0, 95.0)
        knee_db = clamp(4.5 - 0.15 * (attack_sharp - 6.0), 2.0, 5.0)
        sc_hpf = clamp(55.0 + 135.0 * sub_ratio, 60.0, 120.0)
        lookahead_ms = 0.0  # Keep raw drum transient punch!
        stereo_link = clamp(0.95 - 0.30 * stereo_w, 0.80, 0.95)
        hold_ms = 0.0
        rms_mix = 0.0
        rms_len = 15.0
        range_db = clamp(16.0 + 0.40 * (crest - 19.0), 12.0, 24.0)
        sc_lpf = 20000.0
        sc_shelf_db = 0.0
    elif cls == 2:  # BASS: anti-flutter Hold + ~2 kHz SC LPF (ignores fret clank) + sub RMS smoothing
        target_gr = clamp(4.8 + 0.24 * spread + 0.12 * (crest - 6.0), 4.5, 8.5)
        ratio = clamp(4.0 + 0.18 * spread, 4.0, 7.0)
        attack_ms = clamp(11.0 + 1.2 * (attack_sharp - 2.0), 9.0, 24.0)
        release_ms = clamp(140.0 + 80.0 * (sub_ratio - 0.45) - 5.0 * trans_density, 90.0, 200.0)
        knee_db = clamp(6.0 + 0.25 * spread, 5.0, 9.5)
        sc_hpf = 20.0
        lookahead_ms = clamp(1.2 + 0.15 * (crest - 5.0), 1.0, 2.5)
        stereo_link = 1.00
        hold_ms = clamp(14.0 + 14.0 * sub_ratio - 0.50 * trans_density, 12.0, 28.0)
        rms_mix = clamp(0.28 + 0.20 * (sub_ratio - 0.70) - 0.015 * (attack_sharp - 7.0), 0.15, 0.45)
        rms_len = clamp(35.0 + 25.0 * (sub_ratio - 0.70), 22.0, 55.0)
        range_db = clamp(14.0 + 0.25 * spread, 12.0, 22.0)
        sc_lpf = clamp(2600.0 - 4500.0 * mid_ratio, 1500.0, 3200.0)
        sc_shelf_db = 0.0
    elif cls == 4:  # GUITAR: Opto evening, attack slow enough to keep the pick, a little lookahead
        target_gr = clamp(2.5 + 0.12 * spread + 0.06 * (crest - 10.0), 2.0, 4.5)
        ratio = clamp(2.5 + 0.08 * spread, 2.5, 4.0)
        attack_ms = clamp(30.0 + 1.5 * (attack_sharp - 4.0), 20.0, 50.0)
        release_ms = clamp(190.0 - 10.0 * trans_density, 120.0, 200.0)
        knee_db = clamp(6.0 + 0.2 * spread, 5.0, 10.0)
        sc_hpf = clamp(90.0 + 150.0 * sub_ratio, 90.0, 150.0)
        lookahead_ms = 0.8
        stereo_link = clamp(0.92 - 0.30 * stereo_w, 0.75, 0.95)
        hold_ms = 0.0
        rms_mix = 0.20
        rms_len = 25.0
        range_db = clamp(9.0 + 0.15 * spread, 8.0, 14.0)
        sc_lpf = 20000.0
        sc_shelf_db = clamp((high_ratio - 0.10) * 20.0, 0.0, 3.0)
    elif cls == 5:  # KEYS: clean and gentle, slow attack and release so notes ring naturally
        target_gr = clamp(2.5 + 0.12 * spread + 0.06 * (crest - 12.0), 2.0, 4.5)
        ratio = clamp(2.5 + 0.06 * spread, 2.5, 3.5)
        attack_ms = clamp(30.0 + 1.5 * (crest - 12.0), 20.0, 60.0)
        release_ms = clamp(160.0 - 12.0 * trans_density + 20.0 * (decay_rate < 1.0), 100.0, 200.0)
        knee_db = clamp(9.0 + 0.2 * spread, 8.0, 13.0)
        sc_hpf = clamp(60.0 + 120.0 * sub_ratio, 60.0, 120.0)
        lookahead_ms = 1.0
        stereo_link = 1.00
        hold_ms = 0.0
        rms_mix = 0.35
        rms_len = 40.0
        range_db = clamp(7.0 + 0.12 * spread, 6.0, 10.0)
        sc_lpf = 20000.0
        sc_shelf_db = 0.0
    elif cls == 6:  # SYNTH: VCA hold-in-place, medium-fast timing
        target_gr = clamp(3.0 + 0.15 * spread + 0.06 * (crest - 9.0), 2.5, 5.5)
        ratio = clamp(3.0 + 0.08 * spread, 3.0, 4.2)
        attack_ms = clamp(10.0 + 0.6 * (attack_sharp - 4.0), 5.0, 16.0)
        release_ms = clamp(120.0 - 8.0 * trans_density, 70.0, 160.0)
        knee_db = clamp(6.0 + 0.2 * spread, 5.0, 9.0)
        sc_hpf = clamp(80.0 + 120.0 * sub_ratio, 80.0, 150.0)
        lookahead_ms = 0.5
        stereo_link = clamp(0.95 - 0.40 * stereo_w, 0.70, 0.95)
        hold_ms = 0.0
        rms_mix = 0.25
        rms_len = 30.0
        range_db = clamp(9.0 + 0.15 * spread, 8.0, 14.0)
        sc_lpf = 20000.0
        sc_shelf_db = 0.0
    elif cls == 7:  # STRINGS: slow Opto with heavy RMS so swells are smoothed, never pumped
        target_gr = clamp(2.0 + 0.10 * spread, 1.5, 3.5)
        ratio = clamp(2.0 + 0.06 * spread, 2.0, 3.0)
        attack_ms = clamp(18.0 + 0.5 * (crest - 10.0), 10.0, 30.0)
        release_ms = clamp(170.0 - 10.0 * trans_density, 100.0, 220.0)
        knee_db = clamp(11.0 + 0.2 * spread, 10.0, 15.0)
        sc_hpf = clamp(70.0 + 120.0 * sub_ratio, 70.0, 130.0)
        lookahead_ms = 1.5
        stereo_link = 1.00
        hold_ms = 0.0
        rms_mix = 0.50
        rms_len = 60.0
        range_db = clamp(7.0 + 0.12 * spread, 6.0, 10.0)
        sc_lpf = 20000.0
        sc_shelf_db = 0.0
    elif cls == 8:  # HORNS: fast enough to tame blasts, keeps the bite, shelf eases the brassy top
        target_gr = clamp(3.5 + 0.15 * spread + 0.08 * (crest - 11.0), 3.0, 6.5)
        ratio = clamp(4.0 + 0.15 * spread, 4.0, 7.0)
        attack_ms = clamp(8.0 + 0.5 * (attack_sharp - 4.0), 5.0, 14.0)
        release_ms = clamp(140.0 - 8.0 * trans_density, 90.0, 180.0)
        knee_db = clamp(7.0 + 0.2 * spread, 6.0, 11.0)
        sc_hpf = clamp(90.0 + 120.0 * sub_ratio, 90.0, 150.0)
        lookahead_ms = 1.5
        stereo_link = 1.00
        hold_ms = 0.0
        rms_mix = 0.30
        rms_len = 30.0
        range_db = clamp(9.0 + 0.15 * spread, 8.0, 14.0)
        sc_lpf = 20000.0
        sc_shelf_db = clamp((high_ratio - 0.08) * 25.0, 0.0, 3.0)
    elif cls == 9:  # ORGAN: sustained chords; steady Opto levelling, slow enough that the swell pedal still works
        target_gr = clamp(2.0 + 0.10 * spread + 0.05 * (crest - 10.0), 1.5, 3.8)
        ratio = clamp(2.2 + 0.06 * spread, 2.0, 3.2)
        attack_ms = clamp(20.0 + 0.8 * (crest - 10.0), 12.0, 35.0)
        release_ms = clamp(200.0 - 10.0 * trans_density, 140.0, 260.0)
        knee_db = clamp(10.0 + 0.2 * spread, 9.0, 14.0)
        sc_hpf = clamp(70.0 + 120.0 * sub_ratio, 70.0, 130.0)  # keeps pedal notes from pumping the chords
        lookahead_ms = 1.0
        stereo_link = clamp(0.95 - 0.30 * stereo_w, 0.80, 0.95)
        hold_ms = 0.0
        rms_mix = 0.45
        rms_len = 55.0
        range_db = clamp(6.5 + 0.12 * spread, 6.0, 10.0)
        sc_lpf = 20000.0
        sc_shelf_db = 0.0
    elif cls == 10:  # PAD: barely moving, wide; very gentle glue with a long RMS so it never breathes
        target_gr = clamp(1.6 + 0.08 * spread, 1.5, 3.0)
        ratio = clamp(1.8 + 0.05 * spread, 1.6, 2.6)
        attack_ms = clamp(30.0 + 1.0 * (crest - 9.0), 20.0, 50.0)
        release_ms = clamp(260.0 - 12.0 * trans_density, 180.0, 320.0)
        knee_db = clamp(12.0 + 0.2 * spread, 11.0, 15.0)
        sc_hpf = clamp(90.0 + 120.0 * sub_ratio, 90.0, 150.0)
        lookahead_ms = 1.5
        stereo_link = clamp(0.90 - 0.40 * stereo_w, 0.65, 0.90)
        hold_ms = 0.0
        rms_mix = 0.60
        rms_len = 75.0
        range_db = clamp(5.0 + 0.10 * spread, 4.5, 8.0)
        sc_lpf = 20000.0
        sc_shelf_db = 0.0
    elif cls == 11:  # WOODWINDS: sax, flute, clarinet: dynamic, breathy lines; Opto evening, breath eased by the shelf
        target_gr = clamp(3.2 + 0.16 * spread + 0.08 * (crest - 10.0), 2.8, 6.0)
        ratio = clamp(3.0 + 0.12 * spread, 3.0, 4.8)
        attack_ms = clamp(10.0 - 0.4 * (attack_sharp - 4.0), 6.0, 15.0)
        release_ms = clamp(150.0 - 9.0 * trans_density, 100.0, 180.0)
        knee_db = clamp(8.0 + 0.2 * spread, 7.0, 12.0)
        sc_hpf = clamp(100.0 + 150.0 * sub_ratio, 100.0, 160.0)
        lookahead_ms = 1.5
        stereo_link = 1.00
        hold_ms = 0.0
        rms_mix = 0.32
        rms_len = 30.0
        range_db = clamp(8.5 + 0.15 * spread, 8.0, 13.0)
        sc_lpf = 20000.0
        sc_shelf_db = clamp((high_ratio - 0.06) * 30.0, 0.0, 3.0)
    else:  # BUS / MIX: gentle glue + musical RMS detector + tight 4..8 dB Range safety cap
        target_gr = clamp(2.0 + 0.20 * spread + 0.08 * (crest - 7.0), 1.8, 4.2)
        ratio = clamp(1.6 + 0.10 * spread, 1.5, 2.6)
        attack_ms = clamp(24.0 + 1.1 * (crest - 7.0) + 0.6 * trans_density, 20.0, 38.0)
        release_ms = clamp(160.0 - 9.0 * trans_density + 40.0 * (sub_ratio - 0.25), 90.0, 195.0)
        knee_db = clamp(8.0 + 0.4 * spread, 7.0, 12.5)
        sc_hpf = clamp(80.0 + 130.0 * sub_ratio, 85.0, 140.0)
        lookahead_ms = clamp(1.5 + 0.12 * (crest - 6.0), 1.2, 2.8)
        stereo_link = clamp(0.86 - 0.55 * stereo_w, 0.58, 0.85)
        hold_ms = 0.0
        rms_mix = clamp(0.62 - 0.025 * (crest - 15.5), 0.45, 0.75)
        rms_len = clamp(55.0 - 3.0 * (trans_density - 4.2), 35.0, 80.0)
        range_db = clamp(4.2 + 0.18 * spread, 4.0, 8.0)
        sc_lpf = 20000.0
        sc_shelf_db = 0.0

    u_gr = clamp((target_gr - 1.5) / 8.5, 0.02, 0.98)
    u_ratio = clamp((ratio - 1.2) / 8.8, 0.02, 0.98)
    u_att = clamp(math.log(attack_ms / 0.5) / math.log(120.0), 0.02, 0.98)
    u_rel = clamp(math.log(release_ms / 25.0) / math.log(16.0), 0.02, 0.98)
    u_knee = clamp(knee_db / 16.0, 0.0, 0.98)
    u_hpf = clamp((sc_hpf - 20.0) / 180.0, 0.0, 0.98)
    u_look = clamp(lookahead_ms / 6.0, 0.01, 0.98)
    u_link = clamp((stereo_link - 0.40) / 0.60, 0.02, 0.99)
    u_hold = clamp(hold_ms / 60.0, 0.01, 0.98)
    u_rmsmix = clamp(rms_mix, 0.01, 0.98)
    u_rmslen = clamp(math.log(rms_len / 5.0) / math.log(30.0), 0.02, 0.98)
    u_range = clamp((range_db - 3.0) / 45.0, 0.02, 0.98)
    u_lpf = clamp(math.log(sc_lpf / 1000.0) / math.log(20.0), 0.02, 0.99)
    u_shelf = clamp(sc_shelf_db / 6.0, 0.01, 0.98)
    return [
        u_gr, u_ratio, u_att, u_rel, u_knee, u_hpf, u_look, u_link,
        u_hold, u_rmsmix, u_rmslen, u_range, u_lpf, u_shelf,
    ]


def sample_example(rng: random.Random, cls: int) -> tuple[list[float], int, list[float]]:
    """Synthetic fallback when no real feature CSV is available: invented feature ranges per class."""
    rms_p50 = rng.uniform(-30.0, -9.0)
    if cls == 0:
        spread, crest = rng.uniform(7.5, 18.5), rng.uniform(9.0, 15.5)
        trans_density, attack_sharp, decay_rate = rng.uniform(1.0, 4.2), rng.uniform(2.2, 6.8), rng.uniform(0.8, 2.8)
        sub_ratio, mid_ratio, high_ratio, stereo_w = rng.uniform(0.01, 0.14), rng.uniform(0.52, 0.84), rng.uniform(0.06, 0.28), rng.uniform(0.00, 0.14)
    elif cls == 1:
        spread, crest = rng.uniform(6.0, 16.0), rng.uniform(13.5, 22.5)
        trans_density, attack_sharp, decay_rate = rng.uniform(3.2, 10.5), rng.uniform(6.2, 15.5), rng.uniform(2.4, 7.0)
        sub_ratio, mid_ratio, high_ratio, stereo_w = rng.uniform(0.16, 0.46), rng.uniform(0.20, 0.48), rng.uniform(0.12, 0.42), rng.uniform(0.05, 0.38)
    elif cls == 2:
        spread, crest = rng.uniform(3.0, 11.5), rng.uniform(4.8, 12.0)
        trans_density, attack_sharp, decay_rate = rng.uniform(0.8, 4.5), rng.uniform(1.5, 6.5), rng.uniform(0.5, 2.4)
        sub_ratio, mid_ratio, high_ratio, stereo_w = rng.uniform(0.54, 0.90), rng.uniform(0.06, 0.34), rng.uniform(0.005, 0.07), rng.uniform(0.00, 0.08)
    else:
        spread, crest = rng.uniform(2.5, 9.5), rng.uniform(6.2, 13.2)
        trans_density, attack_sharp, decay_rate = rng.uniform(1.8, 6.2), rng.uniform(2.5, 7.2), rng.uniform(0.9, 3.0)
        sub_ratio, mid_ratio, high_ratio, stereo_w = rng.uniform(0.22, 0.44), rng.uniform(0.30, 0.52), rng.uniform(0.08, 0.26), rng.uniform(0.16, 0.52)

    rms_p90 = rms_p50 + 0.46 * spread + rng.uniform(-0.6, 0.6)
    rms_p10 = rms_p90 - spread
    overall_rms = rms_p50 + 0.15 * spread
    peak_db = min(-0.1, overall_rms + crest)
    crest_actual = max(2.0, peak_db - overall_rms)
    kw_tilt = -2.4 * sub_ratio + 1.2 * mid_ratio + 2.2 * high_ratio
    lufs = overall_rms + kw_tilt + rng.uniform(-0.4, 0.4)
    feats = [
        lufs, peak_db, rms_p90, rms_p50, rms_p10,
        crest_actual, spread, trans_density, attack_sharp, decay_rate,
        sub_ratio, mid_ratio, high_ratio, stereo_w,
    ]
    feats += [0.0] * (FEAT_DIM - BASE_DIM)  # no invented tone features
    return feats, cls, rule_targets(cls, feats)


def load_real(csv_paths: list[pathlib.Path], rng: random.Random) -> tuple[list, list]:
    """Rows from tools/features.cpp (`justcomp_features extract` / `extract-slakh`):
    split,song,stem,label,window_s,f0..f13.

    Training rows get a random gain (-12..+6 dB on the 5 level features). How loud a track is says nothing about
    what instrument it is, and the two datasets are mixed to different levels; without this the classifier could
    learn "quiet = Slakh = not vocal". Stereo width is randomised for the same reason (see below)."""
    import csv
    train, test = [], []
    for csv_path in csv_paths:
        with csv_path.open(newline="") as fh:
            for row in csv.DictReader(fh):
                feats = [float(row[f"f{i}"]) for i in range(FEAT_DIM)]
                if not all(math.isfinite(v) for v in feats):
                    continue
                cls = int(row["label"])
                if cls < 0 or cls >= NUM_CLASSES:
                    continue
                if row["split"] == "train":
                    gain = rng.uniform(-12.0, 6.0)
                    feats = [v + gain if d < 5 else v for d, v in enumerate(feats)]
                    # Slakh renders every instrument in mono, while real recordings are often stereo (doubled
                    # guitars, stereo keys, room mics). Random width on all training rows stops width meaning "not Slakh"
                    # (randomising Slakh rows only scored worse: 76% vs 80%).
                    feats[13] = rng.uniform(0.0, 0.45)
                    train.append((feats, cls, rule_targets(cls, feats)))
                else:
                    test.append((feats, cls, rule_targets(cls, feats)))
    return train, test


class AdamParam:
    def __init__(self, n: int, scale: float, rng: random.Random):
        self.v = [rng.gauss(0.0, scale) for _ in range(n)]
        self.g = [0.0] * n
        self.m = [0.0] * n
        self.s = [0.0] * n

    def zero_grad(self) -> None:
        for i in range(len(self.g)):
            self.g[i] = 0.0

    def step(self, lr: float, step_num: int, inv_batch: float) -> None:
        b1, b2, eps = 0.9, 0.999, 1e-8
        bc1 = 1.0 - (b1 ** step_num)
        bc2 = 1.0 - (b2 ** step_num)
        for i in range(len(self.v)):
            grad = self.g[i] * inv_batch
            self.m[i] = b1 * self.m[i] + (1.0 - b1) * grad
            self.s[i] = b2 * self.s[i] + (1.0 - b2) * (grad * grad)
            m_hat = self.m[i] / bc1
            s_hat = self.s[i] / bc2
            self.v[i] -= lr * m_hat / (math.sqrt(s_hat) + eps)


def fmt_array(name: str, vals: list[float]) -> str:
    cols = 8
    lines = []
    for i in range(0, len(vals), cols):
        chunk = ", ".join(f"{v:.6f}f" for v in vals[i:i + cols])
        lines.append(f"    {chunk}")
    body = ",\n".join(lines)
    return f"inline constexpr std::array<float, {len(vals)}> {name} {{\n{body}\n}};\n"


def main() -> None:
    import argparse
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--data", type=pathlib.Path, nargs="+",
                        help="features CSV from `justcomp_features extract` (real stems); omit for the synthetic fallback")
    args = parser.parse_args()
    rng = random.Random(42)

    if args.data:
        train_raw, val_raw = load_real(args.data, rng)
        print(f"Real data: {len(train_raw)} training windows, {len(val_raw)} held-out windows (test songs)")
        cls_steps, reg_steps = 16000, 4400  # 12 classes: more steps so the settings net still matches its rules
    else:
        # Synthetic fallback only invents the original 4 sources.
        train_raw = [sample_example(rng, i % 4) for i in range(2400)]
        val_raw = [sample_example(rng, i % 4) for i in range(400)]
        cls_steps, reg_steps = 350, 800
    rng.shuffle(train_raw)

    feat_mean = [0.0] * FEAT_DIM
    feat_std = [0.0] * FEAT_DIM
    for feats, _, _ in train_raw:
        for d in range(FEAT_DIM):
            feat_mean[d] += feats[d]
    for d in range(FEAT_DIM):
        feat_mean[d] /= len(train_raw)
    for feats, _, _ in train_raw:
        for d in range(FEAT_DIM):
            diff = feats[d] - feat_mean[d]
            feat_std[d] += diff * diff
    for d in range(FEAT_DIM):
        feat_std[d] = max(1e-4, math.sqrt(feat_std[d] / len(train_raw)))

    def norm_set(dataset):
        out = []
        for feats, cls, targets in dataset:
            z = [clamp((feats[d] - feat_mean[d]) / feat_std[d], -4.0, 4.0) for d in range(FEAT_DIM)]
            out.append((z, cls, targets, feats))
        return out

    train_data = norm_set(train_raw)
    val_data = norm_set(val_raw)
    if not val_data:
        raise RuntimeError("Validation dataset is empty; cannot evaluate or export weights.")

    cls_w1 = AdamParam(CLS_H * FEAT_DIM, math.sqrt(2.0 / FEAT_DIM), rng)
    cls_b1 = AdamParam(CLS_H, 0.0, rng)
    cls_w2 = AdamParam(NUM_CLASSES * CLS_H, math.sqrt(2.0 / CLS_H), rng)
    cls_b2 = AdamParam(NUM_CLASSES, 0.0, rng)

    # Class-balanced batches: real data has many more mixture/vocal windows than bass ones.
    by_class = [[ex for ex in train_data if ex[1] == c] for c in range(NUM_CLASSES)]
    def balanced_batch(n: int):
        return [rng.choice(by_class[i % NUM_CLASSES]) for i in range(n) if by_class[i % NUM_CLASSES]]

    batch_size = 60  # 5 per class
    for step in range(1, cls_steps + 1):
        cls_w1.zero_grad(); cls_b1.zero_grad(); cls_w2.zero_grad(); cls_b2.zero_grad()
        batch = balanced_batch(batch_size)
        if not batch:
            raise RuntimeError("Training batch is empty.")
        for z, y, *_ in batch:
            a1 = [0.0] * CLS_H
            h1 = [0.0] * CLS_H
            for o in range(CLS_H):
                acc = cls_b1.v[o]
                row = o * FEAT_DIM
                for i in range(FEAT_DIM):
                    acc += cls_w1.v[row + i] * z[i]
                a1[o] = acc
                h1[o] = silu(acc)

            logits = [0.0] * NUM_CLASSES
            for c in range(NUM_CLASSES):
                acc = cls_b2.v[c]
                row = c * CLS_H
                for i in range(CLS_H):
                    acc += cls_w2.v[row + i] * h1[i]
                logits[c] = acc

            m_log = max(logits)
            exps = [math.exp(l - m_log) for l in logits]
            s_exp = sum(exps)
            probs = [e / s_exp for e in exps]

            dh1 = [0.0] * CLS_H
            for c in range(NUM_CLASSES):
                dl = probs[c] - (1.0 if c == y else 0.0)
                cls_b2.g[c] += dl
                row = c * CLS_H
                for i in range(CLS_H):
                    cls_w2.g[row + i] += dl * h1[i]
                    dh1[i] += dl * cls_w2.v[row + i]

            for o in range(CLS_H):
                da = dh1[o] * d_silu(a1[o])
                cls_b1.g[o] += da
                row = o * FEAT_DIM
                for i in range(FEAT_DIM):
                    cls_w1.g[row + i] += da * z[i]

        lr = 0.012 if step < int(cls_steps * 0.63) else 0.004
        for p in (cls_w1, cls_b1, cls_w2, cls_b2):
            p.step(lr, step, 1.0 / len(batch))

    def predict_probs(z: list[float]) -> list[float]:
        h1 = [silu(cls_b1.v[o] + sum(cls_w1.v[o * FEAT_DIM + i] * z[i] for i in range(FEAT_DIM))) for o in range(CLS_H)]
        logits = [cls_b2.v[c] + sum(cls_w2.v[c * CLS_H + i] * h1[i] for i in range(CLS_H)) for c in range(NUM_CLASSES)]
        m_log = max(logits)
        exps = [math.exp(l - m_log) for l in logits]
        s_exp = sum(exps)
        return [e / s_exp for e in exps]

    confusion = [[0] * NUM_CLASSES for _ in range(NUM_CLASSES)]
    for z, y, *_ in val_data:
        p = predict_probs(z)
        confusion[y][max(range(NUM_CLASSES), key=lambda c: p[c])] += 1
    correct = sum(confusion[c][c] for c in range(NUM_CLASSES))
    print(f"Classifier validation accuracy: {correct}/{len(val_data)} ({100.0 * correct / len(val_data):.1f}%)")
    names = ["Vocal", "Drums", "Bass", "Bus", "Guitar", "Keys", "Synth", "Strings", "Horns", "Organ", "Pad", "Wind"]
    print("  truth \\ pred " + "".join(f"{n:>8}" for n in names))
    for c in range(NUM_CLASSES):
        print(f"  {names[c]:<12}" + "".join(f"{v:>8}" for v in confusion[c]))

    reg_w1 = AdamParam(REG_H1 * REG_IN, math.sqrt(2.0 / REG_IN), rng)
    reg_b1 = AdamParam(REG_H1, 0.0, rng)
    reg_w2 = AdamParam(REG_H2 * REG_H1, math.sqrt(2.0 / REG_H1), rng)
    reg_b2 = AdamParam(REG_H2, 0.0, rng)
    reg_w3 = AdamParam(REG_OUT * REG_H2, math.sqrt(1.0 / REG_H2), rng)
    reg_b3 = AdamParam(REG_OUT, 0.0, rng)

    for step in range(1, reg_steps + 1):
        for p in (reg_w1, reg_b1, reg_w2, reg_b2, reg_w3, reg_b3):
            p.zero_grad()
        batch = balanced_batch(batch_size)
        if not batch:
            raise RuntimeError("Training batch is empty.")
        for z, y, targets, raw_feats in batch:
            r_draw = rng.random()
            if r_draw < 0.30:
                # Manual profile override on any signal: teach regressor to obey explicit profile choice cleanly.
                y_eff = rng.randrange(NUM_CLASSES)
                cond = [1.0 if c == y_eff else 0.0 for c in range(NUM_CLASSES)]
                tgt = rule_targets(y_eff, raw_feats)
            elif r_draw < 0.65:
                cond = [1.0 if c == y else 0.0 for c in range(NUM_CLASSES)]
                tgt = targets
            else:
                cond = predict_probs(z)
                tgt = targets
            x = z[:BASE_DIM] + cond

            a1 = [0.0] * REG_H1
            h1 = [0.0] * REG_H1
            for o in range(REG_H1):
                acc = reg_b1.v[o]
                row = o * REG_IN
                for i in range(REG_IN):
                    acc += reg_w1.v[row + i] * x[i]
                a1[o] = acc
                h1[o] = silu(acc)

            a2 = [0.0] * REG_H2
            h2 = [0.0] * REG_H2
            for o in range(REG_H2):
                acc = reg_b2.v[o]
                row = o * REG_H1
                for i in range(REG_H1):
                    acc += reg_w2.v[row + i] * h1[i]
                a2[o] = acc
                h2[o] = silu(acc)

            dh2 = [0.0] * REG_H2
            for o in range(REG_OUT):
                acc = reg_b3.v[o]
                row = o * REG_H2
                for i in range(REG_H2):
                    acc += reg_w3.v[row + i] * h2[i]
                pred = sigmoid(acc)
                da3 = (pred - tgt[o]) * pred * (1.0 - pred)
                reg_b3.g[o] += da3
                for i in range(REG_H2):
                    reg_w3.g[row + i] += da3 * h2[i]
                    dh2[i] += da3 * reg_w3.v[row + i]

            dh1 = [0.0] * REG_H1
            for o in range(REG_H2):
                da2 = dh2[o] * d_silu(a2[o])
                reg_b2.g[o] += da2
                row = o * REG_H1
                for i in range(REG_H1):
                    reg_w2.g[row + i] += da2 * h1[i]
                    dh1[i] += da2 * reg_w2.v[row + i]

            for o in range(REG_H1):
                da1 = dh1[o] * d_silu(a1[o])
                reg_b1.g[o] += da1
                row = o * REG_IN
                for i in range(REG_IN):
                    reg_w1.g[row + i] += da1 * x[i]

        lr = 0.010 if step < int(reg_steps * 0.67) else 0.003
        for p in (reg_w1, reg_b1, reg_w2, reg_b2, reg_w3, reg_b3):
            p.step(lr, step, 1.0 / len(batch))

    se_sum = 0.0
    for z, y, targets, _ in val_data:
        x = z[:BASE_DIM] + [1.0 if c == y else 0.0 for c in range(NUM_CLASSES)]
        h1 = [silu(reg_b1.v[o] + sum(reg_w1.v[o * REG_IN + i] * x[i] for i in range(REG_IN))) for o in range(REG_H1)]
        h2 = [silu(reg_b2.v[o] + sum(reg_w2.v[o * REG_H1 + i] * h1[i] for i in range(REG_H1))) for o in range(REG_H2)]
        preds = [sigmoid(reg_b3.v[o] + sum(reg_w3.v[o * REG_H2 + i] * h2[i] for i in range(REG_H2))) for o in range(REG_OUT)]
        for o in range(REG_OUT):
            se_sum += (preds[o] - targets[o]) ** 2
    rmse = math.sqrt(se_sum / (len(val_data) * REG_OUT))
    print(f"Regressor validation RMSE (0..1 scale, {REG_OUT} targets): {rmse:.4f}")

    out_path = pathlib.Path(__file__).resolve().parent.parent / "src" / "core" / "ModelWeights.h"
    header = (
        "// Auto-generated by scripts/train_model.py — do not edit by hand.\n"
        + (f"// Trained on real stems: {', '.join(p.name for p in args.data)} ({len(train_raw)} windows; classifier held-out accuracy "
           f"{100.0 * correct / len(val_data):.1f}%).\n" if args.data else "// Trained on synthetic data (no --data given).\n")
        + "#pragma once\n\n"
        "#include <array>\n\n"
        "namespace justcomp::model\n{\n"
        f"constexpr int kFeatDim = {FEAT_DIM};\n"
        f"constexpr int kNumClasses = {NUM_CLASSES};\n"
        f"constexpr int kClsHidden = {CLS_H};\n"
        f"constexpr int kRegIn = {REG_IN};\n"
        f"constexpr int kRegHidden1 = {REG_H1};\n"
        f"constexpr int kRegHidden2 = {REG_H2};\n"
        f"constexpr int kRegOut = {REG_OUT};\n\n"
        + fmt_array("kFeatMean", feat_mean) + "\n"
        + fmt_array("kFeatStd", feat_std) + "\n"
        + fmt_array("kClsW1", cls_w1.v) + "\n"
        + fmt_array("kClsB1", cls_b1.v) + "\n"
        + fmt_array("kClsW2", cls_w2.v) + "\n"
        + fmt_array("kClsB2", cls_b2.v) + "\n"
        + fmt_array("kRegW1", reg_w1.v) + "\n"
        + fmt_array("kRegB1", reg_b1.v) + "\n"
        + fmt_array("kRegW2", reg_w2.v) + "\n"
        + fmt_array("kRegB2", reg_b2.v) + "\n"
        + fmt_array("kRegW3", reg_w3.v) + "\n"
        + fmt_array("kRegB3", reg_b3.v)
        + "} // namespace justcomp::model\n"
    )
    out_path.write_text(header, encoding="utf-8")
    print(f"Wrote {out_path} ({len(header)} bytes)")


if __name__ == "__main__":
    main()
