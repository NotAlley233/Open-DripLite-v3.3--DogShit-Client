"""Replay record updates, panel gates, and history layout on the original images."""

import argparse
from itertools import product
from pathlib import Path
import struct
import subprocess
import sys

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EBX, UC_X86_REG_ECX, UC_X86_REG_EDI, UC_X86_REG_EDX, UC_X86_REG_R8,
    UC_X86_REG_R8D, UC_X86_REG_R9, UC_X86_REG_R9D, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX,
    UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM1,
    UC_X86_REG_XMM2, UC_X86_REG_XMM3, UC_X86_REG_XMM8, UC_X86_REG_XMM9, UC_X86_REG_XMM11, UC_X86_REG_XMM12,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.chat_unread_differential import BadgeSample, Frame, Viewport
from tests.visual.chat_panel_count_differential import PanelSample, Viewport as CountViewport
from tests.visual.chat_panel_wrap_differential import WrapSample, bits, captured_hud_font, f32, value
from tests.visual.hud_frame_differential import ViewportTrace
from tests.visual.hud_font_metrics_differential import Image
from tests.visual.notifications_differential import Sample
from tests.visual.notifications_queue_differential import QueueSample


class RecordsSample(QueueSample):
    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x49ec48, 0)
        self.put("Q", 0x466220, self.config + 0x900)
        self.stub(0x464420, self.string_length)
        self.stub(0x4643e0, self.clear_string)
        self.stub(0x464370, lambda *_: None)

    def string_length(self, *_):
        address = self.reg(UC_X86_REG_RCX)
        self.set(UC_X86_REG_RAX, len(self.string(address)))

    def clear_string(self, *_):
        address = self.reg(UC_X86_REG_RCX)
        assert self.reg(UC_X86_REG_RDX) == 0
        self.cpu.mem_write(address, bytes(self.reg(UC_X86_REG_R8)))

    def initialize(self):
        if self.get("Q", 0x49ec48) != (0,):
            return
        self.call(0x38f30, 0)
        obj, = self.get("Q", 0x49ec48)
        start, end, capacity, limit = self.get("4Q", obj)
        assert start == end and capacity - start == 100 * 0x30 and limit == 100

    def dispatch(self, opcode, fields=None):
        self.initialize()
        frame = self.stack - 8
        self.put("B", frame + 0x50, opcode)
        if fields:
            record_id, title_argb, kind, accent, title, body = fields
            self.put("iB3xIB", frame + 0x58, record_id, kind, title_argb, accent)
            self.cpu.mem_write(frame + 0x65, title.encode("ascii") + b"\0")
            self.cpu.mem_write(frame + 0x85, body.encode("ascii") + b"\0")
        self.now = 123
        self.set(UC_X86_REG_RSP, frame)
        self.set(UC_X86_REG_RBP, 0x465244)
        self.cpu.emu_start(0x5d04, 0x5e40, count=30000)
        assert self.reg(UC_X86_REG_RIP) == 0x5e40
        # The stack-backed input is disposable after the event completes.
        self.cpu.mem_write(frame + 0x50, bytes(0x100))

    def dismiss(self, *, opened=True, listed=True):
        self.put("B", self.hud + 0x110, opened)
        obj, = self.get("Q", 0x49ec48)
        self.set(UC_X86_REG_RAX, obj if listed else 0)
        self.set(UC_X86_REG_RBX, 0x1b)
        self.set(UC_X86_REG_RDX, opened)
        self.set(UC_X86_REG_RSI, self.hud)
        self.cpu.emu_start(0x98a51, 0x98aa6, count=5000)
        assert self.reg(UC_X86_REG_RIP) == 0x98aa6
        assert self.get("B", self.hud + 0x110) == (0,)

    def check_dismiss_gate(self):
        cases = list(product((False, True), repeat=2))
        for opened, listed in cases:
            self.dispatch(5)
            self.dispatch(3, (-1, 0xffffffff, 0, 0, "Test", "Unread"))
            self.dismiss(opened=opened, listed=listed)
            unread = int(self.snapshot()[0])
            assert unread == int(not (opened and listed)), (opened, listed, unread)
        return len(cases)

    def check_list_changes_preserve_scroll(self):
        scroll = self.hud + 0x1b0
        record = (1, 0xffffffff, 0, 0, "Test", "Record")
        cases = list(product((False, True), (-100, 8, 100)))
        self.put("B", self.hud + 0x110, 1)
        for recreate, wheel_delta in cases:
            self.dispatch(5)
            self.dispatch(3, record)
            self.put("2f", scroll, 16, 96)
            if recreate:
                self.call(0x38f80, 0)
                assert self.snapshot() == ["-1"]
                assert self.get("2f", scroll) == (16, 96)
                self.initialize()
            else:
                self.dispatch(5)
            assert self.snapshot() == ["0"]
            assert self.get("2f", scroll) == (16, 96)

            self.put("Q", self.stack, self.exit)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, self.hud)
            self.set(UC_X86_REG_RDX, wheel_delta & 0xffffffff)
            self.cpu.emu_start(0x994f0, self.exit, count=1000)
            assert self.reg(UC_X86_REG_RIP) == self.exit
            expected = (min(max(0, 16 + wheel_delta), 96), 96)
            assert self.get("2f", scroll) == expected, (recreate, wheel_delta)

            self.dispatch(3, record)
            assert self.get("2f", scroll) == expected, (recreate, wheel_delta)
        return len(cases)

    def snapshot(self):
        obj, = self.get("Q", 0x49ec48)
        if not obj:
            return ["-1"]
        start, end = self.get("2Q", obj)
        count = 0
        fields = []
        for offset in range(start, end, 0x30):
            record_id, kind, title, body, title_argb, accent, read = self.get("iB3x2Q8xIBxB", offset)
            count += not read
            fields.extend((record_id, title_argb, kind, accent, read,
                           self.string(title).decode("ascii"), self.string(body).decode("ascii")))
        return list(map(str, [count, *fields]))


class HistorySeparatorSample(WrapSample):
    def __init__(self, image):
        super().__init__(image.data, captured_hud_font(image))
        self.put("Q", 0x49ec48, self.objects)
        self.put("Q", self.hud + 0xb0, self.objects + 0x400)
        self.put("Q", self.objects + 0x408, self.strings)
        self.put("B", self.hud + 0x110, 1)
        self.cpu.mem_write(self.strings, b"Unread\0")
        self.stub(0x4643e0, self.clear_string)
        self.stub(0x464370, lambda *_: None)
        self.cpu.hook_add(UC_HOOK_CODE, self.capture_separator, begin=0x95e8f, end=0x95e8f)

    def line_height(self, *_):
        font = self.original_font
        size = value(self.reg(UC_X86_REG_XMM1))
        self.float_result(value(font.call(0xcb40, font.type0, size=size)))

    def glyph_width(self, *_):
        font = self.original_font
        glyph = bytes(self.cpu.mem_read(self.reg(UC_X86_REG_RDX), 1))
        font.cpu.mem_write(font.text, glyph + b"\0")
        size = value(self.reg(UC_X86_REG_XMM2))
        self.float_result(value(font.call(0xef60, font.type1, font.text, size=size)))

    def clear_string(self, *_):
        assert self.reg(UC_X86_REG_RDX) == 0
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), bytes(self.reg(UC_X86_REG_R8)))

    def capture_separator(self, *_):
        assert self.separator_inputs is None
        height, = self.get("I", self.reg(UC_X86_REG_RSP) + 0xa0)
        self.separator_inputs = self.reg(UC_X86_REG_XMM12) & 0xffffffff, height

    def layout_records(self, width, height, scale, text_scale, scroll, records):
        self.separator_inputs = None
        self.split_lengths = []
        self.next_alloc = self.heap
        self.put("2f", self.config + 0x668, scale, text_scale)
        self.put("2d", self.window + 0x100, f32(height * 0.5 / f32(scale)), f32(width * 0.5 / f32(scale)))
        self.put("f", self.hud + 0x1b0, scroll)
        rows = self.list + 0x800
        self.put("3Q", self.hud + 0x98, rows, rows, rows + 0x100)
        first_record = self.objects + 0x100
        self.put("2Q", self.objects, first_record, first_record + len(records) * 0x30)
        for index, (read, kind, title, body) in enumerate(records):
            title_ptr = self.strings + 0x100 + index * 0x80
            body_ptr = title_ptr + 0x40
            self.cpu.mem_write(title_ptr, title + b"\0")
            self.cpu.mem_write(body_ptr, body + b"\0")
            self.put("iB3x2Q8xIBxB9x", first_record + index * 0x30,
                     -1, kind, title_ptr, body_ptr, 0xffffffff, 0, read)
        self.replay_layout()
        assert not self.split_lengths

    def separator(self, width, height, scale, text_scale, scroll, read_states):
        records = [(read, 0, f"Record {index}".encode("ascii"), b"Body") for index, read in enumerate(read_states)]
        self.layout_records(width, height, scale, text_scale, scroll, records)
        first, last = self.get("2Q", self.hud + 0x98)
        groups = self.pointers(first, last)
        first_unread = read_states.index(False)
        assert len(groups) == len(read_states) + 2
        divider, caption, message = groups[first_unread:first_unread + 3]
        assert [self.get("2B", group + 0x39) for group in (divider, caption, message)] == [(1, 0), (0, 1), (0, 1)]
        caption_y, = self.get("f", caption + 0x1c)
        message_y, = self.get("I", message + 0x1c)
        return self.separator_inputs, (bits(caption_y + 0.5), message_y)

    def replay_layout(self):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud)
        self.set(UC_X86_REG_RDX, self.context)
        self.cpu.emu_start(0x94c20, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def verify(self, executable):
        frames = ((800, 600, 0.95, 1.1), (800, 600, 1.1, 0.8), (801, 601, 1.3, 1.25), (801, 601, 0.65, 3))
        scroll_states = (-4, 0, 50)
        histories = ((False, False), (True, False), (False, True, False), (True, True, False, True))
        samples = [self.separator(*frame, scroll, read_states)
                   for frame, scroll, read_states in product(frames, scroll_states, histories)]
        first_y = value(samples[0][0][0])
        assert samples[0][1][0] != bits(first_y - 0.5)
        advance_case = samples[len(scroll_states) * len(histories)]
        row_y, height = map(value, advance_case[0])
        assert advance_case[1][1] != bits(row_y + f32(height + 2.0))
        assert self.get("f", self.hud + 0x1b0) == (50.0,)
        if executable is not None:
            trace_input = "".join(f"{y} {height}\n" for (y, height), _ in samples)
            trace = subprocess.run([executable.resolve(), "separator-y"], input=trace_input, text=True,
                                   capture_output=True, check=True)
            for (inputs, expected), actual in zip(samples, trace.stdout.splitlines(), strict=True):
                assert tuple(map(int, actual.split())) == expected, (inputs, expected, actual)
        return len(samples)


class HistoryScissorSample(Sample):
    submission_end = 0x9829d
    renderer = Sample.queue
    model_table = renderer + 0x800
    projection_table = model_table + 0x10
    model = Sample.list
    projection = model + 0x200

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x465688, self.base)
        self.put("Q", 0x49ec48, self.objects)
        self.put("Q", self.objects + 0xf0, self.objects + 0x200)
        self.put("B", self.hud + 0x110, 1)
        self.put("2Q", self.vtable + 0x18, 0xcb30, 0xcb40)
        self.put("f", self.font + 0x12880, 128.0)
        self.put("f", self.font + 0x12998, 155.0)

        self.put("2Q", self.renderer + 0x08, self.model_table, self.model_table + 8)
        self.put("Q", self.model_table, self.model)
        self.put("2Q", self.renderer + 0x38, self.projection_table, self.projection_table + 8)
        self.put("Q", self.projection_table, self.projection)
        self.put("2Q", self.renderer + 0x50, 0, 1)

        self.stub(0x30e990, lambda *_: self.set(UC_X86_REG_RAX, self.objects))
        # Keep the original model-stack operations while skipping unrelated drawing.
        for address in (0x97070, 0xd31d0, 0xe1400, 0xd7eb0, 0xdb7e0):
            self.stub(address, lambda *_: None)
        self.stub(0xdc350, self.rectangle)
        self.put("Q", 0x48d620, self.exit + 0xa0)
        self.put("Q", 0x48d6b0, self.exit + 0xb0)
        self.stub(self.exit + 0xa0, self.enable)
        self.stub(self.exit + 0xb0, self.scissor)
        self.put("2Q", self.window + 0x350, self.exit + 0xd0, self.exit + 0xe0)
        self.stub(self.exit + 0xd0, lambda *_: self.read_dimension(False))
        self.stub(self.exit + 0xe0, lambda *_: self.read_dimension(True))

    def read_dimension(self, width):
        self.dimension_reads.append(width)
        self.set(UC_X86_REG_RAX, self.raw_width if width else self.raw_height)

    def enable(self, *_):
        assert self.reg(UC_X86_REG_ECX) == 0xc11
        self.events.append("enable")

    def scissor(self, *_):
        registers = UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_R8D, UC_X86_REG_R9D
        pixels = tuple(struct.unpack("<i", struct.pack("<I", self.reg(reg)))[0] for reg in registers)
        self.events.append(pixels)

    def rectangle(self, *_):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        if caller == 0x97c2c:
            self.background_position = tuple(struct.unpack("<f", struct.pack("<I", self.reg(reg) & 0xffffffff))[0]
                                             for reg in (UC_X86_REG_XMM1, UC_X86_REG_XMM2))
        self.events.append({0x97c2c: "background", 0x98220: "border"}[caller])

    def pixels(self, width, height, panel_scale, text_scale, anchor):
        *events, pixels = self.draw(width, height, panel_scale, text_scale, anchor)
        assert events == ["background", "border", "enable"], events
        return pixels

    def draw(self, width, height, panel_scale, text_scale, anchor, *, opened=True, listed=True, reset_dimensions=True):
        frame = self.stack - 8
        self.raw_width, self.raw_height = width, height
        self.set(UC_X86_REG_EDI, width)
        self.set(UC_X86_REG_EBX, height)
        self.set(UC_X86_REG_RSP, frame)
        self.set(UC_X86_REG_RSI, self.context)
        self.cpu.emu_start(0x85eb, 0x8734, count=1000)
        assert self.reg(UC_X86_REG_RIP) == 0x8734
        self.put("16d", self.model, *self.get("16d", frame + 0x80))
        self.put("16d", self.projection, *self.get("16d", frame + 0x128))

        self.put("2i", self.renderer + 0xd4, width, height)
        self.put("2Q", self.renderer + 0x20, 0, 1)
        self.put("B", self.hud + 0x110, opened)
        self.put("Q", 0x49ec48, self.objects if listed else 0)
        self.put("I", self.config + 0x65c, anchor)
        self.put("2f", self.config + 0x668, panel_scale, text_scale)
        if reset_dimensions:
            self.put("2d", self.window + 0x100, sys.float_info.max, sys.float_info.max)
        self.events = []
        self.dimension_reads = []
        self.background_position = None
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, self.renderer)
        self.cpu.emu_start(0x97c50, self.submission_end, count=5000)
        assert self.reg(UC_X86_REG_RIP) == self.submission_end
        return self.events

    def check_chrome_gates(self):
        cases = list(product((False, True), repeat=2))
        for opened, listed in cases:
            events = self.draw(800, 600, 1, 1, 0, opened=opened, listed=listed)
            expected = []
            if opened:
                expected.append("background")
                if listed:
                    expected.append("border")
                expected.extend(("enable", (20, 50, 580, 350)))
            assert events == expected, (opened, listed, events)
        return len(cases)

    def check_status_anchor(self):
        counts = (12, 0, -1, None)
        anchors = ((0, 5.0), (1, 195.0))
        for anchor, expected_x in anchors:
            self.draw(1000, 600, 1, 1, anchor)
            for count in counts:
                if count is not None:
                    frame = self.stack - 8
                    self.put("B", frame + 0x50, 7)
                    self.put("i", frame + 0x58, count)
                    self.set(UC_X86_REG_RSP, frame)
                    self.set(UC_X86_REG_RBP, 0x465244)
                    self.cpu.emu_start(0x5d04, 0x5e40, count=1000)
                    assert self.reg(UC_X86_REG_RIP) == 0x5e40
                    assert self.get("i", self.objects + 0x20) == (count,)
                saved_anchor, = self.get("i", self.config + 0x65c)
                assert saved_anchor == anchor, (anchor, count, saved_anchor)
                self.draw(1000, 600, 1, 1, saved_anchor, listed=count is not None)
                assert self.background_position[0] == expected_x, (anchor, count, self.background_position)
        return len(anchors) * len(counts)

    def check_viewport_cache(self, image):
        badge = BadgeSample(image, Viewport(1, 0, 2, 7, 8, 600))
        badge.put("d", badge.window + 0x108, sys.float_info.max)
        assert badge.frame(Frame(1000, 1))[0] == 1
        badge_dimensions = badge.get("2d", badge.window + 0x100)
        assert badge_dimensions == (300, sys.float_info.max)

        self.put("2d", self.window + 0x100, *badge_dimensions)
        self.draw(800, 600, 1, 1, 1, opened=False, reset_dimensions=False)
        assert self.dimension_reads == [True] and self.get("2d", self.window + 0x100) == (300, 400)

        self.draw(800, 600, 0.5, 1, 1, reset_dimensions=False)
        assert self.dimension_reads == [] and self.background_position == (90.0, 90.0)

        self.set(UC_X86_REG_RSI, self.window)
        self.cpu.emu_start(0x4bdc, 0x4bf8, count=20)
        assert self.reg(UC_X86_REG_RIP) == 0x4bf8
        assert self.get("2d", self.window + 0x100) == (sys.float_info.max,) * 2

        self.draw(800, 600, 0.5, 1, 1, reset_dimensions=False)
        assert self.dimension_reads == [True, False] and self.background_position == (490.0, 390.0)
        assert self.get("2d", self.window + 0x100) == (600, 800)

    def check_empty_scroll(self):
        self.put("2d", self.window + 0x100, 300.0, 400.0)
        self.put("2Q", self.objects, self.list + 0x600, self.list + 0x600)
        self.put("Q", self.hud + 0xb0, self.objects + 0x800)
        self.put("Q", self.objects + 0x808, self.strings)
        self.put("Q", self.vtable + 0x48, self.exit + 0xc0)
        self.stub(self.exit + 0xc0, lambda *_: self.float_result(0.0))
        cases = list(product((False, True), (False, True), ((1, 0.0), (30, 211.25)), (-4, 8, 400)))
        for opened, listed, (text_scale, limit), offset in cases:
            self.put("B", self.hud + 0x110, opened)
            self.put("Q", 0x49ec48, self.objects if listed else 0)
            self.put("2f", self.config + 0x668, 1, text_scale)
            self.put("2f", self.hud + 0x1b0, offset, 31)
            self.put("Q", self.stack, self.exit)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, self.hud)
            self.set(UC_X86_REG_RDX, self.context)
            self.cpu.emu_start(0x94c20, self.exit, count=5000)
            assert self.reg(UC_X86_REG_RIP) == self.exit
            expected = (min(max(0, offset), limit), limit) if opened and listed else (offset, 31)
            assert self.get("2f", self.hud + 0x1b0) == expected, (opened, listed, text_scale, offset)
        return len(cases)


class PanelBorderBlendSample(HistoryScissorSample):
    def __init__(self, image):
        super().__init__(image)
        self.raster = None
        self.version = self.base + 0x90
        self.put("Q", 0x465210, self.version)
        programs, program, quad, functions = (self.heap + offset for offset in (0x4000, 0x4400, 0x4800, 0x4c00))
        self.put("Q", programs + 0x88, program)
        self.put("IB", program + 0x340, 18, 1)
        self.put("Q", 0x4a4e80, quad)
        self.put("I", quad + 0x10, 73)
        self.put("Q", 0x4a4e70, functions)
        self.put("Q", self.renderer + 0x240, functions)
        self.stub(0x30e910, lambda *_: self.set(UC_X86_REG_RAX, programs))
        for address in (0x30da70, 0x30d9f0):
            self.stub(address, lambda *_: None)
        self.cpu.hook_add(UC_HOOK_CODE, self.capture_tint, begin=0xdb7e0, end=0xdb7e0)
        for index, (slot, callback) in enumerate((
            (0x48d5a0, lambda *_: self.capture_gl("factors")),
            (0x48d600, lambda *_: self.capture_gl("disable")),
            (functions + 0x68, lambda *_: None),
            (functions + 0x38, lambda *_: None),
            (0x48d618, self.draw_composite),
        )):
            address = self.exit + 0x120 + 16 * index
            self.put("Q", slot, address)
            self.stub(address, callback)

    def stub(self, address, callback):
        if address not in (0x97070, 0xe1400, 0xdb7e0):
            super().stub(address, callback)

    def capture_tint(self, *_):
        color, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x30)
        self.tint = self.get("4f", color)

    def draw_composite(self, *_):
        registers = UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_R8D, UC_X86_REG_R9D
        assert tuple(self.reg(reg) for reg in registers) == (5, 4, 0x1403, 0)
        self.record_raster("tint")
        self.events.append(("composite", *self.tint))

    def rectangle(self, *args):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        self.record_raster({0x97184: "badge mask", 0x97c2c: "panel mask", 0x98220: "border"}[caller])
        if caller == 0x97184:
            self.events.append("badge mask")
        else:
            super().rectangle(*args)

    def capture_gl(self, operation):
        registers = (UC_X86_REG_ECX, UC_X86_REG_EDX) if operation == "factors" else (UC_X86_REG_ECX,)
        arguments = tuple(self.reg(register) for register in registers)
        if self.raster is not None and operation != "factors" and arguments[0] in self.raster:
            self.raster[arguments[0]] = operation == "enable"
        self.events.append((operation, *arguments))

    def record_raster(self, draw):
        if self.raster is not None:
            self.raster_draws.append((draw, tuple(self.raster.values())))

    def enable(self, *_):
        self.capture_gl("enable")

    def prepare_blend(self, version, mode, effects, rounded=False):
        self.put("i", self.version, version)
        self.put("i", self.config + 0x6c4, mode)
        self.put("2B", self.config + 0x63b, rounded, effects)
        state = self.renderer + 0x130
        self.cpu.mem_write(state, bytes(0x100))
        for capability_index in (3, 4, 7):  # Lighting, alpha test and depth test start enabled.
            self.put("i", state + 0x2c + 4 * capability_index, 1)

    @staticmethod
    def composite_events(version, mode, effects):
        events = [("disable", 0xb71)]
        if version == 15:
            events.extend((("disable", 0xb50), ("disable", 0xbc0), ("enable", 0xde1)))
        alpha = 0.75 if mode == 1 else (0.5 if effects else 0.65)
        tint = struct.unpack("<4f", struct.pack("<4f", 0.05, 0.05, 0.05, alpha))
        events.append(("composite", *tint))
        return events

    def verify(self):
        for caller, target in (
            (0x98847, 0x97c50), (0x97e92, 0x97070), (0x971df, 0xe1560),
            (0x97ea6, 0x97a30), (0x97c27, 0xdc350),
            (0x97fb0, 0xdb7e0), (0x9821b, 0xdc350), (0x98298, 0xe0f70),
        ):
            opcode, displacement = self.get("Bi", caller)
            assert opcode == 0xe8 and caller + 5 + displacement == target

        cases = list(product((15, 54), (0, 1), (False, True), (False, True)))
        for version, mode, opened, listed in cases:
            self.prepare_blend(version, mode, False)
            actual = self.draw(800, 600, 1, 1, 0, opened=opened, listed=listed)
            expected = [("enable", 0xbe2), ("factors", 1, 1), ("factors", 1, 0x303)]
            if opened:
                expected.append("background")
            expected.extend(self.composite_events(version, mode, False))
            if opened and listed:
                expected.append("border")
            if opened:
                expected.extend((("enable", 0xc11), (20, 50, 580, 350)))
            assert actual == expected, (version, mode, opened, listed, actual)
        return len(cases)

    def verify_unread(self, image):
        badge = BadgeSample(image, Viewport(1.25, 0, 7, 41, 11, 600))
        assert badge.frame(Frame(1000, 0))[0] == 0
        assert badge.frame(Frame(1000, 1))[0] == 1
        assert badge.frame(Frame(1501, 1))[0] == 1
        badge_row, = badge.pointers(*badge.get("2Q", badge.hud + 0x98))
        assert badge.get("2B", badge_row + 0x2c) == (1, 0)
        self.install_mask_row(badge, badge_row)
        cases = list(product((15, 54), (0, 1), (False, True), (False, True)))
        for version, mode, effects, rounded in cases:
            self.prepare_blend(version, mode, effects, rounded)
            actual = self.draw(800, 600, 1.25, 1.25, 0, opened=False)
            expected = [("enable", 0xbe2), ("factors", 1, 1)]
            if rounded:
                expected.append("badge mask")
            expected.append(("factors", 1, 0x303))
            expected.extend(self.composite_events(version, mode, effects))
            assert actual == expected, (version, mode, effects, rounded, actual)
        return len(cases)

    def install_mask_row(self, sample, source):
        row_list = self.heap + 0x3000
        row = row_list + 0x40
        self.put("2Q", self.hud + 0x98, row_list, row_list + 0x10)
        self.put("Q", row_list, row)
        self.cpu.mem_write(row, bytes(sample.cpu.mem_read(source, 0x40)))

    def verify_status_mask(self, image):
        status = PanelSample(image)
        viewport = CountViewport(1.25, 1, 800, 600, 41, 7, 11, raw=True)
        assert status.frame(True, 12, 1, viewport)[0]
        row, = status.pointers(*status.get("2Q", status.hud + 0x98))
        assert status.get("2B", row + 0x2c) == (1, 0)
        self.install_mask_row(status, row)

        cases = list(product((15, 54), (0, 1), (False, True), (False, True)))
        for version, mode, effects, rounded in cases:
            self.prepare_blend(version, mode, effects, rounded)
            actual = self.draw(800, 600, 1.25, 1, 1)
            assert actual[:2] == [("enable", 0xbe2), ("factors", 1, 1)], actual
            expected = ["badge mask"] if rounded else []
            expected.extend((("factors", 1, 0x303), "background"))
            expected.extend(self.composite_events(version, mode, effects))
            assert actual[2:-3] == expected, (version, mode, effects, rounded, actual)
            assert actual[-3:-1] == ["border", ("enable", 0xc11)], actual
        return len(cases)

    def verify_raster(self, image):
        badge = BadgeSample(image, Viewport(1.25, 0, 7, 41, 11, 600))
        assert badge.frame(Frame(1000, 1))[0] == 1
        row, = badge.pointers(*badge.get("2Q", badge.hud + 0x98))
        self.install_mask_row(badge, row)

        cases = list(product((False, True), repeat=5))
        for depth, cull, stencil, rounded, opened in cases:
            self.prepare_blend(54, 1, False, rounded)
            incoming = depth, cull, stencil
            self.raster = dict(zip((0xb71, 0xb44, 0xb90), incoming, strict=True))
            self.raster_draws = []
            for index, enabled in zip((7, 8, 10), incoming, strict=True):
                self.put("i", self.renderer + 0x130 + 0x2c + 4 * index, enabled)
            self.draw(800, 600, 1.25, 1.25, 0, opened=opened)
            after_mask = False, cull, stencil
            expected = [("badge mask", incoming)] if rounded else []
            if opened:
                expected.append(("panel mask", incoming))
            expected.append(("tint", after_mask))
            if opened:
                expected.append(("border", after_mask))
            assert self.raster_draws == expected, (incoming, rounded, opened, self.raster_draws)
            assert not {(operation, capability) for operation in ("enable", "disable")
                        for capability in (0xb44, 0xb90)}.intersection(self.events), self.events
        self.raster = None
        return len(cases)


class PanelScissorLifecycleSample(HistoryScissorSample):
    submission_end = 0x985b7

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", self.renderer + 0x258, self.font)
        self.put("Q", 0x48d600, self.exit + 0x1e0)
        self.stub(self.exit + 0x1e0, self.disable)
        for address, operation in ((0x18440, "upload"), (0x18c90, "compute"), (0x18c10, "draw")):
            self.stub(address, lambda *_, op=operation: self.events.append((op, self.enabled, self.box)))
        self.cpu.hook_add(UC_HOOK_CODE, self.composer, begin=0x97279, end=0x97279)

    def enable(self, *_):
        super().enable()
        self.enabled = True

    def scissor(self, *_):
        super().scissor()
        self.box = self.events[-1]

    def disable(self, *_):
        assert self.reg(UC_X86_REG_ECX) == 0xc11
        self.enabled = False
        self.events.append("disable")

    def composer(self, *_):
        self.events.append(("composer", self.enabled, self.box))
        # The list lookup has succeeded. Other replays exercise the input line.
        self.set(UC_X86_REG_RIP, 0x979cd)

    def verify(self):
        host_box = (3, 4, 81, 110)
        history_box = (20, 50, 580, 350)
        cases = tuple(product((False, True), repeat=4))
        for enabled, opened, listed, batched in cases:
            self.enabled, self.box = enabled, host_box
            self.put("B", self.renderer + 0x12c, batched)
            self.put("2Q", self.hud + 0x98, 0, 0)
            events = self.draw(800, 600, 1, 1, 0, opened=opened, listed=listed)
            expected = []
            if opened:
                expected.append("background")
                if listed:
                    expected.append("border")
                expected.extend(("enable", history_box))
            if batched:
                clip = (True, history_box) if opened else (enabled, host_box)
                expected.extend((operation, *clip) for operation in ("upload", "compute", "draw"))
            if opened:
                expected.append("disable")
                if listed:
                    expected.append(("composer", False, history_box))
            assert events == expected, (enabled, opened, listed, batched, events)
            assert (self.enabled, self.box) == ((False, history_box) if opened else (enabled, host_box))
        return len(cases)


class ComposerRectangleSample(Sample):
    def verify(self):
        for caller, target in (
            (0x9752c, 0xdc350), (0x97682, 0xe0f70), (0x978fd, 0xdc350),
            (0x97905, 0xe12f0), (0x979c8, 0xdc350),
        ):
            opcode, displacement = self.get("Bi", caller)
            assert opcode == 0xe8 and caller + 5 + displacement == target

        renderer, programs, program, quad, functions, matrices, matrix, radii, fill, border, rectangle = (
            self.heap + index * 0x400 for index in range(11)
        )
        self.put("2Q", renderer + 8, matrices, matrices + 16)
        self.put("2Q", renderer + 0x20, 0, 1)
        self.put("Q", renderer + 0x240, functions)
        self.put("Q", matrices, matrix)
        self.put("16d", matrix, *(float(i % 5 == 0) for i in range(16)))
        self.put("Q", programs + 0x98, program)
        self.put("IB", program + 0x340, 18, 1)
        self.put("Q", 0x4a4e80, quad)
        self.put("I", quad + 0x18, 73)
        self.put("Q", 0x4a4e70, functions)
        self.stub(0x30e910, lambda *_: self.set(UC_X86_REG_RAX, programs))
        for address in (0xa1b0, 0x802d0, 0x30da70, 0x30da30, 0x30d9f0, 0x30d9a0, 0x30d970, 0x30d940):
            self.stub(address, lambda *_: None)

        commands = []
        for index, (slot, name, registers) in enumerate((
            (0x48d620, "enable", (UC_X86_REG_RCX,)),
            (0x48d600, "disable", (UC_X86_REG_RCX,)),
            (0x48d5a0, "factors", (UC_X86_REG_RCX, UC_X86_REG_RDX)),
            (functions + 0x68, "program", (UC_X86_REG_RCX,)),
            (functions + 0x38, "vertex array", (UC_X86_REG_RCX,)),
            (0x48d618, "draw", (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)),
        )):
            address = self.exit + 0x100 + 16 * index
            self.put("Q", slot, address)
            self.stub(address, lambda *_, op=name, args=registers:
                      commands.append((op, *(self.reg(register) for register in args))))

        def bits(value):
            return struct.unpack("<I", struct.pack("<f", value))[0]

        draws = ((30.0, 12.0, 0.8), (10.0, 8.0, 0.75), (1.0, 10.0, 0.5))
        self.put("4f", radii, 2, 2, 2, 2)
        self.put("5f", border, 0.25, 0.25, 0.25, 0.5, 1.0)
        for width, height, alpha in draws:
            self.put("4f", fill, 0.2, 0.2, 0.2, alpha)
            self.put("Q", self.stack, self.exit)
            self.put("f4x4Q", self.stack + 0x28, height, radii, fill, border, rectangle)
            for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, renderer),
                                    (UC_X86_REG_XMM1, bits(12.0)), (UC_X86_REG_XMM2, bits(20.0)),
                                    (UC_X86_REG_XMM3, bits(width))):
                self.set(register, value)
            self.cpu.emu_start(0xdc350, self.exit, count=4000)
            assert self.reg(UC_X86_REG_RIP) == self.exit
            assert self.get("Q", renderer + 0x28) == (1,)
        expected = [("program", 18), ("vertex array", 73)] + [("draw", 5, 4, 0x1403, 0)] * len(draws)
        assert commands == expected, commands
        return len(draws)


class PanelFrameClipSample(HistoryScissorSample):
    submission_end = 0x985b7

    def __init__(self, image):
        super().__init__(image)
        self.viewport = ViewportTrace()
        self.viewport.install(self, image, self.exit + 0x200)
        self.put("Q", self.renderer + 0x258, self.font)
        self.put("Q", self.vtable + 0x78, self.exit + 0x210)
        self.put("Q", 0x48d600, self.exit + 0x220)
        self.stub(self.exit + 0x210, lambda *_: None)
        self.stub(self.exit + 0x220, self.disable)
        self.stub(0xe1970, lambda *_: self.float_result(0.5))
        self.cpu.hook_add(UC_HOOK_CODE, self.capture_clip, begin=0xe0f70, end=0xe0f70)
        self.cpu.mem_write(self.hud + 0x11c, b"M\0")

    def rectangle(self, *_):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        if caller in (0x97c2c, 0x98220):
            super().rectangle()

    def disable(self, *_):
        assert self.reg(UC_X86_REG_ECX) == 0xc11

    def label_width(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.hud + 0x11c
        self.float_result(6.0 if self.reg(UC_X86_REG_R9D) else 0.0)

    def capture_clip(self, *_):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        assert caller in (0x9829d, 0x97687)
        assert self.get("2i", self.renderer + 0xd4) == (self.raw_width, self.raw_height)
        registers = (UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3)
        xyz = tuple(struct.unpack("<f", struct.pack("<I", self.reg(reg) & 0xffffffff))[0] for reg in registers)
        height, = self.get("f", self.reg(UC_X86_REG_RSP) + 0x28)
        self.logical_clips.append((*xyz, height))

    def verify(self, executable):
        frames = ((800, 600, 1, 1, 0), (801, 601, 1.3, 1.25, 1))
        samples = []
        for frame in frames:
            reference = None
            for live_viewport in ((0, 0, *frame[:2]), (41, 37, 720, 540), (7, 11, 53, 29)):
                self.viewport.reset()
                self.viewport.live = live_viewport
                self.logical_clips = []
                events = self.draw(*frame)
                background, border, history_enable, history_clip, input_enable, input_clip = events
                assert (background, border, history_enable, input_enable) == ("background", "border", "enable", "enable")
                clips = history_clip, input_clip
                if reference is None:
                    reference = clips
                assert clips == reference, (frame, live_viewport, clips)
                assert self.viewport.live == live_viewport and not self.viewport.writes
                samples.extend(((*frame[:3], *logical), pixels)
                               for logical, pixels in zip(self.logical_clips, clips, strict=True))
        assert samples[0][1] == (20, 50, 580, 350)
        assert samples[1][1] == (25, 20, 570, 29)
        if executable is not None:
            trace_input = "".join(" ".join(map(str, inputs)) + "\n" for inputs, _ in samples)
            trace = subprocess.run([executable.resolve(), "frame-clip"], input=trace_input, text=True,
                                   capture_output=True, check=True)
            for (inputs, expected), output in zip(samples, trace.stdout.splitlines(), strict=True):
                assert tuple(map(int, output.split())) == expected, (inputs, expected, output)
        return len(samples)


class PanelIndexedScissorSample(PanelFrameClipSample):
    def __init__(self, image):
        for slot, import_address in ((0x48d620, 0x10c9090), (0x48d6b0, 0x10c9120), (0x48d600, 0x10c9070)):
            target, = struct.unpack_from("<Q", image, slot)
            assert target and (target,) == struct.unpack_from("<Q", image, import_address)
        super().__init__(image)

    def enable(self, *_):
        super().enable()
        self.indexed = tuple((True, box) for _, box in self.indexed)
        self.transitions.append(("enable", self.indexed))

    def scissor(self, *_):
        super().scissor()
        self.indexed = tuple((enabled, self.events[-1]) for enabled, _ in self.indexed)
        self.transitions.append(("scissor", self.indexed))

    def disable(self, *_):
        super().disable()
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        assert caller in (0x9857f, 0x9790a)
        self.indexed = tuple((False, box) for _, box in self.indexed)
        self.transitions.append(("disable", self.indexed))

    def verify_indexed(self):
        boxes = ((3, 4, 81, 110), (5, 6, 17, 23))
        history_box, input_box = (20, 50, 580, 350), (25, 20, 570, 29)
        cases = tuple(product((False, True), repeat=3))
        for enabled, opened, listed in cases:
            initial = ((enabled, boxes[0]), (not enabled, boxes[1]))
            self.indexed, self.transitions, self.logical_clips = initial, [], []
            self.draw(800, 600, 1, 1, 0, opened=opened, listed=listed)
            expected = []
            if opened:
                expected += [("enable", ((True, boxes[0]), (True, boxes[1]))),
                             ("scissor", ((True, history_box),) * 2),
                             ("disable", ((False, history_box),) * 2)]
                if listed:
                    expected += [("enable", ((True, history_box),) * 2),
                                 ("scissor", ((True, input_box),) * 2),
                                 ("disable", ((False, input_box),) * 2)]
            assert self.transitions == expected, (initial, opened, listed, self.transitions)
            assert self.indexed == (expected[-1][1] if expected else initial)
        return len(cases)


class ComposerHorizontalSample(PanelFrameClipSample):
    def __init__(self, image):
        super().__init__(image.data)
        self.original_font = captured_hud_font(image)
        self.original_font.put("3B", self.original_font.type0 + 0x1299c, 0, 0, 0)
        self.cpu.hook_add(UC_HOOK_CODE, self.capture_horizontal, begin=0x977de, end=0x977de)

    def label_width(self, *_):
        address = self.reg(UC_X86_REG_RDX)
        text = bytes(self.cpu.mem_read(address, 128)).split(b"\0", 1)[0]
        size = value(self.reg(UC_X86_REG_XMM2))
        limit = self.reg(UC_X86_REG_R9D)
        font = self.original_font
        font.cpu.mem_write(font.text, text + b"\0")
        self.float_result(value(font.call(0xebd0, font.type0, font.text, r9=limit, size=size)))

    def capture_horizontal(self, *_):
        registers = (UC_X86_REG_XMM11, UC_X86_REG_XMM9, UC_X86_REG_XMM8)
        self.horizontal = tuple(value(self.reg(reg)) for reg in registers)

    def rectangle(self, *_):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        if caller in (0x97902, 0x979cd):
            self.rectangles[caller] = self.reg(UC_X86_REG_XMM1) & 0xffffffff
        if caller == 0x979cd:
            self.caret_width = value(self.reg(UC_X86_REG_XMM3))
        super().rectangle()

    def verify(self, executable):
        samples = []
        for text, cursor, anchor in (("W" * 60, 45, 34), ("W" * 60, 34, 45), ("Hello", 4, 1)):
            self.cpu.mem_write(self.hud + 0x11c, text.encode() + b"\0")
            self.put("2Q", self.hud + 0x1a0, cursor, anchor)
            self.logical_clips, self.rectangles = [], {}
            self.draw(801, 601, 0.5, 0.8, 1)
            assert self.horizontal[0] == self.logical_clips[-1][0]
            assert (self.horizontal[1] < 0) == (len(text) == 60)
            coords = self.rectangles[0x979cd], self.rectangles[0x97902]
            samples.append(((*self.horizontal, cursor, anchor, text), coords))
        assert samples[0][1] == (0x44420001, 0x441f1333), samples[0]
        if executable is not None:
            trace_input = "".join(" ".join(map(str, inputs)) + "\n" for inputs, _ in samples)
            trace = subprocess.run([executable.resolve(), "composer-x"], input=trace_input, text=True,
                                   capture_output=True, check=True)
            for (inputs, expected), output in zip(samples, trace.stdout.splitlines(), strict=True):
                assert tuple(map(int, output.split())) == expected, (inputs, expected, output)
        return len(samples)

    def verify_offscreen_caret(self):
        self.cpu.mem_write(self.hud + 0x11c, b" " * 101 + b"A\0")
        self.put("2Q", self.hud + 0x1a0, 100, 100)
        self.logical_clips, self.rectangles = [], {}
        self.draw(320, 1240, 1.295655227774433, 1, 1)
        assert value(self.rectangles[0x979cd]) == -1.02001953125
        assert self.caret_width == 1.0


def cases():
    yield ("S",)
    yield ("R",)
    yield ("C",)
    for index in range(108):
        yield ("P", -1, 0xff010000 | index, index % 7, index % 3, f"item{index}", f"detail{index}")
    yield ("P", -2, 0xff112233, 5, 1, "info", "earlier")
    yield ("P", -2, 0xffffeeee, 1, 0, "info", "repeated-id")
    yield ("P", -1, 0x10203040, 3, 255, "activity", "later")
    yield ("R",)
    yield ("P", -1, 0, 0, 0, "heading", "different")
    yield ("C",)
    yield ("P", 0, 0xffffffff, 255, 1, "zero-id", "later")
    yield ("C",)


def check_records(executable, images):
    events = list(cases())
    trace_input = "".join(" ".join(map(str, event)) + "\n" for event in events)
    trace = subprocess.run([executable.resolve()], input=trace_input, text=True, capture_output=True, check=True)
    lines = trace.stdout.splitlines()
    for image in images:
        sample = RecordsSample(image.read_bytes())
        for index, (event, line) in enumerate(zip(events, lines, strict=True)):
            if event[0] == "P":
                sample.dispatch(3, event[1:])
            elif event[0] == "C":
                sample.dispatch(5)
            elif event[0] == "R":
                sample.dismiss()
            expected = sample.snapshot()
            assert line.split() == expected, (index, event, line, expected)
        print(f"{image}: {len(events)} matching panel record states")
        print(f"{image}: {sample.check_dismiss_gate()} panel dismissal and list states replayed")
        print(f"{image}: {sample.check_list_changes_preserve_scroll()} list changes and wheel inputs replayed")


def check_history_scissors(images, executable):
    viewports = ((800, 600), (801, 601), (777, 1031), (1365, 767), (2561, 1441), (319, 239))
    panel_scales = (0.025, 0.65, 0.75, 1, 1.1, 1.3, 1.75, 2)
    text_scales = (0.8, 1, 1.25, 1.6, 30)
    cases = [(width, height, scale, text_scale, anchor)
             for (width, height), scale, text_scale, anchor in product(viewports, panel_scales, text_scales, (0, 1))]
    witness = cases.index((800, 600, 1.3, 1, 0))
    reference = None
    if executable is not None:
        trace_input = "".join(" ".join(map(str, case)) + "\n" for case in cases)
        trace = subprocess.run([executable.resolve(), "scissor"], input=trace_input, text=True,
                               capture_output=True, check=True)
        reference = [tuple(map(int, line.split())) for line in trace.stdout.splitlines()]

    for image in images:
        contents = image.read_bytes()
        sample = HistoryScissorSample(contents)
        actual = [sample.pixels(*case) for case in cases]
        assert actual[witness] == (20, 50, 759, 470), (image, cases[witness], actual[witness])
        if reference is None:
            reference = actual
        for case, native, expected in zip(cases, actual, reference, strict=True):
            assert native == expected, (image, case, native, expected)
        print(f"{image}: {len(cases)} history scissor rectangles replayed")
        print(f"{image}: {sample.check_chrome_gates()} panel background and border combinations replayed")
        print(f"{image}: {sample.check_status_anchor()} panel anchor and status states replayed")
        sample.check_viewport_cache(contents)
        print(f"{image}: shared panel viewport cache and GUI tick reset replayed")
        print(f"{image}: {sample.check_empty_scroll()} empty or absent history scroll states replayed")
        lifecycle = PanelScissorLifecycleSample(contents).verify()
        print(f"{image}: {lifecycle} panel scissor lifecycles replayed")
        rectangles = ComposerRectangleSample(contents).verify()
        print(f"{image}: {rectangles} composer rectangle submission states replayed")
        frame_clips = PanelFrameClipSample(contents).verify(executable)
        print(f"{image}: {frame_clips} panel clips projected against the physical frame")
        indexed_clips = PanelIndexedScissorSample(contents).verify_indexed()
        print(f"{image}: {indexed_clips} panel scissor handoffs replayed with two viewport indices")
        captured = Image(image)
        composer = ComposerHorizontalSample(captured)
        positions = composer.verify(executable)
        print(f"{image}: {positions} composer caret and selection positions matched")
        composer.verify_offscreen_caret()
        print(f"{image}: composer submitted a caret with nominal bounds outside the viewport")
        separators = HistorySeparatorSample(captured).verify(executable)
        print(f"{image}: {separators} unread separator and following message positions matched")
        backdrop = PanelBorderBlendSample(contents)
        print(f"{image}: {backdrop.verify()} panel border and backdrop blend paths replayed")
        print(f"{image}: {backdrop.verify_unread(contents)} closed unread backdrop blend paths replayed")
        print(f"{image}: {backdrop.verify_status_mask(contents)} open panel status and backdrop blend paths replayed")
        print(f"{image}: {backdrop.verify_raster(contents)} panel and unread raster states replayed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", metavar="PATH", nargs="+", type=Path,
                        help="trace executable followed by images, or only images with --scissor-only")
    parser.add_argument("--scissor-only", action="store_true", help="compare history scissor rectangles between images")
    args = parser.parse_args()
    if args.scissor_only:
        if len(args.paths) < 2:
            parser.error("--scissor-only requires two original images")
        check_history_scissors(args.paths, None)
        return
    executable, *images = args.paths
    if not images:
        parser.error("expected a trace executable followed by the original images")
    check_records(executable, images)
    check_history_scissors(images, executable)


if __name__ == "__main__":
    main()
