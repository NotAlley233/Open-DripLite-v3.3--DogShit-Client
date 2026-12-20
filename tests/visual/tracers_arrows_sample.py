"""Compare module 3 arrow submissions from the two original captures."""

import argparse
import sys
from dataclasses import dataclass, replace
from itertools import product
import math
from pathlib import Path
import random
import struct
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_RSP, UC_X86_REG_RIP,
    UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
    UC_X86_REG_XMM6,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.player_esp_skeleton_sample import IDENTITY, SkeletonSample


FIXED = (0.8125, 0.375, 0.625)
ROSTER = (0.1875, 0.5, 0.6875)
TEAMMATE = (0.0625, 0.25, 0.875)
ASSOCIATED = (0.125, 0.625, 0.5)


@dataclass(frozen=True)
class Case:
    mode: int = 1
    limit: int = 0
    show: int = 0
    hide: int = 0
    distance_color: int = 0
    pulse: int = 0
    fixed: int = 0
    roster_color: int = 0
    teammate_color: int = 0
    size: float = 1.25
    separation: float = 2.5
    time: int = 0
    width: float = 320
    height: float = 200
    partial: float = 0.375
    eye: float = 1.5
    view: tuple = IDENTITY
    projection: tuple = (0.1, 0, 0, 0, 0, 0.2, 0, 0, 0, 0, 0.1, 0, 0, 0, 0, 1)
    position: tuple = (2, -3, -4)
    previous: tuple = (1, -1, -1)
    sq: float = 17
    range_sq: float = 17 / 16
    body: float = 1.8
    sneaking: int = 0
    invisible: int = 0
    roster: int = 0
    teammate: int = 0
    associated: int = 0
    dynamic: tuple = (0.4375, 0.6875, 0.1875)

    def trace(self, version):
        return (version, self.mode, self.limit, self.show, self.hide, self.distance_color, self.pulse,
                self.fixed, self.roster_color, self.teammate_color, self.size, self.separation, self.time,
                self.width, self.height, self.partial, self.eye, *self.view, *self.projection,
                *self.position, *self.previous, self.sq, self.range_sq, self.body, self.sneaking,
                self.invisible, self.roster, self.teammate, self.associated, *self.dynamic,
                *FIXED, *ROSTER, *TEAMMATE, *ASSOCIATED)


class ArrowSample(SkeletonSample):
    arrows = SkeletonSample.base + 0x1A000
    version = SkeletonSample.base + 0x1B000
    eye_history = SkeletonSample.base + 0x1C000
    camera = SkeletonSample.base + 0x1D000

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x465210, self.version)
        self.put("Q", 0x49ECC0, self.arrows)
        for entry in (0xAA540, 0xDC830, 0xDC8A0):
            self.stub(entry, lambda *_: None)
        self.stub(0x42DAB0, lambda *_: self.float_result(math.atan2(*self.floats(UC_X86_REG_XMM0, UC_X86_REG_XMM1))))
        self.stub(0x42CC20, lambda *_: self.double_result(math.atan2(*self.doubles(UC_X86_REG_XMM0, UC_X86_REG_XMM1))))
        self.stub(0x42D8E0, lambda *_: self.double_result(math.sin(*self.doubles(UC_X86_REG_XMM0))))
        self.stub(0xA1B0, lambda *_: self.translate(self.floats))
        self.stub(0xA380, lambda *_: self.translate(self.doubles))
        self.stub(0xA540, lambda *_: self.rotate(self.floats))
        self.stub(0xC52D0, lambda *_: self.rotate(self.doubles))
        self.stub(0xDC960, self.triangle)
        self.stub(0x1C810, self.pop_matrix)
        self.stub(0xE8D20, lambda *_: self.set(UC_X86_REG_RAX, self.eye_history))

    def registers(self, fmt, *registers):
        code = "I" if fmt == "f" else "Q"
        width = struct.calcsize(code) * 8
        return tuple(struct.unpack("<" + fmt, struct.pack("<" + code, self.reg(reg) & ((1 << width) - 1)))[0]
                     for reg in registers)

    def floats(self, *registers):
        return self.registers("f", *registers)

    def doubles(self, *registers):
        return self.registers("d", *registers)

    def double_result(self, value):
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", value))[0])

    def translate(self, read):
        self.position = read(UC_X86_REG_XMM1, UC_X86_REG_XMM2)

    def rotate(self, read):
        self.rotation, = read(UC_X86_REG_XMM1)

    def pop_matrix(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.render
        count, = self.get("Q", self.render + 0x28)
        assert count == 2
        self.put("Q", self.render + 0x28, count - 1)

    def triangle(self, *_):
        height, corner, color, border, shadow = self.get("f4x4Q", self.reg(UC_X86_REG_RSP) + 0x28)
        x, y, width = self.floats(UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3)
        assert (x, y) == (-width / 2, -height / 2)
        assert self.get("2f", corner) == (0, width)
        assert self.get("5f", border) == (0, 0, 0, 1, 4.5)
        assert self.get("4f", color) == self.get("4f", shadow)
        assert self.get("2fB", shadow + 16) == (0, 0, 0)
        assert not self.result
        self.result = (*self.position, self.rotation, width, height, *self.get("4f", color))

    def check_stage16_eye(self, version):
        self.put("i", self.version, version)
        self.put("Q", 0x49EA48, self.queue)
        self.put("B", self.queue + 0x1D8, 1)
        self.put("B", 0x49EA61, 1)
        self.put("Q", self.context + 0x20, self.context + 0x200)
        self.put("Q", self.context + 0x28, self.context + 0x210)
        self.put("Q", self.context + 0x210, self.camera + 0x400)
        self.put("f", self.context + 0x58, 0.375)
        self.put("f", self.camera + 0x108, 1.75)
        for camera_mode, previous_eye in product(range(3), (-1.0, 1.0)):
            self.put("i", self.camera + 0x400 + 0x2AC, camera_mode)
            self.put("2f", self.eye_history + 0xA8, 2.0, previous_eye)
            uses_history = version >= 26 and previous_eye != -1.0
            self.put("Q", self.context + 0x200, 0 if uses_history else self.camera)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, self.context)
            self.cpu.emu_start(0x8470, 0x8559, count=1000)
            assert self.reg(UC_X86_REG_RIP) == 0x8559
            assert self.floats(UC_X86_REG_XMM6) == (1.375 if uses_history else 1.75,)
        self.put("Q", self.context + 0x20, 0)

    def check_matrix_lifecycle(self):
        reload, disable = self.get("Q8xQ", 0x4676C8 + 0x20)
        image_base = reload - 0x4A7F0
        assert disable - image_base == 0x490A0
        matrices = tuple(float(value) for value in range(32))
        self.put("32d", self.arrows + 0x98, *matrices)
        for mode, enabled in product(range(3), (0, 1)):
            key = 80 + mode
            self.put("B3x2i", self.config + 0x334, enabled, key, mode)
            for entry in (reload, disable):
                self.put("Q", self.stack, self.exit)
                self.set(UC_X86_REG_RSP, self.stack)
                self.set(UC_X86_REG_RCX, self.arrows)
                self.cpu.emu_start(entry - image_base, self.exit, count=100)
                assert self.reg(UC_X86_REG_RIP) == self.exit
                assert self.get("32d", self.arrows + 0x98) == matrices
                assert self.get("IB", self.arrows + 0x80) == (key, enabled)

    def run(self, case, version, *, enabled=1, empty=False):
        self.put("i", self.version, version)
        self.put("B", self.config + 0x334, enabled)
        self.put("ii3Bx3fBB2xff", self.config + 0x33C, case.mode, case.limit, case.show,
                 case.distance_color, case.fixed, *FIXED, case.hide, case.pulse, case.size, case.separation)
        self.put("B", self.config + 0x695, case.roster_color)
        self.put("B", self.config + 0x6AA, case.teammate_color)
        for offset, color in ((0x688, ASSOCIATED), (0x698, ROSTER), (0x6AC, TEAMMATE)):
            self.put("3f", self.config + offset, *color)
        self.put("2Q", self.module + 0x258, self.record, self.record + (0 if empty else 0x100))
        self.put("3f", self.record + 0x60, *case.dynamic)
        self.put("8d", self.record + 0x70, *case.position, *case.previous, case.sq, case.range_sq)
        self.put("fB", self.record + 0xE8, case.body, case.sneaking)
        self.put("4B", self.record + 0xF2, case.teammate, case.roster, case.associated, case.invisible)
        self.put("16d", self.arrows + 0x98, *case.view)
        self.put("16d", self.arrows + 0x118, *case.projection)
        self.put("f", self.render + 0x128, case.eye)
        self.put("2f", self.render + 0x248, case.width, case.height)
        self.put("Qf", self.context + 0x50, case.time, case.partial)
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, self.render)
        self.position = ()
        self.rotation = 0
        self.result = ()
        self.cpu.emu_start(0xAA4E0, self.exit, count=100000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert self.get("Q", self.render + 0x28) == (1,)
        return self.result


def cases():
    for radius in (0, 2, 2.5, 3):
        yield Case(mode=2, separation=radius)
    template = Case()
    for mode, hide, depth, x, y, sneak in product((1, 2), (0, 1), (-12, 0, 10, 12),
                                                  (-10, -9.375, -9, -1, 1, 9, 9.375, 10),
                                                  (-6, -3, 0, 4), (0, 1)):
        yield replace(template, mode=mode, hide=hide, position=(x, y, depth), previous=(x, y, depth),
                      sneaking=sneak)
    for mode, limit, distance, show, invisible in product((0, 1, 2, 3), (0, 10, -10, 46341),
                                                          (99.99, 100, 100.01), (0, 1), (0, 1)):
        yield replace(template, mode=mode, limit=limit, range_sq=distance, show=show, invisible=invisible)
    for mode, flags, coloring, distance in product((1, 2), range(8), range(8),
                                                   (0.0, 56.25, 140.625, 225, 333.75, 775, 900, 1600)):
        yield replace(template, mode=mode, roster_color=1, teammate_color=1, time=193, sq=distance,
                      roster=flags & 1, teammate=(flags >> 1) & 1, associated=(flags >> 2) & 1,
                      fixed=coloring & 1, pulse=(coloring >> 1) & 1, distance_color=(coloring >> 2) & 1)
    randomizer = random.Random(3)
    for _ in range(100):
        x, y, z = (randomizer.uniform(-12, 12) for _ in range(3))
        yield replace(template, mode=randomizer.choice((1, 2)), position=(x, y, z), fixed=0,
                      dynamic=tuple(randomizer.random() for _ in range(3)), time=randomizer.randrange(10000),
                      width=randomizer.randrange(300, 1500), height=randomizer.randrange(250, 1100))


def far_plane_cases(version):
    offsets = (1.2, 1.2000000000000002, 1.2000000000000006)
    for mode, test_projection, z_offset in product((1, 2), (False, True), offsets):
        # After interpolation, eye-height correction and anchoring, the point is (4, 4, 4).
        y = 4.0 - 1.75 - (0.75 if mode == 2 else 0.0) + (1.5 if version >= 26 else 0.0)
        matrix = (0.1, 0, 0.025, 0, 0, 0.125, -0.225, 0, 0, 0, 0.15, 0, 0, 0, z_offset, 1)
        case = Case(mode=mode, hide=1, body=1.75, position=(9, y + 5, 9), previous=(1, y - 3, 1),
                    view=IDENTITY if test_projection else matrix, projection=matrix if test_projection else IDENTITY)
        yield case, z_offset != offsets[0]


def narrow_viewport_cases(version):
    layouts = (
        (12, 200, -1, 0, (8, 100)), (12, 200, 1, 0, (4, 100)),
        (320, 16, 0, -1, (160, 10)), (320, 16, 0, 1, (160, 6)),
        (12, 16, -1, 0, (8, 6)), (12, 16, 0, -1, (4, 10)),
        (16, 20, -1, 0, (8, 10)), (16, 20, 0, -1, (8, 10)),
    )
    for width, height, dx, dy, expected in layouts:
        # Keep the projected direction axial after the mode-2 anchor and eye-height correction.
        eye = 1.5
        body = 1.75
        y = (eye if version >= 26 else 0.0) - (body + 0.75) - dy
        point = (dx, y, 0)
        yield Case(mode=2, hide=1, body=body, eye=eye, width=width, height=height,
                   position=point, previous=point, projection=IDENTITY), expected


def compare(actual, expected):
    assert len(actual) == len(expected), (actual, expected)
    for observed, original in zip(actual, expected, strict=True):
        assert math.isclose(observed, original, rel_tol=3e-6, abs_tol=3e-5), (actual, expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("images", type=Path, nargs=2)
    args = parser.parse_args()
    standard_inputs = tuple(cases())
    for version, path in zip((15, 54), args.images, strict=True):
        sample = ArrowSample(path.read_bytes())
        sample.check_stage16_eye(version)
        sample.check_matrix_lifecycle()
        for mode in (0, 1, 2, 3):
            assert not sample.run(Case(mode=mode), version, enabled=0)
            assert not sample.run(Case(mode=mode), version, empty=True)
        boundary_inputs = dict(far_plane_cases(version))
        viewport_inputs = dict(narrow_viewport_cases(version))
        inputs = (*standard_inputs, *boundary_inputs, *viewport_inputs)
        native = subprocess.run(
            [str(args.trace.resolve())], input="\n".join(" ".join(map(str, case.trace(version))) for case in inputs),
            capture_output=True, text=True, check=True,
        )
        count = 0
        for case, line in zip(inputs, native.stdout.splitlines(), strict=True):
            expected = sample.run(case, version)
            marker, *actual = map(float, line.split())
            try:
                if case in boundary_inputs:
                    assert bool(expected) == boundary_inputs[case]
                if case in viewport_inputs:
                    assert expected[:2] == viewport_inputs[case]
                assert marker == bool(expected)
                compare(actual, expected)
            except AssertionError as error:
                raise AssertionError((path, case, actual, expected)) from error
            count += bool(expected)
        print(f"{path}: {len(inputs)} cases, {count} arrow submissions, "
              f"{len(boundary_inputs)} far-plane cases, {len(viewport_inputs)} narrow-viewport cases, "
              "6 stage-16 eye cases, 6 matrix retention settings")


if __name__ == "__main__":
    main()
