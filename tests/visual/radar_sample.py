"""Replay module 40 layout and cached point selection in both original images."""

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
    UC_X86_REG_R15, UC_X86_REG_RBP, UC_X86_REG_RDI, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
    UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3, UC_X86_REG_XMM6, UC_X86_REG_XMM7,
    UC_X86_REG_XMM9,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.gl_vertex_init_replay import VertexInitReplay
from tests.visual.notifications_queue_differential import QueueSample


def f32(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def close(actual, expected):
    assert len(actual) == len(expected), (actual, expected)
    for value, target in zip(actual, expected, strict=True):
        assert math.isclose(value, target, abs_tol=1e-5), (actual, expected)


class RadarSample(QueueSample):
    graphics = QueueSample.context + 0x400
    render = QueueSample.context + 0x800
    fixed = QueueSample.base + 0x30
    player = QueueSample.objects
    entity_bridge = QueueSample.objects + 0x100
    transform_map = QueueSample.base + 0x18000
    transforms = QueueSample.base + 0x19000
    records = QueueSample.base + 0x1a000

    def __init__(self, image, version):
        super().__init__(image)
        self.put("Q", 0x465210, self.fixed)
        self.put("i", self.fixed, version)
        self.put("Q", 0x48d668, self.exit + 0xe0)
        self.stub(self.exit + 0xe0, self.line_width)
        self.put("Q", self.context + 0x18, self.context + 0x100)
        self.put("Q", self.context + 0x100, self.player)
        self.put("Q", self.entity_bridge, self.vtable)
        self.put("2Q", self.hud + 0x98, self.records, self.records)
        self.put("Q", self.hud + 0xa8, self.records + 0x800)
        self.put("Q", self.transform_map, self.transforms)
        self.put("2f", self.render + 0x250, 160, 90)
        for address in (0x30e990, 0x30e910):
            self.stub(address, lambda *_: self.set(UC_X86_REG_RAX, self.graphics))
        for address in (0xe1400, 0xe1560, 0x30db30, 0xd7eb0):
            self.stub(address, lambda *_: None)
        for address, name in ((0xd31d0, "bind-mask"), (0xd1560, "finish-mask"),
                              (0xd1e20, "bind-texture"), (0xd1310, "finish-texture")):
            self.stub(address, lambda *_, name=name: self.events.append((name,)))
        self.stub(0xdc350, self.rectangle)
        self.stub(0xdb7e0, self.texture_quad)
        self.stub(0xdde60, self.line_segment)
        self.stub(0x3e750, lambda *_: self.set(UC_X86_REG_RAX, self.fixed + 0x100))
        self.stub(0x28940, lambda *_: self.set(UC_X86_REG_RAX, 0))
        self.put("Q", self.vtable + 0xc0, self.exit + 0xf0)
        self.stub(self.exit + 0xf0, self.same_object)

    def same_object(self, *_):
        self.set(UC_X86_REG_RAX, int(self.reg(UC_X86_REG_RDX) == self.reg(UC_X86_REG_R8)))

    def float_register(self, register):
        return struct.unpack("<f", struct.pack("<I", self.reg(register) & 0xffffffff))[0]

    def transform(self):
        count, = self.get("Q", self.render + 0x28)
        return self.get("16d", self.transforms + (count - 1) * 128)

    def line_height(self, *_):
        assert self.float_register(UC_X86_REG_XMM1) == 10
        self.float_result(12.5)

    def line_width(self, *_):
        self.events.append(("line-width", self.float_register(UC_X86_REG_XMM0)))

    def rectangle(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        height, corners, color, stroke, shadow = self.get("f4x4Q", stack + 0x28)
        x, y, width = map(self.float_register, (UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        self.events.append(("rectangle", (x, y, width, height), self.get("4f", corners),
                            self.get("4f", color), self.get("5f", stroke),
                            self.get("4f", shadow), self.transform()))

    def texture_quad(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        height, color = self.get("f4xQ", stack + 0x28)
        x, y, width = map(self.float_register, (UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        self.events.append(("texture-quad", (x, y, width, height), self.get("4f", color)))

    def line_segment(self, *_):
        packed = struct.pack("<2Q", self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8))
        color = self.reg(UC_X86_REG_R9)
        self.events.append(("line", struct.unpack("<4f", packed), self.get("4f", color)))

    def call_module(self, address, *, receiver=None):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud if receiver is None else receiver)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, self.render)
        self.cpu.emu_start(address, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def draw(self, scale, fps, header, framed, alpha_mode, yaw, partial, points, position, *, radius=50):
        self.events = []
        if points is not None:
            self.put("Q", self.hud + 0xa0, self.records + len(points) * 64)
            for index, (current, previous, color) in enumerate(points):
                self.put("6d3f", self.records + index * 64, *current, *previous, *color)
        self.put("5Q", self.render + 8, self.transform_map, self.transform_map + 8, 0, 0, 1)
        self.put("16d", self.transforms, *(1 if i % 5 == 0 else 0 for i in range(16)))
        reference, = self.get("Q", self.context + 0x18)
        player, = self.get("Q", reference)
        self.put("f", player + 0x12c, yaw)
        if position is not None:
            self.put("3d", player + 0x170, *position)
        self.put("f", self.context + 0x58, partial)
        self.put("if", self.config + 0x52c, radius, scale)
        self.put("B", self.config + 0x628, fps)
        self.put("B", self.config + 0x633, header)
        self.put("2B", self.config + 0x63b, framed, alpha_mode == 2)
        self.put("f", self.config + 0x640, 1.5)
        self.put("3f", self.config + 0x648, 0.75, 0.25, 0.5)
        self.put("i", self.config + 0x6c4, alpha_mode == 1)
        self.call_module(0xb4e10)
        assert self.get("Q", self.render + 0x28) == (1,)
        return self.events

    def sample(self, mode, include_projectiles):
        self.prepare_sample(mode, include_projectiles)
        self.call_module(0xb3e40)
        return self.snapshot()

    def prepare_sample(self, mode, include_projectiles):
        self.put("f", self.context + 0x58, 0.5)
        self.put("3d", self.player + 0x170, 0, 0, 0)
        self.put("Q", self.player + 8, 1)
        self.put("ii", self.config + 0x528, mode, 10)
        self.put("B3x3fB3x3fB3x3f", self.config + 0x534, include_projectiles, 0, 0.25, 1,
                 1, 0.25, 0.5, 0.75, 0, 0, 0, 0)
        self.put("3f", self.config + 0x554, 0.875, 0.625, 0.375)
        entities = ((1, 0, (0, 0, 0)), (2, 1, (6, 0, 8)), (3, 0, (8, 0, 0)),
                    (4, 0, (11, 0, 0)), (5, 0, (22, 0, 0)))
        for index, (identity, is_player, position) in enumerate(entities):
            entity = self.objects + (index + 1) * 0x200
            self.put("2Q", entity, self.entity_bridge, identity)
            self.put("i", entity + 0xe0, identity)
            self.put("6d", entity + 0x140, *position, *(coordinate - 1 for coordinate in position))
            self.put("B", entity + 0x196, is_player)
            self.put("B", entity + 0x198, index == 4)
            if index < 2:
                self.put("Q", self.list + index * 16, entity)
            if index < 4:
                self.put("Q", self.list + 0x100 + index * 16, entity)
            self.put("Q", self.list + 0x200 + 16 * index, entity)
        for index, count in enumerate((2, 4, 5)):
            container = self.context + 0x140 + index * 0x20
            self.put("Q", self.context + 0x38 + index * 8, container)
            start = self.list + index * 0x100
            self.put("2Q", container, start, start + count * 16)

    def snapshot(self):
        end, = self.get("Q", self.hud + 0xa0)
        return tuple(self.get("6d3f", address) for address in range(self.records, end, 64))

    def check_local_center(self):
        self.prepare_sample(0, False)
        self.put("Q", self.player, self.entity_bridge)
        unread = sys.float_info.max
        self.put("9d", self.player + 0x140, *((unread,) * 9))
        reads = []
        slots = (0x2b0, 0x2c8, 0x2b8, 0x2d8, 0x2c0, 0x2e8)
        values = dict(zip(slots, (-2, 2, -4, 4, -6, 6), strict=True))

        def read_position(_, address, _size, _user_data):
            slot = address - (self.exit + 0x200)
            assert self.reg(UC_X86_REG_RCX) == self.entity_bridge
            assert self.reg(UC_X86_REG_RDX) == 1
            reads.append(slot)
            bits, = struct.unpack("<Q", struct.pack("<d", values[slot]))
            self.set(UC_X86_REG_XMM0, bits)

        for slot in slots:
            target = self.exit + 0x200 + slot
            self.put("Q", self.vtable + slot, target)
            self.stub(target, read_position)

        self.call_module(0xb3e40)
        assert tuple(reads) == slots
        assert self.get("3d", self.player + 0x170) == (0, 0, 0)
        assert tuple(row[:3] for row in self.snapshot()) == ((6, 0, 8),)

        for slot in slots:
            values[slot] *= 4
        reads.clear()
        self.draw(1, False, False, False, 0, 0, 0.75, None, None)
        assert not reads
        assert self.get("3d", self.player + 0x170) == (0, 0, 0)

        self.call_module(0x31740, receiver=self.player)
        assert self.get("9d", self.player + 0x140) == (2, 4, 6, -2, -4, -6, unread, unread, unread)
        self.draw(1, False, False, False, 0, 0, 0.75, None, None)
        assert not reads
        assert self.get("3d", self.player + 0x170) == (1, 2, 3)

    def check_local_yaw(self, version):
        unread, = self.get("f", 0x4652c4)
        self.put("2Q", self.player, self.entity_bridge, 1)
        self.put("5f", self.player + 0x11c, *((unread,) * 5))
        self.put("Q", self.context + 0x20, self.player)
        self.stub(0x4a30, lambda *_: None)
        reads = []
        rider = False
        fields = {0x318: 180, 0x348: 0, 0x208: 30, 0x218: 0}
        for slot in (*fields, 0x228):
            target = self.exit + 0x300 + slot
            self.put("Q", self.vtable + slot, target)

            def read(*_, slot=slot):
                reads.append(slot)
                if slot == 0x228:
                    self.set(UC_X86_REG_RAX, int(rider))
                else:
                    self.float_result(fields[slot])

            self.stub(target, read)

        def yaw(partial):
            reads.clear()
            bits, = struct.unpack("<I", struct.pack("<f", partial))
            self.set(UC_X86_REG_XMM1, bits)
            self.call_module(0xa010, receiver=self.player)
            return self.float_register(UC_X86_REG_XMM0), tuple(reads)

        def clear_interpolated():
            self.call_module(0x31740, receiver=self.player)

        passenger = (0x228,) if version >= 37 else ()
        assert yaw(0.5) == (90, passenger + (0x318, 0x348))
        fields[0x318] = 360
        assert yaw(0.75) == (90, ())
        clear_interpolated()
        assert yaw(0.75) == (135, passenger)
        if version >= 37:
            rider = True
            assert yaw(0.75) == (135, ())
            clear_interpolated()
            assert yaw(0.5) == (15, passenger + (0x208, 0x218))
            fields[0x208] = 50
            clear_interpolated()
            assert yaw(0.5) == (25, passenger + (0x208, 0x218))
            rider = False
            clear_interpolated()
            assert yaw(0.75) == (135, passenger)
        clear_interpolated()
        self.call_module(0x31a90, receiver=self.context)
        assert yaw(0.75) == (270, passenger + (0x318, 0x348))

    def check_camera_angles(self):
        unread, = self.get("f", 0x4652c4)
        assert self.get("f", 0x46526c) == (unread,)
        self.put("2Q", self.player, self.entity_bridge, 1)
        self.put("6f", self.player + 0x11c, *((unread,) * 6))
        fields = {0x338: 20, 0x328: 60, 0x318: 100, 0x348: 20, 0x208: 160, 0x218: 0}
        calls = []
        rider = False
        for slot in (*fields, 0x228):
            target = self.exit + 0x300 + slot
            self.put("Q", self.vtable + slot, target)

            def read(*_, slot=slot):
                calls.append(slot)
                if slot == 0x228:
                    self.set(UC_X86_REG_RAX, int(rider))
                else:
                    self.float_result(fields[slot])

            self.stub(target, read)

        def angles(partial):
            calls.clear()
            self.put("f", self.context + 0x58, partial)
            self.set(UC_X86_REG_RSP, self.stack - 8)
            self.set(UC_X86_REG_RSI, self.context)
            self.set(UC_X86_REG_R15, self.player)
            self.cpu.emu_start(0x713b, 0x71dc, count=1000)
            assert self.reg(UC_X86_REG_RIP) == 0x71dc
            yaw = self.float_register(UC_X86_REG_XMM0)
            pitch = self.float_register(UC_X86_REG_XMM9)
            return yaw, pitch, tuple(calls)

        def billboard(partial):
            calls.clear()
            self.put("f", self.context + 0x58, partial)
            self.set(UC_X86_REG_RSP, self.stack - 8)
            self.set(UC_X86_REG_RSI, self.context)
            self.set(UC_X86_REG_RDI, self.context + 0x100)
            self.set(UC_X86_REG_RBP, 0)
            self.cpu.emu_start(0x7825, 0x79d2, count=1000)
            assert self.reg(UC_X86_REG_RIP) == 0x79d2
            return self.float_register(UC_X86_REG_XMM7), self.float_register(UC_X86_REG_XMM6), tuple(calls)

        assert angles(0.25) == (40, 30, (0x338, 0x328, 0x228, 0x318, 0x348))
        assert billboard(0.25) == (40, 30, (0x338, 0x328))
        fields.update({0x338: 40, 0x328: 100, 0x318: 140, 0x348: 60})
        assert angles(0.5) == (40, 30, ())
        assert billboard(0.5) == (60, 40, ())
        self.call_module(0x31740, receiver=self.player)
        assert angles(0.5) == (60, 70, (0x338, 0x328, 0x228))
        assert billboard(0.5) == (60, 40, ())
        self.call_module(0x31740, receiver=self.player)
        rider = True
        assert angles(0.5) == (80, 70, (0x338, 0x328, 0x228, 0x208, 0x218))
        assert billboard(0.5) == (60, 40, ())

    def check_yaw_bridges(self):
        bridge = self.queue
        owner, jni, table = self.take(0x20), self.take(8), self.take(0x728)
        self.put("Q", bridge + 8, owner)
        self.put("Q", owner + 0x18, jni)
        self.put("Q", jni, table)
        calls = []
        pending = False
        throws = False

        def host(*_, method):
            nonlocal pending
            assert self.reg(UC_X86_REG_RCX) == jni
            assert (self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8)) == (1, 2)
            calls.append(method)
            pending = throws
            if method:
                self.set(UC_X86_REG_RAX, 0 if throws else 1)
            else:
                self.float_result(0 if throws else 15.5)

        for method, slot in ((True, 0x130), (False, 0x330)):
            target = self.exit + 0x500 + slot
            self.put("Q", table + slot, target)
            self.stub(target, lambda *_, method=method: host(method=method))
        for slot in (0x78, 0x80, 0x88, 0x720):
            target = self.exit + 0x500 + slot
            self.put("Q", table + slot, target)
            self.stub(target, lambda *_, slot=slot: calls.append(slot))

        for address, handle in ((0xf53b0, 0xb8), (0xf5510, 0xc8), (0xf41b0, 0x218),
                                (0xf4210, 0x220), (0xf4270, 0x228)):
            method = address == 0xf4270
            for receiver, member, throws in ((0, 2, False), (1, 0, False), (1, 2, False), (1, 2, True)):
                pending = False
                calls.clear()
                self.put("Q", bridge + handle, member)
                self.set(UC_X86_REG_RAX, 0xff)
                self.float_result(-1)
                QueueSample.call(self, address, 0, rdx=receiver)
                invoked = bool(receiver and member)
                result = self.reg(UC_X86_REG_RAX) & 0xff if method else self.float_register(UC_X86_REG_XMM0)
                assert result == ((1 if method else 15.5) if invoked and not throws else 0)
                assert calls == ([method] if invoked else [])
                assert pending == (invoked and throws)


class RadarBlendSample(RadarSample):
    def __init__(self, image, version):
        super().__init__(image, version)
        projection_map, projection, line, texture, rectangle, mesh, functions = (
            self.heap + offset for offset in (0x4000, 0x4200, 0x4400, 0x4800, 0x4c00, 0x5000, 0x5400)
        )
        self.put("Q", projection_map, projection)
        self.put("2Q", self.render + 0x38, projection_map, projection_map + 8)
        self.put("2Q", self.render + 0x50, 0, 1)
        self.put("16d", projection, *(float(i % 5 == 0) for i in range(16)))
        for offset, program, program_id in ((0x78, line, 17), (0x88, texture, 18), (0x98, rectangle, 19)):
            self.put("Q", self.graphics + offset, program)
            self.put("IB", program + 0x340, program_id, 1)
        self.put("Q", 0x4a4e80, mesh)
        self.put("I", mesh + 0x10, 73)
        self.put("I", mesh + 0x18, 77)
        self.put("I", mesh + 0x74, 79)
        self.put("Q", 0x4a4e70, functions)
        self.put("Q", self.render + 0x240, functions)
        self.rectangle_program = rectangle
        self.axis_program = line
        self.axis_uniforms, self.axis_draws = {}, []
        self.raster_at_draw = []
        self.raster = {0xb71: False, 0xb44: False, 0xb90: False}
        self.axis_width = 2.0
        for address, form in ((0x30da70, "matrix"), (0x30da30, "rgba"), (0x30d9f0, "4f"),
                              (0x30d9a0, "2f"), (0x30d970, "1f"), (0x30d940, "bool")):
            self.stub(address, lambda *_, form=form: self.record_uniform(form))
        for index, (slot, name, registers) in enumerate((
            (0x48d620, "enable", (UC_X86_REG_RCX,)),
            (0x48d600, "disable", (UC_X86_REG_RCX,)),
            (0x48d5a0, "factors", (UC_X86_REG_RCX, UC_X86_REG_RDX)),
            (functions + 0x68, "program", (UC_X86_REG_RCX,)),
            (functions + 0x38, "vao", (UC_X86_REG_RCX,)),
            (0x48d618, "draw", (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)),
            (0x48d6b0, "scissor", (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)),
        )):
            address = self.exit + 0x140 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, lambda *_, op=name, args=registers: self.record_graphics(op, args))
        self.cpu.hook_add(UC_HOOK_CODE, self.texture_quad, begin=0xdb7e0, end=0xdb7e0)

    def record_uniform(self, form):
        program = self.reg(UC_X86_REG_RCX)
        if program not in (self.rectangle_program, self.axis_program):
            return
        uniforms = self.uniforms if program == self.rectangle_program else self.axis_uniforms
        index, = self.get("i", self.reg(UC_X86_REG_RDX))
        pointer = self.reg(UC_X86_REG_R8)
        stack = self.reg(UC_X86_REG_RSP)
        first, second = map(self.float_register, (UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        uniforms[index] = {
            "matrix": lambda: self.get("16d", pointer),
            "rgba": lambda: self.get("4f", pointer),
            "4f": lambda: (first, second, *self.get("f4xf", stack + 0x28)),
            "2f": lambda: (first, second),
            "1f": lambda: (first,),
            "bool": lambda: (pointer & 0xff,),
        }[form]()

    def record_graphics(self, operation, registers):
        values = tuple(self.reg(reg) for reg in registers)
        self.events.append((operation, *values))
        if operation == "program":
            self.active_program = values[0]
        if operation in ("enable", "disable") and values[0] in self.raster:
            self.raster[values[0]] = operation == "enable"
        if operation == "draw":
            self.raster_at_draw.append((values[0], tuple(self.raster.values()), self.axis_width))
            if self.active_program == 19:
                self.rectangle_draws.append(self.uniforms.copy())
            if self.active_program == 17:
                self.axis_draws.append(self.axis_uniforms.copy())

    def line_width(self, *_):
        self.axis_width = self.float_register(UC_X86_REG_XMM0)
        super().line_width()

    def stub(self, address, callback):
        if address not in (0xe1400, 0xe1560, 0x30db30, 0xdc350, 0xdb7e0, 0xdde60):
            super().stub(address, callback)

    def verify(self):
        for caller, target in ((0xb51f7, 0xdc350), (0xb5316, 0xdb7e0), (0xb53ce, 0xdc350),
                               (0xb542e, 0xdde60), (0xb5457, 0xdde60), (0xb5523, 0xdc350), (0xb569c, 0xdc350)):
            opcode, displacement = self.get("Bi", caller)
            assert opcode == 0xe8 and caller + 5 + displacement == target
        for mode, view_width in product(range(3), (160, 4, 6)):
            self.uniforms = {}
            self.active_program = 0
            self.rectangle_draws = []
            self.axis_draws.clear()
            self.put("2f", self.render + 0x250, view_width, 90)
            self.cpu.mem_write(self.render + 0x130, bytes(0x100))
            self.put("i", self.render + 0x90, 0)
            self.put("i", self.render + 0x11c, 0)
            for index in (3, 4, 7):  # Lighting, alpha test and depth test start enabled.
                self.put("i", self.render + 0x130 + 0x2c + index * 4, 1)
            points = [((6, 0, 8), (6, 0, 8), (0.25, 0.5, 0.75))]
            events = self.draw(1, 0, 0, 1, mode, 0, 0.5, points, (0, 0, 0))
            legacy = self.get("i", self.fixed) == (15,)
            quad = ("draw", 5, 4, 0x1403, 0)
            line = ("draw", 1, 2, 0x1403, 0)
            tint = tuple(map(f32, (0.05, 0.05, 0.05, (0.65, 0.75, 0.5)[mode])))
            expected = [("enable", 0xbe2), ("factors", 1, 1), ("bind-mask",),
                        ("program", 19), ("vao", 77), quad, ("finish-mask",), ("disable", 0xb71)]
            if legacy:
                expected.extend((("disable", 0xb50), ("disable", 0xbc0), ("enable", 0xde1)))
            expected.extend((("factors", 1, 0x303), ("bind-texture",), ("texture-quad", (0, 0, view_width, 90), tint),
                             ("program", 18), ("vao", 73), quad, ("finish-texture",),
                             ("program", 19), ("vao", 77), quad, ("program", 17)))
            if legacy:
                expected.append(("line-width", 1.0))
            expected.extend((("vao", 79), line, line, ("program", 19), ("vao", 77), quad, quad))
            assert events == expected, (mode, legacy, events)
            axis_models = (
                (98, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 42.5, 0, 1),
                (0, 0, 0, 0, 0, 73, 0, 0, 0, 0, 0, 0, 55, 6, 0, 1),
            )
            for uniforms, model in zip(self.axis_draws, axis_models, strict=True):
                close(uniforms[1], model)
                close(uniforms[2], (0.2, 0.2, 0.2, 0.5))
            assert len(self.rectangle_draws) == 4
            for uniforms, (x, y, width, height, radius, stroke, rgba) in zip(self.rectangle_draws, (
                    (55, 42.5, 100, 75, 3.75, 0, (1, 1, 1, 1)),
                    (55, 42.5, 100, 75, 3.75, 0.5, (0.33, 0.33, 0.33, 0.5)),
                    (55, 42.5, 4, 4, 1, 0, (0.75, 0.25, 0.5, 1)),
                    (49, 36.5, 4, 4, 1, 0, (0.25, 0.5, 0.75, 1))), strict=True):
                close(uniforms[1], (width, 0, 0, 0, 0, height, 0, 0, 0, 0, 0, 0, x, y, 0, 1))
                close(uniforms[17], (width * 0.5, height * 0.5))
                close(uniforms[16], (radius,) * 4)
                close(uniforms[2], rgba)
                close(uniforms[25], (stroke,))
                close(uniforms[9], (0,))
                if stroke:
                    close(uniforms[20], (0, 0, 0, 0))
        return 9

    def verify_raster_inheritance(self):
        legacy = self.get("i", self.fixed)[0] <= 36
        points = [((6, 0, 8), (6, 0, 8), (0.25, 0.5, 0.75))]
        for state in product((False, True), repeat=3):
            self.uniforms, self.rectangle_draws = {}, []
            self.axis_draws.clear()
            self.raster_at_draw.clear()
            self.active_program = 0
            self.raster = dict(zip((0xb71, 0xb44, 0xb90), state, strict=True))
            self.axis_width = 2.0
            self.cpu.mem_write(self.render + 0x130, bytes(0x100))
            self.put("i", self.render + 0x90, 0)
            self.put("i", self.render + 0x11c, 0)
            for offset, enabled in zip((0x178, 0x17c, 0x184), state, strict=True):
                self.put("i", self.render + offset, enabled)
            self.draw(1, 0, 0, 1, 0, 0, 0.5, points, (0, 0, 0))
            after_mask = (False, *state[1:])
            width = 1.0 if legacy else 2.0
            expected = ([(5, state, 2.0)] + [(5, after_mask, 2.0)] * 2 +
                        [(1, after_mask, width)] * 2 + [(5, after_mask, width)] * 2)
            assert self.raster_at_draw == expected, (state, self.raster_at_draw)
        return 8


def verify_axis_mesh(image):
    sample = VertexInitReplay(image)
    contents = []

    def record_upload(*_):
        target, size, data = (sample.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        contents.append((target, bytes(sample.cpu.mem_read(data, size))))

    upload, = sample.get("Q", sample.context + 0x10)
    sample.cpu.hook_add(UC_HOOK_CODE, record_upload, begin=upload, end=upload)
    sample.run(0xd9f46, 0xd9f51)
    sample.run(0xda097, 0xda09f)
    assert sample.run(0xda352, 0xda4ba) == [
        ("generate VAO", 100), ("bind VAO", 100), ("generate buffer", 101), ("bind buffer", 0x8892, 101),
        ("upload", 0x8892, 16, 0x88e4), ("enable attribute", 0), ("attribute", 0, 2, 0x1406, 0, 0, 0),
        ("generate buffer", 102), ("bind buffer", 0x8893, 102), ("upload", 0x8893, 4, 0x88e4),
    ], sample.calls
    assert sample.get("3I", sample.objects + 0x6c) == (101, 102, 100)
    assert contents == [(0x8892, struct.pack("<4f", 0, 0, 1, 1)), (0x8893, struct.pack("<2H", 0, 1))]


class RadarFrameScissorSample(RadarBlendSample):
    def stub(self, address, callback):
        if address != 0xd31d0:
            super().stub(address, callback)

    def verify_frame(self):
        for caller, target in ((0x88ed, 0xd31d0), (0x8cd9, 0xd31d0), (0x8dd6, 0xd1b10),
                               (0xd1dbd, 0xdb7e0), (0x8e57, 0xd8080), (0x8f90, 0xd1930)):
            opcode, displacement = self.get("Bi", caller)
            assert opcode == 0xe8 and caller + 5 + displacement == target

        self.events = []
        self.put("5Q", self.render + 8, self.transform_map, self.transform_map + 8, 0, 0, 1)
        self.put("16d", self.transforms, *(float(i % 5 == 0) for i in range(16)))
        framebuffer_map, storage, rows, combined, tint = (
            self.heap + offset for offset in (0x6000, 0x6200, 0x6600, 0x6800, 0x6a00)
        )
        self.put("2Q", self.render + 0xa0, framebuffer_map, framebuffer_map + 8)
        self.put("Q", framebuffer_map, storage)
        self.put("2Q", self.render + 0xb8, 0, 0)
        self.put("4I", rows + 0x20, 320, 180, 0, 37)
        self.put("I", rows + 0x30, 59)
        self.put("B", rows + 0x40, 1)
        self.put("2I", combined + 0x2c, 39, 61)
        self.put("B", combined + 0x40, 1)
        self.put("4f", tint, 1, 1, 1, 1)
        self.put("B", self.render + 0x260, 1)
        functions, = self.get("Q", 0x4a4e70)
        for index, (slot, name, registers) in enumerate((
            (functions + 0x90, "framebuffer", (UC_X86_REG_RCX, UC_X86_REG_RDX)),
            (0x48d5a8, "clear", (UC_X86_REG_RCX,)),
            (0x48d5b8, "clear-depth", ()),
            (0x48d5f8, "depth-mask", (UC_X86_REG_RCX,)),
            (0x48d598, "texture", (UC_X86_REG_RCX, UC_X86_REG_RDX)),
            (0x48d6f8, "viewport", (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)),
        )):
            address = self.exit + 0x240 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, lambda *_, op=name, args=registers:
                      self.events.append((op, *(self.reg(reg) for reg in args))))

        def call(address, rcx, rdx=0, r8=0, r9=0, color=0):
            self.put("Q", self.stack, self.exit)
            self.put("Q", self.stack + 0x28, color)
            for reg, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, rcx), (UC_X86_REG_RDX, rdx),
                               (UC_X86_REG_R8, r8), (UC_X86_REG_R9, r9)):
                self.set(reg, value)
            self.cpu.emu_start(address, self.exit, count=5000)
            assert self.reg(UC_X86_REG_RIP) == self.exit

        enable, = self.get("Q", 0x48d620)
        scissor, = self.get("Q", 0x48d6b0)
        call(enable, 0xc11)
        call(scissor, 3, 4, 81, 110)
        call(0xd31d0, rows, self.render)
        call(0xd31d0, combined, self.render)
        call(0xd1b10, rows, self.render, 320, 180, tint)
        call(0xd8080, functions, 0x8d40, 0)
        call(0xd1930, combined, self.render)
        quad = ("draw", 5, 4, 0x1403, 0)
        expected = [("enable", 0xc11), ("scissor", 3, 4, 81, 110),
                    ("framebuffer", 0x8d40, 37), ("clear-depth",), ("clear", 0x4100),
                    ("framebuffer", 0x8d40, 39), ("clear-depth",), ("clear", 0x4100),
                    ("viewport", 0, 0, 320, 180)]
        if self.get("i", self.fixed) == (15,):
            expected.append(("enable", 0xde1))
        expected.extend((("texture", 0xde1, 59), ("texture-quad", (0, 0, 320, 180), (1, 1, 1, 1)),
                         ("program", 18), ("vao", 73), quad, ("texture", 0xde1, 0), ("depth-mask", 1),
                         ("framebuffer", 0x8d40, 0), ("texture", 0xde1, 61), quad))
        assert self.events == expected, self.events


class RadarLifecycleSample(RadarSample):
    def __init__(self, image, version):
        super().__init__(image, version)
        self.prepare_sample(0, False)
        self.now = 1000
        self.tick = self.reads = self.scans = 0
        self.clear_target = self.exit + 0x100
        record = self.take(0x28)
        self.put("Q", 0x49ead8, record)
        self.put("I", record + 0x20, 0x2c981288)
        self.put("Q", 0x49eb58, self.clear_target)
        self.put("B", 0x49eb60, 1)
        self.put("i", 0x49eae4, 0)
        self.put("Q", 0x465680, self.take(1))
        self.put("Q", 0x49ea48, self.take(0x1e0))
        client = self.take(0x28)
        bridge = self.take(8)
        bridge_vtable = self.take(0x50)
        self.put("Q", self.context, client)
        self.put("Q", client, bridge)
        self.put("Q", bridge, bridge_vtable)
        self.put("Q", bridge_vtable + 0x48, self.exit + 0x110)
        self.stub(self.exit + 0x110, self.read_tick)

        # Supply host wrappers and GL seams while running the original tick/dispatch path.
        self.live_player = self.player
        self.live_world = self.live_settings = 1
        self.stub(0xe8d20, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.stub(0x30e70, lambda *_: None)
        self.stub(0x30e900, lambda *_: self.set(UC_X86_REG_RAX, 0))
        self.stub(0x30f90, self.refresh_frame)
        self.stub(0x31530, lambda *_: self.cpu.mem_write(
            self.reg(UC_X86_REG_RCX), bytes(self.cpu.mem_read(self.context, 0x78))))
        self.cpu.hook_add(UC_HOOK_CODE, self.count_scan, begin=0xb3e40, end=0xb3e40)

        vtable = self.take(0x70)
        first, = self.get("Q", 0x46cf08)
        image_base = first - 0xb5840
        for offset, address in ((0x10, 0x49070), (0x20, 0xb59c0), (0x28, 0x3e380),
                                (0x30, 0x490a0), (0x38, 0xb3e40), (0x68, 0xb4e10)):
            original, = self.get("Q", 0x46cf08 + offset)
            assert original - image_base == address
            self.put("Q", vtable + offset, address)
        stages = self.take(8)
        self.put("2i", stages, 2, 16)
        self.put("Q", self.hud, vtable)
        self.put("3Q", self.hud + 0x60, stages, stages + 8, stages + 8)
        self.directory = self.take(8)
        self.put("Q", self.directory, self.hud)
        self.stub(0x3da90, lambda *_: self.put(
            "3Q", self.reg(UC_X86_REG_RCX), self.directory, self.directory + 8, self.directory + 8))
        self.refresh_frame()
        self.new_render_frame()

    def read_tick(self, *_):
        self.reads += 1
        self.set(UC_X86_REG_RAX, self.tick)

    def refresh_frame(self, *_):
        for field, reference, value in (
            (0x10, 0x108, self.live_world), (0x18, 0x100, self.live_player),
            (0x28, 0x110, self.live_settings),
        ):
            self.put("Q", self.context + field, self.context + reference)
            self.put("Q", self.context + reference, value)

    def count_scan(self, *_):
        self.scans += 1

    def enable(self, enabled):
        previous, = self.get("B", self.hud + 0x84)
        self.put("B", self.config + 0x520, enabled)
        self.call_module(0xb59c0)
        assert self.get("B", self.hud + 0x84) == (enabled,)
        if previous != enabled:
            self.set(UC_X86_REG_R8, enabled)
            self.call_module(0x3e380)
            self.call_module(0x5230)

    def new_render_frame(self):
        self.cpu.emu_start(0x2e8dc, 0x2e8e6, count=1)
        assert self.get("i", 0x49eae0) == (0,)

    def clear(self, tick, *, mask=0x100, read=True, scan=False):
        self.tick = tick
        reads, scans = self.reads, self.scans
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.clear_target)
        self.set(UC_X86_REG_RDX, mask)
        self.cpu.emu_start(0x2de20, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert (self.reads - reads, self.scans - scans) == (read, scan)
        if read:
            assert self.get("i", 0x49eae4) == (tick,)

    def cached_marker_x(self, *, yaw=0, partial=1):
        stage16 = self.buckets_present(16)
        self.new_render_frame()
        if not stage16:
            return ()
        events = self.draw(1, 0, 0, 0, 0, yaw, partial, None, (0, 0, 0))
        return tuple(event[1][0] + 2 for event in events
                     if event[0] == "rectangle" and event[1][2:] == (4, 4))

    def buckets_present(self, stage):
        self.put("i", self.context + 0x1e0, stage)
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.context + 0x1e0)
        self.cpu.emu_start(0x58b0, self.exit, count=100)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        return self.reg(UC_X86_REG_RAX) & 0xff

    def check_lifecycle(self):
        pending = self.objects + 0x400
        self.enable(True)
        self.clear(0)
        assert self.cached_marker_x() == (50,)
        self.clear(1, mask=0x4100, read=False)
        self.clear(1, scan=True)
        original = self.snapshot()
        assert original[0][:6] == (6, 0, 8, 5, -1, 7)
        self.put("6d", pending + 0x140, 8, 0, 0, 5, 0, 0)
        self.clear(2, read=False)  # Tick changed after the matching depth clear.
        assert self.snapshot() == original
        close(self.cached_marker_x(yaw=180, partial=0), (50, 55))
        self.clear(2, scan=True)
        assert self.snapshot()[0][:6] == (8, 0, 0, 5, 0, 0)
        close(self.cached_marker_x(), (50, 42))

        for tick, reference in enumerate(("live_world", "live_player", "live_settings"), 3):
            saved = getattr(self, reference)
            setattr(self, reference, 0)
            self.put("6d", pending + 0x140, 4, 0, 0, 4, 0, 0)
            retained = self.snapshot()
            self.clear(tick)
            assert self.snapshot() == retained
            if reference == "live_player":
                self.new_render_frame()
            else:
                close(self.cached_marker_x(), (50, 42))
            setattr(self, reference, saved)
            self.clear(tick)
            assert self.snapshot() == retained
            self.new_render_frame()

        new_player = self.objects + 0xe00
        self.live_player = new_player
        self.live_world = 2
        self.clear(5)
        assert self.get("Q", self.context + 0x100) == (self.player,)
        close(self.cached_marker_x(), (50, 42))
        self.put("2Q", new_player, self.entity_bridge, 7)
        self.put("3d", new_player + 0x170, 0, 0, 0)
        self.put("Q", self.list, new_player)
        self.clear(6, scan=True)
        assert self.get("Q", self.context + 0x100) == (new_player,)
        close(self.cached_marker_x(), (50, 46))

        retained = self.snapshot()
        self.enable(False)
        self.put("6d", pending + 0x140, 2, 0, 0, 2, 0, 0)
        self.clear(7)
        assert self.snapshot() == retained
        assert self.cached_marker_x() == ()
        self.enable(True)
        self.clear(7)
        close(self.cached_marker_x(), (50, 46))
        self.clear(8, scan=True)
        close(self.cached_marker_x(), (50, 48))
        return self.reads, self.scans

    def check_missing_fireball_class(self):
        self.prepare_sample(2, False)
        self.enable(True)
        self.clear(1, scan=True)
        ordinary = ((6, 0, 8), (8, 0, 0))
        assert tuple(row[:3] for row in self.snapshot()) == ordinary
        self.new_render_frame()

        fireball, = self.get("Q", self.list + 0x200 + 4 * 16)
        bridge = self.take(0x3b0)
        self.put("Q", bridge, self.vtable)
        self.put("2Q", bridge + 0x3a0, 0, 0)
        self.put("Q", self.vtable + 0x188, 0xf3c80)
        self.put("Q", fireball, bridge)
        self.put("B", fireball + 0x198, 0xff)
        self.put("B", self.config + 0x534, 1)
        self.put("3f", self.config + 0x554, 0, 1, 0)
        calls = []
        for entry in (0xf3c80, 0xf3d4b):
            self.cpu.hook_add(UC_HOOK_CODE, lambda _cpu, address, *_: calls.append(address),
                              begin=entry, end=entry)

        self.clear(2, scan=True)
        assert calls == [0xf3c80]  # The empty class handle bypasses the JNI call.
        assert self.get("B", fireball + 0x198) == (0,)
        points = self.snapshot()
        assert tuple(row[:3] for row in points) == ordinary
        assert tuple(row[6:] for row in points) == ((0.25, 0.5, 0.75), (0, 1, 0))
        assert len(self.cached_marker_x()) == 3  # Self and both ordinary points.

    def check_field_changes(self):
        self.prepare_sample(2, True)
        self.enable(True)
        self.clear(1, scan=True)
        original = self.snapshot()
        assert tuple(row[:3] for row in original) == ((6, 0, 8), (8, 0, 0), (22, 0, 0))

        def markers(radius, scale=1):
            self.new_render_frame()
            events = self.draw(scale, 0, 0, 0, 0, 0, 1, None, (0, 0, 0), radius=radius)
            size = 4 / scale
            return [event for event in events if event[0] == "rectangle" and event[1][2:] == (size, size)]

        # Stage 16 reads the current radius and scale without rebuilding the point records.
        assert len(markers(10)) == 2  # Sampling includes the distance-10 point. Drawing does not.
        assert len(markers(11)) == 3
        expanded = markers(23)
        assert len(expanded) == len(markers(23, 2)) == 4
        assert self.snapshot() == original

        self.put("i", self.config + 0x528, 1)
        self.put("B", self.config + 0x534, 0)
        self.put("3f", self.config + 0x554, 0, 1, 0)
        self.clear(1)
        assert markers(23) == expanded
        assert self.snapshot() == original

        self.put("i", self.config + 0x52c, 10)
        self.clear(2, scan=True)
        points = self.snapshot()
        assert len(points) == 1 and points[0][:3] == (8, 0, 0) and points[0][6:] == (0, 1, 0), points
        assert [event[3] for event in markers(23)] == [(0.75, 0.25, 0.5, 1), (0, 1, 0, 1)]


class EntityCacheSample(QueueSample):
    """Run the shared entity wrappers, with JNI and module callbacks supplied by the fixture."""

    vectors = (0x60, 0x78, 0x90)
    frame_vectors = (0x38, 0x40, 0x48)

    def __init__(self, image, version):
        super().__init__(image)
        self.now = 1000
        self.tick = 0
        self.events = []
        self.released = []
        # The high byte identifies the simulated Java type, and the low byte distinguishes instances.
        self.members = (0x101, 0x202, 0x303, 0x404, 0x105, 0x206)
        self.cursor = 0
        self.draw_enabled = True
        self.clear_target = self.exit + 0x180
        self.cpu.mem_write(self.context, bytes(0xb8))
        self.put("B", self.config + 0x6c1, 0)
        self.put("Q", 0x49eb58, self.clear_target)
        self.put("B", 0x49eb60, 1)
        self.put("2i", 0x49eae4, 0, 0)
        for address in (0x465210, 0x465680, 0x466220, 0x466228):
            self.put("Q", address, self.take(8))
        self.put("i", self.get("Q", 0x465210)[0], version)
        record = self.take(0x28)
        self.put("Q", 0x49ead8, record)
        self.put("I", record + 0x20, 0x2c981288)

        client = self.take(0x118)
        bridge, vtable = self.take(8), self.take(0x1c0)
        self.put("Q", self.context, client)
        self.put("Q", client, bridge)
        self.put("Q", bridge, vtable)
        self.world = self.take(0x28)
        self.player = self.take(0x1b0)
        self.camera = self.take(0x1b0)
        self.settings = self.take(8)
        self.live_world, self.live_player, self.live_settings = self.world, self.player, self.settings
        for offset, callback in (
            (0x48, lambda *_: self.result(self.tick)),
            (0x108, lambda *_: self.reference("settings", self.live_settings)),
            (0x140, lambda *_: self.reference("player", self.live_player)),
            (0x148, lambda *_: self.reference("camera", self.camera)),
            (0x150, lambda *_: self.reference("world", self.live_world)),
            (0x158, lambda *_: self.float_result(0.5)),
            (0x1b8, lambda *_: self.result(1)),
            (0xe0, lambda *_: self.result(0)),
            (0xe8, lambda *_: self.result(0)),
        ):
            self.bind_slot(vtable + offset, callback)

        self.stub(0xe8d20, lambda *_: self.result(self.context))
        self.stub(0x31d50, lambda *_: self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0))
        self.stub(0x58f0, self.dispatch)
        self.stub(0x58b0, self.draw_subscription)
        self.stub(0x6250, lambda *_: self.observe_frame("draw", self.reg(UC_X86_REG_RCX)))
        self.stub(0x30e900, lambda *_: self.result(1))
        self.stub(0xd3440, lambda *_: self.result(1))
        self.bind_slot(0x48d5a8, lambda *_: None)
        for address, name in ((0x30e70, "clear"), (0x30f90, "rebuild")):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, name=name: self.record_tick(name), begin=address, end=address)
        self.bind_world()

    def bind_world(self):
        bridge, vtable = self.take(0x210), self.take(0x70)
        self.put("2Q", self.world, bridge, 0x8f)
        self.put("Q", bridge, vtable)
        self.put("Q", vtable + 0x68, 0x1aca30)
        owner, jni, jni_vtable = self.take(0x20), self.take(8), self.take(0x570)
        self.put("Q", bridge + 8, owner)
        self.put("Q", owner + 0x18, jni)
        self.put("Q", jni, jni_vtable)
        self.put("6Q", bridge + 0x58, 1, 2, 3, 4, 5, 6)
        for offset, kind in ((0x1f8, 10), (0x208, 20)):
            host_type, type_vtable = self.take(8), self.take(0x28)
            self.put("Q", host_type, type_vtable)
            self.put("Q", bridge + offset, host_type)
            self.bind_slot(type_vtable + 0x20, lambda *_, kind=kind: self.result(kind))
        self.bind_slot(jni_vtable + 0x100, self.is_instance)
        self.bind_slot(jni_vtable + 0x2f8, lambda *_: self.result(11))
        self.bind_slot(jni_vtable + 0x558, lambda *_: self.result(len(self.members)))
        self.bind_slot(jni_vtable + 0x568, lambda *_: self.result(self.members[self.reg(UC_X86_REG_R8)]))
        self.bind_slot(jni_vtable + 0xb8, lambda *_: None)
        self.entity_bridge, entity_vtable = self.take(8), self.take(0x150)
        self.put("Q", self.entity_bridge, entity_vtable)
        self.bind_slot(entity_vtable + 0x148, lambda *_: self.result(self.reg(UC_X86_REG_RDX) >> 8 == 2))
        self.bind_slot(0x469a58 + 0x10, self.release_entity)
        for offset in self.vectors:
            start = self.take(0x80)
            self.put("3Q", self.context + offset, start, start, start + 0x80)
        self.stub(0xf05b0, self.call_object)
        self.stub(0xf7130, lambda *_: self.result(self.cursor < len(self.members)))
        self.stub(0x76410, self.wrap_entity)
        self.cpu.hook_add(UC_HOOK_CODE, self.enumerate_entities, begin=0x1aca30, end=0x1aca30)

    def bind_slot(self, slot, callback):
        address = self.take(16)
        self.put("Q", slot, address)
        self.stub(address, callback)

    def result(self, value):
        self.set(UC_X86_REG_RAX, value)

    def reference(self, name, pointer):
        self.events.append((name,))
        self.put("2Q", self.reg(UC_X86_REG_RCX), pointer, 0)

    def draw_subscription(self, *_):
        phase, = self.get("i", self.reg(UC_X86_REG_RCX))
        self.result(self.draw_enabled and phase == 14)

    def is_instance(self, *_):
        kind = self.reg(UC_X86_REG_RDX) >> 8
        self.result(kind in (2, 3, 4) if self.reg(UC_X86_REG_R8) == 10 else kind == 3)

    def call_object(self, *_):
        method = self.reg(UC_X86_REG_R8)
        if method == 6:
            self.result(self.members[self.cursor])
            self.cursor += 1
        else:
            assert method in (2, 3, 4), method
            self.result(12)

    def wrap_entity(self, *_):
        assert self.reg(UC_X86_REG_R8) & 0xff == 1
        wrapper = self.reg(UC_X86_REG_RCX)
        self.put("2Q", wrapper, self.entity_bridge, self.reg(UC_X86_REG_RDX))
        self.put("B", wrapper + 0x196, 0xff)

    def release_entity(self, *_):
        self.released.append(self.get("Q", self.reg(UC_X86_REG_RCX) + 0x18)[0])

    def record_tick(self, event):
        self.events.append((event, self.get("i", 0x49eae4)[0]))

    def enumerate_entities(self, *_):
        self.record_tick("enumerate")
        self.cursor = 0
        stack = self.reg(UC_X86_REG_RSP)
        vectors = self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_R9), self.get("Q", stack + 0x28)[0]
        assert vectors == tuple(self.context + offset for offset in self.vectors)
        assert all(self.get("2Q", vector)[0] == self.get("2Q", vector)[1] for vector in vectors)

    def wrappers(self):
        groups = []
        for offset in self.vectors:
            start, end = self.get("2Q", self.context + offset)
            groups.append(tuple(self.get("Q", address)[0] for address in range(start, end, 16)))
        return tuple(groups)

    def member_ids(self, groups):
        return tuple(tuple(self.get("Q", wrapper + 8)[0] for wrapper in group) for group in groups)

    def observe_frame(self, event, frame):
        slots = tuple(self.get("Q", frame + offset)[0] for offset in self.frame_vectors)
        assert slots == tuple(self.context + offset for offset in self.vectors)
        self.events.append((event, self.wrappers()))

    def dispatch(self, *_):
        phase, = self.get("i", self.reg(UC_X86_REG_RDX))
        self.observe_frame(f"phase{phase}", self.reg(UC_X86_REG_RCX))

    def run(self, address, *, rcx=None, rdx=0, end=None):
        # At the isolated call sites the original caller's stack is 16-byte aligned.
        stack = self.stack if end is None else self.stack - 8
        self.put("Q", stack, self.exit)
        self.set(UC_X86_REG_RSP, stack)
        self.set(UC_X86_REG_RCX, self.context if rcx is None else rcx)
        self.set(UC_X86_REG_RDX, rdx)
        stop = self.exit if end is None else end
        self.cpu.emu_start(address, stop, count=50000)
        assert self.reg(UC_X86_REG_RIP) == stop

    def new_frame(self):
        self.run(0x2e62d, end=0x2e634)
        self.run(0x2e8dc, end=0x2e8e6)

    def depth(self, tick, mask=0x100):
        self.tick = tick
        self.run(0x2de20, rcx=self.clear_target, rdx=mask)

    def expect_events(self, *events):
        assert tuple(self.events) == events, self.events
        self.events.clear()

    def check_lifecycle(self):
        host = (("world",), ("player",), ("camera",), ("settings",))
        self.run(0xea7cd, end=0xea7d2)
        self.expect_events(("rebuild", 0), *host, ("enumerate", 0))
        initial = self.wrappers()
        assert self.member_ids(initial) == ((0x202, 0x206), (0x202, 0x404, 0x206), (0x101, 0x105))
        assert initial[0] == (initial[1][0], initial[1][2])
        assert self.released == [0x303]

        other = initial[2][0]
        self.put("i", other + 0xd0, 42)
        self.put("3f", other + 0x134, 11, 12, 13)
        self.put("6d", other + 0x140, 21, 22, 23, 31, 32, 33)
        self.put("3d", other + 0x170, 9, 8, 7)
        self.put("B", other + 0x198, 1)
        self.put("2Q", other + 0x48, self.clear_target, 0)
        for call, resume in ((0x2e63f, 0x2e644), (0x2ec20, 0x2ec25)):
            self.run(call, end=resume)
            self.expect_events(("clear", 0))
            assert self.wrappers() == initial
        assert self.get("i", other + 0xd0) == (42,)
        assert self.get("3f", other + 0x134) == (11, 12, 13)
        assert self.get("6d", other + 0x140) == (21, 22, 23, 31, 32, 33)
        assert self.get("B", other + 0x198) == (1,)
        assert self.get("3Q", other + 0x170) == (0x7fefffffffffffff,) * 3
        assert self.get("2Q", other + 0x48) == (0, 0)

        self.new_frame()
        self.tick = 1
        self.members = (0x404, 0x107, 0x202)
        self.run(0x2e100, rdx=0xde1)
        self.expect_events(("clear", 0), ("phase1", initial), ("clear", 0))
        self.depth(1, 0x4100)
        self.expect_events()
        assert self.wrappers() == initial
        self.depth(1)
        second = self.wrappers()
        assert self.member_ids(second) == ((0x202,), (0x404, 0x202), (0x107,))
        assert second[0][0] != initial[0][0]
        assert self.released == [0x303, 0x206, 0x404, 0x202, 0x105, 0x101]
        self.expect_events(("clear", 1), ("rebuild", 1), *host, ("enumerate", 1), ("phase2", second),
                           ("draw", second), ("clear", 1))
        self.depth(2)
        self.expect_events()
        assert self.wrappers() == second

        self.new_frame()
        self.depth(1)
        self.expect_events(("clear", 1), ("draw", second), ("clear", 1))
        self.new_frame()
        self.live_player = self.live_settings = 0
        self.draw_enabled = False
        self.depth(2)
        third = self.wrappers()
        assert self.member_ids(third) == self.member_ids(second) and third != second
        self.expect_events(("clear", 2), ("rebuild", 2), *host, ("enumerate", 2))
        self.new_frame()
        self.live_player, self.live_settings = self.player, self.settings
        self.depth(2)
        self.expect_events()
        assert self.wrappers() == third

        self.new_frame()
        self.live_world = 0
        self.depth(3)
        self.expect_events(("clear", 3), ("rebuild", 3), *host)
        self.new_frame()
        self.live_world = self.world
        self.depth(3)
        self.expect_events()
        assert self.wrappers() == ((), (), ())
        self.new_frame()
        self.members = ()
        self.depth(0)
        self.expect_events(("clear", 0), ("rebuild", 0), *host, ("enumerate", 0), ("phase2", ((), (), ())))
        self.new_frame()
        self.members = (0x202,)
        self.depth(0)
        self.expect_events()
        assert self.wrappers() == ((), (), ())

    def check_hud_camera_lifecycle(self, version):
        self.draw_enabled = False
        wrapper, = self.get("Q", self.context)
        bridge, = self.get("Q", wrapper)
        vtable, = self.get("Q", bridge)
        protocol, = self.get("Q", 0x465210)
        live_camera = self.camera
        self.bind_slot(vtable + 0x148, lambda *_: self.reference("camera", live_camera))
        self.bind_slot(vtable + 0xa8, lambda *_: self.reference("screen", 0))
        self.put("Q", 0x49ea48, self.queue)
        self.put("B", self.queue + 0x1d8, 1)
        self.put("B", 0x49ea61, 1)
        self.put("f", self.camera + 0x108, 1.75)
        stamp, frame = self.take(8), self.take(0x100)
        self.put("q", stamp, 200)
        self.cpu.hook_add(UC_HOOK_CODE, lambda cpu, *_: cpu.emu_stop(), begin=0x8559, end=0x8559)

        def swap(previous_eye):
            self.put("2f", self.context + 0xa8, 2.0, previous_eye)
            self.run(0x31530, rcx=frame, rdx=stamp)
            self.run(0x31600, rcx=wrapper)
            if not self.reg(UC_X86_REG_RAX) & 0xff:
                return False, False
            self.put("Q", self.stack, self.exit)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, frame)
            self.cpu.emu_start(0x8470, self.exit, count=1000)
            end = self.reg(UC_X86_REG_RIP)
            assert end in (self.exit, 0x8559), hex(end)
            return True, end == 0x8559

        self.run(0xea7cd, end=0xea7d2)
        assert self.get("Q", self.context + 0x30) == (self.camera,)
        assert swap(-1.0) == (True, True)
        live_camera = 0
        self.new_frame()
        self.depth(1)
        assert self.get("Q", self.context + 0x30) == (0,)
        assert swap(-1.0) == (False, False)

        live_camera = self.camera
        self.new_frame()
        self.depth(1)
        assert self.get("Q", self.context + 0x30) == (0,)
        assert swap(-1.0) == (True, False)
        for value in (15, 25, 26, 36, 37, 54):
            self.put("i", protocol, value)
            assert swap(-1.0) == (True, False), value
            assert swap(1.0) == (True, value >= 26), value

        self.put("i", protocol, version)
        self.new_frame()
        self.depth(2)
        assert self.get("Q", self.context + 0x30) == (self.camera,)
        assert swap(-1.0) == (True, True)


def check_draw(sample, trace=None):
    points = (
        ((20, 0, 10), (10, 0, 10), (1, 0, 0)),
        ((50, 0, 0), (40, 0, 0), (0, 0, 1)),
        ((0, 50, 0), (0, 50, 0), (1, 1, 0)),
        ((0, 0, -49), (0, 0, -49), (0, 1, 0)),
    )
    cases = tuple(product((0.75, 1.25, 2.0), (0, 1), (0, 1), (0, 1), range(3),
                          (-180, -90, 0, 90, 180), (0, 0.5, 1)))
    trace_requests = []
    original_points = []
    for scale, fps, header, framed, alpha_mode, yaw, partial in cases:
        position = ((0, 0, 0), (100, 64, -200), (29_999_000, -64, 1500))[alpha_mode]
        world_points = [(tuple(a + b for a, b in zip(current, position, strict=True)),
                         tuple(a + b for a, b in zip(previous, position, strict=True)), color)
                        for current, previous, color in points]
        events = sample.draw(scale, fps, header, framed, alpha_mode, yaw, partial, world_points, position)
        commands = [event[0] for event in events]
        assert commands[:7] == ["bind-mask", "rectangle", "finish-mask", "bind-texture",
                                "texture-quad", "finish-texture", "rectangle"]
        assert commands[7:10] == (["line-width", "line", "line"] if sample.get("i", sample.fixed)[0] == 15
                                  else ["line", "line", "rectangle"])
        frame = events[1]
        top = (12.5 + 5 + 5 * framed) * 1.5 + 5 if fps and header else 5
        close(frame[1], (5 / scale, top / scale, 100, 75))
        close(frame[2], ((12.5 + 10) / 3 / scale,) * 4)
        close(frame[3], (1, 1, 1, 1))
        close(frame[-1][:2], (scale, 0))
        close(events[6][-1][:2], (scale, 0))
        close(events[6][-1][12:14], (5, top))
        close(events[4][1], (0, 0, 160, 90))
        close(events[4][2], (0.05, 0.05, 0.05, (0.65, 0.75, 0.5)[alpha_mode]))
        close(events[6][1], (0, 0, 100, 75))
        close(events[6][4], (0.33, 0.33, 0.33, 0.5, 2 / scale))
        lines = [event for event in events if event[0] == "line"]
        assert [line[1] for line in lines] == [(1, 37.5, 98, 0), (50, 1, 0, 73)]
        if sample.get("i", sample.fixed)[0] == 15:
            assert events[7] == ("line-width", 1.0)
        for _, _, color in lines:
            close(color, (0.2, 0.2, 0.2, 0.5))
        markers = [event for event in events[7:] if event[0] == "rectangle"]
        close(markers[0][1], (50 - 2 / scale, 37.5 - 2 / scale, 4 / scale, 4 / scale))
        close(markers[0][3], (0.75, 0.25, 0.5, 1))
        theta = f32(f32(yaw + 180) * f32(math.pi / 180))
        sine, cosine = f32(math.sin(theta)), f32(math.cos(theta))
        positions = []
        for (current, previous, color), (world_current, world_previous, _) in zip(points, world_points, strict=True):
            if trace:
                trace_requests.append((*position, yaw, partial, 50, scale, *world_current, *world_previous))
            dx, dy, dz = (before + (now - before) * partial for now, before in zip(current, previous, strict=True))
            if dx * dx + dy * dy + dz * dz < 50**2:
                left = min(100 - 5 / scale, max(5 / scale, 50 + dz * sine + dx * cosine))
                top = min(75 - 5 / scale, max(5 / scale, 37.5 + (dz * cosine - dx * sine) / (50 / 37.5)))
                positions.append(((left - 2 / scale, top - 2 / scale, 4 / scale, 4 / scale), color))
                if trace:
                    rectangle, size = markers[len(positions)][1], f32(2 / scale)
                    original_points.append((rectangle[0] + size, rectangle[1] + size))
            elif trace:
                original_points.append(None)
        assert len(markers) == len(positions) + 1
        for marker, (position, color) in zip(markers[1:], positions, strict=True):
            close(marker[1], position)
            close(marker[2], (2 / scale,) * 4)
            close(marker[3], (*color, 1))
    if trace:
        request = "".join(" ".join(map(str, row)) + "\n" for row in trace_requests)
        output = subprocess.run([trace.resolve()], input=request, text=True, capture_output=True, check=True).stdout
        for line, original in zip(output.splitlines(), original_points, strict=True):
            if original is None:
                assert line == "none", line
            else:
                close(tuple(map(float, line.split())), original)
    return len(cases)


def check_translated_markers(sample):
    position = (0, 0, 0)
    point = (position, position, (1, 0, 0))
    cases = tuple(product((0.01, 0.02, 0.03), (0, 1)))
    for scale, header in cases:
        events = sample.draw(scale, header, header, 0, 0, 0, 0.5, [point], position)
        command, (x, y, width, height), _, color, _, _, model = events[-1]
        assert command == "rectangle" and color == (1, 0, 0, 1)
        assert x + width < 0 or y + height < 0, (x, y, width, height)
        top = (12.5 + 5) * 1.5 + 5 if header else 5
        close((2 * (model[12] + model[0] * (x + width / 2)),
               2 * (model[13] + model[5] * (y + height / 2))),
              (200 * scale, 2 * (top - 5) + 150 * scale))
    return len(cases)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("legacy", type=Path)
    parser.add_argument("modern", type=Path)
    parser.add_argument("--trace", type=Path)
    args = parser.parse_args()
    for path, version in ((args.legacy, 15), (args.modern, 54)):
        image = path.read_bytes()
        sample = RadarSample(image, version)
        appearances = check_draw(sample, args.trace)
        for enabled in (0, 1, 255):
            sample.put("B", sample.config + 0x520, enabled)
            sample.call_module(0xb59c0)
            assert sample.get("B", sample.hud + 0x84) == (enabled,)
        for mode, projectiles in product(range(3), (0, 1)):
            records = sample.sample(mode, projectiles)
            expected = ((6, 0, 8),) if mode == 0 else ((8, 0, 0),) if mode == 1 else ((6, 0, 8), (8, 0, 0))
            if projectiles:
                expected += ((22, 0, 0),)
            assert tuple(row[:3] for row in records) == expected, (mode, projectiles, records)
            for row, position in zip(records, expected, strict=True):
                assert row[3:6] == tuple(coordinate - 1 for coordinate in position)
                colors = {6: (0.25, 0.5, 0.75), 8: (0.875, 0.625, 0.375), 22: (0, 0.25, 1)}
                assert row[6:] == colors[position[0]]
        print(f"{path}: {appearances} stage-16 draws, 6 stage-2 snapshots, 3 activation states")
        translated_markers = check_translated_markers(sample)
        print(f"{path}: {translated_markers} negative local marker rectangles submitted inside the window")
        states = sum(RadarBlendSample(image, gate).verify() for gate in (15, 54))
        print(f"{path}: {states} radar mask, composite, outline, axis and marker raster paths matched")
        raster_cases = sum(RadarBlendSample(image, gate).verify_raster_inheritance() for gate in (36, 37))
        verify_axis_mesh(image)
        print(f"{path}: {raster_cases} incoming radar raster combinations and native axis mesh matched")
        RadarFrameScissorSample(image, version).verify_frame()
        print(f"{path}: HUD row capture, combined copy and window output preserved the active scissor")
        sample.check_local_center()
        RadarSample(image, version).check_local_yaw(version)
        print(f"{path}: stage-2 and stage-16 local player interpolation cache matched")
        RadarSample(image, 54).check_camera_angles()
        print(f"{path}: stage-14 camera and billboard angle cache read order matched")
        RadarSample(image, version).check_yaw_bridges()
        print(f"{path}: 20 yaw bridge cases matched null guards and Java call behavior")
        reads, scans = RadarLifecycleSample(image, version).check_lifecycle()
        print(f"{path}: lifecycle matched {reads} tick reads and {scans} radar scans")
        RadarLifecycleSample(image, version).check_missing_fireball_class()
        print(f"{path}: missing Fireball class skipped only the projectile points")
        RadarLifecycleSample(image, version).check_field_changes()
        print(f"{path}: radius and scale redraw immediately, while mode, projectiles and colors wait for the next scan")
        EntityCacheSample(image, version).check_lifecycle()
        print(f"{path}: shared player, living, and other entity cache lifecycle matched")
        EntityCacheSample(image, version).check_hud_camera_lifecycle(version)
        print(f"{path}: stage 16 live and retained camera gates and eye history version threshold matched")
        if args.trace:
            print(f"{path}: {appearances * 4} native point projections matched")


if __name__ == "__main__":
    main()
