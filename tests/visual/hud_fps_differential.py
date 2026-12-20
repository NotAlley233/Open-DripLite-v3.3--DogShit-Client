"""Compare FPS sampling, HUD rows and frame-stage timing using the two memory images."""

import argparse
from collections import deque
from itertools import chain, product
from pathlib import Path
import random
import struct
import subprocess

from unicorn import Uc, UcError, UC_ARCH_X86, UC_ERR_READ_UNMAPPED, UC_HOOK_CODE, UC_HOOK_MEM_READ_UNMAPPED, UC_MODE_64
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
    UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_R12, UC_X86_REG_R14, UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RSI, UC_X86_REG_XMM0, UC_X86_REG_XMM1,
    UC_X86_REG_XMM2, UC_X86_REG_XMM3, UC_X86_REG_XMM6, UC_X86_REG_XMM9,
)


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def non_payload(word):
    return 0x7FC00000 if (word & 0x7FFFFFFF) > 0x7F800000 else word


class Machine:
    base = 0x800000
    state = base + 0x100
    blocks = base + 0x1000
    samples = base + 0x2000
    stack = base + 0x8008
    exit = base + 0xA000
    font_ptr = base + 0xB000
    font = base + 0xC000
    vtable = base + 0xD000
    width_entry = base + 0xE000
    height_entry = base + 0xE010
    config = base + 0xF000

    def __init__(self, data):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        for page in (0x8B000, 0x92000, 0x93000, 0x422000, 0x465000, 0x46B000):
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, data[page:page + 0x1000])
        self.cpu.mem_map(self.base, 0x10000)
        self.clock_hook = self.stub(0x422940, self.clock)
        self.stub(0x4226E0, self.drop_block)
        self.stub(self.width_entry, self.measure)
        self.stub(self.height_entry, self.height)
        self.stub(0x92ED0, self.row_args)
        self.put("Q", 0x4651F0, self.font_ptr)
        self.put("Q", self.font_ptr, self.font)
        self.put("Q", self.font, self.vtable)
        self.put("Q", self.vtable + 0x48, self.width_entry)
        self.put("Q", self.vtable + 0x20, self.height_entry)

    def put(self, fmt, addr, *args):
        self.cpu.mem_write(addr, struct.pack("<" + fmt, *args))

    def get(self, fmt, addr):
        return struct.unpack("<" + fmt, self.cpu.mem_read(addr, struct.calcsize("<" + fmt)))

    def stub(self, addr, callback):
        self.cpu.mem_write(addr, b"\xc3")
        return self.cpu.hook_add(UC_HOOK_CODE, callback, begin=addr, end=addr)

    def reg(self, name):
        return self.cpu.reg_read(name)

    def clock(self, *_):
        self.cpu.reg_write(UC_X86_REG_RAX, self.now)

    def drop_block(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.samples

    def measure(self, *_):
        assert self.reg(UC_X86_REG_XMM2) & 0xFFFFFFFF == bits(9)
        self.cpu.reg_write(UC_X86_REG_XMM0, self.text_width)

    def height(self, *_):
        assert self.reg(UC_X86_REG_XMM1) & 0xFFFFFFFF == bits(10)
        self.cpu.reg_write(UC_X86_REG_XMM0, self.line_height)

    def row_args(self, *_):
        x, y = (self.reg(reg) & 0xFFFFFFFF for reg in (UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        sp = self.reg(UC_X86_REG_RSP)
        w, h, radius = (self.get("I", sp + off)[0] for off in (0x28, 0x30, 0x38))
        assert self.get("I", sp + 0x40) == (bits(3.5),)
        self.rect = (x, y, w, h, radius)

    def reset(self, now):
        self.put("7Q", self.state + 8, self.blocks, self.blocks + 32, 0, 0, 0, now, 60)
        self.put("4Q", self.blocks, *(self.samples + index * 0x1000 for index in range(4)))

    def sample(self, now):
        self.now = now
        self.put("Q", self.stack, self.exit)
        self.cpu.reg_write(UC_X86_REG_RCX, self.state)
        self.cpu.reg_write(UC_X86_REG_RSP, self.stack)
        self.cpu.emu_start(0x93080, self.exit, count=1200)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        return self.get("I", self.state + 0x40)

    def row(self, advance, width, height, rounded):
        self.text_width, self.line_height = width, height
        self.put("B", self.config + 0x63B, rounded)
        self.cpu.reg_write(UC_X86_REG_RSP, self.stack + 8)
        self.cpu.reg_write(UC_X86_REG_RSI, self.state)
        self.cpu.reg_write(UC_X86_REG_R12, self.config)
        self.cpu.reg_write(UC_X86_REG_XMM6, advance)
        self.rect = None
        self.cpu.emu_start(0x8BE55, 0x8BF49, count=300)
        assert self.reg(UC_X86_REG_RIP) == 0x8BF49
        text_xy = self.reg(UC_X86_REG_XMM9)
        return self.rect + (text_xy & 0xFFFFFFFF, (text_xy >> 32) & 0xFFFFFFFF)


class HeaderMachine(Machine):
    memory = Machine.base + 0x10000
    frame = memory + 0x000
    host_pointer = memory + 0x100
    host = memory + 0x200
    config_pointer = memory + 0x380
    glyph_font_pointer = memory + 0x390
    glyph_font = memory + 0x400
    glyph_table = memory + 0x440
    text_wrappers = memory + 0x500
    texts = memory + 0x600
    rows_memory = memory + 0x1000
    glyph_control = memory + 0x1400
    copies_memory = memory + 0x1500
    glyph_width_entry = Machine.width_entry + 0x20
    duplicate_entry = Machine.width_entry + 0x30

    def __init__(self, data):
        super().__init__(data)
        for page in (0x4000, 0x464000, 0x48D000):
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, data[page:page + 0x1000])
        self.cpu.mem_map(self.memory, 0x2000)
        self.stub(self.glyph_width_entry, self.measure_glyph)
        self.stub(self.duplicate_entry, self.duplicate_text)
        self.stub(0x464370, self.release_text)
        self.stub(0x422600, self.allocate_glyph)
        self.stub(0x92D90, self.text_args)
        self.put("Q", 0x465688, self.config_pointer)
        self.put("Q", self.config_pointer, self.config)
        self.put("Q", 0x4651F8, self.glyph_font_pointer)
        self.put("Q", self.glyph_font_pointer, self.glyph_font)
        self.put("Q", self.glyph_font, self.glyph_table)
        self.put("Q", self.glyph_table + 0x50, self.glyph_width_entry)
        self.put("Q", 0x48DAC8, self.duplicate_entry)
        self.put("Q", self.frame + 8, self.host_pointer)
        self.put("Q", self.host_pointer, self.host)
        self.put("d", self.host + 0xF8, 320.0)
        for index, text in enumerate((b"Title\0", b"Detail\0", b"Alternate\0")):
            wrapper = self.text_wrappers + index * 16
            address = self.texts + index * 16
            self.put("Q", self.state + 0x100 + index * 16, wrapper)
            self.put("Q", wrapper + 8, address)
            self.cpu.mem_write(address, text)

    def measure(self, *_):
        size = self.reg(UC_X86_REG_XMM2) & 0xFFFFFFFF
        if size == bits(10):
            width = self.title_width
        else:
            assert size == bits(9)
            width = self.detail_width
        self.cpu.reg_write(UC_X86_REG_XMM0, width)

    def height(self, *_):
        size = self.reg(UC_X86_REG_XMM1) & 0xFFFFFFFF
        if size == bits(10):
            height = self.h10
        else:
            assert size == bits(9)
            height = self.h9
        self.cpu.reg_write(UC_X86_REG_XMM0, height)

    def measure_glyph(self, *_):
        assert self.reg(UC_X86_REG_XMM2) & 0xFFFFFFFF == bits(11.5)
        self.cpu.reg_write(UC_X86_REG_XMM0, self.badge_width)

    def duplicate_text(self, *_):
        source = self.reg(UC_X86_REG_RCX)
        assert source in (self.texts, self.texts + 16, self.texts + 32)
        address = self.copies_memory + len(self.copies) * 16
        self.cpu.mem_write(address, bytes(self.cpu.mem_read(source, 16)))
        self.copies.append((source, address))
        self.cpu.reg_write(UC_X86_REG_RAX, address)

    def release_text(self, *_):
        address = self.reg(UC_X86_REG_RCX)
        assert address in [copy for _, copy in self.copies]
        self.released.append(address)

    def allocate_glyph(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 0x48
        self.cpu.reg_write(UC_X86_REG_RAX, self.glyph_control)

    def row_args(self, *_):
        super().row_args()
        address = self.rows_memory + len(self.rows) * 0x100
        entries = address + 0x60
        self.put("3Q", address, entries, entries, entries + 0x40)
        self.put("2Q", self.reg(UC_X86_REG_RCX), address, 0)
        self.rows.append(self.rect)

    def text_args(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        x = self.reg(UC_X86_REG_XMM3) & 0xFFFFFFFF
        y, = self.get("I", stack + 0x28)
        assert self.get("I", stack + 0x30) == (bits(9 if self.labels else 10),)
        self.labels.append((x, y))
        self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0)

    def header(self, rounded, badge, title, detail, badge_width, title_width, detail_width, h10, h9):
        self.badge_width, self.title_width, self.detail_width = badge_width, title_width, detail_width
        self.h10, self.h9 = h10, h9
        self.rows, self.labels = [], []
        self.copies, self.released = [], []
        self.put("4B", self.config + 0x632, badge, title, detail, rounded)
        self.put("B", self.config + 0x63B, rounded)
        self.cpu.reg_write(UC_X86_REG_RSP, self.stack)
        self.cpu.reg_write(UC_X86_REG_RCX, self.state)
        self.cpu.reg_write(UC_X86_REG_RDX, self.frame)
        self.cpu.emu_start(0x8B580, 0x8BDE3, count=1200)
        assert self.reg(UC_X86_REG_RIP) == 0x8BDE3
        assert len(self.rows) == badge + title
        assert len(self.labels) == title * (1 + detail)
        assert [source for source, _ in self.copies] == (
            [self.texts] * title + [self.texts + (16 if rounded else 32)] * (title * detail))
        assert sorted(self.released) == [copy for _, copy in self.copies]
        empty_row = (0,) * 5
        badge_row = self.rows[0] if badge else empty_row
        title_row = self.rows[badge] if title else empty_row
        if badge:
            assert self.get("I", self.glyph_control + 0x20) == (bits(3.5),)
        if title:
            assert self.labels[0][0] == bits(5)
        badge_y = self.get("I", self.glyph_control + 0x24)[0] if badge else 0
        title_y = self.labels[0][1] if title else 0
        detail_xy = self.labels[1] if title and detail else (0, 0)
        advance = self.reg(UC_X86_REG_XMM6) & 0xFFFFFFFF

        self.cpu.emu_start(0x8BE55, 0x8BF49, count=300)
        assert self.reg(UC_X86_REG_RIP) == 0x8BF49
        fps_x = self.rows[-1][0]
        return badge_row + title_row + (badge_y, title_y) + detail_xy + (advance, fps_x)


class LifetimeMachine(HeaderMachine):
    stage = HeaderMachine.frame + 0x78
    formatter = HeaderMachine.duplicate_entry + 0x10

    def __init__(self, data):
        super().__init__(data)
        for page in (0x3E000, 0x49000, 0x8C000, 0x49E000):
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, data[page:page + 0x1000])
        table = struct.unpack_from("<14Q", data, 0x46B238)
        image_base = table[7] - 0x8C150
        assert tuple(table[index] - image_base for index in (2, 4, 5, 6, 7, 12, 13)) == (
            0x49070, 0x93590, 0x3E380, 0x490A0, 0x8C150, 0x49100, 0x8C140)
        self.put("Q", self.state, self.glyph_table)
        self.put("Q", self.glyph_table + 0x30, 0x490A0)
        self.put("Q", self.state + 0x1E0, self.text_wrappers)
        self.put("Q", 0x49E580, self.formatter)
        self.stub(self.formatter, self.format_number)
        self.cpu.hook_add(UC_HOOK_CODE, self.append_row, begin=0x8BE55, end=0x8BE55)

    def format_number(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.state + 0x208
        assert self.reg(UC_X86_REG_RDX) == 16
        assert self.reg(UC_X86_REG_R8) == self.texts
        value = self.reg(UC_X86_REG_R9) & 0xFFFFFFFF
        if value >= 0x80000000:
            value -= 0x100000000
        # The two source format strings are encoded. Record the integer using host wording.
        self.cpu.mem_write(self.state + 0x208, f"{value} FPS\0".encode().ljust(16, b"\0"))

    def append_row(self, *_):
        assert self.get("Q", self.state + 0xE8) == (self.rows_memory,)
        self.put("2Q", self.rows_memory, self.state + 0x208, 0)
        self.put("Q", self.state + 0xE8, self.rows_memory + 16)
        self.cpu.reg_write(UC_X86_REG_RIP, 0x8C043)

    def initialize(self, now):
        self.put("7Q", self.state + 0xA0, self.blocks, self.blocks + 32, 0, 0, 0, now, 60)
        self.put("4Q", self.blocks, *(self.samples + index * 0x1000 for index in range(4)))
        self.put("I", self.state + 0xD8, 0)
        self.put("3Q", self.state + 0xE0, self.rows_memory, self.rows_memory, self.rows_memory + 16)
        self.cpu.mem_write(self.state + 0x208, bytes(24))
        self.put("B", self.state + 0x84, 1)

    def call(self, address, third=0):
        self.put("Q", self.stack, self.exit)
        self.cpu.reg_write(UC_X86_REG_RCX, self.state)
        self.cpu.reg_write(UC_X86_REG_RDX, self.frame)
        self.cpu.reg_write(UC_X86_REG_R8, third)
        self.cpu.reg_write(UC_X86_REG_RSP, self.stack)
        self.cpu.emu_start(address, self.exit, count=1200)
        assert self.reg(UC_X86_REG_RIP) == self.exit, hex(address)
        return self.reg(UC_X86_REG_RAX)

    def row_cache(self):
        cached_rows = bytes(self.cpu.mem_read(self.state + 0xE0, 24))
        formatted_label = bytes(self.cpu.mem_read(self.state + 0x208, 24))
        return cached_rows, formatted_label

    def render_frame(self, now, millis, enabled, phase4, show):
        self.now = now
        self.put("Q", self.frame + 0x50, millis)
        self.put("B", self.config + 0x628, enabled)
        self.put("B", self.config + 0x63E, show)
        old_enabled = self.call(0x49070)
        self.call(0x93590)
        subscribed = self.call(0x49070)
        assert subscribed == enabled
        if old_enabled != subscribed:
            state = bytes(self.cpu.mem_read(self.state + 0x98, 0x188))
            self.call(0x3E380, subscribed)
            assert bytes(self.cpu.mem_read(self.state + 0x98, 0x188)) == state
        if subscribed and phase4:
            self.put("I", self.stage, 4)
            self.call(0x8C150, self.stage)
        result = -1
        if subscribed:
            before = self.row_cache()
            self.put("I", self.stage, 3)
            self.call(0x8C150, self.stage)
            result, = self.get("I", self.state + 0xD8)
            assert self.row_cache() == before
        row_end, = self.get("Q", self.state + 0xE8)
        label = ""
        if row_end != self.rows_memory:
            label = bytes(self.cpu.mem_read(self.state + 0x208, 16)).split(b"\0", 1)[0].decode()
        return result, label


class Phase4Machine(LifetimeMachine):
    timer = HeaderMachine.memory + 0x1600
    qpc_entry = Machine.width_entry + 0x60
    qpf_entry = Machine.width_entry + 0x70

    def __init__(self, data):
        super().__init__(data)
        for page in (0x5000, 0x2E000, 0x31000, 0xE6000, 0x4A5000):
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, data[page:page + 0x1000])
        self.cpu.hook_del(self.clock_hook)
        self.cpu.mem_write(0x422940, data[0x422940:0x422941])
        self.put("2Q", 0x48D8A8, self.qpc_entry, self.qpf_entry)
        self.stub(self.qpc_entry, lambda *_: self.put("q", self.reg(UC_X86_REG_RCX), self.counter))
        self.stub(self.qpf_entry, lambda *_: self.put("q", self.reg(UC_X86_REG_RCX), self.frequency))
        self.stub(0x58F0, self.broadcast)

    def initialize_timer(self, counter, frequency):
        self.counter = counter
        self.frequency = frequency
        self.put("B", 0x4A5B60, 1)
        self.put("q", 0x4A5EC8, frequency)
        self.cpu.reg_write(UC_X86_REG_RSP, self.stack)
        self.cpu.reg_write(UC_X86_REG_RSI, self.timer)
        self.cpu.reg_write(UC_X86_REG_RDI, self.timer + 8)
        self.cpu.reg_write(UC_X86_REG_RCX, self.timer + 8)
        self.cpu.emu_start(0x2E728, 0x2E773, count=200)
        assert self.reg(UC_X86_REG_RIP) == 0x2E773
        assert self.get("Q", 0x49EAF0) == (self.timer,)
        assert self.get("i", self.timer + 0x20) == (500,)

    def broadcast(self, *_):
        self.stages.append(self.get("i", self.reg(UC_X86_REG_RDX))[0])

    def timed_frame(self, counter, enabled, show_fps):
        self.counter = counter
        self.put("Q", self.stack, self.exit)
        self.cpu.reg_write(UC_X86_REG_RCX, self.timer)
        self.cpu.reg_write(UC_X86_REG_RSP, self.stack)
        self.cpu.emu_start(0x31E90, self.exit, count=200)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        steps, = self.get("i", self.timer + 0x30)

        self.stages = []
        self.cpu.reg_write(UC_X86_REG_RSP, self.stack)
        self.cpu.emu_start(0x2EABF, 0x2EAF1, count=80)
        assert self.reg(UC_X86_REG_RIP) == 0x2EAF1
        assert self.stages == ([4] if steps > 0 else [])
        millis = counter * 1000 // self.frequency
        return (steps, *self.render_frame(0, millis, enabled, bool(self.stages), show_fps))


def check_phase4_clock(trace, data):
    machine = Phase4Machine(data)
    timelines = [
        # The timer existed before the first swap, so its first dispatch uses the initial FPS value.
        (10_000_000, 20_000_000, 2_000_000_000, [(20_200_000, 1, 1), (20_220_000, 1, 1)]),
        # A 2 ms QPC interval at this origin rounds below one step. The next tick publishes 90 FPS.
        (10_000_000, 20_000_000, 1_980_000_000,
         [(20_000_000, 1, 1), (20_020_000, 1, 1), (20_020_001, 1, 1)]),
        # Reset clears the prior remainder. Long frames cap the count and preserve only the fraction.
        (3_579_545, 12_528_407, 3_480_000_000, [
            (12_888_153, 0, 1), (12_893_558, 1, 1), (12_889_942, 1, 1),
            (12_893_558, 1, 0), (12_904_261, 1, 0), (12_913_210, 1, 1),
        ]),
    ]
    commands = []
    expected = []
    for frequency, initial_counter, initial_fps_ns, frames in timelines:
        machine.initialize_timer(initial_counter, frequency)
        machine.initialize(initial_fps_ns)
        commands.extend([f"phase4-reset {initial_counter} {frequency}", f"reset {initial_fps_ns}"])
        for counter, enabled, show_fps in frames:
            millis = counter * 1000 // frequency
            commands.append(f"timed-frame {counter} {frequency} {millis} {enabled} {show_fps}")
            expected.append(machine.timed_frame(counter, enabled, show_fps))
    assert [(steps, label) for steps, _, label in expected[:5]] == [
        (10, "0 FPS"), (0, "0 FPS"), (0, ""), (0, ""), (1, "90 FPS"),
    ]
    output = subprocess.run([trace.resolve()], check=True, capture_output=True, text=True,
                            input="\n".join(commands) + "\n")
    lines = output.stdout.splitlines()
    assert len(lines) == len(expected)
    for wanted, line in zip(expected, lines):
        steps, sample, label = line.split(" ", 2)
        assert (int(steps), int(sample), label) == wanted, (wanted, line)
    return len(lines)


class PhaseDispatchMachine(Machine):
    phases = (4, 5, 6)
    slots = dict(zip(phases, (0x49EAF0, 0x49EAF8, 0x49EB00)))
    timers = dict(zip(phases, (Machine.base + 0x6000, Machine.base + 0x6080, Machine.base + 0x6100)))
    phase_table = 0x4661E0
    frame_stack = Machine.stack + 8
    frame = frame_stack + 0x50
    phase_arg = frame_stack + 0x30
    record = Machine.base + 0x4000
    ready_reference = Machine.base + 0x4100
    untouched_elapsed = 0x3F31333700123456

    def __init__(self, data):
        super().__init__(data)
        for page in (0x1000, 0x5000, 0x2E000, 0x31000, 0xE6000, 0x466000, 0x48D000, 0x49E000):
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, data[page:page + 0x1000])
        image_base = struct.unpack_from("<Q", data, self.phase_table + 0x10)[0] - 0x31E90
        tables = ((self.phase_table, (0x31E70, 0x31E80, 0x31E90)), (0x466208, (0x31E70, 0x31EF0, 0x31F00)))
        for table, expected in tables:
            methods = tuple(pointer - image_base for pointer in self.get("3Q", table))
            assert methods == expected
            self.put("3Q", table, *methods)
        self.stub(0x15F0, self.prepare)
        self.stub(0x422600, self.allocate_timer)
        self.stub(0x58F0, self.broadcast)
        self.stub(0xE6EE0, self.window_queue)
        self.put("2Q", 0x48D8A8, self.width_entry + 0x60, self.width_entry + 0x70)
        self.stub(self.width_entry + 0x60, lambda *_: self.read_clock("QPC"))
        self.stub(self.width_entry + 0x70, lambda *_: self.read_clock("QPF"))
        self.cpu.hook_add(UC_HOOK_CODE, self.update, begin=0x31E90, end=0x31E90)

    def prepare(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.ready_reference
        self.events.append(("prepare",))

    def allocate_timer(self, *_):
        assert self.allocations
        phase = self.allocations.popleft()
        assert self.reg(UC_X86_REG_RCX) == (0x20 if phase == 3 else 0x38)
        self.events.append(("allocate", phase))
        self.cpu.reg_write(UC_X86_REG_RAX, self.timers[phase])

    def read_clock(self, operation):
        assert self.readings
        expected, value = self.readings.popleft()
        assert operation == expected
        self.events.append((operation, value))
        self.put("q", self.reg(UC_X86_REG_RCX), value)
        self.cpu.reg_write(UC_X86_REG_RAX, 1)

    def update(self, *_):
        timer = self.reg(UC_X86_REG_RCX)
        phase = next(phase for phase, address in self.timers.items() if address == timer)
        self.events.append(("update", phase))

    def broadcast(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.frame
        assert self.reg(UC_X86_REG_RDX) == self.phase_arg
        phase, = self.get("i", self.phase_arg)
        elapsed_bits, = self.get("Q", self.frame + 0x70)
        assert self.get("Q", self.timers[phase] + 0x10) == (elapsed_bits,)
        self.events.append(("broadcast", phase, elapsed_bits))

    def window_queue(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.frame
        self.events.append(("window queue", *self.get("Q", self.frame + 0x70)))

    def run(self, start, end):
        self.cpu.reg_write(UC_X86_REG_RSP, self.frame_stack)
        self.cpu.emu_start(start, end, count=500)
        assert self.reg(UC_X86_REG_RIP) == end
        assert not self.readings

    def initialize(self, readings=()):
        self.events = []
        self.allocations = deque(self.phases if readings else ())
        self.readings = deque(chain.from_iterable((("QPF", frequency), ("QPC", counter))
                                                 for frequency, counter in readings))
        self.put("3Q", self.slots[4], 0, 0, 0)
        self.put("Q", self.record + 0x28, self.ready_reference if readings else 0)
        for phase in self.phases:
            self.cpu.mem_write(self.timers[phase], b"\xa5" * 0x38)
        self.cpu.reg_write(UC_X86_REG_RAX, self.record)
        self.run(0x2E6FA, 0x2E825 if readings else 0x2EC25)
        assert not self.allocations
        if not readings:
            assert self.events == [] and self.get("3Q", self.slots[4]) == (0, 0, 0)
            return
        wanted = [("prepare",)]
        for phase, rate, (frequency, counter) in zip(self.phases, (500, 100, 20), readings):
            wanted.extend((("allocate", phase), ("QPF", frequency), ("QPC", counter)))
            timer = self.timers[phase]
            assert self.get("Q", self.slots[phase]) == (timer,)
            assert self.get("Q3di", timer) == (
                self.phase_table, float(frequency), 0.0, float(counter) / frequency, rate)
            assert self.get("Qi", timer + 0x28) == (0, 0)
        assert self.events == wanted

    def sample(self, counters):
        self.events = []
        self.readings = deque(("QPC", counter) for counter in counters)
        self.put("Q", self.frame + 0x70, self.untouched_elapsed)
        self.run(0x2EA34, 0x2EAFB)
        phases = self.phases[::-1]
        wanted = list(chain.from_iterable((("update", phase), ("QPC", counter))
                                          for phase, counter in zip(phases, counters)))
        result = []
        last_elapsed = self.untouched_elapsed
        for phase in phases:
            timer = self.timers[phase]
            steps, = self.get("i", timer + 0x30)
            elapsed_bits, = self.get("Q", timer + 0x10)
            if steps > 0:
                wanted.append(("broadcast", phase, elapsed_bits))
                last_elapsed = elapsed_bits
            result.append((steps, elapsed_bits, steps > 0))
        wanted.append(("window queue", last_elapsed))
        assert self.events == wanted
        assert self.get("Q", self.frame + 0x70) == (last_elapsed,)
        return result


class Phase3DispatchMachine(PhaseDispatchMachine):
    timers = {**PhaseDispatchMachine.timers, 3: Machine.base + 0x6180}
    elapsed_slot = 0x49EB08

    def __init__(self, data):
        super().__init__(data)
        for page in (0x8000, 0xD3000, 0x30E000, 0x4A5000):
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, data[page:page + 0x1000])
        self.stub(0xD3440, lambda *_: self.cpu.reg_write(UC_X86_REG_RAX, 1))
        self.stub(0x8470, self.draw)

    def draw(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.frame
        self.events.append(("draw", *self.get("Q", self.frame + 0x70)))

    def initialize_elapsed(self, frequency, counter):
        self.initialize(((frequency, counter),) * 3)
        self.events = []
        self.allocations = deque((3,))
        self.readings = deque((("QPF", frequency), ("QPC", counter)))
        self.put("Q", self.elapsed_slot, 0)
        timer = self.timers[3]
        self.cpu.mem_write(timer, b"\xa5" * 0x20)
        self.run(0x2E825, 0x2E865)
        assert not self.allocations
        assert self.events == [("allocate", 3), ("QPF", frequency), ("QPC", counter)]
        assert self.get("Q", self.elapsed_slot) == (timer,)
        self.frequency = float(frequency)
        self.previous_seconds = float(counter) / self.frequency
        assert self.get("Q3d", timer) == (0x466208, self.frequency, 0.0, self.previous_seconds)

    def sample_elapsed(self, counter, subscribed, view, target_blocked):
        self.events = []
        self.readings = deque((("QPC", counter),))
        self.put("Q", self.frame + 0x70, self.untouched_elapsed)
        self.put("Q", self.frame + 0x10, self.record)
        self.put("B", 0x4A5068, target_blocked)
        self.cpu.reg_write(UC_X86_REG_RAX, view)
        self.cpu.reg_write(UC_X86_REG_RBX, subscribed)
        self.cpu.reg_write(UC_X86_REG_RBP, 0)
        self.cpu.reg_write(UC_X86_REG_RDI, 0)
        self.cpu.reg_write(UC_X86_REG_R14, 0)
        self.run(0x2EB68, 0x2EC1D)
        seconds = float(counter) / self.frequency
        elapsed_bits, = struct.unpack("<Q", struct.pack("<d", seconds - self.previous_seconds))
        self.previous_seconds = seconds
        wanted = [("draw", self.untouched_elapsed)] if subscribed and view and not target_blocked else []
        wanted.extend((("QPC", counter), ("broadcast", 3, elapsed_bits)))
        assert self.events == wanted
        assert self.get("Qd", self.timers[3] + 0x10) == (elapsed_bits, seconds)
        return elapsed_bits


class MainFrameClockMachine(Phase3DispatchMachine):
    construct = 0x2471FD48
    maintain = 0x2C981288
    release = 0x7740090D
    slots = {**PhaseDispatchMachine.slots, 3: Phase3DispatchMachine.elapsed_slot}
    context = Machine.base + 0x4200
    view = Machine.base + 0x4400
    view_host = Machine.base + 0x4600
    view_table = Machine.base + 0x4800
    globals = Machine.base + 0x5000

    def __init__(self, data):
        super().__init__(data)
        for page in (0x3000, 0x4000, 0x9000, 0x2B000, 0x30000, 0x3D000, 0xE8000, 0xEB000, 0x3B2000, 0x464000):
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, data[page:page + 0x1000])
        self.put("Q", 0x48D648, self.width_entry + 0x80)
        self.stub(self.width_entry + 0x80, self.gl_get_error)
        self.put("Q", 0x465200, self.globals)
        self.put("Q", 0x465210, 0x49E208)
        self.put("Q", 0x465688, self.globals + 8)
        self.put("Q", self.globals + 8, self.config)
        self.put("Q", 0x466220, self.globals + 16)
        self.put("Q", 0x465678, self.globals + 24)
        self.put("Q", 0x466230, self.globals + 32)
        self.put("B", 0x49EB60, 1)
        self.put("Q", self.context, self.view)
        self.put("Q", self.view, self.view_host)
        self.put("Q", self.view_host, self.view_table)
        self.put("Q", self.view_table + 0x158, self.width_entry + 0x90)
        self.stub(self.width_entry + 0x90, self.read_partial_tick)
        self.stub(0xE8D20, lambda *_: self.cpu.reg_write(UC_X86_REG_RAX, self.context))
        self.stub(0x4228C0, lambda *_: self.cpu.reg_write(UC_X86_REG_RAX, 0))
        self.stub(0x31600, self.read_hud_view)
        self.stub(0x3DA90, lambda *_: self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0))
        self.stub(0x58B0, self.has_subscription)
        for address in (0x3150, 0x4F20, 0x92E0, 0xE81E0, 0xEB0D0, 0x30E70, 0x3B2410, 0x464420):
            self.stub(address, lambda *_: None)
        self.cpu.hook_add(UC_HOOK_CODE, self.update, begin=0x31F00, end=0x31F00)
        for slot in self.slots.values():
            self.put("Q", slot, 0)

    def read_partial_tick(self, *_):
        self.events.append(("partial tick", self.partial_bits))
        self.cpu.reg_write(UC_X86_REG_XMM0, self.partial_bits)

    def read_hud_view(self, *_):
        self.events.append(("live HUD view", self.hud_view_available))
        self.cpu.reg_write(UC_X86_REG_RAX, int(self.hud_view_available))

    def window_queue(self, *_):
        super().window_queue()
        self.partial_bits = 0x3F400000  # A new host value after the frame has sampled the timer.

    def draw(self, *_):
        assert self.get("I", self.frame + 0x58) == (self.frame_partial_bits,)
        super().draw()

    def has_subscription(self, *_):
        phase, = self.get("i", self.reg(UC_X86_REG_RCX))
        self.cpu.reg_write(UC_X86_REG_RAX, int(phase == 16 and self.hud_subscribed))

    def gl_get_error(self, *_):
        error = self.gl_errors.popleft()
        self.events.append(("glGetError", error))
        self.cpu.reg_write(UC_X86_REG_RAX, error)

    def drop_block(self, *_):
        address = self.reg(UC_X86_REG_RCX)
        phase = next(phase for phase, timer in self.timers.items() if timer == address)
        assert self.get("Q", self.slots[phase]) == (address,)
        self.events.append(("free", phase))

    def live_timers(self):
        return tuple(phase for phase, slot in self.slots.items() if self.get("Q", slot) != (0,))

    def frame_callback(self, status, *, ready=False, setup=(), counters=(), gl_errors=(), target_blocked=False,
                       partial_bits=0x3E800000, hud_subscribed=True, hud_view_available=True):
        self.events = []
        self.hud_subscribed, self.hud_view_available = hud_subscribed, hud_view_available
        self.partial_bits = self.frame_partial_bits = partial_bits
        self.allocations = deque(self.slots if setup else ())
        self.readings = deque(chain.from_iterable((("QPF", frequency), ("QPC", counter))
                                                 for frequency, counter in setup))
        self.readings.extend(("QPC", counter) for counter in counters)
        self.gl_errors = deque(gl_errors)
        self.put("Q", 0x49EAD0, self.record if status is not None else 0)
        self.put("I", self.record + 0x20, status or 0)
        self.put("Q", self.record + 0x28, self.ready_reference if ready else 0)
        self.put("B", 0x4A5068, target_blocked)
        # The prologue pushes six registers before reserving 0x458 bytes.
        stack = self.frame_stack + 0x488
        self.put("Q", stack, self.exit)
        self.cpu.reg_write(UC_X86_REG_RSP, stack)
        self.cpu.emu_start(0x2E410, self.exit, count=1500)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert not (self.readings or self.allocations or self.gl_errors)
        return self.events


def check_main_frame_clock_lifecycle(data):
    machine = MainFrameClockMachine(data)
    construction = ((10_000_000, 20_000_000), (3_579_545, 12_528_407),
                    (1_000_000, 5_000_003), (10_003, 4_510_350))
    counters = (5_075_003, 12_582_100, 20_030_000, 4_511_037)
    phases = tuple(machine.slots)
    update_order = (6, 5, 4, 3)
    errors = (0x500, 0)

    def skip_frames():
        assert machine.frame_callback(None) == []
        assert machine.frame_callback(1, ready=True) == []
        assert machine.frame_callback(machine.construct) == []

    def check_maintenance_without_timers():
        assert machine.live_timers() == ()
        reads = []

        def unmapped_read(cpu, access, address, size, value, user_data):
            reads.append((cpu.reg_read(UC_X86_REG_RIP), address, size))
            return False

        hook = machine.cpu.hook_add(UC_HOOK_MEM_READ_UNMAPPED, unmapped_read)
        try:
            # Supply a maintenance record without the current session's construction.
            machine.frame_callback(machine.maintain, ready=True)
        except UcError as error:
            assert error.errno == UC_ERR_READ_UNMAPPED
        else:
            raise AssertionError("maintenance returned despite missing frame timers")
        finally:
            machine.cpu.hook_del(hook)
        assert reads == [(0x2EA3B, 0, 8)], reads  # The first timer dereference is the phase 6 vtable.
        assert machine.events == [("partial tick", 0x3E800000)]

    def construct(readings):
        expected = [("prepare",)]
        for phase, (frequency, counter) in zip(phases, readings):
            expected.extend((("allocate", phase), ("QPF", frequency), ("QPC", counter)))
        expected.extend(("glGetError", error) for error in errors)
        assert machine.frame_callback(machine.construct, ready=True, setup=readings, gl_errors=errors) == expected
        for phase, (frequency, counter) in zip(phases, readings):
            timer = machine.timers[phase]
            assert machine.get("Q", machine.slots[phase]) == (timer,)
            assert machine.get("3d", timer + 8) == (float(frequency), 0.0, float(counter) / frequency)
            if phase != 3:
                assert machine.get("Qi", timer + 0x28) == (0, 0)

    def elapsed_bits(frequency, previous, current):
        seconds = float(current) / frequency - float(previous) / frequency
        return struct.unpack("<Q", struct.pack("<d", seconds))[0]

    skip_frames()
    check_maintenance_without_timers()
    construct(construction)
    skip_frames()
    assert machine.live_timers() == phases
    initial_counts = dict(zip(phases, construction))
    elapsed = {phase: elapsed_bits(*initial_counts[phase], counter)
               for phase, counter in zip(update_order, counters)}
    updates = list(chain.from_iterable((("update", phase), ("QPC", counter))
                                      for phase, counter in zip(update_order, counters)))
    timed = [("broadcast", phase, elapsed[phase]) for phase in update_order[:3]]
    expected = [("partial tick", 0x3E800000), *updates[:6], *timed, ("window queue", elapsed[4]),
                ("live HUD view", True), ("draw", elapsed[4]), *updates[6:], ("broadcast", 3, elapsed[3])]
    assert machine.frame_callback(machine.maintain, ready=True, counters=counters) == expected

    rollback = (*counters[:3], counters[3] - 9)
    events = machine.frame_callback(machine.maintain, ready=True, counters=rollback, target_blocked=True,
                                    partial_bits=0x80000000)
    assert [event for event in events if event[0] == "partial tick"] == [("partial tick", 0x80000000)]
    assert ("broadcast", 3, elapsed_bits(construction[-1][0], counters[3], rollback[3])) in events
    assert all(event[0] != "draw" for event in events)

    for subscribed, available in ((False, True), (True, False), (False, False)):
        events = machine.frame_callback(machine.maintain, ready=True, counters=rollback,
                                        hud_subscribed=subscribed, hud_view_available=available)
        queue = next(i for i, event in enumerate(events) if event[0] == "window queue")
        assert events[queue + 1:] == [("live HUD view", available), ("update", 3),
                                      ("QPC", rollback[3]), ("broadcast", 3, 0)], events

    drained = [("glGetError", error) for error in errors]
    assert machine.frame_callback(machine.release, gl_errors=errors) == [("free", phase) for phase in phases] + drained
    assert machine.live_timers() == ()
    assert machine.get("Q", 0x49EAD8) == (0,)
    assert machine.get("Q", 0x49EAD0) == (machine.record,)
    assert machine.frame_callback(machine.release, gl_errors=errors) == drained
    check_maintenance_without_timers()

    reconstructed = tuple((frequency, counter + 5 * frequency) for frequency, counter in construction)
    construct(reconstructed)
    initial = dict(zip(phases, (counter for _, counter in reconstructed)))
    counter_reads = tuple(initial[phase] for phase in update_order)
    events = machine.frame_callback(machine.maintain, ready=True, counters=counter_reads)
    assert [event for event in events if event[0] == "partial tick"] == [("partial tick", 0x3E800000)]
    assert [event for event in events if event[0] == "broadcast"] == [("broadcast", 3, 0)]
    assert ("window queue", 0) in events and ("draw", 0) in events


def check_phase3_elapsed(trace, data):
    machine = Phase3DispatchMachine(data)
    frequency, initial_counter = 3_579_545, 12_528_407
    machine.initialize_elapsed(frequency, initial_counter)
    frames = (
        (12_573_930, 1, 1, 0),  # Draw before sampling. The first interval starts at initialization.
        (12_573_930, 0, 1, 0),  # Absent HUD subscription, repeated counter.
        (12_566_040, 1, 0, 0),  # View rejected, negative delta.
        (12_600_111, 1, 1, 1),  # Render-target size blocked.
        (18_876_543, 1, 1, 0),  # Draw resumes with an unbounded delta greater than one second.
    )
    commands = [f"stage3-reset {frequency} {initial_counter}"]
    expected = []
    for counter, *gate in frames:
        commands.append(f"stage3-sample {counter}")
        expected.append(machine.sample_elapsed(counter, *gate))
    output = subprocess.run([trace.resolve()], check=True, capture_output=True, text=True,
                            input="\n".join(commands) + "\n")
    observations = list(map(int, output.stdout.splitlines()))
    assert observations == expected, (observations, expected)
    return len(observations)


def check_phase_timers(trace, data):
    machine = PhaseDispatchMachine(data)
    machine.initialize()
    commands, expected = [], []

    def initialize(readings):
        machine.initialize(readings)
        commands.append("stage-timers-reset " + " ".join(map(str, chain.from_iterable(readings))))

    def sample(counters):
        commands.append("stage-timers-sample " + " ".join(map(str, counters)))
        result = machine.sample(counters)
        expected.append(tuple(chain.from_iterable(result)))
        return tuple(steps for steps, _, _ in result)

    for due in product((False, True), repeat=3):
        initialize(((10_000_000, 0),) * 3)
        half_periods = (250_000, 50_000, 10_000)
        assert sample(tuple(half * (3 if flag else 1) for half, flag in zip(half_periods, due))) == due

    initialize(((10_000_000, 20_000_000),) * 3)
    # Each exact nominal period is slightly short after subtraction at this origin.
    assert sample((20_500_000, 20_100_000, 20_020_000)) == (0, 0, 0)
    assert sample((20_500_001, 20_100_003, 20_020_005)) == (1, 1, 1)
    assert sample((20_400_000, 20_120_000, 20_080_000)) == (0, 0, 3)
    # Long frames cap the number of steps. A duplicate sample checks there is no integer debt.
    assert sample((28_000_001, 22_033_337, 20_740_009)) == (10, 10, 10)
    assert sample((28_000_001, 22_033_337, 20_740_009)) == (0, 0, 0)
    assert all(steps < 0 for steps in sample((20_000_000, 20_000_000, 20_000_000)))
    assert sample((20_499_999, 20_099_999, 20_019_999)) == (0, 0, 0)
    assert sample((20_500_001, 20_100_001, 20_020_001)) == (1, 1, 1)

    # Synthetic per-timer frequencies make a shared frequency or swapped initializer visible.
    initialize(((10_000_000, 20_000_000), (3_579_545, 12_528_407), (1_000_000, 5_000_003)))
    assert sample((5_075_003, 12_582_100, 20_030_000)) == (1, 1, 1)

    initialize(((1, 0),) * 3)
    assert sample((107_374_183, -21_474_837, 4_294_968)) == (-2**31,) * 3

    output = subprocess.run([trace.resolve()], check=True, capture_output=True, text=True,
                            input="\n".join(commands) + "\n")
    observations = [tuple(map(int, line.split())) for line in output.stdout.splitlines()]
    assert len(observations) == len(expected)
    for wanted, observed in zip(expected, observations):
        assert observed == wanted, (wanted, observed)
    return len(observations)


def check_lifetime(trace, data):
    start = 1_000_000_000
    frames = [
        (1020, 1, 1, 1), (1040, 0, 1, 1), (1080, 1, 0, 0), (1100, 1, 1, 0),
        (1300, 1, 1, 0), (1770, 1, 1, 1), (1771, 1, 1, 1), (1772, 0, 1, 0),
        (2000, 0, 1, 1), (2300, 1, 0, 0), (2521, 1, 1, 1), (2522, 1, 1, 1),
        (2530, 1, 1, 0), (2531, 1, 0, 1), (2532, 1, 1, 1), (3000, 0, 1, 1),
    ]
    arguments = [(millis * 1_000_000, millis, enabled, phase4, show) for millis, enabled, phase4, show in frames]
    machine = LifetimeMachine(data)
    machine.initialize(start)
    commands = [f"reset {start}"] + ["frame " + " ".join(map(str, case)) for case in arguments]
    output = subprocess.run([trace.resolve()], check=True, capture_output=True, text=True,
                            input="\n".join(commands) + "\n")
    lines = output.stdout.splitlines()
    assert len(lines) == len(arguments)
    for case, line in zip(arguments, lines):
        sample, _, label = line.partition(" ")
        expected = machine.render_frame(*case)
        assert (int(sample), label) == expected, (case, expected, line)
    return len(lines)


def inputs():
    rng = random.Random(14)
    for start in (0, 4000, 0x7FFFFFFFFFFFFFFF, 0xFFFFFFFFFFFFFFF0):
        yield ("reset", start)
        now = start
        for _ in range(180):
            now = (now + rng.choice([0, -10000, rng.randrange(50_000_000)])) & 0xFFFFFFFFFFFFFFFF
            yield ("sample", now)
    yield ("reset", 0)
    for frame in range(1, 2101):
        yield ("sample", frame * 16_700_000)
    for width in (19.75, 20, 20.25, float("nan"), float("inf"), -0.0):
        for rounded in (0, 1):
            yield ("row", bits(11.25), bits(width), bits(7.75), rounded)
    for _ in range(170):
        yield ("row", *(bits(rng.uniform(-75, 150)) for _ in range(3)), rng.randrange(2))
    for flags in product((0, 1), repeat=4):
        yield ("header", *flags, *(bits(value) for value in (4.5, 17.125, 0, 8.75, 8.5)))
        for _ in range(7):
            metrics = [rng.uniform(1, 40) for _ in range(3)] + [rng.uniform(6, 13) for _ in range(2)]
            yield ("header", *flags, *(bits(value) for value in metrics))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    cases = list(inputs())
    output = subprocess.run([args.trace.resolve()], check=True, capture_output=True, text=True,
                            input="\n".join(" ".join(map(str, case)) for case in cases) + "\n")
    observations = [tuple(map(int, line.split())) for line in output.stdout.splitlines()]
    assert len(observations) == sum(case[0] != "reset" for case in cases)
    for path in args.images:
        data = path.read_bytes()
        machine = Machine(data)
        header = HeaderMachine(data)
        actual = iter(observations)
        for command, *parameters in cases:
            expected = getattr(header if command == "header" else machine, command)(*parameters)
            if expected is not None:
                observed = next(actual)
                assert tuple(map(non_payload, expected)) == tuple(map(non_payload, observed)), (
                    command, parameters, expected, observed)
        lifetime_frames = check_lifetime(args.trace, data)
        phase4_frames = check_phase4_clock(args.trace, data)
        dispatch_frames = check_phase_timers(args.trace, data)
        elapsed_frames = check_phase3_elapsed(args.trace, data)
        check_main_frame_clock_lifecycle(data)
        print(f"{path}: {len(observations)} matching FPS samples, FPS rows and header layouts; "
              f"{lifetime_frames} life cycle frames; {phase4_frames} HUD timed frames; "
              f"{dispatch_frames} phase 6/5/4 dispatch frames; {elapsed_frames} phase 3 dispatch frames; "
              "main-frame clock lifecycle")


if __name__ == "__main__":
    main()
