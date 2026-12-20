"""Replay stage 16 player boxes, health bars, and equipment in both memory images."""

import argparse
from dataclasses import dataclass, replace
from itertools import product
from pathlib import Path
import random
import struct
import subprocess
import sys

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_RSP, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import bits
from tests.visual.hud_stage16_size_sample import RenderTargetsSample
from tests.visual.name_tags_equipment_sample import Item
from tests.visual.name_tags_sample import Image, TagSample


IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
PERSPECTIVE = (0.8, 0, 0, 0, 0, 1.63, 0, 0, 0, 0, -1.0078125, -1, 0, 0, -0.25, 0)
ORTHOGRAPHIC = (0.5, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, 1)
TEMPLATE_OFFSETS = (0x1c8, 0x1d8, 0x1e8, 0x238, 0x218, 0x228, 0x1f8, 0x208)
BOX_DRAW_RETURNS = (0xab500, 0xab64c)
HEALTH_DRAW_RETURNS = (0xab823, 0xab8fb, 0xab9ae)
BLACK_RGB = (0.0, 0.0, 0.0)


def canonical_float_bits(value):
    return 0x7fc00000 if (value & 0x7fffffff) > 0x7f800000 else value


@dataclass(frozen=True)
class Box:
    mode: int = 0
    outline_width: float = 1.375
    fixed_rgb: tuple | None = (0.125, 0.25, 0.5)
    roster_rgb: tuple | None = (0.875, 0.125, 0.375)
    teammate_rgb: tuple | None = (0.25, 0.75, 0.5)
    associated_rgb: tuple = (0.0625, 0.625, 0.125)

    def trace_input(self):
        values = [self.mode, bits(self.outline_width)]
        for color in (self.fixed_rgb, self.roster_rgb, self.teammate_rgb):
            values.extend((int(color is not None), *map(bits, color or ())))
        return (*values, *map(bits, self.associated_rgb))


@dataclass(frozen=True)
class Case:
    items: tuple = (Item(0x1d), None, Item(0x15), Item(0x19), Item(0x22))
    width: float = 960.0
    height: float = 540.0
    position: tuple = (1.125, 0.25, -17.0)
    previous: tuple = (1.0, 0.375, -16.0)
    model_view: tuple = IDENTITY
    projection: tuple = PERSPECTIVE
    eye: float = 1.625
    partial: float = 0.375
    limit: int = 0
    invisible: bool = False
    excluded: bool = False
    teammate: bool = False
    roster: bool = False
    associated: bool = False
    dynamic_rgb: tuple = (0.0625, 0.375, 0.875)
    sneaking: bool = False
    show_invisible: bool = False
    armor: bool = True
    held: bool = True
    annotations: bool = True
    health: bool = False
    health_values: tuple | None = (10.0, 20.0, 0.0)
    health_rounding: float = 0.0
    box: Box | None = None
    templates: int = 255
    version: int = 0

    def trace_input(self, version):
        flags = (self.show_invisible, self.armor, self.held, self.annotations, self.health)
        player_flags = (self.sneaking, self.invisible, self.excluded, self.teammate, self.roster, self.associated)
        box_input = self.box.trace_input() if self.box is not None else ()
        values = [self.version or version, self.width, self.height, self.partial, self.eye, 1,
                  self.limit, *map(int, flags), self.templates, *map(int, player_flags),
                  int(self.health_values is not None), bits(self.health_rounding), *map(bits, self.health_values or ()),
                  *map(bits, self.dynamic_rgb), int(self.box is not None), *box_input,
                  *self.position, *self.previous, *self.model_view, *self.projection]
        for item in self.items:
            values.extend((-1,) if item is None else item.inputs())
        return " ".join(map(str, values)) + "\n"


class ScreenEquipmentSample(TagSample):
    equipment_items = TagSample.memory + 0x6000
    formats = TagSample.memory + 0x6200
    format_pointers = TagSample.memory + 0x6300
    frame = TagSample.memory + 0x6800
    drawing = TagSample.memory + 0x6a00
    references = TagSample.memory + 0x6e00
    queue = TagSample.memory + 0x7000
    rectangle_queue = TagSample.memory + 0x7300
    rectangle_size = 0x7c

    def __init__(self, image):
        super().__init__(image)
        for rva in (0xe1400, 0xe1560, 0xe1600):
            self.stub(self.base + rva, lambda: None)
        self.stub(self.base + 0xdc210, self.submit_rectangles)
        self.stub(self.base + 0x195a0, self.annotation)
        self.put("Q", self.base + 0x49e588, self.memory + 0x20)
        self.stub(self.memory + 0x20, self.format)
        self.put("B", self.font_type2 + 0x12898, 1)
        self.put("Q", self.references, self.references)
        for field in (0x10, 0x18, 0x28):
            self.put("Q", self.frame + field, self.references)
        self.put("2Q", self.module + 0x258, self.records, self.records + 0x100)
        self.cpu.hook_add(UC_HOOK_CODE, self.measurement, begin=self.base + 0xaba5c, end=self.base + 0xaba5c)
        self.cpu.hook_add(UC_HOOK_CODE, self.rectangle, begin=self.base + 0xdbe20, end=self.base + 0xdbe20)
        for begin, end in ((0xabb8b, 0xabb8e), (0xabe50, 0xabe53)):
            self.cpu.hook_add(UC_HOOK_CODE, self.icon_begin, begin=self.base + begin, end=self.base + begin)
            self.cpu.hook_add(UC_HOOK_CODE, self.icon_end, begin=self.base + end, end=self.base + end)

    def measurement(self, *_):
        self.bounds_accepted = True

    def rectangle(self, *_):
        ctx, sp, x, y, width = self.registers(
            UC_X86_REG_RCX, UC_X86_REG_RSP, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3)
        caller = self.get("Q", sp)[0] - self.base
        assert ctx == self.drawing and caller in BOX_DRAW_RETURNS + HEALTH_DRAW_RETURNS
        assert not self.bounds_accepted
        self.rectangle_calls.append(caller)
        height, radii, fill, outline = self.get("I4x3Q", sp + 0x28)
        self.rectangles.append(tuple(map(canonical_float_bits, (
            x & 0xffffffff, y & 0xffffffff, width & 0xffffffff, height,
            *self.get("4I", radii), *self.get("4I", fill), *self.get("5I", outline)))))

    def submit_rectangles(self):
        ctx, = self.registers(UC_X86_REG_RCX)
        assert ctx == self.drawing
        begin, end = self.get("2Q", ctx + 0x100)
        assert begin == self.rectangle_queue
        assert 0 <= end - begin <= len(self.rectangles) * self.rectangle_size
        assert (end - begin) % self.rectangle_size == 0
        self.packed_rectangles = tuple(tuple(map(canonical_float_bits, self.get("31I", address)))
                                       for address in range(begin, end, self.rectangle_size))

    def icon_begin(self, *_):
        self.submitted_icon = True
        glyph_ptr, x, sp = self.registers(UC_X86_REG_R8, UC_X86_REG_XMM3, UC_X86_REG_RSP)
        y, size, argb = self.get("I4xI4xQ", sp + 0x20)
        argb, = self.get("I", argb)
        glyph, = self.get("B", glyph_ptr)
        glint, = self.get("f", self.font_type2 + 0x129a4)
        assert glint in (0.0, 1.0)
        self.pending_icon = glyph, argb, int(glint), x & 0xffffffff, y, size
        self.icon_queue_start, = self.get("Q", self.font_type2 + 0x12978)

    def icon_end(self, *_):
        glyph, argb, glint, x, y, size = self.pending_icon
        current, = self.get("Q", self.font_type2 + 0x12978)
        if glyph == 0:
            assert current == self.icon_queue_start
            return
        assert current == self.icon_queue_start + 0x24
        packed_x, packed_y, r, g, b, a, scale, index, packed_glint = self.get("2I5fif", self.icon_queue_start)
        assert (packed_x, packed_y, index & 255, packed_glint) == (x, y, glyph, glint)
        channels = tuple(((argb >> shift) & 255) / 255.0 for shift in (24, 16, 8, 0))
        assert tuple(map(bits, (a, r, g, b))) == tuple(map(bits, channels))
        normalized, = self.get("f", self.font_type2 + 0x12880)
        assert bits(scale) == bits(struct.unpack("<f", struct.pack("<I", size))[0] / normalized)
        self.icons.append(self.pending_icon)

    def format(self):
        address, size, template, arguments = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        assert size == 6 and self.formats <= template < self.formats + 8 and self.pending_note is None
        self.pending_note = template - self.formats, self.get("i", arguments)[0]
        self.cpu.mem_write(address, b"test\0")
        self.result(UC_X86_REG_RAX, 4)

    def annotation(self):
        font, ctx, text, x, sp = self.registers(
            UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_XMM3, UC_X86_REG_RSP)
        assert font == self.type0 and ctx == self.drawing
        assert self.get("H", font + 0x1299f) == (0x100,)
        assert self.get("I", font + 0x129a8) == (bits(0.15),)
        assert bytes(self.cpu.mem_read(text, 5)) == b"test\0"
        y, size, argb = self.get("I4xI4xQ", sp + 0x28)
        assert self.get("I", argb) == (0xffffffff,) and self.pending_note is not None
        self.annotations.append((*self.pending_note, 0xffffffff, x & 0xffffffff, y, size))
        self.pending_note = None

    def replay(self, case):
        self.bounds_accepted = False
        self.submitted_icon = False
        self.pending_note = None
        self.icons, self.annotations, self.rectangles, self.rectangle_calls = [], [], [], []
        self.packed_rectangles = ()
        self.put("Q", self.font_type2 + 0x12978, self.queue)
        self.put("Q", self.font_type2 + 0x12980, self.queue + 0x300)
        self.put("H", self.type0 + 0x1299f, 1)
        self.put("I", self.type0 + 0x129a8, 0)
        self.put("i", self.base + 0x49e208, case.version or self.image_version)
        self.put("B", self.config + 0x264, 1)
        self.put("iB", self.config + 0x26c, case.limit, case.show_invisible)
        box = case.box or Box(mode=1)
        self.put("B2xiB", self.config + 0x271, case.box is not None, box.mode, box.fixed_rgb is not None)
        self.put("5f", self.config + 0x27c, *(box.fixed_rgb or BLACK_RGB), case.health_rounding, box.outline_width)
        self.put("3f", self.config + 0x688, *box.associated_rgb)
        self.put("B2x3f", self.config + 0x695, box.roster_rgb is not None, *(box.roster_rgb or BLACK_RGB))
        self.put("B1x3f", self.config + 0x6aa, box.teammate_rgb is not None, *(box.teammate_rgb or BLACK_RGB))
        self.put("BxBBB", self.config + 0x290, case.health, case.armor, case.held, case.annotations)
        view = (case.width * 0.5, case.height * 0.5)
        self.put("4f", self.drawing + 0x248, *view, case.width, case.height)
        self.put("3Q", self.drawing + 0x100, self.rectangle_queue, self.rectangle_queue,
                 self.rectangle_queue + 5 * self.rectangle_size)
        self.put("f", self.drawing + 0x128, case.eye)
        self.put("f", self.frame + 0x58, case.partial)
        self.put("32d", self.module + 0x98, *case.model_view, *case.projection)
        self.put("3f", self.records + 0x60, *case.dynamic_rgb)
        self.put("6d", self.records + 0x70, *case.position, *case.previous)
        self.put("B", self.records + 0xec, case.sneaking)
        self.put("5B", self.records + 0xf1, case.excluded, case.teammate, case.roster, case.associated, case.invisible)
        self.put("3f", self.records + 0xdc, *case.health_values)
        for slot, item in enumerate(case.items):
            address = 0
            if item is not None:
                address = self.equipment_items + slot * 0x30
                self.put("B3xI9i", address, item.glyph, item.argb, *item.levels, item.count)
            self.put("Q", self.records + 0x10 * (slot + 1), address)
        for index, field in enumerate(TEMPLATE_OFFSETS):
            pointer = self.format_pointers + index * 0x10
            self.put("Q", self.module + field, pointer)
            self.put("Q", pointer + 8, self.formats + index if case.templates & (1 << index) else 0)
        self.call(0xaa4e0, self.module, self.frame, self.drawing, budget=200000)
        style = self.get("H", self.type0 + 0x1299f) == (0x100,)
        assert self.get("I", self.type0 + 0x129a8) == (bits(0.15 if style else 0.0),)
        if not self.bounds_accepted:
            assert not (style or self.submitted_icon or self.icons or self.annotations or self.rectangles)
            return (0,)
        assert self.rectangle_calls == sorted(self.rectangle_calls)
        draws = (*self.icons, *self.annotations, *self.rectangles, *self.packed_rectangles)
        return (1, int(style), len(self.icons), len(self.annotations), len(self.rectangles),
                len(self.packed_rectangles), int(self.submitted_icon), *(value for draw in draws for value in draw))


class ScreenRectangleRasterSample(ScreenEquipmentSample):
    def stub(self, address, callback):
        if address - self.base not in (0xe1400, 0xe1560, 0xe1600, 0xdc210):
            super().stub(address, callback)

    def verify(self):
        commands = []
        clip_box = (3, 4, 81, 110)
        scissor = (False, clip_box)
        cull_face, line_smooth = 0xb44, 0xb20
        raster_caps = (0xb71, cull_face, 0xb90, line_smooth)
        active_caps = {}
        depth_write = False

        def raster():
            return (*[active_caps[cap] for cap in raster_caps], depth_write, scissor)

        def record(operation, values):
            nonlocal scissor, depth_write
            if operation == "scissor":
                scissor = (scissor[0], values)
            elif operation in ("enable", "disable"):
                active_caps[values[0]] = operation == "enable"
                if values == (0xc11,):
                    scissor = (operation == "enable", scissor[1])
            elif operation == "depth write":
                depth_write = bool(values[0])
            commands.append((operation, *values))

        state = self.drawing + 0x130
        slots = (
            ((0x48d620, 0x10c9090), "enable", (UC_X86_REG_RCX,)),
            ((0x48d600, 0x10c9070), "disable", (UC_X86_REG_RCX,)),
            ((0x48d5f8, 0x10c9068), "depth write", (UC_X86_REG_RCX,)),
            ((0x48d5f0, 0x10c9060), "depth function", (UC_X86_REG_RCX,)),
            ((0x48d6c0, 0x10c9130), "stencil function", (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)),
            ((0x48d6c8, 0x10c9138), "stencil mask", (UC_X86_REG_RCX,)),
            ((0x48d6d0, 0x10c9140), "stencil operation", (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)),
            ((0x48d5a0,), "factors", (UC_X86_REG_RCX, UC_X86_REG_RDX)),
            ((0x48d6b8,), "shade", (UC_X86_REG_RCX,)),
            ((0x48d6b0,), "scissor", (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)),
        )
        for index, (aliases, operation, registers) in enumerate(slots):
            callback = self.memory + 0xa000 + index * 0x10
            for slot in aliases:
                self.put("Q", self.base + slot, callback)
            self.stub(callback, lambda op=operation, args=registers: record(op, tuple(self.registers(*args))))

        programs, rectangle, mesh, matrix, matrices, gl = (self.memory + offset for offset in
                                                           (0xb000, 0xb200, 0xb400, 0xb600, 0xb800, 0xba00))
        draw_entry = self.memory + 0xa100
        self.put("Q", programs + 0xa8, rectangle)
        self.put("Q", self.base + 0x4a4e80, mesh)
        self.put("Q", self.base + 0x4a4e70, gl)
        self.put("Q", gl + 0x70, draw_entry)
        self.put("Q", matrices, matrix)
        self.put("Q", self.drawing + 8, matrices)
        self.put("Q", self.drawing + 0x28, 1)
        self.stub(self.base + 0x30e910, lambda: self.result(UC_X86_REG_RAX, programs))
        for rva in (0x30db30, 0x30da70, 0xd7e00, 0xd7d00, 0xd7d40):
            self.stub(self.base + rva, lambda: None)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.submit_rectangles(),
                          begin=self.base + 0xdc210, end=self.base + 0xdc210)

        def draw():
            primitive, indices, index_type, offset, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX,
                UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP)
            assert (primitive, indices, index_type, offset) == (5, 4, 0x1403, 0)
            assert self.get("Q", stack) == (self.base + 0xd7e57,)
            commands.append(("draw", *self.get("i", stack + 0x28), raster()))

        def arrow_entry():
            assert tuple(self.registers(UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)) == (
                self.frame, self.drawing, self.module + 0x258)
            commands.append(("arrow entry", raster()))

        self.stub(draw_entry, draw)
        self.stub(self.base + 0xc42f0, arrow_entry)
        self.put("B", self.config + 0x334, 1)
        self.put("i", self.config + 0x33c, 1)
        default = Case(box=Box(), armor=False, held=False, annotations=False, items=(None,) * 5)
        scenarios = (
            ("box", default, True, True),
            ("empty", default, True, False),
            ("filtered", replace(default, invisible=True), True, False),
            ("equipment only", replace(default, box=None, armor=True), True, False),
            ("annotations only", replace(default, box=None, annotations=True), False, False),
            ("missing host", default, False, False),
        )
        runs = 0
        for values, scenario, version in product(product((False, True), repeat=6), scenarios,
                                                  (self.image_version, 36, 37)):
            depth, cull, stencil, line, depth_write, enabled = values
            description, case, active, renders = scenario
            legacy = version <= 36
            scissor = (enabled, clip_box)
            commands.clear()
            active_caps = dict(zip(raster_caps, values[:4], strict=True))
            self.cpu.mem_write(state, bytes(0x110))
            for index, value in ((2, line), (3, True), (7, depth), (8, cull), (10, stencil)):
                self.put("i", state + 0x2c + index * 4, value)
            self.put("i", state + 0xb0, 1)
            self.put("2I", state + 0x58, 1, 0)
            self.put("I", state + 0x68, 0x204)
            self.put("B", state + 0x70, depth_write)
            self.put("2Q", self.module + 0x258, self.records, self.records + (0 if description == "empty" else 0x100))
            self.put("Q", self.references, 0 if description == "missing host" else self.references)
            self.replay(replace(case, version=version))
            assert self.get("I", state + 0x68) == (0x204,)
            expected = []
            if active:
                if legacy:
                    expected.append(("disable", 0xde1))
                    if line:
                        expected.append(("disable", line_smooth))
                    expected.append(("disable", 0xb50))
                if cull:
                    expected.append(("disable", cull_face))
                expected.extend((("enable", 0xbe2), ("factors", 0x302, 0x303)))
                if legacy:
                    expected.append(("shade", 0x1d01))
            if renders:
                expected.append(("draw", 1, (depth, False, stencil, line and not legacy, depth_write,
                                             (enabled, clip_box))))
            if active and legacy:
                expected.append(("enable", line_smooth))
            expected.append(("arrow entry", (depth, cull and not active, stencil, line or (active and legacy),
                                             depth_write, (enabled, clip_box))))
            assert commands == expected, (self.image_version, version, description, values, commands, expected)
            runs += 1
        return runs


def box_cases(base):
    for mode, health, equipment in product((None, -1, 0, 1, 2, 3), (False, True), (False, True)):
        yield replace(base, box=None if mode is None else Box(mode), health=health, health_values=(12, 20, 4),
                      armor=equipment, held=equipment, health_rounding=0.375)

    box_only = replace(base, armor=False, held=False, health=False, health_rounding=0.375)
    for mode, flags in product((0, 1), product((False, True), repeat=6)):
        roster, teammate, associated, fixed, roster_color, teammate_color = flags
        box = Box(mode)
        yield replace(box_only, roster=roster, teammate=teammate, associated=associated,
                      box=replace(box, fixed_rgb=box.fixed_rgb if fixed else None,
                                  roster_rgb=box.roster_rgb if roster_color else None,
                                  teammate_rgb=box.teammate_rgb if teammate_color else None))

    centered = (0, -1, 0)
    ortho = replace(box_only, version=15, projection=ORTHOGRAPHIC, position=centered, previous=centered)
    for mode, width, outline in product((0, 1), (40, 80, 120, 160, 800, 960), (-1.375, 0.0, 1.375)):
        yield replace(ortho, width=width, box=Box(mode, outline))
    for mode, rounding in product((0, 1), (-0.0, -0.125, float("inf"), float("nan"))):
        yield replace(ortho, box=Box(mode), health_rounding=rounding)
    for mode, position in product((0, 1), ((-2.5, -1, 0), (-2.5001, -1, 0), (2.5, -1, 0), (2.5001, -1, 0),
                                           (0, 2, 0), (0, -4, 0), (0, -1, 1.5), (0, -1, 1.5 - 2**-30))):
        yield replace(ortho, box=Box(mode, -1.375), position=position, previous=position)
    for mode, invisible, show_invisible, excluded in product((0, 1), (False, True), (False, True), (False, True)):
        yield replace(box_only, box=Box(mode), invisible=invisible, show_invisible=show_invisible, excluded=excluded)
    for mode, version, sneaking in product((0, 1), (15, 17, 25, 26, 54), (False, True)):
        yield replace(box_only, box=Box(mode), version=version, sneaking=sneaking)
    for mode, z in product((0, 1), (-8.0, -8.001, -7.999)):
        yield replace(box_only, box=Box(mode), limit=2, position=(0, 0, z), previous=(0, 0, -4), partial=0.0)


def cases():
    base = Case()
    yield base
    for armor, held, annotations, health in product((False, True), repeat=4):
        yield replace(base, armor=armor, held=held, annotations=annotations, health=health)
    for invisible, show_invisible, excluded in product((False, True), repeat=3):
        yield replace(base, invisible=invisible, show_invisible=show_invisible, excluded=excluded)
    for version, sneaking, partial in product((15, 17, 25, 26, 54), (False, True), (0.0, 0.375, 1.0)):
        yield replace(base, version=version, sneaking=sneaking, partial=partial)
    for glyph, count, templates in product((0, 2, 5, 7, 0x16, 0x22, 0x23, 0x27, 0x29, 0x2a),
                                           (-1, 0, 7), (0, 0x81, 0xa8, 255)):
        item = Item(glyph, count=count, levels=(1, 2, 3, 4, 5, 6, 7, 8))
        yield replace(base, items=(item, None, item, None, item), templates=templates)
    yield replace(base, items=(None,) * 5)
    yield replace(base, items=(None,) * 4 + (Item(0, levels=(1, 0, 0, 0, 0, 0, 0, 0), count=1),))
    yield replace(base, items=(Item(0, levels=(0, 1, 0, 0, 0, 0, 0, 0), count=1), None, None, None, None))
    for active_slot in range(8):
        item = Item(0x1b, argb=0x02ff0080, count=1, levels=tuple(5 if i == active_slot else 0 for i in range(8)))
        yield replace(base, items=(item, None, None, None, item), templates=1 << active_slot)
    for values in ((0, 0, 0), (0, 20, 0), (20, 20, 0), (8, 20, 16), (20, 20, 20)):
        yield replace(base, health=True, health_values=values)
    health_only = replace(base, armor=False, held=False, health=True)
    health_values = (
        (0, 0, 0), (0, 20, 0), (0, 20, 5), (0, 0, 5), (5, 0, 5), (20, 20, 0), (8, 20, 16),
        (10, 20, 10), (17, 20, 3), (20, 20, 20), (20, 20, 4), (20, 20, -4), (22, 20, 3),
        (-8, 20, 1), (8, -20, 3), (-0.0, 20, -0.0), (float("nan"), 20, 3), (8, float("nan"), 3),
        (8, 20, float("nan")), (float("inf"), 20, 0), (8, float("inf"), 4), (8, 20, float("inf")),
    )
    for values, rounding in product(health_values, (0.0, 0.625, -0.125)):
        yield replace(health_only, health_values=values, health_rounding=rounding)
    for rounding in (-0.0, float("inf"), float("nan")):
        yield replace(health_only, health_values=(20, 20, 5), health_rounding=rounding)
    for x, y, z in ((2.5, -1, 0), (-2.5, -1, 0), (2.5001, -1, 0), (-2.5001, -1, 0),
                    (0, 2, 0), (0, -4, 0), (0, -1, 1.5), (0, -1, 1.5 - 2**-30),
                    (0, -1, -3), (0, -1, 3), (0, 1, 0)):
        yield replace(base, version=15, projection=ORTHOGRAPHIC, position=(x, y, z), previous=(x, y, z))
    for x in (-2.5, -2.5001):
        yield replace(health_only, version=15, projection=ORTHOGRAPHIC, position=(x, -1, 0), previous=(x, -1, 0),
                      health_rounding=0.625)
    flat = (*ORTHOGRAPHIC[:5], 0, *ORTHOGRAPHIC[6:])
    yield replace(base, version=15, projection=flat, position=(0, -1, 0), previous=(0, -1, 0))
    for limit, z in product((0, 1, 2, -2, 65535, 65536, 46341), (-8.0, -8.001, -7.999)):
        yield replace(base, limit=limit, position=(0, 0, z), previous=(0, 0, -4), partial=0.0)
    randomizer = random.Random(0xAA540)
    health_randomizer = random.Random(0xAB6A7)
    for _ in range(128):
        values = tuple(randomizer.uniform(-2, 2) for _ in range(12))
        projection = (*PERSPECTIVE[:12], values[0] * 0.1, values[1] * 0.1, -0.25, 0)
        model_view = (0.96, values[2] * 0.04, 0.25, 0, values[3] * 0.05, 0.99, values[4] * 0.05, 0,
                      -0.25, values[5] * 0.08, 0.96, 0, *values[6:9], 1)
        yield replace(base, width=randomizer.randrange(125, 2000), height=randomizer.randrange(125, 1000),
                      position=(values[9] * 2, values[10] * 2, -randomizer.uniform(3, 22)),
                      previous=(values[11] * 2, values[1], -randomizer.uniform(3, 22)),
                      model_view=model_view, projection=projection, partial=randomizer.random(),
                      armor=bool(randomizer.getrandbits(1)), health=bool(randomizer.getrandbits(1)),
                      sneaking=bool(randomizer.getrandbits(1)), templates=randomizer.randrange(256),
                      health_values=(health_randomizer.uniform(0.0, 25.0), 20.0, health_randomizer.uniform(0.0, 6.0)),
                      health_rounding=health_randomizer.random())
    yield from box_cases(base)


def verify_physical_rectangle_bounds(image, sample, case):
    targets = RenderTargetsSample(image.data)
    targets.stage16_targets(int(case.width), int(case.height), True)
    assert targets.get("4f", targets.stack + 0x3F0) == (case.width / 2, case.height / 2, case.width, case.height)
    result = sample.replay(case)
    assert result[4:6] == (3, 3), result[:6]
    _, y, _, height = struct.unpack("<4f", struct.pack("<4I", *sample.rectangles[-1][:4]))
    assert case.height / 2 < y < case.height and y + height < case.height / 2


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("captures", nargs=2, type=Path)
    args = parser.parse_args()
    physical_bounds = Case(width=176, height=288, position=(0, -1, 0), previous=(0, -1, 0),
                           projection=ORTHOGRAPHIC, eye=0, health=True, health_values=(8, 20, 40),
                           armor=False, held=False, annotations=False)
    inputs = [*cases(), physical_bounds]
    for capture in args.captures:
        image = Image(capture)
        sample = ScreenEquipmentSample(image)
        verify_physical_rectangle_bounds(image, sample, physical_bounds)
        raster_cases = ScreenRectangleRasterSample(image).verify()
        trace = subprocess.run([args.trace.resolve()], input="".join(case.trace_input(sample.image_version) for case in inputs),
                               stdout=subprocess.PIPE, text=True, check=True)
        icons = annotations = boxes = health_bars = packed_rectangles = 0
        for index, (case, output) in enumerate(zip(inputs, trace.stdout.splitlines(), strict=True)):
            actual = tuple(map(int, output.split()))
            expected = sample.replay(case)
            assert actual == expected, (capture, index, case, actual, expected)
            if expected[0]:
                icons += expected[2]
                annotations += expected[3]
                box_count = sum(caller in BOX_DRAW_RETURNS for caller in sample.rectangle_calls)
                boxes += box_count
                health_bars += expected[4] - box_count
                packed_rectangles += expected[5]
        print(f"{capture}: {len(inputs)} screen cases, {icons} icons, {annotations} annotations, "
              f"{boxes} box and {health_bars} health rectangles ({packed_rectangles} packed), "
              f"{raster_cases} GL rectangle raster cases")

    no_sample = replace(Case(), armor=False, held=False, health=True, health_values=None)
    trace = subprocess.run([args.trace.resolve()], input=no_sample.trace_input(15),
                           stdout=subprocess.PIPE, text=True, check=True)
    assert trace.stdout.split() == ["1", "0", "0", "0", "0", "0", "0"]


if __name__ == "__main__":
    main()
