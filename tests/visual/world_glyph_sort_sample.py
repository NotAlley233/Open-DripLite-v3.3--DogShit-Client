"""Compare the complete world-font and optional screen-font sort permutations with both captures."""

import argparse
from itertools import product
from pathlib import Path
import random
import struct
import subprocess
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_64

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import Image, Sample, load_base


class WorldSortSample(Sample):
    records = Sample.heap
    record = struct.Struct("<68xII36x")
    entry = 0x20d20

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.base = load_base(image)
        self.cpu.mem_map(self.base, len(image.data))
        self.cpu.mem_write(self.base, image.data)
        self.cpu.mem_map(self.memory, self.allocation_end - self.memory)
        self.put("B", self.stack + 0x28, 1)

    def sort(self, styles, depth):
        data = b"".join(self.record.pack(index, style) for index, style in enumerate(styles))
        if data:
            self.cpu.mem_write(self.records, data)
        last = self.records + len(data)
        if depth < 0:
            depth = 2 * max(len(styles).bit_length() - 1, 0)
        self.call(self.entry, self.records, last, self.owner, depth, budget=50000000)
        if not data:
            return ()
        rows = tuple(self.record.iter_unpack(self.cpu.mem_read(self.records, len(data))))
        assert sorted(rows) == list(enumerate(styles)), "captured sort changed a glyph"
        return tuple(index for index, _ in rows)


class ScreenSortSample(WorldSortSample):
    record = struct.Struct("<36xII20x")
    entry = 0x25a30


def cases():
    rng = random.Random(0x20d20)
    for size in range(6):
        yield from ((-1, styles) for styles in product(range(3), repeat=size))
    sizes = (*range(6, 50), 63, 64, 65, *range(123, 134), 255, 256, 257, 511, 512, 513,
             999, 1000, 1023, 1024, 1025, 4095, 4096, 4097, 9999, 10000, 10001)
    for size in sizes:
        yield -1, (0,) * size
        yield -1, tuple(2 if index < size // 2 else 0 for index in range(size))
        yield -1, tuple(index % 4 for index in range(size))
        yield -1, tuple((3 - index % 7) & 0xffffffff for index in range(size))
        yield -1, tuple(rng.randrange(4) for _ in range(size))
        yield -1, tuple(rng.randrange(1 << 32) for _ in range(size))
        keys = sorted(rng.randrange(16) for _ in range(size))
        for _ in range(min(12, size // 3)):
            first, second = rng.sample(range(size), 2)
            keys[first], keys[second] = keys[second], keys[first]
        yield -1, tuple(keys)
    for size in (24, 25, 26, 49, 128, 129, 257, 1025, 10001):
        for depth in (0, 1, 2):
            yield depth, (0,) * size
            yield depth, tuple(rng.randrange(4) for _ in range(size))


def compiled_orders(executable, inputs):
    lines = (
        " ".join(map(str, (depth, len(styles), *styles)))
        for depth, styles in inputs
    )
    result = subprocess.run([str(executable.resolve())], input="\n".join(lines), text=True,
                            capture_output=True, check=True)
    return [tuple(map(int, line.split())) for line in result.stdout.splitlines()]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--screen", action="store_true", help="Also compare the 64-byte screen glyph records")
    args = parser.parse_args()
    inputs = list(cases())
    expected = compiled_orders(args.trace, inputs)
    comparisons = [("world", WorldSortSample)]
    if args.screen:
        comparisons.append(("screen", ScreenSortSample))
    for path in args.images:
        image = Image(path)
        for name, sample_type in comparisons:
            sample = sample_type(image)
            for index, ((depth, styles), actual) in enumerate(zip(inputs, expected, strict=True)):
                captured = sample.sort(styles, depth)
                if captured != actual:
                    mismatch = next(i for i, pair in enumerate(zip(captured, actual, strict=True))
                                    if pair[0] != pair[1])
                    raise AssertionError(
                        f"{path.parent}, {name}, case {index}, size {len(styles)}, depth {depth}, "
                        f"slot {mismatch}: captured {captured[mismatch]}, reconstructed {actual[mismatch]}"
                    )
            print(f"{path.parent}: all {len(inputs)} {name} glyph permutations match")
