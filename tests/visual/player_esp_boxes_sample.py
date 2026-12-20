"""Replay the phase-14 player box and GPU record packing in both original images."""

import argparse
import sys
from itertools import product
import math
from pathlib import Path
import random
import struct
import subprocess
from tempfile import TemporaryDirectory
from typing import NamedTuple

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R12, UC_X86_REG_R14, UC_X86_REG_R15,
    UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDI,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
    UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

import tests.visual.item_esp_shaders_sample as shaders
from tests.visual.hud_blur_sample import StencilProbe
from tests.visual.item_esp_boxes_sample import CompositeDepthProbe
from tests.visual.notifications_differential import Sample
from tests.visual.player_esp_skeleton_coordinate_sample import restored_shader_sources
from tests.visual.player_esp_skeleton_sample import (
    ASSOCIATED_RGB, DEFAULT_RGB, Frame, IDENTITY, OPEN_PLANE, ROSTER_RGB,
    SkeletonSample, TEAM_RGB,
)


DYNAMIC_RGB = (0.875, 0.375, 0.125)
MODEL_RGB = (0.5, 0.75, 1.0)
SKELETON_RGB = (0.125, 0.25, 0.5)
BOX_VERTICES = (0, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 1, 0, 1, 1, 1, 0, 1, 1)
BOX_INDICES = (1, 0, 3, 1, 3, 2, 4, 5, 6, 4, 6, 7, 4, 7, 3, 4, 3, 0,
               1, 2, 6, 1, 6, 5, 3, 7, 6, 6, 2, 3, 4, 0, 1, 4, 1, 5)


class Case(NamedTuple):
    frame: Frame = Frame()
    mode: int = 2
    effect: int = 1
    width: float = 1.25
    fixed: int = 0

    def trace_input(self):
        frame = self.frame
        return (self.mode, self.effect, self.width, frame.distance_limit, frame.show_invisible,
                frame.exclusion_enabled & frame.hide_excluded, self.fixed, frame.roster_override,
                frame.teammate_override, *DEFAULT_RGB, *ASSOCIATED_RGB, *ROSTER_RGB, *TEAM_RGB,
                *DYNAMIC_RGB, *(value for plane in frame.planes for value in plane), *frame.position,
                *frame.previous, frame.distance_squared, *frame.flags)


def configure(sample, case, record):
    frame = case.frame
    config = sample.config
    sample.put("B", config + 0x278, case.fixed)
    sample.put("iB", config + 0x26C, frame.distance_limit, frame.show_invisible)
    sample.put("i", config + 0x274, case.mode)
    sample.put("f", config + 0x28C, case.width)
    sample.put("3f", config + 0x27C, *DEFAULT_RGB)
    sample.put("3f", config + 0x688, *ASSOCIATED_RGB)
    sample.put("3f", config + 0x698, *ROSTER_RGB)
    sample.put("3f", config + 0x6AC, *TEAM_RGB)
    sample.put("i", config + 0x6C4, case.effect)
    sample.put("B", config + 0x618, frame.exclusion_enabled)
    sample.put("B", config + 0x624, frame.hide_excluded)
    sample.put("B", config + 0x695, frame.roster_override)
    sample.put("B", config + 0x6AA, frame.teammate_override)
    sample.put("3f", record + 0x60, *DYNAMIC_RGB)
    sample.put("6d", record + 0x70, *frame.position, *frame.previous)
    sample.put("d", record + 0xA8, frame.distance_squared)
    sample.put("B", record + 0xEC, frame.flags[0])
    sample.put("5B", record + 0xF1, *frame.flags[1:])


class BoxSample(SkeletonSample):
    def __init__(self, image):
        super().__init__(image)
        self.put("Q", self.shaders + 0x138, self.shaders + 0x400)
        self.put("Q", self.shaders + 0x188, self.shaders + 0x500)
        self.put("Q", self.framebuffer + 0x60, self.framebuffer + 0x300)
        self.put("Q", self.framebuffer + 0x70, self.framebuffer + 0x400)
        self.put("Q", self.module + 0x250, self.mesh)
        self.put("iQ", self.module + 0x2B4, 7, 0)
        self.put("Q", self.module + 0x2D0, 19)
        for slot, callback in (
            (0x48D620, lambda *_: self.raster.append(("enable", self.reg(UC_X86_REG_RCX)))),
            (0x48D600, lambda *_: self.raster.append(("disable", self.reg(UC_X86_REG_RCX)))),
            (0x48D5D8, lambda *_: self.raster.append(("cull", self.reg(UC_X86_REG_RCX)))),
            (0x48D688, lambda *_: self.raster.append(
                ("offset", self.float_arg(UC_X86_REG_XMM0), self.float_arg(UC_X86_REG_XMM1)))),
        ):
            address = self.exit + 0x280 + (slot - 0x48D5D8)
            self.put("Q", slot, address)
            self.stub(address, callback)
        self.stub(0x30D970, self.scalar)
        self.stub(0x30D940, self.flag)
        self.stub(0xD1210, self.bind_target)
        self.stub(0xD2500, self.composite)
        self.stub(0xE1400, self.blend_enable)
        self.stub(0xE1560, self.blend_func)
        for address in (0xDB660, 0xB0010, 0xD7D00):
            self.stub(address, lambda *_: None)
        self.stub(0xD7E30, self.instanced_draw)

    def float_arg(self, register):
        return struct.unpack("<f", self.reg(register).to_bytes(16, "little")[:4])[0]

    def scalar(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.shaders + 0x400
        (slot,) = self.get("I", self.reg(UC_X86_REG_RDX))
        self.uniforms[slot] = self.float_arg(UC_X86_REG_XMM2)

    def flag(self, *_):
        (slot,) = self.get("I", self.reg(UC_X86_REG_RDX))
        if self.reg(UC_X86_REG_RCX) == self.shaders + 0x500:
            assert slot == 42
            self.type = self.reg(UC_X86_REG_R8)
            return
        assert self.reg(UC_X86_REG_RCX) == self.shaders + 0x400
        self.uniforms[slot] = self.reg(UC_X86_REG_R8) & 1

    def read_matrix(self, *_):
        if self.reg(UC_X86_REG_RCX) == self.shaders + 0x500:
            assert self.get("I", self.reg(UC_X86_REG_RDX)) == (1,)
            assert self.get("16d", self.reg(UC_X86_REG_R8)) == IDENTITY
        else:
            super().read_matrix()

    def instanced_draw(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.mesh
        assert tuple(self.reg(reg) for reg in (UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)) == (4, 36, 0x1403)
        assert self.get("QI", self.reg(UC_X86_REG_RSP) + 0x28) == (0, 19)
        self.gpu_draws.append(self.type)

    def bind_target(self, *_):
        self.target = self.reg(UC_X86_REG_RCX) - self.framebuffer

    def blend_enable(self, *_):
        if self.reg(UC_X86_REG_RDX) == 0xBE2:
            self.blending = bool(self.reg(UC_X86_REG_R8) & 1)

    def blend_func(self, *_):
        self.blend = (self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8))

    def composite(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.framebuffer + 0x200
        assert self.reg(UC_X86_REG_RDX) == self.shaders + 0x138
        assert self.blending
        self.passes.append(tuple(self.uniforms[slot] for slot in (4, 21, 25, 26)))
        self.targets.append((self.target, self.blend))

    def run(self, case, *, compute=False, dispatch=None):
        self.draws, self.effects, self.passes, self.targets, self.raster, self.gpu_draws = [], [], [], [], [], []
        self.blending, self.target, self.type = False, 0, None
        self.blend, self.uniforms = (0x302, 0x303), {}
        self.put("B", self.render + 0x261, 0)
        self.put("24f", self.planes, *(value for plane in case.frame.planes for value in plane))
        configure(self, case, self.record)
        self.put("B", self.render + 0x12C, int(compute))
        empty = dispatch and dispatch[2]
        self.put("Q", self.module + 0x260, self.record if empty else self.record + 0x100)
        if dispatch is None:
            self.put("Q", self.stack, self.exit)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, self.module)
            self.set(UC_X86_REG_RDX, self.render)
            entry, end = 0xAD9B0, self.exit
        else:
            self.put("B", self.config + 0x264, dispatch[0])
            self.put("B", self.config + 0x271, dispatch[1])
            self.put("B", self.config + 0x295, 0)
            stack = self.stack - 8
            self.put("Q", stack + 0x68, self.config)
            self.set(UC_X86_REG_RSP, stack)
            self.set(UC_X86_REG_RDI, self.module)
            self.set(UC_X86_REG_RSI, self.render)
            self.set(UC_X86_REG_RBX, self.context)
            entry, end = 0xAC7E5, 0xAC84B
        self.cpu.emu_start(entry, end, count=100000)
        assert self.reg(UC_X86_REG_RIP) == end
        assert self.get("Q", self.render + 0x28) == (1,)
        assert self.get("16d", self.matrix_block) == IDENTITY
        assert len(self.draws) <= 1
        values = (*self.draws[0][1], *self.draws[0][0]) if self.draws else ()
        return (len(self.passes), *(value for args in self.passes for value in args), len(self.draws), *values)


class BoxDepthSample(BoxSample):
    def __init__(self, image, version):
        super().__init__(image)
        version_slot, bindings, functions = (self.base + offset for offset in (0x2d210, 0x2d220, 0x2e000))
        self.put("Q", 0x465210, version_slot)
        self.put("I", version_slot, version)
        self.depth = CompositeDepthProbe(self, image, self.draw_box)
        self.put("2Q", self.render + 0xa0, bindings, bindings + 8)
        self.put("Q", bindings, bindings + 0x100)
        self.put("Q", 0x4a4e70, functions)
        source = self.framebuffer + 0x200
        self.put("2i", source + 0x20, 96, 64)
        self.put("I", source + 0x2c, 70)
        self.put("B", source + 0x40, 1)
        for begin, end in ((0xd1560, 0xd1610), (0xd31d0, 0xd3319), (0xd7e30, 0xd7e5d)):
            self.cpu.mem_write(begin, image[begin:end])
        self.stub(0xd8080, lambda *_: None)
        self.stub(0x1c810, self.pop_view)
        for index, (slot, callback) in enumerate((
            (0x48d5a8, self.clear), (0x48d5b8, self.clear_depth),
            (0x48d5f0, self.depth_function_change), (functions + 0x70, self.draw_instanced),
        )):
            address = self.exit + 0x1100 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, callback)
        for slot, enabled in ((0x48d620, True), (0x48d600, False), (0x48d618, None)):
            address, = self.get("Q", slot)
            self.cpu.hook_add(UC_HOOK_CODE, self.track_draw if enabled is None else self.track_depth_test,
                              user_data=enabled, begin=address, end=address)
        self.depth.discard.watch_draw(functions + 0x70)
        self.cpu.ctl_flush_tb()

    def restore_raster_bridges(self, image):
        self.cpu.mem_write(0xe1400, image[0xe1400:0xe15a0])

    def pop_view(self, *_):
        address = self.reg(UC_X86_REG_RCX) + 0x28
        self.put("Q", address, self.get("Q", address)[0] - 1)

    def state(self):
        enabled, = self.get("I", self.render + 0x178)
        function, write = self.get("I4xB", self.render + 0x198)
        return enabled, write, function

    def return_address(self):
        return self.get("Q", self.reg(UC_X86_REG_RSP))[0]

    def track_depth_test(self, _cpu, _address, _size, enabled):
        if self.reg(UC_X86_REG_RCX) == 0xb71:
            self.events.append(("test", self.return_address() - 5, enabled))

    def depth_function_change(self, *_):
        self.events.append(("comparator", self.reg(UC_X86_REG_RCX)))

    def clear_depth(self, *_):
        assert self.return_address() == 0xd32e9
        self.events.append(("clear depth", self.reg(UC_X86_REG_XMM0) & 0xffffffffffffffff))

    def clear(self, *_):
        assert self.return_address() == 0xadacb and self.get("I", self.render + 0x118) == (70,)
        self.events.append(("clear source", self.reg(UC_X86_REG_RCX), self.state()))

    def track_draw(self, *_):
        self.events.append(("quad" if self.return_address() == 0xd28c6 else "CPU", self.state()))
        self.cull_at_draw.append(self.cull_face())

    def draw_instanced(self, *_):
        assert self.return_address() == 0xd7e57
        assert tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)) == (
            4, 36, 0x1403, 0)
        assert self.get("I", self.reg(UC_X86_REG_RSP) + 0x28) == (19,)
        self.events.append(("GPU", self.state()))
        self.cull_at_draw.append(self.cull_face())

    def cull_face(self):
        return next((entry[1] for entry in reversed(self.raster) if entry[0] == "cull"), None)

    def read_matrix(self, *_):
        if self.reg(UC_X86_REG_RCX) != self.shaders + 0x400:
            super().read_matrix(*_)

    def check_depth(self, case, *, compute, incoming, dispatch, admitted):
        enabled, write, function = incoming
        self.events = []
        self.cull_at_draw = []
        self.depth.begin(write)
        self.put("I", self.render + 0x178, enabled)
        self.put("I", self.render + 0x198, function)
        self.put("16d", self.base + 0x2b000, *IDENTITY)
        self.run(case, compute=compute, dispatch=dispatch)
        callers, expected = (), []
        if admitted:
            expected.append(("GPU" if compute else "CPU", incoming))
        if admitted and (not case.effect or case.mode == 3):
            callers = (0xadc90,) if case.effect else (0xae0fd, 0xae200)
            expected[:0] = [("clear depth", 0x3ff0000000000000), ("clear source", 0x4100, incoming)]
            if not enabled:
                expected.append(("test", 0xadb5e, True))
            expected.append(("test", 0xd2829, False))
            expected.extend(("quad", (0, 0, function)) for _ in callers)
        assert self.events == expected, (case, compute, incoming, dispatch, self.events)
        assert self.state() == ((0, 1, function) if callers else incoming)
        assert self.cull_at_draw == [0x404] * admitted + [0x405] * len(callers), self.cull_at_draw
        assert self.cull_face() == (0x405 if admitted else None), self.raster
        self.depth.verify(write, callers, geometry=int(admitted))


def check_box_depth(image, version):
    sample = BoxDepthSample(image, version)
    functions, = sample.get("Q", 0x4a4e70)
    stencil = StencilProbe(sample)
    stencil.watch_draw(0x48d618)
    stencil.watch_draw(functions + 0x70)
    for compute, (mode, effect), enabled, write, function in product(
        (False, True), ((2, 1), (3, 1), (2, 0), (3, 0)), (0, 1), (0, 1), (0x200, 0x204)
    ):
        stencil.begin(sample.render, bool(write))
        sample.check_depth(Case(mode=mode, effect=effect), compute=compute, incoming=(enabled, write, function),
                           dispatch=(1, 1, 0), admitted=True)
        stencil.verify(bool(write), (4,) + (5,) * (int(mode == 3) if effect else 2))
    for compute, (mode, dispatch) in product((False, True), (
        (3, (0, 1, 0)), (3, (1, 0, 0)), (3, (1, 1, 1)), (1, (1, 1, 0))
    )):
        stencil.begin(sample.render, compute)
        sample.check_depth(Case(mode=mode, effect=0), compute=compute, incoming=(1, 0, 0x204),
                           dispatch=dispatch, admitted=False)
        stencil.verify(compute, ())


class GpuPackSample(Sample):
    module = Sample.base + 0x10000
    record = Sample.base + 0x12000
    vector = Sample.base + 0x13000
    allocated = Sample.base + 0x14000

    def __init__(self, image):
        super().__init__(image)
        self.put("QI", self.module + 0x250, self.module, 0)
        self.put("I", self.module + 0x28C, 11)
        self.put("2Q", self.vector, self.record, self.record + 0x100)
        self.stub(0xD7D00, lambda *_: None)

    def line_height(self, *_):
        self.set(UC_X86_REG_XMM0, struct.unpack("<I", struct.pack("<f", 8.0))[0])

    def allocate(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 0xB0
        self.set(UC_X86_REG_RAX, self.allocated)

    def run(self, case):
        configure(self, case, self.record)
        self.put("Q", self.stack, self.exit)
        self.put("Q", self.stack + 0x28, self.vector)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.cpu.emu_start(0xACA60, 0xAD465, count=50000)
        assert self.reg(UC_X86_REG_RIP) == 0xAD465 and self.reg(UC_X86_REG_R9) == 0xB0
        assert self.get("Q", self.reg(UC_X86_REG_RSP) + 0x20) == (self.allocated,)
        expected = tuple(struct.unpack("<4f", struct.pack("<4f", *position, 0.0))
                         for position in (case.frame.position, case.frame.previous))
        assert self.get("8f", self.allocated + 0x30) == (*expected[0], *expected[1])
        assert self.get("I", self.allocated + 0x94) == (case.frame.flags[0],)
        return self.get("4f", self.allocated + 0x10)


class GpuPublicationSample(GpuPackSample):
    render = Sample.base + 0x16000
    shaders = Sample.base + 0x17000

    def __init__(self, image, version):
        super().__init__(image)
        self.put("2Q", self.module + 0x258, self.record, self.record + 0x100)
        self.put("Q", self.render + 0x240, self.module)
        self.put("Q", self.shaders + 0x198, self.shaders + 0x400)
        self.put("Q", 0x465210, self.render + 0x400)
        self.put("I", self.render + 0x400, version)
        self.stub(0x30E910, lambda *_: self.set(UC_X86_REG_RAX, self.shaders))
        self.stub(0xD7D40, self.upload)
        for address in (0x30DB30, 0x30D940, 0x30D970, 0x30DD30, 0x4226E0):
            self.stub(address, lambda *_: None)
        self.uploads = []

    def upload(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.module
        assert self.reg(UC_X86_REG_RDX) == 0x90D2
        assert self.reg(UC_X86_REG_R8) == 0
        size = self.reg(UC_X86_REG_R9)
        address, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        if size:
            assert size == 0xB0 and address == self.allocated
            self.uploads.append(self.get("12f", address))
        else:
            assert address == 0
            self.uploads.append(())

    def consume(self, pending=None):
        if pending is not None:
            self.put("B", self.module + 0x28B, pending)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, self.render)
        self.cpu.emu_start(0xAC070, 0xAC0FC, count=50000)
        assert self.reg(UC_X86_REG_RIP) == 0xAC0FC
        assert self.get("B", self.module + 0x28B) == (0,)

    def check_screen_to_world(self):
        configure(self, Case(mode=1, fixed=1), self.record)
        self.put("B", self.config + 0x264, 1)
        self.put("B", self.config + 0x271, 1)
        self.put("Q", self.module + 0x250, 0)
        self.put("I", self.module + 0x28c, 0)
        self.consume(1)
        assert not self.uploads and self.get("Q", self.module + 0x250) == (self.module,)

        # The next stage 2 supplies a buffer while the only box is still 2D.
        self.put("I", self.module + 0x28c, 11)
        self.consume(1)
        assert len(self.uploads) == 1 and self.uploads[0][4:8] == (*DEFAULT_RGB, 0.5)
        self.put("I", self.config + 0x274, 3)
        self.consume(0)
        assert len(self.uploads) == 1 and self.get("Q", self.module + 0x2d0) == (1,)

    def check_publications(self):
        configure(self, Case(fixed=1), self.record)
        self.put("B3x3f", self.config + 0x2B0, 1, *MODEL_RGB)
        self.put("B1x3f", self.config + 0x296, 1, *SKELETON_RGB)
        self.consume(0)
        assert not self.uploads
        self.consume(1)
        fixed = (0.25, 0.375, 0.5, 1, *DEFAULT_RGB, 0.5, 0.125, 0.25, 0.5, 1)
        assert self.uploads == [fixed]
        assert self.get("Q", self.module + 0x2D0) == (1,)

        # The same publication keeps all three colors after settings change.
        frame = Frame(flags=(1, 1, 0, 0, 0, 1), exclusion_enabled=1, hide_excluded=1)
        configure(self, Case(frame=frame, fixed=0, effect=0), self.record)
        self.put("B", self.config + 0x2B0, 0)
        self.put("B", self.config + 0x296, 0)
        self.consume(0)
        assert self.uploads == [fixed]
        self.consume(1)
        dimmed = tuple(component * 0.5 for component in DYNAMIC_RGB)
        dynamic = (*dimmed, 1, *dimmed, 1, *DYNAMIC_RGB, 1)
        assert self.uploads == [fixed, dynamic]
        assert self.get("Q", self.module + 0x2D0) == (1,)

        self.put("I", self.module + 0x28C, 0)
        self.consume(1)
        assert self.uploads == [fixed, dynamic]
        assert self.get("Q", self.module + 0x2D0) == (1,)
        self.put("I", self.module + 0x28C, 11)
        self.put("Q", self.module + 0x260, self.record)
        self.consume(1)
        assert self.uploads == [fixed, dynamic, ()]
        assert self.get("Q", self.module + 0x2D0) == (0,)

    def check_colors(self):
        self.put("Q", self.module + 0x260, self.record + 0x100)
        for flags, overrides, fixed, effect in product(
                product(range(2), repeat=3), product(range(2), repeat=2),
                product(range(2), repeat=3), (0, -1)):
            teammate, roster, associated = flags
            roster_override, teammate_override = overrides
            fixed_model, fixed_box, fixed_skeleton = fixed
            frame = Frame(flags=(0, 1, *flags, 1), roster_override=roster_override,
                          teammate_override=teammate_override, exclusion_enabled=1, hide_excluded=1)
            configure(self, Case(frame=frame, mode=2 if effect else 3, fixed=fixed_box, effect=effect), self.record)
            self.put("B3x3f", self.config + 0x2B0, fixed_model, *MODEL_RGB)
            self.put("B1x3f", self.config + 0x296, fixed_skeleton, *SKELETON_RGB)
            if roster and roster_override:
                model = box = skeleton = ROSTER_RGB
            elif teammate and teammate_override:
                model = box = skeleton = TEAM_RGB
            elif associated:
                model = box = skeleton = ASSOCIATED_RGB
            else:
                model = MODEL_RGB if fixed_model else DYNAMIC_RGB
                box = DEFAULT_RGB if fixed_box else DYNAMIC_RGB
                skeleton = SKELETON_RGB if fixed_skeleton else DYNAMIC_RGB
            self.consume(1)
            expected_box = (*box, 0.5) if effect else (*(c * 0.5 for c in box), 1.0)
            assert self.uploads[-1] == (*(c * 0.5 for c in model), 1.0, *expected_box, *skeleton, 1.0)

    def check_fields(self):
        tag = self.base + 0x1D000
        configure(self, Case(), self.record)
        self.put("Q", self.module + 0x260, self.record + 0x100)
        self.put("Q", self.record, tag)
        self.put("f12x3f", tag + 0x3C, 21.25, 5.25, 3.25, 4.75)
        self.put("11f", self.record + 0xB0, *range(1, 12))
        self.put("f5B", self.record + 0xE8, 1.8125, 1, 2, 3, 4, 5)
        self.put("i", self.record + 0xF8, -3)
        for enabled, health, absorption, distance, scale in product(range(2), repeat=5):
            self.put("B", self.config + 0x23C, enabled)
            self.put("3B", self.config + 0x25A, scale, health, distance)
            self.put("Q", tag + 0x28, tag if absorption else 0)
            self.consume(1)
            width = 21.25 + 4
            if health:
                width += 5.25 + 2
                if absorption:
                    width += 3.25 + 2
            if distance:
                width += 4.75 + 2
            assert self.get("17f7I", self.allocated + 0x50) == (
                10, 11, 8, 9, 1, 2, 8, 9, 4, 5, 6, 7, -3, 3,
                math.ceil(width) * 0.5 if enabled else 0, 5, 1.8125, 1, 3, 4, 5, 2, scale, 0,
            )


class GpuPublicationLifecycleSample(GpuPublicationSample):
    refs = Sample.base + 0x18000
    player = Sample.base + 0x19000
    camera = Sample.base + 0x1A000
    alternate = Sample.base + 0x1B000
    subscriptions = Sample.base + 0x1C000

    def __init__(self, image, version):
        super().__init__(image, version)
        self.put("Q", 0x465680, self.refs + 0x40)
        self.put("Q", 0x49EA48, self.subscriptions)
        self.put("B", self.subscriptions + 0x1D6, 1)
        self.put("3Q", self.subscriptions + 2 * 24, self.subscriptions + 0x200,
                 self.subscriptions + 0x208, self.subscriptions + 0x208)
        self.put("Q", self.subscriptions + 0x200, self.module)
        self.put("Q", self.module, self.subscriptions + 0x300)
        self.put("Q", self.subscriptions + 0x338, 0xA87E0)
        self.put("i", 0x49EAE4, 0)
        self.put("2Q", self.module + 0x260, self.record + 0x100, self.record + 0x200)
        self.put("3Q", self.module + 0x270, self.alternate, self.alternate + 0x100, self.alternate + 0x200)
        self.put("6d", self.camera + 0x140, 1, 2, 3, 4, 5, 6)
        self.put("3d", self.player + 0x140, 7, 8, 9)
        self.put("Q", self.window + 0x310, self.exit + 0x100)
        self.frame_count = 0
        self.phase2_calls = 0
        self.stub(self.exit + 0x100, self.phase2_finish)
        self.stub(0x31530, self.build_frame)
        self.stub(0xE8D20, lambda *_: self.set(UC_X86_REG_RAX, self.refs + 0x100))
        for address in (0x30E70, 0x30F90, 0x3E750, 0x3E670, 0xAF1A0):
            self.stub(address, lambda *_: self.set(UC_X86_REG_RAX, 0))

    def phase2_finish(self, *_):
        self.phase2_calls += 1

    def build_frame(self, *_):
        frame = self.reg(UC_X86_REG_RCX)
        self.put("5Q", frame + 8, self.context + 0x100, self.refs, self.refs + 8, self.refs + 16, self.refs + 24)
        self.put("Q", frame + 0x38, self.refs + 0x30)
        self.frame_count += 1

    def world_frame(self, tick, *, player=True, world=True, settings=True, camera=True, subscribed=True):
        self.put("4Q", self.refs, self.refs + 0x200 if world else 0, self.player if player else 0,
                 self.camera if camera else 0, self.refs + 0x300 if settings else 0)
        self.put("Q", self.window + 0x70, self.get("Q", self.refs)[0])
        self.put("B", self.subscriptions + 0x1CA, subscribed)
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.set(UC_X86_REG_RSI, self.context)
        self.set(UC_X86_REG_RDI, self.context)
        self.set(UC_X86_REG_RBP, 0)
        self.set(UC_X86_REG_RAX, tick)
        self.cpu.emu_start(0x2DF61, 0x2DFE0, count=30000)
        assert self.reg(UC_X86_REG_RIP) == 0x2DFE0 and self.get("i", 0x49EAE4) == (tick,)
        if player and world and settings and subscribed:
            self.put("Q", self.context + 0x20, self.refs + 16)
            self.put("Q", self.stack, self.exit)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, self.context)
            self.set(UC_X86_REG_RDX, 0)
            end = 0x664F if camera else self.exit
            self.cpu.emu_start(0x6250, end, count=1000)
            assert self.reg(UC_X86_REG_RIP) == end
            if camera:
                self.consume()

    def verify(self):
        configure(self, Case(fixed=1), self.record)
        original_groups = self.get("6Q", self.module + 0x258)
        for tick, ref in enumerate(("player", "world", "settings", "subscribed"), 1):
            self.world_frame(tick, **{ref: False})
            self.world_frame(tick)
            assert self.phase2_calls == 0 and not self.uploads
            assert self.get("6Q", self.module + 0x258) == original_groups
            assert self.get("B", self.module + 0x28B) == (0,)

        self.world_frame(5, camera=False)
        assert self.phase2_calls == 1 and not self.uploads
        assert self.get("6Q", self.module + 0x258) == original_groups
        assert self.get("B", self.module + 0x28B) == (1,)
        configure(self, Case(fixed=0), self.record)
        self.world_frame(5)
        assert len(self.uploads) == 1 and self.uploads[-1][4:8] == (*DYNAMIC_RGB, 0.5)
        configure(self, Case(fixed=1), self.record)
        self.world_frame(5)
        assert self.phase2_calls == 1 and len(self.uploads) == 1

        self.put("Q", self.module + 0x250, 0)
        self.put("Q", self.render + 0x240, 0)
        self.world_frame(6, camera=False)
        self.world_frame(6)
        assert self.get("Q", self.module + 0x2D0) == (1,) and len(self.uploads) == 1
        self.put("Q", self.render + 0x240, self.module)
        self.world_frame(6)
        assert self.get("Q", self.module + 0x250) == (self.module,) and len(self.uploads) == 1

        self.world_frame(7, camera=False)
        self.world_frame(8, player=False)
        assert self.get("B", self.module + 0x28B) == (1,)
        self.world_frame(8)
        assert self.phase2_calls == 3 and len(self.uploads) == 2
        assert self.uploads[-1][4:8] == (*DEFAULT_RGB, 0.5)
        assert self.get("6Q", self.module + 0x258) == original_groups

        self.world_frame(9)
        assert self.phase2_calls == 4 and self.frame_count == 9 and self.uploads[-1] == ()
        assert self.get("Q", self.module + 0x2D0) == (0,)


class RecordGroupingSample(Sample):
    module = Sample.base + 0x10000
    primary = Sample.base + 0x11000
    alternate = Sample.base + 0x12000
    entry = Sample.base + 0x13000
    player = Sample.base + 0x14000
    bridge = Sample.base + 0x15000

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", self.entry, self.player)
        self.put("2Q", self.player, self.bridge, self.player)
        self.put("Q", self.player + 0x28, self.player)
        self.put("Q", self.player + 0x38, self.player)
        self.put("i", self.player + 0xD0, 17)
        self.put("Q", self.bridge, self.bridge + 0x400)
        self.put("Q", self.bridge + 0x790, self.exit + 0x100)
        self.put("2Q", self.bridge + 0x630, self.exit + 0x110, self.exit + 0x120)
        self.stub(self.exit + 0x100, self.read_entity_color)
        self.stub(self.exit + 0x110, lambda *_: self.set(UC_X86_REG_XMM0, 0x41900000))
        self.stub(self.exit + 0x120, lambda *_: self.set(UC_X86_REG_XMM0, 0xC1200000))
        self.stub(0x52D10, lambda *_: None)
        self.stub(0x4643C0, self.copy)

    def read_entity_color(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.bridge and self.reg(UC_X86_REG_R8) == self.player
        self.put("3f", self.reg(UC_X86_REG_RCX), *DYNAMIC_RGB)

    def copy(self, *_):
        dest, source, count = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        self.cpu.mem_write(dest, bytes(self.cpu.mem_read(source, count)))

    def verify(self):
        for roster, teammate, excluded, hide_roster, hide_teammate, classify, hide_classified in product(
                range(2), repeat=7):
            stack = self.stack - 8
            self.put("6Q", self.module + 0x258, self.primary, self.primary, self.primary + 0x100,
                     self.alternate, self.alternate, self.alternate + 0x100)
            self.put("2B", stack + 0x44, excluded, roster)
            self.put("3f", stack + 0xF0, 0.0, 0.0, 0.0)
            self.put("2f", stack + 0x154, 0.0, 0.0)
            for offset, value in ((0x6A4, hide_roster), (0x6B8, hide_teammate), (0x618, classify),
                                  (0x624, hide_classified), (0x278, roster), (0x296, teammate),
                                  (0x2B0, excluded)):
                self.put("B", self.config + offset, value)
            self.set(UC_X86_REG_RSP, stack)
            self.set(UC_X86_REG_RCX, self.config)
            self.set(UC_X86_REG_R12, teammate)
            self.set(UC_X86_REG_R15, self.entry)
            self.cpu.emu_start(0xA96B1, 0xA9969, count=1000)
            assert self.reg(UC_X86_REG_RIP) == 0xA9969
            hidden = roster and hide_roster or teammate and hide_teammate or excluded and classify and hide_classified
            assert self.reg(UC_X86_REG_R14) & 0xFF == hidden

            self.cpu.emu_start(0xA9A2B, 0xA9A5F, count=1000)
            assert self.reg(UC_X86_REG_RIP) == 0xA9A5F
            self.cpu.emu_start(0xA9BD4, 0xA9C3E, count=1000)
            assert self.reg(UC_X86_REG_RIP) == 0xA9C3E
            self.set(UC_X86_REG_RSI, self.module)
            self.cpu.emu_start(0xAA04F, 0xAA2FC, count=1000)
            assert self.reg(UC_X86_REG_RIP) == 0xAA2FC
            assert self.get("Q", self.module + 0x260) == (self.primary if hidden else self.primary + 0x100,)
            assert self.get("Q", self.module + 0x278) == (self.alternate + 0x100,)
            for record in ((self.alternate,) if hidden else (self.primary, self.alternate)):
                assert self.get("3f", record + 0x60) == DYNAMIC_RGB
                assert self.get("2f", record + 0xC4) == (18, -10)


def cases():
    for mode, effect, fixed in product((2, 3), (0, 1, 2), (0, 1)):
        yield Case(mode=mode, effect=effect, fixed=fixed)
    for flags, overrides, effect, fixed in product(product(range(2), repeat=3), product(range(2), repeat=2),
                                                  (0, 1), (0, 1)):
        yield Case(Frame(flags=(0, 0, *flags, 0), roster_override=overrides[0], teammate_override=overrides[1]),
                   effect=effect, fixed=fixed)
    for flags, filters in product(product(range(2), repeat=3), repeat=2):
        sneaking, excluded, invisible = flags
        show, enabled, hide = filters
        yield Case(Frame(flags=(sneaking, excluded, 0, 0, 0, invisible), show_invisible=show,
                         exclusion_enabled=enabled, hide_excluded=hide))
    for limit, distance in product((0, -3, 3, 46340, 46341, 65537, -(1 << 31), (1 << 31) - 1),
                                   (0, 8.9999, 9, 9.0001, 10, 1e10)):
        yield Case(Frame(distance_limit=limit, distance_squared=distance))
    for plane_index, x in product(range(6), (-0.30001, -0.3, -0.29999, 0, 0.3)):
        planes = [OPEN_PLANE] * 6
        planes[plane_index] = (1, 0, 0, 0)
        yield Case(Frame(position=(x, 0, 0), previous=(x, 0, 0), planes=tuple(planes)))
    yield Case(Frame(position=(0.5, 1.25, 2.5), previous=(2.0**54, 2.0**55, 2.0**56)))
    rng = random.Random(0xAD9B0)
    for _ in range(128):
        yield Case(Frame(position=tuple(rng.uniform(-100, 100) for _ in range(3)),
                         previous=tuple(rng.uniform(-100, 100) for _ in range(3))))


def check_shaders(paths):
    shaders.PROGRAMS = {
        0x34D37C: (b"outlineWidth", b"outlineOnly", b"alphaScale"),
        0x3549E0: (b"binding = 3", b"binding = 4", b"espType==1", b"l=v[gl_InstanceID]", b".0051"),
        0x36CC29: (b"local_size_x=64", b"p[b]=i.boxColor", b"dot(d,d)/16.", b"d.y-=.125",
                   b"k=vec3(-.4,0,-.4),g=vec3(.4,2,.4)", b"dot(vec4(v,1),f)<=-2."),
    }
    shaders.UNIFORMS = {0x34D37C: shaders.UNIFORMS[0x34D37C]}
    first, second = (shaders.capture(shaders.Image(path)) for path in paths)
    assert first == second
    print("Both images supply identical box compute, instance and compositing shader sources", flush=True)
    return first


def check_gpu_trace(executable, original):
    restored = restored_shader_sources()
    with TemporaryDirectory(prefix="opendrip-boxes-") as directory:
        files = {
            "original.comp": original[0x36CC29][0],
            "restored.comp": restored["player_compute"].encode(),
            "restored.vert": restored["skeleton_vertex"].encode(),
            "restored.frag": restored["skeleton_fragment"].encode(),
            "original.vert": original[0x3549E0][0],
            "original.frag": original[0x3549E0][1],
        }
        for name, shader in files.items():
            (Path(directory) / name).write_bytes(shader)
        result = subprocess.run([str(executable.resolve()), *files], cwd=directory)
        if result.returncode == 77:
            print("GPU trace skipped because no OpenGL 4.3 WGL context was available")
            return 77
        result.check_returncode()
    return 0


def check(executable, paths):
    frames = tuple(cases())
    inputs = "".join(" ".join(map(str, frame.trace_input())) + "\n" for frame in frames)
    output = subprocess.run([str(executable.resolve())], input=inputs, text=True,
                            capture_output=True, check=True).stdout.splitlines()
    assert len(output) == len(frames)
    for version, path in zip((15, 54), paths, strict=True):
        image = path.read_bytes()
        assert struct.unpack_from("<24f", image, 0x46CC80) == BOX_VERTICES
        assert struct.unpack_from("<24f", image, 0x46F360) == BOX_VERTICES
        for start, tail in ((0x46CCE0, 0xAF9F9), (0x46F420, 0xD897A)):
            assert struct.unpack_from("<32H", image, start) + struct.unpack_from("<4H", image, tail) == BOX_INDICES
        sample = BoxSample(image)
        packer = GpuPackSample(image)
        drawings = 0
        for index, (case, line) in enumerate(zip(frames, output, strict=True)):
            original = (*sample.run(case), *packer.run(case))
            restored = tuple(map(float, line.split()))
            assert len(original) == len(restored), (path, index, case, original, restored)
            for component, (left, right) in enumerate(zip(original, restored, strict=True)):
                assert math.isclose(left, right, rel_tol=2e-12, abs_tol=2e-12), (
                    path, index, component, left, right)
            if case.effect == 0:
                assert sample.targets == [(0x400, (0x302, 0x303)), (0x300, (0x302, 0x303))]
            elif case.mode == 3:
                assert sample.targets == [(0, (1, 0x303))]
            else:
                assert not sample.targets
            assert sample.get("B", sample.render + 0x261) == (int(case.effect == 0),)
            assert sample.raster == [("enable", 0x8037), ("offset", 1.0, -1100000.0), ("cull", 0x404),
                                     ("cull", 0x405), ("offset", 1.0, 1100000.0), ("disable", 0x8037)]
            drawings += len(sample.draws)
        for mode, enabled, boxes, empty, compute in product(range(5), range(2), range(2), range(2), range(2)):
            sample.run(Case(mode=mode), compute=compute, dispatch=(enabled, boxes, empty))
            should_draw = enabled and boxes and not empty and mode in (2, 3)
            assert len(sample.draws) == int(should_draw and not compute)
            assert sample.gpu_draws == ([1] if should_draw and compute else [])
        check_box_depth(image, version)
        GpuPublicationSample(image, version).check_screen_to_world()
        publication = GpuPublicationSample(image, version)
        publication.check_publications()
        publication.check_colors()
        publication.check_fields()
        GpuPublicationLifecycleSample(image, version).verify()
        RecordGroupingSample(image).verify()
        print(f"{path.parent}: {len(frames)} CPU and GPU packing cases, {drawings} CPU boxes, "
              "80 dispatch cases, 72 depth and stencil cases, 3 screen-to-world and 6 shared publication frames, "
              "512 color and 32 packed-field cases, "
              "18 publication lifecycle frames and 128 record grouping cases")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--gpu-trace", type=Path)
    args = parser.parse_args()
    check(args.executable, args.images)
    originals = check_shaders(args.images)
    if args.gpu_trace:
        return check_gpu_trace(args.gpu_trace, originals)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
