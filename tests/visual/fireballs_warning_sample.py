"""Replay the local fireball warning against both original phase-16 callbacks."""

import argparse
import sys
from itertools import product
import math
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2,
    UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.gl_vertex_init_replay import VertexInitReplay
from tests.visual.hud_blur_sample import CapabilityProbe
from tests.visual.notifications_queue_differential import QueueSample


ROOT = Path(__file__).resolve().parents[2]
ACTIVE_COLORS = (0xFFDD2222, 0xFFDD9999)
INITIAL_COLORS = (0x11223344, 0x55667788)
APPROACHING = (1, (4, 0, 0), (-1, 0, 0))
FLOAT_SENTINEL = 3.4028234663852886e38


def matrix(x=1, y=1, z=1):
    return (x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1)


def close(actual, expected):
    assert len(actual) == len(expected)
    assert all(math.isclose(a, e, abs_tol=1e-5) for a, e in zip(actual, expected)), (
        actual, expected)


class WarningSample(QueueSample):
    render = QueueSample.base + 0x14000
    transforms = QueueSample.base + 0x15000
    transform_table = QueueSample.base + 0x16000
    camera = QueueSample.base + 0x17000
    records = QueueSample.base + 0x18000
    bridge = QueueSample.base + 0x19000
    frame_list = QueueSample.base + 0x1A000
    version = QueueSample.base + 0x70
    caption = b"Fireball warning fixture"

    def __init__(self, image, version):
        super().__init__(image)
        self.trace_input = []
        self.trace_expected = []
        self.host_version = version
        self.raw_width, self.raw_height = 320, 200
        self.put("Q", 0x465210, self.version)
        self.put("i", self.version, version)
        self.put("Q", self.context + 0x20, self.context + 0x108)
        self.put("Q", self.context + 0x48, self.frame_list)
        self.put("f", self.context + 0x58, 0.5)
        self.put("3d", self.camera + 0x170, 0, 0, 0)
        self.put("Q", self.bridge, self.bridge + 8)
        self.put("Q", self.render + 0x258, self.font)
        self.put("Q", self.transform_table, self.transforms)
        self.put("5Q", self.render + 8, self.transform_table, self.transform_table + 8, 0, 0, 1)
        self.put("16d", self.transforms, *matrix())
        self.put("16d", self.hud + 0xA8, *matrix())
        self.put("Q", self.hud + 0x98, self.objects)
        self.put("Q", self.objects + 8, self.strings)
        self.cpu.mem_write(self.strings, self.caption + b"\0")
        self.put("Q", self.vtable + 0x78, self.exit + 0x100)
        self.stub(self.exit + 0x100, self.draw_label)
        self.entity_callback(0x188, 0x110, self.fireball_type)
        for index, slot in enumerate((0x258, 0x260, 0x268)):
            self.entity_callback(slot, 0x120 + index * 16,
                                 lambda *_, axis=index: self.read_vector(axis))
        self.stub(0xE1400, self.blend_enable)
        self.stub(0xE1560, self.blend_function)
        for address, name in ((0xDC830, "begin"), (0xDC8A0, "end")):
            self.stub(address, lambda *_, name=name: self.events.append((name,)))
        self.stub(0xA1B0, self.translate)
        self.stub(0xA540, self.rotate)
        self.stub(0xDC960, self.triangle)

    def entity_callback(self, slot, offset, callback):
        self.put("Q", self.bridge + 8 + slot, self.exit + offset)
        self.stub(self.exit + offset, callback)

    def floats(self, *registers):
        return tuple(struct.unpack("<f", struct.pack("<I", self.reg(reg) & 0xFFFFFFFF))[0]
                     for reg in registers)

    def fireball_type(self, *_):
        self.type_queries += 1
        entity = self.reg(UC_X86_REG_RDX)
        self.set(UC_X86_REG_RAX, self.get("B", entity + 0x199)[0])

    def read_vector(self, axis):
        self.vector_queries.append(axis)
        entity = self.reg(UC_X86_REG_RDX)
        (value,) = self.get("Q", entity + 0x1A0 + 8 * axis)
        self.set(UC_X86_REG_XMM0, value)

    def blend_enable(self, *_):
        assert self.reg(UC_X86_REG_RDX) == 0xBE2
        assert self.reg(UC_X86_REG_R8) & 0xFF == 1
        self.events.append(("blend-enable",))

    def blend_function(self, *_):
        assert self.reg(UC_X86_REG_RDX) == 0x302
        assert self.reg(UC_X86_REG_R8) == 0x303
        self.events.append(("blend-function",))

    def label_width(self, *_):
        assert self.string(self.reg(UC_X86_REG_RDX)) == self.caption
        assert self.floats(UC_X86_REG_XMM2) == (14,)
        assert self.reg(UC_X86_REG_R9) == 0x7FFFFFFF
        self.float_result(42)

    def draw_label(self, *_):
        (y, size, color) = self.get("f4xf4xQ", self.reg(UC_X86_REG_RSP) + 0x28)
        assert self.reg(UC_X86_REG_RDX) == self.render
        assert self.string(self.reg(UC_X86_REG_R8)) == self.caption
        assert self.get("H", self.font + 0x1299F) == (0x101,)
        assert self.get("B", self.font + 0x1299D) == (0,)
        close(self.get("f", self.font + 0x129A8), (0.1,))
        self.events.append(("label", *self.floats(UC_X86_REG_XMM3), y, size,
                            self.get("I", color)[0]))

    def translate(self, *_):
        self.events.append(("translate", *self.floats(UC_X86_REG_XMM1, UC_X86_REG_XMM2)))

    def rotate(self, *_):
        self.events.append(("rotate", *self.floats(UC_X86_REG_XMM1)))

    def triangle(self, *_):
        height, corner, color, border, shadow = self.get("f4x4Q", self.reg(UC_X86_REG_RSP) + 0x28)
        x, y, width = self.floats(UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3)
        assert (x, y) == (-width / 2, -height / 2)
        assert self.get("2f", corner) == (0, width)
        assert self.get("5f", border) == (0, 0, 0, 1, 4.5)
        assert self.get("4f", color) == self.get("4f", shadow)
        assert self.get("2fB", shadow + 16) == (0, 0, 0)
        self.events.append(("triangle", width, height, *self.get("4f", color)))

    def call_module(self, address, rdx=0, r8=0, *, receiver=None):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud if receiver is None else receiver)
        self.set(UC_X86_REG_RDX, rdx)
        self.set(UC_X86_REG_R8, r8)
        self.cpu.emu_start(address, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def frame(self, entities=(APPROACHING,), *, mode=0, label=True, now=0, valid_camera=True,
              y_offset=0, projection=(0.125, 0.25, 1), scale=0, radius=0,
              rgb=(1, 0, 0), uncached_window=False, previous_position=None, model_view=matrix(),
              viewport=(160, 100), host_velocity=(-1, 0, 0), bounding_box=None):
        self.events = []
        self.type_queries = 0
        self.vector_queries = []
        self.put("Q", self.context + 0x108, self.camera if valid_camera else 0)
        self.put("Q", self.context + 0x50, now)
        self.put("f", self.render + 0x128, y_offset)
        self.put("2f", self.render + 0x248, *viewport)
        self.put("16d", self.hud + 0xA8, *model_view)
        self.put("16d", self.hud + 0x128, *matrix(*projection))
        self.put("2I", self.hud + 0x8C, *INITIAL_COLORS)
        size = (-1, -1) if uncached_window else (self.raw_height, self.raw_width)
        self.put("2i", self.window + 0xD4, *size)
        self.put("iB3x5f", self.config + 0x4E8, mode, label, *rgb, scale, radius)

        trace_entities = []
        for index, (is_fireball, position, motion) in enumerate(entities):
            entity = self.records + index * 0x300
            bounds = entity + 0x200
            self.put("2Q", self.list + index * 16, entity, 0)
            self.put("2Q", entity, self.bridge, entity)
            self.put("2Q", entity + 0x48, bounds, 0)
            minimum, maximum = bounding_box if bounding_box is not None else (position, position)
            self.put("6d", bounds + 0x28, *minimum, *maximum)
            previous = previous_position if previous_position is not None else position
            self.put("3f6d", entity + 0x134, *motion, *position, *previous)
            self.put("2B", entity + 0x198, 0xFF, is_fireball)
            self.put("3d", entity + 0x1A0, *host_velocity)
            if is_fireball:
                velocity = tuple(fallback if value == FLOAT_SENTINEL else value
                                 for value, fallback in zip(motion, host_velocity, strict=True))
                trace_entities.append((*position, *previous, *velocity, *minimum, *maximum))
        self.put("2Q", self.frame_list, self.list, self.list + len(entities) * 16)
        self.call_module(0x82EC0, self.context, self.render)
        assert self.get("Q", self.render + 0x28) == (1,)
        assert self.get("f", self.font + 0x129A8) == (0,)
        colors = self.get("2I", self.hud + 0x8C)
        center_y = 0 if self.host_version < 25 else y_offset
        trace = [now, int(valid_camera), *viewport, mode, scale, radius, *rgb, 0.5, 0, center_y, 0,
                 *model_view, *matrix(*projection), len(trace_entities)]
        trace.extend(value for record in trace_entities for value in record)
        self.trace_input.append(" ".join(map(str, trace)))
        expected = [int(colors == ACTIVE_COLORS)]
        for index, event in enumerate(self.events):
            if event[0] == "triangle":
                expected.extend((*self.events[index - 2][1:], self.events[index - 1][1], *event[1:]))
        self.trace_expected.append(expected)
        return colors, self.events


def check_arrow_blend(sample, image):
    for rva in (0xE1400, 0xE1560):
        sample.cpu.mem_write(rva, image[rva:rva + 1])
    sample.cpu.ctl_flush_tb()
    calls = []
    for slot, offset, name, registers in (
        (0x48D620, 0x300, "enable", (UC_X86_REG_RCX,)),
        (0x48D5A0, 0x310, "factors", (UC_X86_REG_RCX, UC_X86_REG_RDX)),
    ):
        target = sample.exit + offset
        sample.put("Q", slot, target)
        sample.stub(target, lambda *_, op=name, args=registers: calls.append(
            (op, *(sample.reg(reg) for reg in args))))

    state = sample.render + 0x130
    entries = ((0x82F7D, 0x82FA7, UC_X86_REG_RSI), (0xC4357, 0xC4381, UC_X86_REG_R8))
    for (start, end, argument), incoming in product(entries, (1, 0x302)):
        calls.clear()
        sample.events = []
        sample.cpu.mem_write(state, bytes(0x110))
        sample.put("2I", state + 0x58, incoming, 0x303)
        sample.set(UC_X86_REG_RSP, sample.stack - 8)
        sample.set(argument, sample.render)
        sample.cpu.emu_start(start, end, count=1000)
        assert sample.reg(UC_X86_REG_RIP) == end
        expected = [("enable", 0xbe2)]
        if incoming == 1:
            expected.append(("factors", 0x302, 0x303))
        assert calls == expected and sample.get("2I", state + 0x58) == (0x302, 0x303), calls


class ArrowRasterSample(WarningSample):
    def __init__(self, image, version, vao):
        super().__init__(image, version)
        self.vao = vao
        programs, mesh, gl = (self.base + offset for offset in (0x1b000, 0x1b300, 0x1b600))
        self.program = programs + 0x100
        self.put("Q", programs + 0xb8, self.program)
        self.put("Q", 0x4a4e80, mesh)
        self.put("I", mesh + 0x88, vao)
        self.put("Q", 0x4a4e70, gl)
        self.put("Q", self.render + 0x240, gl)
        self.put("Q", gl + 0x38, self.exit + 0x400)
        self.stub(self.exit + 0x400, self.bind_vertex_array)
        self.stub(0x30e910, lambda *_: self.set(UC_X86_REG_RAX, programs))
        for address in (0x802d0, 0x30da70, 0x30d940):
            self.stub(address, lambda *_: None)
        for address, floats, stack_floats in ((0x30d9f0, 2, True), (0x30d9a0, 2, False),
                                              (0x30d970, 1, False)):
            self.stub(address, lambda *_, n=floats, tail=stack_floats: self.uniform(n, tail))
        self.stub(0x30db30, self.use_program)

        slots = (
            (0x48d620, lambda: self.set_blend_enable(True)), (0x48d600, lambda: self.set_blend_enable(False)),
            (0x48d5a0, self.set_blend_factors), (0x48d618, self.draw),
            (0x48d5d8, self.unexpected_raster_write),  # glCullFace
            (0x48d5f0, self.unexpected_raster_write),  # glDepthFunc
            (0x48d5f8, self.unexpected_raster_write),  # glDepthMask
            (0x48d6b0, self.unexpected_raster_write),  # glScissor
            (0x48d6c0, self.unexpected_raster_write),  # glStencilFunc
            (0x48d6c8, self.unexpected_raster_write),  # glStencilMask
            (0x48d6d0, self.unexpected_raster_write),  # glStencilOp
        )
        for index, (slot, callback) in enumerate(slots, 1):
            address = self.exit + 0x400 + 16 * index
            iat = 0x10c9000 + slot - 0x48d590
            assert self.get("Q", slot) == self.get("Q", iat)
            self.put("Q", slot, address)
            self.put("Q", iat, address)
            self.stub(address, lambda *_, fn=callback: fn())

        self.raster = CapabilityProbe(self, (0xb71, 0xb44, 0xb90, 0xc11))  # Depth, cull, stencil, scissor.

    def stub(self, address, callback):
        if address not in (0xe1400, 0xe1560, 0xdc830, 0xdc8a0, 0xdc960):
            super().stub(address, callback)

    def begin(self, raster, blend):
        self.raster.begin(raster)
        self.blend = blend
        self.bound_vao = self.bound_program = 0
        self.uniforms, self.blend_calls, self.drawn_blend, self.raster_writes = [], [], [], []
        self.put("I", self.render + 0x90, 0)
        state = self.render + 0x130
        self.cpu.mem_write(state, bytes(0x110))
        for offset, value in zip((0x18, 0x1c, 0x20, 0x28), (blend[0], *raster[:3]), strict=True):
            self.put("I", state + offset, value)
            self.put("i", state + offset + 0x2c, -1)  # Cached capability starts unqueried.
        self.put("2I", state + 0x58, *blend[1:])

    def use_program(self, *_):
        self.bound_program = self.reg(UC_X86_REG_RCX)

    def bind_vertex_array(self, *_):
        self.bound_vao = self.reg(UC_X86_REG_RCX)

    def uniform(self, count, has_stack_values):
        assert self.reg(UC_X86_REG_RCX) == self.program
        number, = self.get("I", self.reg(UC_X86_REG_RDX))
        values = self.floats(UC_X86_REG_XMM2, UC_X86_REG_XMM3)[:count]
        if has_stack_values:
            values += self.get("f4xf", self.reg(UC_X86_REG_RSP) + 0x28)
        self.uniforms.append((number, *values))

    def set_blend_enable(self, value):
        if self.reg(UC_X86_REG_RCX) == 0xbe2:
            self.blend = (value, *self.blend[1:])
            self.blend_calls.append(("enable", value))

    def set_blend_factors(self):
        src, dst = self.reg(UC_X86_REG_RCX), self.reg(UC_X86_REG_RDX)
        self.blend = (self.blend[0], src, dst)
        self.blend_calls.append(("factors", src, dst))

    def unexpected_raster_write(self):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        self.raster_writes.append(caller)

    def draw(self):
        assert self.get("Q", self.reg(UC_X86_REG_RSP)) == (0xdcd38,)
        assert tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)) == (
            4, 3, 0x1403, 0)
        assert (self.bound_program, self.bound_vao) == (self.program, self.vao)
        self.raster.record_draw()
        self.drawn_blend.append(self.blend)

    def verify_fireball(self):
        # Fireball and player modes all submit through the same triangle helper.
        for caller in (0x82b5b, 0x82e94, 0xc4b60, 0xc528c):
            opcode, displacement = self.get("Bi", caller)
            assert opcode == 0xe8 and caller + 5 + displacement == 0xdc960

        cases = tuple(product((0, 1), product((False, True), repeat=4)))
        for mode, raster in cases:
            self.check_fireball(mode, raster, (False, 1, 0))
        for mode, enabled, src in product((0, 1), (False, True), (1, 0x302)):
            self.check_fireball(mode, (True, True, True, True), (enabled, src, 0x303))
        return len(cases)

    def check_fireball(self, mode, raster, blend):
        self.begin(raster, blend)
        self.frame(mode=mode, label=False, now=125)
        self.raster.verify(1)
        assert not self.raster_writes, self.raster_writes
        assert self.drawn_blend == [(True, 0x302, 0x303)], self.drawn_blend
        expected_calls = [] if blend[0] else [("enable", True)]
        if blend[1:] != (0x302, 0x303):
            expected_calls.append(("factors", 0x302, 0x303))
        assert self.blend_calls == expected_calls, self.blend_calls
        width, height, alpha = (5, 6, 1) if mode == 0 else (4, 5, 0.75)
        assert self.uniforms == [
            (2, 1, 0, 0, alpha), (16, 0, width / 2), (17, width, height), (9, 0),
            (2, 0, 0, 0, 1), (20, 1, 0, 0, alpha), (25, 1.125),
        ], self.uniforms

    def verify_shared_triangle(self):
        corner, fill, border, shadow = (self.records + offset for offset in (0x560, 0x570, 0x580, 0x5a0))
        self.put("2f", corner, 0, 4)
        self.put("4f", fill, 1, 0, 0, 0.75)
        self.put("5f", border, 0, 0, 0, 1, 4.5)
        self.put("6fB", shadow, 1, 0, 0, 0.75, 0, 0, 0)
        cases = ((False, 1, 0), (True, 1, 0x303), (True, 0x302, 0x303))
        for blend in cases:
            self.begin((True, True, True, True), blend)
            self.call_module(0xdc830, receiver=self.render)
            self.put("f4x4Q", self.stack + 0x28, 5, corner, fill, border, shadow)
            for register, value in ((UC_X86_REG_XMM1, -2), (UC_X86_REG_XMM2, -2.5), (UC_X86_REG_XMM3, 4)):
                self.set(register, struct.unpack("<I", struct.pack("<f", value))[0])
            self.call_module(0xdc960, receiver=self.render)
            self.call_module(0xdc8a0, receiver=self.render)
            self.raster.verify(1)
            assert not self.raster_writes and not self.blend_calls, (self.raster_writes, self.blend_calls)
            assert self.drawn_blend == [blend], self.drawn_blend
        return len(cases)


def capture_arrow_mesh(image):
    sample = VertexInitReplay(image)
    uploads = []

    def upload(*_):
        target, size, data, usage = (sample.reg(register) for register in
                                     (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        uploads.append((target, usage, bytes(sample.cpu.mem_read(data, size))))

    slot, = sample.get("Q", sample.context + 0x10)
    sample.cpu.hook_add(UC_HOOK_CODE, upload, begin=slot, end=slot)
    calls = sample.run(0xda4ba, 0xda7c1)
    assert calls == [
        ("generate VAO", 100), ("bind VAO", 100), ("generate buffer", 101), ("bind buffer", 0x8892, 101),
        ("upload", 0x8892, 24, 0x88e4), ("enable attribute", 0), ("attribute", 0, 2, 0x1406, 0, 0, 0),
        ("generate buffer", 102), ("bind buffer", 0x8893, 102), ("upload", 0x8893, 6, 0x88e4),
        ("generate VAO", 103), ("bind VAO", 103), ("generate buffer", 104), ("bind buffer", 0x8892, 104),
        ("upload", 0x8892, 48, 0x88e4), ("enable attribute", 0), ("attribute", 0, 2, 0x1406, 0, 16, 0),
        ("enable attribute", 1), ("attribute", 1, 2, 0x1406, 0, 16, 8), ("bind buffer", 0x8893, 102),
    ], calls
    assert len(uploads) == 3
    assert uploads[1:] == [
        (0x8893, 0x88e4, struct.pack("<3H", 0, 2, 1)),
        (0x8892, 0x88e4, struct.pack("<12f", 0, 0.5, 0.5, 1, -0.5, -0.5, 0, 0, 0.5, -0.5, 1, 0)),
    ], uploads
    assert sample.get("5I", sample.objects + 0x78) == (101, 102, 100, 104, 103)
    return sample.get("I", sample.objects + 0x88)[0]


class WarningMatrixLifecycleSample(WarningSample):
    def capture(self, model, projection):
        context, tables = self.base + 0x1b000, self.base + 0x1b300
        for index, (first, count, values) in enumerate(((31, 2, model), (30, 4, projection))):
            queue = context + index * 0x30
            table = tables + index * 0x10
            page = tables + 0x100 + index * 0x200
            top = first + count - 1
            self.put("2Q", table, page, page + 0x100)
            self.put("Q", queue + 8, table)
            self.put("2Q", queue + 0x20, first, count)
            self.put("16d", page + 0x100 + (top % 32) * 128, *values)
        self.call_module(0x83630, self.context, context)
        assert self.get("32d", self.hud + 0xa8) == (*model, *projection)

    def draw_retained(self, mode, view=True):
        self.events.clear()
        self.type_queries = 0
        self.put("Q", self.context + 0x108, self.camera if view else 0)
        self.put("i", self.config + 0x4e8, mode)
        self.call_module(0x82ec0, self.context, self.render)
        return [event[1] for event in self.events if event[0] == "translate"]

    def verify(self):
        self.frame(((1, (0.5, 0, -4), (0, 0, 1)),), label=False)
        # Supply known contents to check whether the constructor writes either matrix.
        initial = (*matrix(0.5, 1, 1), *matrix())
        self.put("32d", self.hud + 0xa8, *initial)
        self.stub(0x4b507c, lambda *_: self.set(UC_X86_REG_RAX, self.strings + 0x200))
        self.stub(0x779ba8, lambda *_: self.set(UC_X86_REG_RAX, self.strings))
        self.call_module(0x43b50)
        assert self.get("32d", self.hud + 0xa8) == initial

        table = self.transform_table + 0x80
        base = self.get("Q", self.hud)[0] - 0x46a5c0
        for slot, function in ((0x10, 0x49070), (0x20, 0x838f0), (0x28, 0x3e380), (0x30, 0x490a0),
                               (0x40, 0x83630), (0x60, 0x82ec0)):
            assert self.get("Q", 0x46a5c0 + slot) == (base + function,)
            self.put("Q", table + slot, function)
        self.put("Q", self.hud, table)

        used, camera_reads = [], []

        def project(*_):
            stack = self.reg(UC_X86_REG_RSP)
            caller, = self.get("Q", stack)
            model, = self.get("Q", stack + 0x28)
            projection = self.reg(UC_X86_REG_R9)
            assert (model, projection) == (self.hud + 0xa8, self.hud + 0x128)
            used.append(caller)

        self.cpu.hook_add(UC_HOOK_CODE, project, begin=0x65fa0, end=0x65fa0)
        for address in (0x263050, 0x6b24, 0x6cb7):
            self.cpu.hook_add(UC_HOOK_CODE, lambda _cpu, site, *_: camera_reads.append(site),
                              begin=address, end=address)
        assert self.draw_retained(0) == [100.0] and used == [0x82096]
        assert self.draw_retained(1) and used[-1] == 0x827f7

        self.capture(matrix(), matrix())
        for _ in range(2):
            assert self.draw_retained(0) == [120.0]

        # An active phase-14 subscription still requires a view in the common wrapper.
        subscriptions = self.frame_list + 0x200
        self.put("Q", 0x49ea48, subscriptions)
        self.put("B", subscriptions + 0x1d6, 1)
        self.put("Q", self.context + 0x108, 0)
        self.call_module(0x6250, receiver=self.context)
        assert self.get("32d", self.hud + 0xa8) == matrix() * 2
        used.clear()
        self.put("2I", self.hud + 0x8c, *INITIAL_COLORS)
        assert self.draw_retained(0, view=False) == [] and not used
        assert self.get("2I", self.hud + 0x8c) == INITIAL_COLORS

        for enabled in (0, 1):
            self.put("B", self.config + 0x4e0, enabled)
            self.call_module(0x838f0)
            self.call_module(0x3e380, self.context, enabled)
            self.call_module(0x49070)
            assert self.reg(UC_X86_REG_RAX) & 255 == enabled
            assert self.get("32d", self.hud + 0xa8) == matrix() * 2
        assert self.draw_retained(0) == [120.0] and used == [0x82096]

        perspective = (0.5, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, -1.01, -1, 0, 0, -0.2, 0)
        self.capture(matrix(0.5, 1, 1), perspective)
        assert self.draw_retained(0) == [82.5] and used[-1] == 0x82096
        assert not camera_reads, camera_reads


def check_velocity_cache(sample):
    entity = sample.records
    motion = (FLOAT_SENTINEL,) * 3
    y = 0.123456789012
    rounded_y, = struct.unpack("<f", struct.pack("<f", y))
    sample.frame(((1, (4, 0, 0), motion),), mode=2, label=False,
                 host_velocity=(math.nextafter(FLOAT_SENTINEL, math.inf), y, -0.0))
    assert sample.vector_queries == [0, 1, 2]
    cached = struct.pack("<3f", FLOAT_SENTINEL, rounded_y, -0.0)
    assert sample.cpu.mem_read(entity + 0x134, len(cached)) == cached

    sample.call_module(0x31740, receiver=entity)
    assert sample.cpu.mem_read(entity + 0x134, len(cached)) == cached
    sample.put("3d", entity + 0x1A0, -2.1, 9, 10)
    sample.vector_queries.clear()
    sample.call_module(0x82EC0, sample.context, sample.render)
    assert sample.vector_queries == [0]
    expected = struct.pack("<3f", -2.1, rounded_y, -0.0)
    assert sample.cpu.mem_read(entity + 0x134, len(expected)) == expected


def check_coordinate_bridges(sample):
    bridge, jvm, env, functions = sample.queue, sample.take(0x20), sample.take(8), sample.take(0x340)
    sample.put("Q", bridge + 8, jvm)
    sample.put("Q", jvm + 0x18, env)
    sample.put("Q", env, functions)
    receiver, vector, source_id, component_id = 1, 2, 3, 4
    value = struct.unpack("<Q", struct.pack("<d", -13.25))[0]
    events = []

    def read_reference(*_):
        assert tuple(sample.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)) == (
            env, receiver, source_id)
        events.append("reference")
        sample.set(UC_X86_REG_RAX, vector_result)

    def read_component(*_):
        assert sample.reg(UC_X86_REG_RCX) == env and sample.reg(UC_X86_REG_R8) == component_id
        events.append(sample.reg(UC_X86_REG_RDX))
        sample.set(UC_X86_REG_XMM0, value)

    def release_reference(*_):
        assert (sample.reg(UC_X86_REG_RCX), sample.reg(UC_X86_REG_RDX)) == (env, vector)
        events.append("release")

    for index, (slot, callback) in enumerate(((0x2f8, read_reference), (0x338, read_component),
                                             (0xb8, release_reference))):
        entry = sample.exit + 0x380 + 0x10 * index
        sample.put("Q", functions + slot, entry)
        sample.stub(entry, callback)

    modern = sample.host_version >= 36
    count = 0
    for entry, member in ((0xf4d90, 0x70), (0xf4f50, 0x78), (0xf5110, 0x80)):
        cases = [(0, source_id, vector, component_id, []),
                 (receiver, source_id, vector, component_id, ["reference", vector, "release"] if modern else [receiver]),
                 (receiver, source_id, vector, 0, ["reference", "release"] if modern else [])]
        if modern:
            cases += [(receiver, 0, vector, component_id, []), (receiver, source_id, 0, component_id, ["reference"])]
        for object_ref, source, vector_result, field, expected in cases:
            events.clear()
            sample.put("Q", bridge + 0x68, source)
            sample.put("Q", bridge + member, field)
            sample.set(UC_X86_REG_XMM0, value)
            sample.call(entry, 0, rdx=object_ref)
            assert events == expected, (hex(entry), events, expected)
            read = (vector if modern else receiver) in expected
            assert sample.reg(UC_X86_REG_XMM0) == (value if read else 0)
            count += 1

    # The modern motion bridge delegates to these vector component getters.
    for entry, member in ((0x1f8af0, 0x28), (0x1f8b20, 0x30), (0x1f8b50, 0x38)):
        for object_ref, field in ((0, component_id), (vector, 0), (vector, component_id)):
            events.clear()
            sample.put("Q", bridge + member, field)
            sample.set(UC_X86_REG_XMM0, value)
            sample.call(entry, 0, rdx=object_ref)
            assert events == ([vector] if object_ref and field else [])
            assert sample.reg(UC_X86_REG_XMM0) == (value if events else 0)
            count += 1
    return count


def check(image, version, trace):
    sample = WarningSample(image, version)
    checks = 0
    for enabled in (0, 1, 2):
        sample.put("B", sample.config + 0x4E0, enabled)
        sample.call_module(0x838F0)
        assert sample.get("B", sample.hud + 0x84) == (enabled,)
        checks += 1

    gates = (
        ((), False),
        (((0, (4, 0, 0), (-1, 0, 0)),), False),
        (((1, (4, 0, 0), (0, 0, 0)),), False),
        (((1, (4, 0, 0), (1, 0, 0)),), False),
        (((1, (4, 0, 0), (0, 1, 0)),), False),
        (((1, (0, 0, 0), (-1, 0, 0)),), False),
        (((1, (2.999, 0, 0), (-1, 0, 0)),), False),
        (((1, (3, 0, 0), (-1, 0, 0)),), True),
        (((1, (3.001, 0, 0), (-1, 0, 0)),), True),
        (((1, (4, 0, 0), (FLOAT_SENTINEL, 0, 0)),), True),
        ((APPROACHING,), True),
    )
    for (entities, active), mode, label in product(gates, (0, 1, 2), (False, True)):
        colors, events = sample.frame(entities, mode=mode, label=label)
        assert colors == (ACTIVE_COLORS if active else (0, 0)), (entities, mode, label, colors)
        names = [event[0] for event in events]
        expected = ["blend-enable", "blend-function", "begin"]
        if active and mode in (0, 1):
            expected.extend(("translate", "rotate", "triangle"))
        expected.append("end")
        if active and label:
            expected.append("label")
        assert names == expected, (entities, mode, label, events)
        assert sample.type_queries == len(entities)
        expected_vector_queries = [0] if entities and entities[0][2][0] == FLOAT_SENTINEL else []
        assert sample.vector_queries == expected_vector_queries
        checks += 1

    assert sample.frame(valid_camera=False) == (INITIAL_COLORS, [])
    checks += 1
    near = ((1, (2, 0, 0), (-1, 0, 0)),)
    assert sample.frame(near, y_offset=3)[0] == ((0, 0) if version < 25 else ACTIVE_COLORS)
    checks += 1
    for radius in (0, 2, 2.5, 3):
        _, events = sample.frame(mode=1, radius=radius)
        close(events[3][1:], (80 + 25 * (1 + radius), 50))
        checks += 1
    for mode, scale, now in product((0, 1), (0, 0.5), (0, 125, 375)):
        _, events = sample.frame(mode=mode, scale=scale, radius=0.5,
                                 now=now, uncached_window=now == 125)
        translate, rotate, triangle, caption = events[3:6] + events[-1:]
        # The identity fixture projects to (120, 50), to the right of (80, 50).
        close(translate[1:], ((120 if mode == 0 else 117.5), 50))
        close(rotate[1:], (270,))
        width, height, alpha = (10, 12, 1) if mode == 0 else (8, 10, 0.75)
        value = {0: 0.65, 125: 1, 375: 0.3}[now]
        close(triangle[1:], (width * (1 + scale) / 2, height * (1 + scale) / 2,
                             value, 0, 0, alpha))
        close(caption[1:4], (59, 200 / 3 + 30, 14))
        assert caption[4] == (0xFF000000 | (int(value * 255) << 16))
        assert sample.get("2i", sample.window + 0xD4) == (200, 320)
        checks += 1

    # The native wave reduces a double timestamp before evaluating the sine.
    for now in (499, 500, 1_780_000_000_126, 2**53, 2**53 + 1, 2**64 - 1):
        sample.frame(now=now)
        checks += 1

    angled = ((1, (4, 0, 4), (-1, 0, 0)),)
    for mode, projection, x, rotation in (
        (0, (0.5, 0.25, 0.1), 150, 270),
        (0, (0.125, 0.25, 1), 10, 90),
        (1, (0.125, 0.25, 0.1), 105, 270),
        (1, (0.125, 0.25, 1), 55, 90),
    ):
        colors, events = sample.frame(angled, mode=mode, projection=projection,
                                      rgb=(0.5, 0.75, 1), now=375)
        assert colors == ACTIVE_COLORS
        close(events[3][1:], (x, 50))
        close(events[4][1:], (rotation,))
        close(events[5][3:6], (0.15, 0.225, 0.3))
        assert events[-1][4] == 0xFF4C0000
        checks += 1

    opposite = (1, (-4, 0, 0), (1, 0, 0))
    colors, events = sample.frame((APPROACHING, opposite), mode=1)
    assert colors == ACTIVE_COLORS
    assert [event for event in events if event[0] == "translate"] == [
        ("translate", 105, 50), ("translate", 55, 50)]
    assert sum(event[0] == "label" for event in events) == 1
    checks += 1
    _, events = sample.frame(previous_position=(2, 0, 0), model_view=matrix(0.5, 1, 1))
    close(events[3][1:], (95, 50))
    checks += 1
    # Pairwise matrix products keep the projected depth just below 1.
    near_far_plane = (1, 0, 0.025, 0, 0, 0.25, -0.225, 0,
                      0, 0, 0.15, 0, 0, 0, 1.2, 1)
    _, events = sample.frame(((1, (4, 4, 4), (-1, 0, 0)),), model_view=near_far_plane)
    close(events[3][1:], (120, 37.5))
    checks += 1
    # A nonempty moving box rounds below the far plane in mode 0 and onto it in mode 1.
    moving_box = ((1, (4, 0, 0.2), (-1, 0, 0)),)
    for mode, depth_scale, x in ((0, 2.8571428571428568, 120), (1, 2.857142857142858, 105)):
        _, events = sample.frame(moving_box, mode=mode, previous_position=(4, 0, 0.1),
                                 bounding_box=((3.75, -0.5, 0.1), (4.25, 0.5, 0.7)),
                                 projection=(0.125, 0.25, depth_scale))
        close(events[3][1:], (x, 50))
        close(events[4][1:], (270,))
        checks += 1
    _, events = sample.frame((opposite,), viewport=(18, 24))
    close(events[3][1:], (10, 12))
    _, events = sample.frame(((1, (0, 4, 0), (0, -1, 0)),), viewport=(24, 18))
    close(events[3][1:], (12, 12))
    checks += 2
    tangent = (1, (-14, -27, 44), (-1737, 2690, 1098))
    assert sample.frame((tangent,), mode=2, label=False)[0] == ACTIVE_COLORS
    checks += 1
    if trace:
        run = subprocess.run([trace.resolve()], input="\n".join(sample.trace_input) + "\n",
                             check=True, text=True, capture_output=True)
        for expected, line in zip(sample.trace_expected, run.stdout.splitlines(), strict=True):
            close(tuple(map(float, line.split())), expected)
        print(f"{len(sample.trace_expected)} native warning layouts matched")
    return checks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trace", type=Path)
    args = parser.parse_args()
    for name, version in (("1.8.9", 15), ("1.21.4", 54)):
        image = (ROOT / name / "driplite-candidate.memory.bin").read_bytes()
        checks = check(image, version, args.trace)
        bridge_sample = WarningSample(image, version)
        check_velocity_cache(bridge_sample)
        bridge_checks = check_coordinate_bridges(bridge_sample)
        check_arrow_blend(bridge_sample, image)
        raster_sample = ArrowRasterSample(image, version, capture_arrow_mesh(image))
        raster_checks = raster_sample.verify_fireball()
        shared_checks = raster_sample.verify_shared_triangle()
        WarningMatrixLifecycleSample(image, version).verify()
        print(f"{name}: {checks} matching fireball warning checks, per-axis velocity cache replay and "
              f"{bridge_checks} coordinate bridge checks, 4 producer blend entry cases, "
              f"{raster_checks} arrow raster cases, 8 fireball draw blend cases, {shared_checks} shared triangle "
              "blend cases, indexed arrow mesh uploads, and retained affine and perspective matrices")


if __name__ == "__main__":
    main()
