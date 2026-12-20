"""Compare stage 1 target gates and movement masks with both original images."""

import argparse
import sys
from dataclasses import dataclass
import math
from pathlib import Path
import struct
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_MXCSR, UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


def single(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def float_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


@dataclass(frozen=True)
class Selection:
    name: str
    expected: bool
    bearing: float = 45.0
    range: float = 4.0
    player: tuple = (0.0, 0.0, 0.0)
    yaw: float = 0.0
    target: tuple = (0.0, 0.0, 2.0)

    def native_line(self):
        return "select " + " ".join(map(str, (self.bearing, self.range, *self.player, self.yaw, *self.target)))


@dataclass(frozen=True)
class Movement:
    name: str
    expected: int
    age: int = 1
    last_attack: int = -20
    present: bool = True
    excluded: bool = False
    range: float = 3.0
    player: tuple = (0.0, 0.0, 0.0)
    target: tuple = (0.0, 0.0, 2.0)
    hurt: int = 0

    def native_line(self):
        args = (self.range, self.age, self.last_attack, int(self.present), int(self.excluded),
                *self.player, *self.target, self.hurt)
        return "mask " + " ".join(map(str, args))


class GeometrySample(Sample):
    references = Sample.context + 0x100
    roster = Sample.context + 0x200
    target_ref = Sample.context + 0x300
    player = Sample.objects
    target = Sample.objects + 0x300
    bridge = Sample.vtable + 0x400
    slots = Sample.vtable + 0x500

    def __init__(self, image):
        super().__init__(image)
        self.set(UC_X86_REG_MXCSR, 0x1f80)
        for offset, value in ((0x10, self.references + 8), (0x18, self.references),
                              (0x28, self.references + 16), (0x38, self.roster)):
            self.put("Q", self.context + offset, value)
        self.put("3Q", self.references, self.player, self.window, self.window)
        self.put("2Q", self.roster, self.roster + 16, self.roster + 32)
        self.put("2Q", self.roster + 16, self.target, 0)
        self.put("Q", self.bridge, self.slots)
        self.put("2Q", self.player, self.bridge, self.player)
        self.put("2Q", self.target, self.bridge, self.target)
        self.put("Q", self.slots + 0xc0, self.exit + 0x300)
        self.stub(self.exit + 0x300, self.same_entity)
        self.stub(0x28940, self.is_excluded)
        self.reset()

    def same_entity(self, *_):
        self.set(UC_X86_REG_RAX, int(self.reg(UC_X86_REG_RDX) == self.reg(UC_X86_REG_R8)))

    def is_excluded(self, *_):
        self.set(UC_X86_REG_RAX, self.excluded)

    def reset(self):
        self.put("iB", 0x4a4e4c, 0, 0)

    def call(self, address, first, third=0):
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, first),
                                (UC_X86_REG_RDX, self.context), (UC_X86_REG_R8, third)):
            self.set(register, value)
        self.put("Q", self.stack, self.exit)
        self.cpu.emu_start(address, self.exit, count=10000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def run(self, step):
        self.put("3d", self.player + 0x140, *step.player)
        self.put("3d", self.target + 0x140, *step.target)
        if isinstance(step, Selection):
            self.put("f", self.player + 0x11c, step.yaw)
            self.put("B", self.target + 0x18d, 0)
            self.put("i", self.target + 0xdc, 0)
            self.put("i", self.target_ref + 16, 6)
            self.put("Q", self.stack + 0x28, self.target_ref + 16)
            self.set(UC_X86_REG_XMM2, float_bits(step.bearing))
            self.set(UC_X86_REG_XMM3, float_bits(step.range))
            self.call(0xe8d90, self.target_ref)
            selected, owner = self.get("2Q", self.target_ref)
            assert selected in (0, self.target) and owner == 0
            return selected != 0

        self.excluded = step.excluded
        self.put("f", self.config + 0x328, step.range)
        self.put("B", self.config + 0x6a5, 1)
        self.put("f", self.player + 0x11c, 0.0)
        self.put("i", self.player + 0xc8, step.last_attack)
        self.put("i", self.player + 0xd0, step.age)
        self.put("2i", self.target + 0xdc, step.hurt, 42)
        self.put("2Q", self.target_ref, self.target if step.present else 0, 0)
        self.call(0xc02c0, self.heap, self.target_ref)
        return self.reg(UC_X86_REG_RAX) & 0xffffffff


def cases():
    half_width = single(0.1)
    reach = single(single(2.9) + half_width)
    inner = reach - 0.75 + half_width
    outer = 4.5 + half_width
    yield from (
        Selection("bearing equality", True, yaw=45.0),
        Selection("positive bearing rejects", False, yaw=45.000004),
        Selection("negative bearing passes", True, yaw=-100.0),
        Selection("positive bearing wrap", True, yaw=405.0),
        Selection("half turn wraps to negative", True, yaw=180.0),
        Selection("just below half turn rejects", False, yaw=179.99998),
        Selection("just below negative half turn wraps positive", False, yaw=-180.00002),
        Selection("east", True, yaw=-90.0, target=(2.0, 0.0, 0.0)),
        Selection("east wrong bearing", False, yaw=0.0, target=(2.0, 0.0, 0.0)),
        Selection("nonpositive bearing gate", True, bearing=0.0, yaw=90.0),
        Selection("unordered bearing gate", True, bearing=math.nan, yaw=90.0),
        Selection("three-axis distance equality", True, range=3.0, target=(1.0, 2.0, 2.0)),
        Selection("three-axis distance rejection", False, range=3.0, target=(1.0, 2.00001, 2.0)),
        Selection("negative radius squared", True, range=-3.0, target=(1.0, 2.0, 2.0)),
        Selection("unordered radius", True, range=math.nan, target=(1.0, 2.0, 2.0)),
        Selection("unordered yaw", True, yaw=math.nan),
        Movement("horizontal point inside box", 0x0c, target=(half_width, 1.0, half_width)),
        Movement("vertical equality", 0x0c, target=(0.0, 2.0, 2.0)),
        Movement("vertical rejection", 1, target=(0.0, -2.00001, 2.0)),
        Movement("inner limit", 0x0c, range=2.9, target=(0.0, 0.0, inner)),
        Movement("beyond inner limit", 0x14, range=2.9, target=(0.0, 0.0, math.nextafter(inner, math.inf))),
        Movement("reach limit", 0x14, range=2.9, target=(0.0, 0.0, reach + half_width)),
        Movement("beyond reach limit", 1, range=2.9, target=(0.0, 0.0, math.nextafter(reach + half_width, math.inf))),
        Movement("hurt below four", 0x0c, hurt=3),
        Movement("hurt four", 0x14, hurt=4),
        Movement("hurt five", 0x14, hurt=5),
        Movement("hurt six", 0x12, hurt=6),
        Movement("unordered height passes", 0x0c, target=(0.0, math.nan, 2.0)),
        Movement("unordered reach", 1, range=math.nan),
        None,
        Movement("seed pivot", 0x0c, age=20, last_attack=20),
        Movement("pivot age five", 0x0c, age=25, last_attack=23),
        Movement("attack age three", 0x0c, age=26, last_attack=23),
        Movement("hurt must be zero", 0x0c, age=26, last_attack=25, hurt=1),
        Movement("pivot before geometry", 0x12, age=26, last_attack=24, target=(10.0, 10.0, 0.0)),
        Movement("latched", 0x0c, age=32, last_attack=32),
        Movement("minimum outer radius is inclusive", 1, age=33, range=1.0, target=(0.0, 0.0, outer)),
        Movement("outer equality preserves latch", 0x0c, age=34, last_attack=34),
        Movement("outer distance clears latch", 1, age=35, range=1.0,
                 target=(0.0, 0.0, math.nextafter(outer, math.inf))),
        Movement("next pivot", 0x12, age=36, last_attack=37),
        Movement("excluded clears latch", 1, age=42, last_attack=42, excluded=True),
        Movement("next pivot after exclusion", 0x12, age=43, last_attack=43),
        Movement("missing target clears latch", 1, age=49, last_attack=49, present=False),
        Movement("next pivot after absence", 0x12, age=50, last_attack=50),
        Movement("height clears latch", 1, age=56, last_attack=56, target=(0.0, 2.01, 0.0)),
        Movement("next pivot after height rejection", 0x12, age=57, last_attack=57),
        None,
        Movement("excluded first leaves pivot unset", 1, age=10, excluded=True),
        Movement("excluded did not seed pivot", 0x0c, age=16, last_attack=16),
        Movement("signed pivot comparison on rollback", 0x0c, age=10, last_attack=10),
        Movement("signed attack difference before pivot", 0x12, age=22, last_attack=30),
        None,
        Movement("age close to wrap", 0x0c, age=2147483642),
        Movement("signed subtraction wraps pivot and attack age", 0x12, age=-2147483648,
                 last_attack=2147483646),
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    steps = tuple(cases())
    expected = [str(int(step.expected)) for step in steps if step is not None]
    if args.native:
        lines = ["reset" if step is None else step.native_line() for step in steps]
        result = subprocess.run([str(args.native.resolve())], input="\n".join(lines) + "\n",
                                check=True, capture_output=True, text=True).stdout.splitlines()
        assert len(result) == len(expected), result
        for step, actual in zip((step for step in steps if step is not None), result):
            assert int(actual) == step.expected, (step, actual)
    for path in args.images:
        sample = GeometrySample(path.read_bytes())
        for step in steps:
            if step is None:
                sample.reset()
            else:
                result = sample.run(step)
                assert result == step.expected, (path, step, result)
        print(f"{path}: {len(expected)} geometry cases verified")


if __name__ == "__main__":
    main()
