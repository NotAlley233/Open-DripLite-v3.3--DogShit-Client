"""Compare the original phase 14 line color and distance uniforms with C++."""

import argparse
import sys
from itertools import product
from pathlib import Path
import struct
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP,
    UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM2, UC_X86_REG_XMM3, UC_X86_REG_XMM10,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


MISSING = (-1.0, -1.0, -1.0)
BASE = (0.0, 0.25, 1.0)
DISTANT = (1.0, 0.5, 0.0)
CHARGING = (0.5, 0.75, 0.25)
ENTITY = (0.25, 0.0, 0.5)


class ColorSample(Sample):
    def __init__(self, image):
        super().__init__(image)
        self.put("3d", self.hud + 0xC8, *MISSING)
        self.put("3f", self.config + 0x57C, *BASE)
        self.put("3f", self.config + 0x594, *CHARGING)
        self.put("3f", self.config + 0x5B4, *ENTITY)
        self.stub(0x30E910, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.stub(0x30DB30, lambda *_: None)
        self.stub(0xE1400, lambda *_: None)
        self.stub(0x30D9F0, self.set_distant)
        self.stub(0x30D970, self.set_distance)
        self.stub(0xDCFB0, self.draw)

    def float_register(self, register):
        return struct.unpack("<f", struct.pack("<I", self.reg(register) & 0xFFFFFFFF))[0]

    def set_distant(self, *_):
        assert self.get("I", self.reg(UC_X86_REG_RDX)) == (3,)
        blue, alpha = self.get("f4xf", self.reg(UC_X86_REG_RSP) + 0x28)
        self.distant = (self.float_register(UC_X86_REG_XMM2), self.float_register(UC_X86_REG_XMM3), blue, alpha)

    def set_distance(self, *_):
        assert self.get("I", self.reg(UC_X86_REG_RDX)) == (0x40,)
        self.distances.append(self.float_register(UC_X86_REG_XMM2))

    def draw(self, *_):
        scale = self.distances[-1] if self.distances else -1.0
        self.color = (*self.get("4f", self.reg(UC_X86_REG_R8)), scale)

    def replay(self, points, entity, show_entity, distant, strength):
        self.distances = []
        self.color = self.distant = None
        for index, point in enumerate(points):
            self.put("4d", self.objects + 32 * index, *point, 0.99)
        self.put("2Q", self.hud + 0x2F8, self.objects, self.objects + 32 * len(points))
        self.put("3d", self.hud + 0x368, *(entity if entity is not None else MISSING))
        self.put("B", self.config + 0x5B0, show_entity)
        self.put("f", self.hud + 0x2E0, strength)
        self.put("3f", self.config + 0x588, *distant)
        self.set(UC_X86_REG_RDI, self.hud)
        self.set(UC_X86_REG_RSI, self.context)
        self.set(UC_X86_REG_XMM10, self.get("Q", 0x46E4E0)[0])
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.cpu.emu_start(0xC9461, 0xC97C8, count=10000)
        assert self.reg(UC_X86_REG_RIP) == 0xC97C8
        assert self.distant == (*distant, 1.0), self.distant
        assert self.color is not None
        assert self.distances == ([] if self.color[-1] == -1.0 else [self.color[-1], -1.0]), self.distances
        return self.color


def cases():
    first = (4.125, -2.125, 80.0)
    second = (5.475, 7.212, 86.5)
    last = (-14.125, -5.625, 4.125)
    strengths = (-1.0, -1.0 / 3.0, -0.125, -0.0, 0.0, 0.05, 0.5, 0.95, 1.0)
    for count, entity, show_entity, distant, collapse, strength in product(
            (1, 2, 3), (None, (3.0, 5.0, 2.0), MISSING), (0, 1), (BASE, DISTANT), (False, True), strengths):
        yield (first, second, first if collapse else last)[:count], entity, show_entity, distant, strength


def trace(executable, inputs):
    rows = []
    for points, entity, show_entity, distant, strength in inputs:
        points_xyz = [value for point in points for value in point]
        values = (len(points), show_entity, int(entity is not None), strength,
                  *BASE, *distant, *CHARGING, *ENTITY, *points_xyz, *(entity or ()))
        rows.append(" ".join(map(str, values)))
    result = subprocess.run([str(executable.resolve())], input="\n".join(rows) + "\n",
                            text=True, capture_output=True, check=True)
    return [tuple(float.fromhex(value) for value in row.split()) for row in result.stdout.splitlines()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", type=Path, required=True)
    args = parser.parse_args()
    inputs = list(cases())
    native = trace(args.native, inputs)
    for image in args.images:
        sample = ColorSample(image.read_bytes())
        for case, actual in zip(inputs, native, strict=True):
            expected = sample.replay(*case)
            assert struct.pack("<5f", *actual) == struct.pack("<5f", *expected), (case, actual, expected)
        print(f"{image}: {len(inputs)} line colors, alphas, and distance uniforms matched")


if __name__ == "__main__":
    main()
