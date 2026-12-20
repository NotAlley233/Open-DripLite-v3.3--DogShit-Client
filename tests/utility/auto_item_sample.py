"""Compare the #8 blocking-target axe branch in both captures with the C++ decision and state."""

import argparse
import sys
from dataclasses import dataclass
from pathlib import Path
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R12, UC_X86_REG_R15, UC_X86_REG_RAX, UC_X86_REG_RBP,
    UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


DEAD, LOCAL, BLOCKING, LISTED, TEAM_A, TEAM_B, CLASSIFIED = (1 << index for index in range(7))
ROSTER, TEAMA, TEAMB, CLASSIFY = (1 << index for index in range(4))
RUN, OFF, INTERACTION_LOST, RESET, EARLIER_BRANCH = range(5)
MISSING, AIR, OTHER, AXE = range(4)
NO_WRITE = -3


@dataclass(frozen=True)
class Player:
    x: float = 0.0
    y: float = 0.0
    z: float = 4.0
    flags: int = BLOCKING
    health: float = 20.0


@dataclass(frozen=True)
class Case:
    name: str
    expected: tuple
    players: tuple = (Player(),)
    inventory: tuple = (MISSING, AIR, OTHER, AXE, AXE)
    selected: int = 6
    filters: int = 0
    yaw: float = 0.0
    operation: int = RUN

    def items(self):
        return self.inventory + (MISSING,) * (9 - len(self.inventory))

    def native_line(self):
        values = [self.operation, self.selected, self.filters, self.yaw, len(self.players), *self.items()]
        for player in self.players:
            values.extend((player.x, player.y, player.z, player.flags, player.health))
        return " ".join(map(str, values))


class BlockingAxeSample(Sample):
    module = Sample.heap
    inventory = module + 0xB00
    local = inventory + 0x500
    entities = local + 0x300
    items = entities + 0x1000
    entity_bridge = items + 0x1000
    inventory_bridge = entity_bridge + 0x800
    stack_bridge = inventory_bridge + 0x800
    item_bridge = stack_bridge + 0x800
    axe_class = item_bridge + 0x800
    java = axe_class + 0x800
    entity_class = java + 0x200
    jni = java + 0x800
    player_list = jni + 0x1000

    def __init__(self, image):
        super().__init__(image)
        for bridge, slots in (
            (self.entity_bridge, {0xC0: self.identity, 0xD0: 0xF2F90, 0xE8: self.team_a, 0xF0: self.team_b,
                                  0x138: self.dead, 0x1E8: self.health}),
            (self.inventory_bridge, {0x18: self.empty_slot, 0x60: 0xFD830}),
            (self.stack_bridge, {0x10: self.stack_item, 0x60: 0xF1C70}),
            (self.item_bridge, {0x30: 0x2DAD30}),
            (self.axe_class, {0x20: lambda *_: self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RCX))}),
            (self.jni, {0x100: self.instance_of, 0x108: self.lookup_blocking,
                        0x130: self.blocking, 0x368: self.select_slot}),
        ):
            self.put("Q", bridge, bridge + 0x400)
            for offset, target in slots.items():
                if callable(target):
                    stub = bridge + offset
                    self.stub(stub, target)
                    target = stub
                self.put("Q", bridge + 0x400 + offset, target)
        self.put("Q", self.java + 0x18, self.jni)
        self.put("Q", self.entity_bridge + 8, self.java)
        self.put("Q", self.inventory_bridge + 8, self.java)
        self.put("Q", self.inventory_bridge + 0x30, 0x13)
        self.put("Q", self.item_bridge + 8, self.java)
        self.put("Q", self.item_bridge + 0x188, self.axe_class)

        self.put("2Q", self.inventory, self.inventory_bridge, self.inventory)
        for index, offset in enumerate((0x10, 0x18, 0x28)):
            address = self.context + 0x200 + index * 8
            self.put("Q", self.context + offset, address)
            self.put("Q", address, self.local)
        self.put("Q", self.context + 0x38, self.player_list)

        self.put("i", self.module + 0xA80, -1)
        self.stub(0x28940, lambda *_: self.flag(LISTED, self.get("Q", self.reg(UC_X86_REG_RCX))[0]))
        self.stub(0x3E500, lambda *_: self.set(UC_X86_REG_RAX, 1))
        self.stub(0x535B0, lambda *_: self.flag(CLASSIFIED, self.get("Q", self.reg(UC_X86_REG_RDX))[0]))
        self.stub(0x595E0, lambda *_: self.set(UC_X86_REG_RAX, 0xFFFFFFFD))
        self.cpu.hook_add(UC_HOOK_CODE, self.capture_decision, begin=0x5924D, end=0x5924D)
        self.check_blocking_binding()

    def check_blocking_binding(self):
        # Run the constructor's primary method lookup with its captured version and a synthetic JVM.
        version, = self.get("i", 0x49E208)
        assert version in (15, 54)
        stack = self.stack - 8
        self.put("Q", self.java + 0x100, self.java)
        self.put("2Q", self.java + 0x108, self.entity_class, 0)
        self.put("Q", self.entity_class, self.axe_class + 0x400)
        self.put("Q", stack + 0x138, self.java + 0x100)
        self.put("Q", stack + 0x1D8, self.entity_bridge)
        self.put("2Q", stack + 0x1E8, self.java + 0x108, self.java + 0x110)
        self.put("Q", 0x4A50D0, 0)
        key_low, = self.get("Q", 0x11305A)
        key_high, = self.get("Q", 0x113050)
        self.put("Q", stack + 0x228, key_low + 0x2A26E8)
        self.put("i", stack + 0x230, version - 37)
        self.set(UC_X86_REG_R12, self.java + 0x108)
        self.set(UC_X86_REG_RBP, key_low)
        self.set(UC_X86_REG_RDI, key_high)
        self.set(UC_X86_REG_RSP, stack)
        self.put("Q", self.entity_bridge + 0x268, 0)
        self.cpu.emu_start(0x112CC4, 0x113079, count=2000)
        assert self.reg(UC_X86_REG_RIP) == 0x113079
        assert self.get("Q", self.entity_bridge + 0x268) == (0x12,)

    def lookup_blocking(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.entity_class
        assert self.cpu.mem_read(self.reg(UC_X86_REG_R8), 14) == b"func_70632_aY\x00"
        assert self.cpu.mem_read(self.reg(UC_X86_REG_R9), 4) == b"()Z\x00"
        self.set(UC_X86_REG_RAX, 0x12)

    def capture_decision(self, *_):
        value = self.reg(UC_X86_REG_RAX) & 0xFFFFFFFF
        self.decision = value if value < 0x80000000 else value - 0x100000000

    def flag(self, flag, entity=None):
        player = self.players[self.reg(UC_X86_REG_RDX) if entity is None else entity]
        self.set(UC_X86_REG_RAX, bool(player.flags & flag))

    def identity(self, *_):
        self.flag(LOCAL)

    def team_a(self, *_):
        self.flag(TEAM_A)

    def team_b(self, *_):
        self.flag(TEAM_B)

    def dead(self, *_):
        self.flag(DEAD)

    def health(self, *_):
        self.float_result(self.players[self.reg(UC_X86_REG_RDX)].health)

    def blocking(self, *_):
        assert self.reg(UC_X86_REG_R8) == 0x12
        self.flag(BLOCKING)

    def empty_slot(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0)

    def stack_item(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.reg(UC_X86_REG_R8) + 0x80, 0)

    def instance_of(self, *_):
        assert self.reg(UC_X86_REG_R8) == self.axe_class
        self.set(UC_X86_REG_RAX, self.item_kinds[self.reg(UC_X86_REG_RDX)] == AXE)

    def select_slot(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.inventory
        assert self.reg(UC_X86_REG_R8) == 0x13
        self.host_writes.append(self.reg(UC_X86_REG_R9))

    def run(self, case):
        self.players, self.item_kinds, self.host_writes = {}, {}, []
        self.decision = NO_WRITE
        for index, player in enumerate((Player(z=0), *case.players)):
            address = self.local if index == 0 else self.entities + 0x200 * (index - 1)
            self.put("2Q", address, self.entity_bridge, address)
            self.put("3d", address + 0x140, player.x, player.y, player.z)
            self.put("I", address + 0xFC, 0x7F7FFFFF)
            for offset in (0x18D, 0x194, 0x19F):
                self.put("B", address + offset, 0xFF)
            self.players[address] = player
            if index != 0:
                self.put("2Q", self.player_list + 0x10 * index, address, 0)
        self.put("2Q", self.player_list, self.player_list + 0x10, self.player_list + 0x10 * (len(case.players) + 1))
        self.put("f", self.local + 0x11C, case.yaw)
        self.put("B", self.context + 0x64, case.operation != INTERACTION_LOST)
        for index, kind in enumerate(case.items()):
            address = self.items + 0x100 * index
            item = address + 0x80
            self.put("2Q", self.inventory + 0x38 + 0x10 * index, 0 if kind == MISSING else address, 0)
            self.put("2Q", address, self.stack_bridge, address)
            self.put("2Q", address + 0x28, item, 0)
            self.put("B", address + 0x57, 0xFF)
            self.put("2Q", item, self.item_bridge, item)
            self.put("I", item + 0x24, 0 if kind == AIR else kind)
            self.put("B", item + 0x4A, 0xFF)
            self.item_kinds[item] = kind
        for offset, value in ((0x6A5, case.filters & ROSTER), (0x6A8, case.filters & TEAMA),
                              (0x6A9, case.filters & TEAMB), (0x6B9, case.filters & (TEAMA | TEAMB)),
                              (0x618, case.filters & CLASSIFY), (0x625, case.filters & CLASSIFY),
                              (0x413, case.operation != OFF), (0x415, case.operation == EARLIER_BRANCH)):
            self.put("B", self.config + offset, bool(value))
        self.put("i", self.inventory + 0x478, case.selected)
        self.put("Q", self.stack, self.exit)
        stack = self.stack - 0x88
        self.put("2Q", stack + 0x40, self.inventory, 0)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_RDI, self.context)
        self.set(UC_X86_REG_RSI, self.module)
        self.set(UC_X86_REG_R15, self.config)
        self.set(UC_X86_REG_RBP, case.selected & 0xFFFFFFFF)
        entry, end = {
            RESET: (0x5CA30, self.exit), INTERACTION_LOST: (0x58C10, self.exit),
            EARLIER_BRANCH: (0x591E3, 0x5933E),
        }.get(case.operation, (0x59239, 0x5933E))
        self.set(UC_X86_REG_RSP, self.stack if end == self.exit else stack)
        self.cpu.emu_start(entry, end, count=30000)
        assert self.reg(UC_X86_REG_RIP) == end
        slot, = self.get("i", self.inventory + 0x478)
        assert self.host_writes == ([max(0, min(8, slot))] if self.host_writes else [])
        active, = self.get("B", self.module + 0xAD0)
        return self.decision, slot if self.host_writes else NO_WRITE, active


def cases():
    yield Case("missing target", (-2, NO_WRITE, 0), players=())
    yield Case("first usable axe", (3, 3, 1))
    yield Case("winner preserved by earlier branch", (NO_WRITE, NO_WRITE, 1), operation=EARLIER_BRANCH)
    yield Case("repeat with another slot", (8, 8, 1), inventory=(OTHER,) * 8 + (AXE,), selected=3)
    yield Case("no axe retains saved slot", (-1, NO_WRITE, 0), inventory=(MISSING, AIR, OTHER), selected=8)
    yield Case("target lost restores first held slot", (-2, 6, 0), players=(), selected=8)
    yield Case("restore clears saved slot", (-2, NO_WRITE, 0), players=())
    yield Case("start with out of range selected slot", (3, 3, 1), selected=12)
    yield Case("interaction lost retains saved slot", (NO_WRITE, NO_WRITE, 0), operation=INTERACTION_LOST)
    yield Case("restored cache differs from host clamp", (-2, 12, 0), players=(Player(flags=0),))
    yield Case("start again", (3, 3, 1))
    yield Case("switch off clears flag", (NO_WRITE, NO_WRITE, 0), operation=OFF)
    yield Case("reset clears saved slot", (NO_WRITE, NO_WRITE, 0), operation=RESET)
    yield Case("saved slot reset witnessed", (-2, NO_WRITE, 0), players=())
    for player, name in ((Player(flags=LOCAL | BLOCKING), "local"), (Player(flags=DEAD | BLOCKING), "dead"),
                         (Player(health=0), "zero health"), (Player(health=-1), "negative health"),
                         (Player(y=5), "distance includes Y")):
        yield Case(name, (-2, NO_WRITE, 0), players=(player,))
    yield Case("distance and yaw equality", (3, 3, 1), players=(Player(z=6),), yaw=30)
    yield Case("distance strictly beyond", (-2, 6, 0), players=(Player(z=6.000001),))
    yield Case("yaw strictly beyond", (-2, NO_WRITE, 0), yaw=30.00001)
    yield Case("negative yaw ranks before centered", (-2, NO_WRITE, 0), players=(Player(), Player(z=-5, flags=0)))
    yield Case("equal signed yaw preserves first", (-2, NO_WRITE, 0), players=(Player(z=5, flags=0), Player()))
    yield Case("angle wrap", (3, 3, 1), yaw=390)
    yield Case("clean state between configuration cases", (NO_WRITE, NO_WRITE, 0), operation=RESET)
    for flag, option in ((LISTED, ROSTER), (TEAM_A, TEAMA), (TEAM_B, TEAMB), (CLASSIFIED, CLASSIFY)):
        yield Case("no second candidate after filter", (-2, NO_WRITE, 0),
                   players=(Player(flags=BLOCKING | flag), Player(1, 0, 3)), filters=option)
    yield Case("NaN health falls back to full", (3, 3, 1), players=(Player(health=float("nan")),))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", type=Path, required=True)
    args = parser.parse_args()
    trace = tuple(cases())
    result = subprocess.run([str(args.native.resolve())], capture_output=True, text=True, check=True,
                            input="\n".join(case.native_line() for case in trace) + "\n")
    native = [tuple(map(int, line.split())) for line in result.stdout.splitlines()]
    for image in args.images:
        sample = BlockingAxeSample(image.read_bytes())
        for case, actual in zip(trace, native, strict=True):
            expected = sample.run(case)
            assert expected == case.expected, (image, case.name, expected, case.expected)
            assert actual == expected, (image, case.name, actual, expected)
        print(f"{image}: {len(trace)} decisions, slot writes and flags match")


if __name__ == "__main__":
    main()
