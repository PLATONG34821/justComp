#!/usr/bin/env python3
# /// script
# dependencies = ["PyYAML==6.0.3"]
# ///
"""
Relabel Slakh2100 feature rows with justComp's 12 source classes, using each track's metadata.yaml, without
re-extracting the audio (rows written by an older `justcomp_features extract-slakh` keep track + stem names).

  uv run scripts/relabel_slakh.py data/slakh/meta data/slakh_features.csv data/slakh_features12.csv

Labels (tools/features.cpp slakhLabel() writes the same ones on a fresh extraction):
  1 Drums, 2 Bass, 4 Guitar, 5 Keys (piano, mallets), 6 Synth (leads), 7 Strings, 8 Horns (brass),
  9 Organ, 10 Pad (synth pads), 11 Woodwinds (reed, pipe)
"""

from __future__ import annotations
import csv
import pathlib
import sys

import yaml

LABELS = {
    "Drums": 1, "Bass": 2, "Guitar": 4,
    "Piano": 5, "Chromatic Percussion": 5,
    "Synth Lead": 6, "Strings": 7, "Strings (continued)": 7, "Brass": 8,
    "Organ": 9, "Synth Pad": 10, "Reed": 11, "Pipe": 11,
}


def read_meta(path: pathlib.Path) -> dict[str, str]:
    """stem name (S00..) -> inst_class, for rendered stems."""
    try:
        data = yaml.load(path.read_text(encoding="utf-8"), Loader=getattr(yaml, "CSafeLoader", yaml.SafeLoader))
    except yaml.YAMLError as error:
        print(f"Invalid Slakh metadata {path}: {error}", file=sys.stderr)
        return {}
    stems = data.get("stems") if isinstance(data, dict) else None
    if not isinstance(stems, dict):
        return {}
    return {stem: meta["inst_class"] for stem, meta in stems.items()
            if isinstance(stem, str) and isinstance(meta, dict)
            and meta.get("audio_rendered") is True and isinstance(meta.get("inst_class"), str)}


def main() -> None:
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    meta_root, src, dst = (pathlib.Path(a) for a in sys.argv[1:])
    metas = {p.parent.name: p for p in meta_root.glob("*/*/metadata.yaml")}
    cache: dict[str, dict[str, str]] = {}
    counts: dict[int, int] = {}
    dropped = 0
    with src.open(newline="") as fin, dst.open("w", newline="") as fout:
        reader = csv.DictReader(fin)
        writer = csv.DictWriter(fout, fieldnames=reader.fieldnames, lineterminator="\n")
        writer.writeheader()
        for row in reader:
            track = row["song"].removeprefix("slakh_")
            if track not in cache:
                cache[track] = read_meta(metas[track]) if track in metas else {}
            label = LABELS.get(cache[track].get(row["stem"], ""), -1)
            if label < 0:
                dropped += 1
                continue
            row["label"] = str(label)
            counts[label] = counts.get(label, 0) + 1
            writer.writerow(row)
    print(f"wrote {dst}: " + ", ".join(f"label {k}: {v}" for k, v in sorted(counts.items())) + f"; dropped {dropped}")


if __name__ == "__main__":
    main()
