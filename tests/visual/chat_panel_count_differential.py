"""Compare the open-panel count capsule with both original stage-16 callbacks."""

import argparse
from itertools import product
from pathlib import Path
import subprocess
import sys
from typing import NamedTuple

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RBP,
    UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
    UC_X86_REG_XMM1, UC_X86_REG_XMM2,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_queue_differential import QueueSample
from tests.visual.chat_unread_differential import bits, f32


class Viewport(NamedTuple):
    scale: float
    text_scale: float
    width: float
    height: float
    text_width: float
    marker_width: float
    line_height: float
    raw: bool = False
    wrapped: bool = False

    @property
    def logical_size(self):
        if self.raw:
            return tuple(f32(pixels / (2 * f32(self.scale))) for pixels in (self.width, self.height))
        return f32(self.width), f32(self.height)


class PanelSample(QueueSample):
    display_list = QueueSample.base + 0x1100
    render_context = QueueSample.context + 0x500
    caption = b"Panel count %d"

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x49e580, self.exit + 0xb0)
        self.stub(self.exit + 0xb0, self.format_count)
        self.stub(self.exit + 0xc0, self.unwrap_window)
        self.stub(0x94c20, lambda *_: None)
        self.stub(0x97c50, self.record_draw)
        self.put("Q", self.render_context + 0x258, self.font)
        self.put("B", self.hud + 0x1b8, 1)
        self.put("B", self.config + 0x664, 0)
        wrapper = self.objects + 0x100
        self.put("Q", self.hud + 0xd0, wrapper)
        self.put("Q", wrapper + 8, self.strings)
        self.cpu.mem_write(self.strings, self.caption + b"\0")
        self.put("Q", self.window + 0x10, self.window + 0x500)
        self.put("Q", self.window + 0x500, self.window + 0x540)
        self.put("Q", self.window + 0x560, self.exit + 0xc0)

    def format_count(self, *_):
        assert self.reg(UC_X86_REG_RDX) == 32
        assert self.string(self.reg(UC_X86_REG_R8)) == self.caption
        assert self.reg(UC_X86_REG_R9) == self.count
        text = self.caption % self.count
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), text + b"\0")
        self.set(UC_X86_REG_RAX, len(text))
        self.formatted = True

    def unwrap_window(self, *_):
        self.unwraps += 1
        self.set(UC_X86_REG_RAX, self.window + 0x700)

    def line_height(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.font
        assert self.reg(UC_X86_REG_XMM1) & 0xffffffff == bits(7.0)
        self.float_result(self.viewport.line_height)

    def label_width(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.font
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == bits(7.0)
        text = self.string(self.reg(UC_X86_REG_RDX))
        if text == b"\xff":
            self.float_result(self.viewport.marker_width)
        else:
            assert text == self.caption % self.count
            self.float_result(self.viewport.text_width)

    def record_draw(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.hud
        assert self.reg(UC_X86_REG_RDX) == self.context
        assert self.reg(UC_X86_REG_R8) == self.render_context
        self.drew = True

    def draw_stage(self):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, self.render_context)
        self.cpu.emu_start(0x986e0, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def frame(self, panel_open, count, anchor, viewport):
        self.viewport = viewport
        self.count = count
        self.formatted = self.drew = False
        self.unwraps = 0
        self.next_alloc = self.heap
        self.put("Q", 0x49ec48, 0 if count is None else self.display_list)
        if count is not None:
            self.put("i", self.display_list + 0x20, count)
        self.put("B", self.hud + 0x110, panel_open)
        self.put("f", self.hud + 0x1bc, 23.5)
        self.put("B", self.window + 0x20, viewport.wrapped)
        if viewport.raw:
            self.raw_width, self.raw_height = int(viewport.width), int(viewport.height)
            self.put("2d", self.window + 0x100, sys.float_info.max, sys.float_info.max)
        else:
            width, height = viewport.logical_size
            self.put("2d", self.window + 0x100, height, width)
        self.put("2f", self.config + 0x668, viewport.scale, viewport.text_scale)
        self.put("i", self.config + 0x65c, anchor)
        row_list = self.list + 0x800
        self.put("3Q", self.hud + 0x98, row_list, row_list, row_list + 0x100)
        self.draw_stage()
        assert self.drew == panel_open
        clear_left_offset = self.get("f", self.hud + 0x1bc) == (0.0,)
        rows = self.pointers(*self.get("2Q", self.hud + 0x98))
        assert bool(rows) == self.formatted
        if not rows:
            assert self.unwraps == 0
            return (False, clear_left_offset, *(0,) * 15)

        assert self.unwraps == (2 if viewport.wrapped else 0)
        width, height = viewport.logical_size
        assert self.get("2d", self.window + 0x100) == (height, width)
        row, = rows
        assert self.get("f", row + 0x34) == (2.0,)
        label, marker = self.pointers(*self.get("2Q", row))
        assert self.string(self.get("Q", label + 8)[0]) == self.caption % count
        assert self.string(self.get("Q", marker + 8)[0]) == b"\xff"
        label_x, label_y, label_color, size, flag, scaled = self.get("4I2B", label + 0x10)
        marker_x, marker_y, marker_color, marker_size, marker_flag, marker_scaled = self.get("4I2B", marker + 0x10)
        assert (label_y, size, flag, scaled) == (marker_y, marker_size, marker_flag, marker_scaled)
        assert flag == 1
        return (True, clear_left_offset, *self.get("5I", row + 0x18),
                *self.get("2B", row + 0x2c), self.get("B", row + 0x39)[0],
                label_x, marker_x, label_y, scaled, size, label_color, marker_color)

    def publish(self, count):
        self.put("Q", 0x49ec48, self.display_list)
        self.put("B", self.stack + 0x50, 7)
        self.put("i", self.stack + 0x58, count)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RBP, 0x465244)
        self.cpu.emu_start(0x5d04, 0x5e40, count=1000)
        assert self.reg(UC_X86_REG_RIP) == 0x5e40
        assert self.get("i", self.display_list + 0x20) == (count,)

    def release_capsule(self, viewport):
        self.frame(True, 1, 1, viewport)
        row, = self.pointers(*self.get("2Q", self.hud + 0x98))
        fragments = self.pointers(*self.get("2Q", row))
        strings = [self.get("Q", fragment + 8)[0] for fragment in fragments]
        freed = []
        self.put("Q", 0x46b958 + 0x10, 0x99b90)
        self.put("Q", 0x46b990 + 0x10, 0x99f60)
        self.stub(0x464370, lambda *_: freed.append(self.reg(UC_X86_REG_RCX)))
        self.publish(0)
        self.draw_stage()
        assert freed == strings[::-1]
        assert not self.pointers(*self.get("2Q", self.hud + 0x98))


def native_trace(executable, cases):
    lines = []
    for panel_open, count, anchor, view in cases:
        fields = (int(panel_open), int(count is not None), count or 0, anchor)
        geometry = (view.scale, view.text_scale, *view.logical_size, view.text_width,
                    view.marker_width, view.line_height)
        lines.append(" ".join(map(str, (*fields, *map(bits, geometry)))))
    proc = subprocess.run([executable.resolve()], input="\n".join(lines) + "\n", text=True,
                          stdout=subprocess.PIPE, check=True)
    return [tuple(map(int, line.split())) for line in proc.stdout.splitlines()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs="+", type=Path)
    args = parser.parse_args()
    viewports = (
        Viewport(0.75, 1.249, 597.625, 337.375, 19.375, 5.75, 8.875),
        Viewport(1.0, 1.25, 111, 67, 0, 0, 7),
        Viewport(1.25, 1.249, 1081, 651, 21.275, 11.23, 8.873, raw=True),
        Viewport(1.5, 1.25, 777, 991, 13.37, 5.12, 11.778, raw=True, wrapped=True),
    )
    cases = list(product((False, True), (None, -2147483648, -1, 0, 1, 27, 2147483647), (-1, 0, 1, 2), viewports))
    trace = native_trace(args.executable, cases)
    for image in args.images:
        sample = PanelSample(image.read_bytes())
        for case, actual in zip(cases, trace, strict=True):
            expected = sample.frame(*case)
            assert actual == expected, (case, actual, expected)
        for count in (-1, 0, 1, 42, 2147483647):
            sample.publish(count)
        sample.release_capsule(viewports[0])
        print(f"{image}: {len(cases)} matching status-count layouts, 5 event values and nested release")


if __name__ == "__main__":
    main()
