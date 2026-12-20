"""Compare the native unread badge with stage-16 rows from both memory images."""

import argparse
from itertools import product
from pathlib import Path
import struct
import subprocess
import sys
from typing import NamedTuple

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM1, UC_X86_REG_XMM2,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_queue_differential import QueueSample


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def f32(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


class Viewport(NamedTuple):
    scale: float
    offset: float
    icon_width: float
    body_width: float
    line_height: float
    raw_height: int = 0

    @property
    def logical_height(self):
        return f32(self.raw_height / (2 * f32(self.scale))) if self.raw_height else 177.25


class Frame(NamedTuple):
    now_ms: int
    count: int
    read_count: int = 0
    panel_open: bool = False
    chat_open: bool = False


class BadgeSample(QueueSample):
    display_list = QueueSample.base + 0x1100
    render_context = QueueSample.context + 0x500
    caption = b"%u pending"

    def __init__(self, image, viewport):
        super().__init__(image)
        self.viewport = viewport
        self.raw_height = viewport.raw_height
        self.font_size = bits(f32(max(1.0, f32(viewport.scale)) * 7.0))
        self.put("Q", 0x49e580, self.exit + 0xb0)
        self.stub(self.exit + 0xb0, self.format_count)
        self.stub(0x94c20, lambda *_: None)
        self.stub(0x96be0, lambda *_: None)
        self.stub(0x97c50, self.record_draw)
        self.put("Q", self.render_context + 0x258, self.font)
        self.put("B", self.hud + 0x1b8, 1)
        self.put("Q", self.hud + 0xc0, self.objects)
        self.put("Q", self.objects + 8, self.strings)
        self.cpu.mem_write(self.strings, self.caption + b"\0")
        self.put("B", self.config + 0x664, 1)
        self.put("f", self.config + 0x668, viewport.scale)
        self.put("3f", self.config + 0x670, 0.25, 0.5, 0.75)
        self.put("f", self.hud + 0x1bc, viewport.offset)

    def format_count(self, *_):
        buffer = self.reg(UC_X86_REG_RCX)
        assert self.reg(UC_X86_REG_RDX) == 32
        assert self.string(self.reg(UC_X86_REG_R8)) == self.caption
        assert self.reg(UC_X86_REG_R9) == self.count
        self.cpu.mem_write(buffer, self.caption % self.count + b"\0")

    def line_height(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.font
        assert self.reg(UC_X86_REG_XMM1) & 0xffffffff == self.font_size
        self.float_result(self.viewport.line_height)

    def label_width(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.font
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == self.font_size
        text = self.string(self.reg(UC_X86_REG_RDX))
        if text == b"\xff":
            self.float_result(self.viewport.icon_width)
        else:
            assert text == self.caption % self.count
            self.float_result(self.viewport.body_width)

    def record_draw(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.hud
        assert self.reg(UC_X86_REG_RDX) == self.context
        assert self.reg(UC_X86_REG_R8) == self.render_context
        self.drew = True

    def prepare_frame(self, frame):
        self.count = frame.count
        self.drew = False
        self.next_alloc = self.heap
        self.put("Q", 0x49ec48, 0 if frame.count < 0 else self.display_list)
        if frame.count >= 0:
            flags = bytes(frame.count) + b"\x01" * frame.read_count
            self.put("2Q", self.display_list, self.list, self.list + len(flags) * 0x30)
            for index, flag in enumerate(flags):
                self.put("B", self.list + index * 0x30 + 0x26, flag)
        self.put("B", self.hud + 0x110, frame.panel_open)
        self.put("B", self.window + 0x113, frame.chat_open)
        self.put("Q", self.context + 0x50, frame.now_ms)
        view_height = sys.float_info.max if self.raw_height else self.viewport.logical_height
        self.put("d", self.window + 0x100, view_height)
        row_list = self.list + 0x800
        self.put("3Q", self.hud + 0x98, row_list, row_list, row_list + 0x100)

    def frame(self, frame):
        self.prepare_frame(frame)
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, self.render_context)
        self.cpu.emu_start(0x986e0, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        return self.snapshot_badge(frame.panel_open)

    def snapshot_badge(self, panel_open):
        latched, = self.get("B", self.hud + 0x1e8)
        start = self.get("Q", self.hud + 0x1e0)[0] if latched else 0
        rows = self.pointers(*self.get("2Q", self.hud + 0x98))
        assert self.drew == (panel_open or bool(rows))
        if not rows:
            return (0, latched, start, *(0,) * 8)

        row, = rows
        icon, body = self.pointers(*self.get("2Q", row))
        assert self.get("2B", row + 0x2c) == (1, 0)
        assert self.get("I", row + 0x34) == (bits(3),)
        assert self.get("d", self.window + 0x100) == (self.viewport.logical_height,)
        icon_x, icon_y, icon_color, icon_size, icon_flag, icon_scale = self.get("4I2B", icon + 0x10)
        body_x, body_y, body_color, body_size, body_flag, body_scale = self.get("4I2B", body + 0x10)
        assert self.string(self.get("Q", icon + 8)[0]) == b"\xff"
        assert self.string(self.get("Q", body + 8)[0]) == self.caption % self.count
        assert (icon_x, icon_y, icon_size) == (bits(5), body_y, body_size)
        assert (icon_color, body_color) == (0xff3f7fbf, 0xffeeeeee)
        assert (icon_flag, icon_scale) == (body_flag, body_scale) == (1, self.viewport.scale >= 1.25)
        return (1, latched, start, *self.get("5I", row + 0x18), body_x, body_y, body_size)


class RowsSample(BadgeSample):
    def __init__(self, image, viewport):
        super().__init__(image, viewport)
        # Keep subscribers outside the scratch area reused for every frame.
        self.next_alloc = self.heap + 0x4000
        main_hud = self.take(0x100)
        self.modules = {self.hud: 4, main_hud: 25}
        directory = self.take(16)
        self.put("2Q", directory, self.hud, main_hud)
        self.stub(0x3da90, lambda *_: self.put(
            "3Q", self.reg(UC_X86_REG_RCX), directory, directory + 16, directory + 16))

        phases = self.take(0x1e0)
        self.put("Q", 0x49ea48, phases)
        self.bucket = phases + 24 * 16
        for stage in (2, 3, 4, 16):
            storage = self.take(16)
            self.put("3Q", phases + 24 * stage, storage, storage, storage + 16)
        self.stage = self.take(4)
        self.put("i", self.stage, 16)

        image_base = self.get("Q", 0x46b7d8 + 0x68)[0] - 0x986e0
        entries = ((self.hud, 0x46b7d8, (2, 16), (0x49070, 0x99b20, 0x986e0)),
                   (main_hud, 0x46b238, (16, 3, 4), (0x49070, 0x93590, 0x8c140)))
        self.setters = []
        for module, original, stages, slots in entries:
            vtable = self.take(0x70)
            stage_list = self.take(4 * len(stages))
            for offset, expected in zip((0x10, 0x20, 0x68), slots, strict=True):
                target = self.get("Q", original + offset)[0] - image_base
                assert target == expected
                self.put("Q", vtable + offset, target)
            self.put("Q", module, vtable)
            self.put(f"{len(stages)}i", stage_list, *stages)
            end = stage_list + 4 * len(stages)
            self.put("3Q", module + 0x60, stage_list, end, end)
            self.setters.append((slots[1], module))

        self.proxy = self.take(0x28)
        self.argument = self.take(8)
        self.dispatch = self.get("Q", 0x465518 + 0x30)[0] - image_base
        assert self.dispatch == 0x9b10
        self.put("5Q", self.proxy, 0x465518, self.context, self.render_context, 0x69, 0)

    def invoke(self, entry, rcx=0, rdx=0):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, rcx)
        self.set(UC_X86_REG_RDX, rdx)
        self.cpu.emu_start(entry, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        return self.reg(UC_X86_REG_RAX) & 0xff

    def rows(self, frame, panel_enabled, hud_enabled, badge_enabled):
        self.prepare_frame(frame)
        self.put("B", self.config + 0x654, panel_enabled)
        self.put("B", self.config + 0x628, hud_enabled)
        self.put("B", self.config + 0x664, badge_enabled)
        self.put("2B", self.font + 0x1299f, 1, 0)
        for setter, module in self.setters:
            self.invoke(setter, module)

        self.invoke(0x5230)
        start, end = self.get("2Q", self.bucket)
        assert self.invoke(0x58b0, self.stage) == bool(start != end)
        subscribers = []
        for entry in range(start, end, 8):
            module = self.get("Q", entry)[0]
            subscribers.append(self.modules[module])
            self.put("Q", self.argument, module)
            self.invoke(self.dispatch, self.proxy, self.argument)

        badge = bool(self.snapshot_badge(panel_enabled and frame.panel_open)[0])
        # The graphical draw stub leaves the font flags set at submission.
        return tuple(subscribers), self.drew, badge, self.get("2B", self.font + 0x1299f)


def check_rows_activation(image, viewport):
    open_panel = Frame(1000, 1, panel_open=True)
    closed_panel = Frame(1000, 1)
    missing_records = Frame(1000, -1)
    host_chat = Frame(1000, 1, chat_open=True)
    cases = (
        (open_panel, 1, 0, 0, ((4,), True, False, (0, 1))),
        (closed_panel, 1, 0, 0, ((4,), False, False, (0, 1))),
        (closed_panel, 1, 0, 1, ((4,), True, True, (0, 1))),
        (missing_records, 1, 0, 0, ((4,), False, False, (0, 1))),
        (host_chat, 1, 0, 1, ((4,), False, False, (0, 1))),
        (open_panel, 0, 1, 1, ((25,), False, False, (1, 0))),
        (closed_panel, 1, 1, 1, ((4, 25), True, True, (0, 1))),
        (closed_panel, 0, 0, 1, ((), False, False, (1, 0))),
    )
    sample = RowsSample(image, viewport)
    for frame, panel_enabled, hud_enabled, badge_enabled, expected in cases:
        actual = sample.rows(frame, panel_enabled, hud_enabled, badge_enabled)
        assert actual == expected, (frame, panel_enabled, hud_enabled, badge_enabled, actual, expected)
    return len(cases)


def check_empty_rows_style(image, viewport):
    sample = RowsSample(image, viewport)
    cases = list(product((False, True), repeat=4))
    for panel_enabled, badge_enabled, chat_open, list_available in cases:
        frame = Frame(1000, 0 if list_available else -1, chat_open=chat_open)
        subscribers = (4, 25) if panel_enabled else (25,)
        style = (0, 1) if panel_enabled else (1, 0)
        actual = sample.rows(frame, panel_enabled, True, badge_enabled)
        assert actual == (subscribers, False, False, style), (panel_enabled, badge_enabled, frame, actual)
    return len(cases)


def native_trace(executable, viewport, frames):
    geometry = tuple(bits(value) for value in (viewport.scale, viewport.logical_height, viewport.offset,
                                                viewport.icon_width, viewport.body_width, viewport.line_height))
    lines = [" ".join(map(str, (frame.count, int(frame.panel_open or frame.chat_open), frame.now_ms, *geometry)))
             for frame in frames]
    proc = subprocess.run([executable.resolve()], input="\n".join(lines) + "\n", text=True,
                          stdout=subprocess.PIPE, check=True)
    return [tuple(map(int, line.split())) for line in proc.stdout.splitlines()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    frames = (
        Frame(997, -1), Frame(998, 0), Frame(999, 0, 2), Frame(1000, 1, 1),
        Frame(1001, 3), Frame(1249, 1), Frame(1250, 1), Frame(1251, 1),
        Frame(1499, 1), Frame(1500, 1), Frame(1501, 13, 8), Frame(1600, -1),
        Frame(1601, 1), Frame(1610, 0, panel_open=True), Frame(1611, 1),
        Frame(1620, 1, chat_open=True), Frame(1621, 0, chat_open=True), Frame(1622, 1),
        Frame(1650, 0, 9), Frame(1800, 2, panel_open=True), Frame(1801, 0),
        Frame(1900, 1), Frame(2150, 1), Frame(2400, 1),
    )
    viewports = (
        Viewport(0.75, 0.0, 11.25, 29.125, 12.75), Viewport(1.0, 14.25, 2.75, 17.0, 7.5, 271),
        Viewport(1.249, 2.5, 3.25, 18.375, 9.6), Viewport(1.25, 14.25, 3.33, 29.125, 12.75, 271),
        Viewport(1.5, 19.5, 7.25, 43.375, 13.333, 321),
    )
    traces = [native_trace(args.executable, viewport, frames) for viewport in viewports]
    for path in args.images:
        image = path.read_bytes()
        activation_cases = check_rows_activation(image, viewports[0])
        empty_style_cases = check_empty_rows_style(image, viewports[0])
        for viewport, trace in zip(viewports, traces, strict=True):
            sample = BadgeSample(image, viewport)
            for frame, actual in zip(frames, trace, strict=True):
                expected = sample.frame(frame)
                assert actual == expected, (viewport, frame, actual, expected)
        print(f"{path}: {len(frames) * len(viewports)} matching unread badge frames, "
              f"{activation_cases} ROWS activation cases, {empty_style_cases} empty ROWS style cases")


if __name__ == "__main__":
    main()
