"""Compare HUD font measurement, icon geometry, immediate text and batched text in both captures."""

import argparse
from pathlib import Path
import random
import re
import struct
import subprocess
import sys

from unicorn import Uc, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_R12, UC_X86_REG_RDI, UC_X86_REG_RSI,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM0, UC_X86_REG_XMM3,
)

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from image_index import Image
from module_index import load_base


HISTORY_COLOR = 0x80123456


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def f32(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


class Sample:
    memory = 0x600000
    stop = memory
    record_glyph = memory + 0x10
    text = memory + 0x1000
    callback = memory + 0x2000
    owner = memory + 0x2100
    pen = memory + 0x2200
    ordinal = memory + 0x2210
    stack = memory + 0x7ff8
    type0 = memory + 0x10000
    type1 = memory + 0x30000
    vtable = memory + 0x50000
    heap = memory + 0x60000
    allocation_end = memory + 0x400000

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.base = load_base(image)
        self.cpu.mem_map(self.base, len(image.data))
        self.cpu.mem_write(self.base, image.data)
        self.cpu.mem_map(self.memory, self.allocation_end - self.memory)
        self.next_allocation = self.heap

        for rva, callback in (
            (0x422600, self.allocate), (0x4226e0, lambda: None), (0x4643c0, self.copy),
            (0x4643d0, self.copy), (0x4643e0, self.fill), (0x464420, self.length),
        ):
            self.stub(self.base + rva, callback)

        self.put("B", self.text, 0)
        self.call(0x45d0, self.type0, self.text, budget=1000000)
        self.put("B", self.text, 1)
        self.call(0x45d0, self.type1, self.text, budget=1000000)
        (original_vtable,) = self.get("Q", self.type0)
        self.cpu.mem_write(self.vtable, bytes(self.cpu.mem_read(original_vtable, 0x88)))
        self.put("Q", self.vtable, self.record_glyph)
        self.put("Q", self.type0, self.vtable)
        self.put("Q", self.callback, self.base + 0x465ce0)
        self.put("Q", self.callback + 8, self.type0)
        self.put("QQ", self.callback + 0x40, self.pen, self.ordinal)
        self.put("Q", self.owner + 0x20, self.callback)
        self.stub(self.record_glyph, self.geometry)

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def registers(self, *names):
        return (self.cpu.reg_read(register) for register in names)

    def result(self, register, value):
        self.cpu.reg_write(register, value)

    def stub(self, address, callback):
        def execute(_, _address, _size, _data):
            callback()
            (sp,) = self.registers(UC_X86_REG_RSP)
            self.result(UC_X86_REG_RSP, sp + 8)
            self.result(UC_X86_REG_RIP, self.get("Q", sp)[0])

        self.cpu.hook_add(UC_HOOK_CODE, execute, begin=address, end=address)

    def allocate(self):
        (size,) = self.registers(UC_X86_REG_RCX)
        address = self.next_allocation
        self.next_allocation += (size + 15) & ~15
        assert 0 < size and self.next_allocation <= self.allocation_end
        self.result(UC_X86_REG_RAX, address)

    def copy(self):
        dest, source, size = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        self.cpu.mem_write(dest, bytes(self.cpu.mem_read(source, size)))
        self.result(UC_X86_REG_RAX, dest)

    def fill(self):
        dest, value, size = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        self.cpu.mem_write(dest, bytes([value & 0xff]) * size)
        self.result(UC_X86_REG_RAX, dest)

    def length(self):
        (address,) = self.registers(UC_X86_REG_RCX)
        assert address == self.text
        raw = bytes(self.cpu.mem_read(address, 0x1000))
        self.result(UC_X86_REG_RAX, raw.index(b"\0"))

    def geometry(self):
        font, sp = self.registers(UC_X86_REG_RCX, UC_X86_REG_RSP)
        assert font == self.type0
        (glyph,) = self.get("B", sp + 0x28)
        (x,) = self.get("f", sp + 0x30)
        if not self.has_glyph(self.type0, 0x10100, glyph):
            glyph = ord("?")
        self.drawn.extend((glyph, bits(x * self.scale)))

    def has_glyph(self, font, table, index):
        x, y, width, height, _, _, advance = self.get("7i", font + table + index * 32)
        return any((x, y, width, height, advance))

    def call(self, rva, rcx, rdx=0, r8=0, r9=0, *, size=0.0, budget=50000):
        self.put("Q", self.stack, self.stop)
        for register, value in (
            (UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, rcx), (UC_X86_REG_RDX, rdx),
            (UC_X86_REG_R8, r8), (UC_X86_REG_R9, r9),
            (UC_X86_REG_XMM1, bits(size)), (UC_X86_REG_XMM2, bits(size)),
        ):
            self.result(register, value)
        self.cpu.emu_start(self.base + rva, self.stop, count=budget)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.stop, hex(rva)
        return self.cpu.reg_read(UC_X86_REG_XMM0) & 0xffffffff

    def measure(self, text, size, icon):
        self.cpu.mem_write(self.text, text + b"\0")
        width = self.call(0xebd0, self.type0, self.text, r9=0x7fffffff, size=size)
        height = self.call(0xcb40, self.type0, size=size)
        self.drawn = []
        self.put("f", self.pen, 0.0)
        self.put("I", self.ordinal, 0)
        base_size = self.get("f", self.type0 + 0x12880)[0]
        self.scale = f32((11.0 if size == -1 else f32(size)) / base_size)
        self.call(0xea50, self.type0, self.text, len(text.split(b"\0", 1)[0]), self.owner)
        self.put("BB", self.text, icon, 0)
        icon_width = self.call(0xef60, self.type1, self.text, size=size)
        icon_glyph = icon if self.has_glyph(self.type1, 0x12100, icon) else ord(" ")
        return [width, height, icon_width, icon_glyph, *self.drawn]

    def icon_bounds(self, glyph, size):
        vectors = self.memory + 0x3000
        vertices = vectors + 0x100
        # Each vector has capacity for one glyph's positions, UVs or indices.
        for index in range(3):
            buffer = vertices + index * 0x40
            self.put("3Q", vectors + index * 24, buffer, buffer, buffer + 0x40)
        self.put("B7xf4xf4xH", self.stack + 0x28, glyph, 0.0, 0.0, 0)
        self.call(0x156e0, self.type1, vectors, vectors + 24, vectors + 48)
        assert self.get("Q", vectors + 8) == (vertices + 32,)
        right, top, _, bottom, left, _, _, _ = self.get("8f", vertices)
        # The fallback space collapses to one point and has no visible bounds.
        if right == left and bottom == top:
            return [0, 0, 0, 0]
        base_size, = self.get("f", self.type1 + 0x12880)
        scale = f32((11.0 if size == -1.0 else size) / base_size)
        return [bits(value * scale) for value in (left, top, right - left, bottom - top)]

    def text_batch(self, text, size, remaining, flags, argb, *, position=(3.0, 7.0)):
        capacity = 9999
        queue = self.allocation_end - 0xa0000
        limit = queue + capacity * 64
        context = self.memory + 0x4000
        color = context + 0x200
        self.cpu.mem_write(self.text, text + b"\0")
        if remaining is not None:
            self.put("3Q", self.type0 + 0x128d0, queue, limit - remaining * 64, limit)
        start, = self.get("Q", self.type0 + 0x128d8)
        self.put("B", self.type0 + 0x12898, 1)
        self.put("3B", self.type0 + 0x1299c, *flags)
        self.put("B", context + 0x12c, 1)
        self.put("I", color, argb)
        x, y = position
        self.put("f4xf4xQ", self.stack + 0x28, y, size, color)
        self.result(UC_X86_REG_XMM3, bits(x))
        self.call(0x195a0, self.type0, context, self.text)
        end, = self.get("Q", self.type0 + 0x128d8)
        return range(start, end, 64), (limit - end) // 64

    def unformatted_batch(self, text, size, remaining=None):
        records, available = self.text_batch(text, size, remaining, (0, 0, 0), 0xff123456)
        scale = f32(size / self.get("f", self.type0 + 0x12880)[0])
        result = [available]
        for record in records:
            x, y, pen, offset = self.get("4f", record)
            recorded_size, byte = self.get("fI", record + 0x20)
            assert (x, y, offset, recorded_size) == (3.0, 7.0, 0.0, size)
            width, height = self.get("2i", self.type0 + 0x10108 + byte * 32)
            result.extend((byte, bits(pen * scale), int(width > 0 and height > 0)))
        return result


class ImmediateSample(Sample):
    text = Sample.memory + 0x60000
    heap = Sample.memory + 0x70000
    allocation_end = Sample.memory + 0x600000

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", self.type0, self.base + 0x465af0)
        self.put("B", self.type0 + 0x12898, 1)
        self.first_scratch_allocation = self.next_allocation
        queue = self.memory + 0x52000
        self.batch_pointers = (queue, queue + 64, queue + 128)
        self.put("3Q", self.type0 + 0x128d0, *self.batch_pointers)

    def length(self):
        address, = self.registers(UC_X86_REG_RCX)
        assert address == self.text
        raw = bytes(self.cpu.mem_read(address, self.heap - self.text))
        self.result(UC_X86_REG_RAX, raw.index(b"\0"))

    def run_until(self, start, stop):
        self.cpu.emu_start(self.base + start, self.base + stop, count=50_000_000)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + stop, hex(stop)
        return self.cpu.reg_read(UC_X86_REG_RSP)

    def vector(self, sp, offset):
        first, end = self.get("2Q", sp + offset)
        return bytes(self.cpu.mem_read(first, end - first))

    def fragment(self, text, *, section_colors=False, history_colors=False, brace_colors=False, position=(3.0, 7.0)):
        self.next_allocation = self.first_scratch_allocation
        assert len(text) < self.heap - self.text
        self.cpu.mem_write(self.text, text + b"\0")
        self.put("3B", self.type0 + 0x1299c, brace_colors, section_colors, history_colors)
        context = self.memory + 0x4000
        color = context + 0x200
        self.put("B", context + 0x12c, 0)
        self.put("I", color, 0x80123456)
        self.put("Q", self.stack, self.stop)
        x, y = position
        self.put("f4xf4xQ", self.stack + 0x28, y, 11.0, color)
        for register, value in (
            (UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.type0), (UC_X86_REG_RDX, context),
            (UC_X86_REG_R8, self.text), (UC_X86_REG_XMM3, bits(x)),
        ):
            self.result(register, value)

        # Follow the low-capability branch and collect the colors before upload.
        sp = self.run_until(0x195a0, 0x14746)
        colors = self.vector(sp, 0x40)
        # Resume at the geometry cache-miss path with the same frame. Skip GL and cache insertion.
        sp = self.run_until(0x149f2, 0x14e04)
        positions = self.vector(sp, 0x40)
        uvs = self.vector(sp, 0x60)
        indices = self.vector(sp, 0xa0)
        ordinal, = self.get("I", sp + 0xdc)
        assert self.get("3Q", self.type0 + 0x128d0) == self.batch_pointers
        return ordinal, positions, uvs, colors, indices


class HistorySample(Sample):
    def history_batch(self, text, size, remaining=None):
        records, available = self.text_batch(text, size, remaining, (0, 0, 1), HISTORY_COLOR)
        result = []
        for record in records:
            glyph, = self.get("I", record + 0x24)
            pen, = self.get("I", record + 8)
            result.extend((glyph, pen, *self.get("4I", record + 0x10)))
        return [*result, available]

    def history_immediate(self, text, size):
        self.cpu.mem_write(self.text, text + b"\0")
        self.put("B", self.type0 + 0x12898, 1)
        self.put("3B", self.type0 + 0x1299c, 0, 0, 1)
        width = self.call(0xebd0, self.type0, self.text, r9=0x7fffffff, size=size)
        length = len(text.split(b"\0", 1)[0])
        if not length:
            return [width]

        context = self.memory + 0x4000
        color = context + 0x200
        self.put("I", color, HISTORY_COLOR)
        self.put("f4xf4xQ", self.stack + 0x28, 7.0, size, color)
        for register, value in (
            (UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.type0), (UC_X86_REG_RDX, context),
            (UC_X86_REG_R8, self.text), (UC_X86_REG_XMM3, bits(3.0)),
        ):
            self.result(register, value)
        # Run the immediate entry through its vertex-color pass, stopping before the GL upload.
        self.cpu.emu_start(self.base + 0x143d0, self.base + 0x14746, count=100000)
        sp, ip = self.registers(UC_X86_REG_RSP, UC_X86_REG_RIP)
        assert ip == self.base + 0x14746, hex(ip)
        first, end = self.get("2Q", sp + 0x40)
        assert (end - first) % 64 == 0
        colors = []
        for address in range(first, end, 64):
            vertices = self.get("16I", address)
            assert vertices == vertices[:4] * 4
            colors.append(vertices[:4])

        # Replay the same entry's geometry callback setup and walk, skipping GPU buffer setup.
        self.drawn = []
        self.scale = 1.0
        for register, value in ((UC_X86_REG_RDI, self.type0), (UC_X86_REG_RSI, self.text),
                                (UC_X86_REG_R12, length)):
            self.result(register, value)
        self.cpu.emu_start(self.base + 0x14d49, self.base + 0x14e04, count=100000)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + 0x14e04
        assert len(self.drawn) == 2 * len(colors)
        result = [width]
        for index, color in enumerate(colors):
            result.extend((*self.drawn[index * 2:index * 2 + 2], *color))
        return result


class FormattedSample(Sample):
    batch = Sample.memory + 0x51000
    anchor = Sample.memory + 0x4000
    color = anchor + 64

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", self.type0, self.base + 0x465af0)
        self.put("B", self.type0 + 0x12898, 1)
        self.put("B", self.type0 + 0x128a8, 1)
        self.put("H", self.type0 + 0x1299c, 0x101)
        self.put("I", self.color, 0xff123456)
        self.stub(self.base + 0x428a40, self.parse_hex)

    def length(self):
        address, = self.registers(UC_X86_REG_RCX)
        assert self.memory <= address < self.allocation_end
        text = bytes(self.cpu.mem_read(address, min(512, self.allocation_end - address)))
        self.result(UC_X86_REG_RAX, text.index(b"\0"))

    def parse_hex(self):
        address, _, base = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        assert base == 16
        header, = self.get("B", address)
        if header & 1:
            length, raw = self.get("2Q", address + 8)
        else:
            length, raw = header >> 1, address + 1
        text = bytes(self.cpu.mem_read(raw, length))
        assert self.get("B", raw + length) == (0,)
        match = re.match(rb"\s*([+-]?)(?:0[xX])?([0-9a-fA-F]+)", text)
        assert match, text
        number = int(match[2], 16)
        if match[1] == b"-":
            number = -number
        assert -(1 << 31) <= number < (1 << 31), text
        self.result(UC_X86_REG_RAX, number & 0xffffffff)

    def measure_and_draw(self, text, size, *, brace_colors=True):
        self.cpu.mem_write(self.text, text + b"\0")
        self.put("B", self.type0 + 0x1299c, 1)
        width = self.call(0xebd0, self.type0, self.text, r9=0x7fffffff, size=size)
        self.put("B", self.type0 + 0x1299c, brace_colors)
        self.put("3Q", self.type0 + 0x12920, self.batch, self.batch, self.batch + 0xf000)
        self.put("Qf4xQB7xf4xB", self.stack + 0x28, self.text, size, self.color, 0, 0.0, 0)
        self.call(0x19ea0, self.type0, self.anchor, self.anchor, self.anchor + 24, budget=500000)
        end, = self.get("Q", self.type0 + 0x12928)
        result = [width]
        for address in range(self.batch, end, 112):
            glyph, = self.get("I", address + 0x44)
            pen, = self.get("f", address + 0x28)
            result.extend((glyph, bits(pen * size / 128.0), *self.get("3I", address + 0x30)))
        return result


def formatted_cases():
    patterns = (b"", b"aV", b"A{FF0055}V{0}W", b"{3f}a{0012AB}y", b"A{123456", b"a{FFa{44}To",
                b"a\xc2\xa7rA", b"\xc2\xa7dPeer", b"\xc2\xa7ZVV", b"a\xc2\xa7\xc2\xa7cX",
                b"{112233}A\xc2\xa7fX{ed34}To", b"A\xc2\xa7", b"{-1}?", b"{+0Xff}A", b"&4A",
                b"A{" + b"0" * 12 + b"FF22}V", b"{ +0X" + b"0" * 48 + b"12ab}A",
                b"{-" + b"0" * 24 + b"f}W", b"{" + b" " * 24 + b"ff}X",
                "{3f44ae}Áé中文V".encode())
    for size in (8.0, 7.25, 12.0):
        for text in patterns:
            yield text, size
        for code in b"0123456789abcdefrAB?":
            yield b"a\xc2\xa7" + bytes([code]) + b"Vxy", size


def history_cases():
    glyphs = (
        b"", b"\0&aX", b"A&a\0V&r?", b"AV", b"A&aV&rQ", b"A\\V", b"&&aX", b"&a&cX&r",
        b"\\&aX", b"\\\\&aX", b"\\\\\\&aX", b"&a\\&rQ", b"&a\\Q&rX", b"A&", b"A\\",
        b"&a", b" ", b"&a A\t\n\r\v\f &rV", b"{112233}A\xc2\xa7aX", b"A\xc2\xa7V",
        b"\xe1&aV", b"&\xf0X", b"\\\xe1&6X", "é &2安 &a😀&rV".encode(),
    )
    for size in (-1.0, 7.25, 128.0):
        for text in glyphs:
            yield text, size
    for value in range(1, 256):
        yield b"A&" + bytes([value]) + b"V&rQ", 8.0


def trace_history(executable, mode, cases, *args):
    serialized = "".join(f"{size} {available} {text.hex() or '-'}\n" for text, size, available in cases)
    output = subprocess.run([executable.resolve(), mode, *args], input=serialized,
                            capture_output=True, text=True, check=True).stdout.splitlines()
    assert len(output) == len(cases), (mode, len(output), len(cases))
    return [list(map(int, line.split())) for line in output]


def compare_history(executable, image, path):
    sample = HistorySample(image)
    immediate = [(text, size, 0) for text, size in history_cases()]
    for case, actual in zip(immediate, trace_history(executable, "history-immediate", immediate)):
        expected = sample.history_immediate(*case[:2])
        assert actual == expected, ("history-immediate", case, actual, expected)

    batch = [(text, size, 9999) for text, size in history_cases()]
    batch.extend((text, 8.0, available) for available in (0, 1, 2, 3, 4)
                 for text in (b"", b"&a", b"&aA", b"&aAV", b"\\&a", b"A\0&rV"))
    for case, actual in zip(batch, trace_history(executable, "history-batch", batch)):
        expected = sample.history_batch(*case)
        assert actual == expected, ("history-batch", case, actual, expected)

    shared = ((b"&aA", 8.0, 0), (b"&r", 8.0, 0), (b"&cAV&rQ", 8.0, 0),
              (b"\\&a", 7.25, 0), (b"A\0V", 7.25, 0), (b"X", 7.25, 0), (b"Y", 7.25, 0))
    remaining = 5
    for case, actual in zip(shared, trace_history(executable, "history-batch-rows", shared, str(remaining))):
        expected = sample.history_batch(case[0], case[1], remaining)
        assert actual == expected, ("history-batch-rows", case, actual, expected)
        remaining = None
    print(f"{path}: {len(immediate)} history widths and immediate runs, "
          f"and {len(batch) + len(shared)} history batches match")


def compare_width_cache(executable, image, path):
    sample = Sample(image)
    flags = {"raw": (0, 0, 0), "panel": (0, 0, 1), "formatted": (1, 1, 0)}
    commands = []
    native_widths = []

    def measure(mode, text, base_width, size=128.0):
        sample.put("3B", sample.type0 + 0x1299c, *flags[mode])
        sample.cpu.mem_write(sample.text, text + b"\0")
        actual = sample.call(0xebd0, sample.type0, sample.text, r9=0x7fffffff, size=size)
        expected = bits(base_width * (11.0 if size == -1.0 else size) / 128.0)
        assert actual == expected, (path, mode, text, size, actual, expected)
        command = f"{mode} {size:.9g} {text.hex() or '-'}"
        commands.append(command)
        native_widths.append((command, actual))

    def maintain(count, *expected_ages):
        if count:
            commands.append(f"phase6 {count}")
        for _ in range(count):
            sample.call(0xe6f0, sample.type0)
        node, = sample.get("Q", sample.type0 + 0x68)
        ages = []
        while node:
            ages.append(sample.get("i", node + 0x1c)[0])
            node, = sample.get("Q", node)
        assert sorted(ages) == list(expected_ages), (path, count, ages, expected_ages)

    # The raw width has its own entry. The two other modes share an entry despite different parsing.
    mixed = b"A{12}V&cQ\xc2\xa7aF"
    measure("raw", mixed, 833.0)
    measure("raw", mixed + b"\0suffix", 833.0, 64.0)
    measure("formatted", mixed, 512.0)
    measure("panel", mixed, 512.0)
    maintain(0, 100, 100)

    maintain(99, 1, 1)
    measure("panel", mixed, 512.0, 64.0)
    maintain(0, 1, 100)
    maintain(1, 99)
    measure("raw", mixed, 833.0, -1.0)
    maintain(99, 1)

    # Fill the shared entry in the opposite order after expiration, including a size-zero call.
    measure("panel", mixed, 673.0, 0.0)
    measure("formatted", mixed, 673.0, -1.0)
    measure("panel", b"", 0.0)
    maintain(0, 1, 100)
    maintain(100)
    measure("formatted", mixed, 512.0)
    measure("raw", b"12345678W", 760.0)
    measure("raw", b"12345678i", 667.0)
    maintain(0, 100, 100, 100)
    lines = subprocess.run([executable.resolve(), "width-cache"], input="\n".join(commands) + "\n",
                           capture_output=True, text=True, check=True).stdout.splitlines()
    assert len(lines) == len(native_widths), (path, len(lines), len(native_widths))
    for (command, expected), line in zip(native_widths, lines):
        actual = int(line)
        assert actual == expected, (path, command, actual, expected)
    print(f"{path}: type-0 width cache lookup order, formatting aliases and expiration match")


def compare_immediate_indices(image, path):
    sample = ImmediateSample(image)
    cycle = (1 << 16) // 4

    def check_fragment(text, expected, **formatting):
        ordinal, positions, uvs, colors, indices = sample.fragment(text, **formatting)
        assert (ordinal, len(positions), len(uvs), len(colors), len(indices)) == (
            expected, expected * 32, expected * 32, expected * 64, expected * 12,
        )
        for ordinal, quad in enumerate(struct.iter_unpack("<6H", indices)):
            base = (ordinal * 4) & 0xffff
            assert quad == (base + 3, base + 1, base, base + 3, base + 2, base + 1), ordinal
        return positions, uvs, colors, indices

    def indexed_vertices(buffers, ordinal):
        positions, uvs, colors, indices = buffers
        return tuple((positions[index * 8:index * 8 + 8], uvs[index * 8:index * 8 + 8],
                      colors[index * 16:index * 16 + 16])
                     for index in struct.unpack_from("<6H", indices, ordinal * 12))

    for count in (9999, 10000):
        check_fragment(b"A" * count, count)

    prefix = b"A V"
    tokens = bytes.fromhex("c3a9 e4b8ad f09f9880 c2a7 61")  # é中😀§a
    plain = check_fragment(prefix + tokens + b"Q", 9)
    formatted = check_fragment(prefix + tokens + b"Q", 7, section_colors=True)
    assert plain[0][:6 * 32] == formatted[0][:6 * 32]
    assert plain[1][:6 * 32] == formatted[1][:6 * 32]
    space = struct.unpack_from("<8f", plain[0], 32)
    assert space == space[:2] * 4

    raw_wrap = check_fragment(prefix + b"x" * (cycle - 8) + tokens + b"Q", cycle + 1)
    assert indexed_vertices(raw_wrap, cycle) == indexed_vertices(raw_wrap, 0)

    history = check_fragment(b"A\\& V" + b"x" * (cycle - 4) + b"&cQ", cycle + 1, history_colors=True)
    colors = history[2]
    assert colors[cycle * 64:(cycle + 1) * 64] != colors[:64]
    assert indexed_vertices(history, cycle) == indexed_vertices(history, 0)

    text = prefix + b"x" * (cycle - 6) + tokens + b"ZJQ" + b"y" * (cycle - 3) + b"BSR"
    wrapped = check_fragment(text, cycle * 2 + 3, section_colors=True)
    positions, uvs, colors, _ = wrapped
    for offset in (cycle, 2 * cycle):
        assert positions[offset * 32:offset * 32 + 96] != positions[:96]
        assert uvs[offset * 32:offset * 32 + 96] != uvs[:96]
        assert colors[offset * 64:offset * 64 + 192] != colors[:192]
        for ordinal in range(3):
            assert indexed_vertices(wrapped, offset + ordinal) == indexed_vertices(wrapped, ordinal)
    assert indexed_vertices(check_fragment(prefix, 3), 0) == indexed_vertices(wrapped, 0)
    with_braces = b"{00CC55}A\xc2\xa7cV"
    section = check_fragment(with_braces, 10, section_colors=True)
    assert check_fragment(with_braces, 10, section_colors=True, brace_colors=True) == section
    print(f"{path}: type-0 immediate indices match across ten fragments, including literal braces and two wraps")


def cases(image):
    # The type 1 record at index 0x3b ends before the object's non-metric fields.
    for index in range(256):
        yield bytes([index]), 7.0, index % 0x3c
    for size in (-1.0, 0.0, 0.375, 7.25, 10.9, 128.0):
        for text in (b"", b"AVAV To WA", b"\t\n\rA", b"  i ", b"Ab\0\xffC", b"A\xe2\0B", b"\xf0",
                     b"\xe1\xff", b"\xffX", b"\xb0X", b"A\xc2\xa7V", b"\xc2\xa7", b"\xc2\xa7\xc2\xa7",
                     b"{abc} &7 \\r", "Café ✓ 中文 😀 20°".encode()):
            yield text, size, ord(";")
    metrics = 0x49c010
    (glyph_count,) = struct.unpack(">I", image.read(metrics + 16, 4))
    kerning = metrics + 20 + glyph_count * 29
    (pair_count,) = struct.unpack(">I", image.read(kerning, 4))
    for left, right, _ in struct.iter_unpack(">BBi", image.read(kerning + 4, pair_count * 6)):
        yield bytes([left, right, ord(".")]), 11.0, ord(" ")
    rng = random.Random(128)
    for _ in range(160):
        text = bytes(rng.choices(range(1, 256), k=rng.randint(2, 80)))
        yield text, rng.uniform(1.0, 20.0), ord("!")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    for path in args.images:
        image = Image(path)
        inputs = [(text, f32(size), icon) for text, size, icon in cases(image)]
        serialized = "".join(f"{size:.9g} {icon} {text.hex() or '-'}\n" for text, size, icon in inputs)
        lines = subprocess.run([args.executable.resolve()], input=serialized, capture_output=True,
                               text=True, check=True).stdout.splitlines()
        assert len(lines) == len(inputs)
        sample = Sample(image)
        for original, line in zip(inputs, lines):
            expected = sample.measure(*original)
            actual = list(map(int, line.split()))
            assert actual == expected, (path, original, actual, expected)
        print(f"{path}: {len(inputs)} text, pen and icon cases match")
        icons = [(glyph, f32(size)) for size in (-1.0, 0.0, 0.375, 7.25, 8.0, 10.9, 11.0, 128.0)
                 for glyph in range(0x3c)]
        serialized = "".join(f"{size:.9g} {glyph} -\n" for glyph, size in icons)
        lines = subprocess.run([args.executable.resolve(), "icon-bounds"], input=serialized,
                               capture_output=True, text=True, check=True).stdout.splitlines()
        assert len(lines) == len(icons)
        for original, line in zip(icons, lines):
            expected = sample.icon_bounds(*original)
            actual = list(map(int, line.split()))
            assert actual == expected, (path, original, actual, expected)
        print(f"{path}: {len(icons)} icon bounds match the captured quad geometry")
        batch = [(text, size, 9999) for text, size, _ in inputs]
        batch.extend((text, 9.5, available) for available in (0, 1, 2, 4)
                     for text in (b"", b"A", b"AV", b"AV\0C", b"\xc2\xa7A"))
        serialized = "".join(f"{size:.9g} {remaining} {text.hex() or '-'}\n"
                             for text, size, remaining in batch)
        lines = subprocess.run([args.executable.resolve(), "batch"], input=serialized,
                               capture_output=True, text=True, check=True).stdout.splitlines()
        assert len(lines) == len(batch)
        for original, line in zip(batch, lines):
            expected = sample.unformatted_batch(*original)
            actual = list(map(int, line.split()))
            assert actual == expected, (path, original, actual, expected)
        print(f"{path}: {len(batch)} raw-byte batches, glyph positions and capacity checks match")
        # One cursor across module, title, FPS and notification fragments. A rejected fragment
        # leaves the remaining slots available for the next fragment, including after long rows.
        shared_batches = (
            (9999, [(b"Module", 10.0), (b"aV", 9.0), (b"1 FPS", 9.0), (b"Title", 7.0), (b"Caf\xc3\xa9", 7.0)]),
            (12, [(b"Mod", 10.0), (b"A version number", 9.0), (b"1 FPS", 9.0), (b"\xc2\xa7A", 7.0),
                  (b"To", 7.0), (b"A\0V", 7.0), (b"X", 7.0), (b"", 7.0)]),
            (2, [(b"Not enough room", 10.0), (b"", 9.0), (b"\xc3\xa9", 7.0), (b"V", 7.0)]),
        )
        for remaining, fragments in shared_batches:
            serialized = "".join(f"{size:.9g} 0 {text.hex() or '-'}\n" for text, size in fragments)
            lines = subprocess.run([args.executable.resolve(), "batch-rows", str(remaining)], input=serialized,
                                   capture_output=True, text=True, check=True).stdout.splitlines()
            assert len(lines) == len(fragments)
            for (text, size), line in zip(fragments, lines):
                expected = sample.unformatted_batch(text, size, remaining)
                actual = list(map(int, line.split()))
                assert actual == expected, (path, text, remaining, actual, expected)
                remaining = None
        print(f"{path}: {sum(len(fragments) for _, fragments in shared_batches)} shared-cursor fragments match")
        formatted = list(formatted_cases())
        text = "".join(f"{size} 0 {value.hex() or '-'}\n" for value, size in formatted)
        sample = FormattedSample(image)
        for mode, brace_colors in (("formatted", True), ("formatted-section", False)):
            lines = subprocess.run([args.executable.resolve(), mode], input=text, capture_output=True,
                                   text=True, check=True).stdout.splitlines()
            assert len(lines) == len(formatted)
            for original, line in zip(formatted, lines):
                expected = sample.measure_and_draw(*original, brace_colors=brace_colors)
                actual = list(map(int, line.split()))
                assert actual == expected, (path, mode, original, actual, expected)
        print(f"{path}: {2 * len(formatted)} formatted widths, glyph positions and colors match")
        compare_history(args.executable, image, path)
        compare_width_cache(args.executable, image, path)
        compare_immediate_indices(image, path)


if __name__ == "__main__":
    main()
