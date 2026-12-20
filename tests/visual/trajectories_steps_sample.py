"""Replay the original trajectory integrator with synthetic world responses."""

import argparse
import sys
import math
from pathlib import Path
import struct
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_queue_differential import QueueSample


FALLBACK = (-1000.0, -1000.0, -1000.0)


def single(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def double_register(cpu, register):
    return struct.unpack("<d", struct.pack("<Q", cpu.reg(register) & ((1 << 64) - 1)))[0]


class TrajectorySample(QueueSample):
    result = QueueSample.objects + 0x100
    profile = QueueSample.objects + 0x200
    start = QueueSample.objects + 0x300
    motion = QueueSample.objects + 0x318
    player = QueueSample.objects + 0x400
    world = QueueSample.objects + 0x500
    block = QueueSample.objects + 0x600
    factory = QueueSample.objects + 0x700

    def __init__(self, image):
        super().__init__(image)
        self.put("3d", self.hud + 0xC8, *FALLBACK)
        self.put("2Q", self.context + 0x10, self.context + 0x110, self.context + 0x118)
        self.put("2Q", self.context + 0x110, self.world, self.player)
        self.put("2Q", self.world, self.world + 0x80, 0)
        self.put("Q", self.world + 0x80, self.vtable)
        self.put("Q", self.factory, self.vtable)
        for slot, offset, callback in ((0x18, 0x130, self.vector), (0x70, 0x170, self.ray),
                                       (0x80, 0x180, self.water)):
            self.put("Q", self.vtable + slot, self.exit + offset)
            self.stub(self.exit + offset, callback)
        self.stub(0xEB0B0, self.vector_factory)
        self.stub(0xCAF50, self.entity_query)
        self.stub(0x4643C0, self.copy_points)

    def vector_factory(self, *_):
        assert self.get("I", self.reg(UC_X86_REG_RCX)) == (23,)
        self.set(UC_X86_REG_RAX, self.factory)

    def vector(self, *_):
        destination = self.reg(UC_X86_REG_RCX)
        self.vectors[destination] = (double_register(self, UC_X86_REG_XMM2),
                                     double_register(self, UC_X86_REG_XMM3),
                                     self.get("d", self.reg(UC_X86_REG_RSP) + 0x28)[0])
        self.put("2Q", destination, 0, 0)

    def entity_query(self, *_):
        destination = self.reg(UC_X86_REG_RCX)
        self.put("3d", destination + 0x20, *FALLBACK)

    def ray(self, *_):
        end, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        self.segments.append((self.vectors[self.reg(UC_X86_REG_R9)], self.vectors[end]))
        self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0)

    def water(self, *_):
        y, z = self.get("i4xi", self.reg(UC_X86_REG_RSP) + 0x28)
        x = self.reg(UC_X86_REG_R9) & 0xFFFFFFFF
        x = x if x < 2**31 else x - 2**32
        assert (x, y, z) == tuple(math.floor(axis) for axis in self.segments[-1][1])
        wet = self.wet_steps[len(self.segments) - 1]
        self.put("B", self.block + 0x3D, wet)
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.block, 0)

    def copy_points(self, *_):
        dst, src, length = (self.reg(register) for register in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        self.cpu.mem_write(dst, bytes(self.cpu.mem_read(src, length)))
        self.set(UC_X86_REG_RAX, dst)

    def integrate(self, position, velocity, gravity, air_drag, water_drag, accelerated, wet_steps):
        self.next_alloc = self.heap
        self.vectors = {}
        self.segments = []
        self.wet_steps = wet_steps
        self.put("3d", self.start, *position)
        self.put("3d", self.motion, *velocity)
        self.put("4d", self.profile + 0x20, gravity, air_drag, water_drag, 0.5)
        self.put("B", self.profile + 0x44, accelerated)
        self.put("Q", self.stack, self.exit)
        self.put("2QI", self.stack + 0x28, self.motion, self.profile, len(wet_steps))
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.result)
        self.set(UC_X86_REG_RDX, self.hud)
        self.set(UC_X86_REG_R8, self.context)
        self.set(UC_X86_REG_R9, self.start)
        self.cpu.emu_start(0xC7460, self.exit, count=100000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        begin, end = self.get("2Q", self.result + 0x60)
        assert self.get("i", self.result + 0xB0) == (-1,)
        return [self.get("4d", item) for item in range(begin, end, 32)]


def expected_path(position, velocity, gravity, air_drag, water_drag, accelerated, wet_steps):
    drag = single(air_drag)
    rows = []
    segments = []
    for wet in wet_steps:
        endpoint = tuple(start + delta for start, delta in zip(position, velocity, strict=True))
        segments.append((position, endpoint))
        rows.append((*endpoint, drag))
        if accelerated:
            x, y, z = velocity
            inverse_length = 1.0 / math.sqrt(x * x + y * y + z * z)
            velocity = tuple(axis + axis * inverse_length * 0.1 for axis in velocity)
        x, y, z = velocity
        velocity = (x * drag, y * drag - gravity, z * drag)
        position = endpoint
        drag = single(water_drag if wet else air_drag)
    return segments, rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    for image in args.images:
        sample = TrajectorySample(image.read_bytes())
        frames = 0
        native_input = []
        native_rows = []
        for accelerated in (False, True):
            for wet_steps in ((), (False,), (False,) * 6, (True,) * 6, (True, False, True, False, False, True),
                              (False, True, True, False) * 25):
                inputs = ((-2.25, 7.0, -0.2), (0.21, 0.72, -1.17), 0.03, 0.99, 0.6, accelerated, wet_steps)
                expected_segments, expected_rows = expected_path(*inputs)
                rows = sample.integrate(*inputs)
                assert rows == expected_rows, (rows, expected_rows)
                assert sample.segments == expected_segments, (sample.segments, expected_segments)
                frames += len(rows)
                native_input.append(" ".join(str(value) for value in (
                    len(wet_steps), *inputs[0], *inputs[1], *inputs[2:5], int(accelerated), *map(int, wet_steps))))
                native_rows.append([value for row in rows for value in row])
        print(f"{image}: {frames} trajectory steps, ray segments, and drag transitions matched")
        if args.native:
            result = subprocess.run([str(args.native.resolve())], text=True, capture_output=True, check=True,
                                    input="\n".join(native_input) + "\n")
            actual = [list(map(float, row.split())) for row in result.stdout.splitlines()]
            assert actual == native_rows, (actual, native_rows)
            print(f"{image}: {frames} C++ trajectory points matched")


if __name__ == "__main__":
    main()
