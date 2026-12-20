"""Compare module #39 inventory selection and slot restoration with both captures."""

import argparse
import sys
import itertools
from pathlib import Path
import struct
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R14, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


ABSENT_SLOT = -999


class InventorySample(Sample):
    module = Sample.heap
    player = module + 0x1000
    inventory = player + 0x400
    world = inventory + 0x800
    stacks = world + 0x400
    item_bridges = stacks + 0x1000
    player_bridge = item_bridges + 0x200
    restore_draw_bridge = player_bridge + 0x200
    item = Sample.objects

    def __init__(self, image, version):
        super().__init__(image)
        self.version = version
        self.put("Q", 0x465210, 0x49E208)
        self.put("i", 0x49E208, version)
        self.put("4i", self.module + 0xB88, -1, 0, -1, -1)
        self.put("Q", self.module + 0x168, self.restore_draw_bridge)
        self.put("Q", self.context + 0x18, self.context + 0x100)
        self.put("Q", self.context + 0x10, self.context + 0x108)
        self.put("2Q", self.context + 0x100, self.player, self.world)
        self.put("Q", self.world + 8, self.world)
        self.put("Q", self.player, self.player_bridge + 0x170)
        self.put("Q", self.player_bridge + 0x170, self.player_bridge)
        self.put("3d", self.player + 0x140, -1.2, 20.75, 7.25)
        self.put("Q", self.inventory, self.item_bridges + 0x170)
        self.put("Q", self.item_bridges + 0x170, self.item_bridges)
        self.put("Q", self.inventory + 8, self.inventory)
        self.install(self.player_bridge, 0x60, self.get_inventory)
        self.install(self.player_bridge, 0x68, self.get_offhand)
        self.install(self.item_bridges, 0x18, self.get_hotbar_item)
        self.install(self.item_bridges, 0x28, self.block_solid)
        self.install(self.item_bridges, 0x58, self.selected_value_or_splash)
        self.install(self.item_bridges, 0x60, self.set_selected)
        self.install(self.item_bridges, 0x80, self.is_block_item)
        self.install(self.item_bridges, 0xC0, self.get_block)
        self.install(self.restore_draw_bridge, 0x10, self.rng)
        for function in (0x6E770, 0x73BE0, 0x75D90, 0x75E40, 0x4226E0):
            self.stub(function, lambda *_: None)

    def install(self, table, offset, callback):
        address = table + 0x400 + offset
        self.put("Q", table + offset, address)
        self.stub(address, callback)

    def call(self, address, rcx=0, rdx=0):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, rcx)
        self.set(UC_X86_REG_RDX, rdx)
        self.cpu.emu_start(address, self.exit, count=10000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        return self.reg(UC_X86_REG_RAX)

    def run_fragment(self, begin, end):
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_RSI, self.module)
        self.set(UC_X86_REG_R14, self.config)
        self.cpu.emu_start(begin, end, count=1000)
        assert self.reg(UC_X86_REG_RIP) == end

    def get_inventory(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.inventory if self.available else 0, 0)

    def get_offhand(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.offhand if self.version == 54 else 0, 0)

    def get_hotbar_item(self, *_):
        slot = self.reg(UC_X86_REG_R9)
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.hotbar[slot], 0)

    def block_solid(self, *_):
        assert self.reg(UC_X86_REG_R8) == self.world
        assert self.get("3i", self.reg(UC_X86_REG_R9)) == (-2, 20, 7)
        self.set(UC_X86_REG_RAX, self.block_kind[self.reg(UC_X86_REG_RDX)] == 3)

    def selected_value_or_splash(self, *_):
        value = self.selected if self.reg(UC_X86_REG_RDX) == self.inventory else self.splash
        self.set(UC_X86_REG_RAX, value & 0xFFFFFFFF)

    def set_selected(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.inventory
        self.writes.append(self.reg(UC_X86_REG_R8) & 0xFFFFFFFF)

    def is_block_item(self, *_):
        self.set(UC_X86_REG_RAX, self.item_kind[self.reg(UC_X86_REG_RDX)] != 0)

    def get_block(self, *_):
        item = self.reg(UC_X86_REG_R8)
        self.put("Q", self.reg(UC_X86_REG_RCX), item + 0x80 if self.item_kind[item] >= 2 else 0)

    def rng(self, *_):
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", self.draw))[0])

    def stack_at(self, index, block, item_id=1, excludes=0):
        if not item_id and not block and not excludes:
            return 0
        stack = self.stacks + index * 0x160
        item, block_ref = stack + 0x80, stack + 0x100
        self.put("2Q", stack, self.item_bridges + 0x170, stack)
        self.put("2Q", stack + 0x28, item, 0)
        self.put("B", stack + 0x55, 0xFF)
        self.put("2Q", item, self.item_bridges + 0x170, item)
        self.put("i", item + 0x24, item_id)
        self.put("B", item + 0x48, excludes)
        self.put("B", item + 0x52, 0)
        self.put("B", item + 0x54, 0xFF)
        self.put("B", item + 0x5A, 0xFF)
        self.put("2Q", block_ref, self.item_bridges + 0x170, block_ref)
        self.put("B", block_ref + 0x3E, 0xFF)
        self.item_kind[item] = self.block_kind[block_ref] = block
        return stack

    def frame(self, available, selected, item_id, main, excludes, splash, offhand, *hotbar):
        self.available = available
        self.selected = selected
        self.splash = splash
        self.item_kind, self.block_kind = {}, {}
        main_stack = self.stack_at(0, main, item_id, excludes)
        self.offhand = self.stack_at(1, offhand, int(offhand != 0))
        self.hotbar = [self.stack_at(i + 2, kind, int(kind != 0)) for i, kind in enumerate(hotbar)]
        self.put("2Q", self.player + 0x28, self.inventory if available else 0, 0)
        self.put("2Q", self.player + 0x38, 0, 0)
        self.put("2Q", self.inventory + 0x28, main_stack, 0)
        for index in range(9):
            self.put("2Q", self.inventory + 0x38 + index * 16, 0, 0)
        self.put("3i", self.inventory + 0x478, -1, 0, int(not main_stack))

    def step(self, operation, *values):
        self.writes = []
        result = False
        if operation == "id":
            self.put("i", self.item + 0x24, values[0])
            self.put("B", self.item + 0x5A, 0xFF)
            result = self.call(0x748B0, self.item) & 0xFF
        elif operation in ("eligible", "prepare"):
            self.frame(*values)
            if operation == "eligible":
                result = self.call(0x6D5E0, self.module, self.context) & 0xFF
            else:
                self.put("i", self.module + 0x94, 2)
                self.call(0x6F660, self.module, self.context)
                result = self.get("i", self.module + 0x94)[0] == 2
        elif operation == "start":
            setting, self.draw = values
            self.put("f", self.config + 0x514, setting)
            self.run_fragment(0x70DB8, 0x70E43)
            self.run_fragment(0x70EE0, 0x70F7C)
        elif operation == "reset":
            self.call(0x6CF80, self.module, self.context)
        elif operation == "restore":
            state, self.selected = values
            self.available = self.selected != ABSENT_SLOT
            self.put("2Q", self.player + 0x28, self.inventory if self.available else 0, 0)
            self.put("i", self.inventory + 0x478, -1)
            self.set(UC_X86_REG_RAX, state)
            self.run_fragment(0x6CE20 if state else 0x6CE29, 0x6CEC7)
            result = bool(self.writes)
        else:
            raise ValueError(operation)
        assert len(self.writes) <= 1
        original, = self.get("i", self.module + 0xB90)
        requested = self.writes[0] if self.writes else ABSENT_SLOT
        return int(result), requested, int(original != -1)


def frame(operation, selected=4, item_id=1, main=0, excludes=0, splash=0, offhand=0, slots=None, available=1):
    hotbar = [0] * 9
    for index, kind in (slots or {}).items():
        hotbar[index] = kind
    return (operation, available, selected, item_id, main, excludes, splash, offhand, *hotbar)


def events():
    for item_id in itertools.chain(range(-4, -1), range(3000), (2**31 - 1,)):
        yield "id", item_id
    for available, main, offhand, excludes, splash in itertools.product(range(2), range(4), range(4), range(2), range(2)):
        yield frame("eligible", available=available, main=main, offhand=offhand, excludes=excludes, splash=splash)
    for item_id in (0, 10, 794, 803, 804, 948, 952, 1243, 1244):
        yield frame("eligible", item_id=item_id, offhand=3)
    yield from (frame("prepare", available=0, offhand=3, slots={0: 3}),
                frame("prepare", main=3, slots={0: 3}), frame("prepare", offhand=3, slots={0: 3}),
                frame("prepare", offhand=3, item_id=794, slots={0: 3}), frame("prepare", slots={5: 1, 8: 2}),
                frame("prepare", slots={0: 1, 1: 2, 2: 3, 7: 3}), ("restore", 5, 2),
                frame("prepare", slots={8: 3}), ("reset",), ("restore", 0, 8))
    for setting, draw in ((49.99, 0), (49.99, 1), (50, 0), (50, 1), (74.99, 0.65),
                          (75, 0.5), (float("nan"), 0.5), (-1, float("inf")), (-1, -10)):
        yield "start", setting, draw
        yield frame("prepare", slots={4: 2, 8: 3})
        for state in (1, 2, 3, 4):
            yield "restore", state, 8
        for index in range(7):
            yield "restore", 5 if index % 2 else 0, 8
    for selected in (8, 3, ABSENT_SLOT):
        yield from (("start", 100, 0), frame("prepare", selected=3, slots={8: 3}),
                    ("restore", 0, selected), ("restore", 0, 8))
    yield from (("start", 50, 1), frame("prepare", selected=4, slots={4: 3}), ("restore", 5, 4),
                ("reset",), ("start", 50, 1), frame("prepare", selected=4, slots={1: 3}),
                ("restore", 5, 1), ("restore", 0, 1), ("restore", 0, 1), ("restore", 0, 1),
                ("start", 75, 1), frame("prepare", selected=6, slots={7: 3}),
                ("start", 75, 1), ("restore", 0, 7), frame("prepare", selected=7, slots={7: 3}),
                ("restore", 0, 7))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    for path in args.images:
        image = path.read_bytes()
        version, = struct.unpack_from("<i", image, 0x49E208)
        assert version in (15, 54)
        steps = tuple(events())
        trace = str(version) + "\n" + "".join(" ".join(map(str, step)) + "\n" for step in steps)
        native = subprocess.run([str(args.native.resolve())], input=trace, text=True,
                                capture_output=True, check=True)
        expected = [tuple(map(int, line.split())) for line in native.stdout.splitlines()]
        assert len(expected) == len(steps)
        sample = InventorySample(image, version)
        for index, (step, actual) in enumerate(zip(steps, expected)):
            assert (observed := sample.step(*step)) == actual, (path, index, step, observed, actual)
        print(f"{path.parent.name}: {len(steps)} inventory checkpoints")


if __name__ == "__main__":
    main()
