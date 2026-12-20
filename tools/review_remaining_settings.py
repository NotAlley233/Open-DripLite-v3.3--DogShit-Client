#!/usr/bin/env python3
"""Read name-tag conditions and search Options labels in the two approved memory images."""

import argparse
import json
from pathlib import Path
import struct

if __package__:
    from .image_index import Image, make_decoder
else:
    from image_index import Image, make_decoder


ROOT = Path(__file__).resolve().parents[1]
IMAGES = {
    "1.8.9": ROOT / "1.8.9" / "driplite-candidate.memory.bin",
    "1.21.4": ROOT / "1.21.4" / "driplite-candidate.memory.bin",
}
RVAS = (0xA1124, 0xA5140, 0xA5224, 0xA5293)
LABELS = ("OBS proof", "proof visuals", "Hide loader", "Bloom", "Graphics", "Fancy", "Fast")

# Each comparison is against zero. Keep the two record filters separate from
# the phase-2 boolean passed to the host, whose downstream use is unknown.
GUARDS = {
    0xA5224: ("show_invisible", 0x248, "jne", 0xA5237),
    0xA522E: ("record.invisible", 0xF5, "jne", 0xA520B),
    0xA523A: ("exclusions_enabled", 0x618, "je", 0xA5200),
    0xA5243: ("hide_excluded", 0x624, "je", 0xA5200),
    0xA524C: ("record.excluded", 0xF1, "jne", 0xA520B),
    0xA87FB: ("name_tags_enabled", 0x23C, "je", 0xA881E),
    0xA8804: ("phase_2_bridge_flag", 0x259, "je", 0xA881E),
}


def read_guards(image):
    decoder = make_decoder()
    guards = {}
    for rva, (name, offset, branch, target) in GUARDS.items():
        cmp, jump = decoder.disasm(image.read(rva, 16), rva, count=2)
        if (cmp.mnemonic != "cmp" or cmp.operands[0].size != 1 or
                cmp.operands[0].mem.disp != offset or cmp.operands[1].imm != 0 or
                jump.mnemonic != branch or jump.operands[0].imm != target):
            raise ValueError(f"{rva:#x}: unexpected {name} condition")
        guards[hex(rva)] = f"{name}: {cmp.mnemonic} {cmp.op_str}, {jump.mnemonic} {jump.op_str}"
    return guards


def text_hits(data):
    hits = {}
    for label in LABELS:
        for encoding in ("ascii", "utf-16-le"):
            offset = data.find(label.encode(encoding))
            if offset >= 0:
                hits[f"{label}/{encoding}"] = offset
    raw_obs = data.find(b"OBS")
    if raw_obs >= 0:
        window = data[max(0, raw_obs - 8):raw_obs + 11]
        hits["OBS/raw"] = {"offset": raw_obs, "printable_window": all(32 <= byte < 127 for byte in window)}
    return hits


def review():
    entries, guards, hits = {}, {}, {}
    for version, path in IMAGES.items():
        # These are mapped snapshots. Image.read uses the RVA as a bounded byte offset.
        image = Image(path)
        entries[version] = {hex(rva): image.read(rva, 32).hex() for rva in RVAS}
        guards[version] = read_guards(image)
        hits[version] = text_hits(image.data)
    return {
        "rva_bytes": entries,
        "rva_lengths": {version: len(bytes.fromhex(values[hex(RVAS[0])])) for version, values in entries.items()},
        "rva_identical": {key: value == entries["1.21.4"][key] for key, value in entries["1.8.9"].items()},
        "name_tag_guards": guards,
        "text_hits": hits,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--json", action="store_true", help="machine-readable output")
    args = parser.parse_args()
    try:
        report = review()
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"{error}\n")

    if args.json:
        print(json.dumps(report, ensure_ascii=False, indent=2))
    else:
        for version, values in report["rva_bytes"].items():
            print(f"{version} RVA bytes: " + ", ".join(f"{rva}:{data}" for rva, data in values.items()))
            for rva, condition in report["name_tag_guards"][version].items():
                print(f"  {rva} {condition}")
            print(f"  Options text hits: {report['text_hits'][version] or 'none'}")
        print("RVA identical:", report["rva_identical"])
    return int(not all(report["rva_identical"].values()))


if __name__ == "__main__":
    raise SystemExit(main())
