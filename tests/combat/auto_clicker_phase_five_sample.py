"""Replay module #7 button transitions, timing, and shutdown in both images."""

import argparse
import sys
from dataclasses import astuple, dataclass, replace
from pathlib import Path
import random
import struct
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.combat.auto_clicker_cadence_sample import CadenceSample


LIVE, INTERACT, CONTAINER, LEFT, RIGHT, SHIFT, SIDE_SHIFT, PHASE_ONE = (7, 8, 16, 32, 64, 128, 256, 512)
SHORT, WEAPON, MINE, SHIFT_CLICK, FAST, WAIT, REQUIRE_RIGHT, EXTEND = (1 << bit for bit in range(8))


@dataclass(frozen=True)
class Step:
    now: int = 125
    flags: int = LIVE | INTERACT | LEFT
    config: int = 0
    mode: int = 0
    right_mode: int = 0
    item: int = 3
    remaining_use: int = 0
    mining: int = 0
    block_hit: int = 0
    slot: int = -1
    window: int = 1
    right_filter: int = -1
    target_id: int = 27
    target_hurt: int = 0
    distance: float = 4.5
    reach: float = 5.0
    local_hurt: int = 0
    velocity: float = 0.0


class ButtonSample(CadenceSample):
    local = CadenceSample.module + 0x10400
    nearest = local + 0x400
    hit = nearest + 0x400
    container = hit + 0x400
    menu = container + 0x400
    menu_table = CadenceSample.vtable + 0x300
    stage = CadenceSample.context + 0x180

    def __init__(self, data):
        super().__init__(data)
        for index, (slot, callback) in enumerate((
            (0x48d9b8, self.key), (0x48d9d0, self.cursor), (0x48da38, self.post_message),
            (0x48d9f8, self.rectangle), (0x48d9c0, self.rectangle),
            (self.menu_table + 0x18, self.menu_stack), (self.menu_table + 0x28, self.menu_position),
        )):
            address = self.exit + 0x300 + 0x10 * index
            self.put("Q", slot, address)
            self.stub(address, callback)
        for address, callback in (
            (0xe8d90, self.select), (0x52d10, self.selected_stack),
            (0x583b0, lambda *_: self.set(UC_X86_REG_RAX, self.step.item == 3)),
            (0x52e30, lambda *_: self.set(UC_X86_REG_RAX, self.step.item >= 2)),
            (0x584d0, lambda *_: self.set(UC_X86_REG_RAX, self.step.remaining_use & 0xffffffff)),
            (0x58520, lambda *_: self.set(UC_X86_REG_RAX, self.step.item == 3)),
            (0x42cc50, lambda *_: None),  # Both synthetic dimensions are integers.
        ):
            self.stub(address, callback)
        for index, slot in enumerate((0x18, 0x10, 0x28), 1):
            self.put("Q", self.context + slot, self.context + 0x100 + 8 * index)
        self.put("Q", self.local + 0x28, self.objects)
        self.put("3d", self.local + 0x140, 0, 0, 0)
        self.put("Q", self.window + 0x90, self.container)
        self.put("Q", self.window + 0xc0, self.hit)
        self.put("2i", self.window + 0xd4, 600, 800)
        self.put("2d", self.window + 0xe0, 600, 800)
        self.put("Q", self.container + 0x28, self.menu)
        self.put("2Q", self.menu, self.objects, self.menu)
        self.put("Q", self.objects, self.menu_table)
        self.put("i", self.menu + 0x24, 4)

    def clock(self, *_):
        assert self.reg(UC_X86_REG_RCX) in (self.module + 0xee90, self.module + 0xeea8)
        self.calls.append("T")
        self.set_double(self.step.now / 1000)

    def draw(self, call, offset):
        assert self.reg(UC_X86_REG_RCX) == self.module + offset
        self.calls.append(call)
        if call == "F":
            self.high_fraction = not self.high_fraction
            self.set_double(0.2 if self.high_fraction else 0.8)
        else:
            self.set_double(0.6 if call == "U" else 0.4)

    def key(self, *_):
        vk = self.reg(UC_X86_REG_RCX)
        flag = {1: LEFT, 2: RIGHT, 0x10: SHIFT, 0xa0: SIDE_SHIFT, 0xa1: SIDE_SHIFT}[vk]
        self.set(UC_X86_REG_RAX, 0x8001 if self.step.flags & flag else 1)

    def cursor_position(self):
        return (20 * self.step.slot + 5, 5) if self.step.slot >= 0 else (-1400, 700)

    def cursor(self, *_):
        self.put("2i", self.reg(UC_X86_REG_RCX), *self.cursor_position())

    def rectangle(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 0x1234
        self.put("4i", self.reg(UC_X86_REG_RDX), 0, 0, 800, 600)

    def post_message(self, *_):
        messages = {0x201: (1, "L"), 0x202: (1, "l"), 0x204: (2, "R"), 0x205: (2, "r")}
        wparam, event = messages[self.reg(UC_X86_REG_RDX)]
        assert self.reg(UC_X86_REG_RCX) == 0x1234 and self.reg(UC_X86_REG_R8) == wparam
        x, y = self.cursor_position()
        assert self.reg(UC_X86_REG_R9) == ((y & 0xffff) << 16) | (x & 0xffff)
        self.calls.append(event)

    def menu_stack(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.nearest, 0)

    def menu_position(self, *_):
        self.set(UC_X86_REG_RAX, 20 * self.reg(UC_X86_REG_R8))

    def select(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.context
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == 0x42340000
        assert self.reg(UC_X86_REG_XMM3) & 0xffffffff == 0x41000000
        assert self.get("i", self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)[0]) == (2,)
        selected = self.step.target_id != -1 and self.step.flags & LIVE == LIVE
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.nearest if selected else 0, 0)

    def selected_stack(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.objects if self.step.item else 0, 0)

    def invoke(self, entry):
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module),
                                (UC_X86_REG_RDX, self.context), (UC_X86_REG_R8, self.stage)):
            self.set(register, value)
        self.cpu.emu_start(entry, self.exit, count=18000)
        assert self.reg(UC_X86_REG_RIP) == self.exit and self.reg(UC_X86_REG_RSP) == self.stack + 8

    def replay(self, operation):
        self.calls = []
        if operation == "reset":
            self.high_fraction = False
            for offset, size in ((0x98, 24), (0xee90, 48), (0x102f8, 48)):
                self.put(f"{size}s", self.module + offset, bytes(size))
            self.put("3i", self.module + 0xeec0, -1, -1, -1)
            self.put("2fi", self.module + 0x10304, 0.05, 0.03, -1)
            self.put("i", self.module + 0x1031c, -1)
            return None
        if operation == "stop":
            self.invoke(0x58a50)
        else:
            self.step = operation
            cfg = operation.config
            self.put("i6B", self.config + 0x48, operation.mode, *(bool(cfg & (1 << bit)) for bit in range(6)))
            self.put("iB3x2f", self.config + 0x54, operation.right_mode, bool(cfg & REQUIRE_RIGHT), 12.5, 8.75)
            self.put("B", self.config + 0x2c8, bool(cfg & EXTEND))
            self.put("f", self.config + 0x2dc, operation.reach)
            self.put("Q", 0x4a4ec0, 0x1234 if operation.window else 0)
            self.put("i", 0x49e238, operation.right_filter)
            self.put("B3xB", self.context + 0x64, bool(operation.flags & INTERACT), bool(operation.flags & CONTAINER))
            self.put("3Q", self.context + 0x108, *(value if operation.flags & (1 << bit) else 0
                                                  for bit, value in enumerate((self.local, self.objects, self.objects))))
            self.put("B", self.window + 0x115, operation.mining)
            self.put("i", self.hit + 0x44, operation.block_hit)
            self.put("2i", self.nearest + 0xdc, operation.target_hurt, operation.target_id)
            self.put("3d", self.nearest + 0x140, operation.distance, 0, 0)
            self.put("i", self.local + 0xc8, 100)
            self.put("i", self.local + 0xd0, 115)
            self.put("i", self.local + 0xdc, operation.local_hurt)
            self.put("f", self.local + 0x138, operation.velocity)
            if operation.flags & PHASE_ONE:
                self.put("i", self.stage, 1)
                self.invoke(0x55c20)
            self.put("i", self.stage, 5)
            self.invoke(0x55c20)

        get = lambda fmt, offset: self.get(fmt, self.module + offset)
        left_rate, right_rate, left_hold, right_hold = get("4I", 0xa0)
        delay_l, start_l = get("2Q", 0xee98)
        delay_r, start_r = get("2Q", 0xeeb0)
        return (*get("6B", 0x98), *get("4B", 0x10310), *get("2B", 0x10300), *get("i", 0x1030c),
                *get("3i", 0xeec0), delay_l, start_l, left_rate, left_hold, delay_r, start_r, right_rate, right_hold,
                *get("i", 0x102fc), *get("B", 0x10302), *get("B", 0x10314), *get("2i2B2xi", 0x10318),
                "".join(self.calls) or "-")


def operations():
    normal = Step()
    container = replace(normal, flags=LIVE | CONTAINER | LEFT | SHIFT | SIDE_SHIFT, config=SHIFT_CLICK)
    targeted = replace(normal, right_mode=2, target_hurt=8)
    mining = replace(normal, block_hit=1, config=MINE)
    synced = replace(normal, right_mode=1, flags=normal.flags | RIGHT)
    fall = replace(normal, flags=normal.flags | PHASE_ONE, config=WAIT)
    yield "reset"
    yield normal
    yield replace(normal, now=250)
    yield replace(normal, now=250, target_hurt=7)
    yield replace(normal, now=375, distance=5.0, config=EXTEND)
    yield replace(normal, now=500, target_id=-1, window=0)
    yield "stop"
    yield replace(normal, now=625, flags=LIVE | INTERACT)
    yield "reset"
    yield container
    yield replace(container, now=250, slot=0)
    yield replace(container, now=375, slot=0)
    yield replace(container, now=500, slot=1)
    yield replace(container, now=625, slot=1, flags=container.flags & ~SIDE_SHIFT, config=SHIFT_CLICK | FAST)
    yield replace(container, now=750, slot=1)
    yield replace(container, now=875, flags=container.flags & ~SHIFT)
    yield "stop"
    yield "reset"
    yield targeted
    yield replace(targeted, now=250)
    yield replace(targeted, now=250)
    yield replace(targeted, now=375, target_hurt=4)
    yield replace(targeted, now=500, target_hurt=9, right_filter=4)
    yield replace(targeted, now=625, target_id=-1)
    yield replace(synced, now=750)
    yield replace(synced, now=875, flags=LIVE | INTERACT | RIGHT, right_filter=4)
    yield "stop"
    yield "reset"
    yield mining
    yield replace(mining, now=250)
    yield replace(mining, now=375)
    yield replace(mining, now=500, mining=1)
    yield replace(mining, now=625, block_hit=0, right_mode=1)
    yield replace(fall, now=750)
    yield replace(fall, now=875, local_hurt=9, velocity=0.2)
    yield replace(fall, now=1000, local_hurt=8, velocity=-0.1)
    yield replace(fall, now=1125, flags=PHASE_ONE)
    yield "stop"

    rng = random.Random(435)
    now = 125
    yield "reset"
    for index in range(512):
        now += rng.choice((0, 125, 250))
        flags = rng.choice((LIVE | INTERACT, LIVE | CONTAINER, 0)) | rng.randrange(32, 1024) & ~31
        if index % 16 == 0:
            yield "stop"
        yield Step(now, flags, rng.randrange(256), rng.randrange(3), rng.randrange(3), rng.randrange(4),
                   rng.choice((0, 3600)), rng.randrange(2), rng.randrange(2), -1, 1,
                   rng.choice((-1, 4)), rng.choice((-1, 27, 28)), rng.randrange(11),
                   rng.choice((4.0, 4.5, 4.75, 8.0)), 4.0, rng.randrange(11), rng.choice((-0.1, 0.0, 0.1)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    sequence = tuple(operations())
    commands = [step if isinstance(step, str) else "step " + " ".join(map(str, astuple(step))) for step in sequence]
    result = subprocess.run([str(args.native.resolve())], input="\n".join(commands) + "\n",
                            text=True, capture_output=True, check=True)
    native = result.stdout.splitlines()
    for image in args.images:
        sample = ButtonSample(image.read_bytes())
        index = 0
        for operation in sequence:
            result = sample.replay(operation)
            if result is not None:
                assert " ".join(map(str, result)) == native[index], (image, index, operation, result, native[index])
                index += 1
        assert index == len(native)
        print(f"{image}: {index} phase 5 and shutdown comparisons")


if __name__ == "__main__":
    main()
