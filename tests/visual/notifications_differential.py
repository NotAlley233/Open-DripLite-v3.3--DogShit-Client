"""Compare HUD notification rows and timing state against both images."""

import argparse
import sys
import ctypes as c
from itertools import product
import math
from pathlib import Path
import random
import struct
import subprocess
from typing import NamedTuple

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, Uc
from unicorn.x86_const import (
    UC_X86_REG_R15, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RCX, UC_X86_REG_RDI,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0,
    UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3, UC_X86_REG_XMM6, UC_X86_REG_XMM11,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_mask_differential import Color, Row, record_bits
from tests.visual.hud_font_metrics_differential import Image, Sample as FontSample, bits, f32


class Text(c.Structure):
    _fields_ = [("text", c.c_char_p), ("x", c.c_float), ("y", c.c_float),
                ("size", c.c_float), ("argb", c.c_uint32)]


class Notice(c.Structure):
    _fields_ = [("title", c.c_char_p), ("message", c.c_char_p),
                ("animation", c.c_uint64), ("countdown", c.c_uint64), ("duration", c.c_uint64),
                ("width", c.c_float), ("glyph_width", c.c_float),
                ("kind", c.c_uint32), ("glyph", c.c_uint8), ("expiring", c.c_uint8)]


class Event(c.Structure):
    _fields_ = [("size", c.c_uint32), ("title", c.c_char_p), ("message", c.c_char_p),
                ("kind", c.c_uint32), ("glyph", c.c_uint8), ("lowercase", c.c_uint8)]


class Frame(c.Structure):
    _fields_ = [("size", c.c_uint32), ("time", c.c_uint64),
                ("width", c.c_float), ("height", c.c_float), ("line", c.c_float),
                ("accent", Color), ("notices", c.POINTER(Notice)), ("count", c.c_size_t)]


class Rows(c.Structure):
    _fields_ = [("background", Row), ("progress", Row), ("color", Color),
                ("title", Text), ("message", Text), ("glyph", c.c_uint8)]


class Entry(NamedTuple):
    title: bytes | None
    message: bytes | None
    animation: int
    countdown: int
    duration: int
    width: float
    glyph_width: float
    kind: int
    glyph: int
    expiring: int = 0


class Client:
    def __init__(self, dll):
        self.dll = c.CDLL(str(dll.resolve()))
        self.build = self.dll.opendrip_build_hud_notices
        self.build.argtypes = [c.POINTER(Frame), c.POINTER(Rows), c.c_size_t, c.POINTER(c.c_size_t)]
        assert self.build(None, None, 0, None) == 1
        post = self.dll.opendrip_jvm_post_notice
        post.argtypes = [c.POINTER(Event)]
        assert post(None) == 1
        assert post(c.byref(Event(c.sizeof(Event), None, None, 0x3472a2e5, 46, 0))) == 3

    @staticmethod
    def geometry(row):
        return (record_bits(c.string_at(c.addressof(row), 20)),
                (row.all_corners, row.ordinary_mask, row.post_color))

    @staticmethod
    def text(text):
        values = struct.pack("<3f", text.x, text.y, text.size)
        return text.text, record_bits(values), text.argb

    def run(self, entries, times, viewport, accent, raw_viewport=None):
        notices = (Notice * len(entries))(*(Notice(*entry) for entry in entries))
        output = (Rows * len(entries))()
        count = c.c_size_t()
        for now in times:
            frame = Frame(c.sizeof(Frame), now, *viewport, Color(*accent), notices, len(entries))
            assert self.build(c.byref(frame), output, len(output), c.byref(count)) == 0
            yield ([(self.geometry(row.background), self.geometry(row.progress),
                     record_bits(bytes(row.color)), self.text(row.title) if row.title.text is not None else None,
                     self.text(row.message), row.glyph)
                    for row in output[:count.value]],
                   [(entry.animation, entry.expiring) for entry in notices])


class Sample:
    base = 0x2000000
    config = base + 0x1000
    context = base + 0x2000
    window = base + 0x3000
    hud = base + 0x4000
    queue = base + 0x5000
    list = base + 0x6000
    objects = base + 0x7000
    strings = base + 0x8000
    vtable = base + 0x9000
    heap = base + 0xA000
    stack = base + 0x30008
    font = base + 0x31000
    glyph_font = base + 0x44000
    exit = base + 0x45000

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.clock_samples = None
        self.cpu.mem_map(0, (len(image) + 4095) & ~4095)
        self.cpu.mem_write(0, image)
        self.cpu.mem_map(self.base, 0x48000)
        self.put("3Q", self.base, self.config, self.font, self.glyph_font)
        for slot, position in ((0x465688, 0), (0x4651f0, 8), (0x4651f8, 16)):
            self.put("Q", slot, self.base + position)
        self.put("Q", 0x49ed98, self.queue)
        self.put("Q", self.context + 8, self.context + 0x100)
        self.put("Q", self.context + 0x100, self.window)
        self.put("Q", self.window, self.window + 0x200)
        self.put("Q", self.window + 0x200, self.window + 0x300)
        self.put("2Q", self.window + 0x350, self.exit + 0x80, self.exit + 0x90)
        self.stub(self.exit + 0x80, lambda *_: self.set(UC_X86_REG_RAX, self.raw_height))
        self.stub(self.exit + 0x90, lambda *_: self.set(UC_X86_REG_RAX, self.raw_width))
        self.put("Q", self.font, self.vtable)
        self.put("Q", self.glyph_font, self.vtable)
        for slot, address, callback in (
            (0x20, self.exit + 16, self.line_height),
            (0x48, self.exit + 32, self.label_width),
            (0x50, self.exit + 48, self.glyph_width),
        ):
            self.put("Q", self.vtable + slot, address)
            self.stub(address, callback)
        self.put("Q", 0x48dac8, self.exit + 64)
        self.stub(self.exit + 64, self.duplicate)
        self.stub(0x422600, self.allocate)
        self.stub(0x4228c0, self.read_clock)
        self.stub(0x42d170, self.pow)

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def reg(self, register):
        return self.cpu.reg_read(register)

    def set(self, register, value):
        self.cpu.reg_write(register, value)

    def stub(self, address, callback):
        self.cpu.mem_write(address, b"\xc3")
        self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def allocate(self, *_):
        size = self.reg(UC_X86_REG_RCX)
        assert size in (0x30, 0x48, 0x60)
        address = self.next_alloc
        self.next_alloc += (size + 15) & ~15
        assert self.next_alloc < self.stack - 0x1000
        self.cpu.mem_write(address, bytes(size))
        self.set(UC_X86_REG_RAX, address)

    def duplicate(self, *_):
        self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RCX))

    def read_clock(self, *_):
        now = self.now if self.clock_samples is None else next(self.clock_samples, None)
        assert now is not None, "unexpected clock read"
        self.set(UC_X86_REG_RAX, now * 1000)

    def float_result(self, value):
        self.set(UC_X86_REG_XMM0, struct.unpack("<I", struct.pack("<f", value))[0])

    def line_height(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.font
        assert self.reg(UC_X86_REG_XMM1) & 0xffffffff == 0x40e00000
        self.float_result(self.line)

    def label_width(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.font
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == 0x40e00000
        address = self.reg(UC_X86_REG_RDX)
        if not address or self.cpu.mem_read(address, 1) == b"\0":
            self.set(UC_X86_REG_RIP, 0xebd0)
        else:
            self.float_result(self.labels[address])

    def glyph_width(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.glyph_font
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == 0x41000000
        self.float_result(self.glyphs[self.reg(UC_X86_REG_RDX)])

    def pow(self, *_):
        values = [struct.unpack("<d", struct.pack("<Q", self.reg(reg) & 0xffffffffffffffff))[0]
                  for reg in (UC_X86_REG_XMM0, UC_X86_REG_XMM1)]
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", math.pow(*values)))[0])

    def pointers(self, first, last):
        return [self.get("Q", entry)[0] for entry in range(first, last, 16)]

    def geometry(self, address):
        return (record_bits(self.cpu.mem_read(address + 0x18, 20)),
                (*self.get("2B", address + 0x2c), self.get("B", address + 0x39)[0]))

    def text(self, address):
        string, = self.get("Q", address + 8)
        x, y, color, size = self.get("4I", address + 0x10)
        text = bytes(self.cpu.mem_read(string, 64)).split(b"\0", 1)[0] if string else None
        return text, (x, y, size), color

    def run(self, entries, times, viewport, accent, raw_viewport=None):
        width, height, self.line = viewport
        if raw_viewport:
            self.raw_width, self.raw_height, scale = raw_viewport
            self.put("f", self.config + 0x640, scale)
            self.put("2d", self.window + 0xf0, float.fromhex("0x1.fffffffffffffp+1023"),
                     float.fromhex("0x1.fffffffffffffp+1023"))
        else:
            self.put("2d", self.window + 0xf0, height, width)
        self.put("3f", self.config + 0x648, *accent[:3])
        queue_list = self.list + 0x400
        self.put("2Q", self.queue + 0x98, queue_list, queue_list + 16 * len(entries))
        self.labels, self.glyphs = {}, {}
        for index, entry in enumerate(entries):
            address = self.objects + index * 0x40
            title = self.strings + index * 0x80
            message = title + 0x40
            if entry.title is not None:
                self.cpu.mem_write(title, entry.title + b"\0")
            if entry.message is not None:
                self.cpu.mem_write(message, entry.message + b"\0")
            else:
                message = 0
            self.put("Q", queue_list + index * 16, address)
            self.put("B", address, entry.glyph)
            self.put("I", address + 4, entry.kind)
            self.put("3Q", address + 8, title if entry.title is not None else 0, message, entry.animation)
            self.put("B", address + 0x20, entry.expiring)
            self.put("2Q", address + 0x28, entry.countdown, entry.duration)
            self.labels[message] = entry.width
            self.glyphs[address] = entry.glyph_width
        for frame in times:
            if isinstance(frame, int):
                self.now = frame
            else:
                self.clock_samples = iter(frame)
            self.next_alloc = self.heap
            self.put("3Q", self.hud + 0xe0, self.list, self.list, queue_list)
            self.put("Q", self.stack, self.exit)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, self.hud)
            self.set(UC_X86_REG_RDX, self.context)
            self.cpu.emu_start(0x8ac20, self.exit, count=30000)
            assert self.reg(UC_X86_REG_RIP) == self.exit
            if self.clock_samples is not None:
                assert next(self.clock_samples, None) is None, "unused clock sample"
                self.clock_samples = None
            if raw_viewport:
                assert self.get("2d", self.window + 0xf0) == (height, width)
            rows = self.pointers(*self.get("2Q", self.hud + 0xe0))
            output = []
            for background, progress in zip(rows[::2], rows[1::2]):
                labels = self.pointers(*self.get("2Q", background))
                assert len(labels) in (1, 2)
                title = self.text(labels[0]) if len(labels) == 2 else None
                message = self.text(labels[-1])
                glyph, = self.get("B", labels[-1] + 0x20)
                assert self.get("3f", labels[-1] + 0x28) == (0.5, 8.0, 3.0)
                output.append((self.geometry(background), self.geometry(progress),
                               record_bits(self.cpu.mem_read(progress + 0x3c, 16)),
                               title, message, glyph))
            assert len(output) * 2 == len(rows)
            yield output, [(self.get("Q", address + 0x18)[0], self.get("B", address + 0x20)[0])
                           for address in range(self.objects, self.objects + len(entries) * 0x40, 0x40)]


class MessagePositionSample(Sample):
    def __init__(self, image):
        super().__init__(image.data)
        self.font_sample = FontSample(image)
        # Give the type 1 font's formatting fields backing storage for stage 16.
        self.cpu.mem_map(self.base + 0x48000, 0x10000)
        self.put("Q", self.vtable + 0x60, self.exit + 0x100)
        self.stub(self.exit + 0x100, self.return_icon_width)
        self.stub(0xe1810, lambda *_: self.set(UC_X86_REG_RAX, 0xffffffff))

    def return_icon_width(self, *_):
        self.float_result(self.icon_width)

    @staticmethod
    def from_bits(word):
        return struct.unpack("<f", struct.pack("<I", word & 0xffffffff))[0]

    def position(self, pixel_width, scale, elapsed, glyph, batched):
        font = self.font_sample
        message = b"Status"
        font.cpu.mem_write(font.text, message + b"\0")
        message_width = self.from_bits(font.call(0xebd0, font.type0, font.text, r9=0x7fffffff, size=7))
        line = self.from_bits(font.call(0xcb40, font.type0, size=7))
        font.put("BB", font.text, glyph, 0)
        self.icon_width = self.from_bits(font.call(0xef60, font.type1, font.text, size=8))
        entry = Entry(None, message, 1000, 1000, 3000, message_width, self.icon_width, 0, glyph)
        viewport = f32(pixel_width / (scale + scale)), 180, line
        list(self.run([entry], [1000 + elapsed], viewport, (0.25, 0.5, 0.875, 1.0)))

        row_slot, _ = self.get("2Q", self.hud + 0xe0)
        row, = self.get("Q", row_slot)
        message_slot, _ = self.get("2Q", row)
        row_x, = self.get("f", row + 0x18)
        render_context = self.context + 0x500
        stack = self.stack - 8
        self.put("Q", stack + 0x78, self.config)
        self.put("f", self.config + 0x640, scale)
        self.put("B", render_context + 0x12c, batched)
        for register, argument in (
            (UC_X86_REG_RSP, stack), (UC_X86_REG_RSI, render_context), (UC_X86_REG_R15, self.font),
            (UC_X86_REG_RDI, message_slot), (UC_X86_REG_RBP, row_slot),
            (UC_X86_REG_XMM6, bits(0.5)), (UC_X86_REG_XMM11, 0),
        ):
            self.set(register, argument)
        submit = 0x89f20 if batched else 0x89d71
        self.cpu.emu_start(0x89d82, submit, count=1000)
        assert self.reg(UC_X86_REG_RIP) == submit
        x = self.reg(UC_X86_REG_XMM3) & 0xffffffff
        return x if batched else bits(row_x + self.from_bits(x))


def check_message_positions(path, executable):
    geometries = ((1920, f32(0.00005)), (801, f32(1.3)), (1365, f32(0.75)))
    cases = [(width, scale, elapsed, glyph, batched)
             for (width, scale), elapsed, glyph, batched in product(geometries, (0, 250, 500), b":. ", (True, False))]
    sample = MessagePositionSample(Image(path))
    reference = [sample.position(*case) for case in cases]
    # The batch's previous grouping used the immediate position before applying scale.
    assert reference[0] == 0x4470000b
    assert bits(sample.from_bits(reference[1]) * cases[0][1]) == 0x4470000d
    trace_input = "".join(f"{width} {bits(scale)} {elapsed} {glyph} {int(batched)}\n"
                          for width, scale, elapsed, glyph, batched in cases)
    trace = subprocess.run([executable.resolve(), "--message-x"], input=trace_input, text=True,
                           capture_output=True, check=True)
    for inputs, expected, actual in zip(cases, reference, trace.stdout.splitlines(), strict=True):
        assert int(actual) == expected, (inputs, hex(expected), hex(int(actual)))
    return len(cases)


def check_scripted_clock(sample):
    entries = [Entry(None, message, 1000, 1500, 2500, 18.5, 0, 0, 32)
               for message in (b"Oldest", b"Second", b"Newest")]
    times = ((4500, 3999, 4000, 1250, 6500, 4499, 4500, 4750, 1499),
             (4500, 4500, 4499, 4000, 4499, 1499))
    (first, first_state), (rollback, rollback_state) = sample.run(
        entries, times, (320.0, 180.0, 8.25), (0.25, 0.5, 0.875, 1.0))
    assert [row[4][0] for row in first] == [b"Second", b"Oldest"]
    assert first_state == [(4500, 1), (1000, 0), (1000, 0)]
    assert all(row[0][0][0] == record_bits(struct.pack("<f", 300.75))[0] for row in first)
    assert [row[1][0][2] for row in first] == list(record_bits(struct.pack("<2f", 18.5, 2.5)))
    assert [row[4][0] for row in rollback] == [b"Oldest"]
    assert rollback_state == first_state
    assert rollback[0][0][0][0] == record_bits(struct.pack("<f", 281.5))[0]
    assert rollback[0][1][0][2] == record_bits(struct.pack("<f", 18.5))[0]


def cases():
    kinds = 0x074a79e4, 0x3472a2e5, 0x19b0e80d, 0x78c8bfde
    viewport, accent = (320.25, 200.5, 8.25), (0.25, 0.5, 0.875, 0.25)
    edges = (0, 1, 249, 250, 251, 499, 500, 501, 1090, 1750, 2999, 3000, 3001, 3251, 3499, 3500)
    entries = [Entry(b"Title" if index != 0 else None, b"Local notice", 1000, 1500, 2500,
                     12.25 + index * 5, 8.25, kind, 32 if index % 2 else 42)
               for index, kind in enumerate(kinds)]
    yield [], [1000], viewport, accent
    yield entries, [1000 + offset for offset in edges], viewport, accent
    yield entries, [4499, 4500], viewport, accent

    nullable = [Entry(title, body, 1000, 1500, 2500, 123.0 if body is None else 0.0,
                      8.25, kinds[1], glyph)
                for title in (None, b"", b"Heading")
                for body in (None, b"")
                for glyph in (32, 46)]
    yield nullable, (1000, 1500, 4001, 4499, 4500), viewport, accent

    for width, height, scale in ((639, 385, 0.35), (800, 600, 0.5), (1275, 721, 0.75), (1401, 799, 1.2)):
        divisor = c.c_float(scale).value * 2.0
        scaled = (c.c_float(width / divisor).value, c.c_float(height / divisor).value, viewport[2])
        yield entries, (1000, 1499, 1500, 3001, 4001, 4499, 4500), scaled, accent, (width, height, scale)

    rng = random.Random(2026)
    for _ in range(50):
        items = []
        for index in sorted(rng.sample(range(2000), rng.randint(1, 10))):
            items.append(Entry(b"Title" if index % 2 else None, b"Message", 1000 + index, 1500 + index,
                               rng.randrange(1000, 3000), rng.randrange(-1, 250) / 4, index % 15 / 2,
                               rng.choice(kinds), rng.choice((32, 42, 46))))
        yield items, sorted(rng.sample(range(3000, 6500), 8)), viewport, accent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("images", type=Path, nargs="+")
    parser.add_argument("--rows-trace", type=Path, help="compare stage-16 message coordinates as well")
    args = parser.parse_args()
    client = Client(args.dll)
    for path in args.images:
        sample = Sample(path.read_bytes())
        check_scripted_clock(sample)
        frames = rows = 0
        for index, case in enumerate(cases()):
            for expected, actual in zip(sample.run(*case), client.run(*case), strict=True):
                assert expected == actual, (index, frames, expected, actual)
                frames += 1
                rows += len(actual[0])
        print(f"{path}: {frames} matching notification frames, {rows} notification pairs")
        if args.rows_trace:
            samples = check_message_positions(path, args.rows_trace)
            print(f"{path}: {samples} matching notification message positions")


if __name__ == "__main__":
    main()
