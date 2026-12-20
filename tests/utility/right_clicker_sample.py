"""Replay module #34's right-button state and sampler construction in both images."""

import argparse
import sys
from dataclasses import astuple, dataclass, replace
from pathlib import Path
import math
import random
import struct
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample
from tests.combat.auto_clicker_sampling_sample import SamplingSample


LOCAL, WORLD, SETTINGS, INTERACT, INVENTORY, FULL, RIGHT, LEFT, SHIFT, WINDOW, BLOCK, REJECT, INDIRECT = (
    1 << bit for bit in range(13)
)
LIVE = LOCAL | WORLD | SETTINGS
BLOCKS, WOOL, THROWABLES, SHIFT_INVENTORY, PAUSE = (1 << bit for bit in range(5))
ITEMS = {15: (0, 332, 344, 384, 35, 35, 262, 368, 34, 36),
         54: (0, 945, 960, 1138, 202, 217, 822, 1042, 201, 218)}
CURSOR = (-70000, 80910)


@dataclass(frozen=True)
class Step:
    ticks: int = 125
    stride: int = 0
    flags: int = LIVE | INTERACT | WINDOW
    config: int = 0
    item: int = 0
    use_ticks: int = 0
    startup_delay: int = 0
    rate: float = 13.5


class ButtonSample(Sample):
    module = Sample.heap
    player = Sample.base + 0x15000
    inventory = player + 0x400
    stack_item = player + 0x800
    item = player + 0xC00
    hotbar = player + 0x1000
    empty = player + 0x1200
    indirect = player + 0x1400
    inventory_bridge = player + 0x1600
    stack_bridge = player + 0x1800
    player_table = Sample.vtable + 0x400
    inventory_table = Sample.vtable + 0x800
    stack_table = Sample.vtable + 0xA00
    reference_table = Sample.vtable + 0xB00
    handle = 0x2345

    def __init__(self, image):
        super().__init__(image)
        version, = self.get("I", 0x49e208)
        self.item_ids = ITEMS[version]
        self.modern = version >= 23
        self.put("Q", 0x465210, 0x49e208)
        self.put("Q", self.player, self.objects)
        self.put("Q", self.objects, self.player_table)
        self.put("3Q", self.player + 8, self.handle, self.indirect, 0)
        self.put("Q", self.indirect, self.reference_table)
        self.put("Q", self.player + 0x28, self.inventory)
        self.put("2Q", self.inventory, self.inventory_bridge, self.handle)
        self.put("Q", self.inventory_bridge, self.inventory_table)
        self.put("2Q", self.hotbar, self.stack_bridge, self.handle)
        self.put("2Q", self.empty, self.stack_bridge, self.handle)
        self.put("Q", self.stack_bridge, self.stack_table)
        self.put("B", self.empty + 0x57, 1)
        self.put("Q", self.stack_item + 0x28, self.item)
        self.put("Q", self.inventory_table + 0x28, 0xfd080)
        self.put("d", self.module + 0x8b68, 1000.0)
        for index, (slot, callback) in enumerate((
            (0x48d9b8, self.key), (0x48d9d0, self.cursor), (0x48da38, self.post), (0x48d8a8, self.qpc),
            (self.player_table + 0x318, self.yaw), (self.player_table + 0xb0, self.use_ticks),
            (self.inventory_table + 0x48, self.null_array), (self.inventory_table + 0x10, self.hotbar_stack),
            (self.stack_table + 0x60, self.nonempty), (self.reference_table + 0x20, self.jni_reference),
        )):
            address = self.exit + 0x200 + 16 * index
            self.put("Q", slot, address)
            self.stub(address, callback)
        self.stub(0x52d10, self.selected_stack)
        for index, (offset, slot, draw) in enumerate((
            (0x8180, 0, "U"), (0x98, 0x10, "M"), (0x3c10, 0x10, "P"), (0x7788, 0, "F"),
        )):
            table = self.vtable + 0xC00 + index * 0x20
            address = self.exit + 0x400 + index * 0x10
            self.put("Q", self.module + offset, table)
            self.put("Q", table + slot, address)
            if draw == "F":
                self.put("Q", table + 8, 0x49560)
            self.stub(address, lambda *_, offset=offset, draw=draw: self.draw(offset, draw))

    def invoke(self, entry):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.cpu.emu_start(entry, self.exit, count=25000)
        assert self.reg(UC_X86_REG_RSP) == self.stack + 8

    def key(self, *_):
        flag = {1: LEFT, 2: RIGHT, 0x10: SHIFT}[self.reg(UC_X86_REG_RCX)]
        self.set(UC_X86_REG_RAX, 0x8001 if self.step.flags & flag else 1)

    def cursor(self, *_):
        self.put("2i", self.reg(UC_X86_REG_RCX), *CURSOR)

    def post(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.handle
        assert self.reg(UC_X86_REG_R8) == 2
        assert self.reg(UC_X86_REG_R9) == ((CURSOR[1] & 0xffff) << 16) | (CURSOR[0] & 0xffff)
        self.calls.append({0x204: "R", 0x205: "r"}[self.reg(UC_X86_REG_RDX)])

    def qpc(self, *_):
        self.calls.append("T")
        self.put("Q", self.reg(UC_X86_REG_RCX), self.ticks)
        self.ticks += self.step.stride
        self.set(UC_X86_REG_RAX, 1)

    def jni_reference(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.indirect
        self.set(UC_X86_REG_RAX, self.handle)

    def yaw(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.objects and self.reg(UC_X86_REG_RDX) == self.handle
        self.yaw_reads += 1
        self.float_result(12.25)

    def use_ticks(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.objects and self.reg(UC_X86_REG_RDX) == self.handle
        self.set(UC_X86_REG_RAX, self.step.use_ticks & 0xffffffff)

    def null_array(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.inventory_bridge and self.reg(UC_X86_REG_RDX) == self.handle
        self.set(UC_X86_REG_RAX, 0)

    def hotbar_stack(self, *_):
        slot, = self.get("I", self.reg(UC_X86_REG_RSP) + 0x28)
        assert slot == self.hotbar_reads and slot < 9
        self.hotbar_reads += 1
        stack = self.hotbar
        if not self.step.flags & FULL and slot == 2:
            stack = self.empty if self.modern else 0
        self.put("2Q", self.reg(UC_X86_REG_RCX), stack, 0)

    def nonempty(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.stack_bridge and self.reg(UC_X86_REG_RDX) == self.handle
        self.set(UC_X86_REG_RAX, 0)

    def selected_stack(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.inventory
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.stack_item if self.step.item else 0, 0)

    def draw(self, offset, draw):
        assert self.reg(UC_X86_REG_RCX) == self.module + offset
        self.calls.append(draw)
        if draw == "F":
            if self.step.flags & REJECT:
                value = 0.75 if self.hold_draws == 0 else 0.625
            else:
                value = 0.2 if self.hold_draws % 2 == 0 else 0.8
            self.hold_draws += 1
        else:
            value = {"U": 0.6, "M": 0.75, "P": 0.25}[draw]
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", value))[0])

    def check_config_refresh(self):
        for enabled, key in ((0, 0), (1, 0x12454), (3, 0xffffffff)):
            self.put("B3xI", self.config + 0x2fc, enabled, key)
            self.invoke(0xbed10)
            assert self.get("IB", self.module + 0x80) == (key, enabled)

    def replay(self, step):
        self.calls = []
        if step == "reset":
            self.step = Step()
            self.put("2Q", self.module + 0x8b70, 0, 0)
            self.put("2I6B", self.module + 0x8bb0, 0, 0, 0, 0, 1, 0, 0, 0)
            return None
        if step == "stop":
            self.invoke(0xbed40)
        else:
            self.step = step
            self.ticks = step.ticks
            self.yaw_reads = self.hotbar_reads = self.hold_draws = 0
            self.put("Q", 0x4a4ec0, self.handle if step.flags & WINDOW else 0)
            for index, (offset, flag, pointer) in enumerate(((0x18, LOCAL, self.player), (0x10, WORLD, 1),
                                                              (0x28, SETTINGS, 1))):
                address = self.context + 0x100 + index * 8
                self.put("Q", self.context + offset, address)
                self.put("Q", address, pointer if step.flags & flag else 0)
            self.put("B2xB", self.context + 0x64, int(bool(step.flags & INTERACT)), int(bool(step.flags & INVENTORY)))
            self.put("5B3xif", self.config + 0x304, *(step.config >> bit & 1 for bit in range(5)),
                     step.startup_delay, step.rate)
            self.put("B", self.player + 0x20, int(bool(step.flags & INDIRECT)))
            self.put("i", self.player + 0xcc, step.use_ticks)
            self.put("I", self.player + 0x11c, 0x7f7fffff)
            self.put("2B", self.player + 0x192, int(bool(step.flags & BLOCK)), 0xff)
            self.put("B", self.hotbar + 0x57, 0xff)
            self.put("i", self.item + 0x24, self.item_ids[step.item])
            self.put("B", self.item + 0x55, 0xff)
            self.invoke(0xbdf30)
            valid = step.flags & LIVE == LIVE
            assert self.yaw_reads == valid
            if valid:
                assert self.get("f", self.player + 0x11c) == (12.25,)
            inventory_allowed = valid and step.flags & INVENTORY and (
                step.flags & INTERACT or step.config & SHIFT_INVENTORY and step.flags & SHIFT
            )
            assert self.hotbar_reads == ((9 if step.flags & FULL else 3) if inventory_allowed else 0)

        get = lambda fmt, offset: self.get(fmt, self.module + offset)
        return (*get("4BxB", 0x8bb8), *get("2Q", 0x8b70), *get("2I", 0x8bb0), "".join(self.calls) or "-")


class Module34SamplingSample(SamplingSample):
    banks = (0x98, 0x3c10)

    def construct(self, seeds):
        self.seeds = iter(seeds)
        self.set(UC_X86_REG_RSI, self.module)
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.cpu.emu_start(0x467bd, 0x47165, count=150000)
        assert next(self.seeds, None) is None
        for bank in self.banks:
            addr = self.module + bank
            assert self.get("2d", addr + 0x13d8) == (18.0, 22.0)
            assert self.get("2d", addr + 0x1db8) == (0.19999999999999998, 0.4)
            assert self.get("2d", addr + 0x2798) == (2.3, 2.7)
            assert self.get("2d", addr + 0x3178) == (0.19999999999999998, 0.4)
        assert self.get("2d", self.module + 0x8160) == (0.5, 0.2)
        assert self.get("2d", self.module + 0x8b58) == (0.0, 1.0)
        assert self.get("d", self.module + 0x8b68) == (10000000.0,)
        result = []
        for bank in self.banks:
            for offset in (0x10, 0xa10, 0x13f0, 0x1dd0, 0x27b0, 0x3198):
                result.extend(self.get("I", self.module + bank + offset))
        result.extend(self.get("I", self.module + 0x7798))
        result.extend(self.get("I", self.module + 0x8190))
        assert tuple(result) == (*seeds[4:10], *seeds[14:20], *seeds[-2:])
        return result

    def draw(self, stream, now):
        self.millis = now
        if stream == "U":
            return self.call(0x493c0, self.module + 0x8180)
        if stream == "F":
            return self.call(0x4a2b0, self.module + 0x7788)
        return self.call(0x49ba0, self.module + self.banks[stream == "P"])


def operations():
    normal = Step()
    held = replace(normal, flags=normal.flags | RIGHT)
    yield "reset"
    yield "stop"
    yield normal
    yield replace(held, ticks=145, startup_delay=50)
    yield replace(held, ticks=194, startup_delay=50)
    yield replace(held, ticks=195, startup_delay=50)
    yield replace(held, ticks=196, startup_delay=50, flags=held.flags | REJECT)
    yield replace(held, ticks=800)
    yield replace(held, ticks=900, config=PAUSE, flags=held.flags | LEFT)
    yield "stop"
    yield replace(normal, ticks=950)
    yield replace(held, ticks=960, startup_delay=150, stride=175)
    yield replace(held, ticks=1000, flags=held.flags & ~WINDOW)
    yield "stop"

    for settings in range(32):
        for item in range(10):
            yield "reset"
            yield replace(held, config=settings, item=item, flags=held.flags | BLOCK | INDIRECT,
                          use_ticks=(0, -1, 42)[item % 3])
            yield replace(held, config=settings, item=item, ticks=550)
            yield "stop"

    inventory = replace(held, flags=LIVE | INVENTORY | SHIFT | RIGHT | WINDOW, config=SHIFT_INVENTORY)
    yield "reset"
    yield replace(inventory, flags=inventory.flags | FULL)
    yield replace(inventory, flags=inventory.flags & ~SHIFT)
    yield inventory
    yield replace(inventory, ticks=300, flags=inventory.flags | LEFT, config=31)
    yield replace(inventory, ticks=450, flags=inventory.flags | FULL)
    yield replace(held, ticks=600, flags=held.flags & ~WORLD)
    yield "stop"

    rng = random.Random(34)
    now = 1200
    yield "reset"
    for index in range(560):
        now += rng.choice((0, 1, 3, 25, 100, 300))
        if index % 19 == 0:
            yield "stop"
        flags = rng.choice((LIVE | INTERACT, LIVE | INVENTORY, LIVE | INTERACT | INVENTORY, LOCAL | WORLD, 0))
        flags |= rng.randrange(256) << 5
        yield Step(now, rng.choice((0, 0, 0, 2, 125)), flags, rng.randrange(32),
                   rng.randrange(10), rng.choice((0, -1, 2)), rng.choice((-5, 0, 1, 50, 250)),
                   rng.choice((-5.0, 0.0, 1.0, 8.75, 13.5, 50.0)))


def compare_sampler(sample, native):
    commands, expected = [], []

    def draw(stream, now):
        commands.append(f"draw {stream} {now}")
        expected.append((stream, sample.draw(stream, now)))

    for case in range(2):
        rng = random.Random(case + 34)
        seeds = tuple(rng.getrandbits(32) for _ in range(22))
        commands.append("seed " + " ".join(map(str, sample.construct(seeds))))
        now = 1_700_000_000_000
        for step in range(325):
            for stream in "UFMP":
                draw(stream, now + step)
        for bank, stream in enumerate("MP"):
            for _ in range(3):
                deadline = sample.deadline(bank)
                draw(stream, deadline - 1)
                assert sample.deadline(bank) == deadline
                draw(stream, deadline)
                assert 25000 <= sample.deadline(bank) - deadline <= 40000
                draw(stream, deadline + 1)

    lines = run_native(native, commands)
    for (stream, reference), result in zip(expected, map(int, lines), strict=True):
        if stream == "F" and reference != result:
            # The image uses x87 logarithms and the host library may round differently.
            as_double = lambda value: struct.unpack("<d", struct.pack("<Q", value))[0]
            assert math.isclose(as_double(reference), as_double(result), rel_tol=0.0, abs_tol=4e-16)
        else:
            assert reference == result, (stream, reference, result)
    return len(expected)


def run_native(native, commands):
    return subprocess.run([str(native.resolve())], input="\n".join(commands) + "\n", text=True,
                          capture_output=True, check=True).stdout.splitlines()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    sequence = tuple(operations())
    commands = [step if isinstance(step, str) else "step " + " ".join(map(str, astuple(step))) for step in sequence]
    native = run_native(args.native, commands)
    for path in args.images:
        data = path.read_bytes()
        sample = ButtonSample(data)
        sample.check_config_refresh()
        index = 0
        for step in sequence:
            result = sample.replay(step)
            if result is not None:
                assert " ".join(map(str, result)) == native[index], (path, index, step, result, native[index])
                index += 1
        assert index == len(native)
        sampler_outputs = compare_sampler(Module34SamplingSample(data), args.native)
        print(f"{path}: {index} stage 5 and deactivation comparisons, {sampler_outputs} sampler outputs")


if __name__ == "__main__":
    main()
