"""Replay the module 15 container plan with synthetic item bridge records."""

import argparse
import sys
from dataclasses import astuple, dataclass
from pathlib import Path
import random
import subprocess

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


@dataclass(frozen=True)
class Item:
    group: int
    id: int = 1
    count: int = 1
    rating: float = 0.0
    primary: int = 0
    secondary: int = 0


class PlanSample(Sample):
    plan = Sample.context + 0x180
    menu = Sample.context + 0x280
    inventory = Sample.context + 0x380
    menu_bridge = Sample.context + 0x480
    menu_table = Sample.vtable + 0x100
    tables = (0x4667b8, 0x466750, 0x466680, 0x4666e8, 0x466820)

    def __init__(self, data):
        super().__init__(data)
        capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        for table in (*self.tables, 0x466608):
            for offset in range(0, 32 if table in self.tables else 24, 8):
                pointer, = self.get("Q", table + offset)
                self.put("Q", table + offset, pointer - capture_base)
        self.put("Q", self.menu, self.menu_bridge)
        self.put("Q", self.menu_bridge, self.menu_table)
        self.put("Q", self.menu_table + 0x18, self.exit + 0x180)
        self.stub(self.exit + 0x180, lambda *_: self.stack_lookup(self.container_stacks, UC_X86_REG_R9))
        self.stub(0x3ac80, lambda *_: self.stack_lookup(self.inventory_stacks, UC_X86_REG_R8))
        self.stub(0x3ab40, lambda *_: self.stack_lookup(self.inventory_stacks, UC_X86_REG_R8, 36))
        self.stub(0x3a330, self.classify)
        self.stub(0x3a650, self.setup_record)
        self.stub(0x4226e0, lambda *_: None)
        self.stub(0x4238d0, lambda *_: None)

    def reserve(self, size):
        address = self.next_alloc
        self.next_alloc += (size + 15) & ~15
        assert self.next_alloc < self.stack - 0x1000
        self.put(f"{size}s", address, bytes(size))
        return address

    def allocate(self, *_):
        self.set(UC_X86_REG_RAX, self.reserve(self.reg(UC_X86_REG_RCX)))

    def stack_lookup(self, stacks, index, offset=0):
        slot = self.reg(index) + offset
        self.put("2Q", self.reg(UC_X86_REG_RCX), stacks.get(slot, 0), 0)

    def classify(self, *_):
        handle = self.get("Q", self.reg(UC_X86_REG_RDX))[0]
        self.set(UC_X86_REG_RAX, self.items[handle].group)

    def setup_record(self, *_):
        slot = self.reg(UC_X86_REG_R8)
        item = self.items[self.get("Q", self.reg(UC_X86_REG_R9))[0]]
        record = self.reserve(32)
        if item.group < 4:
            self.put("Q4i", record, self.tables[0], item.group, slot, item.primary, item.secondary)
        elif item.group < 6:
            self.put("Q2ifi", record, self.tables[1], item.group, slot, item.rating, item.primary)
        elif item.group == 6:
            self.put("Q2if2i", record, self.tables[2], item.group, slot, item.rating, item.primary, item.secondary)
        elif item.group == 7:
            self.put("Q4i", record, self.tables[3], item.group, slot, item.primary, item.secondary)
        else:
            self.put("Q4i", record, self.tables[4], item.group, slot, item.id, item.count)
        self.put("2Q", self.reg(UC_X86_REG_RCX), record, 0)

    def stacks(self, items):
        result = {}
        for slot, item in enumerate(items):
            if item is None:
                continue
            stack = self.reserve(0x60)
            self.put("Q", stack + 0x28, stack)
            self.put("i", stack + 0x40, item.count)
            self.items[stack] = item
            result[slot] = stack
        return result

    def replay(self, container, inventory, limit_11, limit_other):
        self.next_alloc = self.heap
        self.items = {}
        self.container_stacks = self.stacks(container)
        self.inventory_stacks = self.stacks(inventory)
        self.put("i", self.menu + 0x24, len(container) + 36)
        self.put("Q", self.context + 0x100, self.menu)
        self.put("Q", self.context + 0x110, self.inventory)
        self.put("Q", self.stack, self.exit)
        self.put("i", self.stack + 0x28, limit_other)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.plan),
                                (UC_X86_REG_RDX, self.context + 0x100), (UC_X86_REG_R8, self.context + 0x110),
                                (UC_X86_REG_R9, limit_11 & 0xffffffff)):
            self.set(register, value)
        self.cpu.emu_start(0x391c0, self.exit, count=200000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        bucket_count, node, size = self.get("3Q", self.plan + 8)
        groups = []
        while node:
            group, = self.get("i", node + 0x10)
            records, = self.get("Q", node + 0x18)
            best, _, begin, end = self.get("4Q", records)
            if group < 8:
                slots = [self.get("i", best + 0xc)[0]] if best else []
            else:
                slots = [self.get("i", self.get("Q", entry)[0] + 0xc)[0] for entry in range(begin, end, 16)]
            groups.append((group, slots))
            node, = self.get("Q", node)
        assert len(groups) == size
        return bucket_count, groups


def cases():
    yield [Item(group) for group in range(13)], [], 0, 0
    yield [Item(group) for group in reversed(range(13))], [], 0, 0
    yield [Item(group) for group in (3, 1, 5, 8, 4, 6, 11, 2, 7, 0, 9)], [], 0, 0
    yield [Item(group) for group in (1, 3, 9, 11, 7, 5)], [], 0, 0
    yield [Item(8, 1, 12), Item(8, 2, 80), Item(8, 3, 6), Item(8, 4, 6)], [Item(8, 4, 6)], 12, 24
    yield [Item(8, 1, 12), Item(8, 2, 80), Item(8, 3, 6), Item(8, 4, 6)], [Item(8, 4, 26)], 12, 24
    yield [Item(8, 1, 12), Item(8, 2, 80), Item(8, 3, 6), Item(8, 4, 6)], [Item(8, 7, 26)], 12, 24

    rng = random.Random(15)
    for _ in range(384):
        def item():
            if rng.randrange(8) == 0:
                return None
            return Item(rng.randrange(13), rng.randrange(1, 6), rng.randrange(1, 65),
                        rng.randrange(30) * 0.25, rng.randrange(7), rng.randrange(5))

        yield ([item() for _ in range(rng.randrange(1, 39))],
               [item() for _ in range(rng.randrange(41))], rng.randrange(-1, 48), rng.randrange(-1, 108))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    operations = tuple(cases())

    def serialized(items):
        records = [(slot, *astuple(item)) for slot, item in enumerate(items) if item is not None]
        return [len(records), *(value for record in records for value in record)]

    lines = [" ".join(map(str, (limit_11, limit_other, *serialized(container), *serialized(inventory))))
             for container, inventory, limit_11, limit_other in operations]
    native = subprocess.run([str(args.native.resolve())], input="\n".join(lines) + "\n", text=True,
                            capture_output=True, check=True).stdout.splitlines()
    for image in args.images:
        sample = PlanSample(image.read_bytes())
        for index, (operation, expected) in enumerate(zip(operations, native, strict=True)):
            _, groups = sample.replay(*operation)
            flat = " ".join(str(slot) for _, slots in groups for slot in slots) or "-"
            assert flat == expected, (image, index, groups, expected, operation)
        print(f"{image}: {len(operations)} container plan comparisons")


if __name__ == "__main__":
    main()
