"""Replay the original module #33 state machine and inventory selection offline."""

import argparse
import sys
from dataclasses import dataclass, replace
from itertools import product
import math
from pathlib import Path
import random
import struct
import subprocess
from sys import float_info

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.x86_const import (UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX,
                              UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RSP,
                              UC_X86_REG_XMM0, UC_X86_REG_XMM2, UC_X86_REG_XMM3)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.shared.scheduled_window_events_sample import WindowSample


def float_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def double_bits(value):
    return struct.unpack("<Q", struct.pack("<d", value))[0]


@dataclass(frozen=True)
class Frame:
    operation: str = "phase5"
    now: int = 1000
    gates: int = 15
    options: int = 0
    mode: int = 0
    speed: int = 4
    trigger: int = 75
    key: int = 75
    pressed: int = 1
    partial_tick: float = 0.5
    range: float = 4.75
    health: float = 20.0
    nearby: int = 1
    forward: int = 1
    sample: float = 0.5
    local: str = "W........FFSSM" + "." * 22
    menu: str = ".........FFSSM" + "." * 22 + "W........"

    def command(self, version, modern):
        return " ".join(map(str, (
            self.operation, version, int(modern), self.now, self.gates, self.options, self.mode,
            self.speed, self.trigger, self.key, self.pressed, self.partial_tick, self.range,
            float_bits(self.health), self.nearby, self.forward, self.sample, self.local, self.menu)))


class RefillSample(WindowSample):
    module = WindowSample.heap + 0x4000
    menu = module + 0x2000
    menu_slots = menu + 0x100
    phase = menu_slots + 0x100
    item_base = phase + 0x100
    item_size = 0x100
    items = ".EWFSMXO"
    player_table = WindowSample.vtable + 0x600
    inventory_table = WindowSample.vtable + 0xa00
    menu_table = WindowSample.vtable + 0xb00
    random_table = WindowSample.vtable + 0xc00
    item_table = WindowSample.vtable + 0xd00
    screen_table = WindowSample.vtable + 0xe00
    filters = 0x49e230
    raw_width = 641
    raw_height = 607
    logical_width = 319.25
    logical_height = 239.5
    gui_x = 23
    gui_y = 19

    def __init__(self, image, version):
        super().__init__(image)
        self.version = version
        assert self.get("i", 0x49e208) == (version,)
        self.modern = self.get("I", 0x49e210)[0] == 0x473aecb8
        self.put("Q", 0x465210, 0x49e208)
        self.put("Q", self.player, self.player + 0x1000)
        self.put("Q", self.player + 0x1000, self.player_table)
        self.put("Q", self.inventory_bridge, self.inventory_table)
        self.put("Q", self.menu, self.menu + 0x80)
        self.put("Q", self.menu + 0x80, self.screen_table)
        self.put("Q", self.menu + 0x28, self.menu_slots)
        self.put("Q", self.menu_slots, self.menu_slots + 0x80)
        self.put("Q", self.menu_slots + 0x80, self.menu_table)
        self.put("Q", self.inventory_table + 0x28, 0xfd080)
        self.put("Q", self.inventory_table + 0x30, 0xfd1e0)
        self.put("Q", self.inventory_table + 0x38, 0xfd340)
        self.put("Q", self.inventory_table + 0x40, 0xfd4c0)
        callbacks = (
            (self.player_table + 0x60, self.read_inventory),
            (self.player_table + 0x1e8, self.read_health),
            (self.inventory_table + 0x10, self.read_raw_inventory_slot),
            (self.inventory_table + 0x48, self.zero_value),
            (self.menu_table + 0x18, self.read_menu_slot),
            (self.menu_table + 0x28, self.slot_position),
            (self.screen_table + 0x28, self.gui_top),
            (self.screen_table + 0x30, self.gui_left),
            (self.screen_table + 0x38, self.transfer_menu_call),
            (self.window + 0x360, self.read_logical_width),
            (self.window + 0x368, self.read_logical_height),
            (self.random_table + 0x10, self.random_unit),
            (self.item_table + 0x20, self.item_count),
            (0x48d9b8, self.forward_key),
        )
        for index, (slot, callback) in enumerate(callbacks):
            entry = self.base + 0x36000 + index * 16
            self.put("Q", slot, entry)
            self.stub(entry, callback)
        self.stub(0x3ac80, self.read_inventory_slot)
        self.stub(0x5d7e0, self.second_class)
        self.stub(0xbd9b0, self.merge_class)
        self.stub(0x52e30, self.weapon_class)
        self.stub(0x7e030, self.item_id)
        self.stub(0x586b0, self.read_menu)
        self.stub(0xe64b0, self.read_clock)
        self.stub(0xe5d50, self.convert_key)
        self.stub(0xe8d90, self.nearby_player)
        for address, route in ((0xe6ec0, 0), (0xe6ea0, 1), (0xe68e0, 2), (0xe6910, 3)):
            self.stub(address, self.schedule(route))
        self.stub(0xe6ab0, self.schedule_hotbar)
        self.cpu.hook_add(UC_HOOK_MEM_WRITE, self.filter_write, begin=self.filters - 4, end=self.filters + 511)
        self.shift_moves = self.direct_moves = 0
        self.codes = {2: 87, 10: 69, 0x1001: 130, **{0x1000 + i: i + 0x31 for i in range(2, 9)}}
        for index, code in enumerate(self.items):
            address = self.item_base + index * self.item_size
            self.put("Q", address, address + 0x80)
            self.put("Q", address + 0x80, self.item_table)
            self.put("i", address + 0x40, -1)
            self.put("B", address + 0x54, code == "F")
            self.put("B", address + 0x57, code == "E")
        self.reset()

    def reset(self):
        self.cpu.mem_write(self.module, bytes(0xba0))
        self.put("11i", self.module + 0x94, *([-1] * 11))
        self.put("Q", self.module + 0x118, self.random_table)
        self.put("iB", self.module + 0xb60, -1, 1)
        self.put("128i", self.filters, *([-1] * 128))

    def compact_item(self):
        return self.items[(self.reg(UC_X86_REG_RCX) - self.item_base) // self.item_size]

    def write_item(self, code):
        item = 0 if code == "." else self.item_base + self.items.index(code) * self.item_size
        self.put("2Q", self.reg(UC_X86_REG_RCX), item, 0)

    def read_inventory(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.inventory if self.frame.local != "-" else 0, 0)

    def read_inventory_slot(self, *_):
        slot = self.reg(UC_X86_REG_R8)
        self.write_item("." if self.frame.local == "-" else self.frame.local[slot])

    def read_raw_inventory_slot(self, *_):
        slot, = self.get("i", self.reg(UC_X86_REG_RSP) + 0x28)
        self.write_item(self.frame.local[slot])

    def read_menu_slot(self, *_):
        self.write_item(self.frame.menu[self.reg(UC_X86_REG_R9)])

    def read_menu(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.menu if self.frame.menu != "-" else 0, 0)

    def slot_position(self, *_):
        self.clicked_slot = self.reg(UC_X86_REG_R8)
        self.slot_x = 7 + (self.clicked_slot % 9) * 18
        self.slot_y = 5 + (self.clicked_slot // 9) * 18
        self.set(UC_X86_REG_RAX, self.slot_x | self.slot_y << 32)

    def gui_top(self, *_):
        self.set(UC_X86_REG_RAX, self.gui_y)

    def gui_left(self, *_):
        self.set(UC_X86_REG_RAX, self.gui_x)

    def read_logical_width(self, *_):
        self.set(UC_X86_REG_XMM0, double_bits(self.logical_width))

    def read_logical_height(self, *_):
        self.set(UC_X86_REG_XMM0, double_bits(self.logical_height))

    def zero_value(self, *_):
        self.set(UC_X86_REG_RAX, 0)

    def second_class(self, *_):
        self.set(UC_X86_REG_RAX, self.compact_item() == "S")

    def merge_class(self, *_):
        self.set(UC_X86_REG_RAX, self.compact_item() in "MX")

    def weapon_class(self, *_):
        self.set(UC_X86_REG_RAX, self.compact_item() == "W")

    def item_count(self, *_):
        item = (self.reg(UC_X86_REG_RCX) - self.item_base) // self.item_size
        self.set(UC_X86_REG_RAX, 64 if self.items[item] == "X" else 1)

    def item_id(self, *_):
        code = self.compact_item()
        self.set(UC_X86_REG_RAX, 0 if code == "E" else ord(code))

    def read_health(self, *_):
        self.set(UC_X86_REG_XMM0, float_bits(self.frame.health))

    def read_clock(self, *_):
        seconds = self.frame.now / 1000
        if seconds * 1000 < self.frame.now:
            seconds = math.nextafter(seconds, math.inf)
        self.set(UC_X86_REG_XMM0, double_bits(seconds))

    def random_unit(self, *_):
        self.events.append("R")
        self.set(UC_X86_REG_XMM0, double_bits(self.frame.sample))

    def convert_key(self, *_):
        self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RCX))

    def nearby_player(self, *_):
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == 0
        mode, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        assert self.get("i", mode) == (2,)
        self.events.extend(("N", str(self.reg(UC_X86_REG_XMM3) & 0xffffffff)))
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.player if self.frame.nearby else 0, 0)

    def forward_key(self, *_):
        self.events.extend(("P", str(self.reg(UC_X86_REG_RCX))))
        self.set(UC_X86_REG_RAX, 0x8000 if self.frame.forward else 0)

    def filter_write(self, _, __, address, size, value, *___):
        assert size == 4
        signed = struct.unpack("<i", struct.pack("<I", value & 0xffffffff))[0]
        self.events.extend(("F", str((address - self.filters) // 4), str(signed)))

    def send_input(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 1 and self.reg(UC_X86_REG_R8) == 40
        kind, key, scan, flags = self.get("I4xHHI", self.reg(UC_X86_REG_RDX))
        expected = (1, 0, 0x2a) if self.modern else (1, 0xa0, 0)
        assert (kind, key, scan) == expected
        assert flags in ((8, 10) if self.modern else (0, 2))
        self.events.extend(("S", str(int(self.modern)), str(int(not flags & 2))))
        self.set(UC_X86_REG_RAX, 1)

    def schedule(self, route):
        def submit(*_):
            key = self.reg(UC_X86_REG_RCX)
            self.events.extend(("K", str(route), str(key), str(self.reg(UC_X86_REG_RDX) & 255),
                                str(self.reg(UC_X86_REG_R8))))
        return submit

    def schedule_hotbar(self, *_):
        self.events.extend(("K", "4", str(self.reg(UC_X86_REG_RCX)), "1", str(self.reg(UC_X86_REG_RDX))))

    def transfer_menu_call(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.menu + 0x80
        assert self.reg(UC_X86_REG_R9) == 0
        assert self.get("i", self.reg(UC_X86_REG_RSP) + 0x28) == (1,)
        self.events.extend(("T", str(self.reg(UC_X86_REG_R8)), "0"))
        self.direct_moves += 1

    def message(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.base + 0x35100 and self.reg(UC_X86_REG_RDX) == 1
        assert self.reg(UC_X86_REG_R9) == 1
        assert self.get("i", self.filters + 4) == (3,)
        x = (self.gui_x + self.slot_x + 8) * self.raw_width // math.ceil(self.logical_width)
        y = (self.gui_y + self.slot_y + 7) * self.raw_height // math.ceil(self.logical_height)
        assert self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28) == (x | y << 16,)
        message = self.reg(UC_X86_REG_R8)
        assert message == (0x200, 0x201, 0x202)[self.clicked_edge]
        self.clicked_edge = (self.clicked_edge + 1) % 3
        if message == 0x202:
            self.events.extend(("T", str(self.clicked_slot), "1"))
            self.shift_moves += 1

    def prepare(self, frame):
        self.frame = frame
        self.events = []
        self.gates = frame.gates
        self.clicked_edge = 0
        self.put("3Q", self.context + 0x200, self.window if frame.gates & 2 else 0,
                 self.player if frame.gates & 1 else 0, self.settings if frame.gates & 4 else 0)
        self.put("f", self.context + 0x58, frame.partial_tick)
        self.put("B", self.context + 0x64, bool(frame.gates & 8))
        self.put("B", self.context + 0x67, bool(frame.gates & 16))
        self.put("Q", self.player + 0x28, self.inventory if frame.local != "-" else 0)
        self.put("I", self.player + 0xfc, 0x7f7fffff)
        self.put("i", self.menu_slots + 0x24, len(frame.menu))
        self.put("2i", self.menu + 0x48, self.gui_y if frame.now & 1 else -1, self.gui_x if frame.now & 2 else -1)
        self.put("2i", self.window + 0xd4, self.raw_height if frame.now & 1 else -1,
                 self.raw_width if frame.now & 2 else -1)
        self.put("2d", self.window + 0xe0, self.logical_height if frame.now & 2 else float_info.max,
                 self.logical_width if frame.now & 1 else float_info.max)
        self.put("i", self.inventory + 0x47c, -2)
        self.put("2i", self.settings + 0x2c, -1, -1)
        self.put("i", self.settings + 0x4c, -1)
        self.put("3i", self.config + 0x3f4, frame.trigger, frame.mode, frame.speed)
        self.put("4B", self.config + 0x400, *(bool(frame.options & bit) for bit in (1, 2, 4, 16)))
        self.put("B", self.config + 0x2c8, bool(frame.options & 8))
        self.put("f", self.config + 0x2dc, frame.range)

    def step(self, frame):
        self.prepare(frame)
        if frame.operation == "reset":
            self.reset()
        elif frame.operation == "key":
            self.call(0xbd120, self.module, frame.key, 0, frame.pressed)
        elif frame.operation == "stop":
            self.call(0xbdea0, self.module, self.context)
        else:
            self.put("i", self.phase, 2 if frame.operation == "phase2" else 5)
            self.call(0xba9d0, self.module, self.context, self.phase)

        eligible, active = self.get("2B", self.module + 0xb64)
        assert self.clicked_edge == 0
        filters_active, = self.get("B", self.module + 0xc0)
        attempts, capacity, last = self.get("3i", self.module + 0xb58)
        return " ".join((*map(str, (eligible, active, filters_active, attempts, capacity, last)), *self.events))


class RefillReadOrderSample(RefillSample):
    def __init__(self, image, version):
        super().__init__(image, version)
        self.reads = []
        for address in (0xfd080, 0xfd340, 0xfd1e0, 0xfd4c0):
            self.cpu.hook_add(UC_HOOK_CODE, self.begin_raw_scan, begin=address, end=address)

    def begin_raw_scan(self, _cpu, address, *_):
        self.reads.append((address, []))

    def read_raw_inventory_slot(self, *args):
        slot, = self.get("i", self.reg(UC_X86_REG_RSP) + 0x28)
        self.reads[-1][1].append(slot)
        super().read_raw_inventory_slot(*args)

    def read_inventory_slot(self, *args):
        if not self.reads or self.reads[-1][0] != 0x3ac80:
            self.reads.append((0x3ac80, []))
        slot = self.reg(UC_X86_REG_R8)
        self.reads[-1][1].append(slot)
        # The ordinary slot bridge discards an ID-0 stack before caching it.
        if self.frame.local != "-" and self.frame.local[slot] == "E":
            self.write_item(".")
        else:
            super().read_inventory_slot(*args)

    def check_read_order(self):
        frame = Frame(operation="phase2")
        hotbar = list(range(9))
        main = list(range(9, 36))
        plain_hotbar = (0xfd080, hotbar)
        first_hotbar_slot = (0xfd080, [0])
        plain_main = (0xfd1e0, main)
        first_merge_slot = (0xfd340, [0])
        merge_main = (0xfd4c0, main)
        ordinary_hotbar = (0x3ac80, hotbar)
        full = [plain_hotbar, plain_main, plain_hotbar]
        id_zero_hotbar = (
            (0, 0, full) if self.version < 23 else
            (1, 1, [first_hotbar_slot, plain_main, first_hotbar_slot, (0x3ac80, [9]),
                    plain_main, first_hotbar_slot, ordinary_hotbar])
        )
        id_zero_main = ([plain_main, first_hotbar_slot] if self.version < 23 else [(0xfd1e0, [9])])
        cases = (
            (replace(frame, local="O" * 9 + "F" + "O" * 26), (0, 0, full)),
            (replace(frame, local="E" + "O" * 8 + "F" + "O" * 26), id_zero_hotbar),
            (replace(frame, local="." + "O" * 8 + "EF" + "O" * 25),
             (1, 1, [first_hotbar_slot, *id_zero_main, (0x3ac80, [9, 10]), *id_zero_main, ordinary_hotbar])),
            (replace(frame, options=2, local="X" + "O" * 8 + "F" + "O" * 26),
             (0, 0, [first_merge_slot, plain_main, plain_hotbar, plain_main, plain_hotbar])),
            (replace(frame, options=2, mode=2, local="X" + "O" * 8 + "F" + "O" * 25 + "M"),
             (1, 1, [first_merge_slot, merge_main, (0x3ac80, [9]), merge_main, ordinary_hotbar])),
            (replace(frame, mode=1, local="." + "O" * 8 + "FOS." + "O" * 23),
             (1, 1, [first_hotbar_slot, (0xfd1e0, [9, 10, 11, 12]), (0x3ac80, [9, 10, 11]),
                     (0xfd1e0, [9, 10, 11, 12]), ordinary_hotbar])),
            (replace(frame, mode=3, local="." + "O" * 8 + "FOS." + "O" * 23),
             (0, 1, [first_hotbar_slot, (0xfd1e0, [9, 10, 11, 12]), (0x3ac80, main),
                     (0xfd1e0, [9, 10, 11, 12]), ordinary_hotbar])),
            (replace(frame, gates=7, options=2, mode=2, local="X" + "O" * 8 + "F" + "O" * 25 + "M"),
             (0, 1, [merge_main, ordinary_hotbar])),
        )
        for case, expected in cases:
            self.reads.clear()
            self.step(case)
            eligible, = self.get("B", self.module + 0xb64)
            capacity, = self.get("i", self.module + 0xb5c)
            actual = eligible, capacity, self.reads
            assert actual == expected, (self.version, case, expected, actual)
        return len(cases)


class RefillSlotCacheSample(RefillSample):
    backing_slot = RefillSample.base + 0x37200
    cleanup_player = RefillSample.base + 0x38000

    def __init__(self, image, version):
        super().__init__(image, version)
        self.put("Q", self.inventory_table + 0x18, self.backing_slot)
        self.stub(self.backing_slot, self.read_backing_slot)
        self.ordinary_reads = []
        self.raw_reads = []
        self.potion_on_repeat = None

    def stub(self, address, callback):
        # Keep the native ordinary slot cache and fake only its host bridge.
        if address != 0x3ac80:
            super().stub(address, callback)

    def read_backing_slot(self, *_):
        slot = self.reg(UC_X86_REG_R9)
        code = self.frame.local[slot]
        if slot == self.potion_on_repeat and slot in self.ordinary_reads:
            code = "F"
        self.ordinary_reads.append(slot)
        self.write_item("." if code == "E" else code)

    def read_raw_inventory_slot(self, *args):
        slot, = self.get("i", self.reg(UC_X86_REG_RSP) + 0x28)
        self.raw_reads.append(slot)
        super().read_raw_inventory_slot(*args)

    def try_automatic(self, frame):
        self.put("B", self.module + 0xb64, 1)
        self.step(frame)
        assert not self.raw_reads

    def weapon_slot(self):
        self.call(0x7dc30, self.inventory)
        return struct.unpack("<i", struct.pack("<I", self.reg(UC_X86_REG_RAX) & 0xffffffff))[0]

    def clear_inventory(self):
        self.put("Q", self.cleanup_player + 0x28, self.inventory)
        self.call(0x31740, self.cleanup_player)
        assert self.get("Q", self.cleanup_player + 0x28) == (self.inventory,)
        assert self.get("i", self.inventory + 0x47c) == (-2,)

    @classmethod
    def check_phase_five_routes(cls, image, version):
        frame = Frame(menu="O" * (45 if version < 17 else 46))
        sample = cls(image, version)
        sample.potion_on_repeat = 9
        sample.try_automatic(replace(frame, options=4, mode=2, local="SSS" + "." * 33))
        assert sample.ordinary_reads == list(range(36)) + list(range(3, 36))
        assert sample.get("B", sample.module + 0xb88) == (1,)

        sample = cls(image, version)
        sample.try_automatic(replace(frame, options=4, mode=2, local="W" + "." * 8 + "S" + "." * 26))
        assert sample.ordinary_reads == list(range(36))
        assert sample.get("B", sample.module + 0xb65) == (1,)

        for merge, expected in ((0, list(range(9))), (2, [0])):
            sample = cls(image, version)
            sample.prepare(replace(frame, gates=23, mode=1, options=merge, local="X" + "O" * 35))
            sample.call(0xbc750, sample.module, sample.context)
            assert sample.raw_reads == expected and not sample.ordinary_reads

        sample = cls(image, version)
        sample.prepare(replace(frame, local="..W" + "." * 33))
        assert sample.weapon_slot() == 2 and sample.ordinary_reads == [0, 1, 2]
        sample.frame = replace(frame, local="W" + "." * 35)
        assert sample.weapon_slot() == 2 and sample.ordinary_reads == [0, 1, 2]
        sample.clear_inventory()
        assert sample.weapon_slot() == 0 and sample.ordinary_reads == [0, 1, 2, 0]
        sample.clear_inventory()
        sample.frame = replace(frame, local="." * 36)
        assert sample.weapon_slot() == -1 and sample.ordinary_reads == [0, 1, 2, 0] + list(range(9))
        sample.frame = replace(frame, local="W" + "." * 35)
        assert sample.weapon_slot() == -1 and sample.ordinary_reads == [0, 1, 2, 0] + list(range(9))
        sample.clear_inventory()
        assert sample.weapon_slot() == 0 and sample.ordinary_reads == [0, 1, 2, 0] + list(range(9)) + [0]
        return 5

    @classmethod
    def check_effect_cache(cls, image, version):
        cases = ((0, True, True), (0, True, False), (0, False, False), (1, True, True))
        for mode, splash, matches in cases:
            sample = cls(image, version)
            potion = sample.item_base + sample.items.index("F") * sample.item_size
            sample.put("B", potion + 0x54, 0xff)
            stage = "maintenance"
            splash_reads = []
            effect_reads = []

            def enter_hint(*_):
                nonlocal stage
                stage = "hint"

            def read_splash(*_):
                splash_reads.append(stage)
                sample.set(UC_X86_REG_RAX, splash if len(splash_reads) == 1 else not splash)

            def read_effect(*_):
                effect_reads.append(stage)
                sample.set(UC_X86_REG_RAX, matches if len(effect_reads) == 1 else not matches)

            sample.cpu.hook_add(UC_HOOK_CODE, enter_hint, begin=0xbaa42, end=0xbaa42)
            for slot, address, callback in ((0x58, sample.backing_slot + 0x10, read_splash),
                                            (0x40, sample.backing_slot + 0x20, read_effect)):
                sample.put("Q", sample.item_table + slot, address)
                sample.stub(address, callback)
            sample.step(Frame(operation="phase2", options=16, mode=mode, local="." * 9 + "F" + "." * 26))
            query_stage = "hint" if mode == 1 else "maintenance"
            assert splash_reads == [query_stage]
            assert effect_reads == ([query_stage] if splash else [])
            assert sample.ordinary_reads.count(9) == 1
            assert sample.get("B", potion + 0x54) == (matches,)
            assert sample.get("4i", sample.module + 0xb8c) == (0, 0, matches, 0)
        return len(cases)


class RefillLifecycleSample(RefillSample):
    bus = RefillSample.module + 0x2c00
    host = bus + 0x200
    host_table = host + 0x100
    render_state = host + 0x200
    module_table = bus + 0x500
    directory = module_table + 0x80
    phases = directory + 0x10
    clear_target = RefillSample.exit + 0x200
    tick_reader = RefillSample.exit + 0x210

    def __init__(self, image, version):
        super().__init__(image, version)
        self.calls = []
        self.checks = 0
        self.tick_reads = 0
        self.put("Q", 0x49ead8, self.render_state)
        self.put("I", self.render_state + 0x20, 0x2c981288)
        self.put("Q", 0x49eb58, self.clear_target)
        self.put("B", 0x49eb60, 1)
        self.put("i", 0x49eae4, 0)
        self.put("Q", 0x49ea48, self.bus)
        self.put("Q", 0x465680, self.bus + 0x1e0)
        self.put("Q", self.context, self.host)
        self.put("Q", self.host, self.host + 0x80)
        self.put("Q", self.host + 0x80, self.host_table)
        self.put("Q", self.host_table + 0x48, self.tick_reader)
        self.stub(self.tick_reader, self.read_tick)
        self.stub(0xe8d20, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.stub(0x30e70, lambda *_: None)
        self.stub(0x30f90, lambda *_: None)
        self.stub(0x30e900, lambda *_: self.set(UC_X86_REG_RAX, 0))
        self.stub(0x31530, self.copy_frame)
        self.stub(0x3da90, lambda *_: self.put("3Q", self.reg(UC_X86_REG_RCX),
                                               self.directory, self.directory + 8, self.directory + 8))

        slots = self.get("15Q", 0x46d3d8)
        base = slots[7] - 0xba9d0
        virtuals = tuple(value - base for value in slots)
        assert virtuals[2:8] == (0x49070, 0x49080, 0xbde70, 0x3e380, 0xbdea0, 0xba9d0)
        assert virtuals[13:15] == (0xbd170, 0xbd120)
        self.put("15Q", self.module_table, *virtuals)
        self.put("Q", self.module, self.module_table)
        self.put("Q", self.directory, self.module)
        self.put("3Q", self.module + 0x60, self.phases, self.phases + 12, self.phases + 12)
        self.put("3i", self.phases, 2, 5, 16)
        for index, phase in enumerate((2, 5, 16)):
            subscriber = self.phases + 0x10 + index * 8
            self.put("3Q", self.bus + 24 * phase, subscriber, subscriber, subscriber + 8)
        for address, name in ((0xbb260, "maintenance"), (0xbaa42, "hint"), (0xbae00, "phase5"),
                              (0xbdea0, "disable")):
            self.cpu.hook_add(UC_HOOK_CODE, self.record_callback, user_data=name, begin=address, end=address)

    def record_callback(self, _cpu, _address, _size, name):
        self.calls.append(name)

    def read_tick(self, *_):
        self.tick_reads += 1
        self.set(UC_X86_REG_RAX, self.tick & 0xffffffff)

    def copy_frame(self, *_):
        frame = self.reg(UC_X86_REG_RCX)
        self.cpu.mem_write(frame, bytes(self.cpu.mem_read(self.context, 0x78)))
        self.put("Q", frame + 0x50, self.now)

    def configure(self, enabled, frame):
        self.prepare(frame)
        self.calls.clear()
        self.put("Q", self.context + 0x50, frame.now)
        before, = self.get("B", self.module + 0x84)
        self.put("B", self.config + 0x3ec, enabled)
        self.call(0xbde70, self.module)
        assert self.get("B", self.module + 0x84) == (enabled,)
        if before != enabled:
            self.call(0x3e380, self.module, self.context, enabled)
        self.call(0x5230)
        for phase in (2, 5, 16):
            self.put("i", self.phase, phase)
            self.call(0x58b0, self.phase)
            assert self.reg(UC_X86_REG_RAX) & 0xff == enabled
        assert self.calls == (["disable"] if before and not enabled else [])

    def clear(self, tick, frame, counts, *, fresh=True, mask=0x100, read=True, dispatch=False):
        self.prepare(frame)
        self.calls.clear()
        self.tick = tick
        self.now = frame.now
        if fresh:
            self.cpu.emu_start(0x2e8dc, 0x2e8e6, count=1)
        reads = self.tick_reads
        self.call(0x2de20, self.clear_target, mask)
        assert self.tick_reads - reads == read
        assert self.calls == (["maintenance", "hint"] if dispatch else [])
        assert self.get("4i", self.module + 0xb8c) == counts
        if read:
            assert self.get("i", 0x49eae4) == (tick,)
        self.checks += 1

    def phase5(self, frame, *, dispatch=True):
        self.prepare(frame)
        self.calls.clear()
        self.put("i", self.phase, 5)
        self.call(0x58f0, self.context, self.phase)
        assert self.calls == (["phase5"] if dispatch else [])
        self.checks += 1

    def check_lifecycle(self):
        menu = Frame(gates=23, options=17, mode=1,
                     menu=Frame().menu + ("E" if self.version >= 17 else ""))
        empty, supplies = (0, 0, 0, 0), (0, 0, 2, 2)
        self.configure(False, menu)
        self.clear(1, menu, empty, mask=0x4100, read=False)
        self.clear(1, menu, empty, fresh=False)
        self.phase5(menu, dispatch=False)
        self.configure(True, menu)
        self.clear(1, menu, empty)
        self.clear(2, menu, empty, fresh=False, read=False)
        self.clear(2, menu, supplies, dispatch=True)
        for tick, missing in enumerate((1, 2, 4), 3):
            self.clear(tick, replace(menu, gates=menu.gates & ~missing), supplies)
            self.clear(tick, menu, supplies)
        # The hint option is read after refill maintenance. The next changed tick clears counts.
        hint_off = replace(menu, options=1)
        self.clear(5, hint_off, supplies)
        self.clear(6, hint_off, empty, dispatch=True)
        self.clear(0, menu, supplies, dispatch=True)

        self.step(replace(menu, operation="key"))
        self.phase5(replace(menu, gates=menu.gates & ~1), dispatch=False)
        self.phase5(menu)
        self.phase5(replace(menu, now=1050))
        assert self.get("3i", self.module + 0xb58) == (1, 8, 11)
        assert self.get("5B", self.module + 0xb64) == (1, 1, 0, 0, 1)
        self.configure(False, replace(menu, now=1060))
        assert self.events[:5] == ["K", "3", str(0x2a if self.modern else 0xa0), "0", "75"]
        assert self.get("3i", self.module + 0xb58) == (0, 8, -1)
        assert self.get("5B", self.module + 0xb64) == (1, 1, 0, 0, 0)
        assert self.get("4i", self.module + 0xb8c) == supplies
        self.clear(1, menu, supplies)
        self.phase5(menu, dispatch=False)
        self.configure(True, menu)
        self.clear(1, menu, supplies)
        self.phase5(replace(menu, now=2000))
        self.phase5(replace(menu, now=2050))
        assert self.get("3i", self.module + 0xb58) == (1, 8, 11)
        return self.checks


def cases(version):
    suffix = "E" if version >= 17 else ""
    base = replace(Frame(), menu=Frame().menu + suffix)
    actor_inventory = 23
    for mode, options, speed in product((0, 1, 2, 3), (0, 1, 2, 3), (4, 11)):
        frame = replace(base, mode=mode, options=options, speed=speed)
        menu = frame.menu
        if options & 2:
            menu = menu[:36] + "WM..M...." + suffix
        frame = replace(frame, menu=menu)
        yield replace(frame, operation="reset")
        yield replace(frame, operation="phase2")
        yield replace(frame, operation="key", key=frame.trigger + 1)
        yield replace(frame, operation="key", pressed=0)
        yield replace(frame, operation="key")
        yield frame
        yield replace(frame, now=1025)
        yield replace(frame, gates=actor_inventory, now=1050)
        yield replace(frame, gates=actor_inventory, now=1099)
        for time in (1100, 1114, 1115, 1150, 1200, 1250, 1300, 1400, 1600):
            yield replace(frame, gates=actor_inventory, now=time)
        yield replace(frame, now=1700)
        yield replace(frame, operation="stop", now=1710)

    for mode, health, nearby in product((0, 1, 2), (float("nan"), -1, 7.5, 7.6), (0, 1)):
        frame = replace(base, options=12, mode=mode, health=health, nearby=nearby)
        yield replace(frame, operation="reset")
        yield replace(frame, operation="phase2")
        yield frame
        yield replace(frame, now=1999)
        yield replace(frame, now=2000)
        yield replace(frame, now=2001)
        yield replace(frame, now=2100, gates=actor_inventory)

    rng = random.Random(33 + version)
    for _ in range(40):
        mode = rng.choice((0, 1, 2))
        local = "".join(rng.choices(".EWFSOMX", k=36))
        menu = "".join(rng.choices(".EWFSOMX", k=len(base.menu)))
        frame = replace(base, options=rng.randrange(4), mode=mode, local=local, menu=menu,
                        speed=rng.randrange(-3, 15), sample=rng.random(), partial_tick=rng.random())
        yield replace(frame, operation="reset")
        yield replace(frame, operation="phase2", gates=rng.choice((7, 15, 23)))
        yield replace(frame, operation="key", key=rng.choice((0xa0, 0xa1)), pressed=rng.randrange(2))
        yield replace(frame, operation="key")
        for time in (1000, 1016, 1049, 1050, 1150, 1200):
            yield replace(frame, now=time, gates=actor_inventory)
        yield replace(frame, operation="phase2", now=1210, gates=actor_inventory)
        yield replace(frame, now=1500, gates=rng.choice((0, 7, 15, 23)))
        yield replace(frame, operation="stop", now=1520)

    frame = replace(base, options=1, mode=1, gates=actor_inventory)
    yield replace(frame, operation="reset")
    yield replace(frame, operation="phase2")
    yield replace(frame, operation="key")
    yield frame
    yield replace(frame, now=1050)
    yield replace(frame, now=1150, options=0)
    yield replace(frame, now=1250, options=0, operation="stop")
    yield replace(frame, now=1350, options=0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", type=Path, required=True)
    args = parser.parse_args()
    for version, path in zip((15, 54), args.images, strict=True):
        image = path.read_bytes()
        sample = RefillSample(image, version)
        frames = tuple(cases(version))
        commands = "\n".join(frame.command(version, sample.modern) for frame in frames)
        result = subprocess.run([args.native.resolve()], input=commands + "\n", capture_output=True,
                                text=True, check=True)
        native = result.stdout.splitlines()
        assert len(native) == len(frames), (len(native), len(frames))
        for index, (frame, actual) in enumerate(zip(frames, native, strict=True)):
            expected = sample.step(frame)
            assert actual == expected, (path.parent.name, index, frame, expected, actual)
        assert sample.direct_moves > 0 and sample.shift_moves > 0
        lifecycle = RefillLifecycleSample(image, version).check_lifecycle()
        read_order = RefillReadOrderSample(image, version).check_read_order()
        phase_five = RefillSlotCacheSample.check_phase_five_routes(image, version)
        effect_cache = RefillSlotCacheSample.check_effect_cache(image, version)
        print(f"{path.parent.name}: {len(frames)} refill checkpoints, {lifecycle} subscription lifecycle checks, "
              f"{sample.direct_moves} direct and {sample.shift_moves} shift-click transfers, "
              f"{read_order} phase 2 read-order checks, {effect_cache} shared effect-cache checks, "
              f"{phase_five} phase 5 route and cache checks")


if __name__ == "__main__":
    main()
