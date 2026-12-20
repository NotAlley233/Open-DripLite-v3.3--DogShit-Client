"""Replay render target sizes and drawing state in the original memory images."""

import argparse
from collections import Counter
from itertools import product
from math import pi
from pathlib import Path
import re
import struct
import sys

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, Uc
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R12, UC_X86_REG_R14, UC_X86_REG_R15,
    UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDI,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
    UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3, UC_X86_REG_XMM6, UC_X86_REG_XMM7,
    UC_X86_REG_XMM8,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_blur_sample import CapabilityProbe, Sample as BlurSample
from tests.visual.hud_frame_differential import test_main_hud_scissor, test_present_blend
from tests.visual.hud_font_metrics_differential import Sample as HudFontSample, bits, f32
from tests.visual.item_esp_boxes_sample import BoxSample, cases as box_cases
from tests.visual.item_esp_lifecycle_sample import DepthClearSample, Image
from tests.visual.notifications_differential import Sample as HudSample
from module_index import collect, load_base


class Sample:
    base = 0x600000
    context = base
    window_ref = base + 0x20
    window = base + 0x40
    host = base + 0x200
    host_window = base + 0x208
    wrapper = base + 0x210
    wrapped_window = base + 0x218
    host_vtable = base + 0x220
    wrapper_vtable = base + 0x280
    width_entry = base + 0x300
    height_entry = base + 0x310
    unwrap_entry = base + 0x320
    config_ref = base + 0x400
    config = base + 0x600
    hud = base + 0xE00
    stage = base + 0xF00
    return_address = base + 0x1000
    notice_module = base + 0x1100
    font_ref = base + 0x1200
    font_vtable = base + 0x1210
    font_height_entry = base + 0x1320
    stack = base + 0x2008
    font = 0x700000

    def __init__(self, data, wrapped):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.map_pages(data, 0x4000, 0x6000, 0x7000, 0x8000, 0x3E000, 0x8A000, 0x8B000, 0x8C000,
                       0x465000, 0x46A000, 0x46B000)
        self.cpu.mem_map(self.base, 0x3000)
        self.cpu.mem_map(self.font, 0x13000)
        self.wrapped = wrapped
        self.put("Q", self.context + 8, self.window_ref)
        self.put("Q", self.window_ref, self.window)
        self.put("3Q", self.window, self.host, self.host_window, self.wrapper)
        self.put("B", self.window + 0x20, wrapped)
        self.put("Q", self.host, self.host_vtable)
        self.put("Q", self.wrapper, self.wrapper_vtable)
        self.put("2Q", self.host_vtable + 0x50, self.height_entry, self.width_entry)
        self.put("Q", self.wrapper_vtable + 0x20, self.unwrap_entry)
        self.put("Q", 0x465688, self.config_ref)
        self.put("Q", self.config_ref, self.config)
        self.put("f", self.config + 0x640, 1.0)
        self.put("I", self.stage, 4)
        self.put("Q", 0x4651F0, self.font_ref)
        self.put("Q", self.font_ref, self.font)
        self.put("Q", self.font, self.font_vtable)
        self.put("Q", self.font_vtable + 0x20, self.font_height_entry)
        for address, callback, argument in (
            (self.width_entry, self.query, "width"),
            (self.height_entry, self.query, "height"),
            (self.unwrap_entry, self.unwrap, None),
            (0x8A590, self.trace_layout, "list"),
            (0x3E680, self.trace_layout, "notice"),
            (self.font_height_entry, self.trace_layout, "font"),
        ):
            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, user_data=argument, begin=address, end=address)
        for address in (0x7EC4, 0x842C):
            self.cpu.hook_add(UC_HOOK_CODE, lambda cpu, *_: cpu.emu_stop(), begin=address, end=address)

    def map_pages(self, data, *pages):
        for page in pages:
            self.cpu.mem_map(page, 0x1000)
            self.cpu.mem_write(page, data[page:page + 0x1000])

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def query(self, cpu, _address, _size, axis):
        assert cpu.reg_read(UC_X86_REG_RCX) == self.host
        assert cpu.reg_read(UC_X86_REG_RDX) == (self.wrapped_window if self.wrapped else self.host_window)
        self.calls.append(axis)
        cpu.reg_write(UC_X86_REG_RAX, self.host_sizes[axis] & 0xFFFFFFFF)

    def unwrap(self, cpu, *_):
        assert cpu.reg_read(UC_X86_REG_RCX) == self.wrapper
        self.calls.append("unwrap")
        cpu.reg_write(UC_X86_REG_RAX, self.wrapped_window)

    def trace_layout(self, cpu, _address, _size, entry):
        self.calls.append(entry)
        if entry == "notice":
            cpu.reg_write(UC_X86_REG_RAX, self.notice_module)

    def execute(self, start, end, count=256):
        self.cpu.reg_write(UC_X86_REG_RSP, self.stack)
        self.cpu.emu_start(start, end, count=count)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == end

    def reset(self):
        self.cpu.reg_write(UC_X86_REG_RCX, self.window)
        # Stop after the stage 2 reset writes the physical and scaled size sentinels.
        self.execute(0x4A30, 0x4BF8)
        assert self.get("2i", self.window + 0xD4) == (-1, -1)
        assert self.get("2Q", self.window + 0xE0) == (0x7FEFFFFFFFFFFFFF,) * 2
        assert self.get("2Q", self.window + 0xF0) == (0x7FEFFFFFFFFFFFFF,) * 2

    def prepare_queries(self, width, height):
        self.calls = []
        self.host_sizes = {"width": width, "height": height}

    def check_queries(self, calls):
        expected = []
        for entry in calls:
            if self.wrapped and entry in ("width", "height"):
                expected.append("unwrap")
            expected.append(entry)
        assert self.calls == expected, (self.host_sizes, self.calls, expected)

    def stage16(self, host_sizes, physical, *axes):
        scaled_before = self.get("2Q", self.window + 0xF0)
        self.prepare_queries(*host_sizes)
        self.cpu.reg_write(UC_X86_REG_RSI, self.context)
        self.execute(0x8559, 0x85FA)
        self.check_queries(axes)
        assert self.get("2i", self.window + 0xD4) == physical[::-1], (host_sizes, physical)
        assert self.get("2Q", self.window + 0xF0) == scaled_before
        packed = self.cpu.reg_read(UC_X86_REG_XMM7).to_bytes(16, "little")
        assert struct.unpack_from("<2f", packed) == physical, (host_sizes, physical)

    def world_stage(self, stage, host_sizes, physical, *axes):
        reads, reads_end, gate, admitted, rejected = {
            14: (0x6DEF, 0x6F64, 0x7023, 0x7036, 0x7EC4),
            15: (0x8021, 0x8125, 0x82C0, 0x82D2, 0x842C),
        }[stage]
        self.prepare_queries(*host_sizes)
        self.put("2d", self.window + 0xE0, 240.0, 320.0)  # Seed the separate world logical dimensions.
        self.cpu.reg_write(UC_X86_REG_RSI, self.context)
        self.execute(reads, reads_end)
        self.check_queries(axes)
        assert self.get("2i", self.window + 0xD4) == physical[::-1], (stage, host_sizes, physical)
        self.cpu.emu_start(gate, admitted, count=8)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == (admitted if min(physical) >= 5 else rejected), (stage, physical)

    def stage4(self, host_sizes, scaled, *axes):
        physical_before = self.get("2i", self.window + 0xD4)
        self.prepare_queries(*host_sizes)
        self.cpu.reg_write(UC_X86_REG_R14, self.window)
        self.cpu.reg_write(UC_X86_REG_RDX, self.context)
        self.execute(0x8AC95, 0x8ADB1)
        self.check_queries(axes)
        assert self.get("2d", self.window + 0xF0) == scaled[::-1], (host_sizes, scaled)
        assert self.get("2i", self.window + 0xD4) == physical_before
        width, = self.get("f", self.stack + 0x44)
        height, = struct.unpack_from("<f", self.cpu.reg_read(UC_X86_REG_XMM6).to_bytes(16, "little"))
        assert (width, height) == scaled, (host_sizes, scaled)

    def stage4_rebuild(self, host_sizes, scaled, *calls, show_list=False, show_notices=False):
        physical_before = self.get("2i", self.window + 0xD4)
        self.prepare_queries(*host_sizes)
        self.put("2B", self.config + 0x630, show_list, show_notices)
        self.put("Q", self.stack, self.return_address)
        self.cpu.reg_write(UC_X86_REG_RCX, self.hud)
        self.cpu.reg_write(UC_X86_REG_RDX, self.context)
        self.cpu.reg_write(UC_X86_REG_R8, self.stage)
        # The original callback runs through the queue-empty branch of the notice producer.
        self.execute(0x8C150, self.return_address)
        self.check_queries(calls)
        assert self.get("2d", self.window + 0xF0) == scaled[::-1], (host_sizes, scaled)
        assert self.get("2i", self.window + 0xD4) == physical_before

    def stage16_list_width(self, pixels, scale, list_height, expected_width, *axes, show_list=True, rounded=True):
        self.prepare_queries(pixels, 0)
        self.put("B", self.config + 0x630, show_list)
        self.put("B", self.config + 0x63B, rounded)
        self.put("f", self.config + 0x640, scale)
        self.put("f", self.hud + 0xF8, list_height)
        self.put("3Q", self.stack + 0x78, self.config, self.hud, self.context)
        enters_list_tail = show_list and rounded and list_height > 0.0
        self.execute(0x8A07A, 0x8A1F2 if enters_list_tail else 0x8A1F7)
        self.check_queries(axes)
        assert self.get("d", self.window + 0xF8) == (expected_width,)
        if enters_list_tail:
            anchor = f32(f32(f32(expected_width) - 2) + 2)
            assert self.cpu.reg_read(UC_X86_REG_XMM2) & 0xffffffff == bits(anchor)
            assert self.cpu.reg_read(UC_X86_REG_XMM3) & 0xffffffff == bits(list_height)


class RenderTargetsSample(Sample):
    stack = Sample.stack - 8  # The stage 16 slice starts after the function prologue.
    heap = Sample.base + 0x3000
    texture_entry = Sample.base + 0x1330
    alpha_disable_entry = Sample.base + 0x1340
    alpha_enable_entry = Sample.base + 0x1350
    alpha_restore_entry = Sample.base + 0x1360
    framebuffer_status_entry = Sample.base + 0x1370
    graphics_state = Sample.base + 0x4000
    target_slots = tuple(range(0, 0x140, 0x10))
    checked_slots = (0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0xA0, 0xE0, 0xF0, 0x110, 0x120, 0x130)

    def __init__(self, data):
        super().__init__(data, wrapped=False)
        self.map_pages(data, 0xA000, 0x6A000, 0x7F000, 0x87000, 0x9B000, 0xAD000, 0xAE000, 0xB9000,
                       0xD0000, 0xD1000, 0xD2000, 0xD3000, 0xD7000, 0xD8000, 0xDE000, 0xDF000, 0xE0000,
                       0x30D000, 0x30E000, 0x30F000, 0x422000, 0x464000, 0x46E000, 0x46F000,
                       0x472000, 0x48D000, 0x49C000, 0x49E000, 0x4A4000, 0x4A5000)
        self.cpu.mem_map(self.heap, 0x1000)
        self.cpu.mem_map(self.graphics_state, 0x2000)
        self.put("Q", self.graphics_state, self.graphics_state + 0x1000)
        self.heap_end = self.heap
        self.next_object = 1
        self.bound_framebuffer = 0
        self.framebuffers = []
        self.put("B", 0x4A5068, 0)
        self.put("Q", 0x4A5078, 0)
        self.put("Q", 0x48D6D8, self.texture_entry)
        self.put("QB", 0x4A4E58, self.framebuffer_status_entry, 1)
        for address in (0xDE450, 0x422940, 0xD7EB0, 0xD7ED0, 0xD7EE0, 0xD7F00, 0xD8060, 0xD8120,
                        0xD8190, 0xD81B0, 0xD8220, 0xD8260):
            self.cpu.mem_write(address, b"\xc3")
        for address, callback in (
            (0x422600, self.allocate), (0x4643E0, self.zero_memory), (self.texture_entry, self.record_texture),
            (0xD8040, self.generate_object), (0xD7EC0, self.generate_object), (0xD8170, self.generate_object),
            (0xD8080, self.record_framebuffer), (0xD8200, self.record_auxiliary_storage),
            (0xD8150, self.record_auxiliary_attachment), (0xD8280, self.record_depth_value),
            (0xD8290, self.record_clear), (self.framebuffer_status_entry, self.framebuffer_complete),
        ):
            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)
        # Skip the cache log and drawing after cache lookup.
        for address, destination in ((0x30EAA7, 0x30EC7E), (0x87F9, 0x8FB4)):
            self.cpu.hook_add(UC_HOOK_CODE, self.jump, user_data=destination, begin=address, end=address)

    def allocate(self, cpu, *_):
        size = cpu.reg_read(UC_X86_REG_RCX)
        cpu.reg_write(UC_X86_REG_RAX, self.heap_end)
        self.heap_end += (size + 15) & ~15
        assert self.heap_end <= self.heap + 0x1000

    def zero_memory(self, cpu, *_):
        address = cpu.reg_read(UC_X86_REG_RCX)
        assert cpu.reg_read(UC_X86_REG_RDX) == 0
        cpu.mem_write(address, bytes(cpu.reg_read(UC_X86_REG_R8)))
        cpu.reg_write(UC_X86_REG_RAX, address)

    @staticmethod
    def jump(cpu, _address, _size, destination):
        cpu.reg_write(UC_X86_REG_RIP, destination)

    def record_texture(self, cpu, *_):
        registers = (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        args = tuple(cpu.reg_read(register) for register in registers)
        stack_args = self.get("I4xI4xI4xI4xQ", cpu.reg_read(UC_X86_REG_RSP) + 0x28)
        self.textures.append((cpu.reg_read(UC_X86_REG_RDI), args + stack_args))

    def record_framebuffer(self, cpu, *_):
        self.framebuffers.append((cpu.reg_read(UC_X86_REG_RDX), cpu.reg_read(UC_X86_REG_R8)))
        self.bound_framebuffer = cpu.reg_read(UC_X86_REG_R8)

    def generate_object(self, cpu, *_):
        assert cpu.reg_read(UC_X86_REG_RDX) == 1
        self.put("I", cpu.reg_read(UC_X86_REG_R8), self.next_object)
        self.next_object += 1

    def framebuffer_complete(self, cpu, *_):
        assert cpu.reg_read(UC_X86_REG_RCX) == 0x8D40
        assert self.bound_framebuffer
        self.checked_framebuffers.append(self.bound_framebuffer)
        cpu.reg_write(UC_X86_REG_RAX, 0x8CD5)

    def record_auxiliary_storage(self, cpu, *_):
        self.auxiliary_storage[self.bound_framebuffer] = tuple(
            cpu.reg_read(register) for register in (UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        )

    def record_auxiliary_attachment(self, cpu, *_):
        self.auxiliary_attachments[self.bound_framebuffer] = (
            cpu.reg_read(UC_X86_REG_RDX), cpu.reg_read(UC_X86_REG_R8)
        )

    def record_depth_value(self, cpu, *_):
        self.depth_values[self.bound_framebuffer] = cpu.reg_read(UC_X86_REG_XMM1) & 0xFFFFFFFFFFFFFFFF

    def record_clear(self, cpu, *_):
        self.clears.append((self.bound_framebuffer, cpu.reg_read(UC_X86_REG_RDX)))

    def verify_framebuffer_bindings(self):
        # The allocation replay previously entered these blocks with a later stop address.
        self.cpu.ctl_flush_tb()
        for start, end, context, framebuffer in ((0xD12BC, 0xD12DA, UC_X86_REG_RDX, UC_X86_REG_RDI),
                                                   (0xD3278, 0xD3296, UC_X86_REG_RDI, UC_X86_REG_RBX)):
            for name in (0, 1, 47, -1):
                self.framebuffers = []
                self.cpu.reg_write(context, self.context)
                self.cpu.reg_write(framebuffer, name & 0xffffffff)
                self.execute(start, end)
                assert self.get("i", self.context + 0x118) == (name,)
                assert self.framebuffers == ([(0x8D40, name)] if name >= 0 else []), (start, name)

    def verify_alpha_test_lifetime(self):
        for call, target in ((0x6FE1, 0xDE450), (0x7EBF, 0xDF5A0),
                             (0x8734, 0xDE450), (0x8FAF, 0xDF5A0)):
            opcode, offset = self.get("Bi", call)
            assert opcode == 0xE8 and call + 5 + offset == target
        version, bridge, receiver, vtable = (self.base + offset for offset in (0x1800, 0x1810, 0x1820, 0x1850))
        self.put("Q", 0x465210, version)
        self.put("Q", 0x48D600, self.alpha_disable_entry)
        self.put("Q", 0x48D620, self.alpha_enable_entry)
        self.put("Q", bridge, bridge + 8)
        self.put("Q", bridge + 8, receiver)
        self.put("Q", receiver, vtable)
        self.put("Q", vtable + 0x18, self.alpha_restore_entry)
        for address, operation in ((self.alpha_disable_entry, "disable"), (self.alpha_enable_entry, "enable"),
                                   (self.alpha_restore_entry, "restore")):
            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, self.record_alpha_test, user_data=operation, begin=address, end=address)

        for protocol in (15, 36, 37, 54):
            for original in (0, 1):
                self.alpha_calls = []
                self.put("i", version, protocol)
                self.put("i", self.context + 0x140, original)
                self.put("i", self.context + 0x16c, -1)
                self.put("I", self.context + 0x1a4, 0x204)
                self.put("f", self.context + 0x1ac, 0.25)
                self.cpu.reg_write(UC_X86_REG_R15, version)
                self.cpu.reg_write(UC_X86_REG_RSI, self.context)
                self.execute(0xDF172, 0xDF1AE)
                old = protocol <= 36
                assert self.alpha_calls == ([("disable", 0xbc0)] if old and original else []), (protocol, original)
                assert self.get("i", self.context + 0x16c) == ((0 if old else -1),)

                self.alpha_calls.clear()
                self.cpu.reg_write(UC_X86_REG_RCX, self.context)
                self.execute(0xDF5A0, 0xDF661)
                assert self.alpha_calls == ([("enable", 0xbc0)] if old else []), (protocol, original)

                self.alpha_calls.clear()
                self.cpu.reg_write(UC_X86_REG_RAX, protocol)
                self.cpu.reg_write(UC_X86_REG_RSI, self.context + 0x130)
                self.cpu.reg_write(UC_X86_REG_RDI, bridge)
                self.execute(0xDF9DD, 0xDFA03 if old else 0xDFA37)
                assert self.alpha_calls == ([("restore", 1, 0x204, 0x3e800000)] if old else []), (protocol, original)

    def record_alpha_test(self, cpu, _address, _size, operation):
        if operation == "restore":
            enabled, function = (cpu.reg_read(register) for register in (UC_X86_REG_RDX, UC_X86_REG_R8))
            reference = cpu.reg_read(UC_X86_REG_XMM3) & 0xffffffff
            self.alpha_calls.append((operation, enabled, function, reference))
        else:
            self.alpha_calls.append((operation, cpu.reg_read(UC_X86_REG_RCX)))

    def verify_blur_work_textures(self):
        resources, dimensions = self.base + 0x1c00, self.base + 0x1d00
        self.put("Q", 0x4a4e80, resources)
        self.put("2i", 0x4a4e90, 0, 0)
        texture_names = (53, 97)
        generated = iter(texture_names)
        calls = []

        def generate(cpu, *_):
            assert cpu.reg_read(UC_X86_REG_RDX) == 1
            name = next(generated)
            self.put("I", cpu.reg_read(UC_X86_REG_R8), name)
            calls.append(("generate", name))

        def bind(cpu, *_):
            assert cpu.reg_read(UC_X86_REG_RDX) == 0xde1
            calls.append(("bind", cpu.reg_read(UC_X86_REG_R8)))

        def upload(cpu, *_):
            registers = (UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
            assert tuple(cpu.reg_read(register) for register in registers) == (0xde1, 0, 0x881a)
            stack = cpu.reg_read(UC_X86_REG_RSP)
            width, height, border, format_, type_, pixels = self.get("I4xI4xI4xI4xI4xQ", stack + 0x28)
            assert (border, format_, type_, pixels) == (0, 0x1908, 0x1406, 0)
            calls.append(("upload", width, height))

        def configure(cpu, *_):
            registers = (UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
            assert tuple(cpu.reg_read(register) for register in registers) == (0x2601, 0x2601, 0x812f)
            assert self.get("I", cpu.reg_read(UC_X86_REG_RSP) + 0x28) == (0x812f,)
            calls.append(("configure",))

        for address, callback in ((0xd7ec0, generate), (0xd7ed0, bind), (0xd7f70, upload), (0xd7f00, configure)):
            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

        def run(width, height):
            calls.clear()
            self.put("2i", dimensions, width, height)
            self.put("Q", self.stack, self.return_address)
            self.cpu.reg_write(UC_X86_REG_RCX, dimensions)
            self.execute(0xe0510, self.return_address)
            assert self.get("2i", 0x4a4e90) == (width, height)
            assert self.get("2I", resources + 0x98) == texture_names
            return calls

        assert run(40, 32) == [("generate", 53), ("bind", 53), ("upload", 30, 24), ("configure",),
                              ("generate", 97), ("bind", 97), ("upload", 30, 24), ("configure",)]
        assert run(40, 32) == []
        # A change in input size still uploads when both reduced dimensions round to the same integers.
        for width, height, reduced_height in ((41, 32, 24), (41, 34, 25), (40, 32, 24)):
            assert run(width, height) == [("bind", 53), ("upload", 30, reduced_height),
                                          ("bind", 97), ("upload", 30, reduced_height)]

    def stage16_targets(self, width, height, rebuild):
        cache_before, = self.get("Q", 0x4A5078)
        self.reset()
        self.prepare_queries(width, height)
        self.textures = []
        self.auxiliary_storage, self.auxiliary_attachments, self.depth_values = {}, {}, {}
        self.clears = []
        self.checked_framebuffers = []
        self.framebuffers = []
        draw_context = self.stack + 0x1A8
        self.put("2Q", draw_context + 0xA0, self.graphics_state, self.graphics_state + 8)
        self.put("Q", draw_context + 0x240, self.graphics_state)
        self.cpu.reg_write(UC_X86_REG_RSI, self.context)
        self.execute(0x8559, 0x8FB4, count=10000)
        self.check_queries(("width", "height"))
        assert self.get("4f", self.stack + 0x3F0) == (width / 2, height / 2, width, height)
        cache, = self.get("Q", 0x4A5078)
        assert self.get("B", 0x4A5068) == (0,)
        if not rebuild:
            assert not self.textures and not self.clears and not self.framebuffers and cache == cache_before
            return

        assert self.get("2if", cache + 0x140) == (width, height, 1.0)
        assert len(self.textures) == len(self.target_slots)
        textures = dict(self.textures)
        clears = dict(self.clears)
        assert len(self.clears) == len(clears) == len(self.target_slots)
        assert self.checked_framebuffers == list(clears)
        assert all(target == 0x8D40 for target, _ in self.framebuffers)
        assert self.bound_framebuffer == 0
        for slot in self.target_slots:
            target, = self.get("Q", cache + slot)
            assert self.get("4if", target + 0x18) == (width, height, width, height, 1.0)
            kind, level, internal, pixel_width, pixel_height, border, colors, element, pixels = textures.pop(target)
            assert (kind, level, pixel_width, pixel_height, border, colors, pixels) == (
                0xDE1, 0, width, height, 0, 0x1908, 0
            )
            if slot in self.checked_slots:
                assert (internal, element) == ((0x881A, 0x1406) if slot in (0x60, 0x70, 0xA0) else (0x8058, 0x1401))
                framebuffer, auxiliary = self.get("I12xI", target + 0x2C)
                if slot <= 0x70 or slot == 0x110:
                    assert self.auxiliary_storage[framebuffer] == (0x81A6, width, height)
                    assert self.auxiliary_attachments[framebuffer] == (0x8D00, auxiliary)
                    assert self.depth_values[framebuffer] == 0x3FF0000000000000
                    assert clears[framebuffer] == 0x4100
                elif slot >= 0x120:
                    assert self.auxiliary_storage[framebuffer] == (0x8D48, width, height)
                    assert self.auxiliary_attachments[framebuffer] == (0x8D20, auxiliary)
                    assert clears[framebuffer] == 0x4400
                else:
                    assert not auxiliary and framebuffer not in self.auxiliary_storage
                    assert clears[framebuffer] == 0x4000
        assert not textures

    def verify_shared_target_rebuild(self):
        slots = (0x60, 0x70, 0x110)
        retired = []
        delete_calls = ((0xd8060, 0xd0c7f), (0xd7ee0, 0xd0c49), (0xd8190, 0xd0c0b))

        def retire(cpu, _address, _size, call):
            count, pointer = (cpu.reg_read(reg) for reg in (UC_X86_REG_RDX, UC_X86_REG_R8))
            assert self.get("Q", cpu.reg_read(UC_X86_REG_RSP)) == (call + 5,)
            assert count == 1
            retired.append((call, self.get("I", pointer)[0]))

        for wrapper, call in delete_calls:
            self.cpu.hook_add(UC_HOOK_CODE, retire, user_data=call, begin=wrapper, end=wrapper)

        previous, allocated = (), set()
        for width, rebuild in ((96, True), (96, False), (97, True), (97, False), (96, True), (96, False)):
            retired.clear()
            self.stage16_targets(width, 64, rebuild)
            cache, = self.get("Q", 0x4a5078)
            targets = tuple(self.get("Q", cache + slot)[0] for slot in slots)
            names = tuple(self.get("II8xI", target + 0x2c) for target in targets)
            if rebuild:
                assert all((fbo, 0x4100) in self.clears for fbo, _, _ in names)
                assert not allocated.intersection(names)
                allocated.update(names)
                if previous:
                    assert Counter(call for call, _ in retired) == {0xd0c7f: 20, 0xd0c49: 20, 0xd0c0b: 12}
                    for target in previous:
                        assert all((call, name) in retired for (_, call), name in zip(delete_calls, target, strict=True))
                else:
                    assert not retired
                previous = names
            else:
                assert names == previous and not retired

    def verify_path_target_access(self, image, reach, effect, incoming_write):
        self.map_pages(image, 0xe1000, 0x46d000)
        self.cpu.mem_write(0xd8290, image[0xd8290:0xd8299])
        version = self.base + 0x1800
        self.put("Q", 0x465210, version)
        self.put("i", version, struct.unpack_from("<i", image, 0x49e208)[0])
        render = self.stack + 0x240
        state = render + 0x130
        bindings = self.graphics_state + 0x1000
        depth_slots = (0, 0x30, 0x40, 0x10, 0x20, 0x50, 0x60, 0x70, 0x80, 0x110)

        def set_depth_mask(cpu, *_):
            nonlocal write
            write = cpu.reg_read(UC_X86_REG_RCX) & 0xff
            site, = self.get("Q", cpu.reg_read(UC_X86_REG_RSP))
            mask_changes.append((site - 5, write))

        def set_depth_test(cpu, enabled):
            nonlocal test
            if cpu.reg_read(UC_X86_REG_RCX) == 0xb71:
                test = enabled

        def clear(cpu, *_):
            assert self.get("I", state + 0x48) == (test,)
            assert self.get("B", state + 0x70) == (write,)
            clears.append((self.bound_framebuffer, cpu.reg_read(UC_X86_REG_RCX), test, write))

        for index, (slot, callback) in enumerate((
            (0x48d5f8, set_depth_mask), (0x48d5a8, clear), (0x48d5a0, lambda *_: None),
            (0x48d5f0, lambda *_: None), (0x48d620, lambda cpu, *_: set_depth_test(cpu, 1)),
            (0x48d600, lambda cpu, *_: set_depth_test(cpu, 0)),
        )):
            address = self.base + 0x13b0 + index * 0x10
            self.put("Q", slot, address)
            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

        for rebuild in (True, False):
            test, write = int(not reach), incoming_write
            mask_changes, clears = [], []
            self.textures, self.clears, self.framebuffers, self.checked_framebuffers = [], [], [], []
            self.auxiliary_storage, self.auxiliary_attachments, self.depth_values = {}, {}, {}
            self.bound_framebuffer = 0
            self.cpu.mem_write(render, bytes(0x290))
            self.put("2Q", render + 0xa0, bindings, bindings + 8)
            self.put("Q", bindings, bindings + 0x100)
            self.put("Q", render + 0x240, self.graphics_state)
            self.put("2f", render + 0x250, 96, 64)
            self.put("I", state + 0x48, test)
            self.put("B", state + 0x70, incoming_write)
            self.put("i", self.config + 0x6c4, effect)
            for register, value in ((UC_X86_REG_RSI, render), (UC_X86_REG_R12, state), (UC_X86_REG_R14, state),
                                    (UC_X86_REG_RBX, self.config_ref), (UC_X86_REG_R15, self.config_ref)):
                self.cpu.reg_write(register, value)
            start, end = (0xb9300, 0xb939e) if reach else (0x7f738, 0x7f797)
            self.execute(start, end, count=10000)
            expected_write = int(reach)
            assert (test, write) == (expected_write, expected_write)
            site = 0xb9315 if reach else 0x7f752
            assert mask_changes == ([] if incoming_write == expected_write else [(site, expected_write)])
            cache, = self.get("Q", 0x4a5078)
            assert self.get("2if", cache + 0x140) == (96, 64, 1.0)

            def framebuffer(slot):
                target, = self.get("Q", cache + slot)
                return self.get("I", target + 0x2c)[0]

            expected = [(framebuffer(slot), 0x4100, expected_write, expected_write)
                        for slot in depth_slots] if rebuild else []
            assert [entry for entry in clears if entry[1] & 0x100] == expected, (reach, effect, incoming_write, clears)
            assert self.depth_values == {fbo: 0x3ff0000000000000 for fbo, _, _, _ in expected}
            assert len(self.textures) == (len(self.target_slots) if rebuild else 0)
            if effect == 0:
                assert clears[-1] == (framebuffer(0xe0), 0x4000, expected_write, expected_write)
            elif not rebuild:
                assert not clears

    def verify_world_layer_viewport(self):
        for call, function in ((0x9B732, 0x30E990), (0x9B74B, 0xD31D0), (0x9BE48, 0x30E990),
                               (0x9BE5C, 0xD1210), (0x9BF5F, 0xD1210),
                               (0x9BD7E, 0xD2500), (0x9BE6A, 0xD2500), (0x9BF6D, 0xD2500)):
            opcode, offset = self.get("Bi", call)
            assert opcode == 0xE8 and call + 5 + offset == function
        for argument in (0x9BE59, 0x9BF5C):
            assert self.get("3s", argument) == (b"\x45\x31\xc0",)  # Do not change viewport on target bind.

        cache, = self.get("Q", 0x4A5078)
        width, height = self.get("2i", cache + 0x140)
        source, = self.get("Q", cache + 0x110)
        soft, sharp = self.get("Q8xQ", cache + 0x60)
        source_fbo, = self.get("I", source + 0x2C)
        soft_fbo, = self.get("I", soft + 0x2C)
        sharp_fbo, = self.get("I", sharp + 0x2C)
        draw_context = self.base + 0x1800
        binding_stack = self.graphics_state + 0x1000
        self.put("Q", binding_stack, binding_stack + 0x100)
        self.put("2Q", draw_context + 0xA0, binding_stack, binding_stack + 8)
        self.put("Q", draw_context + 0x240, self.graphics_state)
        self.put("2f", draw_context + 0x250, width, height)
        viewports = []

        def record_viewport(cpu, *_):
            x, y, w = (cpu.reg_read(reg) for reg in (UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
            h, = self.get("i", cpu.reg_read(UC_X86_REG_RSP) + 0x28)
            viewports.append((x, y, w, h))

        self.cpu.hook_add(UC_HOOK_CODE, record_viewport, begin=0xD8220, end=0xD8220)
        self.cpu.ctl_flush_tb()

        def submit(function, rcx, rdx, r8, end=self.return_address):
            stack = self.stack - 8
            self.put("Q", stack, self.return_address)
            for register, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_RCX, rcx),
                                    (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8)):
                self.cpu.reg_write(register, value)
            self.cpu.emu_start(function, end, count=256)
            assert self.cpu.reg_read(UC_X86_REG_RIP) == end

        for incoming in ((60, 64, 24, 120), (0, 0, width, height)):
            self.framebuffers, self.clears = [], []
            viewports.clear()
            self.put("Q", draw_context + 0xC0, 0)
            self.put("4i", draw_context + 0xCC, *incoming)
            self.put("I", draw_context + 0x118, 0)
            submit(0xD31D0, source, draw_context, 0)
            assert self.framebuffers == [(0x8D40, source_fbo)]
            assert self.clears == [(source_fbo, 0x4100)]
            assert not viewports and self.get("4i", draw_context + 0xCC) == incoming

            submit(0xD1210, sharp, draw_context, 0)
            assert not viewports
            submit(0xD2500, source, 0, draw_context, end=0xD25F9)
            submit(0xD1210, soft, draw_context, 0)
            submit(0xD2500, source, 0, draw_context, end=0xD25F9)
            physical = (0, 0, width, height)
            assert viewports == ([physical] if incoming != physical else [])
            assert self.framebuffers == [(0x8D40, fbo) for fbo in (source_fbo, sharp_fbo, soft_fbo)]
            assert self.get("4i", draw_context + 0xCC) == physical

            viewports.clear()
            self.put("4i", draw_context + 0xCC, *incoming)
            submit(0xD1AB0, source, draw_context, 0, end=0xD1B98)
            submit(0xD1AB0, source, draw_context, 0, end=0xD1B98)
            assert viewports == ([physical] if incoming != physical else [])
            assert self.get("4i", draw_context + 0xCC) == physical

    def verify_deferred_world_clears(self):
        cache, = self.get("Q", 0x4A5078)
        width, height = self.get("2i", cache + 0x140)
        targets = self.get("Q8xQ", cache + 0x60)
        context = self.stack + 0x240
        bindings = self.graphics_state + 0x1000
        flag = 0x49EA60
        far_depth = 0x3ff0000000000000
        self.put("Q", bindings, bindings + 0x100)
        self.put("2Q", context + 0xA0, bindings, bindings + 8)
        self.put("Q", context + 0x240, self.graphics_state)
        self.put("f", self.config + 0x6C8, 0.75)
        self.put("B", self.stack + 0x36C, 1)
        self.put("B", flag, 0)

        submissions = []

        def record_submission(cpu, *_):
            assert self.get("B", flag) == (1,)
            assert tuple(cpu.reg_read(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)) == (
                context, cache + 0x70, cache + 0x60, 2
            )
            submissions.append(True)

        self.cpu.mem_write(0xA940, b"\xc3")
        self.cpu.mem_write(0xDFBE0, b"\xc3")
        self.cpu.hook_add(UC_HOOK_CODE, record_submission, begin=0xDFBE0, end=0xDFBE0)
        self.cpu.ctl_flush_tb()

        def names():
            return tuple(self.get("I", target + 0x2C)[0] for target in targets)

        def draw_frame(incoming_width, contributes, before, after, *, resized=False):
            assert self.get("B", flag) == (before,)
            self.framebuffers, self.clears, self.depth_values, self.textures = [], [], {}, []
            self.checked_framebuffers = []
            submissions.clear()
            host_framebuffer = 0 if resized else 104
            self.bound_framebuffer = host_framebuffer
            self.put("I", context + 0x118, host_framebuffer)
            self.put("Q", context + 0xC0, 0)
            self.put("2f", context + 0x250, incoming_width, height)
            self.cpu.reg_write(UC_X86_REG_RBP, incoming_width)
            self.cpu.reg_write(UC_X86_REG_R14, height)
            self.cpu.emu_start(0x7023, 0x7036, count=4)
            if incoming_width < 5:
                assert self.cpu.reg_read(UC_X86_REG_RIP) == 0x7EC4
                assert not self.clears and self.get("B", flag) == (after,)
                return

            assert self.cpu.reg_read(UC_X86_REG_RIP) == 0x7036
            old_names = names()
            self.execute(0x79F9, 0x7A2D, count=10000)
            assert self.get("B", flag) == (before,)
            expected_clears = [(name, 0x4100) for name in names()] if before else []
            if resized:
                assert names() != old_names and self.get("Q8xQ", cache + 0x60) == targets
                assert self.get("2i", cache + 0x140) == (incoming_width, height)
                assert self.clears[-2:] == expected_clears
                assert all(self.clears.count(clear) == 2 for clear in expected_clears)
                for name in names():
                    assert self.auxiliary_storage[name] == (0x81A6, incoming_width, height)
            else:
                assert self.clears == expected_clears
            assert all(self.depth_values[name] == far_depth for name, _ in expected_clears)
            expected_bindings = [(0x8D40, binding) for name, _ in expected_clears for binding in (name, host_framebuffer)]
            bindings_to_check = self.framebuffers[-4:] if resized else self.framebuffers
            assert bindings_to_check == expected_bindings
            assert self.get("Q", context + 0xC0) == (0,)

            # The omitted module dispatch sets this frame's contribution byte.
            self.put("B", context + 0x261, contributes)
            self.execute(0x7AD8, 0x7B8B)
            assert submissions == ([True] if contributes else []) and self.get("B", flag) == (after,)

        draw_frame(width, True, 0, 1)
        draw_frame(width, True, 1, 1)
        draw_frame(width, False, 1, 0)
        draw_frame(width, False, 0, 0)
        draw_frame(width, True, 0, 1)
        draw_frame(4, False, 1, 1)

        subscriptions = self.graphics_state + 0x300
        view = self.graphics_state + 0x600
        self.put("Q", 0x49EA48, subscriptions)
        self.put("Q", self.context + 0x20, view)
        for subscribed, has_camera in ((False, True), (True, False)):
            self.put("B", subscriptions + 0x1D6, subscribed)
            self.put("Q", view, has_camera)
            self.cpu.reg_write(UC_X86_REG_RCX, self.context)
            self.execute(0x62BF, 0x7EDC)
            assert self.get("B", flag) == (1,)

        draw_frame(width + 1, False, 1, 0, resized=True)
        draw_frame(width + 1, False, 0, 0)

    def track_scissor(self, clip):
        current_clip = clip
        changes = []

        def change(cpu, _address, _size, operation):
            nonlocal current_clip
            capability = cpu.reg_read(UC_X86_REG_RCX)
            if operation is None:
                box = tuple(cpu.reg_read(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
                current_clip = (current_clip[0], box)
            elif capability == 0xC11:
                current_clip = (operation, current_clip[1])
            else:
                return
            changes.append(current_clip)

        for index, (slot, operation) in enumerate(((0x48D620, True), (0x48D600, False), (0x48D6B0, None))):
            address = self.base + 0x1380 + index * 0x10
            self.put("Q", slot, address)
            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, change, user_data=operation, begin=address, end=address)
        return lambda: current_clip, changes

    def verify_stage16_target_scissor(self, image, enabled):
        incoming_viewport = (41, 37, 91, 53)
        viewport = incoming_viewport
        clip = (enabled, (17, 13, 19, 23))
        current_clip, changes = self.track_scissor(clip)
        events = []

        def set_viewport(cpu, *_):
            nonlocal viewport
            assert self.get("Q", cpu.reg_read(UC_X86_REG_RSP)) == (0xD12F7,)
            viewport = tuple(cpu.reg_read(reg) for reg in
                             (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
            events.append(("viewport", self.bound_framebuffer, viewport, current_clip()))

        def clear(cpu, *_):
            events.append(("clear", self.bound_framebuffer, viewport, current_clip(), cpu.reg_read(UC_X86_REG_RCX)))

        for start, end in ((0xD8220, 0xD8237), (0xD8290, 0xD8299)):
            self.cpu.mem_write(start, image[start:end])
        for index, (slot, callback) in enumerate(((0x48D6F8, set_viewport), (0x48D5A8, clear))):
            address = self.base + 0x13B0 + index * 0x10
            self.put("Q", slot, address)
            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

        target_names = ()
        for width, height, rebuild in ((96, 64, True), (96, 64, False), (97, 64, True)):
            viewport = incoming_viewport
            self.put("4i", self.stack + 0x1A8 + 0xCC, *incoming_viewport)
            events.clear()
            self.stage16_targets(width, height, rebuild)
            cache, = self.get("Q", 0x4A5078)
            names = tuple(self.get("2I", self.get("Q", cache + slot)[0] + 0x2C) for slot in self.target_slots)
            assert not changes and current_clip() == clip, changes
            if not rebuild:
                assert not events and viewport == incoming_viewport and names == target_names, events
                continue

            target_viewport = (0, 0, width, height)
            expected = []
            for framebuffer, mask in self.clears:
                expected.extend((("viewport", framebuffer, target_viewport, clip),
                                 ("clear", framebuffer, target_viewport, clip, mask)))
            assert events == expected, events
            assert Counter(mask for _, mask in self.clears) == {0x4100: 10, 0x4000: 8, 0x4400: 2}
            assert viewport == target_viewport and self.bound_framebuffer == 0
            if target_names:
                assert all(old != new for old, new in zip(target_names, names, strict=True))
            target_names = names

    def verify_world_clear_scissor(self, enabled):
        for call, function in ((0x30ED7A, 0xD0BA0), (0x30EDAB, 0xD0BA0), (0xD1026, 0xD1340),
                               (0x7A1C, 0xD1340), (0x7A28, 0xD1340), (0xADAC6, 0xD31D0),
                               (0x874C9, 0xD31D0), (0x87680, 0xD31D0), (0x8773D, 0xD31D0), (0x87892, 0xD31D0)):
            opcode, offset = self.get("Bi", call)
            assert opcode == 0xE8 and call + 5 + offset == function

        clip = (enabled, (7, 9, 29, 31))
        current_clip, changes = self.track_scissor(clip)
        clears = []

        def clear(cpu, *_):
            clears.append((self.bound_framebuffer, cpu.reg_read(UC_X86_REG_RDX), current_clip()))

        self.cpu.hook_add(UC_HOOK_CODE, clear, begin=0xD8290, end=0xD8290)

        self.stage16_targets(96, 64, True)
        cache, = self.get("Q", 0x4A5078)

        def target_at(slot):
            address, = self.get("Q", cache + slot)
            framebuffer, = self.get("I", address + 0x2C)
            return address, framebuffer

        deferred_fbos = tuple(target_at(slot)[1] for slot in (0x60, 0x70))
        initial = [(fbo, 0x4100, clip) for fbo in deferred_fbos]
        assert [event for event in clears if event[0] in deferred_fbos] == initial, clears

        context = self.base + 0x1800
        bindings = self.graphics_state + 0x1000
        self.cpu.mem_write(context, bytes(0x290))
        self.put("Q", context + 0x240, self.graphics_state)
        self.put("2Q", context + 0xA0, bindings, bindings + 8)
        self.put("Q", bindings, bindings + 0x100)
        frame = self.stack - 8
        for slot, mask in ((0x110, 0x4100), (0x90, 0x4000), (0xD0, 0x4000), (0x80, 0x4100)):
            target, framebuffer = target_at(slot)
            self.put("Q", context + 0xC0, 0)
            self.put("I", context + 0x118, 0)
            self.put("Q", frame, self.return_address)
            for register, value in ((UC_X86_REG_RCX, target), (UC_X86_REG_RDX, context), (UC_X86_REG_RSP, frame)):
                self.cpu.reg_write(register, value)
            self.cpu.emu_start(0xD31D0, self.return_address, count=1000)
            assert self.cpu.reg_read(UC_X86_REG_RIP) == self.return_address
            assert clears[-1] == (framebuffer, mask, clip), clears

        clears.clear()
        self.verify_deferred_world_clears()
        assert [event for event in clears if event[0] in deferred_fbos] == initial * 2, clears
        assert all(event[2] == clip for event in clears) and not changes, (clears, changes)

    def verify_world_terminal_depth(self, image, hud_first, incoming_depth_write, incoming_discard=False):
        self.map_pages(image, 0x9000, 0x2E000, 0xE1000)
        for address in (0xE1400, 0xE1560):
            self.cpu.mem_write(address, b"\xc3")
        for start, end in ((0xD8280, 0xD828A), (0xD8290, 0xD8299)):
            self.cpu.mem_write(start, image[start:end])

        incoming_depth = depth = 0.375
        depth_write = incoming_depth_write
        stencil_value = 0x69
        incoming_stencil_mask = stencil_mask = (0x5A, 0x3C)
        discard = incoming_discard
        discard_writes = []
        offscreen_clears = 0
        writers, driver_clears, mask_writes = [], [], []
        stencil_clears, stencil_writes = [], []

        def set_depth(cpu, *_):
            nonlocal depth
            low = cpu.reg_read(UC_X86_REG_XMM0) & 0xffffffffffffffff
            depth, = struct.unpack("<d", struct.pack("<Q", low))
            writers.append((self.bound_framebuffer, depth))

        def clear(cpu, *_):
            nonlocal offscreen_clears
            bits = cpu.reg_read(UC_X86_REG_RCX)
            driver_clears.append((self.bound_framebuffer, bits, depth, depth_write, discard))
            offscreen_clears += self.bound_framebuffer != 0
            if bits & 0x400:
                stencil_clears.append((self.bound_framebuffer, stencil_value, *stencil_mask))

        def set_depth_mask(cpu, *_):
            nonlocal depth_write
            depth_write = cpu.reg_read(UC_X86_REG_RCX) & 0xff
            mask_writes.append(depth_write)

        def set_stencil_mask(cpu, *_):
            nonlocal stencil_mask
            mask = cpu.reg_read(UC_X86_REG_RCX)
            stencil_mask = (mask, mask)
            stencil_writes.append(mask)

        def set_discard(cpu, enabled):
            nonlocal discard
            if cpu.reg_read(UC_X86_REG_RCX) == 0x8C89:  # GL_RASTERIZER_DISCARD
                discard = enabled
                discard_writes.append(enabled)

        assert self.get("Q", 0x48D5F8) == struct.unpack_from("<Q", image, 0x10C9068)  # glDepthMask
        assert self.get("Q", 0x48D6C8) == struct.unpack_from("<Q", image, 0x10C9138)  # glStencilMask
        assert b"glClearStencil\0" not in image
        for index, (slot, callback) in enumerate((
            (0x48D5B8, set_depth), (0x48D5A8, clear), (0x48D5F8, set_depth_mask), (0x48D6C8, set_stencil_mask),
            (0x48D620, lambda cpu, *_: set_discard(cpu, True)),
            (0x48D600, lambda cpu, *_: set_discard(cpu, False)),
        )):
            address = self.base + 0x13B0 + index * 0x10
            self.put("Q", slot, address)
            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

        # Confirm the probe sees real enable and disable forwarding before seeding the host state.
        self.put("Q", self.stack, self.return_address)
        for wrapper, value in ((0xD82D0, True), (0xD82E0, False)):
            self.cpu.reg_write(UC_X86_REG_RDX, 0x8C89)
            self.execute(wrapper, self.return_address)
            assert discard == value
        assert discard_writes == [True, False]
        discard_writes.clear()
        discard = incoming_discard

        context = self.stack + 0x240
        binding_map = self.graphics_state + 0x1000
        dirty_flag = 0x49EA60
        depth_slots = (0, 0x30, 0x40, 0x10, 0x20, 0x50, 0x60, 0x70, 0x80, 0x110)

        def cache_key():
            cache, = self.get("Q", 0x4A5078)
            return self.get("2if", cache + 0x140) if cache else None

        def framebuffers_at(slots):
            cache, = self.get("Q", 0x4A5078)
            return [self.get("I", self.get("Q", cache + slot)[0] + 0x2C)[0] for slot in slots]

        def check(expected_slots, *, terminal, stencil_slots=()):
            framebuffers = framebuffers_at(expected_slots)
            assert writers == [(framebuffer, 1.0) for framebuffer in framebuffers], (expected_slots, writers)
            assert [entry for entry in driver_clears if entry[1] & 0x100] == [
                (framebuffer, 0x4100, 1.0, incoming_depth_write, incoming_discard) for framebuffer in framebuffers
            ], driver_clears
            assert not mask_writes and all(entry[3] == incoming_depth_write for entry in driver_clears)
            assert not stencil_writes
            assert stencil_clears == [(framebuffer, stencil_value, *incoming_stencil_mask)
                                      for framebuffer in framebuffers_at(stencil_slots)], stencil_clears
            if terminal:
                self.cpu.reg_write(UC_X86_REG_RDI, context + 0x130)
                self.execute(0x7E87, 0x7E91)  # The accepted world phase sets depth write before the terminal clear.
                assert self.get("B", context + 0x1A0) == (1,)
                assert mask_writes == ([] if incoming_depth_write else [1])
                self.execute(0x2E0D7, 0x2E0E2)
                value = 1.0 if expected_slots else incoming_depth
                assert driver_clears[-1] == (0, 0x100, value, 1, incoming_discard), driver_clears
            assert not discard_writes and all(entry[4] == incoming_discard for entry in driver_clears), driver_clears

        def reset_clear_trace():
            nonlocal depth, depth_write
            depth = incoming_depth  # Simulate the caller choosing a nondefault clear value on this frame.
            depth_write = incoming_depth_write
            writers.clear()
            driver_clears.clear()
            mask_writes.clear()
            stencil_clears.clear()
            stencil_writes.clear()

        def world_frame(width, expected_slots, *, dirty=False, drops=True, rebuilt=False):
            reset_clear_trace()
            self.textures, self.clears, self.framebuffers, self.checked_framebuffers = [], [], [], []
            self.auxiliary_storage, self.auxiliary_attachments, self.depth_values = {}, {}, {}
            self.bound_framebuffer = 0
            self.cpu.mem_write(context, bytes(0x290))
            self.put("2Q", context + 0xA0, binding_map, binding_map + 8)
            self.put("Q", binding_map, binding_map + 0x100)
            self.put("Q", context + 0x240, self.graphics_state)
            self.put("2f", context + 0x250, width, 64)
            self.put("B", context + 0x1A0, incoming_depth_write)
            self.put("B", dirty_flag, dirty)
            self.execute(0x79F9, 0x7A2D, count=10000)
            if drops:
                self.put("I", self.config + 0x6C4, 1)
                self.put("I", self.config + 0x468, 0)
                self.cpu.reg_write(UC_X86_REG_RSI, context)
                self.cpu.reg_write(UC_X86_REG_RBX, context + 0x130)
                self.execute(0x9B6E6, 0x9B7C7, count=10000)
                assert self.get("I", self.stack + 0x40) == (0,)  # The direct route skipped the source clear.
            check(expected_slots, terminal=True, stencil_slots=(0x120, 0x130) if rebuilt else ())

        def warm_hud_frame():
            reset_clear_trace()
            self.stage16_targets(96, 64, False)
            check((), terminal=False)
            cache, = self.get("Q", 0x4A5078)
            hud_context = self.stack + 0x1A8
            self.cpu.mem_write(hud_context, bytes(0x260))
            self.put("2Q", hud_context + 0xA0, binding_map, binding_map + 8)
            self.put("Q", binding_map, binding_map + 0x100)
            self.put("Q", hud_context + 0x240, self.graphics_state)
            self.put("Q", self.stack + 0x48, cache)
            self.put("Q", self.stack + 0x50, cache)
            self.put("Q", self.stack + 0x68, cache)
            self.cpu.reg_write(UC_X86_REG_RBP, cache)
            self.cpu.reg_write(UC_X86_REG_R12, cache)
            self.cpu.reg_write(UC_X86_REG_R15, hud_context)
            for start, end in ((0x88D9, 0x88F2), (0x8A0A, 0x8A23), (0x8AE4, 0x8AFA),
                               (0x8CCA, 0x8CDE), (0x9127, 0x9136)):
                self.execute(start, end)
            check((0x30, 0x10, 0x20, 0), terminal=False, stencil_slots=(0x120,))
            framebuffer, = framebuffers_at((0x120,))
            assert driver_clears[-1][:2] == (framebuffer, 0x4400)

        if hud_first:
            self.stage16_targets(96, 64, True)
            check(depth_slots, terminal=False, stencil_slots=(0x120, 0x130))
            assert cache_key() == (96, 64, 1.0)
            warm_hud_frame()
            world_frame(96, ())
            assert offscreen_clears == 25
            return

        world_frame(96, (), drops=False)
        assert cache_key() is None
        world_frame(96, depth_slots, rebuilt=True)
        assert cache_key() == (96, 64, 1.0)
        world_frame(96.75, ())  # The physical width key is truncated to an integer.
        world_frame(96, (0x60, 0x70), dirty=True, drops=False)
        world_frame(97, depth_slots + (0x60, 0x70), dirty=True, drops=False, rebuilt=True)
        assert cache_key() == (97, 64, 1.0)
        world_frame(98, (), drops=False)  # An idle begin does not touch the cache even after resize.
        assert cache_key() == (97, 64, 1.0)
        cache, = self.get("Q", 0x4A5078)
        for previous_scale in (0.75, float("nan")):
            self.put("f", cache + 0x148, previous_scale)
            world_frame(97, depth_slots, rebuilt=True)
            assert cache_key() == (97, 64, 1.0)
        assert offscreen_clears == 84

    def verify_world_outline_dimensions(self):
        for call, function in ((0x7F792, 0xD31D0), (0xB9391, 0xD31D0),
                               (0x7FE9E, 0xD2500), (0xB9DED, 0xD2500), (0xAE454, 0xD2500)):
            opcode, offset = self.get("Bi", call)
            assert opcode == 0xE8 and call + 5 + offset == function
        for load in (0x7F788, 0xB9387):
            assert self.get("7s", load) == (b"\x48\x8b\x88\xe0\x00\x00\x00",)
        assert self.get("7s", 0xAE447) == (b"\x48\x8b\x8f\x10\x01\x00\x00",)

        programs = self.base + 0x1500
        world_outline, box_outline = self.base + 0x1700, self.base + 0x1A50
        uniform_entry = self.base + 0x1390
        context = self.stack + 0x240
        for slot, program, uniform in ((0x148, world_outline, 91), (0x138, box_outline, 92)):
            self.put("Q", programs + slot, program)
            self.put("2i", program, -1, -1)  # The fixture only supplies the resolution uniform.
            self.put("I", program + 0x48, uniform)
            self.put("I", program + 0x340, 42)
        self.put("I", context + 0x11C, 42)
        self.put("Q", 0x4A4F68, uniform_entry)
        self.cpu.mem_write(uniform_entry, b"\xc3")
        uniforms = []

        def record(cpu, *_):
            pair = tuple(struct.unpack("<f", struct.pack("<I", cpu.reg_read(reg) & 0xffffffff))[0]
                         for reg in (UC_X86_REG_XMM1, UC_X86_REG_XMM2))
            uniforms.append((cpu.reg_read(UC_X86_REG_RCX), pair))

        self.cpu.hook_add(UC_HOOK_CODE, record, begin=uniform_entry, end=uniform_entry)
        for physical, logical in (((640, 480), (320.0, 240.0)), ((641, 481), (160.25, 120.25))):
            self.cpu.reg_write(UC_X86_REG_RBP, physical[0])
            self.cpu.reg_write(UC_X86_REG_R14, physical[1])
            self.cpu.reg_write(UC_X86_REG_XMM6, 0)
            for reg, size in zip((UC_X86_REG_XMM7, UC_X86_REG_XMM8), logical):
                self.cpu.reg_write(reg, struct.unpack("<Q", struct.pack("<d", size))[0])
            self.execute(0x6FE6, 0x7023)
            assert self.get("4f", context + 0x248) == (*logical, *physical)
            uniforms.clear()
            # Exercise each original program selection and its first uniform upload.
            for program, callers in (
                (world_outline, ((0x7FE42, 0x7FE51), (0xB9D91, 0xB9DA0), (0xAE3F8, 0xAE407))),
                (box_outline, ((0x9BC9D, 0x9BCAC), (0x6A08C, 0x6A09B), (0xADB72, 0xADB81),
                               (0x8759B, 0x875AA), (0x87824, 0x8782F))),
            ):
                for begin, end in callers:
                    self.put("B", program + 0x344, 0)
                    for reg, value in ((UC_X86_REG_RAX, programs), (UC_X86_REG_R15, programs + 0x138),
                                       (UC_X86_REG_RDI, context), (UC_X86_REG_RSI, context)):
                        self.cpu.reg_write(reg, value)
                    self.execute(begin, end)
                    assert self.get("B", program + 0x344) == (1,)
            assert uniforms == [(91, logical)] * 3 + [(92, logical)] * 5

    def verify_blur_clear_masks(self):
        self.clears = []
        self.cpu.ctl_flush_tb()
        for start, end in ((0x8BFC, 0x8C09), (0x8C6B, 0x8C78)):
            self.cpu.reg_write(UC_X86_REG_RDI, self.graphics_state)
            self.execute(start, end)
        assert self.clears == [(self.bound_framebuffer, 0x4000)] * 2


def verify(sample):
    sample.put("2i", sample.window + 0xD4, 79, 53)
    sample.put("2d", sample.window + 0xF0, 91.5, 127.5)
    sample.reset()
    sample.stage16((0, -1), (0, -1), "width", "height")
    sample.stage16((640, -1), (0, -1), "height")
    sample.stage16((640, 4), (0, 4), "height")
    sample.stage16((641, 481), (0, 4))
    sample.stage4((641, 481), (320.5, 240.5), "width", "height")
    sample.stage4((642, 482), (320.5, 240.5))
    sample.stage16((642, 482), (0, 4))

    sample.reset()
    sample.stage4((640, 480), (320, 240), "width", "height")
    sample.stage16((-1, 0), (-1, 0), "width", "height")
    sample.stage16((-1, 720), (-1, 0), "width")
    sample.stage16((3, 720), (3, 0), "width")
    sample.stage16((1920, 1080), (3, 0))

    sample.reset()
    sample.stage16((-2, 5), (-2, 5), "width", "height")
    sample.stage16((1920, 1080), (-2, 5))


def verify_stage4_rebuild(sample):
    unset_width_or_height = float.fromhex("0x1.fffffffffffffp+1023")
    sample.reset()
    sample.stage4_rebuild((3, 0), (1.5, unset_width_or_height), "width")
    sample.stage4_rebuild((640, 0), (1.5, 0), "height", "notice", "font", show_notices=True)
    sample.stage4_rebuild((640, 480), (1.5, 0), "notice", "font", show_notices=True)
    sample.stage4_rebuild((640, 480), (1.5, 0))

    sample.reset()
    sample.stage4_rebuild((-7, -9), (-3.5, -4.5), "width", "height", "notice", "font", show_notices=True)

    sample.reset()
    sample.stage4_rebuild((640, 480), (320, 240), "width", "list", "height", "notice", "font",
                          show_list=True, show_notices=True)

    sample.reset()
    sample.stage4_rebuild((640, 480), (320, unset_width_or_height), "width", "list", show_list=True)
    sample.put("f", sample.config + 0x640, 0.5)
    sample.stage4_rebuild((100, 80), (320, 80), "list", "height", "notice", "font",
                          show_list=True, show_notices=True)
    sample.stage4_rebuild((320, 240), (320, 80), "list", "notice", "font", show_list=True, show_notices=True)


def verify_stage16_list_width(sample):
    unset = float.fromhex("0x1.fffffffffffffp+1023")
    sample.reset()
    sample.stage16_list_width(360, 0.75, 12, unset, show_list=False)
    sample.stage16_list_width(360, 0.75, 12, unset, rounded=False)
    for height in (0, -1, float("nan")):
        sample.stage16_list_width(360, 0.75, height, unset)
    sample.stage16_list_width(360, 0.75, 12, 240.0, "width")
    sample.stage16_list_width(580, 1.0, 12, 240.0)
    sample.stage4_rebuild((640, 480), (240.0, unset), "list", show_list=True)
    sample.stage4_rebuild((640, 480), (240.0, unset))
    assert sample.get("f", sample.hud + 0xF8) == (12.0,)
    sample.reset()
    sample.stage4_rebuild((640, 480), (320.0, unset), "width", "list", show_list=True)


def verify_rounded_list_edge(image):
    sample = HudFontSample(image)
    render, config, programs, resources, mapping, transform, graphics = (
        sample.memory + offset for offset in (0x4000, 0x9000, 0xa000, 0xb000, 0xc000, 0xd000, 0xe000)
    )
    program = programs + 0x100
    raster = render + 0x130
    base = sample.base
    for alias, address in ((0x465688, config), (0x4651f0, sample.type0)):
        slot, = sample.get("Q", base + alias)
        sample.put("Q", slot, address)
    sample.put("Q", base + 0x4a5070, programs)
    sample.put("Q", programs + 0x58, program)
    sample.put("Q", base + 0x4a4e80, resources)
    sample.put("Q", base + 0x4a4e78, graphics)
    sample.put("I", resources + 8, 49)
    sample.put("Q", render + 0x240, graphics)
    sample.put("5Q", render + 8, mapping, mapping + 8, 0, 0, 1)
    sample.put("Q", mapping, transform)
    assert image.unpack("8f", 0x46f2c0) == (-1, 1, 1, 1, 1, -1, -1, -1)
    assert image.unpack("4H", 0xd8547) == (0, 1, 3, 2)

    capabilities = {0x0b71: 0x48, 0x0b44: 0x4c, 0x0b90: 0x54}  # Depth, culling, stencil.
    events, driver_state = [], {}
    params = (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)

    def add(event, *registers):
        events.append((event, *sample.registers(*registers)))

    def capability(enabled):
        cap, = sample.registers(UC_X86_REG_RCX)
        if cap in capabilities:
            driver_state[cap] = enabled
        events.append(("capability", cap, enabled))

    def draw():
        events.append(("draw", *sample.registers(*params), *driver_state.values()))

    def uniform(kind):
        active_program, address, matrix, stack = sample.registers(*params[:3], UC_X86_REG_RSP)
        assert active_program == program
        number, = sample.get("I", address)
        if kind == "matrix":
            data = sample.get("16d", matrix)
        elif kind == "flag":
            data = (matrix,)
        else:
            first, second = (value & 0xffffffff for value in sample.registers(UC_X86_REG_XMM2, UC_X86_REG_XMM3))
            data = (first,) if kind == "float" else (first, second, *sample.get("I4xI", stack + 0x28))
        events.append((number, *data))

    for rva, callback in (
        (0x30db30, lambda: add("program", *params[:2])), (0x30da70, lambda: uniform("matrix")),
        (0x30d970, lambda: uniform("float")), (0x30d9f0, lambda: uniform("rgba")),
        (0x30d940, lambda: uniform("flag")), (0xd7e00, lambda: add("VAO", *params[:2])),
    ):
        sample.stub(base + rva, callback)
    for index, (slot, iat, callback) in enumerate((
        (0x48d620, 0x10c9090, lambda: capability(True)), (0x48d600, 0x10c9070, lambda: capability(False)),
        (0x48d5a0, 0x10c9010, lambda: add("blend", *params[:2])), (0x48d618, 0x10c9088, draw),
    )):
        assert image.unpack("Q", slot) == image.unpack("Q", iat)
        address = sample.stop + 0x100 + index * 0x10
        sample.put("Q", base + slot, address)
        sample.put("Q", base + iat, address)
        sample.stub(address, callback)

    for cap, offset in capabilities.items():
        sample.put("I", raster + offset, 0)
        events.clear()
        sample.call(0xe1400, raster, cap, 1)
        sample.call(0xe1400, raster, cap, 0)
        assert events == [("capability", cap, True), ("capability", cap, False)]

    case_count = 0
    for (anchor, height), (scale, font_scale), accent, cycle, state in product(
        ((64.0, 20.0), (123.75, 24.125)), ((0.5, 0.75), (0.375, 1.25)),
        ((0.9, 0.8, 1.0), (0.9, 0.775, 1.0)), (0.0, 0.8125),
        product((False, True), repeat=len(capabilities)),
    ):
        rgb = tuple(map(f32, accent))
        fade = 0.1 if min(rgb) >= f32(0.8) else 1.0
        model = (scale, 0, 0, 0, 0, scale * height, 0, 0, 0, 0, 0, 0,
                 scale * f32(anchor - 1), 0, 0, 1)
        sample.put("16d", transform, scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
        sample.put("I", render + 0x90, 0)
        sample.put("I", raster + 0x44, 0)
        sample.put("2I", raster + 0x58, 1, 0)
        for (cap, offset), enabled in zip(capabilities.items(), state):
            driver_state[cap] = enabled
            sample.put("I", raster + offset, enabled)
        sample.put("4f", config + 0x644, font_scale, *rgb)
        sample.put("d", sample.stack + 0x28, cycle)
        sample.result(UC_X86_REG_XMM3, bits(height))
        events.clear()
        sample.call(0x8a260, 0, render, size=anchor)
        line_height, = sample.get("f", sample.type0 + 0x12998)
        assert line_height == 155.0
        expected = [
            ("capability", 0xbe2, True), ("blend", 1, 0x303),
            ("program", program, render), (1, *model), (9, bits((cycle + f32(0.0001)) * 2 * pi)),
            (8, bits(line_height * font_scale)), (2, *map(bits, (*rgb, 1.0))),
            (10, *map(bits, (fade, fade, fade, 1.0))), (11, 0), ("VAO", graphics, 49),
            ("draw", 5, 4, 0x1403, 0, *state),
        ]
        assert events == expected and tuple(driver_state.values()) == state, (events, expected)
        assert sample.get("Q", render + 0x28) == (1,)
        case_count += 1
    return case_count


def verify_display_bridge(data):
    sample = Sample(data, wrapped=False)
    sample.map_pages(data, 0x263000)
    version, bridge, environment_holder, env, vtable, client, owner = (
        sample.base + offset for offset in (0x1400, 0x1500, 0x1700, 0x1800, 0x1810, 0x1C00, 0x1C20)
    )
    calls = []

    def jni(cpu, _address, _size, action):
        assert cpu.reg_read(UC_X86_REG_RCX) == env
        calls.append((action, cpu.reg_read(UC_X86_REG_RDX)))
        if action == "window":
            assert cpu.reg_read(UC_X86_REG_R8) == 0x5000
            cpu.reg_write(UC_X86_REG_RAX, window_result)
        elif action == "integer":
            assert cpu.reg_read(UC_X86_REG_R8) == 0x5100
            cpu.reg_write(UC_X86_REG_RAX, reported)

    sample.put("Q", 0x465210, version)
    sample.put("Q", bridge + 8, environment_holder)
    sample.put("Q", environment_holder + 0x18, env)
    sample.put("Q", env, vtable)
    for offset, action, handler in ((0x2F8, "window", 0x1D00), (0x320, "integer", 0x1D10), (0xB8, "release", 0x1D20)):
        address = sample.base + handler
        sample.put("Q", vtable + offset, address)
        sample.cpu.mem_write(address, b"\xc3")
        sample.cpu.hook_add(UC_HOOK_CODE, jni, user_data=action, begin=address, end=address)

    for entry, axis, reported in ((0x263670, 0x1B0, 640), (0x2635A0, 0x1A8, 480)):
        for protocol in (15, 54):
            modern = protocol > 24
            settings = (
                (client, 0x5000, 0x5100, owner, reported,
                 [("window", client), ("integer", owner), ("release", owner)] if modern else [("integer", client)]),
                (client, 0x5000, 0, owner, 0, [("window", client), ("release", owner)] if modern else []),
                (0, 0x5000, 0x5100, owner, 0, []),
            )
            if modern:
                settings += ((client, 0, 0x5100, owner, 0, []), (client, 0x5000, 0x5100, 0, 0, [("window", client)]))
            for client_ref, window_id, axis_id, window_result, expected, expected_calls in settings:
                calls.clear()
                sample.put("Q", sample.stack, sample.return_address)
                sample.put("i", version, protocol)
                sample.put("Q", bridge + 0x1A0, window_id)
                sample.put("Q", bridge + axis, axis_id)
                sample.cpu.reg_write(UC_X86_REG_RCX, bridge)
                sample.cpu.reg_write(UC_X86_REG_RDX, client_ref)
                sample.execute(entry, sample.return_address)
                assert sample.cpu.reg_read(UC_X86_REG_RAX) == expected and calls == expected_calls, (entry, protocol, calls)


def verify_world_size(sample):
    sample.reset()
    sample.world_stage(14, (4, -1), (4, -1), "width", "height")
    sample.stage16((5, 5), (4, 5), "height")
    sample.world_stage(15, (5, 6), (4, 5))

    sample.reset()
    sample.stage16((-1, 5), (-1, 5), "width", "height")
    sample.world_stage(14, (-2, 6), (-2, 5), "width")
    sample.world_stage(15, (5, 6), (-2, 5))

    sample.reset()
    sample.world_stage(15, (5, 4), (5, 4), "width", "height")
    sample.world_stage(14, (9, 9), (5, 4))

    sample.reset()
    sample.world_stage(15, (5, 5), (5, 5), "width", "height")
    sample.world_stage(14, (0, 0), (5, 5))
    sample.stage16((0, 0), (5, 5))


def verify_world_viewport_seed(sample, data):
    sample.map_pages(data, 0xdf000, 0x46f000)
    render, reference, holder, bridge, table, version, noop, capture = (
        sample.font + offset for offset in (0x1000, 0x1300, 0x1310, 0x1320, 0x1340, 0x1400, 0x1410, 0x1420)
    )
    for address, pointer in ((0x465210, version), (sample.context + 0x30, reference), (reference, holder),
                             (holder, bridge), (bridge, table), (sample.host_vtable + 0x18, noop)):
        sample.put("Q", address, pointer)
    for slot in (0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x80, 0x90, 0xa0):
        sample.put("Q", table + slot, capture if slot == 0x50 else noop)
    for address in (noop, capture):
        sample.cpu.mem_write(address, b"\x31\xc0\xc3")

    def capture_graphics_state(cpu, *_):
        # The real code overwrites the rectangle even if an earlier bridge call populated it.
        sample.put("4i", cpu.reg_read(UC_X86_REG_RDX) + 0x10, 7, 11, 53, 29)
        captures.append(True)

    sample.cpu.hook_add(UC_HOOK_CODE, capture_graphics_state, begin=capture, end=capture)
    for protocol in (struct.unpack_from("<i", data, 0x49e208)[0], 13):
        sample.put("I", version, protocol)
        for cached, returned, physical, queries in (
            ((96, 64), (101, 67), (96, 64), ()),
            ((-1, 64), (96, 67), (96, 64), ("width",)),
            ((96, -1), (101, 64), (96, 64), ("height",)),
            ((-1, -1), (96, 64), (96, 64), ("width", "height")),
            ((4, 64), (96, 64), (4, 64), ()),
            ((96, 4), (96, 64), (96, 4), ()),
            ((-1, -1), (0, -2), (0, -2), ("width", "height")),
        ):
            captures = []
            sample.prepare_queries(*returned)
            sample.put("2i", sample.window + 0xd4, *cached[::-1])
            sample.put("4i", render + 0x228, 7, 11, 53, 29)
            sample.cpu.reg_write(UC_X86_REG_RCX, render + 0x130)
            sample.cpu.reg_write(UC_X86_REG_RDX, sample.context)
            sample.execute(0xdf1d0, 0xdf56a, count=1500)
            sample.check_queries(queries)
            assert captures == ([True] if 14 <= protocol <= 36 else [])
            assert sample.get("4i", render + 0x228) == (0, 0, *physical)
            sample.cpu.reg_write(UC_X86_REG_RSI, render)
            sample.execute(0xdf15d, 0xdf16b)
            assert sample.get("4i", render + 0xcc) == (0, 0, *physical)
            sample.world_stage(14, returned, physical)  # Small and negative sizes still reject world drawing.


def verify_trail_outline_host(data):
    sample = Sample(data, wrapped=False)
    sample.map_pages(data, 0x66000, 0xF0000, 0x1F8000, 0x263000)
    version, java, jni, table = (sample.base + offset for offset in (0x1500, 0x1510, 0x1600, 0x1700))
    window_entry, integer_entry, double_entry, release_entry = (
        sample.base + offset for offset in (0x1400, 0x1410, 0x1420, 0x1430)
    )
    width_method, height_method = 0x811, 0x812
    values = {width_method: (320, 319.25), height_method: (240, 239.5)}
    sample.put("Q", 0x465210, version)
    sample.put("Q", sample.host + 8, java)
    sample.put("Q", java + 0x18, jni)
    sample.put("Q", jni, table)
    sample.put("Q", table + 0x2F8, window_entry)
    sample.put("Q", table + 0x190, integer_entry)
    sample.put("Q", table + 0x1D8, double_entry)
    sample.put("Q", table + 0xB8, release_entry)
    sample.put("2Q", sample.host_vtable + 0x60, 0x263740, 0x2638F0)
    calls = []
    owner = 0x456

    def obtain(cpu, _address, _size, action):
        calls.append((action,))
        cpu.reg_write(UC_X86_REG_RAX, owner)

    def get_dimension(cpu, _address, _size, kind):
        assert cpu.reg_read(UC_X86_REG_RDX) == owner
        method = cpu.reg_read(UC_X86_REG_R8)
        calls.append((kind, method))
        if kind == "int":
            cpu.reg_write(UC_X86_REG_RAX, values[method][0])
        else:
            cpu.reg_write(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", values[method][1]))[0])

    def release(cpu, *_):
        assert cpu.reg_read(UC_X86_REG_RDX) == owner
        calls.append(("release",))

    for address, callback, argument in ((window_entry, obtain, "window"), (0xF0620, obtain, "resolution"),
                                        (integer_entry, get_dimension, "int"), (double_entry, get_dimension, "double"),
                                        (release_entry, release, None)):
        sample.cpu.mem_write(address, b"\xc3")
        sample.cpu.hook_add(UC_HOOK_CODE, callback, user_data=argument, begin=address, end=address)

    for protocol, owner_kind, value_kind, value_index in ((15, "resolution", "double", 1), (54, "window", "int", 0)):
        sample.put("I", version, protocol)
        for has_owner, has_width in ((True, True), (True, False), (False, True)):
            owner = 0x456 if has_owner else 0
            sample.put("Q", sample.host + 0x1A0, 0x501)
            sample.put("2Q", sample.host + 0x1F0, height_method, width_method if has_width else 0)
            sample.reset()
            sample.put("2i", sample.window + 0xD4, 480, 640)
            calls.clear()
            sample.cpu.reg_write(UC_X86_REG_RSI, sample.context)
            sample.execute(0x6DEF, 0x6F64)
            expected = []
            expected_size = []
            for method in (width_method if has_width else 0, height_method):
                expected.append((owner_kind,))
                if owner and method:
                    expected.append((value_kind, method))
                if owner:
                    expected.append(("release",))
                expected_size.append(values[method][value_index] if owner and method else 0)
            assert calls == expected and sample.get("2d", sample.window + 0xE0) == tuple(reversed(expected_size))
            calls.clear()
            sample.cpu.reg_write(UC_X86_REG_RSI, sample.context)
            sample.execute(0x6DEF, 0x6F64)
            assert not calls  # Zero results survive the same tick too.


def verify_target_clear_capabilities(data):
    sample = Sample(data, wrapped=False)
    sample.map_pages(data, 0xD1000, 0xD3000, 0xD8000, 0xE1000, 0x46E000, 0x48D000, 0x4A4000, 0x10C9000)
    context, target, bindings, names, functions = (sample.base + offset for offset in
                                                  (0x1800, 0x1B00, 0x1C00, 0x1C20, 0x1D00))
    raster = context + 0x130
    original, offscreen = 17, 71
    sample.put("Q", 0x4A4E70, functions)
    sample.put("Q", bindings, names)
    sample.put("2Q", context + 0xA0, bindings, bindings + 8)
    sample.put("Q", context + 0x240, functions)
    sample.put("Q", target + 0x10, functions)
    sample.put("I", target + 0x2C, offscreen)

    capabilities = {0x0B71: 0x48, 0x0B44: 0x4C, 0x0B90: 0x54}  # Depth, culling, stencil.
    events = []
    bound = original
    transparent = (0.0, 0.0, 0.0, 0.0)
    incoming_color = (0.125, 0.25, 0.5, 1.0)
    incoming_depth = 0.375
    clear_color, clear_depth = incoming_color, incoming_depth

    def bind(cpu, *_):
        nonlocal bound
        assert cpu.reg_read(UC_X86_REG_RCX) == 0x8D40  # GL_FRAMEBUFFER
        bound = cpu.reg_read(UC_X86_REG_RDX)
        events.append(("bind", bound))

    def set_color(cpu, *_):
        nonlocal clear_color
        values = tuple(cpu.reg_read(reg) & 0xFFFFFFFF for reg in
                       (UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        clear_color = struct.unpack("<4f", struct.pack("<4I", *values))
        events.append(("color", values))

    def set_depth(cpu, *_):
        nonlocal clear_depth
        bits = cpu.reg_read(UC_X86_REG_XMM0) & 0xFFFFFFFFFFFFFFFF
        clear_depth, = struct.unpack("<d", struct.pack("<Q", bits))
        events.append(("depth", clear_depth))

    def clear(cpu, *_):
        events.append(("clear", bound, cpu.reg_read(UC_X86_REG_RCX), probe.states, clear_color, clear_depth))

    for index, (slot, imported, callback) in enumerate((
        (functions + 0x90, None, bind),
        (0x48D5B0, 0x10C9020, set_color), (0x48D5B8, 0x10C9028, set_depth), (0x48D5A8, 0x10C9018, clear),
        (0x48D620, 0x10C9090, None), (0x48D600, 0x10C9070, None),
    )):
        address = sample.base + 0x1400 + index * 0x10
        if imported is not None:
            assert sample.get("Q", slot) == sample.get("Q", imported)
            sample.put("Q", imported, address)
        sample.put("Q", slot, address)
        sample.cpu.mem_write(address, b"\xc3")
        if callback is not None:
            sample.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)
    probe = CapabilityProbe(sample, capabilities)

    def call(entry, rcx, rdx, r8=0):
        sample.put("Q", sample.stack, sample.return_address)
        for reg, value in ((UC_X86_REG_RCX, rcx), (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8)):
            sample.cpu.reg_write(reg, value)
        sample.execute(entry, sample.return_address)

    # Exercise the native capability setter and observe its state at the native glClear dispatch.
    probe.begin((False,) * len(capabilities))
    for enabled in (True, False):
        for capability in capabilities:
            call(0xE1400, raster, capability, enabled)
        call(0xD8290, functions, 0x4000)
        assert events[-1] == ("clear", original, 0x4000, (enabled,) * len(capabilities),
                              incoming_color, incoming_depth), events
    assert probe.changes == [(capability, enabled) for enabled in (True, False) for capability in capabilities]

    cases = 0
    # HUD caches have color alone, color/depth or color/stencil. Also exercise the two attachment bits together.
    attachments = ((False, False), (True, False), (False, True), (True, True))
    for (entry, restores), states, (depth, stencil), already_bound in product(
        ((0xD31D0, False), (0xD1340, True)), product((False, True), repeat=len(capabilities)),
        attachments, (False, True),
    ):
        case = (hex(entry), states, depth, stencil, already_bound)
        events.clear()
        probe.begin(states)
        clear_color, clear_depth = incoming_color, incoming_depth
        for offset, enabled in zip(capabilities.values(), states, strict=True):
            sample.put("I", raster + offset, enabled)
        bound = offscreen if already_bound else original
        sample.put("q", context + 0xC0, int(already_bound))
        sample.put("I", names, original if already_bound else 0)
        sample.put("I", context + 0x118, bound)
        sample.put("4f", context + 0x204, *incoming_color)
        sample.put("2B", target + 0x40, depth, stencil)
        call(entry, target, context)

        mask = 0x4000 | (0x100 if depth else 0) | (0x400 if stencil else 0)
        expected = [] if already_bound else [("bind", offscreen)]
        expected.append(("color", (0, 0, 0, 0)))
        if depth:
            expected.append(("depth", 1.0))
        expected.append(("clear", offscreen, mask, states, transparent, 1.0 if depth else incoming_depth))
        if restores:
            expected.append(("bind", original))
        assert events == expected, (case, expected, events)
        assert not probe.changes and probe.states == states, (case, probe.changes)
        assert tuple(sample.get("I", raster + offset)[0] for offset in capabilities.values()) == states, case
        assert bound == (original if restores else offscreen) and sample.get("I", context + 0x118) == (bound,), case
        assert sample.get("Q", context + 0xC0) == (int(not restores),) and sample.get("I", names) == (original,), case
        cases += 1

    # The RGBA comparison uses the context cache even when the live driver value differs.
    for (entry, restores), (cached, resets_color) in product(
        ((0xD31D0, False), (0xD1340, True)),
        ((transparent, False), ((-0.0, 0.0, -0.0, 0.0), False), ((0.0, float("nan"), 0.0, 0.0), True)),
    ):
        events.clear()
        clear_color, clear_depth = incoming_color, incoming_depth
        bound = offscreen
        sample.put("Q", context + 0xC0, 1)
        sample.put("I", names, original)
        sample.put("I", context + 0x118, offscreen)
        sample.put("4f", context + 0x204, *cached)
        sample.put("2B", target + 0x40, 1, 0)
        call(entry, target, context)
        expected_color = transparent if resets_color else incoming_color
        expected = [("color", (0, 0, 0, 0))] if resets_color else []
        expected.extend((("depth", 1.0), ("clear", offscreen, 0x4100, probe.states, expected_color, 1.0)))
        if restores:
            expected.append(("bind", original))
        assert events == expected, (hex(entry), cached, events)
        assert (clear_color, clear_depth) == (expected_color, 1.0)
        assert sample.get("16s", context + 0x204) == (struct.pack("<4f", *(transparent if resets_color else cached)),)

    events.clear()
    clear_color, clear_depth = incoming_color, incoming_depth
    for start, end in ((0x8BFC, 0x8C09), (0x8C6B, 0x8C78)):
        sample.cpu.reg_write(UC_X86_REG_RDI, functions)
        sample.execute(start, end)
    assert events == [("clear", bound, 0x4000, probe.states, incoming_color, incoming_depth)] * 2, events
    return cases


def verify_hud_clear_cache(image):
    sample = Sample(image.data, wrapped=False)
    sample.map_pages(image.data, 0xB000, 0xC000, 0x30000, 0xD3000, 0xD7000, 0xD8000, 0xDE000, 0xDF000,
                     0x308000, 0x46E000, 0x46F000, 0x472000, 0x48D000, 0x49E000, 0x4A4000, 0x10C9000)
    sample.stack -= 8  # The HUD caller has already aligned the stack.
    render = sample.stack + 0x1A8
    current, source = render + 0x204, render + 0x218
    gl_table, targets, target = (sample.font + offset for offset in (0x1000, 0x1100, 0x1200))
    reference, holder, bridge = (sample.font + offset for offset in (0x1300, 0x1310, 0x1320))
    java_ref, java_vtable, env_holder, env, jni_table = (
        sample.font + offset for offset in (0x1410, 0x1420, 0x1450, 0x1470, 0x1500)
    )
    matrices, framebuffers, queue_pages = (sample.font + offset for offset in (0x1900, 0x1920, 0x2000))
    bridge_table, profile = 0x472208, 0x49E208
    base = load_base(image)
    assert image.unpack("Q", 0x465210) == (base + profile,)
    sample.put("Q", 0x465210, profile)
    assert sample.get("i", 0x49E224)[0] in (0, 1)  # The capture already resolved the GL driver once.
    for slot, entry in ((0x50, 0x308DC0), (0x58, 0x308EB0)):
        assert image.unpack("Q", bridge_table + slot) == (base + entry,)
        sample.put("Q", bridge_table + slot, entry)

    def stub(address, callback, label=None):
        sample.cpu.mem_write(address, b"\xc3")
        sample.cpu.hook_add(UC_HOOK_CODE, callback, user_data=label, begin=address, end=address)

    # The constructor and teardown also touch matrix queues, texture units and other host state.
    noop = sample.base + 0x1400
    for address in (noop, 0x30C10, 0xD7D00, 0xD7E00, 0xD7EA0, 0xD7EB0, 0xD7ED0, 0xD82D0, 0xD82E0):
        sample.cpu.mem_write(address, b"\x31\xc0\xc3")
    for slot in (0x10, 0x18, 0x20, 0x28, 0x30, 0x38, 0x40, 0x48, 0x60, 0x68, 0x80, 0x88, 0x90, 0x98, 0xA0):
        sample.put("Q", bridge_table + slot, noop)

    def grow_queue(cpu, _address, _size, page_map):
        queue = cpu.reg_read(UC_X86_REG_RCX)
        sample.put("2Q", queue + 8, page_map, page_map + 8)

    stub(0xC130, grow_queue, matrices)
    stub(0xB7C0, grow_queue, framebuffers)
    sample.put("2Q", matrices, queue_pages, queue_pages + 0x1000)
    sample.put("Q", framebuffers, queue_pages + 0x2000)

    sample.put("Q", sample.host_vtable + 0x18, noop)
    sample.put("2i", sample.window + 0xD4, 480, 640)
    sample.put("Q", sample.context + 0x30, reference)
    sample.put("Q", reference, holder)
    sample.put("Q", holder, bridge)
    sample.put("2Q", bridge, bridge_table, env_holder)
    sample.put("Q", bridge + 0x70, java_ref)
    sample.put("Q", java_ref, java_vtable)
    sample.put("Q", env_holder + 0x18, env)
    sample.put("Q", env, jni_table)
    sample.put("Q", 0x4A4E70, gl_table)
    sample.put("Q", 0x48D628, noop)  # The legacy constructor disables three client states.
    sample.put("Q", targets + 0x30, target)
    sample.put("Q", target + 0x10, gl_table)
    offscreen = 71
    sample.put("I", target + 0x2C, offscreen)

    fields = (0x101, 0x102, 0x103, 0x104)
    owner = 0x105
    sample.put("4Q", bridge + 0xA8, *fields)
    events = []
    zero = (0, 0, 0, 0)
    incoming = tuple(map(bits, (0.125, 0.25, 0.5, 0.75)))
    poison = (0xA5A5A5A5,) * 4

    def get_owner(cpu, *_):
        assert cpu.reg_read(UC_X86_REG_RCX) == java_ref
        cpu.reg_write(UC_X86_REG_RAX, owner)

    def float_field(cpu, _address, _size, action):
        assert (cpu.reg_read(UC_X86_REG_RCX), cpu.reg_read(UC_X86_REG_RDX)) == (env, owner)
        field = cpu.reg_read(UC_X86_REG_R8)
        if action == "read":
            value = host_color[field]
            cpu.reg_write(UC_X86_REG_XMM0, value)
        else:
            value = cpu.reg_read(UC_X86_REG_XMM3) & 0xFFFFFFFF
            host_color[field] = value
        events.append((action, field, value))

    def before_color_seed(cpu, *_):
        assert cpu.reg_read(UC_X86_REG_RSI) == render
        events.append(("seed", sample.get("4I", current), sample.get("4I", source)))

    def bind(cpu, *_):
        nonlocal bound
        assert cpu.reg_read(UC_X86_REG_RCX) == 0x8D40  # GL_FRAMEBUFFER
        bound = cpu.reg_read(UC_X86_REG_RDX)
        events.append(("bind", bound))

    def set_color(cpu, *_):
        nonlocal driver_color
        driver_color = tuple(cpu.reg_read(reg) & 0xFFFFFFFF for reg in
                             (UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        events.append(("color", driver_color))

    def set_depth(cpu, *_):
        nonlocal driver_depth
        value = cpu.reg_read(UC_X86_REG_XMM0) & 0xFFFFFFFFFFFFFFFF
        driver_depth, = struct.unpack("<d", struct.pack("<Q", value))
        events.append(("depth", driver_depth))

    def clear(cpu, *_):
        events.append(("clear", bound, cpu.reg_read(UC_X86_REG_RCX), driver_color, driver_depth))

    for offset, pointer, callback, label in (
        (0x10, java_vtable + 0x20, get_owner, None), (0x20, jni_table + 0x330, float_field, "read"),
        (0x30, jni_table + 0x378, float_field, "write"), (0x40, gl_table + 0x90, bind, None),
        (0x50, 0x48D5B0, set_color, None), (0x60, 0x48D5A8, clear, None), (0x70, 0x48D5B8, set_depth, None),
    ):
        address = noop + offset
        sample.put("Q", pointer, address)
        stub(address, callback, label)
    for alias, imported in ((0x48D5B0, 0x10C9020), (0x48D5A8, 0x10C9018), (0x48D5B8, 0x10C9028)):
        assert image.unpack("Q", alias) == image.unpack("Q", imported)
        sample.put("Q", imported, *sample.get("Q", alias))
    sample.cpu.hook_add(UC_HOOK_CODE, before_color_seed, begin=0xDF156, end=0xDF156)

    colors = (
        ("zero", zero, False), ("signed zero", (0x80000000, 0, 0, 0x80000000), False),
        ("finite", tuple(map(bits, (0.75, 0.25, 0.5, 1.0))), True), ("NaN", (0, 0, 0x7FC01234, 0), True),
    )
    cases = 0
    for protocol, (name, color, resets), has_depth in product((15, 54), colors, (False, True)):
        case = (protocol, name, has_depth)
        legacy = protocol == 15
        host_color = dict(zip(fields, color if legacy else incoming, strict=True))
        driver_color, bound = incoming, 0
        driver_depth = 0.375
        sample.put("B", target + 0x40, has_depth)
        events.clear()
        sample.put("i", profile, protocol)
        sample.put("4I", current, *poison)
        # Modern captures can carry any of these source bytes on the dispatcher stack.
        sample.put("4I", source, *(poison if legacy else color))
        sample.cpu.reg_write(UC_X86_REG_RSI, sample.context)
        sample.cpu.reg_write(UC_X86_REG_R8, 0)
        sample.execute(0x8714, 0x8739, count=1000)
        expected = [("read", field, value) for field, value in zip(fields, color, strict=True)] if legacy else []
        expected.append(("seed", zero, color))
        assert events == expected, (case, events, expected)
        assert sample.get("4I", current) == sample.get("4I", source) == color, case

        sample.put("Q", sample.stack + 0x68, targets)
        sample.execute(0x88D9, 0x88F2)
        expected_color = zero if resets else incoming
        expected_cache = zero if resets else color
        expected.append(("bind", offscreen))
        if resets:
            expected.append(("color", zero))
        expected_depth = 1.0 if has_depth else 0.375
        if has_depth:
            expected.append(("depth", 1.0))
        expected.append(("clear", offscreen, 0x4100 if has_depth else 0x4000, expected_color, expected_depth))
        assert events == expected, (case, events, expected)
        assert sample.get("4I", current) == expected_cache and sample.get("4I", source) == color, case

        sample.cpu.reg_write(UC_X86_REG_RDI, render)
        sample.execute(0x8FA9, 0x8FB4, count=1000)
        if legacy:
            expected.extend(("write", field, value) for field, value in zip(fields, expected_cache, strict=True))
        expected.append(("bind", 0))
        assert events == expected and driver_color == expected_color, (case, events, expected)
        assert driver_depth == expected_depth, case
        assert tuple(host_color.values()) == (expected_cache if legacy else incoming), (case, host_color)
        cases += 1
    return cases


def verify_render_proc_table(data):
    assert b"glPolygonMode\0" not in data and b"glFrontFace\0" not in data
    # The render table has one slot per WGL result.
    assert data[0xD3E05:0xD3E0A] == b"\xb9\xd8\x00\x00\x00"
    assert data[0xD3E1A:0xD3E1D] == b"\x48\x89\x35"
    assert 0xD3E21 + struct.unpack_from("<i", data, 0xD3E1D)[0] == 0x4A4E70
    assert data[0x48D700:0x48D708] == data[0x10C9170:0x10C9178]
    for alias, slot in ((0x48D5D0, 0x10C9040), (0x48D638, 0x10C90A8)):
        assert data[alias:alias + 8] == data[slot:slot + 8]
    lookups = []
    for match in re.compile(rb"\xff[\x15\x25]").finditer(data, 0x1000, 0x464A16):
        address = match.start()
        target = address + 6 + struct.unpack_from("<i", data, address + 2)[0]
        if target in (0x48D700, 0x10C9170):
            lookups.append(address)
    constructor_calls = [address for address in lookups if 0xD3E30 <= address < 0xD7C8D]
    # FBO status, two capability probes, and the import trampoline.
    assert set(lookups) - set(constructor_calls) == {0xD11E5, 0xDE840, 0x350E8C, 0x463FE0}
    slots = []
    for address in constructor_calls:
        result = address + 6
        opcode = data[result:result + 3]
        if opcode == b"\x48\x89\x06":
            slots.append(0)
        elif opcode == b"\x48\x89\x46":
            slots.append(data[result + 3])
        else:
            assert opcode == b"\x48\x89\x86", hex(result)
            slots.append(struct.unpack_from("<i", data, result + 3)[0])
    assert len(slots) == 27 and sorted(slots) == list(range(0, 0xD8, 8)), slots

    wrappers = (
        # Buffer and vertex array operations.
        0xD7CC0, 0xD7CE0, 0xD7D20, 0xD7D40, 0xD7D00, 0xD7DC0, 0xD7DE0, 0xD7E00,
        0xD7D60, 0xD7D70, 0xD7D80, 0xD7E10,
        # Texture selection, program selection and indexed geometry draws.
        0xD7EB0, 0xD7EA0, 0xD7E30, 0xD7E60,
        # Framebuffer and renderbuffer operations.
        0xD8040, 0xD8060, 0xD8080, 0xD80A0, 0xD8120, 0xD8170, 0xD8190, 0xD81B0,
        0xD8200, 0xD81D0, 0xD8150,
    )
    sample = HudSample(data)
    table = sample.heap
    sample.put("Q", 0x4A4E70, table)
    calls = []
    for slot, wrapper in zip(range(0, 0xD8, 8), wrappers, strict=True):
        callback = sample.exit + 0x800 + slot * 2
        sample.put("Q", table + slot, callback)
        sample.stub(callback, lambda *_, slot=slot: calls.append(slot))
        sample.put("Q", sample.stack, sample.exit)
        sample.set(UC_X86_REG_RSP, sample.stack)
        sample.cpu.emu_start(wrapper, sample.exit, count=64)
        assert sample.reg(UC_X86_REG_RIP) == sample.exit and calls == [slot], (hex(wrapper), calls)
        calls.clear()


class ColorWriteMaskProbe:
    def __init__(self, sample, host_callbacks, incoming):
        self.sample = sample
        self.cpu = sample.cpu
        self.incoming = self.mask = incoming
        self.calls = []
        self.submissions = []
        for slot, address, callback in (
            (0x48D5D0, host_callbacks, self.write),
            (0x48D638, host_callbacks + 0x10, self.query),
        ):
            sample.put("Q", slot, address)
            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def write(self, cpu, *_):
        self.mask = tuple(cpu.reg_read(reg) & 0xff for reg in
                          (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        self.calls.append(("write", self.mask))

    def query(self, cpu, *_):
        assert cpu.reg_read(UC_X86_REG_RCX) == 0x0C23  # GL_COLOR_WRITEMASK
        cpu.mem_write(cpu.reg_read(UC_X86_REG_RDX), bytes(self.mask))
        self.calls.append(("query", self.mask))

    def watch(self, address, operation):
        self.cpu.hook_add(UC_HOOK_CODE, self.record, user_data=operation, begin=address, end=address)

    def record(self, _cpu, _address, _size, operation):
        self.submissions.append((operation, self.mask))

    def verify(self, **expected_counts):
        assert not self.calls and self.mask == self.incoming, self.calls
        assert all(mask == self.incoming for _, mask in self.submissions), self.submissions
        counts = Counter(operation for operation, _ in self.submissions)
        assert counts == expected_counts, counts

    def verify_forwarders(self, output):
        # Exercise the native wrappers once to check that the probes report changes and queries.
        stack, exit_address = self.sample.stack, self.sample.exit
        for entry, arguments in (
            (0xD8240, ((UC_X86_REG_RDX, 1), (UC_X86_REG_R8, 1), (UC_X86_REG_R9, 1))),
            (0xD82C0, ((UC_X86_REG_RDX, 0x0C23), (UC_X86_REG_R8, output))),
        ):
            self.sample.put("Q", stack, exit_address)
            self.sample.put("B", stack + 0x28, 1)
            self.cpu.reg_write(UC_X86_REG_RSP, stack)
            for register, value in arguments:
                self.cpu.reg_write(register, value)
            self.cpu.emu_start(entry, exit_address, count=16)
            assert self.cpu.reg_read(UC_X86_REG_RIP) == exit_address
        assert self.sample.get("4B", output) == (1, 1, 1, 1)
        assert self.calls == [("write", (1, 1, 1, 1)), ("query", (1, 1, 1, 1))]
        self.calls.clear()
        self.mask = self.incoming


def verify_color_write_mask(data, incoming):
    targets = RenderTargetsSample(data)
    probe = ColorWriteMaskProbe(targets, targets.base + 0x1460, incoming)
    probe.watch(0xD8290, "clear")
    targets.verify_world_clear_scissor(True)
    probe.verify(clear=50)

    version, = targets.get("i", 0x49E208)
    boxes = BoxSample(data, version)
    probe = ColorWriteMaskProbe(boxes, boxes.exit + 0x740, incoming)
    probe.verify_forwarders(boxes.exit + 0x760)
    probe.watch(0x9B9F6, "geometry")
    boxes.verify_raster(data, next(box_cases()))
    probe.verify(geometry=4)

    hud = HudSample(data)
    probe = ColorWriteMaskProbe(hud, hud.exit + 0x740, incoming)
    probe.watch(0xD8290, "clear")
    probe.watch(0xDC210, "rectangles")
    test_main_hud_scissor(data, True, sample=hud)
    probe.verify(clear=1, rectangles=2)

    hud = HudSample(data)
    probe = ColorWriteMaskProbe(hud, hud.exit + 0x740, incoming)
    probe.watch(0xDB790, "layers")
    assert test_present_blend(data, native=hud) == 13
    probe.verify(layers=13)

    for world, draws in ((False, 4), (True, 5)):
        blur = BlurSample(data)
        probe = ColorWriteMaskProbe(blur, blur.exit + 0x740, incoming)
        probe.watch(blur.exit + 0x28, "filter")
        blur.run((96, 64), 2, 1.0, 77, world=world)
        probe.verify(filter=draws)


class WorldDepthFunctionSample(DepthClearSample):
    def __init__(self, image):
        super().__init__(image)
        slot = self.base + 0x48D5F0
        assert self.get("Q", slot) == self.get("Q", self.base + 0x10C9060)  # glDepthFunc
        self.put("Q", slot, self.stop + 0x310)
        self.stub(self.stop + 0x310, self.set_depth_function)

    def stub(self, address, callback):
        if address - self.base != 0xE1580:
            super().stub(address, callback)

    def camera_setup(self, *args):
        stack, = self.registers(UC_X86_REG_RSP)
        super().camera_setup(*args)
        self.put("2I", stack + 0x3D8, self.depth_function, self.host_depth_function)

    def set_depth_function(self):
        self.depth_function, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RSP)
        caller, = self.get("Q", stack)
        self.function_events.append(("write", caller - self.base - 5, self.depth_function))

    def draw_batch(self, *args):
        if self.uploaded:
            render, = self.registers(UC_X86_REG_RDX)
            assert self.get("I", render + 0x198) == (self.depth_function,)
            self.function_events.append(("glyph", self.depth_function))
        super().draw_batch(*args)

    def restore_depth(self):
        function, = self.registers(UC_X86_REG_R8)
        self.function_events.append(("host bridge", function))
        super().restore_depth()

    def clear_depth(self):
        self.function_events.append(("clear", self.depth_function))
        super().clear_depth()

    def verify_depth_functions(self):
        lequal, always = 0x203, 0x207
        host_functions = (0x200, 0x201, lequal)  # NEVER, LESS, LEQUAL
        for host, reach_history, glyphs in product(host_functions, (False, True), (False, True)):
            # The Reach History callback sets ALWAYS before subsequent phase 14 draws.
            carried = always if reach_history else host
            self.host_depth_function, self.depth_function = host, carried
            self.function_events = []
            text, _ = self.check_depth(initial=1, publish=glyphs, capable=glyphs)
            expected = [("glyph", carried)] if glyphs else []
            if carried != lequal:
                expected.append(("write", 0x7E82, lequal))
            expected.extend((("host bridge", lequal), ("clear", lequal)))
            assert text == ("7" if glyphs else "")
            assert self.function_events == expected, (host, reach_history, glyphs, self.function_events)

        # A missing view reference bypasses stage 14 and reaches the terminal clear directly.
        view, = self.get("Q", self.frame + 0x30)
        self.put("Q", self.frame + 0x30, 0)
        for host in host_functions:
            self.host_depth_function = self.depth_function = host
            self.function_events = []
            self.check_depth(initial=1, capable=False)
            assert self.function_events == [("clear", host)], self.function_events
        self.put("Q", self.frame + 0x30, view)


class WorldDepthTestSample(DepthClearSample):
    def __init__(self, image):
        super().__init__(image)
        for index, (slot, callback) in enumerate((
                (0x48D620, lambda: self.change_depth_test(True)),
                (0x48D600, lambda: self.change_depth_test(False)),
                (0x48D590, lambda: None), (0x49EA98, lambda: None))):
            entry = self.stop + 0x330 + 0x10 * index
            self.put("Q", self.base + slot, entry)
            self.stub(entry, callback)

        # Observe the native instanced draw at its GL procedure table boundary.
        gl_table = self.shaders + 0x300
        self.put("Q", self.base + 0x4A4E70, gl_table)
        self.put("Q", gl_table + 0x78, self.stop + 0x370)
        self.stub(self.stop + 0x370, self.submit_glyphs)
        for rva in (0x30DA70, 0xDB660):
            self.stub(self.base + rva, lambda: None)

    def stub(self, address, callback):
        if address - self.base not in (0xE1400, 0xD82D0, 0xD82E0):
            super().stub(address, callback)

    def camera_setup(self, *args):
        stack, = self.registers(UC_X86_REG_RSP)
        super().camera_setup(*args)
        self.render_context = stack + 0x240
        state = self.render_context + 0x130
        self.put("I", state + 0x1C, self.depth_test)
        self.put("I", state + 0x48, self.depth_test)
        self.put("Q", self.matrix_queue, self.matrix_queue + 0x10)
        self.put("16d", self.matrix_queue + 0x10, *self.model_view)
        self.put("Q", self.render_context + 8, self.matrix_queue)
        self.put("2Q", self.render_context + 0x20, 0, 1)

    def change_depth_test(self, enabled):
        capability, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RSP)
        if capability == 0xB71:
            self.depth_test = enabled
            caller, = self.get("Q", stack)
            self.test_events.append(("toggle", caller - self.base - 5, enabled))

    def draw_batch(self, *_):
        font, batch = self.registers(UC_X86_REG_RCX, UC_X86_REG_R8)
        assert font == self.type0
        count, = self.get("Q", batch + 0x20)
        assert count == len(self.uploaded)
        # The synthetic upload supplies one ordinary-text range to the native batch renderer.
        self.put("4Q", batch + 0x30, count, 0, 0, 0)

    def submit_glyphs(self):
        mode, count, index_type, indices, stack = self.registers(
            UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP)
        assert (mode, count, index_type, indices) == (4, 6, 0x1403, 0)
        assert self.get("2I", stack + 0x28) == (len(self.uploaded), 0)
        cached, = self.get("I", self.render_context + 0x178)
        self.drawn.extend(self.uploaded)
        self.test_events.append(("glyph", cached, self.depth_test))

    def restore_depth(self):
        enabled, = self.registers(UC_X86_REG_RDX)
        self.test_events.append(("host bridge", enabled))
        super().restore_depth()

    def clear_depth(self):
        self.test_events.append(("clear", self.depth_test))
        super().clear_depth()

    def check_depth_test(self, incoming, *, capable, publish=False, draws=False, admitted=True):
        self.depth_test = incoming
        self.test_events = []
        text, _ = self.check_depth(initial=1, publish=publish, capable=capable)
        if not admitted:
            expected = [("clear", incoming)]
        else:
            expected = []
            if not incoming:
                expected.append(("toggle", 0x18C6B if capable else 0x7E75, True))
            if draws:
                expected.append(("glyph", True, True))
            expected.extend((("host bridge", 1), ("clear", True)))
        case = (incoming, capable, publish, draws, admitted)
        assert self.test_events == expected, (case, self.test_events)
        assert text == ("7" if draws else "") and bool(self.labels) == publish, case

    def verify_depth_tests(self):
        view, = self.get("Q", self.frame + 0x30)
        self.put("Q", self.frame + 0x30, 0)
        for incoming in (False, True):
            self.check_depth_test(incoming, capable=False, admitted=False)
        self.put("Q", self.frame + 0x30, view)

        # Run the empty batches before publication changes the shared count.
        for incoming, capable in product((False, True), repeat=2):
            self.check_depth_test(incoming, capable=capable)
        for incoming in (False, True):
            self.check_depth_test(incoming, capable=True, publish=True, draws=True)
        for incoming, capable in product((False, True), repeat=2):
            self.check_depth_test(incoming, capable=capable, draws=capable)


class WorldViewportSample(WorldDepthTestSample):
    incoming = (7, 11, 53, 29)
    physical = (0, 0, 96, 64)

    def __init__(self, image):
        super().__init__(image)
        assert image.unpack("Q", 0x48d6f8) == image.unpack("Q", 0x10c9168)  # glViewport
        assert self.get("Q", self.base + 0x465480) == (self.base + 0x9970,)
        assert self.get("Q", self.base + 0x465500) == (self.base + 0x9a40,)
        self.target, modules, callbacks, bucket, self.bindings = (
            self.memory + offset for offset in (0xb700, 0xb730, 0xb760, 0xb7d0, 0xb800)
        )
        first, second, viewport = (self.stop + offset for offset in (0x3d0, 0x3e0, 0x3f0))
        self.put("2Q", bucket, modules, modules + 8)
        self.put("2Q", modules, callbacks, callbacks + 0x48)
        self.put("2Q", self.subscriptions + 0x150, bucket, bucket + 16)
        self.put("Q", callbacks + 0x40, first)
        self.put("Q", callbacks + 0x88, second)
        self.put("2i", self.target + 0x18, *self.physical[2:])
        self.put("I", self.target + 0x2c, 70)
        for entry, callback in ((first, self.first_module), (second, self.second_module)):
            self.cpu.mem_write(entry, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=entry, end=entry)
        self.put("Q", self.base + 0x48d6f8, viewport)
        self.stub(viewport, self.set_viewport)
        after_viewport = self.base + 0xd25f9
        self.cpu.hook_add(UC_HOOK_CODE, self.finish_composite, begin=after_viewport, end=after_viewport)
        self.other_stage14 = True
        self.enabled(True)

    def camera_setup(self, *args):
        super().camera_setup(*args)
        self.put("4i", self.render_context + 0xcc, *self.initial_cache)
        self.put("2Q", self.render_context + 0xa0, self.bindings, self.bindings + 8)
        self.put("Q", self.bindings, self.bindings + 0x10)
        self.put("Q", self.render_context + 0xc0, 0)
        self.put("I", self.render_context + 0x118, 0)

    def record_viewport(self, event):
        self.viewports.append((event, self.live_viewport, self.get("4i", self.render_context + 0xcc)))

    def set_viewport(self):
        self.live_viewport = tuple(self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        self.viewports.append(("glViewport", self.live_viewport))

    def first_module(self, *_):
        self.record_viewport("first module")
        if self.route == "bind":
            # Use the constructor's bind with its viewport flag set to one.
            self.result(UC_X86_REG_RCX, self.target)
            self.result(UC_X86_REG_RDX, self.render_context)
            self.result(UC_X86_REG_R8, 1)
            self.result(UC_X86_REG_RIP, self.base + 0xd1210)
        elif self.route == "composite":
            self.saved_registers = {
                register: next(self.registers(register)) for register in (
                    UC_X86_REG_RBX, UC_X86_REG_RBP, UC_X86_REG_RSI, UC_X86_REG_RDI, UC_X86_REG_R14, UC_X86_REG_RSP,
                )
            }
            self.result(UC_X86_REG_RCX, self.target)
            self.result(UC_X86_REG_RDX, 0)
            self.result(UC_X86_REG_R8, self.render_context)
            self.result(UC_X86_REG_R9, self.physical[2])
            self.put("I", self.saved_registers[UC_X86_REG_RSP] + 0x28, self.physical[3])
            self.result(UC_X86_REG_RIP, self.base + 0xd2570)

    def second_module(self, *_):
        self.record_viewport("second module")

    def finish_composite(self, *_):
        # Resume the dispatcher once the original composite has completed its viewport setup.
        for register, value in self.saved_registers.items():
            self.result(register, value)
        stack = self.saved_registers[UC_X86_REG_RSP]
        self.result(UC_X86_REG_RSP, stack + 8)
        self.result(UC_X86_REG_RIP, self.get("Q", stack)[0])

    def submit_glyphs(self):
        self.record_viewport("glyph")
        assert self.get("I", self.render_context + 0x178) == (self.depth_test,)
        super().submit_glyphs()

    def restore_depth(self):
        self.record_viewport("host bridge")
        super().restore_depth()

    def clear_depth(self):
        if self.missing_view:
            self.viewports.append(("terminal clear", self.live_viewport))
        else:
            self.record_viewport("terminal clear")
        super().clear_depth()

    def verify_viewport(self, route, capable, missing_view, *, synthetic_cache=False):
        self.route, self.missing_view = route, missing_view
        self.initial_cache = self.incoming if synthetic_cache else self.physical
        self.live_viewport = self.incoming
        self.viewports, self.test_events = [], []
        self.depth_test = True
        if missing_view:
            self.put("Q", self.frame + 0x30, 0)
        text, _ = self.check_depth(publish=capable, initial=1, capable=capable)
        assert text == ("7" if capable and not missing_view else "")
        if missing_view:
            expected = [("terminal clear", self.incoming)]
        else:
            expected = [("first module", self.incoming, self.initial_cache)]
            live, cached = self.incoming, self.initial_cache
            if route == "bind" or (route == "composite" and cached != self.physical):
                live = self.physical
                expected.append(("glViewport", live))
            if route == "composite":
                cached = self.physical
            expected.append(("second module", live, cached))
            if capable:
                expected.append(("glyph", live, cached))
            expected.extend((("host bridge", live, cached), ("terminal clear", live, cached)))
        assert self.viewports == expected, (route, capable, missing_view, self.viewports)


class WorldFramebufferSample(WorldViewportSample):
    ambient = (17, 19)
    private = 70
    transparent = (0.0, 0.0, 0.0, 0.0)
    incoming_clear_values = ((0.125, 0.25, 0.5, 0.75), 0.375)
    incoming_depth = (False, 0x204, 0)  # GL_GREATER
    terminal_depth = (True, 0x203, 1)  # GL_LEQUAL
    depth_fields = (0x1e0, 0x150, 0x158)
    depth_object, depth_enable_object = 6, 7

    def __init__(self, image):
        super().__init__(image)
        self.query_frame, window, self.query_render = (self.memory + offset for offset in (0xb900, 0xb940, 0xba00))
        self.put("Q", self.query_frame + 8, window)
        self.put("Q", window, self.client)
        self.put("Q", self.bridge + 0x238, 0x238)
        self.put("Q", self.bridge + 0x248, 0x248)
        self.put("Q", self.bridge + 0x2a0, 1)
        self.put("Q", self.bridge + 0x2b0, 1)
        self.fields[0x238] = 5
        self.stub(self.base + 0x265f60, self.query_legacy_capability)
        self.profile, = self.get("Q", self.base + 0x465210)
        self.protocol, = self.get("i", self.profile)
        assert self.get("B", self.profile + 0xc) == (0,)
        assert self.get("Q", self.base + 0x471d50 + 0x18) == (self.base + 0x262fb0,)
        assert self.get("Q", self.base + 0x471d50 + 0xc0) == (self.base + 0x2645f0,)
        for slot, imported in (
            (0x48d5a8, 0x10c9018), (0x48d620, 0x10c9090),  # glClear, glEnable
            (0x48d600, 0x10c9070), (0x48d5f8, 0x10c9068),  # glDisable, glDepthMask
        ):
            assert image.unpack("Q", slot) == image.unpack("Q", imported)
            self.put("Q", self.base + imported, *self.get("Q", self.base + slot))

        self.put("I", self.target + 0x2c, self.private)
        self.put("B", self.target + 0x40, 1)
        gl_table, = self.get("Q", self.base + 0x4a4e70)
        bind = self.stop + 0x400
        self.put("Q", gl_table + 0x90, bind)
        self.stub(bind, self.bind_framebuffer)
        bridge, = self.get("Q", self.frame + 0x50)
        renderer, = self.get("Q", bridge)
        vtable, = self.get("Q", renderer)
        self.bind_host_depth(renderer, vtable)
        self.put("Q", vtable + 0x48, self.stop + 0x470)
        self.stub(self.stop + 0x470, self.restore_cull)
        for offset, slot, imported, callback in (
            (0x410, 0x48d5b8, 0x10c9028, self.set_clear_depth),
            (0x450, 0x48d5b0, 0x10c9020, self.set_clear_color),
            (0x460, 0x48d5f0, 0x10c9060, self.set_depth_function),
        ):
            assert image.unpack("Q", slot) == image.unpack("Q", imported)
            entry = self.stop + offset
            self.put("Q", self.base + slot, entry)
            self.put("Q", self.base + imported, entry)
            self.stub(entry, callback)
        for index, (name, slot, imported) in enumerate((
            ("function", 0x48d6c0, 0x10c9130),
            ("write mask", 0x48d6c8, 0x10c9138),
            ("operation", 0x48d6d0, 0x10c9140),
        )):
            assert image.unpack("Q", slot) == image.unpack("Q", imported)
            entry = self.stop + 0x420 + index * 0x10
            self.put("Q", self.base + slot, entry)
            self.put("Q", self.base + imported, entry)
            self.stub(entry, lambda name=name: self.stencil_events.append(("write", name)))
        self.cpu.hook_add(UC_HOOK_CODE, self.resume_world, begin=self.base + 0x7036, end=self.base + 0x7036)

    def stub(self, address, callback):
        if address - self.base not in (0xd8080, 0xe1580):
            super().stub(address, callback)

    def bind_host_depth(self, renderer, vtable):
        read, write = self.get("2Q", self.base + 0x472238)
        assert (read, write) == (self.base + 0x308a60, self.base + 0x308b70)
        self.put("2Q", vtable + 0x30, read, write)
        self.cpu.hook_add(UC_HOOK_CODE, self.record_host_depth, begin=write, end=write)
        wrapper, getter_table = self.memory + 0xbc80, self.memory + 0xbcc0
        self.put("Q", wrapper, getter_table)
        self.put("Q", getter_table + 0x20, self.stop + 0x480)
        self.stub(self.stop + 0x480, lambda: self.result(UC_X86_REG_RAX, self.depth_object))
        self.put("Q", renderer + 8, self.bridge)
        self.put("Q", renderer + 0x138, wrapper)
        for field in (0x148, *self.depth_fields):
            self.put("Q", renderer + field, field)
        for offset, slot, callback in (
            (0x490, 0x300, self.get_depth_field),  # GetBooleanField
            (0x4a0, 0x348, self.set_depth_field),  # SetBooleanField
            (0x4b0, 0x368, lambda: self.set_depth_field(integer=True)),  # SetIntField
        ):
            self.put("Q", self.jni_table + slot, self.stop + offset)
            self.stub(self.stop + offset, callback)

    def get_object(self):
        target, field = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8)
        if field == 0x148:
            jni, = self.registers(UC_X86_REG_RCX)
            assert (jni, target) == (self.jni, self.depth_object)
            self.result(UC_X86_REG_RAX, self.depth_enable_object)
        else:
            super().get_object()

    def depth_field_target(self, integer):
        jni, target, field = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        assert jni == self.jni and field in self.depth_fields
        assert integer == (field == 0x150)
        assert target == (self.depth_enable_object if field == 0x1e0 else self.depth_object)
        return field

    def get_depth_field(self, *, integer=False):
        self.result(UC_X86_REG_RAX, self.host_depth_fields[self.depth_field_target(integer)])

    def set_depth_field(self, *, integer=False):
        field = self.depth_field_target(integer)
        value, = self.registers(UC_X86_REG_R9)
        value &= 0xffffffff if integer else 0xff
        self.host_depth_fields[field] = value
        self.host_depth_writes.append((field, value))

    def query_legacy_capability(self):
        self.host_queries.append("available")
        self.result(UC_X86_REG_RAX, self.host_available)

    def get_tick(self):
        target, field = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8)
        if field == 0x248:
            assert target == self.fields[0x238]
            self.host_queries.append("name")
            self.result(UC_X86_REG_RAX, self.reported_framebuffer & 0xffffffff)
        elif field == 0x150:
            self.get_depth_field(integer=True)
        else:
            super().get_tick()

    def resolve_host_depth(self, cached):
        # Run the original entry read and cache copy before seeding the prepared camera.
        self.host_depth_fields = dict(zip(self.depth_fields, cached, strict=True))
        self.host_depth_writes = []
        state = self.query_render + 0x130
        self.cpu.mem_write(state, b"\xff" * 0x72)
        for register, value in (
            (UC_X86_REG_RSP, self.stack), (UC_X86_REG_RAX, self.protocol), (UC_X86_REG_R15, self.profile),
            (UC_X86_REG_R14, self.frame + 0x50), (UC_X86_REG_RSI, state),
        ):
            self.result(register, value)
        self.cpu.emu_start(self.base + 0xdf26e, self.base + 0xdf2a1, count=256)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + 0xdf2a1
        assert self.cached_depth_state(self.query_render) == cached
        assert not self.host_depth_writes

    def resolve_host_framebuffer(self, reported, available):
        self.reported_framebuffer, self.host_available = reported, available
        self.host_queries = []
        self.read_fields.clear()
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RDI, self.query_frame),
                                (UC_X86_REG_RSI, self.query_render + 0x130)):
            self.result(register, value)
        self.cpu.emu_start(self.base + 0xdf467, self.base + 0xdf4c3, count=256)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + 0xdf4c3
        reads_name = self.protocol > 30 or available
        assert self.read_fields == ([0x238] if reads_name else [])
        assert self.host_queries == (["available"] if self.protocol <= 30 else []) + (["name"] if reads_name else [])

        self.result(UC_X86_REG_R15, self.profile)
        self.result(UC_X86_REG_RSI, self.query_render)
        self.cpu.emu_start(self.base + 0xdf09f, self.base + 0xdf0c5, count=16)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + 0xdf0c5
        cached = max(0, reported) if reads_name else 0
        assert self.get("I", self.query_render + 0x118) == (cached,)
        assert self.live_framebuffers == self.ambient and not self.handoff_events
        return cached

    def camera_setup(self, *args):
        super().camera_setup(*args)
        self.put("I", self.render_context + 0x118, self.cached_framebuffer)
        self.put("I", self.render_context + 0x238, self.cached_framebuffer)
        self.put("I", self.render_context + 0x150, self.cached_cull)
        self.put("I", self.render_context + 0x17c, self.cached_cull)
        self.put("I", self.render_context + 0x184, self.stencil_enabled)
        for offset, fmt in ((0x14c, "I"), (0x178, "I"), (0x198, "2I"), (0x1a0, "2B")):
            self.put(fmt, self.render_context + offset, *self.get(fmt, self.query_render + offset))
        self.put("4f", self.render_context + 0x204, *self.cached_clear_color)
        for register, value in zip((UC_X86_REG_RBP, UC_X86_REG_R14), self.size):
            self.result(register, value)
        self.result(UC_X86_REG_RIP, self.base + 0x7023)

    def resume_world(self, *_):
        self.result(UC_X86_REG_RIP, self.base + 0x7a2d)

    def record_framebuffer(self, event):
        cached, = self.get("I", self.render_context + 0x118)
        self.handoff_events.append((event, self.live_framebuffers, cached))

    def cached_depth_state(self, render):
        enabled, = self.get("I", render + 0x178)
        function, mask = self.get("I4xB", render + 0x198)
        return enabled, function, mask

    def live_depth_state(self):
        return self.depth_test, self.depth_function, self.depth_write

    def first_module(self, *_):
        self.record_framebuffer("first module")
        self.handoff_events.append(("entry depth", self.cached_depth_state(self.render_context),
                                    self.live_depth_state()))
        if self.private_pass:
            self.result(UC_X86_REG_RCX, self.target)
            self.result(UC_X86_REG_RDX, self.render_context)
            self.result(UC_X86_REG_RIP, self.base + 0xd31d0)

    def second_module(self, *_):
        self.record_framebuffer("second module")
        if self.private_pass:
            self.result(UC_X86_REG_RDX, self.render_context)
            self.result(UC_X86_REG_RIP, self.base + 0xd1560)

    def bind_framebuffer(self):
        target, name, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RSP)
        assert target == 0x8d40  # GL_FRAMEBUFFER changes read and draw together.
        self.live_framebuffers = (name, name)
        event = "bind main" if self.get("Q", stack) == (self.base + 0xdfabe,) else "bind"
        self.handoff_events.append((event, name))

    def change_depth_test(self, enabled):
        capability, = self.registers(UC_X86_REG_RCX)
        if capability == 0xb90:
            self.stencil_enabled = enabled
            self.stencil_events.append(("toggle", enabled))
        elif capability == 0xb44:
            self.cull_enabled = enabled
            self.record_state_write("cull test", enabled)
        else:
            super().change_depth_test(enabled)
            if capability == 0xb71:
                self.record_state_write("depth test", enabled)

    def submit_glyphs(self):
        self.record_framebuffer("glyph")
        self.handoff_events.append(("glyph depth", self.cached_depth_state(self.render_context),
                                    self.live_depth_state()))
        assert self.get("I", self.render_context + 0x184) == (self.stencil_enabled,)
        self.stencil_events.append(("glyph", self.stencil_enabled))
        WorldDepthTestSample.submit_glyphs(self)

    def record_host_depth(self, *_):
        enabled, function, mask, stack = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP)
        assert self.get("Q", stack) == (self.base + 0xdf9c3,)
        self.handoff_events.append(("host depth", enabled, function, mask & 0xff, self.live_depth_state()))
        self.clear_value_events.append(("host state sync", self.clear_values))

    def restore_cull(self):
        enabled, stack = self.registers(UC_X86_REG_RDX, UC_X86_REG_RSP)
        assert self.get("Q", stack) == (self.base + 0xdf9db,)
        self.handoff_events.append(("host cull", enabled))

    def record_state_write(self, event, value):
        stack, = self.registers(UC_X86_REG_RSP)
        caller, = self.get("Q", stack)
        self.handoff_events.append((event, caller - self.base - 5, value))

    def set_depth_function(self):
        self.depth_function, = self.registers(UC_X86_REG_RCX)
        self.record_state_write("depth function", self.depth_function)

    def write_depth(self):
        super().write_depth()
        self.record_state_write("depth mask", self.depth_write)

    def set_clear_color(self):
        channels = self.registers(UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3)
        color = struct.unpack("<4f", struct.pack("<4I", *(channel & 0xffffffff for channel in channels)))
        self.clear_values = (color, self.clear_values[1])
        self.clear_value_events.append(("color", color))

    def set_clear_depth(self):
        value, = self.registers(UC_X86_REG_XMM0)
        depth, = struct.unpack("<d", struct.pack("<Q", value & 0xffffffffffffffff))
        self.clear_values = (self.clear_values[0], depth)
        self.clear_value_events.append(("depth", depth))

    def clear_depth(self):
        mask, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RSP)
        raster = (self.cull_enabled, *self.live_depth_state())
        self.handoff_events.append(("clear", mask, self.live_framebuffers, raster))
        self.stencil_events.append(("clear", mask, self.stencil_enabled))
        self.clear_value_events.append(("clear", mask, self.clear_values))
        if self.get("Q", stack) == (self.base + 0x2e0e2,):
            WorldDepthTestSample.clear_depth(self)
        else:
            assert self.private_pass and mask == 0x4100

    def verify_framebuffer_handoff(self, reported, available, *, private_pass=False, size=(96, 64),
                                   missing_view=False, stencil_enabled=False, cached_clear_color=None, capable=True,
                                   cached_cull=False, cached_depth=None, live_depth=incoming_depth, glyph_batch=True):
        self.initial_cache = (0, 0, *size)
        self.size, self.private_pass = size, private_pass
        self.handoff_events, self.test_events = [], []
        self.clear_values, self.clear_value_events = self.incoming_clear_values, []
        self.cached_clear_color = self.clear_values[0] if cached_clear_color is None else cached_clear_color
        self.live_framebuffers = self.ambient
        self.depth_test, self.depth_function, initial_mask = live_depth
        self.cull_enabled = False
        self.cached_cull = cached_cull
        self.stencil_enabled, self.stencil_events = stencil_enabled, []
        self.cached_framebuffer = cached = self.resolve_host_framebuffer(reported, available)
        cached_depth = live_depth if cached_depth is None else cached_depth
        self.resolve_host_depth(cached_depth)
        view, = self.get("Q", self.frame + 0x30)
        if missing_view:
            self.put("Q", self.frame + 0x30, 0)
        assert self.get("B", self.base + 0x49eb10) == (0,)
        admitted = min(size) >= 5 and not missing_view
        text, _ = self.check_depth(initial=initial_mask, publish=admitted and glyph_batch, capable=capable)
        glyphs = admitted and capable and glyph_batch
        assert text == ("7" if glyphs else "")
        self.put("Q", self.frame + 0x30, view)
        private = (self.private, self.private)
        main = (cached, cached)
        expected = []
        raster = (False, *live_depth)
        depth_writes = []
        if admitted:
            expected.append(("first module", self.ambient, cached))
            expected.append(("entry depth", cached_depth, live_depth))
            if private_pass:
                expected.extend((("bind", self.private), ("clear", 0x4100, private, raster),
                                 ("second module", private, self.private), ("bind", cached)))
            else:
                expected.append(("second module", self.ambient, cached))
            enabled, function, mask = cached_depth
            live_enabled, live_function, live_mask = live_depth
            if capable and not enabled:
                expected.append(("depth test", 0x18c6b, True))
                live_enabled = True
            if glyphs:
                if not cached_cull:
                    expected.append(("cull test", 0x1d2e8, True))
                expected.append(("glyph", main if private_pass else self.ambient, cached))
                expected.append(("glyph depth", (True, function, mask), (live_enabled, live_function, live_mask)))
            else:
                if not cached_cull:
                    expected.append(("cull test", 0x7e65, True))
                if not capable and not enabled:
                    expected.append(("depth test", 0x7e75, True))
                    live_enabled = True
            _, lequal, _ = self.terminal_depth
            if function != lequal:
                expected.append(("depth function", 0x7e82, lequal))
                live_function = lequal
            if not mask:
                expected.append(("depth mask", 0x7e8c, 1))
                live_mask = 1
            terminal_live = (live_enabled, live_function, live_mask)
            expected.extend((("host depth", *self.terminal_depth, terminal_live), ("host cull", 1), ("bind main", cached)))
            raster = (not cached_cull, *terminal_live)
            depth_writes = list(zip(self.depth_fields, self.terminal_depth, strict=True))
        expected.append(("clear", 0x100, main if admitted else self.ambient, raster))
        case = (reported, available, private_pass, size, missing_view, capable, glyph_batch, cached_cull, cached_depth,
                live_depth)
        assert self.handoff_events == expected, (case, expected, self.handoff_events)
        assert self.host_depth_writes == depth_writes, (case, self.host_depth_writes)
        stencil = []
        if admitted:
            if private_pass:
                stencil.append(("clear", 0x4100, stencil_enabled))
            if glyphs:
                stencil.append(("glyph", stencil_enabled))
        stencil.append(("clear", 0x100, stencil_enabled))
        assert self.stencil_events == stencil, (case, stencil_enabled, self.stencil_events)

        clear_values, clear_events = self.incoming_clear_values, []
        if admitted and private_pass:
            color = clear_values[0]
            if self.cached_clear_color != self.transparent:
                color = self.transparent
                clear_events.append(("color", color))
            clear_values = (color, 1.0)
            clear_events.extend((("depth", 1.0), ("clear", 0x4100, clear_values)))
        if admitted:
            clear_events.append(("host state sync", clear_values))
        clear_events.append(("clear", 0x100, clear_values))
        assert self.clear_value_events == clear_events, (case, self.cached_clear_color, self.clear_value_events)
        assert self.clear_values == clear_values, (case, self.clear_values)

    def verify_cached_depth_handoffs(self):
        disabled, greater, read_only = self.incoming_depth
        enabled, lequal, writable = self.terminal_depth
        # Exercise each setter while the other two caches suppress their GL calls.
        for cached, live in (
            ((disabled, lequal, writable), (enabled, greater, read_only)),
            ((enabled, greater, writable), (disabled, lequal, read_only)),
            ((enabled, lequal, read_only), (disabled, greater, writable)),
        ):
            self.verify_framebuffer_handoff(77, True, private_pass=True, cached_depth=cached, live_depth=live)
        # The full mismatch survives both admitted paths and the missing-view gate.
        for capable, missing_view in ((True, False), (False, False), (True, True)):
            self.verify_framebuffer_handoff(77, True, private_pass=True, cached_depth=self.terminal_depth,
                                            capable=capable, missing_view=missing_view)

    def verify_clear_values_across_dispatches(self):
        self.verify_framebuffer_handoff(77, True, private_pass=True)
        self.put("B", self.subscriptions + 0x1d7, 1)
        phase15_entries = []
        # Run the native dispatcher and its terminal clear with an empty phase 15 body.
        self.stub(self.base + 0x7f50, lambda: phase15_entries.append(self.clear_values))
        inherited = (self.transparent, 1.0)

        self.clear_value_events.clear()
        self.draw()
        assert phase15_entries == [inherited], phase15_entries
        assert self.clear_value_events == [("clear", 0x100, inherited)], self.clear_value_events
        assert self.clear_values == inherited
        assert self.get("i", self.base + 0x49eae0) == (2,)

        self.clear_values = self.incoming_clear_values
        self.clear_value_events.clear()
        self.draw()
        assert phase15_entries == [inherited] and not self.clear_value_events
        assert self.clear_values == self.incoming_clear_values
        assert self.get("i", self.base + 0x49eae0) == (2,)


class WorldBlendSample(WorldFramebufferSample):
    blend_fields = (0x1e0, 0x110, 0x118)
    blend_object, blend_enable_object = 8, 9
    straight = (0x302, 0x303)
    premultiplied = (1, 0x303)

    def __init__(self, image):
        super().__init__(image)
        bridge, = self.get("Q", self.frame + 0x50)
        renderer, = self.get("Q", bridge)
        vtable, = self.get("Q", renderer)
        read, write = self.get("2Q", self.base + 0x472228)
        assert (read, write) == (self.base + 0x308840, self.base + 0x308950)
        self.put("2Q", vtable + 0x20, read, write)
        self.cpu.hook_add(UC_HOOK_CODE, self.record_host_blend, begin=write, end=write)
        self.blend_binding = renderer
        wrapper, table = self.memory + 0xbd00, self.memory + 0xbd20
        self.put("Q", renderer + 0xf8, wrapper)
        self.put("Q", wrapper, table)
        self.put("Q", table + 0x20, self.stop + 0x4c0)
        self.stub(self.stop + 0x4c0, lambda: self.result(UC_X86_REG_RAX, self.blend_object))
        self.put("Q", self.query_frame + 0x30, self.frame + 0x50)
        assert image.unpack("Q", 0x48d5a0) == image.unpack("Q", 0x10c9010)  # glBlendFunc
        self.put("Q", self.base + 0x48d5a0, self.stop + 0x4d0)
        self.stub(self.stop + 0x4d0, self.set_blend_factors)

    def stub(self, address, callback):
        if address != self.base + 0xe1560:
            super().stub(address, callback)

    def get_object(self):
        target, field = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8)
        if field == 0x108:
            assert target == self.blend_object
            self.result(UC_X86_REG_RAX, self.blend_enable_object)
        else:
            super().get_object()

    def get_depth_field(self, *, integer=False):
        target, field = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8)
        if target == self.blend_enable_object:
            assert not integer and field == self.blend_fields[0]
            self.result(UC_X86_REG_RAX, self.host_blend[field])
        else:
            super().get_depth_field(integer=integer)

    def get_tick(self):
        target, field = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8)
        if target == self.blend_object:
            assert field in self.blend_fields[1:]
            self.result(UC_X86_REG_RAX, self.host_blend[field])
        else:
            super().get_tick()

    def set_depth_field(self, *, integer=False):
        target, field, value = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        if target in (self.blend_object, self.blend_enable_object):
            assert integer == (target == self.blend_object)
            assert field in (self.blend_fields[1:] if integer else self.blend_fields[:1])
            self.blend_events.append(("Java write", field, value & 0xffffffff))
        else:
            super().set_depth_field(integer=integer)

    def resolve_host_depth(self, cached):
        super().resolve_host_depth(cached)
        state = self.query_render + 0x130
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RDI, self.query_frame),
                                (UC_X86_REG_RSI, state)):
            self.result(register, value)
        self.cpu.emu_start(self.base + 0xdf230, self.base + 0xdf26e, count=256)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + 0xdf26e
        assert self.get("i", state + 0x18) == (self.cached_blend_enable,)
        assert self.get("i", state + 0x44) == (self.cached_blend_enable,)
        assert self.get("4i", state + 0x58) == (-1, -1, *self.saved_blend)

    def camera_setup(self, *args):
        super().camera_setup(*args)
        for offset, fmt in ((0x148, "i"), (0x174, "i"), (0x188, "4i")):
            self.put(fmt, self.render_context + offset, *self.get(fmt, self.query_render + offset))

    def first_module(self, *args):
        self.blend_events.append(("entry", self.live_blend_enabled, self.live_blend_factors))
        assert self.get("i", self.render_context + 0x174) == (self.cached_blend_enable,)
        assert self.get("4i", self.render_context + 0x188) == (-1, -1, *self.saved_blend)
        super().first_module(*args)

    def record_host_blend(self, *_):
        enabled, source, destination, stack = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9,
                                                             UC_X86_REG_RSP)
        assert self.get("Q", stack) == (self.base + 0xdf99f,)
        self.blend_events.append(("publish", enabled, source, destination))

    def record_host_depth(self, *args):
        self.blend_events.append("publish depth")
        super().record_host_depth(*args)

    def change_depth_test(self, enabled):
        capability, = self.registers(UC_X86_REG_RCX)
        if capability == 0xbe2:
            self.live_blend_enabled = enabled
            self.blend_events.append(("GL_BLEND", enabled))
        else:
            super().change_depth_test(enabled)

    def set_blend_factors(self):
        self.live_blend_factors = tuple(self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX))
        self.blend_events.append(("glBlendFunc", *self.live_blend_factors))

    def clear_depth(self):
        self.blend_events.append(("clear", self.live_blend_enabled, self.live_blend_factors))
        super().clear_depth()

    def verify(self, cached_enabled, live_enabled, *, glyphs, empty_batch=False, missing_view=False, missing_field=0):
        self.host_blend = dict(zip(self.blend_fields, (cached_enabled, *self.straight), strict=True))
        for field in (0x108, *self.blend_fields):
            self.put("Q", self.blend_binding + field, 0 if field == missing_field else field)
        self.cached_blend_enable = cached_enabled if missing_field != 0x108 else 0
        self.saved_blend = tuple(self.host_blend[field] if field != missing_field else 0
                                 for field in self.blend_fields[1:])
        self.live_blend_enabled, self.live_blend_factors = live_enabled, self.straight
        self.blend_events = []
        self.verify_framebuffer_handoff(77, True, capable=glyphs or empty_batch, glyph_batch=not empty_batch,
                                        missing_view=missing_view)
        expected = []
        state = self.cached_blend_enable
        if not missing_view:
            expected.append(("entry", live_enabled, self.straight))
            if glyphs:
                if not state:
                    expected.append(("GL_BLEND", True))
                    live_enabled = True
                expected.append(("glBlendFunc", *self.premultiplied))
                state = 1
            expected.extend((("glBlendFunc", *self.straight), ("publish", state, *self.straight)))
            values = zip(self.blend_fields, (state, *self.straight), strict=True)
            expected.extend(("Java write", field, value) for field, value in values
                            if field != missing_field and (field != 0x1e0 or missing_field != 0x108))
            expected.append("publish depth")
        expected.append(("clear", live_enabled, self.straight))
        assert self.blend_events == expected

        self.blend_events.clear()
        for _ in range(2):
            self.call(0xe1560, self.query_render + 0x130, *self.straight)
        assert self.blend_events == [("glBlendFunc", *self.straight)]


def verify_world_texture_mapping(image, sample):
    for rva, name in (
        (0x10babf3, "field_179158_b"), (0x101cdaf, "lightingState"), (0x10bac0c, "b"),
        (0x10ba7f5, "field_179201_b"), (0x101cb2f, "currentState"), (0x10ba816, "b"),
        (0x10ba6eb, "field_179174_p"), (0x101cab8, "textureState"), (0x10ba70a, "p"),
        (0x10ba5a8, "field_179060_a"), (0x101c9f8, "texture2DState"), (0x10ba5c1, "a"),
        (0x10ba612, "field_179059_b"), (0x101ca5a, "textureName"), (0x10ba626, "b"),
        (0x10b9de0, "field_179162_o"), (0x101c4e6, "activeTextureUnit"), (0x10b9e02, "o"),
        (0x10b9d8a, "bfl"), (0x10ba693, "[Lbfl$r;"), (0x10ba87d, "Lbfl$c;"),
        (0x10211e4, "TEXTURES"), (0x1023664, "binding"), (0x102a7be, "activeTexture"),
    ):
        assert image.read(rva + 1, 1) == b"\x8d"
        relative, = image.unpack("i", rva + 3)
        expected = name.encode() + b"\0"
        assert image.read(rva + 7 + relative, len(expected)) == expected

    array_key = b"[Lnet/minecraft/client/renderer/GlStateManager$TextureState;"
    class_key = b"net.minecraft.client.renderer.GlStateManager$TextureState"
    array_field, name_field, active_field = b"field_179174_p", b"field_179059_b", b"field_179162_o"
    keys = {array_key, class_key, array_field, name_field, active_field}
    writes = []

    def image_string(address):
        offset = address - sample.base
        return image.data[offset:offset + 128].partition(b"\0")[0] if 0 <= offset < len(image.data) else b""

    def capture_mapping():
        key_pointer, value_pointer = sample.registers(UC_X86_REG_R8, UC_X86_REG_R9)
        key = image_string(sample.get("Q", key_pointer)[0])
        if key in keys:
            writes.append((key, image_string(sample.get("Q", value_pointer)[0])))

    # Forward the original string pointer through key conversion and observe map insertions.
    sample.stub(sample.base + 0x42c758, lambda: None)  # stack probe
    sample.stub(sample.base + 0x3b28f0,
                lambda: sample.result(UC_X86_REG_RAX, sample.cpu.reg_read(UC_X86_REG_RCX)))
    sample.stub(sample.base + 0x421940, capture_mapping)
    modern = sample.protocol == 54
    manager_path = b"com/mojang/blaze3d/platform/GlStateManager"
    manager_class = manager_path.replace(b"/", b".")
    for entry, array_type, name in ((0x3b2d40, b"TextureState", b"binding"), (0x3df4d0, b"l", b"a")):
        writes.clear()
        stack = sample.allocation_end - 8
        sample.put("Q", stack, sample.stop)
        sample.result(UC_X86_REG_RSP, stack)
        sample.result(UC_X86_REG_RCX, sample.owner)
        sample.cpu.emu_start(sample.base + entry, sample.stop, count=300000)
        assert sample.cpu.reg_read(UC_X86_REG_RIP) == sample.stop
        if modern:
            expected = [(array_field, b"TEXTURES"), (array_key, b"[L" + manager_path + b"$" + array_type + b";"),
                        (name_field, name), (class_key, manager_class + b"$l"), (active_field, b"activeTexture")]
            if array_type == b"l":
                expected.append((array_key, b"[L" + manager_path + b"$m;"))
            expected.append((class_key, manager_class + b"$m"))
        else:
            expected = [(active_field, b"activeTextureUnit"), (name_field, b"textureName"),
                        (array_field, b"textureState")] if array_type == b"TextureState" else []
        assert writes == expected


class WorldTextureSample(HudFontSample):
    texture_2d, lighting = 0xde1, 0xb50
    texture_fields = (0x1c8, 0x1d0, 0x1d8, 0x1e0)
    wrapper_slots = (0xd0, 0x188, 0x198, 0x1a8, 0x1b8, 0x18)
    lighting_object, texture_object, texture_enable, manager_class = 16, 32, 48, 64
    bound_names = (11, 22, 33, 44)
    enable_bits = (1, 0, 0, 1)

    def __init__(self, image):
        super().__init__(image)
        self.profile, = self.get("Q", self.base + 0x465210)
        self.protocol, = self.get("i", self.profile)
        self.legacy = 14 <= self.protocol <= 36
        self.state, self.frame, self.renderer, self.jni = (self.memory + offset for offset in
                                                          (0x2500, 0x2700, 0x2900, 0x2b00))
        table, env, renderer_ref, bridge = (self.memory + offset for offset in (0x2b20, 0x3100, 0x3150, 0x3158))
        self.put("Q", self.jni, table)
        self.put("Q", env + 0x18, self.jni)
        self.put("Q", self.frame + 0x30, bridge)
        self.put("Q", bridge, renderer_ref)
        self.put("Q", renderer_ref, self.renderer)
        self.put("Q", self.renderer + 8, env)

        vtable = self.memory + 0x3200
        self.put("Q", self.renderer, vtable)
        for slot, rva in ((0x60, 0x308f90), (0x68, 0x3092e0), (0x80, 0x309660), (0x88, 0x3096c0),
                          (0x90, 0x309720), (0x98, 0x309810)):
            assert image.unpack("Q", 0x472208 + slot) == (self.base + rva,)
            self.put("Q", vtable + slot, self.base + rva)
            address = self.base + rva
            self.cpu.hook_add(UC_HOOK_CODE, lambda _cpu, _pc, _size, slot: self.record_bridge(slot),
                              slot, begin=address, end=address)
        for slot in (0x10, 0x18, 0x20, 0x28, 0x30, 0x38, 0x40, 0x48, 0x50, 0x58, 0xa0):
            address = self.stop + 0x100 + slot
            self.put("Q", vtable + slot, address)
            self.stub(address, lambda slot=slot: self.skip_bridge(slot))

        getter = self.memory + 0x3300
        self.put("Q", getter + 0x20, self.stop + 0x200)
        self.stub(self.stop + 0x200, self.retained_object)
        self.wrappers = tuple(self.memory + 0x3400 + 0x10 * i for i in range(len(self.wrapper_slots)))
        for slot, wrapper in zip(self.wrapper_slots, self.wrappers, strict=True):
            self.put("Q", self.renderer + slot, wrapper)
            self.put("Q", wrapper, getter)
        for index, (slot, callback) in enumerate((
            (0x2f8, self.read_nested), (0x300, lambda: self.read_value("enable")),
            (0x320, lambda: self.read_value("name")), (0x4b0, lambda: self.read_value("active")),
            (0x348, lambda: self.write_value("enable")), (0x368, lambda: self.write_value("name")),
            (0x4f8, lambda: self.write_value("active")), (0xb8, self.release_nested),
        )):
            address = self.stop + 0x210 + index * 0x10
            self.put("Q", table + slot, address)
            self.stub(address, callback)

        window_ref, window, display, display_table = (self.memory + offset for offset in
                                                      (0x3500, 0x3520, 0x3620, 0x3630))
        self.put("Q", self.frame + 8, window_ref)
        self.put("Q", window_ref, window)
        self.window = window
        self.put("Q", window, display)
        self.put("Q", display, display_table)
        self.put("2i", window + 0xd4, 96, 64)
        self.put("Q", display_table + 0x18, self.stop + 0x300)
        self.stub(self.stop + 0x300, lambda: self.result(UC_X86_REG_RAX, 0))

        gl_table = self.memory + 0x3700
        self.put("Q", self.base + 0x4a4e70, gl_table)
        for index, (address, callback) in enumerate((
            (gl_table + 0x60, self.select_unit), (self.base + 0x48d598, self.bind_texture),
            (self.base + 0x48d620, lambda: self.set_capability(True)),
            (self.base + 0x48d600, lambda: self.set_capability(False)),
        )):
            entry = self.stop + 0x310 + index * 0x10
            self.put("Q", address, entry)
            self.stub(entry, callback)

    def record_bridge(self, slot):
        assert self.cpu.reg_read(UC_X86_REG_RCX) == self.renderer
        self.events.append(("bridge", slot))

    def skip_bridge(self, slot):
        self.record_bridge(slot)
        self.result(UC_X86_REG_RAX, 0)

    def retained_object(self):
        wrapper, = self.registers(UC_X86_REG_RCX)
        self.result(UC_X86_REG_RAX, self.get("Q", wrapper + 8)[0])

    def read_nested(self):
        jni, record, field = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        unit = record - self.texture_object
        assert (jni, field) == (self.jni, 0x1c8) and 0 <= unit < 4
        self.events.append(("nested", unit))
        self.result(UC_X86_REG_RAX, 0 if unit == self.missing_nested else self.texture_enable + unit)

    def release_nested(self):
        jni, target = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX)
        assert jni == self.jni and self.texture_enable <= target < self.texture_enable + 4
        self.events.append(("release", target - self.texture_enable))

    def property_key(self, kind):
        jni, target, field = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        assert jni == self.jni
        if kind == "enable":
            assert field == 0x1e0
            if target == self.lighting_object:
                return ("lighting",)
            unit = target - self.texture_enable
        elif kind == "name":
            assert field == 0x1d0
            unit = target - self.texture_object
        else:
            assert (target, field) == (self.manager_class, 0x1d8)
            return ("active",)
        assert 0 <= unit < 4
        return (kind, unit)

    def read_value(self, kind):
        key = self.property_key(kind)
        value = self.host[key]
        self.events.append(("read", *key, value))
        self.result(UC_X86_REG_RAX, value & 0xffffffff)

    def write_value(self, kind):
        key = self.property_key(kind)
        value, = self.registers(UC_X86_REG_R9)
        self.events.append(("write", *key, value & 0xffffffff))

    def select_unit(self):
        selector, = self.registers(UC_X86_REG_RCX)
        self.unit = selector - 0x84c0
        self.events.append(("select", self.unit, self.get("i", self.state + 0xe4)[0]))

    def bind_texture(self):
        target, name = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX)
        assert target == self.texture_2d
        self.events.append(("bind", self.unit, name))

    def set_capability(self, enabled):
        capability, = self.registers(UC_X86_REG_RCX)
        assert capability in (self.texture_2d, self.lighting)
        index, = self.get("i", self.state + 0xe4)
        offset = 0x38 if capability == self.lighting else 0xb0 + 4 * index
        assert self.get("i", self.state + offset) == (int(enabled),)
        self.events.append(("capability", capability, self.unit, enabled))

    def run_fragment(self, start, end, registers, *, count=1500):
        self.result(UC_X86_REG_RSP, self.stack)
        for register, value in registers:
            self.result(register, value)
        self.cpu.emu_start(self.base + start, self.base + end, count=count)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + end

    def prepare_host(self, active, missing_field=0, missing_record=-1, missing_nested=-1):
        self.events, self.unit, self.missing_nested = [], 7, missing_nested
        self.host = {("active",): active, ("lighting",): 1}
        for unit, (bit, name) in enumerate(zip(self.enable_bits, self.bound_names, strict=True)):
            self.host["enable", unit], self.host["name", unit] = bit, name
        for field in self.texture_fields:
            self.put("Q", self.renderer + field, field if field != missing_field else 0)
        objects = (self.lighting_object, *(self.texture_object + i for i in range(4)), self.manager_class)
        missing_wrapper = self.wrappers[missing_record + 1] if missing_record >= 0 else 0
        for wrapper, target in zip(self.wrappers, objects, strict=True):
            self.put("Q", wrapper + 8, 0 if wrapper == missing_wrapper else target)

    def verify(self, active, *, missing_field=0, missing_record=-1, missing_nested=-1, invalid_terminal=False):
        self.prepare_host(active, missing_field, missing_record, missing_nested)
        self.cpu.mem_write(self.state, b"\xcc" * 0x110)
        self.call(0xdf1d0, self.state, self.frame)
        expected = [("bridge", 0x20), ("bridge", 0x30)]
        names, bits = [0] * 4, [0] * 4
        lighting = -1
        if self.legacy:
            expected.extend((("bridge", 0x10), ("bridge", 0x80)))
            lighting = int(missing_field != 0x1e0)
            if lighting:
                expected.append(("read", "lighting", 1))
        expected.extend((("bridge", 0x40), ("bridge", 0x60)))
        for unit in range(4):
            if unit == missing_record:
                continue
            if self.legacy and missing_field != 0x1c8:
                expected.append(("nested", unit))
                if unit != missing_nested:
                    if missing_field != 0x1e0:
                        bits[unit] = self.enable_bits[unit]
                        expected.append(("read", "enable", unit, bits[unit]))
                    expected.append(("release", unit))
            if missing_field != 0x1d0:
                names[unit] = self.bound_names[unit]
                expected.append(("read", "name", unit, names[unit]))
        expected.append(("bridge", 0x90))
        if missing_field == 0x1d8:
            active = 0
        else:
            expected.append(("read", "active", active))
        if self.legacy:
            expected.append(("bridge", 0x50))
        expected.append(("bridge", 0xa0))
        assert self.events == expected + [("select", 4, active)]
        assert self.get("i", self.state + 0x38) == (lighting,)
        assert self.get("8i", self.state + 0x90) == (*names, 0, 0, 0, 0)
        assert self.get("8i", self.state + 0xb0) == (*bits, 0, 0, 0, 0)
        assert self.get("i", self.state + 0xd0) == (active,)
        assert self.get("i", self.state + 0xe4) == (4,)
        fallback = bits[active if 0 <= active < 4 else 0] if self.legacy else -1
        assert self.get("i", self.state + 4) == self.get("i", self.state + 0x30) == (fallback,)

        self.events.clear()
        for _ in range(2):
            self.call(0xe1400, self.state, self.lighting, int(lighting != 1))
        self.run_fragment(0x7e91, 0x7ea1, ((UC_X86_REG_RDI, self.state),))
        legacy_calls = [("capability", self.lighting, 4, lighting != 1), ("capability", self.texture_2d, 4, True)]
        assert self.events == (legacy_calls if self.legacy else [])
        assert self.get("i", self.state + 0xc0) == (int(self.legacy),)
        if invalid_terminal:
            self.put("i", self.state + 0x38, -1)
            self.put("2i", self.state + 0xb8, -1, 2)
            self.put("i", self.state + 0x98, -2)
            bits[2:] = (-1, 2)
            names[2] = 0xfffffffe

        self.events.clear()
        self.run_fragment(0xdf680, 0xdfa75, ((UC_X86_REG_RCX, self.state), (UC_X86_REG_RDX, self.frame)))
        expected = []
        for unit in range(4, 8):
            expected.append(("select", unit, 4))
            if self.legacy and unit == 5:
                expected.append(("capability", self.texture_2d, 5, False))
            expected.append(("bind", unit, 0))
        expected.extend((("select", 0, 0), ("bridge", 0x28), ("bridge", 0x38), ("bridge", 0x48)))
        if self.legacy:
            expected.extend((("bridge", 0x18), ("bridge", 0x88)))
            if not invalid_terminal and missing_field != 0x1e0:
                expected.append(("write", "lighting", 1 - lighting))
            expected.append(("bridge", 0x58))
        expected.append(("bridge", 0x68))
        for unit in (2, 3):
            if unit == missing_record:
                continue
            if self.legacy and bits[unit] in (0, 1) and missing_field != 0x1c8:
                expected.append(("nested", unit))
                if unit != missing_nested:
                    if missing_field != 0x1e0:
                        expected.append(("write", "enable", unit, bits[unit]))
                    expected.append(("release", unit))
            if missing_field != 0x1d0:
                expected.append(("write", "name", unit, names[unit]))
        expected.append(("bridge", 0x98))
        if missing_field != 0x1d8:
            expected.append(("write", "active", 0))
        assert self.events == expected


class WindowTextureSample(WorldTextureSample):
    def __init__(self, image):
        super().__init__(image)
        phases, self.hud, self.config, self.view, self.cache, self.programs = (self.memory + offset for offset in
                                                                             (0x3900, 0x3b00, 0x3c00, 0x4300,
                                                                              0x4500, 0x4700))
        self.put("Q", self.base + 0x49ea48, phases)
        self.listen = phases + 0x1d8
        self.put("Q", self.get("Q", self.base + 0x465688)[0], self.config)
        self.put("i", self.config + 0x6c4, 1)  # Warm presentation without scene effects.
        self.put("B", self.base + 0x4a5068, 0)
        self.put("3q", self.base + 0x49ea68, 0, 0, 0)
        self.put("I", self.base + 0x49c004, 320)
        self.put("f", self.view + 0x108, 1.5)
        self.put("Q", self.cache, self.cache + 0x140)
        self.put("2Q", self.cache + 0x10, self.cache + 0x150, self.cache + 0x160)
        self.put("Q", self.cache + 0x120, self.cache + 0x170)
        self.put("2Q", self.programs, 0, 0)
        for slot in (0x48d628, 0x48d608):  # glDisableClientState, glEnableClientState
            self.put("Q", self.base + slot, self.stop + 0x380)
        self.stub(self.stop + 0x380, lambda: None)
        display, = self.get("Q", self.window)
        display_table, = self.get("Q", display)
        for slot, offset, callback in ((0x148, 0x390, self.live_view), (0xa8, 0x3a0, self.no_screen)):
            self.put("Q", display_table + slot, self.stop + offset)
            self.stub(self.stop + offset, callback)

        for rva, result in ((0xd3440, 1), (0xe8d20, self.hud), (0x30e990, self.cache), (0x30e910, self.programs),
                            (0x30c10, 0), (0x422940, 0)):
            self.stub(self.base + rva, lambda result=result: self.result(UC_X86_REG_RAX, result))
        # Supply warm targets and leave the texture bridges and shared state suffix native.
        for rva in (0xd1340, 0xd8080, 0xe1560, 0xd1640, 0xd1930, 0xd1a60, 0xd7ea0, 0xd7e00, 0xd7d00):
            self.stub(self.base + rva, lambda: None)
        self.stub(self.base + 0xc130, self.grow_queue)
        self.stub(self.base + 0xb7c0, self.grow_queue)
        for rva, event in ((0x8470, "stage"), (0x8734, "capture"), (0x8780, "clock"), (0x8faf, "finish"),
                           (0xdf680, "suffix"), (0x8fbc, "destroy")):
            address = self.base + rva
            self.cpu.hook_add(UC_HOOK_CODE, lambda _cpu, _pc, _size, event: self.events.append(event),
                              event, begin=address, end=address)
        for rva, callback in ((0xdf1d0, self.capture_state), (0xe1400, self.record_request)):
            address = self.base + rva
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def live_view(self):
        output, = self.registers(UC_X86_REG_RCX)
        self.put("2Q", output, self.view if self.has_live_view else 0, 0)

    def no_screen(self):
        output, = self.registers(UC_X86_REG_RCX)
        self.put("2Q", output, 0, 0)

    def grow_queue(self):
        queue, = self.registers(UC_X86_REG_RCX)
        page_map = self.memory + 0x9000 + self.queue_count * 0x2000
        self.queue_count += 1
        self.put("2Q", queue + 8, page_map, page_map + 8)
        self.put("Q", page_map, page_map + 0x1000)

    def capture_state(self, *_):
        self.state, = self.registers(UC_X86_REG_RCX)

    def record_request(self, *_):
        capability, enabled = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8)
        if capability == self.texture_2d:
            self.events.append(("texture request", enabled & 0xff))

    def set_capability(self, enabled):
        capability, = self.registers(UC_X86_REG_RCX)
        if capability in (self.texture_2d, self.lighting):
            super().set_capability(enabled)

    def verify_window(self, physical=(96, 64), *, subscribed=True, live=True, retained=True, history=False, marker=True):
        self.prepare_host(3)
        self.has_live_view, self.queue_count = live, 0
        self.put("B", self.listen, subscribed)
        marker_address = self.base + 0x49ea61
        if marker is not None:
            self.put("B", marker_address, marker)
        marker, = self.get("B", marker_address)
        self.put("2f", self.hud + 0xa8, 2.0, 1.0 if history else -1.0)
        self.put("2i", self.window + 0xd4, *physical[::-1])
        stack = self.stack - 8
        frame = stack + 0x50
        self.cpu.mem_write(frame, bytes(0x68))
        self.put("Q", frame + 8, *self.get("Q", self.frame + 8))
        self.put("Q", frame + 0x10, self.hud)
        retained_ref = self.hud + 0xc0
        self.put("Q", frame + 0x20, retained_ref)
        self.put("Q", frame + 0x30, *self.get("Q", self.frame + 0x30))
        self.put("Q", retained_ref, self.view if retained else 0)
        self.put("f", frame + 0x58, 0.5)
        self.put("I", stack + 0x30, 14)
        self.run_fragment(0x2eb23, 0x2ebe4, ((UC_X86_REG_RSP, stack), (UC_X86_REG_RCX, stack + 0x30),
                                              (UC_X86_REG_RBX, 0), (UC_X86_REG_R14, 0)), count=5000)

        expected = []
        if subscribed and live:
            expected.append("stage")
            if marker and (retained or (self.protocol >= 26 and history)):
                expected.extend(("capture", ("bridge", 0x60), ("bridge", 0x90), ("read", "active", 3), ("select", 4, 3)))
                if min(physical) >= 5:
                    expected.extend(("clock", "finish", "suffix"))
                    for unit in range(4, 8):
                        expected.extend((("select", unit, 4), ("bind", unit, 0)))
                    expected.extend((("select", 0, 0), ("bridge", 0x68)))
                    for unit in (2, 3):
                        if self.legacy:
                            expected.append(("write", "enable", unit, self.enable_bits[unit]))
                        expected.append(("write", "name", unit, self.bound_names[unit]))
                    expected.extend((("bridge", 0x98), ("write", "active", 0)))
                expected.append("destroy")
        bridge_slots = {("bridge", slot) for slot in (0x60, 0x68, 0x90, 0x98)}
        events = [event for event in self.events if isinstance(event, str) or event[0] in (
            "select", "bind", "capability", "texture request") or event in bridge_slots or event[:2] in (
            ("read", "active"), ("write", "name"), ("write", "enable"), ("write", "active"))]
        assert events == expected, (events, expected)

    def verify_marker_lifetime(self):
        # Both captures contain one. Seed zero to exercise the first eligible entry.
        marker = self.base + 0x49ea61
        self.put("B", marker, 0)
        transitions = (
            (False, True, 0),
            (True, False, 1),  # First entry consumes the marker before checking the retained view.
            (True, True, 1),
            (False, True, 1),
            (True, True, 1),
        )
        for subscribed, retained, expected in transitions:
            self.verify_window(subscribed=subscribed, retained=retained, marker=None)
            assert self.get("B", marker) == (expected,), (subscribed, retained)


class WindowLineSample(WindowTextureSample):
    line_smooth = 0xb20

    def __init__(self, image):
        super().__init__(image)
        for call in (0x6fe1, 0x8288, 0x8734):
            opcode, offset = self.get("Bi", self.base + call)
            assert opcode == 0xe8 and call + 5 + offset == 0xde450
        width_entry = self.stop + 0x530
        self.put("Q", self.base + 0x48d668, width_entry)
        self.stub(width_entry, self.set_width)

    def set_width(self):
        raw, = self.registers(UC_X86_REG_XMM0)
        self.width, = struct.unpack("<f", struct.pack("<I", raw & 0xffffffff))
        self.lines.append(("width", self.width))

    def set_capability(self, enabled):
        capability, = self.registers(UC_X86_REG_RCX)
        if capability == self.line_smooth:
            self.smooth = enabled
            self.lines.append(("smooth", enabled))
        else:
            super().set_capability(enabled)

    def begin(self):
        self.prepare_host(3)
        self.lines.clear()
        self.call(0xdf1d0, self.state, self.frame)
        assert self.get("i", self.state + 8) == (-1,)
        assert self.get("i", self.state + 0x34) == (-1,)

    def finish(self, expected):
        self.call(0xdf5a0, self.state - 0x130, self.frame)
        assert self.lines == (expected if self.legacy else []), (self.protocol, self.lines, expected)

    def verify_line_raster(self, incoming_smooth):
        self.lines, self.smooth, self.width = [], incoming_smooth, 2.0
        self.begin()
        for _ in range(2):
            self.run_fragment(0xa0f7a, 0xa0f8a, ((UC_X86_REG_R14, self.state),))
        for _ in range(2):
            self.run_fragment(0xb934f, 0xb935f, ((UC_X86_REG_R12, self.state),))
        self.finish([("smooth", False), ("smooth", True)])
        assert self.smooth == (self.legacy or incoming_smooth)

        # Reused storage remains a fresh phase even if live smoothing is already on.
        self.begin()
        self.run_fragment(0xb934f, 0xb935f, ((UC_X86_REG_R12, self.state),))
        self.finish([("smooth", True)])

        self.begin()
        self.run_fragment(0xb53f0, 0xb540a, ())
        self.run_fragment(0xaa665, 0xaa675, ((UC_X86_REG_R15, self.state),))
        self.run_fragment(0xabfa7, 0xabfb7, ((UC_X86_REG_RSI, self.state),))
        self.finish([("width", 1.0), ("smooth", False), ("smooth", True)])
        assert self.width == (1.0 if self.legacy else 2.0)
        assert self.smooth == (self.legacy or incoming_smooth)


class WorldAlphaSample(WindowTextureSample):
    alpha_fields = (0x1e0, 0x48, 0x50)
    alpha_object, alpha_enable = 80, 81
    incoming = (1, 0x200, bits(0.75))  # GL_NEVER, independent of glyph cutoff.
    glyph_compare = (0x204, bits(0.1))  # GL_GREATER

    def __init__(self, image):
        super().__init__(image)
        vtable, = self.get("Q", self.renderer)
        for slot, rva in ((0x10, 0x308620), (0x18, 0x308730)):
            assert image.unpack("Q", 0x472208 + slot) == (self.base + rva,)
            self.put("Q", vtable + slot, self.base + rva)
        wrapper = self.memory + 0x4800
        self.put("Q", self.renderer + 0x30, wrapper)
        self.put("2Q", wrapper, self.get("Q", self.wrappers[0])[0], self.alpha_object)
        jni_table, = self.get("Q", self.jni)
        for address, entry, run in ((jni_table + 0x330, 0x500, self.read_reference),
                                    (jni_table + 0x378, 0x510, self.write_reference),
                                    (self.base + 0x48d590, 0x520, self.driver_compare)):
            self.put("Q", address, self.stop + entry)
            self.stub(self.stop + entry, run)

    def read_nested(self):
        jni, target, field = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        if target == self.alpha_object:
            assert (jni, field) == (self.jni, 0x40)
            self.result(UC_X86_REG_RAX, self.alpha_enable)
        else:
            super().read_nested()

    def release_nested(self):
        jni, target = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX)
        if target == self.alpha_enable:
            assert jni == self.jni
        else:
            super().release_nested()

    def property_key(self, kind):
        jni, target, field = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        if target not in (self.alpha_object, self.alpha_enable):
            return super().property_key(kind)
        assert jni == self.jni
        assert (target, field, kind) in ((self.alpha_enable, 0x1e0, "enable"),
                                         (self.alpha_object, 0x48, "name"), (self.alpha_object, 0x50, "reference"))
        return ("alpha", field)

    def read_reference(self):
        self.result(UC_X86_REG_XMM0, self.host[self.property_key("reference")])

    def write_reference(self):
        value, = self.registers(UC_X86_REG_XMM3)
        self.events.append(("write", *self.property_key("reference"), value & 0xffffffff))

    def driver_compare(self):
        function, reference = self.registers(UC_X86_REG_RCX, UC_X86_REG_XMM1)
        self.events.append(("compare", function, reference & 0xffffffff))

    def set_capability(self, enabled):
        capability, = self.registers(UC_X86_REG_RCX)
        if capability == 0xbc0:  # GL_ALPHA_TEST
            self.events.append(("alpha test", enabled))
        else:
            super().set_capability(enabled)

    def prepare_alpha(self, missing=0):
        self.prepare_host(3)
        for field, value in zip(self.alpha_fields, self.incoming, strict=True):
            self.host["alpha", field] = value
        for field in (0x40, *self.alpha_fields):
            self.put("Q", self.renderer + field, field if field != missing else 0)

    def alpha_writes(self):
        return [(event[2], event[3]) for event in self.events if event[:2] == ("write", "alpha")]

    def verify_bridge(self):
        output = self.memory + 0x4900
        for missing in (0, 0x40, *self.alpha_fields):
            self.prepare_alpha(missing)
            absent = 0x1e0 if missing == 0x40 else missing
            self.call(0x308620, self.renderer, output, output + 4, output + 8)
            assert self.get("3I", output) == tuple(value if field != absent else 0
                                                  for field, value in zip(self.alpha_fields, self.incoming, strict=True))
            for enabled in (0, 1, -1):
                self.events.clear()
                self.result(UC_X86_REG_XMM3, self.glyph_compare[1])
                self.call(0x308730, self.renderer, enabled & 0xffffffff, self.glyph_compare[0])
                expected = [(field, value) for field, value in zip(self.alpha_fields, (enabled, *self.glyph_compare),
                                                                   strict=True)
                            if field != absent and (field != 0x1e0 or enabled >= 0)]
                assert self.alpha_writes() == expected

    def verify_terminal(self, capable, glyphs):
        self.prepare_alpha()
        batch = self.memory + 0x4a00
        self.put("Q", batch + 0x20, glyphs)
        self.call(0xdf1d0, self.state, self.frame)
        context = self.state - 0x130
        self.put("B", context + 0x12c, capable)
        self.run_fragment(0xdf172, 0xdf1ae, ((UC_X86_REG_RSI, context), (UC_X86_REG_R15, self.profile)))
        submits = capable and glyphs
        if submits:
            # Execute the real stage 17 entry and state changes up to atlas setup.
            self.run_fragment(0x1d2a0, 0x1d345, ((UC_X86_REG_RCX, self.type0), (UC_X86_REG_RDX, context),
                                                  (UC_X86_REG_R8, batch)))
        else:
            self.call(0x1d2a0, self.type0, context, batch)
        self.call(0xdf5a0, context, self.frame)
        events = [event for event in self.events if event[0] in ("alpha test", "compare") or
                  event[:2] == ("write", "alpha")]
        expected = []
        if self.legacy:
            comparison = self.glyph_compare if submits else self.incoming[1:]
            expected.extend((("alpha test", False), ("alpha test", True)))
            if submits:
                expected.append(("compare", *comparison))
            expected.extend(("write", "alpha", field, value)
                            for field, value in zip(self.alpha_fields, (1, *comparison), strict=True))
        assert events == expected


class Phase15Sample(HudFontSample):
    def __init__(self, image):
        super().__init__(image)
        modules = collect(image)
        assert len(modules) == 44
        assert all(15 not in phases for module in modules for _, phases in module.phases)
        assert {module.slots[0x50 // 8] for module in modules} == {0x490e0}
        assert image.read(0x490e0, 1) == b"\xc3"
        assert image.unpack("Q", 0x465518 + 0x30) == (self.base + 0x9b10,)
        (self.version,) = image.unpack("i", 0x49e208)
        self.table = self.base + modules[0].table
        self.window = self.memory + 0x800
        self.frame = self.memory + 0xa00
        self.entity = self.memory + 0xb00
        self.subscriptions = self.memory + 0xd00
        self.bucket = self.subscriptions + 0x1e0
        self.module = self.bucket + 8
        self.programs = self.memory + 0x1100
        self.program = self.memory + 0x1200
        self.matrices = self.memory + 0x1600
        self.host = self.memory + 0x1800
        self.clear = self.stop + 0x100
        self.config = self.memory + 0x2400
        self.put("Q", self.subscriptions + 0x1e0, self.module)
        self.put("Q", self.module, self.table)
        self.put("Q", self.frame, self.window)
        self.put("Q", self.frame + 0x10, self.entity)
        self.put("Q", self.frame + 0x20, self.entity)
        self.put("Q", self.frame + 0x40, self.config)
        self.put("f", self.entity + 0x108, 1.5)
        self.put("2d", self.window + 0xe0, 32.0, 64.0)
        self.put("I", self.callback + 0x20, 0x2c981288)
        self.put("2Q", self.programs, self.programs + 0x10, self.programs + 0x20)
        self.put("Q", self.programs + 0x10, self.program)
        self.put("Q", self.base + 0x4a5070, self.programs)
        config_ref, = self.get("Q", self.base + 0x465688)
        self.put("Q", config_ref, self.config)
        self.put("Q", self.base + 0x49ea48, self.subscriptions)
        self.put("Q", self.base + 0x49ead8, self.callback)
        self.put("Q", self.base + 0x49eb58, self.clear)
        self.put("B", self.base + 0x49eb60, 1)
        self.put("B", self.base + 0x49eb10, 0)
        self.put("Q", self.base + 0x48d5a8, self.clear)
        self.put("3Q", self.host, self.host + 8, self.host + 0x10, self.host + 0x20)
        for slot in (0x18, 0x28, 0x38, 0x48, 0x58, 0x68, 0x88, 0x98):
            address = self.stop + 0x200 + slot
            self.put("Q", self.host + 0x20 + slot, address)
            self.stub(address, lambda slot=slot: self.sync(slot))
        self.stub(self.clear, lambda: self.record("clear", UC_X86_REG_RCX))
        for rva, callback in (
            (0x4228c0, lambda: self.result(UC_X86_REG_RAX, 0)),
            (0xe8d20, lambda: self.result(UC_X86_REG_RAX, self.frame)),
            (0x30e70, lambda: self.events.append("invalidate")), (0x31530, self.prepare_frame),
            (0xde450, self.capture), (0xdb3e0, self.destroy),
            (0xd82d0, lambda: self.record("enable", UC_X86_REG_RDX)),
            (0xd8080, lambda: self.record("bind", UC_X86_REG_RDX, UC_X86_REG_R8)),
        ):
            self.stub(self.base + rva, callback)
        for rva in (0xd7eb0, 0xd7ed0, 0xd82e0, 0xd7ea0, 0xd7e00, 0xd7d00):
            self.stub(self.base + rva, lambda: None)
        for rva, callback in ((0x490e0, self.visit), (0x8427, self.handoff)):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, run=callback: run(),
                              begin=self.base + rva, end=self.base + rva)

    def record(self, name, *registers):
        self.events.append((name, *self.registers(*registers)))

    def sync(self, slot):
        enabled, function, mask = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
        if slot == 0x38:
            self.events.append(("depth", enabled, function, mask & 0xff))
        if slot == 0x48:
            self.events.append(("cull", enabled))

    def prepare_frame(self):
        frame, = self.registers(UC_X86_REG_RCX)
        self.put("Q", frame + 8, self.frame)
        self.put("Q", frame + 0x20, self.frame + 0x30)
        self.put("Q", frame + 0x30, self.host)
        self.put("f", frame + 0x58, 0.25)

    def capture(self):
        context, projection, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_R9, UC_X86_REG_RSP)
        modelview, = self.get("Q", stack + 0x28)
        expected = (1 / 32, 0, 0, 0, 0, -1 / 16, 0, 0, 0, 0, -0.0006664445390924811, 0,
                    -1, 1, -0.9993335604667664, 1)
        assert self.get("16d", projection) == expected
        assert self.get("16d", modelview) == tuple(float(index % 5 == 0) for index in range(16))
        self.cpu.mem_write(context, bytes(0x260))
        self.put("2Q", self.matrices, modelview, projection)
        for queue, index in ((0, 0), (0x30, 1)):
            self.put("Q", context + queue + 8, self.matrices + index * 8)
            self.put("2Q", context + queue + 0x20, 0, 1)
        self.put("2I", context + 0x178, 0, 0)
        self.put("I4xB", context + 0x198, 0x204, 0)
        self.put("I", context + 0x238, 77)
        self.context = context
        self.events.append("capture")

    def check_context(self, event):
        context, = self.registers(UC_X86_REG_RCX)
        assert context == self.context
        assert self.get("f", context + 0x128) == (self.eye_height,)
        assert self.get("4f", context + 0x248) == (64.0, 32.0, *self.physical)
        self.events.append(event)

    def handoff(self):
        self.check_context("handoff")

    def destroy(self):
        self.check_context("destroy")

    def visit(self):
        module, frame, context = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        assert (module, context) == (self.module, self.context)
        assert self.get("Q", frame + 8) == (self.frame,)
        self.events.append("empty virtual callback")

    def verify(self, physical=(96, 64), *, subscribed=True, view=True, history=False, member=False, legacy_mode=False):
        self.events = []
        self.physical = physical
        self.eye_height = 1.25 if self.version >= 26 and history else 1.5
        self.put("2i", self.window + 0xd4, *physical[::-1])
        self.put("2f", self.frame + 0xa8, 2.0, 1.0 if history else -1.0)
        self.put("Q", self.frame + 0x30, self.entity if view else 0)
        self.put("B", self.config + 0x6c1, legacy_mode)
        self.put("B", self.subscriptions + 0x1d7, subscribed)
        self.put("2Q", self.subscriptions + 0x168, self.bucket, self.bucket + 8 * member)
        self.put("2B", self.program + 0x344, 1, 7)
        self.put("Q", self.base + 0x4a4e68, 0)
        self.put("i", self.base + 0x49eae0, 1)
        self.call(0x2de20, self.clear, 0x100)
        admitted = subscribed and (self.version >= 37 or not legacy_mode)
        captured = admitted and (view or self.version >= 26 and history)
        drawable = captured and min(physical) >= 5
        expected = ["invalidate"] if admitted else []
        if captured:
            expected.append("capture")
        if drawable:
            if member:
                expected.append("empty virtual callback")
            expected.append("handoff")
            if self.version <= 36:
                expected.append(("enable", 0xbc0))
            expected.extend((("depth", 0, 0x204, 0), ("cull", 0), ("bind", 0x8d40, 77)))
            frustum, = self.get("Q", self.base + 0x4a4e68)
            assert self.get("2d", frustum + 0x1e0) == (64.0, 32.0)
        if captured:
            expected.append("destroy")
        if admitted:
            expected.extend((("clear", 0x100), "invalidate"))
        assert self.events == expected
        assert self.get("2B", self.program + 0x344) == (0 if drawable else 1, 7)
        self.events.clear()
        self.call(0x2de20, self.clear, 0x100)
        assert not self.events and self.get("i", self.base + 0x49eae0) == (2,)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs="+")
    for path in parser.parse_args().images:
        image = Image(path)
        data = image.data
        for wrapped in (False, True):
            sample = Sample(data, wrapped)
            verify(sample)
            verify_stage4_rebuild(sample)
            verify_stage16_list_width(sample)
            verify_world_size(sample)
            verify_world_viewport_seed(sample, data)
        edge_draws = verify_rounded_list_edge(image)
        targets = RenderTargetsSample(data)
        # Each one-pixel change is within the previous truncated half-size pair.
        for width, height, rebuild in ((4, 9, False), (5, 9, True), (5, 9, False), (640, 480, True),
                                       (641, 480, True), (641, 481, True), (4, 9, False)):
            targets.stage16_targets(width, height, rebuild)
        targets.verify_blur_clear_masks()
        targets.verify_framebuffer_bindings()
        targets.verify_world_layer_viewport()
        targets.verify_deferred_world_clears()
        targets.verify_world_outline_dimensions()
        targets.verify_alpha_test_lifetime()
        targets.verify_blur_work_textures()
        RenderTargetsSample(data).verify_shared_target_rebuild()
        for reach, effect, incoming_write in product((False, True), (0, 1), (0, 1)):
            RenderTargetsSample(data).verify_path_target_access(data, reach, effect, incoming_write)
        for enabled in (False, True):
            RenderTargetsSample(data).verify_stage16_target_scissor(data, enabled)
            RenderTargetsSample(data).verify_world_clear_scissor(enabled)
        for hud_first, depth_write, discard in product((False, True), (0, 1), (False, True)):
            RenderTargetsSample(data).verify_world_terminal_depth(data, hud_first, depth_write, discard)
        WorldDepthFunctionSample(image).verify_depth_functions()
        WorldDepthTestSample(image).verify_depth_tests()
        for route, capable, missing_view in product(("bind", "composite", "unchanged"), (False, True), (False, True)):
            WorldViewportSample(image).verify_viewport(route, capable, missing_view)
        # Exercise the compositor's mismatch branch with a synthetic nonphysical cache.
        for capable in (False, True):
            WorldViewportSample(image).verify_viewport("composite", capable, False, synthetic_cache=True)
        for stencil_enabled in (False, True):
            for (reported, available), private_pass in product(((77, True), (-2, True), (77, False)), (False, True)):
                WorldFramebufferSample(image).verify_framebuffer_handoff(
                    reported, available, private_pass=private_pass, stencil_enabled=stencil_enabled)
            WorldFramebufferSample(image).verify_framebuffer_handoff(77, True, private_pass=True, missing_view=True,
                                                                      stencil_enabled=stencil_enabled)
            for size in ((4, 64), (96, 4)):
                WorldFramebufferSample(image).verify_framebuffer_handoff(77, True, size=size,
                                                                          stencil_enabled=stencil_enabled)
        # A synthetic cache that already contains zero suppresses the color setter even when live GL differs.
        WorldFramebufferSample(image).verify_framebuffer_handoff(77, True, private_pass=True,
                                                                  cached_clear_color=WorldFramebufferSample.transparent)
        WorldFramebufferSample(image).verify_framebuffer_handoff(77, True, private_pass=True,
                                                                  stencil_enabled=True, capable=False)
        # The cached enable bit can already be set while GL_CULL_FACE is still disabled in the driver.
        WorldFramebufferSample(image).verify_framebuffer_handoff(77, True, private_pass=True,
                                                                  stencil_enabled=True, capable=False, cached_cull=True)
        WorldFramebufferSample(image).verify_cached_depth_handoffs()
        WorldFramebufferSample(image).verify_clear_values_across_dispatches()
        for cached, live, glyphs in product((False, True), repeat=3):
            WorldBlendSample(image).verify(cached, live, glyphs=glyphs)
        for cached in (False, True):
            WorldBlendSample(image).verify(cached, not cached, glyphs=False, empty_batch=True)
        for field in (0x108, 0x110, 0x118):
            WorldBlendSample(image).verify(True, False, glyphs=False, missing_field=field)
        WorldBlendSample(image).verify(False, True, glyphs=False, missing_view=True)
        world_texture = WorldTextureSample(image)
        for active in (0, 1, 2, 3, -1, 7):
            world_texture.verify(active)
        for field in world_texture.texture_fields:
            world_texture.verify(3, missing_field=field)
        world_texture.verify(3, missing_record=3)
        world_texture.verify(3, missing_nested=3)
        world_texture.verify(3, invalid_terminal=True)
        verify_world_texture_mapping(image, world_texture)
        window_texture = WindowTextureSample(image)
        for physical in ((5, 5), (4, 37), (37, 4)):
            window_texture.verify_window(physical)
        window_texture.verify_window(subscribed=False)
        window_texture.verify_window(live=False, history=True)
        window_texture.verify_window(retained=False)
        window_texture.verify_window(retained=False, history=True)
        window_texture.verify_window(marker=False)
        window_texture.verify_marker_lifetime()
        window_lines = WindowLineSample(image)
        for incoming_smooth in (False, True):
            window_lines.verify_line_raster(incoming_smooth)
        alpha = WorldAlphaSample(image)
        alpha.verify_bridge()
        for capable, glyphs in product((False, True), repeat=2):
            alpha.verify_terminal(capable, glyphs)
        phase15 = Phase15Sample(image)
        for physical in ((5, 5), (4, 37), (37, 4)):
            phase15.verify(physical)
        phase15.verify(subscribed=False)
        phase15.verify(view=False)
        phase15.verify(view=False, history=True)
        phase15.verify(member=True)
        phase15.verify(legacy_mode=True)
        verify_display_bridge(data)
        verify_trail_outline_host(data)
        clear_capability_cases = verify_target_clear_capabilities(data)
        hud_clear_cache_cases = verify_hud_clear_cache(image)
        verify_render_proc_table(data)
        for mask in ((0, 1, 0, 1), (1, 0, 1, 0)):
            verify_color_write_mask(data, mask)
        print(f"{path}: stage 2 resets, stage 4 independent sizing, shared stage 14/15/16 physical sizes, "
              "signed world gates, rounded list width, target allocation and clears, eight framebuffer bindings, "
              "shared world/HUD alpha callsites and eight alpha lifecycles, five blur work texture frames, "
              "world target viewports, deferred clear ordering, outline dimensions and sixteen JNI queries matched")
        print(f"{path}: cold and reused deferred clears and four model target clears inherited scissor")
        print(f"{path}: {edge_draws} rounded HUD list strip submissions matched")
        print(f"{path}: HUD-only target replacement and sixteen cold or warm Trail/Reach accesses matched")
        print(f"{path}: stage 16 cold and resized target viewports retained absolute scissor and same-size reuse "
              "left both untouched")
        print(f"{path}: depth values and write masks matched across cold and warm HUD and world target clears "
              "and the terminal world clear")
        print(f"{path}: fifteen stage 17 / terminal clear depth comparison traces matched")
        print(f"{path}: eight world depth-test lifecycle and four retained glyph traces matched")
        print(f"{path}: 28 viewport-cache initializations and 14 phase 14/17 handoffs matched")
        print(f"{path}: twenty-one world paths matched terminal depth and cull state and main framebuffer bind ordering")
        print(f"{path}: those paths retained the incoming stencil test and carried live clear values to terminal return")
        print(f"{path}: six cache and live depth mismatches matched native GL calls, JNI fields and terminal clears")
        print(f"{path}: fourteen world blend cache, glyph and terminal Java handoffs matched")
        print(f"{path}: thirteen world lighting, texture cache and physical texture unit handoffs matched")
        print(f"{path}: world texture named and short mapping constructors matched")
        print(f"{path}: eight stage 16 texture ingress and shared suffix traces matched")
        print(f"{path}: five stage 16 first-marker and subscription transitions matched")
        print(f"{path}: legacy line-smooth cache resets and radar line-width handoff matched across reused draw contexts")
        print(f"{path}: five Alpha reads, fifteen Alpha writes and four stage 17 Alpha handoffs matched")
        print(f"{path}: the second clear entered phase 15 with phase 14 clear values and the third skipped dispatch")
        print(f"{path}: 44 module phase registrations and eight phase 15 scope and handoff traces matched")
        print(f"{path}: 84 world and 25 HUD offscreen clears inherited each incoming rasterizer-discard state")
        print(f"{path}: scene-target clear retained the incoming stencil clear value and write masks")
        print(f"{path}: {clear_capability_cases} target clear cases retained incoming depth, cull and stencil tests")
        print(f"{path}: cold and reused target clear values matched, and both ordinary blur clears inherited RGBA")
        print(f"{path}: {hud_clear_cache_cases} HUD constructor, warm clear values and host RGBA writeback traces matched")
        print(f"{path}: 27 dynamic render slots checked, two incoming color masks retained across target clears, "
              "dropped geometry, HUD rows, cached-layer composition and both blur routes")


if __name__ == "__main__":
    main()
