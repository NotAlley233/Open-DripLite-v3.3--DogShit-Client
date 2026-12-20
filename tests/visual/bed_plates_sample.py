"""Replay the original bed-label section decoders, shell builder, classifier and HUD callback."""

import argparse
import ctypes
from itertools import product
import math
import sys
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R13, UC_X86_REG_R14, UC_X86_REG_R15, UC_X86_REG_RAX,
    UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI,
    UC_X86_REG_RSP, UC_X86_REG_XMM1, UC_X86_REG_XMM2,
    UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_queue_differential import QueueSample
from tests.visual.hud_font_metrics_differential import Image, ImmediateSample, Sample as FontSample, bits, load_base


COLORS = (
    "white", "orange", "magenta", "light_blue", "yellow", "lime", "pink", "gray",
    "light_gray", "cyan", "purple", "blue", "brown", "green", "red", "black",
)
IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
# The invertible transform maps (x, y, z, 1) to (1, z, y, x).
CAMERA_PLANE_PROJECTION = (0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 0)


def windows_formatter():
    if sys.platform != "win32":
        return None
    format_text = ctypes.CDLL("msvcrt.dll").vsprintf_s
    format_text.argtypes = (ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_void_p)
    format_text.restype = ctypes.c_int
    return format_text


def block_key(name):
    value = 0x811C9DC5
    for letter in name:
        value = ((value ^ ord(letter)) * 0x1000193) & 0xFFFFFFFFFFFFFFFF
    return value


def shell(radius):
    return [
        (x, y, z)
        for x in range(-radius, radius + 1)
        for y in range(radius + 1)
        for z in range(-radius, radius + 1)
        if abs(x) + y + abs(z) == radius
    ]


class BedSample(QueueSample):
    render = QueueSample.base + 0x14000
    world = QueueSample.base + 0x15000
    world_bridge = QueueSample.base + 0x16000
    world_table = QueueSample.base + 0x17000
    player = QueueSample.base + 0x18000
    blocks = QueueSample.base + 0x19000
    version_slot = QueueSample.base + 0x70
    origin = QueueSample.base + 0x80
    record = QueueSample.base + 0x90
    environment = QueueSample.base + 0xD0
    allocation_start = QueueSample.base + 0x1D000
    distance_format = b"%.0fm"
    unprotected_label = b"Fixture label"
    glyph_width = 7
    glyph_line_height = 8
    text_line_height = 8

    def __init__(self, image, version):
        super().__init__(image)
        self.cpu.mem_map(self.base + 0x48000, 0x10000)
        self.distance_formatter = windows_formatter()
        self.version = version
        self.put("Q", 0x465210, self.version_slot)
        self.put("i", self.version_slot, version)
        self.put("Q", self.context + 0x10, self.context + 0x108)
        self.put("Q", self.context + 0x18, self.context + 0x110)
        self.put("2Q", self.context + 0x108, self.world, self.player)
        self.put("f", self.context + 0x58, 0.5)
        self.put("Q", self.world, self.world_bridge)
        self.put("Q", self.world_bridge, self.world_table)
        self.put("Q", self.world_bridge + 8, self.environment)
        self.put("Q", self.environment + 0x18, self.environment + 0x20)
        self.put("Q", self.environment + 0x20, self.world_table + 0x100)
        self.put("Q", self.world_table + 0x18, self.exit + 0x140)
        self.put("2Q", self.world_table + 0x198, self.exit + 0x150, self.exit + 0x150)
        self.put("Q", self.world_table + 0x80, self.exit + 0x100)
        self.stub(self.exit + 0x100, self.block_lookup)
        self.stub(self.exit + 0x140, self.chunk_lookup)
        self.stub(self.exit + 0x150, lambda *_: self.set(UC_X86_REG_RAX, 0))

        self.put("Q", 0x465208, self.base + 0x78)
        self.put("Q", self.base + 0x78, self.glyph_font)
        self.put("Q", self.render + 0x258, self.font)
        self.put("Q", self.glyph_font, self.vtable)
        for slot, address, callback in (
            (0x58, self.exit + 0x110, self.symbol_width),
            (0x70, self.exit + 0x120, self.draw_symbol),
        ):
            self.put("Q", self.vtable + slot, address)
            self.stub(address, callback)
        self.put("Q", self.hud + 0x108, self.objects)
        self.put("Q", self.hud + 0x118, self.objects + 0x10)
        self.put("Q", self.objects + 8, self.strings)
        self.put("Q", self.objects + 0x18, self.strings + 0x80)
        self.cpu.mem_write(self.strings, self.distance_format + b"\0")
        self.cpu.mem_write(self.strings + 0x80, self.unprotected_label + b"\0")
        self.put("Q", 0x49E588, self.exit + 0x130)
        self.stub(self.exit + 0x130, self.format_distance)
        self.stub(0x195A0, self.draw_text)
        self.stub(0xDBE20, self.draw_box)
        self.stub(0xDC210, self.finish)
        self.stub(0xE1400, lambda *_: None)
        self.stub(0xE1560, lambda *_: None)

    def run(self, address, rcx=0, rdx=0, r8=0, r9=0):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, rcx)
        self.set(UC_X86_REG_RDX, rdx)
        self.set(UC_X86_REG_R8, r8)
        self.set(UC_X86_REG_R9, r9)
        self.cpu.emu_start(address, self.exit, count=300000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, hex(self.reg(UC_X86_REG_RIP))

    def classifier(self, name):
        self.run(0x66440, rdx=block_key(name))
        return self.reg(UC_X86_REG_RAX) & 0xFFFFFFFF

    def int_arg(self, register):
        return struct.unpack("<i", struct.pack("<I", self.reg(register) & 0xFFFFFFFF))[0]

    def block_lookup(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.world_bridge
        x = self.int_arg(UC_X86_REG_R9)
        y, z = self.get("i4xi", self.reg(UC_X86_REG_RSP) + 0x28)
        position = (x, y, z)
        self.queries.append(position)
        block = self.block_records.get(position, 0)
        self.put("2Q", self.reg(UC_X86_REG_RCX), block, 0)

    def chunk_lookup(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.world_bridge
        self.chunks.append((self.int_arg(UC_X86_REG_R8), self.int_arg(UC_X86_REG_R9)))
        self.set(UC_X86_REG_RAX, 0)

    def scan(self, cursor, has_labels):
        self.chunks = []
        self.put("3d", self.player + 0x140, -0.25, 63, 32.75)
        self.put("2Q", self.hud + 0xB8, self.record, self.record + (56 if has_labels else 0))
        self.put("Q", self.hud + 0x138, cursor)
        self.run(0x60E70, self.hud, self.context)
        (cursor,) = self.get("Q", self.hud + 0x138)
        return self.chunks, cursor

    def check_section_decoding(self):
        raw = self.base + 0x49000
        section = self.list + 0x1000

        def bind(slot, callback):
            address = self.exit + 0x200 + slot * 4
            self.put("Q", self.world_table + slot, address)
            self.stub(address, callback)

        def decode(address, slots, arguments):
            self.put("3Q", self.hud + 0x98, self.list, self.list, self.list + 4096)
            for index, value in enumerate(arguments):
                self.put("i", self.stack + 0x28 + index * 8, value)
            self.run(address, self.hud, self.context, *slots)
            (end,) = self.get("Q", self.hud + 0xA0)
            return tuple(self.get("3i", pos) for pos in range(self.list, end, 12))

        if self.version == 15:
            def compare(*_):
                size = self.int_arg(UC_X86_REG_R8)
                left = bytes(self.cpu.mem_read(self.reg(UC_X86_REG_RCX), size))
                right = bytes(self.cpu.mem_read(self.reg(UC_X86_REG_RDX), size))
                self.set(UC_X86_REG_RAX, (left > right) - (left < right))

            bind(0x48, lambda *_: self.set(UC_X86_REG_RAX, section))
            bind(0x50, lambda *_: self.set(UC_X86_REG_RAX, raw))
            bind(0x60, lambda *_: None)
            self.stub(0x4643B0, compare)
            self.put("H", raw + 2 * (7 + 3 * 16 + 2 * 256), 0x1A5)
            assert decode(0x628D0, (0, 160), (-80, 3, 0)) == ((167, 50, -77),)

            self.cpu.mem_write(raw, bytes(8192))
            self.put("H", raw + 2 * (7 + 3 * 16 + 12 * 256), 0x1A5)
            assert decode(0x628D0, (0, 160), (-80, 3, 0)) == ()
            self.put("H", raw, 0x10)
            assert decode(0x628D0, (0, 160), (-80, 3, 0)) == ((167, 60, -77),)
            return 3

        def fill_palette(*_):
            self.put("Q", self.reg(UC_X86_REG_R8) + 8, block_key("red_bed"))
            self.set(UC_X86_REG_RAX, 1)

        def get_storage(*_):
            self.put("Qiii", self.reg(UC_X86_REG_R8), raw, len(words), 4096, bits)
            self.set(UC_X86_REG_RAX, 1)

        bind(0x20, lambda *_: self.set(UC_X86_REG_RAX, section))
        bind(0x28, fill_palette)
        bind(0x30, get_storage)
        bind(0x38, lambda *_: self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RDX)))
        bind(0x40, lambda *_: None)
        bits, words = 9, ((257 << 9) | (1 << 18),)
        self.put("Q", raw, *words)
        assert decode(0x62CD0, (self.record, 0), (160, -80, 3, -64, 0)) == ((161, -16, -80),)
        bits, words = 5, (0, 1)
        self.put("2Q", raw, *words)
        assert decode(0x62CD0, (self.record, 0), (160, -80, 3, -64, 0)) == ((172, -16, -80),)
        return 2

    def check_storage_read_order(self):
        bridge, host, chars, words = (self.base + offset for offset in (0x49000, 0x49400, 0x49600, 0x49800))
        self.put("Q", bridge, self.world_table)
        self.put("Q", bridge + 8, host)
        self.put("Q", host + 0x18, self.environment)
        self.put("Q", self.world, bridge)
        data, palette, state, block, text, storage, raw = range(1, 8)
        palette_field, storage_field, palette_size, palette_entry, get_block, description, width, get_raw, size = range(10, 19)
        for slot, method in ((0x118, palette_field), (0x110, storage_field), (0x120, palette_size),
                             (0x128, palette_entry), (0x28, get_block), (0x178, description),
                             (0x1a0, width), (0x198, get_raw), (0x1b0, size)):
            self.put("Q", bridge + slot, method)
        self.put("i", bridge + 0x1d0, 16)
        calls = []

        def integer_call(*_):
            method, receiver = self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_RDX)
            if method == palette_size:
                assert receiver == palette
                value = 1
            else:
                assert receiver == storage and method in (width, size)
                calls.append("width" if method == width else "logical_size")
                value = bits if method == width else 0
            self.set(UC_X86_REG_RAX, value)

        def object_call(*_):
            method, receiver = self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_RDX)
            if method == get_raw:
                calls.append("raw")
            values = {(palette_entry, palette): state, (get_block, state): block, (description, block): text,
                      (get_raw, storage): raw if has_raw else 0}
            self.set(UC_X86_REG_RAX, values[method, receiver])

        def field_read(*_):
            assert self.reg(UC_X86_REG_RDX) == data
            self.set(UC_X86_REG_RAX, {palette_field: palette, storage_field: storage}[self.reg(UC_X86_REG_R8)])

        def array_read(call, result):
            assert self.reg(UC_X86_REG_RDX) == (raw if has_raw else 0)
            calls.append(call)
            self.set(UC_X86_REG_RAX, result)

        self.stub(0x66e20, integer_call)
        self.stub(0xf05b0, object_call)
        table, = self.get("Q", self.environment)
        for slot, callback in (
            (0x2f8, field_read), (0x520, lambda *_: self.set(UC_X86_REG_RAX, len(name))),
            (0x700, lambda *_: self.set(UC_X86_REG_RAX, chars)), (0x708, lambda *_: None),
            (0x558, lambda *_: array_read("raw_length", 1)), (0x6f0, lambda *_: array_read("elements", words)),
            (0x6f8, lambda *_: array_read("release", 0)),
        ):
            address = self.exit + 0x900 + slot
            self.put("Q", table + slot, address)
            self.stub(address, callback)
        self.put("Q", self.world_table + 0x20, self.exit + 0x800)
        self.stub(self.exit + 0x800, lambda *_: self.set(UC_X86_REG_RAX, data))
        for slot, target in ((0x28, 0x1ac420), (0x30, 0x1ac7c0), (0x38, 0x1ac8d0), (0x40, 0x1ac8f0)):
            self.put("Q", self.world_table + slot, target)

        full_read = ["width", "raw", "logical_size", "raw_length", "elements", "release"]
        for name, bits, has_raw, expected, candidates in (
            ("block.minecraft.air", 4, True, [], ()),
            ("block.minecraft.red_wool", 0, True, ["width"], ()),
            ("block.minecraft.red_wool", 4, False, ["width", "raw", "logical_size", "release"], ()),
            ("block.minecraft.red_wool", 4, True, full_read, ()),
            ("block.minecraft.red_bed", 4, True, full_read, ((160, -16, -80),)),
        ):
            calls.clear()
            self.cpu.mem_write(chars, name.encode("utf-16-le"))
            self.put("Q", words, 0x1111111111111110)
            self.put("3Q", self.hud + 0x98, self.list, self.list, self.list + 4096)
            for index, argument in enumerate((160, -80, 3, -64, 0)):
                self.put("i", self.stack + 0x28 + index * 8, argument)
            self.run(0x62cd0, self.hud, self.context, self.record, 0)
            end, = self.get("Q", self.hud + 0xa0)
            assert tuple(self.get("3i", position) for position in range(self.list, end, 12)) == candidates
            assert calls == expected, (name, bits, has_raw, calls)

    def check_description_prefix(self):
        bridge = self.base + 0x49000
        host, utf16, keys = (bridge + offset for offset in (0x200, 0x400, 0x600))
        text, data, palette, state, block = range(1, 6)
        description_method, palette_entry, get_block, palette_field, palette_size = range(10, 15)
        self.put("Q", bridge + 8, host)
        self.put("Q", host + 0x18, self.environment)
        for slot, method in ((0x68, description_method), (0x118, palette_field), (0x120, palette_size),
                             (0x128, palette_entry), (0x28, get_block), (0x178, description_method)):
            self.put("Q", bridge + slot, method)
        self.put("i", bridge + 0x40, len("block.minecraft."))
        self.put("i", bridge + 0x1d0, len("block.minecraft."))

        def call_object(*_):
            method, receiver = self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_RDX)
            result = {(description_method, block): text if description is not None else 0,
                      (palette_entry, palette): state, (get_block, state): block}
            self.set(UC_X86_REG_RAX, result[method, receiver])

        self.stub(0xf05b0, call_object)
        self.stub(0x66e20, lambda *_: self.set(UC_X86_REG_RAX, 1))
        table, = self.get("Q", self.environment)
        for slot, callback in ((0x2f8, lambda *_: self.set(UC_X86_REG_RAX, palette)),
                               (0x520, lambda *_: self.set(UC_X86_REG_RAX, len(units) // 2)),
                               (0x700, lambda *_: self.set(UC_X86_REG_RAX, utf16)),
                               (0x708, lambda *_: None), (0xb8, lambda *_: None)):
            address = self.exit + 0x800 + slot
            self.put("Q", table + slot, address)
            self.stub(address, callback)

        previous_key = block_key("wool")
        for description, direct_key, registers_palette in (
            (None, 0xc25d1cdb18a7beee, False),
            ("", block_key(""), False),
            ("bed", block_key("bed"), False),
            ("block.minecraft.", block_key(""), False),
            ("block.minecraft.bed", block_key("bed"), True),
        ):
            units = description.encode("utf-16-le") if description is not None else b""
            self.cpu.mem_write(utf16, units)
            self.put("Q", keys, previous_key)
            self.run(0x282660, bridge, block)
            assert self.reg(UC_X86_REG_RAX) == direct_key, description
            self.run(0x1ac420, bridge, data, keys, 0)
            assert self.reg(UC_X86_REG_RAX) == int(registers_palette), description
            assert self.get("Q", keys) == (direct_key if registers_palette else previous_key,)

    def materials(self, surrounding):
        self.next_alloc = self.allocation_start
        self.queries = []
        self.block_records = {}
        self.put("3i", self.origin, 0, 0, 0)
        for index, (position, (number, name, color)) in enumerate(surrounding.items()):
            block = self.blocks + index * 0x70
            self.cpu.mem_write(block, bytes(0x70))
            if self.version < 17:
                self.put("i", block + 0x28, number)
            else:
                self.put("Q", block + 0x30, block_key(name))
            self.put("IBxB", block + 0x38, color, 0, bool(color))
            self.block_records[position] = block
        self.run(0x614A0, self.record, r8=self.context, r9=self.origin)
        position = self.get("3d", self.record)
        flags = self.get("2B", self.record + 0x18)
        start, end = self.get("2Q", self.record + 0x20)
        materials = tuple(self.get("2I", item) for item in range(start, end, 8))
        return position, flags, materials

    def publish(self, surrounding):
        self.materials(surrounding)
        self.put("3i", self.list, 0, 0, 0)
        self.put("3Q", self.hud + 0x98, self.list, self.list + 12, self.list + 12)
        self.put("3Q", self.hud + 0xB8, 0, 0, 0)
        self.run(0x5FDF0, self.hud, self.context, r8=1)
        start, end = self.get("2Q", self.hud + 0xB8)
        return tuple(self.get("3d", item) for item in range(start, end, 56))

    def float_arg(self, reg):
        return struct.unpack("<f", struct.pack("<I", self.reg(reg) & 0xFFFFFFFF))[0]

    def line_height(self, *_):
        font = self.reg(UC_X86_REG_RCX)
        assert font in (self.glyph_font, self.font)
        assert self.float_arg(UC_X86_REG_XMM1) == 9
        self.float_result(self.glyph_line_height if font == self.glyph_font else self.text_line_height)

    def label_width(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.font
        size = self.float_arg(UC_X86_REG_XMM2)
        label = self.string(self.reg(UC_X86_REG_RDX))
        if label == self.unprotected_label:
            assert size in (11, 14)
            self.float_result(30 if size == 11 else 44)
        else:
            assert label == self.distance_text and size == 9
            self.distance_measurements.append(label)
            self.float_result(50 if label else 0)

    def symbol_width(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.glyph_font
        assert self.get("B", self.reg(UC_X86_REG_RDX)) == (3,)
        assert self.float_arg(UC_X86_REG_XMM2) == -1
        self.float_result(self.glyph_width)

    def format_distance(self, *_):
        capacity = self.reg(UC_X86_REG_RDX)
        template = self.string(self.reg(UC_X86_REG_R8))
        value = self.get("d", self.reg(UC_X86_REG_R9))[0]
        assert capacity == 32 and template == self.distance_format
        if self.distance_formatter:
            buffer = ctypes.create_string_buffer(capacity)
            length = self.distance_formatter(buffer, capacity, template, ctypes.byref(ctypes.c_double(value)))
            self.distance_text = buffer.value
        else:
            self.distance_text = template % value
            length = len(self.distance_text)
            if length >= capacity:
                self.distance_text, length = b"", -1
        assert length == len(self.distance_text) or (length == -1 and not self.distance_text)
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), self.distance_text + b"\0")
        self.set(UC_X86_REG_RAX, length & 0xFFFFFFFF)

    def draw_item(self, kind, content):
        assert self.reg(UC_X86_REG_RDX) == self.render
        y, size, color = self.get("f4xf4xQ", self.reg(UC_X86_REG_RSP) + 0x28)
        self.events.append((kind, content, self.float_arg(UC_X86_REG_XMM3), y, size,
                            self.get("I", color)[0]))

    def draw_text(self, *_):
        self.draw_item("text", self.string(self.reg(UC_X86_REG_R8)))

    def draw_symbol(self, *_):
        self.draw_item("symbol", self.get("B", self.reg(UC_X86_REG_R8))[0])

    def draw_box(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.render
        height, corners, color, outline, _ = self.get("f4x4Q", self.reg(UC_X86_REG_RSP) + 0x28)
        self.outline = self.get("5f", outline)
        self.events.append(("box", self.float_arg(UC_X86_REG_XMM1),
                            self.float_arg(UC_X86_REG_XMM2), self.float_arg(UC_X86_REG_XMM3),
                            height, self.get("4f", corners), self.get("4f", color)))

    def finish(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.render
        self.final_color = self.get("4f", self.reg(UC_X86_REG_RDX))

    def draw(self, position, categories=(), *, distance=False, mode=0, eye_offset=0,
             view_position=(0, 0, 0), model_view=IDENTITY, projection=IDENTITY, viewport=(160, 100)):
        self.events = []
        self.distance_text = None
        self.distance_measurements = []
        self.put("B", self.config + 0x568, distance)
        self.put("i", self.config + 0x6C4, mode)
        self.put("f", self.render + 0x128, eye_offset)
        self.put("2f", self.render + 0x248, *viewport)
        if model_view is not None:
            self.put("16d", self.hud + 0x148, *model_view)
        if projection is not None:
            self.put("16d", self.hud + 0x1C8, *projection)
        self.put("3d", self.player + 0x170, *view_position)
        self.put("2Q", self.hud + 0xB8, self.record, self.record + 56)
        self.put("3dB", self.record, *position, bool(categories))
        self.put("2Q", self.record + 0x20, self.list, self.list + 8 * len(categories))
        for index, (category, color) in enumerate(categories):
            self.put("2I", self.list + 8 * index, category, color)
        self.run(0x61DD0, self.hud, self.context, self.render)
        return self.events

    def seed_matrix_queues(self, render, model_view, projection):
        for index, (offset, start, count, matrix) in enumerate(
            ((0, 31, 3, model_view), (0x30, 5, 2, projection))
        ):
            matrix_map = self.base + 0x4B000 + index * 0x20
            block = self.base + 0x4C000 + index * 0x2000
            self.put("2Q", matrix_map, block, block + 0x1000)
            self.put("Q", render + offset + 8, matrix_map)
            self.put("2Q", render + offset + 0x20, start, count)
            last = start + count - 1
            self.put("16d", block + (last // 32) * 0x1000 + (last % 32) * 0x80, *matrix)

    def check_matrix_snapshot(self):
        model_view = (*IDENTITY[:12], 0.25, -0.125, 0, 1)
        projection = (0.75, *IDENTITY[1:])
        position = (-0.5, -1, -0.5)
        expected = self.draw(position, model_view=model_view, projection=projection)
        self.put("2Q", self.hud + 0xB8, 0, 0)
        self.cpu.mem_write(self.hud + 0x148, bytes(0x100))
        self.seed_matrix_queues(self.render, model_view, projection)
        self.run(0x61CB0, self.hud, self.context, self.render)
        assert self.get("16d", self.hud + 0x148) == model_view
        assert self.get("16d", self.hud + 0x1C8) == projection
        self.run(0x490A0, self.hud)  # Deactivation preserves the phase 14 copy.
        self.cpu.mem_write(self.base + 0x4C000, bytes(0x4000))
        assert self.draw(position, model_view=None, projection=None) == expected

    def check_matrix_publication(self, image):
        native_base = load_base(image)
        for table, slots in ((0x465450, (0x28, 0x30)), (0x468988, (0x30, 0x40))):
            for slot in slots:
                pointer, = image.unpack("Q", table + slot)
                self.put("Q", table + slot, pointer - native_base)
        self.put("Q", self.hud, 0x468988)
        self.put("Q", 0x49EA48, self.queue)
        self.put("Q", self.queue + 0x210, self.hud)
        self.put("2Q", self.queue + 0x150, self.queue + 0x210, self.queue + 0x218)
        self.put("Q", self.context + 0x20, self.context + 0x118)
        self.put("Q", self.context + 0x118, self.player)

        original = ((*IDENTITY[:12], 0.25, -0.125, 0, 1), (0.75, *IDENTITY[1:]))
        changed = ((*IDENTITY[:12], -0.125, 0.25, 0, 1), (0.5, *IDENTITY[1:]))
        physical = (160, 100)
        position = (-0.5, -1, -0.5)
        expected = {pair: self.draw(position, model_view=pair[0], projection=pair[1])
                    for pair in (original, changed)}
        assert all(expected.values()) and expected[original] != expected[changed]

        def prepare_camera(*_):
            stack = self.reg(UC_X86_REG_RSP)
            render = stack + 0x240
            self.seed_matrix_queues(render, *incoming)
            self.set(UC_X86_REG_RBX, render)
            self.set(UC_X86_REG_RBP, extent[0])
            self.set(UC_X86_REG_R14, extent[1])
            self.set(UC_X86_REG_R13, 0)
            self.put("B", stack + 0x40, 0)
            self.set(UC_X86_REG_RIP, 0x7023)

        def skip_gl(_, address, *_args):
            self.set(UC_X86_REG_RIP, {0x7036: 0x7A2D, 0x7AD8: 0x7ECF}[address])

        for address, callback in ((0x62E4, prepare_camera), (0x7036, skip_gl), (0x7AD8, skip_gl)):
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)
        self.stub(0xDB3E0, lambda *_: None)
        self.stub(0xD3440, lambda *_: self.set(UC_X86_REG_RAX, 1))
        self.stub(0x8470, lambda *_: presented.append(self.get("32d", self.hud + 0x148)))

        host, bridge, table = self.take(0x30), self.take(8), self.take(0x150)
        self.put("Q", host, bridge)
        self.put("Q", bridge, table)
        self.put("2Q", self.context + 0x128, host, self.hud)
        self.put("Q", self.context + 8, self.context + 0x128)
        self.put("B", 0x4A5068, 0)
        for slot, callback in (
            (0x148, lambda *_: self.put("2Q", self.reg(UC_X86_REG_RCX), self.player, 0)),
            (0xA8, lambda *_: self.put("2Q", self.reg(UC_X86_REG_RCX), screen != "closed", 0)),
            (0xF0, lambda *_: self.set(UC_X86_REG_RAX, int(screen == "chat"))),
        ):
            address = self.exit + 0x200 + slot
            self.put("Q", table + slot, address)
            self.stub(address, callback)

        def enabled(value):
            self.put("B", self.config + 0x560, value)
            self.run(0x66400, self.hud)
            self.run(0x3E380, self.hud, self.context, value)
            self.run(0x49070, self.hud)
            assert self.int_arg(UC_X86_REG_RAX) & 0xff == value
            self.put("BxB", self.queue + 0x1D6, value, value)

        def assert_pair(pair):
            assert self.get("32d", self.hud + 0x148) == pair[0] + pair[1]

        def main(screen_kind, pair, *, legacy_world=False):
            nonlocal screen
            screen = screen_kind
            stack = self.stack - 8
            self.cpu.mem_write(stack + 0x50, bytes(self.cpu.mem_read(self.context, 0x60)))
            self.put("B", self.config + 0x6C1, legacy_world)
            self.set(UC_X86_REG_RSP, stack)
            self.set(UC_X86_REG_RAX, self.config)
            self.set(UC_X86_REG_RBX, int(self.version < 37))
            presented.clear()
            self.cpu.emu_start(0x2EB0B, 0x2EBE4, count=2000)
            assert self.reg(UC_X86_REG_RIP) == 0x2EBE4
            assert presented == ([] if pair is None else [pair[0] + pair[1]]), (screen, presented)

        presented, screen = [], "closed"
        enabled(True)
        extent, incoming = physical, original
        self.run(0x6250, self.context)
        assert_pair(original)
        incoming = changed
        for extent in ((4, physical[1]), (physical[0], 4)):
            self.run(0x6250, self.context)
            assert_pair(original)
        extent = physical
        self.put("Q", self.context + 0x118, 0)
        self.run(0x6250, self.context)
        assert_pair(original)
        self.put("Q", self.context + 0x118, self.player)
        main("menu", None, legacy_world=True)
        assert_pair(original)
        main("closed", original)
        assert self.draw(position, model_view=None, projection=None) == expected[original]
        main("chat", changed if self.version < 37 else original, legacy_world=True)
        retained = changed if self.version < 37 else original
        assert_pair(retained)

        enabled(False)
        fresh = original if self.version < 37 else changed
        incoming = fresh
        self.run(0x6250, self.context)
        main("closed", None, legacy_world=True)
        assert_pair(retained)
        enabled(True)
        main("closed", retained)
        assert_pair(retained)
        self.run(0x6250, self.context)
        main("closed", fresh)
        assert self.draw(position, model_view=None, projection=None) == expected[fresh]

    def check_background_culling(self, image):
        # Let the existing entry hook record the bounding box, then run the packer.
        self.cpu.mem_write(0xDBE20, image[0xDBE20:0xDBE21])
        self.cpu.ctl_flush_tb()
        self.put("2f", self.render + 0x250, 320, 200)
        buffer = self.base + 0x1C000
        cases = ((61, 50, 1), (181, 50, 1), (61, 120, 1),
                 (320, 50, 1), (320.125, 50, 0), (61, 200, 1), (61, 200.125, 0))
        for x, y, expected in cases:
            self.put("3Q", self.render + 0x100, buffer, buffer, buffer + 124)
            position = ((x + 19) / 80 - 1.5, -y / 50, -0.5)
            events = self.draw(position)
            assert events[-1][0:5] == ("box", x, y, 38, 16), events
            assert self.get("2Q", self.render + 0x100) == (buffer, buffer + 124 * expected), events

    def check_nonfinite_caption(self, image):
        invalid, _ = self.draw((-0.5, -1, -0.5), projection=CAMERA_PLANE_PROJECTION)
        valid, _ = self.draw((1.5, -1, -0.5), projection=CAMERA_PLANE_PROJECTION)
        kind, text, x, y, size, argb = invalid
        assert kind == "text" and x == math.inf and math.isnan(y), invalid
        assert valid == (kind, text, 98.0, 51.0, size, argb), valid

        font = FontSample(image)
        remaining = len(text)
        flags = (0, 0, 0)
        records, available = font.text_batch(text, size, remaining, flags, argb, position=(x, y))
        assert len(records) == remaining and available == 0
        record_x, record_y = font.get("2f", records.start)
        assert record_x == x and math.isnan(record_y)
        records, available = font.text_batch(text, size, None, flags, argb, position=valid[2:4])
        assert not records and available == 0
        assert len(font.text_batch(text, size, remaining, flags, argb, position=valid[2:4])[0]) == remaining

        immediate = ImmediateSample(image)
        geometry = immediate.fragment(text, position=(x, y))
        assert geometry[0] == remaining and len(geometry[-1]) == remaining * 12
        assert immediate.fragment(text, position=valid[2:4]) == geometry

    def check_nonfinite_material(self, image):
        materials = ((1, 0xffffffff),)
        invalid, _ = self.draw((-0.5, -1, -0.5), materials, projection=CAMERA_PLANE_PROJECTION)
        valid, _ = self.draw((1.5, -1, -0.5), materials, projection=CAMERA_PLANE_PROJECTION)
        assert invalid[:2] == valid[:2] == ("symbol", 0x30)
        assert invalid[2] == math.inf and math.isnan(invalid[3]), invalid
        assert valid[2:4] == (116.5, 52.0), valid

        font = BedIconBatch(image)
        count, position = font.pack(invalid, valid)
        assert count == 10_000 and all(map(math.isnan, position))
        assert font.pack(valid) == (10_000, valid[2:4])

    def check_hud_blend(self, image):
        for rva in (0xDBE20, 0xDC210, 0xE1400, 0xE1560):
            self.cpu.mem_write(rva, image[rva:rva + 1])
        self.cpu.ctl_flush_tb()
        calls = []
        for offset, slot, name, registers in (
            (0x500, 0x48D620, "enable", (UC_X86_REG_RCX,)),
            (0x510, 0x48D5A0, "factors", (UC_X86_REG_RCX, UC_X86_REG_RDX)),
            (0x520, 0x48D590, "alpha", (UC_X86_REG_RCX, UC_X86_REG_XMM1)),
            (0x530, 0x48D600, "disable", (UC_X86_REG_RCX,)),
        ):
            target = self.exit + offset
            self.put("Q", slot, target)
            self.stub(target, lambda *_, kind=name, args=registers: calls.append(
                (kind, *(self.reg(reg) & 0xffffffff for reg in args))))

        def record_draw(*_):
            count, = self.get("i", self.reg(UC_X86_REG_RSP) + 0x28)
            calls.append(("draw", self.reg(UC_X86_REG_RCX), self.reg(UC_X86_REG_RDX),
                          self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_R9), count))

        programs, mesh, matrices, matrix, buffer = (self.base + offset for offset in
                                                   (0x1b000, 0x1b300, 0x1b500, 0x1b600, 0x1c000))
        self.put("Q", 0x4A4E80, mesh)
        gl_dispatch = self.base + 0x1b400
        self.put("Q", 0x4A4E70, gl_dispatch)
        self.put("Q", gl_dispatch + 0x70, self.exit + 0x540)
        self.stub(self.exit + 0x540, record_draw)
        self.put("Q", self.render + 8, matrices)
        self.put("Q", matrices, matrix)
        self.put("Q", self.render + 0x28, 1)
        self.put("3Q", self.render + 0x100, buffer, buffer, buffer + 124)
        self.put("2f", self.render + 0x250, 320, 200)
        self.stub(0x30E910, lambda *_: self.set(UC_X86_REG_RAX, programs))
        for rva in (0x30DB30, 0x30DA70, 0xD7E00, 0xD7D00, 0xD7D40,
                    0x30D970, 0xD7EB0, 0xD7ED0, 0xDB660):
            self.stub(rva, lambda *_: None)
        self.draw((-0.5, -1, -0.5), ((1, 0xffffffff),))
        assert calls == [("enable", 0xbe2), ("factors", 0x302, 0x303), ("draw", 5, 4, 0x1403, 0, 1)], calls

        calls.clear()
        self.now = 0
        state = self.render + 0x130
        self.cpu.mem_write(state, bytes(0x110))
        for capability, count in ((0, 1), (1, 0), (1, 1)):
            self.put("B", self.render + 0x12c, capability)
            self.put("Q", self.glyph_font + 0x12988, count)
            self.run(0x18940, self.glyph_font, self.render)
            if not capability or not count:
                assert not calls, calls

        common = [("enable", 0xb44), ("enable", 0xbe2), ("factors", 1, 0x303)]
        batch = list(common)
        immediate = list(common)
        if self.version <= 36:
            batch += [("enable", 0xde1), ("enable", 0xbc0), ("alpha", 0x204, bits(0.1))]
            immediate += [("enable", 0xde1), ("disable", 0xbc0)]
        assert calls == [*batch, ("draw", 4, 6, 0x1403, 0, 1)], calls

        for start, end, state_register in ((0x15568, 0x155BB, UC_X86_REG_R14),
                                           (0x12967, 0x129BA, UC_X86_REG_R15)):
            calls.clear()
            self.cpu.mem_write(state, bytes(0x110))
            self.put("I", state + 0x3c, 1)
            self.set(UC_X86_REG_RSP, self.stack - 8)
            self.set(state_register, state)
            self.cpu.emu_start(start, end, count=10000)
            assert self.reg(UC_X86_REG_RIP) == end and calls == immediate, calls

        calls.clear()
        self.cpu.mem_write(state, bytes(0x110))
        self.put("Q", self.font + 0x128f0, 1)
        self.set(UC_X86_REG_RCX, self.font)
        self.set(UC_X86_REG_RDX, self.render)
        self.set(UC_X86_REG_RSP, self.stack)
        self.cpu.emu_start(0x18C10, 0x1CCC5, count=10000)
        assert self.reg(UC_X86_REG_RIP) == 0x1CCC5 and calls == batch, calls

    def check_hud_raster(self):
        # Reuse the staged programs and transforms from check_hud_blend.
        box = (3, 4, 81, 110)
        depth, cull, stencil, scissor = 0xb71, 0xb44, 0xb90, 0xc11
        enabled = dict.fromkeys((depth, cull, stencil, scissor), False)
        transitions, draws = [], []

        def set_enabled(value):
            capability = self.reg(UC_X86_REG_RCX)
            if capability in enabled:
                transitions.append((capability, value))
                enabled[capability] = value

        def draw():
            caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
            draws.append((caller, tuple(enabled.values()), box, depth_write))

        def draw_instanced():
            address = self.reg(UC_X86_REG_RSP)
            assert self.get("Q", address) == (0xd7e57,)
            caller, = self.get("Q", address + 0x30)
            if caller == 0xdc33a:
                arguments = tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX,
                                                            UC_X86_REG_R8, UC_X86_REG_R9))
                assert arguments == (5, 4, 0x1403, 0)
                assert self.get("i", address + 0x28) == (1,)
            draws.append((caller, tuple(enabled.values()), box, depth_write))

        def unexpected_write():
            transitions.append(("raster write", self.reg(UC_X86_REG_RCX)))

        for index, (slot, callback) in enumerate((
            (0x48d620, lambda: set_enabled(True)), (0x48d600, lambda: set_enabled(False)),
            (0x48d6b0, unexpected_write), (0x48d5f8, unexpected_write), (0x48d5d8, unexpected_write),
            (0x48d618, draw), (0x49ea98, lambda: None),  # Immediate indexed draw and SSBO binding.
        )):
            address = self.exit + 0x600 + 16 * index
            self.put("Q", slot, address)
            self.stub(address, lambda *_, fn=callback: fn())
        gl_dispatch, = self.get("Q", 0x4a4e70)
        self.put("Q", gl_dispatch + 0x70, self.exit + 0x680)
        self.stub(self.exit + 0x680, lambda *_: draw_instanced())
        self.stub(0xd7e60, lambda *_: draw())
        self.stub(0x30d940, lambda *_: None)

        self.put("B", self.render + 0x12c, 1)
        self.put("Q", self.render + 0x20, 1)
        matrix_blocks, = self.get("Q", self.render + 8)
        self.put("Q", self.render + 0x10, matrix_blocks + 8)
        batch, quad = self.base + 0x1c800, self.base + 0x1c900
        self.put("6Q", batch + 0x20, 4, 0, 1, 1, 1, 1)  # One instance in each text style.
        self.put("3I", quad + 0x1c, 0, 0, 6)
        self.put("Q", self.glyph_font + 0x12988, 1)
        immediate = (
            (0x15568, 0x15638, UC_X86_REG_RBX, UC_X86_REG_R14, UC_X86_REG_R15),
            (0x12967, 0x12a33, UC_X86_REG_R13, UC_X86_REG_R15, UC_X86_REG_RSI),
            (0x142bc, 0x1433b, UC_X86_REG_RBX, UC_X86_REG_R15, UC_X86_REG_RSI),
        )
        state = self.render + 0x130

        def draw_immediate(start, stop, renderer, state_register, geometry):
            self.set(UC_X86_REG_RSP, self.stack - 8)
            self.set(UC_X86_REG_RBP, 0)
            self.set(renderer, self.render)
            self.set(state_register, state)
            self.set(geometry, quad)
            self.put("Q", self.render + 0x28, 2)
            self.cpu.emu_start(start, stop, count=10_000)
            assert self.reg(UC_X86_REG_RIP) == stop

        def draw_backdrop():
            self.put("Q", self.render + 0x28, 1)
            self.draw((-0.5, -1, -0.5), ((1, 0xffffffff),))

        submissions = [
            ((caller,), True, lambda args=args: draw_immediate(*args))
            for caller, args in zip((0x15630, 0x12a2b, 0x14333), immediate, strict=True)
        ]
        submissions.extend((
            ((0x1cfba, 0x1d094, 0x1d171, 0x1d251), True, lambda: self.run(0x1cc20, self.font, self.render, batch)),
            ((0x18bec,), True, lambda: self.run(0x18940, self.glyph_font, self.render)),
            ((0xdc33a,), False, draw_backdrop),
        ))
        for depth_test, cull_face, stencil_test, scissor_test, depth_write in product((False, True), repeat=5):
            inherited = (depth_test, cull_face, stencil_test, scissor_test)
            for callers, enables_cull, submit in submissions:
                draw_state = (depth_test, cull_face or enables_cull, stencil_test, scissor_test)
                enabled.update(zip(enabled, inherited, strict=True))
                self.cpu.mem_write(state, bytes(0x110))
                for offset, value in ((0x1c, depth_test), (0x20, cull_face), (0x28, stencil_test)):
                    self.put("I", state + offset, value)
                    self.put("i", state + offset + 0x2c, -1)
                transitions.clear()
                draws.clear()
                submit()
                assert draws == [(caller, draw_state, box, depth_write) for caller in callers], (enabled, draws)
                assert transitions == ([(cull, True)] if enables_cull and not cull_face else []), (enabled, transitions)
                assert tuple(enabled.values()) == draw_state


class BedIconBatch(FontSample):
    type2 = FontSample.memory + 0x220000
    queue = FontSample.memory + 0x240000
    context = FontSample.memory + 0x4000
    queue_stride = 36
    upload_stride = 128

    def __init__(self, image):
        super().__init__(image)
        self.put("B", self.text, 2)
        self.call(0x45D0, self.type2, self.text, budget=1_000_000)
        self.put("B", self.type2 + 0x12898, 1)
        self.put("B", self.context + 0x12c, 1)
        self.scratch = self.next_allocation
        for rva in (0x177B0, 0xD7D00):
            self.stub(self.base + rva, lambda: None)
        self.stub(self.base + 0xD7D40, self.capture_upload)

    def capture_upload(self):
        size, stack = self.registers(UC_X86_REG_R9, UC_X86_REG_RSP)
        data, = self.get("Q", stack + 0x28)
        count = size // self.upload_stride
        self.upload = count, self.get("2f", data + (count - 1) * self.upload_stride + 0x30)

    def pack(self, *symbols):
        self.next_allocation = self.scratch
        cursor = self.queue + 9_999 * self.queue_stride
        self.put("3Q", self.type2 + 0x12970, self.queue, cursor, cursor + len(symbols) * self.queue_stride)
        for _, glyph, x, y, size, argb in symbols:
            color = self.text + 4
            self.put("B", self.text, glyph)
            self.put("I", color, argb)
            self.put("f4xf4xQ", self.stack + 0x28, y, size, color)
            self.result(UC_X86_REG_XMM3, bits(x))
            self.call(0x192A0, self.type2, self.context, self.text)
            queued_x, queued_y = self.get("2f", cursor)
            assert queued_x == x and (queued_y == y or math.isnan(y) and math.isnan(queued_y))
            cursor += self.queue_stride
        assert self.get("Q", self.type2 + 0x12978) == (cursor,)
        self.call(0x18470, self.type2, self.context, budget=1_000_000)
        assert self.get("Q", self.type2 + 0x12978) == (self.queue,)
        return self.upload


class BedMaterialSample(BedSample):
    def __init__(self, image, version):
        super().__init__(image, version)
        self.material_table = self.blocks + 0x1000
        self.material_bridge = self.material_table + 0x80
        self.put("Q", self.material_bridge, self.material_table)
        self.material_reads = []
        self.classification_positions = ()
        for kind, slot in (("solid", 0x28), ("color", 0x30)):
            target = self.exit + 0x300 + slot
            self.put("Q", self.material_table + slot, target)

            def read(*_, kind=kind):
                position = self.queries[-1]
                assert self.reg(UC_X86_REG_RDX) == self.block_records[position]
                self.material_reads.append((kind, position))
                self.set(UC_X86_REG_RAX, self.material_values[kind][position])

            self.stub(target, read)

    def block_lookup(self, *_):
        super().block_lookup()
        position = self.queries[-1]
        block = self.block_records.get(position)
        if block:
            self.put("2Q", block, self.material_bridge, block)
            self.put("i", block + 0x38, -1)
            self.put("B", block + 0x3e, 0xff)
            if position in self.classification_positions:
                self.put("i", block + 0x24, -1)
                self.put("q", block + 0x30, -1)

    def check_fallback_color(self):
        non_solid, first, second = (-1, 0, 0), (0, 0, -1), (0, 0, 1)
        self.material_values = {
            "solid": {non_solid: 0, first: 1, second: 1},
            "color": {first: 0x123456, second: 0x654321},
        }
        surrounding = {position: (1, "stone", 0) for position in (non_solid, first, second)}
        assert self.materials(surrounding) == ((0, 0, 0), (1, 0), ((7, 0xff123456),))
        assert self.material_reads == [("solid", non_solid), ("solid", first), ("color", first), ("solid", second)]

        self.material_reads.clear()
        candidate = (0, 0, 0)
        assert self.publish({candidate: (1, "stone", 0)}) == ()
        assert self.queries[-1] == candidate and not self.material_reads

    def check_shell_classification(self):
        wool, glass, planks, stone = (-1, 0, 0), (0, 0, -1), (0, 0, 1), (0, 1, 0)
        descriptions = {
            wool: ["block.minecraft.woblock.minecraft.ol_glass"],
            glass: [None, "block.minecraft.glass"],
            planks: ["block.minecraft.oak_planks"],
            stone: ["block.minecraft.stone", "block.minecraft.stone"],
        }
        self.classification_positions = tuple(descriptions)
        self.material_values = {"color": {planks: 0x123456}}
        bridge = self.material_bridge
        host = self.base + 0x49200
        holder_table = self.base + 0x49400
        holders = self.base + 0x49500
        text, replaced, state = (self.base + offset for offset in (0x49600, 0x49700, 0x49800))
        self.put("Q", bridge + 8, host)
        self.put("Q", host + 0x18, self.environment)
        self.put("i", bridge + 0x40, 16)
        description_method, default_state, solid, contains, replace = range(1, 6)
        for slot, method in ((0x58, replace), (0x68, description_method), (0x90, default_state),
                             (0x98, solid), (0xb8, contains)):
            self.put("Q", bridge + slot, method)
        for slot, method in ((0x18, 0x282660), (0x20, 0x282820), (0x28, 0x282a60)):
            self.put("Q", self.material_table + slot, method)
        needles = ("wool", "_planks", "_log", "glass", "terracotta", "clay", "block.minecraft.", "")
        for index, slot in enumerate((0xc0, 0xd0, 0xe0, 0xf0, 0x100, 0x110, 0x30, 0x48)):
            holder = holders + 16 * index
            self.put("Q", holder, holder_table)
            self.put("Q", bridge + slot, holder)
        self.put("Q", holder_table + 0x20, self.exit + 0x800)
        self.stub(self.exit + 0x800, lambda *_: self.set(
            UC_X86_REG_RAX, (self.reg(UC_X86_REG_RCX) - holders) // 16))
        description = normalized = ""

        def object_call(*_):
            nonlocal description, normalized
            method, receiver = self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_RDX)
            position = self.queries[-1]
            if method == replace:
                assert receiver == text
                stack = self.reg(UC_X86_REG_RSP)
                target, = self.get("Q", stack + 0x28)
                normalized = description.replace(needles[self.reg(UC_X86_REG_R9)], needles[target])
                value = replaced
            else:
                assert receiver == self.block_records[position]
                if method == description_method:
                    self.material_reads.append(("description", position))
                    description = descriptions[position].pop(0)
                    value = text if description is not None else 0
                    if value:
                        self.cpu.mem_write(text, description.encode("utf-16-le"))
                else:
                    assert method == default_state
                    self.material_reads.append(("default_state", position))
                    value = state if position == planks else 0
            self.set(UC_X86_REG_RAX, value)

        def boolean_call(*_):
            method, receiver = self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_RDX)
            if method == contains:
                assert receiver == replaced
                value = needles[self.reg(UC_X86_REG_R9)] in normalized
            else:
                assert method == solid and receiver == state
                self.material_reads.append(("solid", self.queries[-1]))
                value = True
            self.set(UC_X86_REG_RAX, value)

        self.stub(0xf05b0, object_call)
        self.stub(0xf7130, boolean_call)
        table, = self.get("Q", self.environment)
        for slot, callback in ((0xb8, lambda *_: None), (0x708, lambda *_: None),
                               (0x520, lambda *_: self.set(UC_X86_REG_RAX, len(description))),
                               (0x700, lambda *_: self.set(UC_X86_REG_RAX, text))):
            address = self.exit + 0x900 + slot
            self.put("Q", table + slot, address)
            self.stub(address, callback)

        surrounding = {position: (1, "stone", 0) for position in descriptions}
        materials = ((7, 0xff123456), (5, 0xffffffff), (1, 0xffffffff))
        assert self.materials(surrounding) == ((0, 0, 0), (1, 0), materials)
        assert self.material_reads == [
            ("description", wool), ("description", glass), ("description", glass),
            ("description", planks), ("default_state", planks), ("solid", planks), ("color", planks),
            ("description", stone), ("description", stone), ("default_state", stone),
        ]
        self.material_reads.clear()
        for missing in (0x90, 0x98):
            binding, = self.get("Q", bridge + missing)
            self.put("Q", bridge + missing, 0)
            self.run(0x282a60, bridge, self.block_records[stone])
            assert self.reg(UC_X86_REG_RAX) == 1 and not self.material_reads
            self.put("Q", bridge + missing, binding)


def check(image, version):
    captured = Image(image)
    data = captured.data
    sample = BedSample(data, version)
    classifier_cases = {f"{color}_bed": 26 for color in COLORS}
    classifier_cases.update({f"{color}_wool": 35 for color in COLORS})
    classifier_cases.update({f"{color}_stained_glass": 20 for color in COLORS})
    classifier_cases.update({
        "bed": 26, "ladder": 65, "end_stone": 121, "obsidian": 49, "glass": 20,
        "air": 0, "oak_planks": 0, "water": 0,
    })
    for name, block_id in classifier_cases.items():
        assert sample.classifier(name) == block_id, name

    shell_positions = [position for radius in range(1, 6) for position in shell(radius)]
    assert sample.materials({}) == ((0, 0, 0), (0, 0), ())
    assert sample.queries == shell_positions
    assert sample.materials({(1, 0, 0): (26, "red_bed", 0)}) == ((0.5, 0, 0), (0, 1), ())
    assert sample.queries == shell_positions
    wool, glass, obsidian = (35, "red_wool", 0), (20, "glass", 0), (49, "obsidian", 0)
    material_blocks = {
        (-1, 0, 0): wool, (0, 1, 0): glass, (1, 0, 0): wool,
        (0, 2, 0): obsidian, (0, 3, 0): (121, "end_stone", 0),
        (0, 4, 0): (65, "ladder", 0), (0, 5, 0): (1, "stone", 0x123456),
    }
    material_values = ((7, 0xFF123456), (4, 0xFFFFFFFF), (3, 0xFFFFFFFF),
                       (6, 0xFFFFFFFF), (5, 0xFFFFFFFF), (1, 0xFFFFFFFF))
    assert sample.materials(material_blocks) == ((0, 0, 0), (1, 0), material_values)
    assert sample.queries == shell_positions
    assert sample.materials({(-1, 0, 0): (26, "red_bed", 0), (0, 0, -1): wool,
                             (0, 1, 0): glass}) == ((-0.5, 0, 0), (1, 1),
                                                     ((1, 0xFFFFFFFF),))
    assert sample.queries == shell(1)[:2] + [p for r in range(2, 6) for p in shell(r)]

    bed = (26, "red_bed", 0)
    assert sample.publish({(0, 0, 0): bed}) == ()
    assert sample.publish({(0, 0, 0): bed, (-1, 0, 0): bed}) == ((-0.5, 0, 0),)

    for enabled in (0, 1, 2):
        sample.put("B", sample.config + 0x560, enabled)
        sample.run(0x66400, sample.hud)
        assert sample.get("B", sample.hud + 0x84) == (enabled,)

    for has_labels, budget in ((False, 76), (True, 601)):
        batches, extra = divmod(49 * 49, budget)
        for cursor in (0, extra - 1, extra, budget - 1):
            start = batches * cursor + (extra if cursor >= extra else 0)
            end = start + batches + (cursor < extra)
            expected = [(-25 + offset % 49, -22 + offset // 49) for offset in range(start, end)]
            assert sample.scan(cursor, has_labels) == (expected, (cursor + 1) % budget)

    for z in (-2, 1):
        assert sample.draw((-0.5, -1, z)) == []
    for z in (-1.5, 0.5):
        events = sample.draw((-0.5, -1, z))
        assert events[0] == ("text", sample.unprotected_label, 58, 51, 14, 0xFFDD2222)
        assert events[1][:6] == ("box", 61, 50, 38, 16, (5, 5, 5, 5))
        assert sample.final_color == events[-1][-1]
        assert abs(sample.final_color[3] - 0.8) < 1e-6
    events = sample.draw((-0.5, -1, -0.5), material_values, distance=True, mode=1)
    assert [(event[0], event[1], event[-1]) for event in events if event[0] != "box"] == [
        ("text", b"0m", 0xFFFFFFFF),
        ("symbol", 3, 0xFF123456), ("symbol", 0x17, 0xFFFFFFFF),
        ("symbol", 0x0F, 0xFFFFFFFF), ("symbol", 0x20, 0xFFFFFFFF),
        ("symbol", 0x13, 0xFFFFFFFF), ("symbol", 0x30, 0xFFFFFFFF),
    ]
    assert events[0][2:5] == (55, 52, 9)
    assert [event[2:5] for event in events[1:-1]] == [(54 + 9 * i, 62, 11) for i in range(6)]
    assert events[-1][:6] == ("box", 50, 50, 60, 26, (5, 5, 5, 5))
    assert abs(sample.final_color[3] - 0.9) < 1e-6
    shifted = sample.draw((-0.5, -1, -0.5), material_values, distance=True, mode=1, eye_offset=0.5)
    for before, after in zip(events[:-1], shifted[:-1], strict=True):
        assert after[3] - before[3] == (25 if version >= 26 else 0)

    sample.check_matrix_snapshot()
    section_cases = sample.check_section_decoding()
    sample.check_background_culling(data)
    sample.check_nonfinite_caption(captured)
    sample.check_nonfinite_material(captured)
    sample.check_hud_blend(data)
    sample.check_hud_raster()
    BedSample(data, 54).check_storage_read_order()
    BedSample(data, 54).check_description_prefix()
    BedSample(data, version).check_matrix_publication(captured)
    BedMaterialSample(data, version).check_fallback_color()
    BedMaterialSample(data, 54).check_shell_classification()
    print(f"{image}: {len(classifier_cases)} keys, 5 material cases, 2 publication cases, "
          f"3 enable values, 8 scan batches, {section_cases} section cases, storage and shell read order, description prefixes, "
          "6 HUD frames, matrix publication and retention, 7 background bounds, nonfinite glyph routing, HUD blend and "
          "256 glyph and 32 backdrop draws checking raster state")


def check_layout(image, version, executable):
    sample = BedSample(image.read_bytes(), version)
    sample.glyph_width = 7.125
    sample.glyph_line_height = 12
    sample.text_line_height = 10.8984375
    inputs, expected = [], []

    def frame(position, categories=(), *, distance=False, mode=0, eye_offset=0,
              view_position=(0, 0, 0), model_view=IDENTITY, projection=IDENTITY, viewport=(160, 100)):
        actual_eye_offset = eye_offset if version >= 26 else 0
        record = (int(distance), int(mode != 0), actual_eye_offset, *viewport,
                  *position, *view_position, *model_view, *projection, len(categories))
        inputs.append(" ".join(map(str, (*record, *(value for material in categories for value in material)))))
        events = sample.draw(position, categories, distance=distance, mode=mode, eye_offset=eye_offset,
                             view_position=view_position, model_view=model_view,
                             projection=projection, viewport=viewport)
        tokens = [int(bool(events))]
        for kind, *event in events:
            if kind == "box":
                x, y, width, height, corners, color = event
                assert corners == (5, 5, 5, 5) and sample.final_color == color
                tokens.extend((kind, x, y, width, height, corners[0], *color, *sample.outline[:4],
                               sample.outline[4] * 0.25))
            else:
                content, x, y, size, argb = event
                tokens.extend((kind, (content.hex() or "-") if kind == "text" else content, x, y, size, argb))
        if distance and events:
            assert sample.distance_measurements == [sample.distance_text] * 2
        expected.append(tokens)

    materials = tuple((category, 0x80000100 + category) for category in range(8))
    for z in (-1.5001, -1.5, 0.5, 0.5001):
        frame((-0.5, -1, z))
    for categories in ((), materials[:1], materials[1:2], materials[2:4], materials):
        for distance in (False, True):
            frame((-0.125, -1.25, -0.375), categories, distance=distance, mode=2, eye_offset=0.375)

    model = (0.6, 0.8, 0.05, 0.0, -0.8, 0.6, 0.1, 0.05,
             0.0, -0.1, 1.0, 0.1, 0.35, -0.4, 0.1, 0.95)
    perspective = (1.5, -0.25, 0.0, 0.04, 0.0, 0.75, 0.0, 0.0,
                   0.2, 0.4, 0.6, 0.2, -0.15, 0.6, 0.3, 1.5)
    for projection in (IDENTITY, perspective, tuple(-value for value in perspective)):
        for position in ((7.75, 14.75, 9.75), (7.125, 15.25, 9.75), (12, 12, 10)):
            frame(position, materials, distance=True, eye_offset=0.625, view_position=(8.25, 15.75, 10.25),
                  model_view=model, projection=projection, viewport=(83.25, 67.125))
    frame((-0.75, -1.125, -0.25), projection=(*IDENTITY[:15], 0))
    frame((-0.5, -1, -0.5), projection=CAMERA_PLANE_PROJECTION)

    if sample.distance_formatter:
        for value, caption in ((0.125, b"0m"), (1.125, b"1m"), (1.625, b"2m")):
            frame((value - 0.5, -1, -0.5), distance=True)
            assert sample.events[0][:2] == ("text", caption)
        frame((1e200, -1, -0.5), distance=True, projection=(1e-201, *IDENTITY[1:]))
        assert sample.events[0][:2] == ("text", b"1m")
    frame((1e29, -1, -0.5), distance=True, projection=(1e-30, *IDENTITY[1:]))
    assert sample.events[0][0] == "text" and len(sample.events[0][1]) == 30
    full_width, full_height = sample.events[-1][3:5]
    frame((1e30, -1, -0.5), distance=True, projection=(1e-31, *IDENTITY[1:]))
    assert sample.events[0][:2] == ("text", b"")
    overflow_width, overflow_height = sample.events[-1][3:5]
    assert overflow_width < full_width and overflow_height == full_height

    lines = subprocess.run([executable.resolve()], input="\n".join(inputs) + "\n", check=True,
                           capture_output=True, text=True).stdout.splitlines()
    assert len(lines) == len(expected)
    for index, (line, tokens) in enumerate(zip(lines, expected, strict=True)):
        actual = line.split()
        assert len(actual) == len(tokens), (index, actual, tokens)
        for value, token in zip(actual, tokens, strict=True):
            if isinstance(token, float):
                if math.isnan(token):
                    assert math.isnan(float(value)), (index, actual, tokens)
                else:
                    assert struct.pack("<f", float(value)) == struct.pack("<f", token), (index, actual, tokens)
            else:
                assert value == str(token), (index, actual, tokens)
    print(f"{image}: {len(expected)} C++ HUD layout frames match")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("legacy", type=Path)
    parser.add_argument("modern", type=Path)
    parser.add_argument("--layout-exe", type=Path)
    args = parser.parse_args()
    check(args.legacy, 15)
    check(args.modern, 54)
    if args.layout_exe:
        check_layout(args.legacy, 15, args.layout_exe)
        check_layout(args.modern, 54, args.layout_exe)


if __name__ == "__main__":
    main()
