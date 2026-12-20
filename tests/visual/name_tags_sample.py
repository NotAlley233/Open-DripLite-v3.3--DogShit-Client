"""Replay the player-tag module lifecycle and compare phase-17 text with C++."""

import argparse
import sys
from dataclasses import astuple, dataclass, replace
from itertools import product
import json
import math
from pathlib import Path
import random
import shlex
import struct
import subprocess

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_INVALID, UC_MEM_READ_UNMAPPED, UcError
from unicorn.x86_const import (
    UC_X86_REG_EFLAGS, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RCX,
    UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RSI, UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_R13, UC_X86_REG_R14, UC_X86_REG_R15, UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import Image, Sample, bits


WORDS = (b"Lead", b"AV", b"Tail", b"LeadAVTail", b"HP", b"Score", b"meters")
COLORS = ((0x24c, (0.125, 0.3, 0.875)), (0x698, (0.75, 0.0625, 0.26)),
          (0x6ac, (0.27, 0.83, 0.375)), (0x688, (0.375, 0.25, 0.5)))


def bits64(value):
    return struct.unpack("<Q", struct.pack("<d", value))[0]


@dataclass(frozen=True)
class Settings:
    version: int = 54
    limit: int = 0
    enabled: int = 1
    show_invisible: int = 0
    exclusions_enabled: int = 0
    hide_excluded: int = 0
    legacy_host_text: int = 0
    show_health: int = 1
    show_distance: int = 1
    custom_color: int = 1
    fixed_scale: int = 1
    roster_override: int = 1
    teammate_override: int = 1


@dataclass(frozen=True)
class Record:
    ready: int = 1
    sneaking: int = 1
    scoreboard: int = 1
    excluded: int = 0
    teammate: int = 0
    roster: int = 0
    associated: int = 0
    invisible: int = 0
    has_score: int = 1
    widths: tuple = (38.4375, 16.9375, 10.75, 12.875, 6.0, 21.1875, 28.875)
    squared_distance: float = 400.0
    squared_range: float = 25.0
    health: float = 8.0
    maximum_health: float = 20.0
    height: float = 1.8125

    def trace_input(self):
        return (*astuple(self)[:9], *self.widths, bits64(self.squared_distance), bits64(self.squared_range),
                bits(self.health), bits(self.maximum_health), self.height)


class TagSample(Sample):
    module = Sample.memory + 0x2800
    text_module = Sample.memory + 0x2c00
    config = Sample.memory + 0x3000
    records = Sample.memory + 0x4000
    words = Sample.memory + 0x5000
    temporary_text = Sample.memory + 0x5800
    lifecycle_frame = Sample.memory + 0x6800
    font_type2 = Sample.type1

    def __init__(self, image):
        super().__init__(image)
        self.put("B", self.text, 2)
        self.call(0x45d0, self.font_type2, self.text, budget=1000000)
        self.put("Q", self.base + 0x49ec60, self.type0)
        self.put("Q", self.base + 0x49ec70, self.font_type2)
        self.put("Q", self.base + 0x49ed90, self.text_module)
        config_slot, = image.unpack("Q", 0x465688)
        assert config_slot == self.base + 0x4a4e98
        original_config, = image.unpack("Q", 0x4a4e98)
        assert original_config and not self.base <= original_config < self.base + len(image.data)
        self.put("Q", config_slot, self.config)
        self.put("Q", self.vtable + 0x88, self.base + 0x19ea0)
        self.stub(self.base + 0x19ea0, self.record_line)
        for index, text in enumerate(WORDS):
            self.cpu.mem_write(self.temporary_text + 32 * index, text + b"\0")
        for offset, color in COLORS:
            self.put("3f", self.config + offset, *color)
        self.image_version, = image.unpack("i", 0x49e208)
        assert self.image_version in (15, 54)
        table = image.unpack("5Q", 0x46cb60 + 0x38)
        assert tuple(value - self.base for value in table) == (0xa87e0, 0xac070, 0xac040, 0x490e0, 0xaa4e0)
        assert image.read(0x490e0, 1) == b"\xc3"

    def check_missing_display(self):
        bridge, jvm, env, functions = (self.memory + offset for offset in (0x8800, 0x8d00, 0x8e00, 0x8f00))
        call_method = self.memory + 0x80
        player, method = 0x101, 0x102
        self.put("i", self.base + 0x49e208, self.image_version)
        self.put("Q", bridge + 8, jvm)
        self.put("Q", bridge + 0x1c0, method)
        self.put("Q", jvm + 0x18, env)
        self.put("Q", env, functions)
        self.put("Q", functions + 0x118, call_method)
        called = []
        allocations = []

        def missing_component():
            assert tuple(self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)) == (env, player, method)
            called.append(player)
            self.result(UC_X86_REG_RAX, 0)

        def allocate_display():
            assert tuple(self.registers(UC_X86_REG_RCX)) == (512,)
            self.allocate()
            address = self.cpu.reg_read(UC_X86_REG_RAX)
            allocations.append(address)
            self.cpu.mem_write(address, b"\xcc" * 512)

        self.stub(call_method, missing_component)
        self.stub(self.base + 0x4226a0, allocate_display)
        for receiver in (0, player):
            self.call(0xeece0, bridge, receiver)
            output = self.cpu.reg_read(UC_X86_REG_RAX)
            if self.image_version >= 37:
                assert allocations.pop() == output
                assert bytes(self.cpu.mem_read(output, 512)) == bytes(512)
                assert called == ([player] if receiver else [])
            else:
                assert output == 0 and not called
            assert not allocations

    def check_display_style_fallback(self):
        bridge, jvm, env, functions, state, buffer_slot, wrapper, output, plain, color_buffer, previous = (
            self.memory + offset for offset in
            (0x9800, 0x9e00, 0x9f00, 0xa000, 0xa700, 0xa800, 0xa900, 0xaa00, 0xab00, 0xac00, 0xad00))
        display, style, color = 0x101, 0x102, 0x103
        style_method, color_method, value_method = 0x201, 0x202, 0x203
        call, dispose = self.memory + 0x100, self.memory + 0x110
        self.put("Q", bridge + 8, jvm)
        self.put("Q", jvm + 0x18, env)
        self.put("Q", env, functions)
        self.put("Q", functions + 0x118, call)
        self.put("Q", functions + 0xb8, dispose)
        self.put("3Q", state + 0x10, previous, color_buffer, buffer_slot)
        self.put("Q", buffer_slot, output)
        self.put("Q", wrapper + 0x10, plain)
        self.cpu.mem_write(plain, b"Plain label\0")
        events = []

        def call_method():
            receiver, target = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8)
            if target == style_method:
                assert receiver == display
                events.append("style")
                self.result(UC_X86_REG_RAX, returned_style)
            else:
                assert (receiver, target) == (style, color_method)
                events.append("color")
                self.result(UC_X86_REG_RAX, returned_color)

        def format_color():
            dest, template, rgb = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
            assert (dest, template, rgb) == (color_buffer, self.base + 0x4711c8, 0)
            events.append("format zero")

        def append():
            dest, source = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX)
            assert dest == output
            events.append({plain: "text", color_buffer: "color prefix"}[source])

        self.stub(call, call_method)
        self.stub(dispose, lambda: None)
        self.stub(self.base + 0xf5860, format_color)
        self.stub(self.base + 0x4643f0, append)
        cases = (
            (0, color_method, value_method, 0, 0, ["text"]),
            (style_method, 0, value_method, style, 0, ["style", "text"]),
            (style_method, color_method, value_method, 0, 0, ["style", "text"]),
            (style_method, color_method, value_method, style, 0, ["style", "color", "text"]),
            (style_method, color_method, 0, style, color, ["style", "color", "format zero", "color prefix", "text"]),
        )
        for style_slot, color_slot, value_slot, returned_style, returned_color, expected in cases:
            events.clear()
            self.put("Q", bridge + 0x3f8, style_slot)
            self.put("2Q", bridge + 0x408, color_slot, value_slot)
            self.put("I", previous, 0xffffff)
            stack = self.stack & ~15
            self.put("Q", stack + 0x28, wrapper)
            self.put("Q", stack + 0x78, self.stop)
            for reg, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_R13, state), (UC_X86_REG_RBX, display),
                               (UC_X86_REG_RSI, bridge), (UC_X86_REG_RDI, 0), (UC_X86_REG_RBP, 1)):
                self.result(reg, value)
            self.cpu.emu_start(self.base + 0xeef73, self.stop, count=1000)
            assert self.cpu.reg_read(UC_X86_REG_RIP) == self.stop
            assert events == expected, (style_slot, color_slot, value_slot, events)
            assert self.get("I", previous) == (0 if "format zero" in expected else 0xffffff,)
        return len(cases)

    def check_scoreboard(self):
        board, bridge, env, functions, slot, slot_vtable = (
            self.memory + offset for offset in (0x8000, 0x8100, 0x8200, 0x8300, 0x8500, 0x8600))
        get_slot, call_method, delete_local = (self.memory + offset for offset in (0x30, 0x40, 0x50))
        receiver, method, display_slot, objective = 0x101, 0x102, 0x103, 0x104
        self.put("Q", board + 8, bridge)
        self.put("Q", bridge + 0x18, env)
        self.put("Q", env, functions)
        self.put("Q", functions + 0x118, call_method)
        self.put("Q", functions + 0xb8, delete_local)
        self.put("Q", slot, slot_vtable)
        self.put("Q", slot_vtable + 0x20, get_slot)
        events = []

        def slot_reference():
            assert tuple(self.registers(UC_X86_REG_RCX)) == (slot,)
            events.append(("slot",))
            self.result(UC_X86_REG_RAX, display_slot)

        def find_objective():
            jni, host, handle, args = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)
            assert (jni, host, handle) == (env, receiver, method)
            events.append(("objective", self.get("Q", args)[0]))
            self.result(UC_X86_REG_RAX, returned)

        def release_objective():
            assert tuple(self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX)) == (env, objective)
            events.append(("release",))

        self.stub(get_slot, slot_reference)
        self.stub(call_method, find_objective)
        self.stub(delete_local, release_objective)
        modern = self.image_version > 48
        cases = [(0, slot, 0), (method, slot, 0), (method, slot, objective)]
        if modern:
            cases.append((method, 0, objective))
        for handle, slot_object, returned in cases:
            events.clear()
            self.put("2Q", board + 0x28, handle, slot_object)
            self.call(0x21b1b0, board, receiver)
            called = bool(handle and (slot_object or not modern))
            expect = [("slot",)] if modern and called else []
            if called:
                expect.append(("objective", display_slot if modern else 2))
                if returned:
                    expect.append(("release",))
            assert events == expect, (self.image_version, handle, slot_object, returned, events, expect)
            assert self.cpu.reg_read(UC_X86_REG_RAX) & 0xff == bool(called and returned)
        return len(cases)

    def check_profile_name_cache(self):
        entity, bridge, vtable, roster, wrapper, name, control = (
            self.memory + offset for offset in range(0x9800, 0x9f00, 0x100))
        getter = self.memory + 0x90
        receiver = 0x101
        self.put("2Q", entity, bridge, receiver)
        self.put("Q", bridge, vtable)
        self.put("Q", vtable + 0x58, getter)
        self.put("Q", wrapper, entity)
        reads = []

        def get_name():
            output, host, player = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
            assert (host, player) == (bridge, receiver)
            reads.append(player)
            self.put("2Q", output, *returned)

        self.stub(getter, get_name)

        def run(entry, end, stack, registers, result):
            self.result(UC_X86_REG_RSP, stack)
            for register, value in registers:
                self.result(register, value)
            self.cpu.emu_start(self.base + entry, self.base + end, count=500)
            assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + end
            return self.cpu.reg_read(result)

        def tag():
            return run(0xa3492, 0xa3583, self.stack - 0x208, ((UC_X86_REG_R15, entity),), UC_X86_REG_R14)

        def membership():
            return run(0x28d50, 0x28e47, self.stack, ((UC_X86_REG_RCX, roster), (UC_X86_REG_RDX, wrapper)),
                       UC_X86_REG_R15)

        returned = (0, 0)
        assert tag() == 0 and reads == [receiver]
        for first, second in ((tag, membership), (membership, tag)):
            self.put("2Q", entity + 0x78, 0, 0)
            self.put("I", control + 8, 1)
            reads.clear()
            returned = (name, control)
            assert first() == name and reads == [receiver]
            assert self.get("2Q", entity + 0x78) == returned
            self.call(0x31740, entity)
            assert self.get("2Q", entity + 0x78) == returned
            returned = (0, 0)
            assert second() == name and reads == [receiver]
        return 5

    def check_body_height(self):
        bridge, jvm, env, functions = (self.memory + offset for offset in (0x9000, 0x9300, 0x9400, 0x9500))
        player, dimensions, height_id, dimensions_id = 0x101, 0x102, 0x103, 0x104
        self.put("i", self.base + 0x49e208, self.image_version)
        self.put("Q", bridge + 8, jvm)
        self.put("Q", jvm + 0x18, env)
        self.put("Q", env, functions)
        calls = []

        def read_dimensions():
            assert tuple(self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)) == (
                env, player, dimensions_id)
            calls.append("dimensions")
            self.result(UC_X86_REG_RAX, dimensions_object)

        def read_height():
            jni, receiver, handle = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
            assert (jni, handle) == (env, height_id)
            calls.append(receiver)
            self.result(UC_X86_REG_XMM0, bits(2.25))

        def delete_dimensions():
            assert tuple(self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX)) == (env, dimensions)
            calls.append("release")
            self.result(UC_X86_REG_XMM0, 0)

        for offset, (slot, callback) in enumerate(((0x2f8, read_dimensions), (0x330, read_height),
                                                   (0xb8, delete_dimensions)), 1):
            entry = self.memory + 0xb0 + 0x10 * offset
            self.put("Q", functions + slot, entry)
            self.stub(entry, callback)

        cases = [(player, 0, dimensions_id, dimensions, 1.8, []),
                 (0, height_id, dimensions_id, dimensions, 0, [])]
        if self.image_version >= 28:
            cases.extend(((player, height_id, 0, dimensions, 0, []),
                          (player, height_id, dimensions_id, 0, 0, ["dimensions"]),
                          (player, height_id, dimensions_id, dimensions, 2.25, ["dimensions", dimensions, "release"])))
        else:
            cases.append((player, height_id, 0, 0, 2.25, [player]))
        for receiver, height_field, dimensions_field, dimensions_object, result, expected in cases:
            calls.clear()
            self.put("2Q", bridge + 0x1f8, height_field, dimensions_field)
            assert self.call(0xf3fe0, bridge, receiver) == bits(result)
            assert calls == expected, (calls, expected)
        return len(cases)

    def check_module_configuration(self, image):
        table = 0x46c3c8
        active, secondary, refresh, toggle, disable = self.get("5Q", self.base + table + 0x10)
        assert tuple(slot - self.base for slot in (active, secondary, refresh, toggle, disable)) == (
            0x49070, 0x49080, 0xa71a0, 0x3e380, 0xa5300)
        original, = image.unpack("Q", 0x49ed90)
        assert original and not self.base <= original < self.base + len(image.data)
        self.put("Q", self.text_module, self.base + table)
        values = list(product((0, 1, 0x80, 0xff), (0, 87, 0x80000000, 0xffffffff)))
        for enabled, key in values:
            self.put("B3xI", self.config + 0x23c, enabled, key)
            self.call(refresh - self.base, self.text_module)
            assert self.get("IB", self.text_module + 0x80) == (key, enabled)
            self.call(active - self.base, self.text_module)
            assert tuple(self.registers(UC_X86_REG_RAX)) == (enabled,)
            self.call(secondary - self.base, self.text_module)
            assert tuple(self.registers(UC_X86_REG_RAX)) == (0,)
        return len(values)

    def check_module_toggle(self):
        fonts = (self.type0, self.font_type2)
        queues = [self.get("3Q", font + 0x12920) for font in fonts]
        uploads = []

        def observe_upload(*_):
            font, batch = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX)
            uploads.append((font, batch, self.get("3Q", batch)))

        helper = self.base + 0x1c930
        hook = self.cpu.hook_add(UC_HOOK_CODE, observe_upload, begin=helper, end=helper)
        now = 1000
        self.put("Q", self.lifecycle_frame + 0x50, now)
        stack = self.stack - 8
        directory = self.memory + 0x6e00
        notice = self.memory + 0x6f00
        notice_slot = self.base + 0x49ed98
        saved_notice, = self.get("Q", notice_slot)
        self.put("Q", directory, self.text_module)
        self.put("Q", notice_slot, notice)
        self.put("B", notice + 0x84, 0)
        player_arrays = (self.records, self.records + 0x100, self.records + 0x200,
                         self.records + 0x200, self.records + 0x300, self.records + 0x400)
        self.put("6Q", self.module + 0x258, *player_arrays)
        cases = list(product(range(2), range(2), (0, 249, 250, 251, -1)))
        try:
            for previous, enabled, elapsed in cases:
                uploads.clear()
                self.put("Q", self.text_module + 0x78, now - elapsed)
                self.put("B", self.text_module + 0x84, previous)
                self.put("I", self.text_module + 0x1b8, 17)
                self.put("B3xI", self.config + 0x23c, enabled, 87)
                pending = []
                for index, font in enumerate(fonts):
                    assert self.get("Q", font + 0x128a0) == (0,)
                    begin = self.memory + 0x6a00 + index * 0x100
                    queue = (begin, begin + 0x70, begin + 0xe0)
                    self.put("3Q", font + 0x12920, *queue)
                    pending.append((font, font + 0x12920, queue))
                for register, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_RBX, self.lifecycle_frame),
                                        (UC_X86_REG_RDI, directory), (UC_X86_REG_R14, directory + 8),
                                        (UC_X86_REG_RBP, 0)):
                    self.result(register, value)
                self.cpu.emu_start(self.base + 0x2e9b0, self.base + 0x2e9e8, count=300)
                changed = previous != enabled
                assert tuple(self.registers(UC_X86_REG_RIP, UC_X86_REG_RBP)) == (self.base + 0x2e9e8, changed)
                assert self.get("IB", self.text_module + 0x80) == (87, enabled)
                assert uploads == (pending if changed and not enabled else [])
                for _, batch, (begin, end, capacity) in pending:
                    assert self.get("3Q", batch) == (begin, begin if changed and not enabled else end, capacity)
                expected_time = now - (250 - elapsed) if 0 <= elapsed <= 250 else now
                assert self.get("Q", self.text_module + 0x78) == (expected_time if changed else now - elapsed,)
                assert self.get("I", self.text_module + 0x1b8) == (17,)
                assert self.get("6Q", self.module + 0x258) == player_arrays
        finally:
            self.cpu.hook_del(hook)
            self.put("Q", notice_slot, saved_notice)
            for font, queue in zip(fonts, queues, strict=True):
                self.put("3Q", font + 0x12920, *queue)
        return len(cases)

    def check_module_dispatch(self):
        stack = self.stack - 8
        self.result(UC_X86_REG_RSP, stack)
        self.cpu.emu_start(self.base + 0xa8d55, self.base + 0xa8d62, count=20)
        assert self.get("Q", stack + 0x1d8) == (self.text_module,)

        candidate = self.memory + 0x6c00
        local = self.memory + 0x6d00
        self.result(UC_X86_REG_R15, candidate)
        self.put("Q", stack + 0x70, local)
        calls = []

        def capture_prepare(_cpu, address, _size, _data):
            registers = tuple(self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
            calls.append((address - self.base, *registers))
            callee_stack, = self.registers(UC_X86_REG_RSP)
            self.result(UC_X86_REG_RSP, callee_stack + 8)
            self.result(UC_X86_REG_RIP, self.get("Q", callee_stack)[0])

        hooks = [self.cpu.hook_add(UC_HOOK_CODE, capture_prepare, begin=self.base + rva, end=self.base + rva)
                 for rva in (0xa32d0, 0xa4070, 0xa4240)]
        try:
            self.cpu.emu_start(self.base + 0xa998f, self.base + 0xa9a2b, count=100)
            assert tuple(self.registers(UC_X86_REG_RIP)) == (self.base + 0xa9a2b,)
        finally:
            for hook in hooks:
                self.cpu.hook_del(hook)
        assert calls == [(0xa32d0, stack + 0x90, self.text_module, stack + 0x1e0, candidate),
                         *((0xa4070, stack + 0xa0 + 0x10 * slot, self.text_module, candidate, slot)
                           for slot in range(4)),
                         (0xa4240, stack + 0xe0, self.text_module, local, candidate)]

        batched = []

        def capture_batch(*_):
            batched.append(tuple(self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)))

        batch = self.base + 0xa5140
        hook = self.cpu.hook_add(UC_HOOK_CODE, capture_batch, begin=batch, end=batch)
        try:
            self.put("B", self.config + 0x23c, 0)
            self.call(0xac040, self.module, self.lifecycle_frame)
        finally:
            self.cpu.hook_del(hook)
        assert batched == [(self.text_module, self.lifecycle_frame, self.module + 0x258)]
        return len(calls), len(batched)

    def check_resources(self, image):
        self.result(UC_X86_REG_EFLAGS, 0x202)
        faults = []

        def invalid(cpu, access, address, size, *_):
            faults.append((cpu.reg_read(UC_X86_REG_RIP) - self.base, access, address, size))
            return False

        hook = self.cpu.hook_add(UC_HOOK_MEM_INVALID, invalid)
        external, = image.unpack("Q", 0x4e77c8)
        assert not self.base <= external < self.base + len(image.data)
        text_resolver = image.unpack("Q", 0x822968)[0] - self.base
        entries = [(0x84b379, 0x467369), (0x3a5d7c, 0x4674d9)]
        entries += [(text_resolver, rva) for rva in (0x467373, 0x467379, 0x46737d, 0x467384, 0x467389, 0x467390)]
        for entry, rva in entries:
            faults.clear()
            try:
                self.call(entry, self.base + rva, budget=500000)
            except UcError:
                assert faults == [(0xacc154, UC_MEM_READ_UNMAPPED, external, 8)], (hex(entry), hex(rva), faults)
            else:
                raise AssertionError(f"resource {rva:#x} did not reach the capture boundary")
        self.cpu.hook_del(hook)

    def split_name(self, display, name):
        display = display.encode("utf-8")
        name = name.encode("utf-8")
        source = self.memory + 0x6100
        raw = self.memory + 0x6200
        prefix = self.memory + 0x6300
        suffix = self.memory + 0x6400
        stack = self.stack - 8
        self.cpu.mem_write(source, display + b"\0")
        self.cpu.mem_write(raw, name + b"\0")
        self.cpu.mem_write(prefix, bytes(128))
        self.cpu.mem_write(suffix, bytes(128))
        self.put("Q", stack + 0x20, prefix)
        self.put("Q", stack + 0x38, suffix)
        self.put("B", self.config + 0x261, 1)
        for register, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_RBX, source), (UC_X86_REG_RDI, raw),
                                (UC_X86_REG_RSI, len(display)), (UC_X86_REG_R15, len(name)),
                                (UC_X86_REG_RBP, len(display) + 1)):
            self.result(register, value)
        self.cpu.emu_start(self.base + 0xa35ca, self.base + 0xa365c, count=10000)
        assert tuple(self.registers(UC_X86_REG_RIP)) == (self.base + 0xa365c,)
        return tuple(bytes(self.cpu.mem_read(part, 128)).split(b"\0", 1)[0] for part in (prefix, suffix))

    def stage_record(self, index, record):
        address = self.records + index * 0x100
        content = self.words + index * 0x60
        self.cpu.mem_write(address, bytes(0x100))
        self.cpu.mem_write(content, bytes(0x60))
        self.put("Q", address, content)
        for slot in range(len(WORDS)):
            if slot != 5 or record.has_score:
                self.put("Q", content + slot * 8, self.temporary_text + slot * 32)
        self.put("B", content + 0x38, record.ready)
        display, prefix, name, suffix, health, score, distance = record.widths
        self.put("7f", content + 0x3c, display, name, prefix, suffix, health, score, distance)
        self.put("8d", address + 0x70, index + 12.125, -5.25, index - 24.5, index + 10.5, -7.625,
                 index - 26.0, record.squared_distance, record.squared_range)
        self.put("2f4xf2B", address + 0xdc, record.health, record.maximum_health, record.height,
                 record.sneaking, record.scoreboard)
        self.put("5B", address + 0xf1, record.excluded, record.teammate, record.roster,
                 record.associated, record.invisible)

    def record_line(self):
        font, current, previous, offset, stack = self.registers(
            UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP)
        assert font == self.type0
        text, size, argb, scoreboard, height_bits, sneaking = self.get("Qf4xQB7xI4xB", stack + 0x28)
        assert size == 8 and text in range(self.temporary_text, self.temporary_text + 32 * len(WORDS), 32)
        assert self.get("H", font + 0x1299f) == (1,)
        assert self.get("2B", font + 0x1299c) == (int(self.version >= 37), 1)
        assert self.get("I", font + 0x129a8) == (bits(0.15),)
        source = WORDS[(text - self.temporary_text) // 32].decode("ascii")
        self.lines.append((source, self.get("I", argb)[0], *self.get("3Q", current), *self.get("3Q", previous),
                           *self.get("2Q", offset), height_bits, scoreboard, sneaking,
                           self.get("B", font + 0x129b0)[0]))

    def run(self, settings, records):
        self.lines = []
        self.version = settings.version
        self.put("i", self.base + 0x49e208, settings.version)
        self.put("i", self.config + 0x244, settings.limit)
        for offset, value in ((0x23c, settings.enabled), (0x248, settings.show_invisible),
                              (0x258, settings.legacy_host_text), (0x25a, settings.fixed_scale),
                              (0x25b, settings.show_health), (0x25c, settings.show_distance),
                              (0x261, settings.custom_color), (0x618, settings.exclusions_enabled),
                              (0x624, settings.hide_excluded), (0x695, settings.roster_override),
                              (0x6aa, settings.teammate_override)):
            self.put("B", self.config + offset, value)
        for index, record in enumerate(records):
            self.stage_record(index, record)
        self.put("2Q", self.module + 0x258, self.records, self.records + len(records) * 0x100)
        self.call(0xac040, self.module, budget=200000)
        if settings.enabled:
            assert self.get("H", self.type0 + 0x1299c) == (0,)
            assert self.get("I", self.type0 + 0x129a8) == (0,)
            assert self.get("B", self.font_type2 + 0x129a0) == (0,)
        return self.lines


def cases():
    yield Settings(), []
    for version, legacy in product((15, 36, 37, 54), range(2)):
        for enabled, health, distance, custom, score, scale in product(range(2), repeat=6):
            yield Settings(version=version, enabled=enabled, show_health=health, show_distance=distance,
                           legacy_host_text=legacy, custom_color=custom, fixed_scale=scale), [Record(has_score=score)]
    for config in product(range(2), repeat=3):
        records = [Record(ready=ready, excluded=excluded, invisible=invisible, sneaking=index % 2)
                   for index, (ready, excluded, invisible) in enumerate(product(range(2), repeat=3))]
        yield Settings(show_invisible=config[0], exclusions_enabled=config[1], hide_excluded=config[2]), records
    for roster_override, teammate_override in product(range(2), repeat=2):
        yield Settings(roster_override=roster_override, teammate_override=teammate_override), [
            Record(teammate=team, roster=roster, associated=assoc) for team, roster, assoc in product(range(2), repeat=3)]
    for limit in (0, 5, -5, 46340, 46341, 65536, 65537, -(1 << 31), (1 << 31) - 1):
        yield Settings(limit=limit), [Record(squared_range=distance) for distance in (
            math.nan, -math.inf, -1.0, 0.0, 24.99999, 25.0, 25.00001, math.inf)]
    for squared in (math.nan, -math.inf, 225, 225.000001, 320, 562.49999, 562.5, 562.50001, 700,
                    899.99999, 900, math.inf):
        for health, maximum in ((0, 20), (2.5, 20), (20, 20), (25, 20), (20, 0), (0, 0), (math.nan, 20)):
            yield Settings(), [Record(squared_distance=squared, health=health, maximum_health=maximum)]
    rng = random.Random(0xa22d0)
    for _ in range(96):
        yield Settings(), [replace(Record(), widths=tuple(rng.randint(0, 2048) / 32 for _ in range(7)),
                                   squared_distance=rng.uniform(225, 900))]


def split_cases():
    yield from (("", "AV"), ("AV", ""), ("", ""), ("AV", "AV"), ("AB", "AV"), ("[A] AV Plus", "AV"),
                ("[Rank] AV Plus", "AV"), ("[Rank] ＡV", "ＡV"), ("§aA§bV§r", "AV"), ("NAAV", "AV"))
    rng = random.Random(0xa35ca)
    for _ in range(70):
        yield ("".join(rng.choices(" abc", k=rng.randint(1, 20))),
               "".join(rng.choices("abc", k=rng.randint(1, 7))))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    inputs = list(cases())
    payload = []
    for settings, records in inputs:
        payload.append(" ".join(map(str, (len(records), *astuple(settings)))))
        payload.extend(" ".join(map(str, record.trace_input())) for record in records)
    trace = subprocess.run([args.executable.resolve()], input="\n".join(payload) + "\n", text=True,
                           check=True, capture_output=True)
    output = iter(trace.stdout.splitlines())
    expected = []
    for _ in inputs:
        lines = []
        for _ in range(int(next(output))):
            text, *values = next(output).split()
            lines.append((text, *map(int, values)))
        expected.append(lines)
    assert next(output, None) is None
    names = list(split_cases())
    payload = "".join(" ".join(json.dumps(word, ensure_ascii=False) for word in pair) + "\n" for pair in names)
    split_trace = subprocess.run([args.executable.resolve(), "--split"], input=payload, encoding="utf-8",
                                 check=True, capture_output=True)
    name_parts = [tuple(part.encode("utf-8") for part in shlex.split(line)) for line in split_trace.stdout.splitlines()]
    for path in args.images:
        image = Image(path)
        sample = TagSample(image)
        configurations = sample.check_module_configuration(image)
        transitions = sample.check_module_toggle()
        preparations, batches = sample.check_module_dispatch()
        scoreboards = sample.check_scoreboard()
        heights = sample.check_body_height()
        names_cached = sample.check_profile_name_cache()
        print(f"{path.parent}: {configurations} module refreshes, {transitions} frame state cases, "
              f"{preparations} phase-2 preparation calls, {batches} phase-17 module dispatch and "
              f"{scoreboards} scoreboard slot cases, {heights} body height cases and {names_cached} profile name reads verified")
        sample.check_resources(image)
        for pair, expected_parts in zip(names, name_parts, strict=True):
            actual_parts = sample.split_name(*pair)
            assert actual_parts == expected_parts, (path, pair, actual_parts, expected_parts)
        for index, ((settings, records), lines) in enumerate(zip(inputs, expected, strict=True)):
            actual = sample.run(settings, records)
            assert actual == lines, (path, index, settings, records, actual, lines)
        sample.check_missing_display()
        style_cases = sample.check_display_style_fallback()
        print(f"{path.parent}: {len(inputs)} phase-17 cases, {sum(map(len, expected))} text submissions, "
              f"{len(names)} name splits, 8 protected resource lookups, 2 missing display and {style_cases} style cases match")


if __name__ == "__main__":
    main()
