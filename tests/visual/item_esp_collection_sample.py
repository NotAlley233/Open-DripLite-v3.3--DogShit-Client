"""Replay the drop collector and its age cache with synthetic guest entity bridges."""

import argparse
import sys
from collections import Counter
from dataclasses import dataclass, replace
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_queue_differential import QueueSample


CATEGORIES = (0x480, 0x471, 0x4A0, 0x490, 0x4B0, 0x4C0, 0x4D0)
COLOR_OFFSETS = (0x484, 0x474, 0x4A4, 0x494, 0x4B4, 0x4C4, 0x4D4)
COLORS = (
    (1, 0, 0), (0, 1, 0), (0, 0, 1), (0.5, 0.25, 0.125),
    (0.125, 0.5, 0.25), (0.25, 0.125, 0.5), (1.25, -0.25, 0.75),
)
MATERIAL_IDS = {15: (264, 388, 265, 266, 322), 54: (836, 837, 842, 846, 915)}
RECORD = "<12d4f2i3fIi"


@dataclass(frozen=True)
class Drop:
    item_id: int
    amount: int
    age: int
    phase: float
    position: tuple
    weapon: bool = False
    bow: bool = False
    dropped: bool = True
    stack_present: bool = True

    def previous(self):
        x, y, z = self.position
        return x - 0.25, y + 0.125, z + 0.5

    def minimum(self):
        x, y, z = self.position
        return x - 0.125, y, z - 0.125

    def maximum(self):
        x, y, z = self.position
        return x + 0.125, y + 0.25, z + 0.125

    def fields(self):
        return (*self.minimum(), *self.maximum(), *self.position, *self.previous(),
                self.item_id, self.amount, self.age, self.phase, int(self.weapon), int(self.bow))


class CollectionSample(QueueSample):
    entity_table = QueueSample.base + 0x48000
    stack_table = QueueSample.base + 0x49000
    prototype_table = QueueSample.base + 0x4A000
    bounds_table = QueueSample.base + 0x4B000
    entities = QueueSample.base + 0x4C000
    vector = QueueSample.base + 0x58000
    player = QueueSample.base + 0x59000
    origin = QueueSample.base + 0x5A000
    version = QueueSample.base + 0x90
    guest_frame = QueueSample.context + 0x180
    guest_client = QueueSample.context + 0x300
    cached_position = float.fromhex("0x1.fffffffffffffp+1023")

    def __init__(self, image, revision):
        super().__init__(image)
        self.cpu.mem_map(self.base + 0x48000, 0x14000)
        self.put("Q", 0x465210, self.version)
        self.put("i", self.version, revision)
        self.put("Q", self.context + 0x18, self.context + 0x100)
        self.put("Q", self.context + 0x100, self.player)
        self.put("Q", self.context + 0x48, self.context + 0x120)
        self.put("2Q", self.player, self.entity_table, self.player)
        self.put("Q", self.guest_frame, self.guest_client)
        self.put("i", self.hud + 0xC0, -1)
        self.bridge_calls = []
        self.id_results = []
        for table in (self.entity_table, self.stack_table, self.prototype_table, self.bounds_table):
            self.put("Q", table, table)
        slots = (
            (self.entity_table, 0x168, "dropped"),
            (self.entity_table, 0x160, "stack"),
            (self.entity_table, 0x70, "bounds"),
            (self.entity_table, 0x150, "phase"),
            (self.entity_table, 0x158, "age"),
            (self.entity_table, 0x198, "player_age"),
            *((self.entity_table, slot, axis) for slot, axis in zip(
                (0x2C8, 0x2D8, 0x2E8, 0x2B0, 0x2B8, 0x2C0),
                ("x", "y", "z", "previous_x", "previous_y", "previous_z"),
            )),
            (self.stack_table, 0x10, "prototype"),
            (self.stack_table, 0x20, "amount"),
            (self.prototype_table, 0x10, "id"),
            (self.prototype_table, 0x28, "weapon"),
            (self.prototype_table, 0x68, "bow"),
            (self.bounds_table, 0x38, "minimum"),
            (self.bounds_table, 0x40, "maximum"),
        )
        for index, (table, slot, name) in enumerate(slots):
            address = self.exit + 0x100 + index * 16
            self.put("Q", table + slot, address)
            self.stub(address, self.bridge(name))
        self.stub(0x4643C0, self.copy)
        self.stub(0x4A30, lambda *_: None)  # The shared window wrapper reset is unrelated to age.
        self.cpu.hook_add(UC_HOOK_CODE, lambda cpu, *_: cpu.emu_stop(), begin=0x9B69F, end=0x9B69F)

    def run(self, address, rdx=0, r8=0, r9=0, *, receiver=None):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud if receiver is None else receiver)
        self.set(UC_X86_REG_RDX, rdx)
        self.set(UC_X86_REG_R8, r8)
        self.set(UC_X86_REG_R9, r9)
        self.cpu.emu_start(address, self.exit, count=150000)
        assert self.reg(UC_X86_REG_RIP) in (self.exit, 0x9B69F), hex(self.reg(UC_X86_REG_RIP))

    def copy(self, *_):
        destination = self.reg(UC_X86_REG_RCX)
        data = self.cpu.mem_read(self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8))
        self.cpu.mem_write(destination, bytes(data))
        self.set(UC_X86_REG_RAX, destination)

    def bridge(self, name):
        def call(*_):
            self.bridge_calls.append(name)
            if name == "player_age":
                assert (self.reg(UC_X86_REG_RDX),) == self.get("Q", self.context + 0x100)
                self.set(UC_X86_REG_RAX, self.player_age)
                return

            aggregate = name in ("stack", "prototype", "bounds", "minimum", "maximum")
            wrapper = self.reg(UC_X86_REG_R8 if aggregate else UC_X86_REG_RDX)
            item, stack, prototype, bounds = self.wrappers[wrapper]
            output = self.reg(UC_X86_REG_RCX)
            if name in ("stack", "prototype", "bounds"):
                pointer = {"stack": stack if item.stack_present else 0, "prototype": prototype, "bounds": bounds}
                self.put("2Q", output, pointer[name], 0)
                if name == "stack" and item.stack_present:
                    self.cpu.mem_write(stack + 0x10, bytes(0x70))
                    self.put("i", stack + 0x38, -1)
                    self.put("i", stack + 0x40, -1)
                elif name == "prototype":
                    self.put("i", prototype + 0x24, -1)
                    self.put("B", prototype + 0x49, 0xFF)
                    self.put("B", prototype + 0x51, 0xFF)
                elif name == "bounds":
                    self.put("d", bounds + 0x28, -1)
                    self.put("d", bounds + 0x40, -1)
            elif name in ("minimum", "maximum"):
                self.put("3d", output, *(item.minimum() if name == "minimum" else item.maximum()))
            elif name == "phase":
                self.float_result(item.phase)
            elif name in ("x", "y", "z", "previous_x", "previous_y", "previous_z"):
                position = item.previous() if name.startswith("previous_") else item.position
                self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", position["xyz".index(name[-1])]))[0])
            elif name == "id" and self.id_results:
                self.set(UC_X86_REG_RAX, self.id_results.pop(0) & 0xFFFFFFFF)
            else:
                result = {
                    "dropped": item.dropped, "id": item.item_id, "amount": item.amount,
                    "weapon": item.weapon, "bow": item.bow, "age": item.age,
                }
                self.set(UC_X86_REG_RAX, result[name] & 0xFFFFFFFF)
        return call

    def load(self, drops):
        self.wrappers = {}
        for index, item in enumerate(drops):
            entity = self.entities + index * 0x400
            stack, prototype, bounds = entity + 0x200, entity + 0x280, entity + 0x300
            self.cpu.mem_write(entity, bytes(0x400))
            self.put("2Q", self.vector + index * 16, entity, 0)
            for table, address in ((self.entity_table, entity), (self.stack_table, stack),
                                   (self.prototype_table, prototype), (self.bounds_table, bounds)):
                self.put("2Q", address, table, address)
                self.wrappers[address] = item, stack, prototype, bounds
            self.put("i", entity + 0xD4, -1)
            self.put("6d", entity + 0x140, *([self.cached_position] * 6))
            self.put("B", entity + 0x197, 0xFF)
        self.put("2Q", self.context + 0x120, self.vector, self.vector + len(drops) * 16)

    def clear_derived(self):
        self.put("2Q", self.guest_frame + 0x90, *self.get("2Q", self.context + 0x120))
        self.run(0x30E70, receiver=self.guest_frame)
        self.put("2Q", self.guest_frame + 0x90, 0, 0)

    def change_drop(self, index, item):
        entity = self.entities + index * 0x400
        _, stack, prototype, bounds = self.wrappers[entity]
        for address in (entity, stack, prototype, bounds):
            self.wrappers[address] = item, stack, prototype, bounds

    def frame(self, age, range_setting, switches, origin=(0, 0, 0), *, stage2_changed=True):
        self.player_age = age
        player, = self.get("Q", self.context + 0x100)
        self.put("Q", self.guest_frame + 0x20, player)
        if stage2_changed:
            self.run(0x31A90, receiver=self.guest_frame)
        self.put("3d", self.origin, *origin)
        self.put("i", self.config + 0x46C, range_setting)
        for switch, color_at, enabled, rgb in zip(CATEGORIES, COLOR_OFFSETS, switches, COLORS):
            self.put("B", self.config + switch, enabled)
            self.put("3f", self.config + color_at, *rgb)
        self.bridge_calls.clear()
        self.run(0x9B590, self.context, r9=self.origin)
        start, end = self.get("2Q", self.hud + 0xA8)
        return [bytes(self.cpu.mem_read(slot, struct.calcsize(RECORD))) for slot in range(start, end, 0x90)]


def check_guest_calls(sample, revision):
    sample.load((
        Drop(4000, 2, 11, 0.125, (1, -0.25, -0.5), weapon=True),
        Drop(4001, 1, 12, 0.5, (3, -0.25, -0.5), dropped=False),
        Drop(4002, 1, 13, 0.75, (5, -0.25, -0.5), stack_present=False),
    ))
    switches = (True,) * len(CATEGORIES)
    first = sample.frame(0, 0, switches)
    assert len(first) == 1, revision
    initial = Counter(sample.bridge_calls)
    assert initial == Counter({
        "player_age": 1, "dropped": 3, "stack": 2, "x": 1, "y": 1, "z": 1,
        "prototype": 1, "id": 1, "weapon": 1, "bounds": 1, "minimum": 1, "maximum": 1,
        "amount": 1, "age": 1, "phase": 1, "previous_x": 1, "previous_y": 1, "previous_z": 1,
    }), initial
    assert sample.frame(0, 65536, (False,) * len(CATEGORIES)) == first
    assert sample.bridge_calls == ["player_age"]
    replacement = sample.player + 0x400
    sample.put("2Q", replacement, sample.entity_table, replacement)
    sample.put("Q", sample.context + 0x100, replacement)
    sample.put("Q", sample.context + 0x10, sample.context + 0x110)
    sample.put("Q", sample.context + 0x110, sample.objects)
    assert sample.frame(0, 65536, (False,) * len(CATEGORIES)) == first
    assert sample.bridge_calls == ["player_age"]
    assert sample.frame(-1, 0, switches) == first
    assert sample.bridge_calls == ["player_age", "phase", "stack"], sample.bridge_calls
    assert sample.get("i", sample.hud + 0xC0) == (-1,)
    for value in (0, 1, 0xFF):
        sample.put("B", sample.config + 0x460, value)
        sample.run(0x9CE70)
        assert sample.get("B", sample.hud + 0x84) == (value,)


def check_player_age_cache(sample):
    sample.load((Drop(4000, 2, 11, 0.125, (1, -0.25, -0.5)),))
    switches = (True,) * len(CATEGORIES)
    disabled = (False,) * len(CATEGORIES)
    first = sample.frame(0, 0, switches)

    sample.run(0x30E70, receiver=sample.guest_frame)
    assert sample.frame(1, 0, disabled, stage2_changed=False) == first
    assert not sample.bridge_calls and sample.get("i", sample.hud + 0xC0) == (0,)
    assert not sample.frame(1, 0, disabled)
    assert sample.bridge_calls == ["player_age"] and sample.get("i", sample.hud + 0xC0) == (1,)

    assert sample.frame(-1, 0, switches) == first
    assert sample.frame(-1, 0, switches, stage2_changed=False) == first
    assert sample.bridge_calls == ["player_age"]
    assert not sample.frame(2, 0, disabled, stage2_changed=False)
    assert sample.bridge_calls == ["player_age"] and sample.get("i", sample.hud + 0xC0) == (2,)


def check_entity_cache(sample):
    drop = Drop(4000, -1, -1, 0.125, (1, 2, 3), weapon=True)
    changed = replace(drop, item_id=4001, amount=4, age=15, phase=0.25, position=(4, 5, 6))
    switches = (True,) * len(CATEGORIES)
    sample.load((drop,))

    def collect(age):
        record, = sample.frame(age, 0, switches)
        values = struct.unpack(RECORD, record)
        return values[:3], values[6:9], values[12:14], values[16:18]

    assert collect(10) == (drop.minimum(), drop.position, (-1, drop.phase), (drop.item_id, -1))
    sample.change_drop(0, changed)
    minimum = tuple(value - 0.0375 for value in drop.minimum())
    assert collect(11) == (minimum, drop.position, (changed.age, changed.phase), (drop.item_id, changed.amount))
    assert sample.bridge_calls == ["player_age", "amount", "age", "phase"], sample.bridge_calls
    changed = replace(changed, age=18, phase=0.5)
    sample.change_drop(0, changed)
    sample.clear_derived()
    assert sample.get("2Q", sample.entities + 0x48) == (0, 0)
    assert sample.get("2Q", sample.entities + 0x58) == (0, 0)
    assert sample.get("i", sample.entities + 0xD4) == (15,)
    assert sample.get("B", sample.entities + 0x197) == (1,)
    minimum = tuple(value - 0.0375 for value in changed.minimum())
    assert collect(12) == (minimum, drop.position, (15, changed.phase), (changed.item_id, changed.amount))
    assert Counter(sample.bridge_calls) == Counter(("player_age", "stack", "prototype", "id", "weapon",
                                                    "bounds", "minimum", "maximum", "amount", "phase"))
    sample.load((changed,))
    assert collect(13) == (minimum, changed.position, (changed.age, changed.phase),
                           (changed.item_id, changed.amount))


def check_box_corner_cache(sample):
    drop = Drop(4000, 1, 10, 0.125, (-0.875, 2, 3))
    changed = replace(drop, position=(4, 5, 6))
    switches = (True,) * len(CATEGORIES)
    sample.load((drop,))
    first, = sample.frame(10, 0, switches)
    assert struct.unpack(RECORD, first)[:6] == (*drop.minimum(), *drop.maximum())

    sample.change_drop(0, changed)
    second, = sample.frame(11, 0, switches)
    assert struct.unpack(RECORD, second)[:6] == (*changed.minimum(), *drop.maximum())
    assert sample.bridge_calls == ["player_age", "minimum", "phase"], sample.bridge_calls


def check_range_bridge_calls(sample):
    nearby = Drop(4000, 1, 10, 0.125, (1, 0, 0))
    distant = Drop(4001, 1, 10, 0.125, (20, 0, 0))
    switches = (True,) * len(CATEGORIES)
    sample.load((nearby,))
    expected = sample.frame(1, 0, switches)
    nearby_calls = sample.bridge_calls[:]

    sample.load((nearby, distant))
    assert sample.frame(2, 2, switches) == expected
    assert sample.bridge_calls == [*nearby_calls, "dropped", "stack", "x", "y", "z"], sample.bridge_calls

    sample.load((nearby, distant))
    assert len(sample.frame(3, 0, switches)) == 2


def check_category_bridge_calls(sample, revision):
    cases = (
        (Drop(MATERIAL_IDS[revision][0], 1, 10, 0.125, (1, 0, 0), weapon=True), 0, []),
        (Drop(4000, 1, 10, 0.125, (1, 0, 0), weapon=True), 5, ["weapon"]),
        (Drop(4001, 1, 10, 0.125, (1, 0, 0)), 6, ["weapon", "bow"]),
    )
    initial_calls = ["player_age", "dropped", "stack", "x", "y", "z", "prototype", "id"]
    for age, (drop, disabled_category, type_calls) in enumerate(cases, 1):
        sample.load((drop,))
        switches = tuple(index != disabled_category for index in range(len(CATEGORIES)))
        assert not sample.frame(age, 0, switches)
        assert sample.bridge_calls == initial_calls + type_calls, sample.bridge_calls


def check_registry_retries(sample, revision):
    emerald = MATERIAL_IDS[revision][1]
    drop = Drop(emerald, 1, 10, 0.125, (1, 0, 0))
    cases = (
        (1, 1, 2, [(emerald, 0xff00ff00)]),
        (2, 6, 3, [(emerald, 0xffffc1bf)]),
        (5, 6, 6, [(emerald, 0xffffc1bf)]),
        (5, 1, 5, []),
        (6, 6, 6, [(-1, 0xffffc1bf)]),
    )
    for age, (unavailable, enabled, id_calls, expected) in enumerate(cases, 1):
        sample.load((drop,))
        sample.id_results = [-1] * unavailable
        switches = tuple(index == enabled for index in range(len(CATEGORIES)))
        records = [struct.unpack(RECORD, row) for row in sample.frame(age, 0, switches)]
        assert [(row[16], row[21]) for row in records] == expected
        assert sample.bridge_calls.count("id") == id_calls and not sample.id_results
        if id_calls == 6:
            assert sample.bridge_calls[-2:] == ["previous_z", "id"], sample.bridge_calls
        if not expected:
            assert "bounds" not in sample.bridge_calls, sample.bridge_calls


def packed_record(line):
    item_id, amount, argb, weight, *components = line.split()
    values = list(map(float.fromhex, components))
    return struct.pack(RECORD, *values[:16], int(item_id), int(amount), *values[16:], int(argb), int(weight))


def compare_frames(sample, revision, executable):
    inputs = []
    frames = []

    def frame(age, range_setting, drops, enabled=(True,) * len(CATEGORIES), origin=(0, 0, 0)):
        sample.load(drops)
        frames.append(sample.frame(age, range_setting, enabled, origin))
        valid = [drop for drop in drops if drop.dropped and drop.stack_present]
        fields = [age, revision, range_setting, len(valid), *origin]
        for flag, rgb in zip(enabled, COLORS):
            fields.extend((int(flag), *rgb))
        for drop in valid:
            fields.extend(drop.fields())
        inputs.append(" ".join(map(str, fields)))

    materials = MATERIAL_IDS[revision]
    drops = [
        Drop(item_id, index, 20 + index, (index - 3) / 32, (index, 0, 0), weapon=True)
        for index, item_id in enumerate(materials)
    ] + [
        Drop(1, 79, 9000, 0.125, (0, 1, 0), weapon=True),
        Drop(2, 3, -169, 2.5, (0, 4, 0), bow=True),
        Drop(3, -2, 1, -2.25, (0, 4.125, 0)),
        Drop(4, 1, 2**31 - 1, 0, (0, 1e4, 0)),
        Drop(5, 1, 1, 0, (0, 0, 0), dropped=False),
        Drop(6, 1, 1, 0, (0, 0, 0), stack_present=False),
    ]
    frame(1, 0, drops)
    assert len(frames[-1]) == 9
    frame(1, 0, [])
    assert frames[-1] == frames[-2]
    for index in range(len(CATEGORIES)):
        frame(2 + index, 0, drops, tuple(index != offset for offset in range(len(CATEGORIES))))
    for index, distance in enumerate((2, -2, 1, -1, 0, 65536, 46341, -(1 << 31))):
        frame(30 + index, distance, drops)
    assert frames[-8] == frames[-7] and len(frames[-8]) == 7
    frame(0, 2, drops, origin=(0, 4.125, 0))
    frame(-2, 0, [])
    frame(-1, 0, list(reversed(drops)))
    assert frames[-1] == list(reversed(frames[0]))
    if executable is not None:
        process = subprocess.run([executable.resolve()], input="\n".join(inputs) + "\n", text=True,
                                 capture_output=True, check=True)
        output = iter(process.stdout.splitlines())
        for index, expected in enumerate(frames):
            count = int(next(output))
            actual = [packed_record(next(output)) for _ in range(count)]
            assert actual == expected, (revision, index, actual, expected)
        assert next(output, None) is None
    return len(frames), sum(map(len, frames))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--trace", type=Path)
    args = parser.parse_args()
    for image, revision in zip(args.images, MATERIAL_IDS):
        data = image.read_bytes()
        check_guest_calls(CollectionSample(data, revision), revision)
        check_player_age_cache(CollectionSample(data, revision))
        check_entity_cache(CollectionSample(data, revision))
        check_box_corner_cache(CollectionSample(data, revision))
        check_range_bridge_calls(CollectionSample(data, revision))
        check_category_bridge_calls(CollectionSample(data, revision), revision)
        check_registry_retries(CollectionSample(data, revision), revision)
        frames, records = compare_frames(CollectionSample(data, revision), revision, args.trace)
        print(f"{image.parent}: {frames} collection frames, {records} records, cache calls and five ID retry cases")


if __name__ == "__main__":
    main()
