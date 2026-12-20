"""Replay the original module #5 turn state initialization and refresh."""

import argparse
import sys
from dataclasses import astuple, dataclass, replace
import math
from pathlib import Path
import random
import struct

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RIP, UC_X86_REG_RSI,
    UC_X86_REG_R15, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM1,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.combat.aim_assist_sample import AssociationSample, Entity, Frame, Options
from tests.combat.aim_assist_turn_sample import f32, step_for


UINT32_MAX = (1 << 32) - 1
ENTROPY = 12345
RESIDUALS = (0.125, -0.625)
SENSITIVITY = f32(0.8)
RNG_STATES = ((1, 2, 3, 4), (7, 19, 31, 47), (0, 0, 0, 0))
AXES = (0xa80, 0xab0)
TARGET = Frame((Entity(41, (0, 0, 2)),))


def draw(state):
    lcg, shift, low, carry = state
    lcg = (lcg * 0x12bf507d + 0x12d687) & UINT32_MAX
    shift ^= (shift << 5) & UINT32_MAX
    shift ^= shift >> 7
    shift ^= (shift << 22) & UINT32_MAX
    carry, low = divmod(low * 0xfffa2849 + carry, 1 << 32)
    return f32(((lcg + shift + low) & UINT32_MAX) * (2 ** -32)), (lcg, shift, low, carry)


@dataclass(frozen=True)
class Curve:
    low: float
    high: float
    period_low: float
    period_high: float
    progress: float
    inverse_period: float
    start: float
    end: float
    rng: tuple[int, ...]

    def pack(self):
        *values, rng = astuple(self)
        return (*values, *rng)

    def refresh(self, speed):
        low, high = (f32(speed * f32(factor)) for factor in (0.9, 1.1))
        if (low, high) == (self.low, self.high):
            return self
        end, rng = draw(self.rng)
        return replace(self, low=low, high=high, progress=1.0, end=end, rng=rng)

    def advance(self, elapsed):
        progress = f32(self.progress + f32(self.inverse_period * elapsed))
        if not progress >= 1.0:
            return replace(self, progress=progress), 0
        duration, rng = draw(self.rng)
        period = f32(self.period_low + f32(f32(self.period_high - self.period_low) * duration))
        for attempt in range(1, 13):
            endpoint, rng = draw(rng)
            if not abs(f32(endpoint - self.end)) < f32(0.2):
                break
        return replace(self, progress=0.0, inverse_period=f32(1.0 / period),
                       start=self.end, end=endpoint, rng=rng), attempt


def initial_curve(low, high, state, unix_millis):
    duration, state = draw(state)
    start, state = draw(state)
    end, _ = draw(state)
    period = f32(f32(duration * 0.5) + 0.5)
    return Curve(low, high, 0.5, 1.0, 0.0, f32(1.0 / period), start, end,
                 (123456789, unix_millis % UINT32_MAX, 0x02937ba4, 0x0063d771))


def mt_reference():
    state = [ENTROPY]
    for index in range(1, 624):
        prior = state[-1]
        state.append((1812433253 * (prior ^ (prior >> 30)) + index) & UINT32_MAX)
    rng = random.Random()
    rng.setstate((3, (*state, 624), None))
    return rng


def mt_unit(rng):
    low, high = rng.getrandbits(32), rng.getrandbits(32)
    return (high * 4294967296.0 + low) * (2 ** -64)


class StateSample(AssociationSample):
    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x49e578, self.exit + 0x740)
        self.stub(self.exit + 0x740, self.entropy)
        self.cpu.hook_add(UC_HOOK_CODE, self.use_vertical_clock, begin=0x40a15, end=0x40a15)

    def entropy(self, *_):
        self.put("I", self.reg(UC_X86_REG_RCX), self.entropy_seed)
        self.set(UC_X86_REG_RAX, 0)

    def use_vertical_clock(self, *_):
        self.now = self.vertical_clock

    def assert_curve(self, offset, expected):
        actual = self.get("8f4I", self.module + offset)
        assert actual == expected.pack(), (hex(offset), actual, expected)

    def construct_state(self, unix_millis, seeds, *, entropy=ENTROPY):
        self.reset()
        self.cpu.mem_write(self.module, b"\x7c" * 0xb70)
        clocks = (unix_millis, unix_millis) if isinstance(unix_millis, int) else unix_millis
        self.now, self.vertical_clock = clocks
        self.entropy_seed = entropy
        for offset, seed in zip(AXES, seeds, strict=True):
            self.put("4I", self.module + offset + 0x20, *seed)
        self.set(UC_X86_REG_RSI, self.module)
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.cpu.emu_start(0x405dd, 0x40aa7, count=15000)
        assert self.reg(UC_X86_REG_RIP) == 0x40aa7
        curves = tuple(initial_curve(*bounds, seed, clock)
                       for bounds, seed, clock in zip(((4.0, 5.0), (1.0, 3.0)), seeds, clocks, strict=True))
        for offset, curve in zip(AXES, curves, strict=True):
            self.assert_curve(offset, curve)
        assert self.get("Q2d", self.module + 0xa68) == (0, 0.0, 1.0)
        assert self.get("I", self.module + 0xa8) == (entropy,)
        assert self.get("2df", self.module + 0xb08) == (0.0, 0.0, 0.0)
        assert self.get("Q3BxI2f", self.module + 0xb20) == (0, 0, 0, 1, 10, 0.0, 0.0)
        return curves

    def phase6(self, curves, speeds, *, frame=TARGET, options=Options(), eligible=True, submits=True):
        speeds = tuple(map(f32, speeds))
        self.put("2f", self.config + 0x28, *speeds)
        self.put("f", self.settings + 0x2a4, SENSITIVITY)
        self.put("2df", self.module + 0xb08, *RESIDUALS, -7.0)
        previous = self.get("2f", self.module + 0xb30)
        self.run("6", options, frame)
        if eligible:
            curves = tuple(curve.refresh(speed) if prior != speed else curve
                           for curve, prior, speed in zip(curves, previous, speeds, strict=True))
        for offset, curve in zip(AXES, curves, strict=True):
            self.assert_curve(offset, curve)
        assert self.get("2f", self.module + 0xb30) == (speeds if eligible else previous)
        expected = (*RESIDUALS, step_for(SENSITIVITY)) if submits else (0.0, 0.0, -7.0)
        assert self.get("2df", self.module + 0xb08) == expected
        assert self.get("bxI", self.module + 0xb2a) == (1, 10)
        return curves

    def check_lifecycle(self):
        curves = self.construct_state(1_700_000_000_000, RNG_STATES[:2])
        self.put("i", self.module + 0xb68, 0)  # The constructor writes the cached age after the replay slice.
        cases = (
            ((3.0, 2.0), {}), ((3.0, 2.0), {}), ((4.0, 2.0), {}), ((4.0, 0.0), {}),
            ((0.0, 0.0), {}), ((0.0, -0.0), {}),
            ((1.5, 0.625), {"frame": replace(TARGET, entities=()), "options": Options(retention=0)}),
            ((2.0, 3.0), {"options": Options(flags=1), "submits": False}),
            ((2.25, 3.0), {"frame": replace(TARGET, flags=15), "options": Options(flags=2), "submits": False}),
            ((3.0, 3.5), {"frame": replace(TARGET, flags=TARGET.flags | 0x90),
                          "options": Options(flags=4), "submits": False}),
            ((1.0, 2.0), {"frame": replace(TARGET, flags=TARGET.flags & ~1), "eligible": False, "submits": False}),
            ((1.0, 3.0), {"frame": replace(TARGET, flags=TARGET.flags & ~2), "eligible": False, "submits": False}),
            ((1.0, 4.0), {"frame": replace(TARGET, age=99), "eligible": False, "submits": False}),
        )
        for speeds, kwargs in cases:
            curves = self.phase6(curves, speeds, **kwargs)
        # Mismatched raw cache with equal computed endpoints updates only the cache.
        self.put("2f", self.module + 0xb30, -7.0, -8.0)
        self.phase6(curves, (3.0, 3.5))
        self.put("2df", self.module + 0xb08, *RESIDUALS, 1.5)
        self.put("bxI", self.module + 0xb2a, -1, 37)
        assert self.run("disable", Options(), TARGET) == -1
        assert self.get("2df", self.module + 0xb08) == (0.0, 0.0, 1.5)
        assert self.get("bxI", self.module + 0xb2a) == (-1, 37)
        assert self.get("2f", self.module + 0xb30) == (3.0, 3.5)
        for offset, curve in zip(AXES, curves, strict=True):
            self.assert_curve(offset, curve)
        return len(cases) + 2

    def check_advance(self, seed, elapsed, progress, previous_end):
        curve = Curve(4.0, 5.0, 0.5, 1.0, progress, 2.0, f32(0.2), previous_end, seed)
        self.put("8f4I", self.module + AXES[0], *curve.pack())
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module + AXES[0])
        self.set(UC_X86_REG_XMM1, struct.unpack("<Q", struct.pack("<d", elapsed))[0])
        self.cpu.emu_start(0x52f50, self.exit, count=5000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        expected, attempts = curve.advance(elapsed)
        self.assert_curve(AXES[0], expected)
        return attempts

    def check_countdown(self, old_count, speed):
        self.construct_state(2500, RNG_STATES[:2])
        # This fixture maps the captured image at zero, so the two virtual slots use RVAs.
        self.put("Q", self.module + 0x98, self.vtable + 0x600)
        self.put("Q", self.vtable + 0x600, 0x493c0)
        self.put("Q", self.vtable + 0x610, 0x49570)
        self.put("f", self.config + 0x28, speed)
        self.put("bxI", self.module + 0xb2a, 1, old_count)
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.set(UC_X86_REG_RSI, self.module)
        self.set(UC_X86_REG_R15, self.config)
        self.cpu.emu_start(0x515b9, 0x51646, count=5000)
        assert self.reg(UC_X86_REG_RIP) == 0x51646
        if old_count > 1:
            assert self.get("bxI", self.module + 0xb2a) == (1, old_count - 1)
            assert self.get("Q", self.module + 0xa68) == (0,)
        else:
            base = math.floor(f32(f32(10.0 - min(f32(speed), 5.0)) * 20.0))
            period = max(150, min(350, int(mt_unit(mt_reference()) * 200.0 + 150.0)))
            assert self.get("bxI", self.module + 0xb2a) == (-1, base + period)
            assert self.get("Q", self.module + 0xa68) == (2,)

    def check_mt_samples(self):
        self.construct_state(2500, RNG_STATES[:2])
        rng = mt_reference()
        for index in range(320):
            self.put("Q", self.stack, self.exit)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, self.module + 0x98)
            self.cpu.emu_start(0x493c0, self.exit, count=500)
            assert self.reg(UC_X86_REG_RIP) == self.exit
            expected, = struct.unpack("<Q", struct.pack("<d", mt_unit(rng)))
            assert self.reg(UC_X86_REG_XMM0) & ((1 << 64) - 1) == expected
            assert self.get("Q", self.module + 0xa68) == ((2 * (index + 1)) % 624,)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    args = parser.parse_args()
    for path in args.images:
        sample = StateSample(path.read_bytes())
        for unix_millis, seed in zip((0, UINT32_MAX, UINT32_MAX + 17), RNG_STATES, strict=True):
            sample.construct_state((unix_millis, unix_millis + 19), (seed, RNG_STATES[1]))
        lifecycle = sample.check_lifecycle()
        attempts = {sample.check_advance((seed, 2, 3, 4), elapsed, progress, f32(0.5))
                    for seed in range(120) for elapsed, progress in ((0.0, 0.5), (0.25, 0.5), (2.0, 0.5))}
        assert {0, 1, 2, 3} <= attempts, attempts
        assert sample.check_advance((20510, 2, 3, 4), 0.25, 0.5, 0.5) == 12
        assert abs(sample.get("f", sample.module + AXES[0] + 0x1c)[0] - 0.5) < f32(0.2)
        for old_count, speed in ((10, 0.0), (2, 3.5), (1, 1.8125), (0, 8.0)):
            sample.check_countdown(old_count, speed)
        sample.check_mt_samples()
        print(f"{path.parent.name}: 3 initializations, {lifecycle} lifecycle cases, 361 curve steps, "
              "4 signed countdowns and 320 bit-exact MT samples")


if __name__ == "__main__":
    main()
