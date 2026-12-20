"""Replay and compare the phase-17 equipment calls and binary type-2 glyph batches."""

import argparse
import math
import struct
import sys
from dataclasses import dataclass, replace
from itertools import product
from pathlib import Path
import random
import subprocess
from unittest.mock import patch

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_INVALID, UC_MEM_READ_UNMAPPED, UcError
from unicorn.x86_const import (
    UC_X86_REG_EFLAGS, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8,
    UC_X86_REG_R9, UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM6,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import bits
from tests.visual.name_tags_sample import Image, Record, Settings, TagSample
from tests.visual.notifications_queue_differential import QueueSample
import tests.visual.item_esp_shaders_sample as shader_replay


@dataclass(frozen=True)
class Item:
    glyph: int
    argb: int = 0xc07fd62c
    levels: tuple = (-1, 2, 3, 4, 5, 6, 7, 8)
    count: int = 7

    def inputs(self):
        return (self.glyph, self.argb, self.count, *self.levels)


@dataclass(frozen=True)
class Case:
    items: tuple
    armor: bool = True
    held: bool = True
    annotations: bool = True
    templates: int = 255
    settings: Settings = Settings()
    record: Record = Record()

    def inputs(self):
        s, r = self.settings, self.record
        flags = sum(int(state) << bit for bit, state in enumerate((
            s.enabled, s.legacy_host_text, s.show_health, s.show_distance, s.fixed_scale, s.show_invisible,
            s.exclusions_enabled, s.hide_excluded, r.ready, r.sneaking, r.scoreboard, r.invisible, r.excluded,
            r.has_score, self.armor, self.held, self.annotations,
        )))
        widths = (r.widths[0], *r.widths[4:])
        values = [flags, self.templates, s.version, s.limit, r.squared_range, *map(bits, widths)]
        for item in self.items:
            values.extend((-1,) if item is None else item.inputs())
        return " ".join(map(str, values)) + "\n"


class EquipmentSample(TagSample):
    item_table = TagSample.memory + 0x6000
    format_table = TagSample.memory + 0x6200
    glyph_buffer = TagSample.memory + 0x6800
    armor_bridge = TagSample.memory + 0x7600
    item_bridge = TagSample.memory + 0x7680
    bridge_functions = TagSample.memory + 0x7700
    armor_result = TagSample.memory + 0x7800

    def __init__(self, image):
        super().__init__(image)
        self.put("B", self.font_type2 + 0x12898, 1)
        self.put("B", self.font_type2 + 0x128a8, 1)
        self.put("3Q", self.font_type2 + 0x12920, self.glyph_buffer, self.glyph_buffer, self.glyph_buffer + 0xe00)
        self.put("Q", self.base + 0x49e588, self.memory + 0x20)
        self.stub(self.memory + 0x20, self.format)
        self.stub(self.base + 0x3afb0, self.armor_material)
        self.stub(self.base + 0xa5360, self.armor_dye)
        self.put("Q", self.armor_bridge, self.item_bridge)
        self.put("Q", self.armor_bridge + 0x28, self.item_bridge)
        self.put("Q", self.item_bridge, self.bridge_functions)
        self.put("B", self.item_bridge + 0x52, 1)
        self.put("Q", self.bridge_functions + 0x18, self.memory + 0x30)
        self.stub(self.memory + 0x30, self.armor_level)
        for before, after in ((0xa2666, 0xa266d), (0xa2a4a, 0xa2a51)):
            self.cpu.hook_add(UC_HOOK_CODE, self.icon_begin, begin=self.base + before, end=self.base + before)
            self.cpu.hook_add(UC_HOOK_CODE, self.icon_end, begin=self.base + after, end=self.base + after)

    def check_resources(self, image):
        self.result(UC_X86_REG_EFLAGS, 0x202)
        faults = []

        def invalid(cpu, access, address, size, *_):
            faults.append((cpu.reg_read(UC_X86_REG_RIP) - self.base, access, address, size))
            return False

        hook = self.cpu.hook_add(UC_HOOK_MEM_INVALID, invalid)
        external, = image.unpack("Q", 0x4e77c8)
        resolver = image.unpack("Q", 0x822968)[0] - self.base
        for resource in (0x467395, 0x467399, 0x46739d, 0x4673a1, 0x4673a5, 0x4673aa, 0x4673af):
            faults.clear()
            try:
                self.call(resolver, self.base + resource, budget=500000)
            except UcError:
                assert faults == [(0xacc154, UC_MEM_READ_UNMAPPED, external, 8)], (hex(resource), faults)
            else:
                raise AssertionError(f"resource {resource:#x} did not reach the capture boundary")
        atlas_descriptors, = image.unpack("Q", 0x49ec78)
        for entry, site, offset in ((0xe020, 0xe05c, 0x28), (0xde00, 0xde18, 0x30)):
            faults.clear()
            try:
                self.call(entry, self.font_type2)
            except UcError:
                assert faults == [(site, UC_MEM_READ_UNMAPPED, atlas_descriptors + offset, 8)], faults
            else:
                raise AssertionError(f"type-2 texture routine {entry:#x} did not reach the capture boundary")
        self.cpu.hook_del(hook)

    def stage_record(self, index, record):
        super().stage_record(index, record)
        for slot, item in enumerate(self.case.items):
            if item is not None:
                address = self.item_table + slot * 0x30
                self.put("B3xI9i", address, item.glyph, item.argb, *item.levels, item.count)
                self.put("Q", self.records + 0x100 * index + 0x10 * (slot + 1), address)

    def format(self):
        address, size, template, arguments = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        assert size == 6 and self.format_table <= template < self.format_table + 8
        assert self.pending_annotation is None and not self.name_started
        self.pending_annotation = template - self.format_table, self.get("i", arguments)[0]
        self.cpu.mem_write(address, b"test\0")
        self.result(UC_X86_REG_RAX, 4)

    def record_line(self):
        if self.pending_annotation is None:
            self.name_started = True
            super().record_line()
            return
        font, current, previous, offset, stack = self.registers(
            UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP)
        text, size, argb, scoreboard, height, sneaking = self.get("Qf4xQB7xI4xB", stack + 0x28)
        assert font == self.type0 and size == 3.5 and self.get("I", argb) == (0xffffffff,)
        assert self.get("H", font + 0x1299f) == (0x100,)
        rich, formatted = self.get("2B", font + 0x1299c)
        assert formatted == 1 and self.get("I", font + 0x129a8) == (bits(0.15),)
        assert bytes(self.cpu.mem_read(text, 5)) == b"test\0"
        self.commands.extend(("A", *self.pending_annotation, rich, scoreboard, sneaking,
                              self.get("B", font + 0x129b0)[0], height,
                              *self.get("3Q", current), *self.get("3Q", previous), *self.get("2Q", offset)))
        self.pending_annotation = None

    def icon_begin(self, *_):
        assert not self.name_started and self.pending_annotation is None
        font, sp = self.registers(UC_X86_REG_RCX, UC_X86_REG_RSP)
        item, size, argb = self.get("Qf4xQ", sp + 0x20)
        assert font == self.font_type2 and size == 8.0
        outline = self.get("B", font + 0x129a0)[0]
        glint = int(self.get("f", font + 0x129a4)[0])
        assert self.get("I", font + 0x129a8) == (bits(0.006),)
        self.commands.extend(("I", self.get("B", item)[0], self.get("I", argb)[0], outline, glint))
        self.start = self.get("Q", font + 0x12928)[0]

    def icon_end(self, *_):
        end = self.get("Q", self.font_type2 + 0x12928)[0]
        assert (end - self.start) in (0, 112, 224)
        self.commands.extend(((end - self.start) // 112, *self.get(f"{(end - self.start) // 4}I", self.start)))

    def run_case(self, case):
        self.case = case
        self.commands = []
        self.pending_annotation = None
        self.name_started = False
        self.put("Q", self.font_type2 + 0x12928, self.glyph_buffer)
        self.put("3B", self.config + 0x25d, case.armor, case.held, case.annotations)
        for index, offset in enumerate((0x138, 0x148, 0x158, 0x1a8, 0x188, 0x198, 0x168, 0x178)):
            token = self.format_table + index if case.templates & (1 << index) else 0
            self.put("Q", self.text_module + offset, self.format_table + 0x10 + index * 0x10)
            self.put("Q", self.format_table + 0x18 + index * 0x10, token)
        self.run(case.settings, [case.record])
        assert self.pending_annotation is None
        return list(map(str, self.commands))

    def armor_material(self):
        self.result(UC_X86_REG_RAX, self.material)

    def armor_dye(self):
        self.result(UC_X86_REG_RAX, self.dye)

    def armor_level(self):
        number, = self.registers(UC_X86_REG_R8)
        self.result(UC_X86_REG_RAX, self.armor_levels[number])

    def build_armor(self, slot, material, dye, level_0, level_34):
        self.material, self.dye = material, dye
        self.armor_levels = {0: level_0, 34: level_34}
        self.put("Q", self.armor_result + 0x10, self.armor_bridge)
        self.call(0xa3d30, self.armor_result, r8=self.armor_result + 0x10, r9=slot)
        item, = self.get("Q", self.armor_result)
        return self.get("B3xI9i", item) if item else ()


def cases():
    assets = (Item(0x15), Item(0, 0x9abcdeef, (7, 0, 0, 0, 0, 0, 0, -2), 1), None, Item(0x16))
    held = Item(2)
    for armor, show_held, annotations, health, distance, score, legacy in product((False, True), repeat=7):
        yield Case((*assets, held), armor, show_held, annotations,
                   settings=Settings(version=15 if legacy else 54, legacy_host_text=legacy,
                                     show_health=health, show_distance=distance), record=Record(has_score=score))
    for width, matches in product((-1.0, 0.0, 8.0, 11.0, 21.0, 37.125, 56.0, 57.0, 110.0,
                                   float("inf"), float("nan")), range(32)):
        items = tuple(Item(5) if matches & (1 << index) else None for index in range(5))
        yield Case(items, settings=Settings(show_health=False, show_distance=False),
                   record=Record(widths=(width, *Record().widths[1:])))
    for glyph, count in product(range(256), (-1, 1)):
        yield Case((None, None, None, None, replace(held, glyph=glyph, count=count)), templates=146)
    for enabled, invisible, excluded, ready, show_invisible, exclusion_enabled, exclusion_hide in product((0, 1), repeat=7):
        yield Case((*assets, held), settings=Settings(enabled=enabled, show_invisible=show_invisible,
                                                      exclusions_enabled=exclusion_enabled, hide_excluded=exclusion_hide),
                   record=Record(invisible=invisible, excluded=excluded, ready=ready))
    for limit, distance in product((0, 1, 5, -5, 46340, 46341, 65536), (-1, 0, 24.9, 25, 25.01, 1000)):
        yield Case((*assets, held), settings=Settings(limit=limit), record=Record(squared_range=distance))
    rng = random.Random(0xa2666)
    for _ in range(100):
        yield Case(tuple(Item(rng.randrange(256), rng.randrange(1 << 32),
                              tuple(rng.randrange(-5, 10) for _ in range(8)), rng.randrange(9))
                         if rng.randrange(2) else None for _ in range(5)), templates=rng.randrange(256),
                   settings=Settings(version=rng.choice((15, 36, 37, 54)), fixed_scale=rng.randrange(2)),
                   record=Record(sneaking=rng.randrange(2), scoreboard=rng.randrange(2)))


def check_armor_amount(image):
    sample = QueueSample(image.data)
    version_address = sample.take(8)
    sample.put("Q", 0x465210, version_address)
    sample.put("i", version_address, 54)
    cases = (
        (math.nextafter(1.0, 0.0), 1, 1),
        (3.5, 3, 2),
        (math.nextafter(4.0, 0.0), 4, 1),
        (math.nextafter(7.0, 0.0), 7, 2),
        (-0.5, 0, 2),
        (math.inf, -(1 << 31), 2),
        (math.nan, -(1 << 31), 2),
    )
    for amount, rating, chest_material in cases:
        amount_bits, = struct.unpack("<Q", struct.pack("<d", amount))
        sample.set(UC_X86_REG_XMM0, amount_bits)
        sample.cpu.emu_start(0x2dbb25, 0x2dbb35, count=8)
        sample.set(UC_X86_REG_XMM0, sample.reg(UC_X86_REG_XMM6))
        sample.cpu.emu_start(0x2dbd8d, 0x2dbd91, count=1)
        actual_rating = sample.reg(UC_X86_REG_RAX) & 0xffffffff
        assert actual_rating == rating & 0xffffffff, (amount, actual_rating, rating)
        sample.put("2I", sample.queue + 0x2c, actual_rating, 2)
        sample.call(0x3afb0, 0, rdx=1)
        assert sample.reg(UC_X86_REG_RAX) & 0xffffffff == chest_material, (amount, chest_material)
    return len(cases)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    comparisons = list(cases())
    trace = subprocess.run([args.executable.resolve()], input="".join(c.inputs() for c in comparisons),
                           capture_output=True, text=True, check=True).stdout.splitlines()
    assert len(trace) == len(comparisons)
    armor_cases = list(product(range(6), (-1, *range(8)), (0, 0x62a4f0), (-1, 0, 5), (-1, 0, 2)))
    armor_trace = subprocess.run([args.executable.resolve(), "armor"],
                                 input="".join(" ".join(map(str, case)) + "\n" for case in armor_cases),
                                 capture_output=True, text=True, check=True).stdout.splitlines()
    assert len(armor_trace) == len(armor_cases)
    programs = []
    for path in args.images:
        image = Image(path)
        sample = EquipmentSample(image)
        sample.check_resources(image)
        counts = [0, 0]
        for index, (case, actual) in enumerate(zip(comparisons, trace, strict=True)):
            expected = sample.run_case(case)
            assert actual.split() == expected, (path, index, case, actual, expected)
            counts[0] += expected.count("I")
            counts[1] += expected.count("A")
        for armor_case, actual in zip(armor_cases, armor_trace, strict=True):
            expected = sample.build_armor(*armor_case)
            assert tuple(map(int, actual.split())) == expected, (path, armor_case, actual, expected)
        print(f"{path}: {len(comparisons)} cases, {counts[0]} icon calls and {counts[1]} annotation calls match")
        print(f"{path}: {len(armor_cases)} armor records match")
        print(f"{path}: {check_armor_amount(image)} modern armor amount conversions and material selections match")
        with patch.object(shader_replay, "PROGRAMS", {0x39b369: (b"glintTexture", b"waveOffset")}):
            programs.append(shader_replay.capture(image)[0x39b369])
    assert programs[0] == programs[1]
    print("Both images supply the same type-2 world icon and glint shader sources")


if __name__ == "__main__":
    main()
