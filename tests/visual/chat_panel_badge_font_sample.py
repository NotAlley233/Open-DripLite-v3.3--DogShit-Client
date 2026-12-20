"""Replay both chat badge layouts and their type 0 font submission in each capture."""

import argparse
from itertools import product
from pathlib import Path
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R12,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM3, UC_X86_REG_XMM6,
    UC_X86_REG_XMM7,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.chat_panel_count_differential import PanelSample, Viewport as CountViewport
from tests.visual.chat_panel_records_differential import HistoryScissorSample, HistorySeparatorSample
from tests.visual.chat_unread_differential import BadgeSample, Frame, Viewport as UnreadViewport, bits, f32
from tests.visual.hud_font_metrics_differential import HISTORY_COLOR, HistorySample, Image


def unbits(value):
    return struct.unpack("<f", struct.pack("<I", value))[0]


class BadgeSubmission(HistoryScissorSample):
    def __init__(self, image):
        super().__init__(image)
        self.cpu.mem_map(self.base + 0x48000, 0x10000)
        self.put("Q", self.renderer + 0x258, self.font)
        for offset, address in ((0x78, self.exit + 0x120), (0x80, self.exit + 0x130)):
            self.put("Q", self.vtable + offset, address)
            self.stub(address, self.record_text)
        for address, operation in ((0x18440, "upload"), (0x18c90, "compute"), (0x18c10, "draw"),
                                   (0xe12f0, "restore clip"), (0x97200, "composer")):
            self.stub(address, lambda *_, operation=operation: self.operations.append(operation))

    def record_text(self, _, address, *_args):
        assert self.reg(UC_X86_REG_RCX) == self.font
        assert self.reg(UC_X86_REG_RDX) == self.renderer
        assert address == self.exit + (0x130 if self.batched else 0x120)
        text = self.reg(UC_X86_REG_R8)
        (y, size, color) = self.get("f4xf4xQ", self.reg(UC_X86_REG_RSP) + 0x28)
        x = unbits(self.reg(UC_X86_REG_XMM3) & 0xffffffff)
        source = bytes(self.cpu.mem_read(text, 32)).split(b"\0", 1)[0]
        self.fragments.append((source, x, y, size, self.get("I", color)[0],
                               *self.get("3B", self.font + 0x1299e), self.get("I", self.font + 0x129a8)[0]))

    def submit(self, layout, scale, batched, opened):
        rows, end = layout.get("2Q", layout.hud + 0x98)
        self.cpu.mem_write(rows, bytes(layout.cpu.mem_read(rows, end - rows)))
        self.cpu.mem_write(layout.heap, bytes(layout.cpu.mem_read(layout.heap, layout.next_alloc - layout.heap)))
        self.put("2Q", self.hud + 0x98, rows, end)
        self.put("B", self.hud + 0x110, opened)
        self.put("f", self.config + 0x668, scale)
        self.put("B", self.renderer + 0x12c, batched)
        self.put("2Q", self.renderer + 0x20, 0, 1)
        self.put("16d", self.model, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
        self.batched = batched
        self.fragments = []
        self.operations = []
        stack = self.stack - 8
        self.put("2Q", stack + 0x50, self.hud, self.context)
        for register, value in (
            (UC_X86_REG_RSP, stack), (UC_X86_REG_RSI, self.renderer),
            (UC_X86_REG_RBX, self.hud), (UC_X86_REG_R12, self.config), (UC_X86_REG_XMM6, bits(0.5)),
            (UC_X86_REG_XMM7, bits(1.0)),
        ):
            self.set(register, value)
        self.cpu.emu_start(0x9829d, 0x985b7, count=5000)
        assert self.reg(UC_X86_REG_RIP) == 0x985b7
        expected = ["upload", "compute", "draw"] if batched else []
        if opened:
            expected += ["restore clip", "composer"]
        assert self.operations == expected
        assert self.get("B", self.font + 0x129a0) == (0,)
        assert self.get("Q", self.font + 0x129a4) == (0,)
        return self.fragments


class HistoryAtlasSubmission(BadgeSubmission):
    def __init__(self, image):
        super().__init__(image.data)
        self.put("Q", self.vtable + 0x28, self.exit + 0x140)
        self.put("Q", self.vtable + 0x60, 0xf270)
        self.put("2Q", self.vtable + 0x78, 0x143d0, 0x195a0)
        self.stub(self.exit + 0x140, self.prepare_atlas)
        # Continue through the original entry gates and stop before glyph generation.
        for address, end in ((0xf324, 0x12a6d), (0x14445, 0x15676), (0x1965e, 0x19e2b)):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, end=end: self.set(UC_X86_REG_RIP, end),
                              begin=address, end=address)

    def prepare_atlas(self, *_):
        font = self.reg(UC_X86_REG_RCX)
        assert font in (self.font, self.glyph_font) and self.get("B", font + 0x12898) == (1,)
        self.uploads.append("text" if font == self.font else "icon")

    def verify(self, image):
        layout = HistorySeparatorSample(image)
        cases = list(product((False, True), repeat=3))
        for empty_title, first_marker, batched in cases:
            layout.layout_records(64, 64, 1, 1, 0, (
                (True, int(first_marker), b"" if empty_title else b"First", b""),
                (True, int(not first_marker), b"Second", b"Body"),
            ))
            for font in (self.font, self.glyph_font):
                self.put("B", font + 0x12898, 0)
            self.uploads = []
            self.submit(layout, 1, batched, True)
            icon_first = first_marker or (batched and empty_title)
            expected = ["icon", "text"] if icon_first else ["text", "icon"]
            assert self.uploads == expected, (empty_title, first_marker, batched, self.uploads)
            self.submit(layout, 1, batched, True)
            assert self.uploads == expected, self.uploads
        return len(cases)


def check_badges(image):
    assert image.read(0x46b8c0, 2) == b"\xff\0"
    font = HistorySample(image)
    assert font.get("7i", font.type0 + 0x10100 + 0xff * 32) == (918, 999, 66, 66, 1, 80, 68)
    vectors = font.memory + 0x3000
    vertices = vectors + 0x100
    for index in range(3):
        start = vertices + index * 0x40
        font.put("3Q", vectors + index * 24, start, start, start + 0x40)
    font.put("B7xf4xf4xH", font.stack + 0x28, 0xff, 0.0, 0.0, 0)
    font.call(0x156e0, font.type0, vectors, vectors + 24, vectors + 48)
    assert font.get("8f", vertices) == (67, 54, 67, 120, 1, 120, 1, 54)
    assert font.get("6H", vertices + 0x80) == (3, 1, 0, 3, 2, 1)

    def measure(text, size):
        font.put("3B", font.type0 + 0x1299c, 0, 0, 0)
        width, height, _, _, *glyphs = font.measure(text, size, 0x20)
        if text == b"\xff":
            assert glyphs == [0xff, 0]
            assert (width, height) == (bits(68 * size / 128), bits(155 * size / 128))
        return unbits(width), unbits(height)

    submissions = BadgeSubmission(image.data)
    results = []
    for opened, scale, text_scale, batched in product((False, True), (0.75, 1.0, 1.25, 1.5), (1.0, 1.25), (False, True)):
        size = 7.0 if opened else 7.0 * max(1.0, scale)
        marker, height = measure(b"\xff", size)
        if opened:
            text = PanelSample.caption % 27
            width, _ = measure(text, size)
            layout = PanelSample(image.data)
            layout.frame(True, 27, 1, CountViewport(scale, text_scale, 400, 300, width, marker, height))
            expected = ((text, 5.0, 0xffeeeeee), (b"\xff", width + 7.5, 0xff33ff33))
            linear, parameter = text_scale >= 1.25, 2.0
        else:
            text = BadgeSample.caption % 27
            width, _ = measure(text, size)
            layout = BadgeSample(image.data, UnreadViewport(scale, 0.0, marker, width, height))
            layout.frame(Frame(1000, 27))
            layout.frame(Frame(1500, 27))
            expected = ((b"\xff", 5.0, 0xff3f7fbf), (text, marker + 7.5, 0xffeeeeee))
            linear, parameter = scale >= 1.25, 3.0

        (row,) = layout.pointers(*layout.get("2Q", layout.hud + 0x98))
        row_x, row_y = layout.get("2f", row + 0x18)
        expected_y = 0.0 if opened else 2.5
        thickness = bits((parameter - scale) * f32(0.075))
        fragments = submissions.submit(layout, scale, batched, opened)
        x_offset = row_x if batched else 0.0
        y_offset = row_y if batched else 0.0
        assert fragments == [(source, f32(x_offset + x), f32(y_offset + expected_y), size,
                              argb, 1, linear, 1, thickness) for source, x, argb in expected], fragments
        assert submissions.get("B", submissions.font + 0x1299f) == (linear,)

        font.put("2B", font.type0 + 0x1299f, linear, 1)
        font.put("I", font.type0 + 0x129a8, thickness)
        dot_color = next(argb for source, _, argb in expected if source == b"\xff")
        records, remaining = font.text_batch(b"\xff", size, 9999, (0, 0, 1), dot_color)
        (record,) = records
        assert remaining == 9998 and font.get("I", record + 0x24) == (0xff,)
        rgba = [bits(((dot_color >> shift) & 255) / 255) for shift in (16, 8, 0, 24)]
        assert font.get("4I", record + 0x10) == tuple(rgba)
        assert font.get("I", record + 0x28) == (2,)
        assert font.get("2I", record + 0x30) == (linear, thickness)
        if not batched:
            rgba = [bits(((HISTORY_COLOR >> shift) & 255) / 255) for shift in (16, 8, 0, 24)]
            assert font.history_immediate(b"\xff", size) == [bits(marker), 0xff, 0, *rgba]
        results.append((row_x, row_y, fragments))
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    images = [Image(path) for path in args.images]
    first, second = [check_badges(image) for image in images]
    assert first == second
    print(f"{len(first)} chat badge font paths matched in both captures")
    for path, image in zip(args.images, images, strict=True):
        cases = HistoryAtlasSubmission(image).verify(image)
        print(f"{path}: {cases} cold and warm chat history atlas sequences replayed")


if __name__ == "__main__":
    main()
