#!/usr/bin/env python3
"""
Relabel Slakh2100 feature rows with justComp's 12 source classes, using each track's metadata.yaml, without
re-extracting the audio (rows written by an older `justcomp_features extract-slakh` keep track + stem names).

  python3 scripts/relabel_slakh.py data/slakh/meta data/slakh_features.csv data/slakh_features12.csv

Labels (tools/features.cpp slakhLabel() writes the same ones on a fresh extraction):
  1 Drums, 2 Bass, 4 Guitar, 5 Keys (piano, mallets), 6 Synth (leads), 7 Strings, 8 Horns (brass),
  9 Organ, 10 Pad (synth pads), 11 Woodwinds (reed, pipe)
Standard library only.
"""

from __future__ import annotations
import csv
import pathlib
import sys

LABELS = {
    "Drums": 1, "Bass": 2, "Guitar": 4,
    "Piano": 5, "Chromatic Percussion": 5,
    "Synth Lead": 6, "Strings": 7, "Strings (continued)": 7, "Brass": 8,
    "Organ": 9, "Synth Pad": 10, "Reed": 11, "Pipe": 11,
}


def read_meta(path: pathlib.Path) -> dict[str, str]:
    """stem name (S00..) -> inst_class, for rendered stems (same parse as tools/features.cpp readSlakhMeta)."""
    out, stem, cls, rendered = {}, "", "", False
    def flush():
        if stem and rendered and cls:
            out[stem] = cls
    for line in path.read_text().splitlines():
        if line.startswith("  S") and line.endswith(":") and len(line) > 4 and line[3].isdigit():
            flush()
            stem, cls, rendered = line[2:-1], "", False
        elif "inst_class: " in line:
            cls = line.split("inst_class: ", 1)[1]
        elif "audio_rendered: true" in line:
            rendered = True
    flush()
    return out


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
        fout.write(",".join(reader.fieldnames) + "\n")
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
            # Same layout as tools/features.cpp writes (song always quoted), so `justcomp_features eval` reads it too.
            fout.write(",".join(f'"{row[k]}"' if k == "song" else row[k] for k in reader.fieldnames) + "\n")
    print(f"wrote {dst}: " + ", ".join(f"label {k}: {v}" for k, v in sorted(counts.items())) + f"; dropped {dropped}")


if __name__ == "__main__":
    main()
