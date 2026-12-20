"""Compare phase 2's complete material palette and rebuild decisions with both mirrors."""

import argparse
import sys
from pathlib import Path
import struct
import subprocess
from typing import NamedTuple

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


class Case(NamedTuple):
    mode: int
    span: int
    parameter: int
    validation: int
    colors: tuple

    def values(self):
        return (*self[:4], *(value for entry in self.colors for value in entry))


def cases():
    colors = tuple((1, bits(i + 0.125), bits(i / 16), bits(i + 0.75)) for i in range(13))
    first = Case(1, 12, bits(0.75), 1, colors)
    yield first
    toggled = first._replace(colors=((0, *colors[0][1:]), *colors[1:]))
    yield from (toggled for _ in range(22))
    red_blue = toggled._replace(colors=(*colors[:-1], (1, bits(-0.5), colors[-1][2], bits(2.0))))
    yield from (red_blue for _ in range(22))
    green = first._replace(colors=((1, bits(-0.25), bits(1.0), bits(-2)), *colors[1:]))
    yield green
    yield green._replace(mode=12, span=1)  # The XOR value stays equal, but the mode cache changes.
    yield green._replace(validation=255)
    yield green._replace(parameter=bits(0.0))
    yield green._replace(parameter=bits(-0.0))
    yield green._replace(colors=((1, 0x7fc01234, 0x7fc05678, bits(float("inf"))), *colors[1:]))
    yield green._replace(colors=tuple((0, *value[1:]) for value in colors), validation=0)


class PaletteSample(Sample):
    module = Sample.base + 0x12000

    def __init__(self, image):
        super().__init__(image)
        ready_ref = self.context + 0x110
        self.put("Q", ready_ref, self.context + 0x120)
        for slot in (0x10, 0x18, 0x28):
            self.put("Q", self.context + slot, ready_ref)
        self.put("i", self.module + 0x19f8, 20)
        self.put("i", self.module + 0x1a4c, -1)
        self.put("2I", self.module + 0x11f8, bits(1), 0)
        self.put("I", self.module + 0x15f8, bits(1))
        for index in range(256):
            self.put("I", self.module + 0xf8 + 16 * index + 12, bits(1))
        self.stub(0x67ad0, lambda *_: None)
        self.cpu.hook_add(UC_HOOK_CODE, self.rebuild, begin=0x67110, end=0x67110)

    def rebuild(self, *_):
        self.rebuilds += 1

    def run(self, case):
        self.rebuilds = 0
        self.put("2iIB", self.config + 0x88, *case[:4])
        for index, (enabled, red, green, blue) in enumerate(case.colors):
            self.put("B", self.config + (0x95 if index == 0 else 0x94 + index * 16), enabled)
            self.put("3I", self.config + 0x98 + index * 16, red, green, blue)
        self.put("Q", self.module + 0x1a00, 23)
        self.put("q", self.module + 0x1a50, 19)
        self.put("B", self.module + 0x1a58, 0)
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module),
                                (UC_X86_REG_RDX, self.context)):
            self.set(register, value)
        self.cpu.emu_start(0x67590, self.exit, count=40_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        restart = self.get("Q", self.module + 0x1a00) == (0,)
        assert self.get("B", self.module + 0x1a58) == (int(restart),)
        invalidate = self.get("q", self.module + 0x1a50) == (-1,)
        result = [self.rebuilds, int(restart), int(invalidate)]
        for index in range(256):
            result.extend(self.get("4I", self.module + 0xf8 + 16 * index))
            result.extend(self.get("I", self.module + 0x11f8 + 4 * index))
            result.extend(self.get("I", self.module + 0x15f8 + 4 * index))
            result.extend(self.get("B", self.module + 0x10f8 + index))
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    frames = tuple(cases())
    config = "".join(" ".join(map(str, frame.values())) + "\n" for frame in frames)
    replay = subprocess.run([str(args.native.resolve())], input=config, capture_output=True, text=True, check=True)
    output = [list(map(int, line.split())) for line in replay.stdout.splitlines()]
    for image in args.images:
        sample = PaletteSample(image.read_bytes())
        for index, (frame, expected) in enumerate(zip(frames, output, strict=True)):
            original = sample.run(frame)
            assert original[:3] == expected[:3], (image, index, original[:3], expected[:3])
            for field, actual in enumerate(original[3:], start=3):
                assert actual == expected[field], (image, index, (field - 3) // 7, actual, expected[field])
        print(f"{image.parent.name}: {len(frames)} frames of rebuild state and 256 material entries match")


if __name__ == "__main__":
    main()
