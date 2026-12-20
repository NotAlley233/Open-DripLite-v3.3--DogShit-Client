"""Replay module #7 click intervals with the same draws and clock in each image."""

import argparse
import sys
from dataclasses import astuple, dataclass, replace
from pathlib import Path
import random
import struct
import subprocess

from unicorn.x86_const import UC_X86_REG_R8, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RSP
from unicorn.x86_const import UC_X86_REG_XMM0, UC_X86_REG_XMM3

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


@dataclass(frozen=True)
class Case:
    right: int = 0
    pressed: int = 0
    configured_rate: float = 12.5
    mode: int = 0
    short_release: int = 0
    container_open: int = 0
    nearby: int = 0
    target_hurt: int = 0
    attack_delay_gate: int = 0
    rate: float = 0
    fraction: float = 0
    remaining: int = 0
    far_chance: float = 0.05
    near_chance: float = 0.03
    slow_run: int = 0
    last_run_nearby: int = 0
    short_release_phase: int = 0
    milliseconds: int = 275125


class CadenceSample(Sample):
    module = Sample.heap
    button = Sample.context + 0x80
    banks = (0xb0, 0x3c28, 0x77a0, 0xb318)

    def __init__(self, image):
        super().__init__(image)
        base, = self.get("Q", 0x465210)
        base -= 0x49e208
        for address, expected in ((0x467628, (0x493c0, 0x49560, 0x49570)),
                                  (0x467678, (0x493c0, 0x49af0, 0x49ba0)),
                                  (0x4676a0, (0x4a2b0, 0x49560, 0x4a2d0))):
            assert tuple(pointer - base for pointer in self.get("3Q", address)) == expected

        for index, offset in enumerate((*self.banks, 0xeed0, 0xf8c8)):
            table = self.vtable + 0x100 + index * 0x20
            entry = self.exit + 0x200 + index * 0x10
            self.put("Q", self.module + offset, table)
            self.put("3Q", table, entry, 0x49560, entry)
            call = str(index) if index < 4 else "FU"[index - 4]
            self.stub(entry, lambda *_args, call=call, offset=offset: self.draw(call, offset))
        self.stub(0xe64b0, self.clock)

    def set_double(self, value):
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", value))[0])

    def draw(self, call, offset):
        assert self.reg(UC_X86_REG_RCX) == self.module + offset
        self.calls.append(call)
        self.set_double(next(self.draws))

    def clock(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.module + self.timer
        self.calls.append("T")
        self.set_double(self.milliseconds / 1000)

    def replay(self, case, draws):
        self.calls, self.draws, self.milliseconds = [], iter(draws), case.milliseconds
        self.timer = 0xee90 + 0x18 * case.right
        self.put("iB", self.config + 0x48, case.mode, case.short_release)
        self.put("i", self.button, case.right)
        self.put("2Q", self.module + self.timer + 8, 0x937, 0x276)
        self.put("2Q", self.module + (0xee90 + 0x18 * (1 - case.right)) + 8, 0x231, 0x99b)
        self.put("f", self.module + 0xa0 + 4 * case.right, case.rate)
        self.put("f", self.module + 0xa8 + 4 * case.right, case.fraction)
        self.put("B3xi3Bxff", self.module + 0x102f8, case.slow_run, case.remaining, case.nearby,
                 case.target_hurt, case.last_run_nearby, case.far_chance, case.near_chance)
        self.put("B2xB", self.module + 0x10311, case.container_open, case.short_release_phase)
        self.put("i", self.module + 0x10324, case.attack_delay_gate)
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.button)
        self.set(UC_X86_REG_R8, case.pressed)
        self.set(UC_X86_REG_XMM3, struct.unpack("<I", struct.pack("<f", case.configured_rate))[0])
        self.cpu.emu_start(0x57d00, self.exit, count=16000)
        assert self.reg(UC_X86_REG_RSP) == self.stack + 8
        assert self.get("2Q", self.module + (0xee90 + 0x18 * (1 - case.right)) + 8) == (0x231, 0x99b)

        delay, start = self.get("2Q", self.module + self.timer + 8)
        rate, = self.get("I", self.module + 0xa0 + case.right * 4)
        fraction, = self.get("I", self.module + 0xa8 + case.right * 4)
        remaining, = self.get("i", self.module + 0x102fc)
        chances = self.get("2I", self.module + 0x10304)
        slow_run, = self.get("B", self.module + 0x102f8)
        last_run_nearby, = self.get("B", self.module + 0x10302)
        phase, = self.get("B", self.module + 0x10314)
        return start, delay, rate, fraction, remaining, *chances, slow_run, last_run_nearby, phase, "".join(self.calls)


def cases():
    default = Case()
    tail = (0.9, 0.25, 0.75) * 30
    yield "cached held rate", replace(default, pressed=1, rate=12.0, fraction=0.75), ()
    yield "sample left while already held", replace(default, pressed=1, mode=1), (0.125, 0.25, 0.5)
    yield "sample right while already held", replace(default, right=1, pressed=1), (0.125, 0.25, 0.5)
    yield "normal left release", replace(default, mode=1), (0.125, 0.25, 0.5, 0.6, 0.25, 0.7)
    yield "right release", replace(default, right=1), (0.125, 0.25, 0.5, 0.6, 0.25, 0.7)
    yield "container bypasses rate adjustment", replace(default, mode=2, container_open=1), tail
    yield "alternate free interval", replace(default, short_release=1), tail
    yield "alternate fixed interval", replace(default, short_release=1, short_release_phase=1), tail
    yield "restart slowdown run nearby", replace(default, nearby=1), (0.5, 0.5, 0.01, 0.1, 0.9, 0.1, 0.9) + tail
    yield "restart other run outside range", default, (0.5, 0.5, 0.01, 0.9, 0.1, 0.9, 0.1) + tail
    yield "mode two with an extra divisor", replace(default, mode=2, target_hurt=1, remaining=2), tail
    yield "mode two without the extra divisor", replace(default, mode=2, attack_delay_gate=1), tail
    yield "wrap the signed run counter", replace(default, nearby=1, remaining=-(1 << 31)), tail
    yield "cancel hold rejection threshold after 50 draws", replace(default, mode=1), (
        0.5, 0.5, 0.5, 0.8, *([0.2] * 49), 0.7,
    )
    yield "at least one millisecond", replace(default, pressed=1, fraction=0.0, rate=12.0), ()
    yield "unsigned delay crossing half range", replace(default, pressed=1, fraction=1.1, rate=1e-16), ()
    yield "delay overflow", replace(default, pressed=1, fraction=1.0, rate=1e-20), ()
    rng = random.Random(7)
    for index in range(576):
        case = Case(
            rng.randrange(2), rng.randrange(2), rng.choice((0.0, 8.0, 13.75, 20.0, 30.0, 100.0)),
            rng.randrange(3), rng.randrange(2), rng.randrange(2), rng.randrange(2), rng.randrange(2), rng.randrange(2),
            rng.choice((0.0, 8.5, 12.0, 100.0)), rng.random(), rng.randrange(-4, 6), rng.random(), rng.random(),
            rng.randrange(2), rng.randrange(2), rng.randrange(2), rng.randrange(9 << 16) * 125,
        )
        yield f"generated {index}", case, tuple(rng.random() for _ in range(80)) + tail


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    operations = tuple(cases())
    commands = [" ".join(map(str, (*astuple(case), len(draws), *draws))) for _, case, draws in operations]
    native = subprocess.run([str(args.native.resolve())], input="\n".join(commands) + "\n",
                            text=True, capture_output=True, check=True)
    for image in args.images:
        sample = CadenceSample(image.read_bytes())
        for (name, case, draws), row in zip(operations, native.stdout.splitlines(), strict=True):
            result = sample.replay(case, draws)
            assert " ".join(map(str, result)) == row, (image, name, result, row)
        print(f"{image}: {len(operations)} click interval and draw-order comparisons")


if __name__ == "__main__":
    main()
