"""Replay both captured stage-17 grouping and glyph batch paths."""

import argparse
import sys
import math
from pathlib import Path
import shlex
import struct
import subprocess

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_INVALID, UC_MEM_READ_UNMAPPED, UcError
from unicorn.x86_const import (
    UC_X86_REG_EFLAGS, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import Image, Sample, f32


RECORD = "12d4f2i3fIi4x"
ORIGINS = (10.0625, 11.125, -2.25, 9.75, 10.5, -3.0)


class OverlaySample(Sample):
    records = Sample.memory + 0x3000
    module = Sample.memory + 0x5100
    render = Sample.memory + 0x5400
    origins = Sample.memory + 0x5800
    format_object = Sample.memory + 0x5900
    formatter = Sample.memory + 0x30
    batch = Sample.memory + 0x51000
    batch_capacity = 0xf000

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", self.type0, self.base + 0x465af0)
        self.put("B", self.type0 + 0x12898, 1)
        self.put("B", self.type0 + 0x128a8, 1)
        self.put("Q", self.render + 0x258, self.type0)
        self.put("Q", self.module + 0x98, self.format_object)
        self.put("Q", self.format_object + 8, self.text)
        self.put("6d", self.origins, *ORIGINS)
        self.cpu.mem_write(self.text, b"%d\0")
        self.put("Q", self.base + 0x49e588, self.formatter)
        self.stub(self.formatter, self.format_amount)
        self.cpu.hook_add(UC_HOOK_CODE, self.record_draw,
                          begin=self.base + 0x19ea0, end=self.base + 0x19ea0)

    def c_string(self, address):
        return bytes(self.cpu.mem_read(address, 64)).split(b"\0", 1)[0]

    def length(self):
        address, = self.registers(UC_X86_REG_RCX)
        self.result(UC_X86_REG_RAX, len(self.c_string(address)))

    def format_amount(self):
        dest, capacity, template, args = self.registers(
            UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        assert capacity == 4 and template == self.text
        amount, = self.get("i", args)
        text = self.c_string(template) % amount
        if len(text) >= capacity:
            self.cpu.mem_write(dest, bytes(1))
            self.result(UC_X86_REG_RAX, 0xffffffff)
        else:
            self.cpu.mem_write(dest, text + b"\0")
            self.result(UC_X86_REG_RAX, len(text))

    def record_draw(self, *_):
        font, current, previous, offset, stack = self.registers(
            UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP)
        assert font == self.type0
        text, size, color, param8, param9, param10 = self.get("Qf4xQB7xf4xB", stack + 0x28)
        assert (size, param8, param9, param10) == (9, 0, 0, 0)
        argb, = self.get("I", color)
        self.labels.append((self.get("3d", current) + self.get("3d", previous) +
                            self.get("2d", offset) + (argb, self.c_string(text).decode("ascii"))))

    def check_resource(self, image):
        # The constructor's two resource entry points stop before reading their input.
        faults = []
        self.result(UC_X86_REG_EFLAGS, 0x202)

        def invalid(uc, access, address, size, *_):
            faults.append((uc.reg_read(UC_X86_REG_RIP) - self.base, access, address, size))
            return False

        # Keep the unmodified captured pointers while checking the two thunks.
        hook = self.cpu.hook_add(UC_HOOK_MEM_INVALID, invalid)
        for entry, input_rva in ((0x8673cf, 0x467301), (0xe41cb, 0x467151)):
            faults.clear()
            try:
                self.call(entry, self.base + input_rva, budget=500000)
            except UcError:
                assert faults == [(0xacc154, UC_MEM_READ_UNMAPPED, image.unpack("Q", 0x4e77c8)[0], 8)], faults
            else:
                raise AssertionError(f"resource thunk {entry:#x} did not reach the capture boundary")
        self.cpu.hook_del(hook)

    def frames(self, inputs, passes):
        stride = struct.calcsize("<" + RECORD)
        for index, record in enumerate(inputs):
            self.put(RECORD, self.records + index * stride, *record)
        self.put("2Q", self.module + 0xa8, self.records, self.records + len(inputs) * stride)
        for _ in range(passes):
            self.labels = []
            self.put("3Q", self.type0 + 0x12920, self.batch, self.batch, self.batch + self.batch_capacity)
            self.put("Q", self.stack + 0x28, self.origins + 24)
            self.call(0x9a110, self.module, 0, self.render, self.origins, budget=250000)
            assert self.get("I", self.type0 + 0x129a8) == (0x3e19999a,)
            assert self.get("B", self.type0 + 0x1299d) == (1,)
            assert self.get("H", self.type0 + 0x1299f) == (0x101,)
            assert self.get("B", self.type0 + 0x129b0) == (1,)
            self.check_glyphs()
            yield ([self.get(RECORD, self.records + index * stride) for index in range(len(inputs))],
                   self.labels)

    def check_glyphs(self):
        end, = self.get("Q", self.type0 + 0x12928)
        slots = iter(range(self.batch, end, 0x70))
        for *coordinates, argb, text in self.labels:
            for character in text:
                slot = next(slots)
                for offset, expected in ((0, coordinates[:3] + [1]), (0x10, coordinates[3:6] + [1]),
                                         (0x20, coordinates[6:8])):
                    assert_values(self.get(f"{len(expected)}f", slot + offset), list(map(f32, expected)))
                rgba = [f32(((argb >> shift) & 255) / 255) for shift in (16, 8, 0, 24)]
                assert self.get("4f", slot + 0x30) == tuple(rgba)
                assert self.get("fI", slot + 0x40) == (9, ord(character))
                assert self.get("If", slot + 0x50) == (1, f32(0.15))
                assert self.get("I", slot + 0x64) == (1,)
        assert next(slots, None) is None


def record(position=(2, 3, 4), amount=1, grouping_id=17, weight=1, salt=0):
    x, y, z = position
    return (x - 0.1 - salt, y - 0.2, z - 0.3,
            x + 0.4, y + 0.5 + salt, z + 0.6, x, y, z,
            x + salt, y - 2 * salt, z + 3 * salt,
            f32(salt + 1), f32(salt * 2), f32(salt + 0.3), f32(salt + 0.2),
            grouping_id, amount, f32(0.25 + salt), f32(0.5 + salt), f32(0.75 + salt),
            0xe09b234d + int(salt * 127), weight)


def cases():
    yield [], 1
    yield [record(amount=0), record(amount=1000), record(amount=999, grouping_id=18),
           record(amount=-99, grouping_id=-1), record(amount=-100, grouping_id=0)], 1
    yield [record((0, 0, 0), 5, weight=2, salt=0.25), record((0.5, 0, 0), 17, salt=0.5),
           record((0, 0, 0), 12, grouping_id=-17)], 2
    yield [record((0, 0, 0), 8, salt=0.125), record((0.7, 0, 0), 34, salt=0.25),
           record((0.4, 0, 0), 19, salt=0.375)], 2
    yield [record((0, 0, 0)), record((0.5, 0, 0)), record((1, 0, 0))], 2
    yield [record(grouping_id=0), record(amount=-1, grouping_id=0), record(amount=17, grouping_id=0),
           record(amount=7, grouping_id=-1)], 2
    yield [record(amount=0x7fffffff), record(amount=1), record(amount=7, grouping_id=5)], 1
    yield [record(), record((2, 3, 4.500000000000001)), record((2, 3, math.nan)),
           record((math.inf, 3, 4)), record((2, math.nan, 4))], 2


def assert_values(actual, expected):
    assert len(actual) == len(expected)
    for left, right in zip(actual, expected, strict=True):
        assert left == right or isinstance(left, float) and math.isnan(left) and math.isnan(right), (
            actual, expected)


def native_frames(executable, inputs):
    lines = []
    for records, passes in inputs:
        lines.append(" ".join(map(str, (len(records), passes, *ORIGINS))))
        lines.extend(" ".join(map(str, values)) for values in records)
    run = subprocess.run([executable.resolve()], input="\n".join(lines) + "\n", text=True,
                         check=True, capture_output=True)
    output = iter(run.stdout.splitlines())
    for records, passes in inputs:
        for _ in range(passes):
            label_count = int(next(output))
            actual_records = [tuple(map(float, next(output).split())) for _ in records]
            labels = []
            for _ in range(label_count):
                *geometry, argb, text = shlex.split(next(output))
                labels.append(tuple(map(float, geometry)) + (int(argb), text))
            yield actual_records, labels
    assert next(output, None) is None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--layout-exe", type=Path)
    args = parser.parse_args()
    inputs = list(cases())
    native = list(native_frames(args.layout_exe, inputs)) if args.layout_exe else None
    reference = None
    for path in args.images:
        image = Image(path)
        sample = OverlaySample(image)
        sample.check_resource(image)
        snapshots = [frame for records, passes in inputs for frame in sample.frames(records, passes)]
        if reference is None:
            reference = snapshots
        for candidate in (reference, native):
            if candidate is None:
                continue
            for (records, labels), (other_records, other_labels) in zip(snapshots, candidate, strict=True):
                for left, right in zip(records, other_records, strict=True):
                    assert_values(left, right)
                for left, right in zip(labels, other_labels, strict=True):
                    assert_values(left, right)
        print(f"{path}: {len(snapshots)} grouping and draw frames, with both resource boundaries")


if __name__ == "__main__":
    main()
