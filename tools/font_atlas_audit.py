"""Validate the recovered HUD font metrics against the RGBA atlases."""

import argparse
from pathlib import Path
import struct
import sys


def read_atlas(path):
    data = path.read_bytes()
    width, height = struct.unpack_from("<II", data, 0)
    if len(data) != 8 + width * height * 4:
        raise ValueError(f"{path.name}: unexpected RGBA byte count")
    return width, height


def read_metrics(path, mode):
    data = path.read_bytes()
    glyphs = []
    kerning = []
    if mode == 2:
        uv, uv_height, base, line_height, padding, count = struct.unpack_from(">6I", data, 0)
        offset = 24
        for _ in range(count):
            symbol = data[offset]
            x, y = struct.unpack_from(">2i", data, offset + 1)
            offset += 9
            glyphs.append((symbol, x, y, 16, 16, 0, 0, 16))
        if offset != len(data):
            raise ValueError(f"{path.name}: {len(data) - offset} trailing bytes")
        return uv, uv_height, base, line_height, padding, glyphs, kerning
    if mode not in (0, 1):
        return None
    uv, base, line_height, padding, count = struct.unpack_from(">5I", data, 0)
    offset = 20
    for _ in range(count):
        symbol = data[offset]
        values = struct.unpack_from(">7i", data, offset + 1)
        offset += 29
        glyphs.append((symbol, *values))
    kerning_count = 0 if mode == 1 else struct.unpack_from(">I", data, offset)[0]
    offset += 0 if mode == 1 else 4
    for _ in range(kerning_count):
        pair = struct.unpack_from(">H", data, offset)[0]
        adjustment = struct.unpack_from(">i", data, offset + 2)[0]
        offset += 6
        kerning.append((pair, adjustment))
    if offset != len(data):
        raise ValueError(f"{path.name}: {len(data) - offset} trailing bytes")
    return uv, base, line_height, padding, glyphs, kerning


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    try:
        atlas0 = read_atlas(args.directory / "atlas-0.rgba8")
        atlas1 = read_atlas(args.directory / "atlas-1.rgba8")
        atlas2 = read_atlas(args.directory / "atlas-2.rgba8")
        metrics0 = read_metrics(args.directory / "metrics-0.bin", 0)
        metrics1 = read_metrics(args.directory / "metrics-1.bin", 1)
        metrics2 = read_metrics(args.directory / "metrics-2.bin", 2)
        assert atlas0 == (1148, 1148), atlas0
        assert atlas1 == (512, 512), atlas1
        assert atlas2 == (768, 16), atlas2
        for symbol, x, y, width, height, bx, by, advance in metrics0[4]:
            assert 0 <= x and 0 <= y and x + width <= atlas0[0] and y + height <= atlas0[1], symbol
        for symbol, x, y, width, height, bx, by, advance in metrics1[4]:
            assert 0 <= x and 0 <= y and x + width <= atlas1[0] and y + height <= atlas1[1], symbol
        for symbol, x, y, width, height, bx, by, advance in metrics2[5]:
            assert symbol and x == (symbol - 1) * 16 and y == 0, symbol
            assert x + width <= atlas2[0] and y + height <= atlas2[1], symbol
        print(f"atlas-0 {atlas0[0]}x{atlas0[1]}, metrics-0 {len(metrics0[4])} glyphs, "
              f"{len(metrics0[5])} kerning pairs")
        print(f"atlas-1 {atlas1[0]}x{atlas1[1]}, metrics-1 {len(metrics1[4])} icon glyphs")
        print(f"atlas-2 {atlas2[0]}x{atlas2[1]}, metrics-2 {len(metrics2[5])} fixed 16x16 glyphs")
        print("font atlas audit passed")
        return 0
    except (OSError, ValueError, AssertionError, struct.error) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
