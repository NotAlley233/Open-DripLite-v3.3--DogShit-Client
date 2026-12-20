"""Replay the #8 weapon and mining tool selectors against both memory images."""

import argparse
import sys
from dataclasses import dataclass, replace
from pathlib import Path
import random
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R15, UC_X86_REG_RAX,
                              UC_X86_REG_RBX, UC_X86_REG_RBP, UC_X86_REG_RCX, UC_X86_REG_RDI,
                              UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.utility.block_in_inventory_sample import InventorySample


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


@dataclass(frozen=True)
class Slot:
    weapon: bool = False
    damage: float = 0.0
    sharpness: int = 0
    tool: bool = False
    speed: float = 1.0
    efficiency: int = 0


@dataclass(frozen=True)
class Case:
    bucket: int = 0
    axe: bool = True
    axe_result: int = -1
    selected: int = 6
    weapons: bool = True
    tools: bool = True
    require_crouch: bool = False
    delay: int = 3
    crouching: bool = False
    mining: bool = True
    hit: int = 1
    state_available: bool = True
    bar: tuple = (Slot(),) * 9

    def line(self):
        values = (self.bucket, int(self.axe), self.axe_result, self.selected, int(self.weapons), int(self.tools),
                  int(self.require_crouch), self.delay, int(self.crouching), int(self.mining), self.hit,
                  int(self.state_available))
        bar = tuple(value for item in self.bar for value in (int(item.weapon), bits(item.damage), item.sharpness,
                    int(item.tool), bits(item.speed), item.efficiency))
        return "frame " + " ".join(map(str, values + bar))


class SelectionSample(InventorySample):
    client = InventorySample.base + 0x11000
    crosshair = client + 0x400
    state = crosshair + 0x100
    world_table = state + 0x100
    stack_table = world_table + 0x100
    item_table = stack_table + 0x100

    def __init__(self, image, version):
        super().__init__(image, version)
        self.put("Q", self.context + 8, self.context + 0x110)
        self.put("Q", self.context + 0x110, self.client)
        self.put("2Q", self.world, self.world_table + 0x800, self.world)
        self.put("Q", self.world_table + 0x800, self.world_table)
        self.put("Q", self.stack_table + 0x800, self.stack_table)
        self.put("Q", self.item_table + 0x800, self.item_table)
        self.put("Q", self.state + 8, self.state)
        self.install(self.world_table, 0x80, self.get_block_state)
        self.install(self.world_table, 0x88, self.get_block_state)
        self.install(self.stack_table, 0x18, self.enchantment)
        self.install(self.stack_table, 0x68, self.destroy_speed)
        self.install(self.item_table, 0xB0, self.weapon_damage)
        self.stub(0x595E0, lambda *_: self.bucket_result(1))
        self.stub(0x5A200, lambda *_: self.bucket_result(2))
        self.stub(0x5AB50, lambda *_: self.set(UC_X86_REG_RAX, self.case.axe_result & 0xFFFFFFFF))
        for address, path in ((0x592AE, 1), (0x59310, 2)):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, path=path: self.note_result(path), begin=address, end=address)
        self.call(0x5CA30, self.module)

    def bucket_result(self, bucket):
        self.set(UC_X86_REG_RAX, (-3 if self.case.bucket == bucket else -1) & 0xFFFFFFFF)

    def note_result(self, path):
        result = self.reg(UC_X86_REG_RAX) & 0xFFFFFFFF
        result = result if result < 2**31 else result - 2**32
        if path == 2 or result != -1:
            self.decision = path, result

    def get_block_state(self, *_):
        self.world_reads += 1
        assert self.reg(UC_X86_REG_R8) == self.world and self.reg(UC_X86_REG_R9) == 3
        rsp = self.reg(UC_X86_REG_RSP)
        assert self.get("i", rsp + 0x28) == (63,) and self.get("i", rsp + 0x30) == (-6,)
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.state if self.case.state_available else 0, 0)

    def weapon_damage(self, *_):
        self.float_result(self.items[self.reg(UC_X86_REG_RDX)].damage)

    def destroy_speed(self, *_):
        assert self.reg(UC_X86_REG_R8) == self.state
        self.float_result(self.items[self.reg(UC_X86_REG_RDX)].speed)

    def enchantment(self, *_):
        slot = self.items[self.reg(UC_X86_REG_RDX)]
        enchantment = self.reg(UC_X86_REG_R8)
        assert enchantment in (0x10, 0x20)
        level = slot.sharpness if enchantment == 0x10 else slot.efficiency
        self.set(UC_X86_REG_RAX, level & 0xFFFFFFFF)

    def selection_frame(self, case):
        self.case = case
        self.frame(1, case.selected, 0, 0, 0, 0, 0, *(0,) * 9)
        self.items = {}
        for index, slot in enumerate(case.bar):
            if not slot.weapon and not slot.tool:
                continue
            stack = self.stack_at(index + 2, 0)
            item, = self.get("Q", stack + 0x28)
            self.put("2Q", stack, self.stack_table + 0x800, stack)
            self.put("2Q", item, self.item_table + 0x800, item)
            self.put("B", stack + 0x57, int(not slot.tool))
            self.put("B", item + 0x4D, slot.weapon)
            self.put("I", item + 0x40, 0x7F7FFFFF)
            self.items[stack] = self.items[item] = slot
            self.hotbar[index] = stack
        self.put("B", self.player + 0x18B, case.crouching)
        self.put("B", self.client + 0x115, case.mining)
        self.put("4i", self.crosshair + 0x38, 3, 63, -6, case.hit)
        self.put("i", self.inventory + 0x478, case.selected)
        self.put("i", self.config + 0x40C, case.delay)
        self.put("6B", self.config + 0x410, case.require_crouch, case.tools, case.weapons, case.axe,
                 int(case.bucket == 2), int(case.bucket == 1))
        stack = self.stack - 8
        self.put("2Q", stack + 0x30, self.crosshair if case.hit >= 0 else 0, 0)
        self.put("2Q", stack + 0x40, self.inventory, 0)
        for register, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_RDI, self.context),
                                (UC_X86_REG_RDX, self.context), (UC_X86_REG_RSI, self.module),
                                (UC_X86_REG_R15, self.config), (UC_X86_REG_RBP, case.selected),
                                (UC_X86_REG_RBX, 0)):
            self.set(register, value)
        self.cpu.emu_start(0x591E3, 0x5933E, count=30000)
        assert self.reg(UC_X86_REG_RIP) == 0x5933E
        assert self.get("2i", self.module + 0xA88) == (-1, -1)

    def step(self, operation, *values):
        self.writes = []
        self.decision = (0, -1)
        self.world_reads = 0
        if operation == "key":
            key, pressed = values
            self.set(UC_X86_REG_R9, pressed)
            self.call(0x5B700, self.module, key)
        elif operation == "clear":
            self.set(UC_X86_REG_RSI, self.module)
            self.cpu.emu_start(0x58CD7, 0x58EA4, count=10)
            assert self.reg(UC_X86_REG_RIP) == 0x58EA4
        elif operation == "reset":
            self.call(0x5CA30, self.module)
        else:
            self.selection_frame(*values)
        attack, = self.get("B", self.module + 0xAC0)
        counter, = self.get("i", self.module + 0xA94)
        active, = self.get("B", self.module + 0xAD0)
        return (*self.decision, attack, counter, active, self.world_reads, len(self.writes), *self.writes)


def events():
    bar = (Slot(True, 6, 2, True, 2, 1), Slot(True, 7.25, 0, True, 1, 15),
           Slot(True, 3, 3, True, 4, 0), Slot(True, float("nan"), 7, True, float("nan"), 8),
           Slot(False, 20, 127, True, 1.0000001192092896, -1), Slot(True, -1, 0, True, 2.5, 2),
           Slot(True, -1, 1, True, 16, 65536), Slot(False, 0, 0, True, 1, 30000), Slot())
    base = Case(bar=bar)
    for operation in ("reset", "clear"):
        yield (operation,)
        yield ("frame", base)
        yield ("key", 1, 1)
        yield ("frame", replace(base, hit=2, bucket=1))
        yield ("frame", replace(base, hit=2, bucket=2))
        yield ("frame", replace(base, hit=2, axe_result=3))
        yield ("frame", replace(base, hit=2, axe_result=-2, selected=3))
        yield ("frame", base)
        yield ("frame", base)
        yield ("key", 1, 1)
        yield ("key", 2, 0)
        yield ("frame", replace(base, hit=2))
        yield ("key", 1, 1)
        yield ("key", 1, 0)
        yield ("frame", replace(base, hit=2))
        yield ("frame", replace(base, weapons=False, tools=False))
        yield ("frame", replace(base, require_crouch=True))
        yield ("frame", replace(base, require_crouch=True, crouching=True))
        yield ("frame", replace(base, mining=False, hit=1))
        yield ("frame", replace(base, mining=False, hit=0))
        yield ("frame", replace(base, mining=False, hit=-1))
        yield ("frame", replace(base, delay=0, hit=-1))
        yield ("frame", replace(base, delay=-2, state_available=False))
        yield ("frame", replace(base, delay=1, state_available=True))

    yield ("frame", replace(base, axe_result=4))
    yield ("key", 1, 1)
    yield ("frame", replace(base, axe=False, hit=2, selected=4))
    yield ("frame", replace(base, axe_result=-2, delay=0, bar=bar[:4] + (Slot(),) * 5))
    yield ("key", 1, 1)
    yield ("frame", replace(base, tools=False, hit=2, bar=(Slot(True, 0, 1), Slot(True, -1.25, 2)) + (Slot(),) * 7))

    # Ordered comparisons, level arithmetic and strict score ties across all nine slots.
    rng = random.Random(0x5AF20)
    for index in range(150):
        bar = tuple(Slot(rng.randrange(2), rng.choice((-4, -0.0, 0, 1, 3.5, 7, float("nan"), float("inf"))),
                         rng.choice((-2, 0, 1, 2, 3, 2**31 - 1)), rng.randrange(2),
                         rng.choice((-1, 0, 1, 1.0000001192092896, 2, 4, float("nan"), float("inf"))),
                         rng.choice((-2, 0, 1, 2, 46341, 65536, 2**31 - 1))) for _ in range(9))
        yield ("key", 1, int(index % 2 == 0))
        yield ("frame", replace(base, hit=2 if index % 2 == 0 else 1, delay=0, bar=bar))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    arguments = parser.parse_args()
    steps = tuple(events())
    commands = [step[1].line() if step[0] == "frame" else " ".join(map(str, step)) for step in steps]
    result = subprocess.run([str(arguments.native.resolve())], input="\n".join(commands) + "\n",
                            text=True, capture_output=True, check=True)
    native = [tuple(map(int, line.split())) for line in result.stdout.splitlines()]
    assert len(native) == len(steps)
    for path in arguments.images:
        image = path.read_bytes()
        version, = struct.unpack_from("<i", image, 0x49E208)
        assert version in (15, 54)
        sample = SelectionSample(image, version)
        for index, (step, expected) in enumerate(zip(steps, native)):
            observed = sample.step(*step)
            assert observed == expected, (path.parent, index, step, observed, expected)
        print(f"{path.parent.name}: {len(steps)} weapon and tool checkpoints")


if __name__ == "__main__":
    main()
