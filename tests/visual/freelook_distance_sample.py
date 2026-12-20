"""Replay the #21 wheel and camera distances in both original images."""

import argparse
import sys
from itertools import product
import math
from pathlib import Path
import struct
import subprocess
from typing import NamedTuple

from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


def single(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


class Frame(NamedTuple):
    physical: tuple[float, float]
    display: tuple[float, float]
    multiplier: float
    bypass: bool
    pattern: int
    previous: tuple[float, float, float] = (13.25, 65.0, -217.5)
    current: tuple[float, float, float] = (14.875, 65.375, -221.125)
    partial: float = 0.3125
    eye_height: float = 1.62

    def native_input(self):
        eye = [before + (now - before) * single(self.partial)
               for before, now in zip(self.previous, self.current, strict=True)]
        eye[1] += single(self.eye_height)
        values = (*eye, *self.physical, *self.display, self.multiplier, int(self.bypass), self.pattern)
        return "d " + " ".join(map(str, values))


class DistanceSample(Sample):
    module = Sample.objects
    camera = Sample.objects + 0x200
    world = Sample.objects + 0x400
    player = Sample.objects + 0x500
    result = Sample.objects + 0x600
    hit = Sample.objects + 0x700
    client = Sample.objects + 0x800
    vector_bridge = Sample.vtable + 0x400
    world_bridge = Sample.vtable + 0x800
    client_bridge = Sample.vtable + 0xC00
    version = Sample.base + 0xF0

    def __init__(self, image):
        super().__init__(image)
        self.selection, = struct.unpack_from("<i", image, 0x49E208)
        self.put("Q", 0x465210, self.version)
        self.put("Q", self.context, self.client)
        self.put("Q", self.context + 0x10, self.world)
        self.put("Q", self.context + 0x20, self.player)
        self.put("Q", self.context + 0x30, self.camera)
        self.put("2Q", self.client, self.client_bridge, self.client)
        self.put("2Q", self.world, self.world_bridge, self.world)
        self.put("2Q", self.player, 0, self.player)
        self.put("2Q", self.hit, self.vector_bridge, self.hit + 0x40)
        self.put("Q", self.result + 0x28, self.hit)
        for bridge in (self.vector_bridge, self.world_bridge, self.client_bridge):
            self.put("Q", bridge, bridge + 0x200)
        entries = ((self.vector_bridge, 0x18, self.make_vector), (self.vector_bridge, 0x20, self.measure),
                   (self.world_bridge, 0x70, self.raycast), (self.client_bridge, 0x158, self.partial))
        for offset, (bridge, slot, callback) in enumerate(entries, start=1):
            stub = self.exit + 0x100 + offset * 0x10
            self.put("Q", bridge + 0x200 + slot, stub)
            self.stub(stub, callback)
        self.stub(0xEB0B0, self.lookup_vector)
        self.stub(0xE8D20, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.now = 0

    def lookup_vector(self, *_):
        assert self.get("i", self.reg(UC_X86_REG_RCX)) == (23,)
        self.set(UC_X86_REG_RAX, self.vector_bridge)

    def partial(self, *_):
        self.float_result(self.frame.partial)

    def make_vector(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        caller, = self.get("Q", stack)
        index = {0x85482: 0, 0x858AE: 1, 0x858DE: 2}[caller]
        wrapper = self.heap + index * 0x80
        coords = self.get("d", stack + 0x28)
        xy = struct.unpack("<2d", b"".join(
            struct.pack("<Q", self.reg(reg) & 0xFFFFFFFFFFFFFFFF) for reg in (UC_X86_REG_XMM2, UC_X86_REG_XMM3)))
        self.put("2Q", wrapper, self.vector_bridge, wrapper + 0x40)
        self.put("3d", wrapper + 0x40, *xy, *coords)
        self.put("2Q", self.reg(UC_X86_REG_RCX), wrapper, 0)

    def raycast(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        end_wrapper, player = self.get("2Q", stack + 0x28)
        assert player == self.player and self.reg(UC_X86_REG_R8) == self.world
        start_wrapper = self.reg(UC_X86_REG_R9)
        start = self.get("3d", self.get("Q", start_wrapper)[0] + 0x40)
        end = self.get("3d", self.get("Q", end_wrapper)[0] + 0x40)
        index = len(self.rays) % 8
        self.rays.append((*start, *end))
        has_hit = self.frame.pattern and index in (0, 3, 7)
        if has_hit:
            fraction = {0: 0.625, 3: 1.25, 7: 0.3125}[index]
            self.put("3d", self.hit + 0x40, *(a + (b - a) * fraction for a, b in zip(start, end, strict=True)))
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.result if has_hit else 0, 0)

    def measure(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.hit + 0x40
        assert self.reg(UC_X86_REG_R8) == self.heap + 0x40
        hit = self.get("3d", self.hit + 0x40)
        eye = self.get("3d", self.heap + 0x40)
        dx, dy, dz = (a - b for a, b in zip(eye, hit, strict=True))
        distance = single(math.sqrt(dx * dx + dy * dy + dz * dz))
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", distance))[0])

    def call(self, entry, second=0):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, second & 0xFFFFFFFF)
        self.cpu.emu_start(entry, self.exit, count=100_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, hex(self.reg(UC_X86_REG_RIP))
        return self.reg(UC_X86_REG_RAX) & 0xFF

    def reset(self, active=True, selection=15):
        self.cpu.mem_write(self.module, bytes(0xD0))
        self.put("B", self.module + 0xCC, active)
        self.put("i", self.version, selection)

    def wheel(self, delta, enabled):
        self.put("B", self.config + 0x226, enabled)
        return self.call(0x83B30, delta)

    def render(self, frame, capability=0xB60, new_frame=True):
        self.frame = frame
        self.rays = []
        if new_frame:
            self.call(0x83AD0)
        self.put("3d", self.camera + 0x140, *frame.current)
        self.put("3d", self.camera + 0x158, *frame.previous)
        self.put("3d", self.camera + 0x170, *(float.fromhex("0x1.fffffffffffffp+1023"),) * 3)
        self.put("f", self.camera + 0x108, frame.eye_height)
        self.put("f", self.camera + 0x11C, frame.physical[0])
        self.put("f", self.camera + 0x124, frame.physical[1])
        self.put("2f", self.module + 0xC4, *frame.display)
        self.put("2d", self.module + 0xA0, -1.0, -1.0)
        self.put("fB", self.config + 0x220, frame.multiplier, frame.bypass)
        self.call(0x84F40, capability)
        return tuple(axis for ray in self.rays for axis in ray) + (len(self.rays),) + self.get("2d", self.module + 0xA0)


def sequences():
    wheel_patterns = ((), ((1, True), (-119, True), (120, False)), ((120, True), (239, True), (-240, True)),
                      ((359, True), (-121, True), (360, True)), ((24000, True),), ((-24000, True),))
    rotations = (((0, 0), (90, 0)), ((-80.25, 24.125), (53.125, -41.75)), ((219.5, -65), (-119, 88.5)))
    for multiplier, bypass, pattern, wheels in product((0.125, 0.9, 1.25, 2.62505), (False, True), (0, 1), wheel_patterns):
        yield "r"
        yield from wheels
        physical, display = rotations[(len(wheels) + pattern) % len(rotations)]
        yield Frame(physical, display, multiplier, bypass, pattern)
        yield (120, True)
        yield Frame(display, physical, multiplier, not bypass, pattern)
    yield "r"
    yield (-2147483648, False)
    yield (2147483647, False)
    yield Frame((40, 5), (0, -10), 1.3, True, 1, partial=1.25)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", type=Path, required=True)
    args = parser.parse_args()
    cases = tuple(sequences())
    commands = [case.native_input() if isinstance(case, Frame) else case if case == "r" else
                f"w {case[0]} {int(case[1])}" for case in cases]
    process = subprocess.run([str(args.native.resolve())], input="\n".join(commands) + "\n",
                             check=True, text=True, capture_output=True)
    rows = tuple(tuple(map(float, row.split())) for row in process.stdout.splitlines())
    for image in args.images:
        sample = DistanceSample(image.read_bytes())
        outputs = iter(rows)
        draws = wheels = 0
        for case in cases:
            if case == "r":
                sample.reset()
                continue
            native = next(outputs)
            if isinstance(case, Frame):
                original = sample.render(case)
                assert len(native) == len(original) and native[-3:] == original[-3:], (image, case, native[-3:], original[-3:])
                for observed, expected in zip(native[:-3], original[:-3], strict=True):
                    assert observed == expected, (image, case, observed, expected)
                draws += 1
            else:
                assert native == (sample.wheel(*case),), (image, case, native)
                wheels += 1
        assert next(outputs, None) is None
        frame = Frame((20, 0), (40, 0), 1.25, False, 0)
        sample.reset(active=False, selection=sample.selection)
        assert sample.wheel(120, True) == 0
        assert sample.render(frame) == (0, -1, -1)
        sample.reset(selection=sample.selection)
        assert sample.render(frame, 0) == (0, -1, -1)
        if sample.selection == 15:
            assert sample.render(frame)[-3:] == (16, 4, 5)
            assert sample.render(frame, new_frame=False) == (0, -1, -1)
        else:
            assert sample.render(frame) == (0, -1, -1)
        print(f"{image}: {draws} camera frames, {wheels} wheel events and original camera gates matched")


if __name__ == "__main__":
    main()
