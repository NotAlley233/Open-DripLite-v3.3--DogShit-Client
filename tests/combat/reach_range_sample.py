"""Replay module #32 range publication and MT19937 from both original images."""

import argparse
import sys
from pathlib import Path
import struct
import subprocess
from typing import NamedTuple

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP,
    UC_X86_REG_RSI, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


def float_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


class Step(NamedTuple):
    name: str
    now: int
    stop: bool = False
    enabled: bool = True
    available: int = 7
    minimum: int = float_bits(3.2)
    maximum: int = float_bits(5.65)
    expected: int | None = None

    def native_line(self):
        return f"{self.now} {int(self.stop)} {int(self.enabled)} {self.available} {self.minimum} {self.maximum}"


class RangeSample(Sample):
    module = Sample.heap
    frame_wrappers = Sample.objects

    def __init__(self, image, seed):
        super().__init__(image)
        self.put("Q", 0x49EDA8, self.module)
        # Normalize only the virtual entries exercised by this replay.
        capture_base = self.get("Q", 0x467638)[0] - 0x49570
        assert self.get("Q", 0x467628)[0] - capture_base == 0x493C0
        assert self.get("Q", 0x46D1E8)[0] - capture_base == 0xB5AD0
        self.put("Q", 0x467628, 0x493C0)
        self.put("Q", 0x467638, 0x49570)
        self.put("Q", self.module, 0x46D1B8)
        self.put("Q", 0x46D1E8, 0xB5AD0)
        self.stub(0x42BF60, lambda *_: None)
        self.stub(0x42C010, lambda *_: self.set(UC_X86_REG_RAX, seed))
        self.stub(0x4A820, self.phases)
        self.stub(0xB5E20, lambda *_: None)
        self.stub(0xB6E90, lambda *_: None)
        for index, offset in enumerate((0x10, 0x18, 0x28)):
            self.put("Q", self.context + offset, self.frame_wrappers + index * 8)

        # The constructor prefix builds display strings. Begin where the numeric state starts.
        self.set(UC_X86_REG_RSI, self.module)
        self.call(0x4606A, self.stack - 0x78)
        assert self.get("Q", self.module + 0xAF0) == (0,)
        assert self.get("I", self.module + 0xAF8) == (float_bits(3.0),)
        assert self.read_range() == float_bits(3.0)
        self.call(0x3E6A0, self.stack)
        assert self.reg(UC_X86_REG_RAX) == self.module

    def phases(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.module
        assert self.get("I", self.reg(UC_X86_REG_RDX)) == (1,)
        assert self.get("I", self.reg(UC_X86_REG_R8)) == (14,)

    def call(self, entry, stack):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, stack)
        self.cpu.emu_start(entry, self.exit, count=20000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def read_range(self):
        return self.get("I", self.module + 0xB08)[0]

    def run(self, step):
        self.put("B", self.config + 0x2C8, step.enabled)
        self.put("2I", self.config + 0x2D8, step.minimum, step.maximum)
        self.put("Q", self.context + 0x50, step.now)
        for index in range(3):
            available = step.available & (1 << index)
            self.put("Q", self.frame_wrappers + index * 8, self.window if available else 0)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, 0)
        self.call(0x3E380 if step.stop else 0xB5BF0, self.stack)
        return self.read_range()


def cases():
    base = float_bits(3.0)
    four = float_bits(4.0)
    six = float_bits(6.0)
    seven = float_bits(7.0)
    yield Step("initial time", 0, expected=base)
    yield Step("initial boundary", 1000, expected=base)
    yield Step("first sample", 1001)
    yield Step("same timestamp", 1001, minimum=six, maximum=six)
    yield Step("sample boundary", 2001, minimum=six, maximum=six)
    yield Step("fixed endpoints", 2002, minimum=four, maximum=four, expected=four)
    yield Step("lifecycle deactivation", 2003, stop=True, expected=base)
    yield Step("restart waits for previous sample", 2004, minimum=six, maximum=six, expected=base)
    yield Step("restart boundary", 3002, minimum=six, maximum=six, expected=base)
    yield Step("restart resamples", 3003, minimum=six, maximum=six, expected=six)
    yield Step("disabled configuration", 4004, enabled=False, expected=base)
    yield Step("enabled after disabled configuration", 4004, minimum=six, maximum=six, expected=six)
    for index, source in enumerate(("world", "player", "settings")):
        now = 5005 + 1001 * index
        yield Step(f"missing {source}", now, available=7 ^ (1 << index), expected=base)
        yield Step(f"restored {source}", now, minimum=seven, maximum=seven, expected=seven)
    yield Step("clock regresses", 1, minimum=four, maximum=four, expected=seven)
    yield Step("reversed endpoints", 8008, minimum=six, maximum=four, expected=four)
    yield Step("negative zero ties", 9009, minimum=0, maximum=0x80000000, expected=0x80000000)
    yield Step("unordered lower endpoint", 10010, minimum=0x7FC00001, maximum=four, expected=four)
    yield Step("unordered upper endpoint", 11011, minimum=four, maximum=0x7FC00002, expected=0x7FC00002)
    for index in range(650):
        yield Step(f"generator sample {index}", 12012 + index * 1001)
    yield Step("clock near unsigned wrap", (1 << 64) - 501, minimum=six, maximum=six, expected=six)
    yield Step("wrapped boundary", 499, minimum=four, maximum=four, expected=six)
    yield Step("wrapped next sample", 500, minimum=four, maximum=four, expected=four)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    steps = tuple(cases())
    for path in args.images:
        raw = path.read_bytes()
        for seed in (0, 0xDEADBEEF):
            native = subprocess.run([str(args.native.resolve())], check=True, capture_output=True, text=True,
                                    input="\n".join([str(seed), *(step.native_line() for step in steps)]) + "\n")
            initial, *results = map(int, native.stdout.splitlines())
            image = RangeSample(raw, seed)
            assert initial == image.read_range()
            for step, result in zip(steps, results, strict=True):
                original = image.run(step)
                if step.expected is not None:
                    assert original == step.expected, (path, seed, step.name, original, step.expected)
                assert result == original, (path, seed, step.name, result, original)
        print(f"{path}: {len(steps)} range transitions per seed across two seeds")


if __name__ == "__main__":
    main()
