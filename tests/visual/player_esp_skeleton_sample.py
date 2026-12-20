"""Replay the original player-record lifecycle and CPU and GPU skeleton draws."""

import argparse
import sys
from itertools import product
import math
from pathlib import Path
import random
import struct
import subprocess
from typing import NamedTuple

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R14, UC_X86_REG_RAX, UC_X86_REG_RBX,
    UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI,
    UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3, UC_X86_REG_XMM6, UC_X86_REG_XMM7,
    UC_X86_REG_XMM8, UC_X86_REG_XMM9, UC_X86_REG_XMM11, UC_X86_REG_XMM12, UC_X86_REG_XMM13,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.item_esp_boxes_sample import CompositeDepthProbe
from tests.visual.notifications_differential import Sample


IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
OPEN_PLANE = (0, 0, 0, 1)
DEFAULT_RGB = (0.25, 0.5, 0.75)
ASSOCIATED_RGB = (0.5, 0.25, 1)
ROSTER_RGB = (1, 0.25, 0.5)
TEAM_RGB = (0.75, 0.75, 0.25)


class Frame(NamedTuple):
    distance_limit: int = 0
    show_invisible: int = 0
    exclusion_enabled: int = 0
    hide_excluded: int = 0
    roster_override: int = 0
    teammate_override: int = 0
    partial: float = 0.375
    origin: tuple = (1.5, -2.25, 3.5)
    planes: tuple = (OPEN_PLANE,) * 6
    position: tuple = (2.5, -1.75, 3)
    previous: tuple = (1.25, -1, 4.5)
    distance_squared: float = 1.75
    pose: tuple = (31.25, -12.5, 4.375, 0.625, 0.125)
    flags: tuple = (0, 0, 0, 0, 0, 0)

    def trace_input(self):
        return (self.distance_limit, self.show_invisible, self.exclusion_enabled & self.hide_excluded,
                self.roster_override, self.teammate_override, *DEFAULT_RGB, *ASSOCIATED_RGB, *ROSTER_RGB,
                *TEAM_RGB, self.partial, *self.origin, *(value for plane in self.planes for value in plane),
                *self.position, *self.previous, self.distance_squared, *self.pose, *self.flags)


class SkeletonSample(Sample):
    module = Sample.base + 0x10000
    render = Sample.base + 0x11000
    origin = Sample.base + 0x12000
    record = Sample.base + 0x13000
    matrix_table = Sample.base + 0x14000
    matrix_block = Sample.base + 0x15000
    planes = Sample.base + 0x16000
    shaders = Sample.base + 0x17000
    framebuffer = Sample.base + 0x18000
    mesh = Sample.base + 0x19000
    draw_elements = Sample.exit + 0x200

    def __init__(self, image):
        super().__init__(image)
        self.put("2Q", self.module + 0x258, self.record, self.record + 0x100)
        self.put("5Q", self.render + 8, self.matrix_table, self.matrix_table + 8, 0, 0, 1)
        self.put("Q", self.matrix_table, self.matrix_block)
        self.put("16d", self.matrix_block, *IDENTITY)
        self.put("I", self.render + 0x90, 4)
        self.put("I", self.mesh + 0x24, 4)
        self.put("Q", 0x4A4E80, self.mesh)
        self.put("Q", 0x48D618, self.draw_elements)
        self.put("Q", 0x4A4E68, self.planes)  # Frustum global read by 0xd3440.
        self.put("Q", self.shaders + 0x78, self.shaders + 0x200)
        self.put("Q", self.shaders + 0x148, self.shaders + 0x300)
        self.put("Q", self.framebuffer + 0x110, self.framebuffer + 0x200)
        self.put("3f", self.config + 0x27C, *DEFAULT_RGB)
        self.put("3f", self.config + 0x688, *ASSOCIATED_RGB)
        self.put("3f", self.config + 0x698, *ROSTER_RGB)
        self.put("3f", self.config + 0x6AC, *TEAM_RGB)

        self.stub(0x30E910, lambda *_: self.set(UC_X86_REG_RAX, self.shaders))
        self.stub(0x30E990, lambda *_: self.set(UC_X86_REG_RAX, self.framebuffer))
        for address in (0xE1400, 0xE1560, 0x30DB30, 0x30D970, 0x30D940):
            self.stub(address, lambda *_: None)
        self.stub(0xD31D0, self.begin_effect)
        for address, event in ((0xD1560, "end-effect"), (0xD2500, "composite")):
            self.stub(address, lambda *_, event=event: self.effects.append(event))
        self.stub(0xAE7C0, lambda *_: self.effects.append("compute"))
        self.stub(0x30DA70, self.read_matrix)
        self.stub(0x30D9F0, self.read_color)
        self.stub(self.draw_elements, self.draw_box)

    def begin_effect(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.framebuffer + 0x200
        assert self.reg(UC_X86_REG_RDX) == self.render
        self.effects.append("begin-effect")

    def verify_outline_clear(self):
        calls = []
        self.stub(0xD8280, lambda *_: calls.append(("depth", self.reg(UC_X86_REG_XMM1) & 0xFFFFFFFFFFFFFFFF)))
        self.stub(0xD8290, lambda *_: calls.append(("clear", self.reg(UC_X86_REG_RDX))))
        target = self.framebuffer + 0x200
        for with_depth in (0, 1):
            calls.clear()
            self.put("2B", target + 0x40, with_depth, 0)
            self.put("Q", self.stack, self.exit)
            # The shared clear entry saved three registers and 0x40 bytes of locals.
            self.set(UC_X86_REG_RSP, self.stack - 0x58)
            self.set(UC_X86_REG_RSI, target)
            self.cpu.emu_start(0xD32D2, self.exit, count=32)
            assert self.reg(UC_X86_REG_RIP) == self.exit
            expected = [("depth", 0x3FF0000000000000), ("clear", 0x4100)] if with_depth else [("clear", 0x4000)]
            assert calls == expected

    def read_matrix(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.shaders + 0x200
        assert self.get("I", self.reg(UC_X86_REG_RDX)) == (1,)
        self.model = self.get("16d", self.reg(UC_X86_REG_R8))

    def read_color(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.shaders + 0x200
        assert self.get("I", self.reg(UC_X86_REG_RDX)) == (2,)
        rg = tuple(struct.unpack("<f", struct.pack("<I", self.reg(register) & 0xFFFFFFFF))[0]
                   for register in (UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        self.color = (*rg, *self.get("f4xf", self.reg(UC_X86_REG_RSP) + 0x28))

    def draw_box(self, *_):
        assert tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX,
                                               UC_X86_REG_R8, UC_X86_REG_R9)) == (4, 36, 0x1403, 0)
        self.draws.append((self.model, self.color))

    def run(self, frame, *, effect=1, compute=0, empty=False, dispatch=None):
        self.draws = []
        self.effects = []
        self.put("Q", self.module + 0x260, self.record if empty else self.record + 0x100)
        self.put("B", self.render + 0x12C, compute)
        self.put("i", self.config + 0x6C4, effect)
        self.put("iB", self.config + 0x26C, frame.distance_limit, frame.show_invisible)
        self.put("B", self.config + 0x618, frame.exclusion_enabled)
        self.put("B", self.config + 0x624, frame.hide_excluded)
        self.put("B", self.config + 0x695, frame.roster_override)
        self.put("B", self.config + 0x6AA, frame.teammate_override)
        self.put("3d", self.origin, *frame.origin)
        self.put("24f", self.planes, *(value for plane in frame.planes for value in plane))
        self.put("6d", self.record + 0x70, *frame.position, *frame.previous)
        self.put("d5f", self.record + 0xA8, frame.distance_squared, *frame.pose)
        self.put("B", self.record + 0xEC, frame.flags[0])
        self.put("5B", self.record + 0xF1, *frame.flags[1:])
        if dispatch is None:
            self.put("Q", self.stack, self.exit)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, self.module)
            self.set(UC_X86_REG_RDX, self.render)
            self.set(UC_X86_REG_R8, self.origin)
            self.set(UC_X86_REG_XMM3, struct.unpack("<I", struct.pack("<f", frame.partial))[0])
            entry, end = 0xAE2A0, self.exit
        else:
            self.put("B", self.config + 0x264, dispatch[0])
            self.put("B", self.config + 0x295, dispatch[1])
            stack = self.stack - 8
            self.put("Q", stack + 0x68, self.config)
            self.put("f", self.context + 0x58, frame.partial)
            self.set(UC_X86_REG_RSP, stack)
            self.set(UC_X86_REG_RDI, self.module)
            self.set(UC_X86_REG_RSI, self.render)
            self.set(UC_X86_REG_RBX, self.context)
            self.set(UC_X86_REG_R14, self.origin)
            entry, end = 0xAC7E5, 0xAC84B
        self.cpu.emu_start(entry, end, count=100000)
        assert self.reg(UC_X86_REG_RIP) == end
        assert self.get("Q", self.render + 0x28) == (1,)
        assert self.get("16d", self.matrix_block) == IDENTITY
        assert len(self.draws) in (0, 7)
        if self.draws:
            color = self.draws[0][1]
            assert all(draw[1] == color for draw in self.draws)
            return (7, *color, *(value for draw in self.draws for value in draw[0]))
        return (0,)

    def stage_coordinates(self, current_view, previous_view, current_player, previous_player, distance_squared):
        def write_double(register, value):
            self.set(register, struct.unpack("<Q", struct.pack("<d", value))[0])

        stack = self.stack
        self.set(UC_X86_REG_RSP, stack)
        write_double(UC_X86_REG_XMM12, current_view[0])
        write_double(UC_X86_REG_XMM8, current_view[1])
        self.put("d", stack + 0x1A0, current_view[2])
        write_double(UC_X86_REG_XMM6, previous_view[0])
        self.put("d", stack + 0x190, previous_view[1])
        write_double(UC_X86_REG_XMM7, previous_view[2])
        self.cpu.emu_start(0xA8D94, 0xA8DC5, count=12)
        assert self.reg(UC_X86_REG_RIP) == 0xA8DC5

        write_double(UC_X86_REG_XMM11, current_player[0])
        write_double(UC_X86_REG_XMM6, current_player[1])
        write_double(UC_X86_REG_XMM13, current_player[2])
        write_double(UC_X86_REG_XMM7, previous_player[0])
        self.put("d", stack + 0x220, previous_player[1])
        self.put("d", stack + 0x210, previous_player[2])
        write_double(UC_X86_REG_XMM9, distance_squared)
        self.put("d", stack + 0x200, distance_squared / 16)
        self.cpu.emu_start(0xA9A5F, 0xA9ACB, count=24)
        assert self.reg(UC_X86_REG_RIP) == 0xA9ACB
        return self.get("8d", stack + 0x100)


class SkeletonDepthSample(SkeletonSample):
    def __init__(self, image):
        super().__init__(image)
        self.state = self.render + 0x130
        self.depth_trace = []
        self.put("Q", 0x465210, 0x49e208)
        self.composite_depth = CompositeDepthProbe(self, image, self.draw_box)
        target = self.framebuffer + 0x200
        self.put("2i", target + 0x20, 96, 64)
        self.put("B", target + 0x40, 1)
        self.put("Q", self.shaders + 0x188, self.shaders + 0x400)
        quad, = self.get("Q", 0x4a4e80)
        self.put("I", quad + 0x24, 74)
        for queue in (self.render, self.render + 0x30):
            table, = self.get("Q", queue + 8)
            page, = self.get("Q", table)
            self.put("16d", page, *IDENTITY)

        # Follow the original clear and instanced draw through their GL entry slots.
        self.cpu.mem_write(0xd31d0, image[0xd31d0:0xd3319])
        self.cpu.mem_write(0xae7c0, image[0xae7c0:0xaeab0])
        functions = self.base + 0x1a000
        self.put("Q", 0x4a4e70, functions)
        for index, (slot, callback) in enumerate(((0x48d5b8, self.clear_depth), (0x48d5a8, self.clear),
                                                  (0x48d5f0, lambda *_: self.observe("depth function")),
                                                  (functions + 0x70, self.draw_instanced))):
            address = self.exit + 0x600 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, callback)
        self.composite_depth.discard.watch_draw(functions + 0x70)
        for address in (0xdb660, 0xb0010, 0xd7d00):
            self.stub(address, lambda *_: None)
        for address, name in ((0xae2a0, "skeleton"), (0xd2500, "composite")):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, name=name: self.observe(name), begin=address, end=address)
        for slot, name in ((0x48d620, "enable test"), (0x48d600, "disable test")):
            address, = self.get("Q", slot)
            self.cpu.hook_add(UC_HOOK_CODE, self.toggle, name, begin=address, end=address)
        draw, = self.get("Q", 0x48d618)
        self.cpu.hook_add(UC_HOOK_CODE, self.draw_quad, begin=draw, end=draw)
        self.cpu.ctl_flush_tb()

    def restore_raster_bridges(self, image):
        for start, end in ((0xe1400, 0xe15b2), (0xd82d0, 0xd82e9)):
            self.cpu.mem_write(start, image[start:end])

    def depth_state(self):
        return (*self.get("I", self.state + 0x48), *self.get("B", self.state + 0x70),
                *self.get("I", self.state + 0x68))

    def observe(self, name):
        self.depth_trace.append((name, self.depth_state()))

    def toggle(self, _cpu, _address, _size, name):
        if self.reg(UC_X86_REG_RCX) == 0xb71:
            self.observe(name)

    def clear_depth(self, *_):
        assert self.reg(UC_X86_REG_XMM0) & 0xffffffffffffffff == 0x3ff0000000000000
        self.observe("clear depth value")

    def clear(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 0x4100
        self.observe("clear")

    def read_matrix(self, *args):
        if self.reg(UC_X86_REG_RCX) == self.shaders + 0x200:
            super().read_matrix(*args)

    def draw_box(self, *args):
        super().draw_box(*args)
        self.observe("CPU geometry")

    def draw_instanced(self, *_):
        assert tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX,
                                               UC_X86_REG_R8, UC_X86_REG_R9)) == (4, 36, 0x1403, 0)
        assert self.get("I", self.reg(UC_X86_REG_RSP) + 0x28) == (1,)
        self.observe("GPU geometry")

    def draw_quad(self, *_):
        if self.get("Q", self.reg(UC_X86_REG_RSP)) == (0xd28c6,):
            self.observe("outline quad")

    def verify_depth_handoff(self):
        dispositions = ("visible", "CPU culled", "GPU empty", "primary empty", "group disabled", "skeleton disabled")
        configurations = product(range(2), range(2), (0x200, 0x207), range(2), range(2), dispositions)
        checked = 0
        for test, write, function, outline, gpu, disposition in configurations:
            label = (test, write, function, outline, gpu, disposition)
            incoming = (test, write, function)
            self.composite_depth.begin(write)
            self.depth_trace.clear()
            self.put("I", self.state + 0x48, test)
            self.put("I", self.state + 0x68, function)
            self.put("Q", self.module + 0x2d0, int(disposition != "GPU empty"))
            self.put("4i", self.render + 0xcc, 0, 0, 96, 64)
            frame = Frame(distance_limit=1, distance_squared=2.0) if disposition == "CPU culled" else Frame()
            dispatch = (int(disposition != "group disabled"), int(disposition != "skeleton disabled"))
            self.run(frame, effect=1 - outline, compute=gpu, empty=disposition == "primary empty", dispatch=dispatch)
            checked += 1
            if not all(dispatch) or disposition == "primary empty":
                assert not self.depth_trace and self.depth_state() == incoming, (label, self.depth_trace)
                self.composite_depth.verify(write, ())
                continue

            expected = [("skeleton", incoming)]
            if outline:
                expected.extend((("clear depth value", incoming), ("clear", incoming)))
            geometry = 0 if disposition == ("GPU empty" if gpu else "CPU culled") else 7
            expected.extend([("GPU geometry" if gpu else "CPU geometry", incoming)] * geometry)
            outgoing, callers = incoming, ()
            if outline:
                expected.append(("composite", incoming))
                if test:
                    expected.append(("disable test", (0, write, function)))
                expected.append(("outline quad", (0, 0, function)))
                outgoing, callers = (0, 1, function), (0xae454,)
            assert self.depth_trace == expected and self.depth_state() == outgoing, (label, self.depth_trace, outgoing)
            self.composite_depth.verify(write, callers, geometry)
        return checked


class RecordLifecycleSample(Sample):
    module = Sample.base + 0x10000
    primary = Sample.base + 0x11000
    alternate = Sample.base + 0x12000
    camera = Sample.base + 0x13000
    player = Sample.base + 0x14000
    world = Sample.base + 0x15000

    def __init__(self, image):
        super().__init__(image)
        slots = self.get("8Q", 0x46CB60)
        image_base = slots[7] - 0xA87E0
        self.enabled, self.reload, self.disable, self.stage2 = (slots[i] - image_base for i in (2, 4, 6, 7))
        assert (self.enabled, self.reload, self.disable, self.stage2) == (0xB3910, 0xB3950, 0x490A0, 0xA87E0)
        self.client = self.context + 0x100
        self.camera_ref = self.context + 0x200
        self.put("Q", self.client, self.window)
        self.put("Q", self.context + 0x18, self.context + 0x210)
        self.put("Q", self.context + 0x210, self.player)
        self.put("Q", self.context + 0x20, self.camera_ref)
        self.put("Q", self.context + 0x38, self.context + 0x220)  # Empty player list.
        self.put("6d", self.camera + 0x140, 1, 2, 3, 4, 5, 6)
        self.put("3d", self.player + 0x140, 7, 8, 9)
        self.put("Q", self.base + 8, self.base + 0x1B000)
        self.put("Q", self.window + 0x310, self.exit + 0x100)
        self.put("Q", self.window + 0x420, self.exit + 0x110)
        self.stub(self.exit + 0x100, self.set_render_flag)
        self.stub(self.exit + 0x110, self.missing_world)
        for address in (0x3E750, 0x3E670, 0xAF1A0):
            self.stub(address, lambda *_: self.set(UC_X86_REG_RAX, 0))

    def set_render_flag(self, *_):
        self.render_flag = self.reg(UC_X86_REG_RDX) & 0xFF

    def missing_world(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0)

    def invoke(self, address):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.cpu.emu_start(address, self.exit, count=20000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def verify(self):
        for own, arrows, tags, model in product(range(2), repeat=4):
            for offset, value in ((0x264, own), (0x334, arrows), (0x23C, tags), (0x2A4, model)):
                self.put("B", self.config + offset, value)
            self.invoke(self.reload)
            self.invoke(self.enabled)
            assert self.reg(UC_X86_REG_RAX) & 0xFF == int(any((own, arrows, tags, model)))

        for world, camera in product(range(2), repeat=2):
            self.put("6Q", self.module + 0x258, self.primary, self.primary + 0x100, self.primary + 0x200,
                     self.alternate, self.alternate + 0x100, self.alternate + 0x200)
            self.put("Q", self.window + 0x70, self.world if world else 0)
            self.put("Q", self.camera_ref, self.camera if camera else 0)
            self.put("B", self.module + 0x28B, 0)
            self.put("B", self.config + 0x259, camera)
            before = self.get("6Q", self.module + 0x258)
            self.invoke(self.disable)
            assert self.get("6Q", self.module + 0x258) == before
            assert self.get("B", self.module + 0x28B) == (0,)
            self.invoke(self.stage2)
            assert self.get("B", self.module + 0x28B) == (1,)
            assert self.render_flag == camera
            if world and camera:
                assert self.get("6Q", self.module + 0x258) == (
                    self.primary, self.primary, self.primary + 0x200,
                    self.alternate, self.alternate, self.alternate + 0x200)
            else:
                assert self.get("6Q", self.module + 0x258) == before

        self.verify_retained_endpoints()
        self.verify_render_readiness()

    def verify_retained_endpoints(self):
        previous_slots = (0x2B0, 0x2B8, 0x2C0)
        current_slots = (0x2C8, 0x2D8, 0x2E8)
        bridge = self.world + 0x1000
        table = bridge + 0x1000
        self.put("Q", bridge, table)
        for wrapper, count in ((self.camera, 6), (self.player, 3)):
            self.put("2Q", wrapper, bridge, wrapper)
            self.put(f"{count}d", wrapper + 0x140, *([sys.float_info.max] * count))

        endpoint_reads = []

        def read_coordinate(slot):
            assert self.reg(UC_X86_REG_RCX) == bridge
            endpoint_reads.append((self.reg(UC_X86_REG_RDX), slot))
            value = struct.unpack("<Q", struct.pack("<d", len(endpoint_reads) + 0.25))[0]
            self.set(UC_X86_REG_XMM0, value)

        for index, slot in enumerate(previous_slots + current_slots):
            address = self.exit + 0x200 + index * 0x10
            self.put("Q", table + slot, address)
            self.stub(address, lambda *_, slot=slot: read_coordinate(slot))

        live_reads = []

        def read_missing_live_host(*_):
            live_reads.append(self.reg(UC_X86_REG_RCX))
            self.missing_world()

        # Client lookups would now return null, but the frame already holds both entities.
        for slot in (0x140, 0x148):
            address = self.exit + 0x200 + slot
            self.put("Q", self.window + 0x300 + slot, address)
            self.stub(address, read_missing_live_host)
        self.put("Q", self.window + 0x70, self.world)
        self.put("Q", self.camera_ref, self.camera)
        self.invoke(self.stage2)
        expected = ([(self.camera, slot) for slot in previous_slots + current_slots] +
                    [(self.player, slot) for slot in current_slots])
        assert endpoint_reads == expected and not live_reads, (endpoint_reads, live_reads)

        endpoint_reads.clear()
        self.invoke(self.stage2)
        assert not endpoint_reads and not live_reads, (endpoint_reads, live_reads)

        self.put("Q", self.camera_ref, 0)
        records = (self.primary, self.primary + 0x100, self.primary + 0x200,
                   self.alternate, self.alternate + 0x100, self.alternate + 0x200)
        self.put("6Q", self.module + 0x258, *records)
        self.invoke(self.stage2)
        assert self.get("6Q", self.module + 0x258) == records
        assert not endpoint_reads and not live_reads, (endpoint_reads, live_reads)

    def verify_render_readiness(self):
        slots = (0x110, 0x118, 0x120)
        caches = (0x50, 0x60, 0x70)
        frame_slots = (0x18, 0x10, 0x28, 0x20)
        refs = tuple(self.context + 0x240 + index * 8 for index in range(len(frame_slots)))
        objects = tuple(self.base + 0x18000 + index * 0x200 for index in range(len(slots)))
        reads = []
        available = list(objects)
        bridge = self.window + 0x200
        vtable = self.window + 0x300
        source = self.window + 0x800
        self.put("2Q", self.window, bridge, source)

        def read_role(index):
            dest, owner, instance = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
            assert (owner, instance) == (bridge, source)
            reads.append(slots[index])
            self.put("2Q", dest, available[index], 0)

        for index, slot in enumerate(slots):
            address = self.exit + 0x400 + index * 0x10
            self.put("Q", vtable + slot, address)
            self.stub(address, lambda *_, index=index: read_role(index))
        for address in (0xac9a6, 0xaca1f):
            self.cpu.hook_add(UC_HOOK_CODE, lambda cpu, *_: cpu.emu_stop(), begin=address, end=address)

        def run(missing_frame=None):
            reads.clear()
            for slot, ref in zip(frame_slots, refs, strict=True):
                self.put("Q", self.context + slot, ref)
                self.put("Q", ref, 0 if slot == missing_frame else self.camera)
            self.set(UC_X86_REG_RSP, self.stack - 8)
            self.set(UC_X86_REG_RBX, self.context)
            self.set(UC_X86_REG_R14, self.camera)
            self.cpu.emu_start(0xac2f1, 0xac58c, count=2000)
            return self.reg(UC_X86_REG_RIP), tuple(reads)

        for missing in frame_slots:
            for cache in caches:
                self.put("2Q", self.window + cache, 0, 0)
            assert run(missing) == ((0xac9a6, slots) if missing == 0x20 else (0xaca1f, ()))

        for index, missing in enumerate(slots):
            for cache in caches:
                self.put("2Q", self.window + cache, 0, 0)
            available[index] = 0
            assert run() == (0xac9a6, slots)
            assert run() == (0xac9a6, (missing,))
            available[index] = objects[index]
            assert run() == (0xac58c, (missing,))
            available[:] = (0, 0, 0)
            assert run() == (0xac58c, ())
            available[:] = objects

        outer_host = self.base + 0x1c000
        self.put("Q", outer_host, self.window)
        self.put("2Q", 0x466220, outer_host + 0x200, outer_host + 0x201)

        ordinary_reads = []

        def read_field(slot):
            ordinary_reads.append(slot)
            if slot in (0xe0, 0xe8):
                self.set(UC_X86_REG_RAX, 0)
            else:
                self.missing_world()

        ordinary_slots = (0x150, 0x140, 0x148, 0x108, 0xe0, 0xe8)
        for index, slot in enumerate(ordinary_slots):
            address = self.exit + 0x500 + index * 0x10
            self.put("Q", vtable + slot, address)
            self.stub(address, lambda *_, slot=slot: read_field(slot))
        self.stub(0x31d50, self.missing_world)

        owners = tuple(obj + 0x80 for obj in objects)
        for cache, obj, owner in zip(caches, objects, owners, strict=True):
            self.put("2Q", self.window + cache, obj, owner)
            self.put("I", owner + 8, 2)

        def refresh(address):
            self.put("Q", self.stack, self.exit)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, outer_host)
            self.cpu.emu_start(address, self.exit, count=20000)
            assert self.reg(UC_X86_REG_RIP) == self.exit

        refresh(0x30e70)
        assert not ordinary_reads
        for cache, obj, owner in zip(caches, objects, owners, strict=True):
            assert self.get("2Q", self.window + cache) == (obj, owner)
            assert self.get("I", owner + 8) == (2,)

        refresh(0x30f90)
        assert ordinary_reads == list(ordinary_slots)
        for cache, owner in zip(caches, owners, strict=True):
            assert self.get("2Q", self.window + cache) == (0, 0)
            assert self.get("I", owner + 8) == (1,)
        assert run() == (0xac58c, slots)


def cases():
    yield Frame()
    for flags in product(range(2), repeat=3):
        for overrides in product(range(2), repeat=2):
            yield Frame(flags=(0, 0, *flags, 0), roster_override=overrides[0], teammate_override=overrides[1])
    for flags in product(range(2), repeat=3):
        for show, enabled, hide in product(range(2), repeat=3):
            sneaking, excluded, invisible = flags
            yield Frame(show_invisible=show, exclusion_enabled=enabled, hide_excluded=hide,
                        flags=(sneaking, excluded, 0, 0, 0, invisible))
    for limit in (0, 3, -3, 46340, 46341, 65537, -(1 << 31), (1 << 31) - 1):
        for distance in (0, 8.9999, 9, 9.0001, 10, 1e10):
            yield Frame(distance_limit=limit, distance_squared=distance)
    for plane_index in range(6):
        for x in (-0.30001, -0.3, -0.29999, 0, 0.3):
            planes = [OPEN_PLANE] * 6
            planes[plane_index] = (1, 0, 0, 0)
            yield Frame(position=(x, 0, 0), previous=(x, 0, 0), origin=(0, 0, 0), planes=tuple(planes))
    for partial, pose in product((-0.25, 0, 0.25, 0.5, 1, 1.25),
                                 ((0, 0, 0, 0, 0), (180, 180, 0, 1, 1), (179, -179, 0.5, 1, 0),
                                  (315, 405, -18.125, 2, -0.5), (-360, 720, 99.5, 0.25, 1))):
        yield Frame(partial=partial, pose=pose)
    rng = random.Random(0xAEAB0)
    for _ in range(192):
        yield Frame(partial=rng.random(), position=tuple(rng.uniform(-100, 100) for _ in range(3)),
                    previous=tuple(rng.uniform(-100, 100) for _ in range(3)),
                    origin=tuple(rng.uniform(-100, 100) for _ in range(3)),
                    pose=tuple(rng.uniform(-1000, 1000) for _ in range(5)))


def check(executable, paths):
    frames = tuple(cases())
    inputs = "".join(" ".join(map(str, frame.trace_input())) + "\n" for frame in frames)
    output = subprocess.run([str(executable.resolve())], input=inputs, text=True,
                            capture_output=True, check=True).stdout.splitlines()
    assert len(output) == len(frames)
    for path in paths:
        image = path.read_bytes()
        # Vary the shared box RGB while keeping the independent GPU palette blue.
        palette = SkeletonSample(image)
        palette.put("B1x3f", palette.config + 0x296, 1, 0, 0, 1)
        for rgb in ((1, 0, 0), (0, 1, 0)):
            palette.put("3f", palette.config + 0x27C, *rgb)
            observed = palette.run(Frame())[1:5]
            assert observed == (*rgb, 1), (path, rgb, observed)
        sample = SkeletonSample(image)
        drawn_parts = 0
        for index, (frame, line) in enumerate(zip(frames, output, strict=True)):
            original = sample.run(frame)
            restored = tuple(map(float, line.split()))
            assert len(original) == len(restored), (path, index, frame, original, restored)
            assert original[:5] == restored[:5], (path, index, original[:5], restored[:5])
            for value_index, (left, right) in enumerate(zip(original[5:], restored[5:], strict=True)):
                assert math.isclose(left, right, rel_tol=2e-12, abs_tol=2e-12), (
                    path, index, value_index, left, right)
            drawn_parts += original[0]
        for effect, compute, empty in product(range(2), repeat=3):
            result = sample.run(Frame(), effect=effect, compute=compute, empty=empty)
            assert result[0] == (0 if empty or compute else 7)
            assert sample.effects == ((["begin-effect"] if not effect else []) +
                                      (["compute"] if compute else []) +
                                      (["end-effect", "composite"] if not effect else []))
        for enabled, skeleton, empty in product(range(2), repeat=3):
            result = sample.run(Frame(), empty=empty, dispatch=(enabled, skeleton))
            assert result[0] == (7 if enabled and skeleton and not empty else 0)
        for current_view, previous_view in product(((0, 0, 0), (3.25, -4.25, 20)), repeat=2):
            current_player = (44.75, -9.75, 2.125)
            previous_player = (25.75, -8.75, 0.125)
            staged = sample.stage_coordinates(current_view, previous_view, current_player, previous_player, 92)
            assert staged == (
                *(player - view for player, view in zip(current_player, current_view, strict=True)),
                *(player - view for player, view in zip(previous_player, previous_view, strict=True)),
                92, 5.75,
            )
        sample.verify_outline_clear()
        depth_cases = SkeletonDepthSample(image).verify_depth_handoff()
        RecordLifecycleSample(image).verify()
        print(f"{path.parent}: {len(frames)} cases, {drawn_parts} boxes, "
              f"8 effect-path cases, 2 outline clear cases, 8 draw dispatch cases, {depth_cases} depth handoffs, "
              "2 independent color cases, 4 coordinate cases, "
              "16 subscription cases, 4 phase-2 record lifecycle cases, "
              "3 phase-2 endpoint cases (9 cold reads, 0 warm, 0 without retained view), 16 phase-14 host gates, "
              "2 host refresh lifetime cases")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs="+", type=Path)
    args = parser.parse_args()
    check(args.executable, args.images)


if __name__ == "__main__":
    main()
