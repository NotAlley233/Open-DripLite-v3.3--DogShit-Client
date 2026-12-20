"""Compare chunk scheduling, publication, and validation against both captures."""

import argparse
import sys
from pathlib import Path
import struct
import subprocess
from typing import NamedTuple

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


RECORD = struct.Struct("<3i4xQQ2f4B4x")
VALIDATED = 0x2b


class Tick(NamedTuple):
    span: int
    mode: int = 0
    validate: int = 0
    x: float = -0.25
    y: float = 63.75
    z: float = 31.75
    min_y: int = -64
    count: int = 0
    first_x: int = 0


class ScanSample(Sample):
    module = Sample.base + 0x12000
    player = Sample.objects
    world = Sample.objects + 0x200
    bridge = Sample.objects + 0x300
    bridge_meta = Sample.objects + 0x500
    environment = Sample.objects + 0x600
    environment_vt = Sample.objects + 0x700
    pending = Sample.base + 0x50000
    capacity = 8192
    published = pending + capacity * RECORD.size

    def __init__(self, image):
        super().__init__(image)
        self.cpu.mem_map(self.pending, 2 * self.capacity * RECORD.size)
        self.put("Q", 0x465210, 0x49e208)
        self.version, = self.get("i", 0x49e208)
        assert self.version in (15, 54), self.version
        world_ref, player_ref = self.context + 0x100, self.context + 0x108
        self.put("2Q", self.context + 0x10, world_ref, player_ref)
        self.put("2Q", world_ref, self.world, self.player)
        self.put("2Q", self.world, self.bridge, 1)
        self.put("2Q", self.bridge, self.vtable, self.bridge_meta)
        self.put("Q", self.bridge + 0x1b8, 1)
        self.put("Q", self.bridge_meta + 0x18, self.environment)
        self.put("Q", self.environment, self.environment_vt)
        self.put("Q", self.vtable + 0x18, self.exit + 0x100)
        self.stub(self.exit + 0x100, self.chunk_lookup)
        self.put("2Q", self.environment_vt + 0x98, self.exit + 0x110, self.exit + 0x110)
        self.stub(self.exit + 0x110, lambda *_: None)
        self.stub(0x66e20, self.world_min_y)
        self.stub(0x68340, self.legacy_section)
        self.stub(0x68700, self.modern_section)
        self.stub(0x68d30, self.legacy_validation)
        self.stub(0x692f0, self.modern_validation)
        self.reset()

    def reset(self):
        self.cpu.mem_write(self.module, bytes(0x1a60))
        for offset, start in ((0x1a08, self.pending), (0x1a20, self.published)):
            self.put("3Q", self.module + offset, start, start, start + self.capacity * RECORD.size)
        self.put("B", self.module + 0x1a38, 1)

    def int_arg(self, register):
        return struct.unpack("<i", struct.pack("<I", self.reg(register) & 0xffffffff))[0]

    def world_min_y(self, *_):
        self.set(UC_X86_REG_RAX, self.tick.min_y & 0xffffffff)

    def chunk_lookup(self, *_):
        self.chunks.append([self.int_arg(UC_X86_REG_R8), self.int_arg(UC_X86_REG_R9), 0, 0])
        self.set(UC_X86_REG_RAX, 1)

    def legacy_section(self, *_):
        index, = self.get("i", self.reg(UC_X86_REG_RSP) + 0x30)
        self.section(index, 0)

    def modern_section(self, *_):
        index, min_y = self.get("i4xi", self.reg(UC_X86_REG_RSP) + 0x38)
        self.section(index, min_y)

    def section(self, index, min_y):
        assert self.chunks[-1][2] == index
        self.chunks[-1][2:] = [index + 1, min_y]
        if len(self.chunks) == 1 and index == 0 and self.tick.count:
            end, capacity = self.get("2Q", self.module + 0x1a10)
            records = b"".join(RECORD.pack(self.tick.first_x + offset, 0, 0, 0, 0, 0., 0., 0, 0, 0, 0)
                               for offset in range(self.tick.count))
            assert end + len(records) <= capacity
            self.cpu.mem_write(end, records)
            self.put("Q", self.module + 0x1a10, end + len(records))

    def legacy_validation(self, *_):
        self.validate_records(self.int_arg(UC_X86_REG_R8), 0)

    def modern_validation(self, *_):
        self.validate_records(self.int_arg(UC_X86_REG_R9), self.int_arg(UC_X86_REG_R8))

    def validate_records(self, batch, min_y):
        start, end = self.get("2Q", self.module + 0x1a20)
        offset, = self.get("Q", self.module + 0x1a40)
        first = start + offset * RECORD.size
        count = min(batch, (end - first) // RECORD.size)
        assert count > 0
        x, = self.get("i", first)
        self.validations.append((x, count, min_y))
        for address in range(first, first + count * RECORD.size, RECORD.size):
            self.put("B", address + VALIDATED, 1)

    def run(self, tick):
        self.tick, self.chunks, self.validations = tick, [], []
        self.put("3d", self.player + 0x140, tick.x, tick.y, tick.z)
        self.put("2i", self.config + 0x88, tick.mode, tick.span)
        self.put("B", self.config + 0x94, tick.validate)
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module),
                                (UC_X86_REG_RDX, self.context), (UC_X86_REG_R8, self.config + 0x7c)):
            self.set(register, value)
        self.cpu.emu_start(0x67ad0, self.exit, count=250_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, (tick, hex(self.reg(UC_X86_REG_RIP)))

        start, end = self.get("2Q", self.module + 0x1a20)
        count = (end - start) // RECORD.size
        first_x, last_x, marked = 0, 0, 0
        if count:
            raw = self.cpu.mem_read(start, end - start)
            first_x, = struct.unpack_from("<i", raw)
            last_x, = struct.unpack_from("<i", raw, len(raw) - RECORD.size)
            marked = sum(raw[VALIDATED::RECORD.size])
        validate, = self.get("B", self.module + 0x1a48)
        dirty, = self.get("B", self.module + 0x1a58)
        self.put("B", self.module + 0x1a58, 0)
        return [len(self.chunks), *(value for chunk in self.chunks for value in chunk),
                len(self.validations), *(value for batch in self.validations for value in batch),
                count, first_x, last_x, marked, validate, dirty]


def cases(version):
    # Official Range includes spans above the old local-control limit of 15.
    for span in (16, 23, 32):
        yield None
        width = span | 1
        steps = (width * width + (31 if version == 15 else 15)) // (32 if version == 15 else 16)
        for cursor in range(steps):
            yield Tick(span, count=int(cursor == 0), first_x=90)

    # Width nine produces disjoint legacy batches and overlapping modern batches.
    steps = 3 if version == 15 else 6
    for count, first_x in ((3, 20), (3, 40), (0, 0)):
        for cursor, y in enumerate((-16.25, 64., 128., 63.5, 127.5, 128.5)[:steps]):
            yield Tick(9, x=-0.25 + 8 * cursor, y=y, min_y=-32 if cursor % 2 else -64,
                       count=count if cursor == 0 else 0, first_x=first_x)

    yield None
    for cursor in range(6 if version == 15 else 4):
        yield Tick(7, mode=1, y=128, count=int(cursor == 0), first_x=60)
    yield Tick(7, mode=1)

    # Exercise additive validation strides and a final batch clipped to the record count.
    yield None
    divisor = 2048 if version == 15 else 1024
    for count in (1, divisor, divisor + 1, 3 * divisor + 2):
        yield Tick(1, validate=1, count=count, first_x=80)
        yield from (Tick(1, validate=1) for _ in range((count + divisor - 1) // divisor))
    yield Tick(1, validate=1)
    yield Tick(1, validate=1)


def check(image, native):
    sample = ScanSample(image.read_bytes())
    commands, expected, frames = [], [], []
    for tick in cases(sample.version):
        if tick is None:
            commands.append("R")
            sample.reset()
            continue
        commands.append(" ".join(map(str, ("T", sample.version, *tick))))
        expected.append(sample.run(tick))
        frames.append(tick)

    replay = subprocess.run([str(native.resolve())], input="\n".join(commands) + "\n",
                            capture_output=True, text=True, check=True)
    actual = [list(map(int, line.split())) for line in replay.stdout.splitlines()]
    assert len(actual) == len(expected), (image, len(actual), len(expected))
    for index, (got, want) in enumerate(zip(actual, expected)):
        assert got == want, (image, index + 1, frames[index], got, want)
    print(f"{image.parent.name}: {len(expected)} matching scan and validation observations")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    for image in args.images:
        check(image, args.native)


if __name__ == "__main__":
    main()
