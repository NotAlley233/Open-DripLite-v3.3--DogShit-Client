"""Replay position interpolation and compare held trajectory redraws offline."""

import argparse
from itertools import product
import math
import re
import sys
from pathlib import Path
import subprocess
import struct

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.gl_vertex_init_replay import VertexInitReplay
from tests.visual.item_esp_shaders_sample import Image, capture
from tests.visual.notifications_differential import Sample
from tests.visual.trajectories_steps_sample import TrajectorySample, double_register, single


MISSING = (-1.0, -1.0, -1.0)
ORIGIN = (7.25, 2.5, -1.125)
CAMERA = (7.0, 3.75, -1.0)
INTERSECTION = (0.125, 1.75, 0.0)
BOUNDS = (2.0, 3.0, 4.0, 3.0, 5.0, 5.0)
ENTITY_START = (2.5, 3.0, 4.5)
NORMAL = (0.0, 0.0, 1.0)
CELL = (7, 8, 9)
POSITION_SENTINEL = float.fromhex("0x1.fffffffffffffp+1023")
POSITION_NAN, = struct.unpack("<d", struct.pack("<Q", 0x7FF8000000001234))


class InterpolationSample(Sample):
    entity = Sample.objects
    current = entity + 0x140
    previous = entity + 0x158
    derived = entity + 0x170
    bridge = Sample.objects + 0x400
    reference = Sample.objects + 0x500
    output = Sample.objects + 0x600
    direct_handle = 0x1234
    resolved_handle = 0x5678

    def __init__(self, image):
        super().__init__(image)
        bridge_vtable = self.vtable + 0x100
        reference_vtable = self.vtable + 0x400
        self.put("3Q", self.entity, self.bridge, self.direct_handle, self.reference)
        self.put("Q", self.bridge, bridge_vtable)
        self.put("Q", self.reference, reference_vtable)
        self.put("Q", reference_vtable + 0x20, self.exit + 0x100)
        self.stub(self.exit + 0x100, self.resolve_reference)
        self.host = {}
        coordinates = (("previous_x", 0x2B0, 2.0), ("previous_y", 0x2B8, -8.0), ("previous_z", 0x2C0, 32.0),
                       ("current_x", 0x2C8, 6.0), ("current_y", 0x2D8, 8.0), ("current_z", 0x2E8, 16.0))
        for index, (source, slot, value) in enumerate(coordinates):
            address = self.exit + 0x110 + 16 * index
            self.put("Q", bridge_vtable + slot, address)
            self.stub(address, lambda *_, source=source: self.read_coordinate(source))
            self.host[source] = value
        self.indirect = False

    def resolve_reference(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.reference
        self.reads.append("resolve")
        self.set(UC_X86_REG_RAX, self.resolved_handle)

    def read_coordinate(self, source):
        assert self.reg(UC_X86_REG_RCX) == self.bridge
        assert self.reg(UC_X86_REG_RDX) == (self.resolved_handle if self.indirect else self.direct_handle)
        self.reads.append(source)
        self.set(UC_X86_REG_XMM0, int.from_bytes(struct.pack("<d", self.host[source]), "little"))

    def call(self, address, rcx):
        self.set(UC_X86_REG_RCX, rcx)
        self.set(UC_X86_REG_RSP, self.stack)
        self.put("Q", self.stack, self.exit)
        self.cpu.emu_start(address, self.exit, count=1000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def expect(self, fraction, position, reads=()):
        self.reads = []
        self.put("B", self.entity + 0x20, self.indirect)
        self.set(UC_X86_REG_RDX, self.entity)
        self.set(UC_X86_REG_XMM2, int.from_bytes(struct.pack("<f", fraction), "little"))
        self.call(0x65C70, self.output)
        assert self.reg(UC_X86_REG_RAX) == self.output
        assert self.reads == list(reads), (self.reads, reads)
        want = struct.pack("<3d", *position)
        for address in (self.output, self.derived):
            actual = self.cpu.mem_read(address, len(want))
            assert actual == want, (hex(address), actual.hex(), want.hex())

    def check(self):
        missing = POSITION_SENTINEL
        self.put("9d", self.current, *((missing,) * 9))
        self.expect(0.25, (3.0, -4.0, 28.0), ("previous_x", "current_x", "previous_y", "current_y",
                                                "previous_z", "current_z"))
        endpoints = self.get("6Q", self.current)
        self.expect(0.75, (3.0, -4.0, 28.0))
        self.call(0x31740, self.entity)
        assert self.get("3d", self.derived) == (missing,) * 3
        assert self.get("6Q", self.current) == endpoints
        self.expect(0.75, (5.0, 4.0, 20.0))

        self.indirect = True
        self.put("3d", self.current, missing, 8.0, missing)
        self.put("3d", self.previous, 2.0, missing, POSITION_NAN)
        self.put("3d", self.derived, POSITION_NAN, missing, missing)
        self.expect(0.5, (POSITION_NAN, 0.0, POSITION_NAN), ("resolve", "previous_y", "resolve", "current_z"))
        self.expect(0.0, (POSITION_NAN, 0.0, POSITION_NAN))

        self.indirect = False
        self.put("3d", self.current, POSITION_NAN, 8.0, 16.0)
        self.put("3d", self.previous, 2.0, -8.0, 32.0)
        self.put("3d", self.derived, missing, -missing, missing)
        self.expect(0.0, (POSITION_NAN, -missing, 32.0))

        self.host.update(previous_x=missing, current_x=missing)
        self.put("3d", self.current, missing, -0.0, 1.0)
        self.put("3d", self.previous, missing, -0.0, 2.0)
        self.put("3d", self.derived, missing, missing, missing)
        self.expect(-0.5, (missing, -0.0, 2.5), ("previous_x", "current_x"))
        self.host.update(previous_x=10.0, current_x=14.0)
        self.expect(0.25, (11.0, -0.0, 2.5), ("previous_x", "current_x"))

        # The separately rounded product loses the low term before addition cancels -1.
        self.put("3d", self.current, 2.0 ** -52, -0.0, 1.0)
        self.put("3d", self.previous, -1.0, -0.0, 2.0)
        self.put("3d", self.derived, missing, -0.0, 2.5)
        self.expect(1.0 + 2.0 ** -23, (float.fromhex("0x1.00000008p-23"), -0.0, 2.5))


class ReplaySample(TrajectorySample):
    cache = TrajectorySample.hud + 0x298
    rows = TrajectorySample.heap + 0x8000
    entities = TrajectorySample.list + 0x100
    target = TrajectorySample.objects + 0x800
    hit_position = TrajectorySample.block + 0x80
    hit_vtable = TrajectorySample.vtable + 0x300
    render_map = TrajectorySample.list + 0x200
    matrices = TrajectorySample.heap + 0x9000

    def __init__(self, image):
        super().__init__(image)
        self.put("6d", self.hud + 0xB0, *MISSING, *MISSING)
        self.put("Q", self.context + 0x40, self.entities)
        self.put("2Q", self.entities, self.entities + 0x30, self.entities + 0x40)
        self.put("2Q", self.entities + 0x30, self.target, 0)
        self.put("i", self.target + 0xE0, 42)
        self.put("Q", self.hit_position, self.hit_position + 0x30)
        self.put("Q", self.hit_position + 0x30, self.hit_vtable)
        self.put("Q", self.block + 0x28, self.hit_position)
        self.put("2Q", self.window + 8, self.render_map, self.render_map + 8)
        self.put("2Q", self.window + 0x20, 0, 1)
        self.put("Q", self.render_map, self.matrices)
        self.put("B", self.config + 0x5A0, 1)
        self.put("B", self.config + 0x5B0, 1)
        self.put("3f", self.config + 0x588, 0.25, 0.5, 0.75)
        for index, rva in enumerate((0x28, 0x30, 0x38)):
            address = self.exit + 0x200 + index * 16
            self.put("Q", self.hit_vtable + rva, address)
            self.stub(address, lambda *_, axis=index: self.double_result(self.response[axis]))
        self.stub(0xA010, lambda *_: self.float_result(self.yaw))
        self.stub(0x65C70, self.interpolate)
        self.stub(0x30E910, lambda *_: self.set(UC_X86_REG_RAX, self.window))
        for rva in (0x30DB30, 0x30D9F0, 0x30D970, 0xE1400, 0xA540, 0x802D0, 0xE15A0):
            self.stub(rva, lambda *_: None)
        self.stub(0x42CFB0, self.remainder)
        self.stub(0xDBA60, self.ring)
        self.stub(0xDCFB0, self.line)
        self.stub(0xA380, self.translate_marker)
        self.stub(0x1C810, self.pop_matrix)
        self.cpu.hook_add(UC_HOOK_CODE, self.launch, begin=0xC9CD0, end=0xC9CD0)

    def double_result(self, value):
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", value))[0])

    def remainder(self, *_):
        self.double_result(math.fmod(double_register(self, UC_X86_REG_XMM0),
                                     double_register(self, UC_X86_REG_XMM1)))

    def ring(self, *_):
        width, radius = (struct.unpack("<f", struct.pack("<I", self.reg(reg) & 0xffffffff))[0]
                         for reg in (UC_X86_REG_XMM1, UC_X86_REG_XMM2))
        rgba = self.get("4f", self.reg(UC_X86_REG_R9))
        self.rings.append((width, radius, rgba[3]))

    def interpolate(self, *_):
        destination = self.reg(UC_X86_REG_RCX)
        entity = self.reg(UC_X86_REG_RDX)
        if entity == self.player:
            position = ORIGIN
        else:
            assert entity == self.target and self.response is not None
            self.entity, = self.get("i", entity + 0xE0)
            self.fraction = struct.unpack("<f", struct.pack("<I", self.reg(UC_X86_REG_XMM2) & 0xFFFFFFFF))[0]
            position = self.response
        self.put("3d", destination, *position)
        self.set(UC_X86_REG_RAX, destination)

    def ray(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        end, = self.get("Q", stack + 0x28)
        start = self.reg(UC_X86_REG_R9)
        self.segments.append((*self.vectors[start], *self.vectors[end]))
        self.put("i", self.block + 0x44, int(self.response is not None))
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.block, 0)

    def launch(self, *_):
        view, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x38)
        self.view = self.get("3d", view)
        self.origin = self.get("3d", self.reg(UC_X86_REG_R9))

    def line(self, *_):
        first, end = self.get("2Q", self.reg(UC_X86_REG_RDX))
        self.line_points = self.get(f"{(end - first) // 4}f", first) if end > first else ()
        self.local_line = bool(self.reg(UC_X86_REG_R9) & 255)
        if self.local_line:
            self.points = self.line_points

    def translate_marker(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.window
        block = self.get("3d", self.cache + 0x88)
        entity = self.get("3d", self.cache + 0xD0)
        self.rendered = (True, False) if block != MISSING else (False, entity != MISSING)
        self.marker_center = tuple(double_register(self, register) for register in (
            UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3))

    def pop_matrix(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.window
        size, = self.get("Q", self.window + 0x28)
        assert size > 1
        self.put("Q", self.window + 0x28, size - 1)

    def replay(self, marker, pose, profile, rows, draws, *, entry=0xC9050, millis=0):
        self.yaw, pitch, eye_height = pose
        self.put("f", self.player + 0x130, pitch)
        self.put("f", self.player + 0x108, eye_height)
        self.put("3d", self.strings, *CAMERA)
        charge_ticks, offset, scale, speed, gravity, bow_strength, accelerated = profile
        self.put("i4x4d24xfB", self.cache + 8, charge_ticks, offset, scale, speed, gravity, bow_strength, accelerated)
        self.put("2Q", self.cache + 0x60, self.rows, self.rows + 32 * len(rows))
        for index, row in enumerate(rows):
            self.put("4d", self.rows + index * 32, *row)
        self.put("3i4x3d3f", self.cache + 0x78, *CELL, *(INTERSECTION if marker == 1 else MISSING), *NORMAL)
        self.put("i", self.cache + 0xB0, 42 if marker == 2 else -1)
        self.put("9d", self.cache + 0xD0, *(ENTITY_START if marker == 2 else MISSING), *BOUNDS)
        outputs = []
        for fraction, response in draws:
            self.next_alloc = self.heap
            self.vectors = {}
            self.segments = []
            self.entity = -1
            self.fraction = -1.0
            self.rendered = (False, False)
            self.marker_center = ()
            self.response = response
            self.points = ()
            self.origin = self.view = ()
            self.rings = []
            self.put("Q", self.context + 0x50, millis)
            self.put("f", self.context + 0x58, fraction)
            self.put("Q", self.stack, self.exit)
            self.set(UC_X86_REG_RSP, self.stack)
            self.set(UC_X86_REG_RCX, self.hud)
            self.set(UC_X86_REG_RDX, self.context)
            self.set(UC_X86_REG_R8, self.window)
            self.set(UC_X86_REG_R9, self.strings)
            self.cpu.emu_start(entry, self.exit, count=50000)
            assert self.reg(UC_X86_REG_RIP) == self.exit
            assert self.get("Q", self.window + 0x28) == (1,)
            assert len(self.segments) <= 1
            speed, = self.get("d", self.cache + 0x20)
            strength, = self.get("f", self.cache + 0x48)
            block = self.get("3d", self.cache + 0x88)
            entity = self.get("3d", self.cache + 0xD0)
            assert self.get("3i4x24x3f", self.cache + 0x78) == (*CELL, *NORMAL)
            assert self.get("i", self.cache + 0xB0) == (42 if marker == 2 else -1,)
            bounds = self.get("6d", self.cache + 0xE8) if marker == 2 else ()
            segment = self.segments[0] if self.segments else ()
            outputs.append((len(self.points) // 3, *self.points, speed, strength, *self.origin, *self.view,
                            len(self.segments), *segment, self.entity, self.fraction, *block, *entity,
                            *self.rendered, *self.marker_center, *bounds))
        return outputs

    def check_blend_commands(self, image, case):
        commands = []
        state = self.window + 0x130
        desired = (0x302, 0x303)

        def record(operation):
            value = self.reg(UC_X86_REG_RCX)
            if operation == "factors":
                commands.append((operation, value, self.reg(UC_X86_REG_RDX)))
            else:
                commands.append((operation, value))

        for begin, end in ((0xE1400, 0xE153C), (0xD82D0, 0xD82E9)):
            self.cpu.mem_write(begin, image[begin:end])
        for index, (slot, iat, operation) in enumerate((
            (0x48d620, 0x10c9090, "enable"), (0x48d600, 0x10c9070, "disable"),
            (0x48d5a0, 0x10c9010, "factors"),  # OPENGL32!glBlendFunc, two GLenum arguments.
        )):
            assert self.get("Q", slot) == self.get("Q", iat)
            callback = self.exit + 0x260 + index * 0x10
            self.put("Q", slot, callback)
            self.stub(callback, lambda *_, operation=operation: record(operation))
        self.cpu.ctl_flush_tb()
        marker, _, pose, profile, rows, draws = case
        enables = ((-1, 0), (-1, 1), (0, 1), (1, 0))
        pairs = ((-1, -1), desired, (1, desired[1]), (desired[0], 0))
        for (current, sampled), factors, local_rows in product(enables, pairs, ((), rows)):
            self.put("i", state + 0x18, sampled)
            self.put("i", state + 0x44, current)
            self.put("2i", state + 0x48, 1, 1)
            self.put("4i", state + 0x58, *factors, *desired)
            commands.clear()
            self.replay(marker, pose, profile, local_rows, draws[:1], entry=0xc8b40)
            expected = []
            if (sampled if current == -1 else current) != 1:
                expected.append(("enable", 0xbe2))
            if factors != desired:
                expected.append(("factors", *desired))
            if local_rows:
                expected.extend((("disable", 0xb44), ("disable", 0xb71), ("enable", 0xb71)))
            assert commands == expected, (current, sampled, factors, bool(local_rows), commands)
            assert bool(self.points) == bool(local_rows)
            assert self.get("i", state + 0x44) == (1,)
            assert self.get("2i", state + 0x58) == desired
        return len(enables) * len(pairs) * 2

    def check_ring_clock(self, case):
        marker, _, pose, profile, rows, draws = case
        for millis in (0, 359, 1000, 1845, 1777777777777):
            self.replay(marker, pose, profile, rows, draws[:1], millis=millis)
            expected = []
            for delay, width in ((2000, 0.021), (1800, 0.024), (1600, 0.03)):
                phase = single((millis + delay) % 2000 / 2000.0)
                radius = single(phase * 0.25)
                expected.append((single(width), radius, min(1.0, single(2.0 * single(1.0 - phase)))))
            assert self.rings == expected, (millis, self.rings, expected)

    def check_ring_matrices(self, image):
        uploads = []

        def upload_matrix(*_):
            location, count, transpose, data = (self.reg(register) for register in
                                                 (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
            assert (location, count, transpose) == (19, 1, 0)
            assert self.get("Q", self.reg(UC_X86_REG_RSP)) == (0x30db08,)
            uploads.append(self.get("16f", data))

        for address in (0xa380, 0xa540, 0x802d0, 0xdba60):
            self.cpu.mem_write(address, image[address:address + 1])
        for address, function in ((0x42cd30, math.cos), (0x42d8e0, math.sin)):
            self.stub(address, lambda *_, function=function:
                      self.double_result(function(double_register(self, UC_X86_REG_XMM0))))
        program, mesh = self.matrices + 0xc00, self.matrices + 0x800
        self.put("Q", self.window + 0xc8, program)
        self.put("i", program + 4, 19)
        self.put("Q", 0x4a4e80, mesh)
        self.put("I", mesh + 0x3c, 73)
        self.put("I", self.window + 0x90, 73)
        for index, (slot, callback) in enumerate(((0x4a4fb0, upload_matrix), (0x48d618, lambda *_: None))):
            address = self.exit + 0x600 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, callback)
        self.cpu.ctl_flush_tb()

        def run(view, center, normal, entity):
            self.put("16d", self.matrices, *view)
            self.put("3d", self.strings, *CAMERA)
            self.put("3d3f", self.hud + 0x320, *(MISSING if entity else center), *normal)
            self.put("9d", self.hud + 0x368, *(center if entity else MISSING), *BOUNDS)
            self.put("Q", self.stack, self.exit)
            self.put("Qd", self.stack + 0x28, self.strings, 1000.0)
            self.rings = []
            uploads.clear()
            for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.hud),
                                    (UC_X86_REG_RDX, self.window)):
                self.set(register, value)
            self.cpu.emu_start(0xca6c0, self.exit, count=50000)
            assert self.reg(UC_X86_REG_RIP) == self.exit
            assert self.get("Q", self.window + 0x28) == (1,)
            assert len(uploads) == 3 and len(set(uploads)) == 1
            return uploads[0]

        def rotate(view, axis, degrees):
            radians = math.radians(degrees)
            cosine, sine = math.cos(radians), math.sin(radians)
            rotation = ((1, 0, 0), (0, cosine, sine), (0, -sine, cosine)) if axis == "x" else (
                (cosine, 0, -sine), (0, 1, 0), (sine, 0, cosine))
            return tuple(sum(view[i * 4 + row] * entry for i, entry in enumerate(column))
                         for column in rotation for row in range(4)) + view[12:]

        orientations = (
            ((0, -1, 0), ("x", 180), False), ((0, 1, 0), (), False), ((0, 0, -1), ("x", 90), False),
            ((0, 0, 1), ("x", -90), False), ((-1, 0, 0), ("y", -90), False), ((1, 0, 0), ("y", 90), False),
            ((0, 0, 0), (), False), ((0, -1, 0), ("x", 180), True),
        )
        identity = tuple(float(i % 5 == 0) for i in range(16))
        angled = (0.875, -0.125, 0.3125, 0.0, 0.4375, 0.625, -0.4375, 0.0,
                  -0.6875, 0.3125, 0.5625, 0.0, 0.0234375, -0.359375, 0.7734375, 1.0)
        for view, (normal, correction, entity) in product((identity, angled), orientations):
            center = ENTITY_START if entity else INTERSECTION
            scale = single(math.sqrt(6.0)) * 0.5 if entity else 0.375
            matrix = rotate(view, "x", 90)
            if correction:
                matrix = rotate(matrix, *correction)
            offset = tuple(point - camera for point, camera in zip(center, CAMERA))
            translation = tuple(view[12 + row] + sum(view[i * 4 + row] * delta for i, delta in enumerate(offset))
                                for row in range(4))
            expected = tuple(single(value * scale) for value in matrix[:12]) + tuple(map(single, translation))
            assert run(view, center, normal, entity) == expected, (normal, view, entity)

        # +Z applies +90° then −90°. The original plane has a constant eye-space Z.
        view = (*identity[:14], -0.5, 1.0)
        z = float.fromhex("0x1.ccccccecccccdp-2")
        scale_z, translate_z = perspective_z_coefficients()
        for inset, visible in ((0, False), (-0.002, True)):
            center = (*CAMERA[:2], CAMERA[2] + z + inset)
            matrix = run(view, center, (0, 0, 1), False)
            assert matrix[2] == matrix[6] == 0.0
            eye = matrix[14]
            clip = (single(scale_z * eye + translate_z), single(single(scale_z * eye) + translate_z))
            assert all((value - eye >= 0) == visible for value in clip)

    def check_solid_marker_matrices(self, image, block_case, entity_case):
        uploads = []

        def upload_matrix(*_):
            location, count, transpose, data = (self.reg(register) for register in
                                                 (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
            assert (location, count, transpose) == (19, 1, 0)
            assert self.get("Q", self.reg(UC_X86_REG_RSP)) == (0x30db08,)
            uploads.append(self.get("16f", data))

        def draw_elements(*_):
            args = tuple(self.reg(register) for register in
                         (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
            assert args == (4, 36, 0x1403, 0)
            assert self.get("Q", self.reg(UC_X86_REG_RSP)) == (0xde28f,)
            assert len(uploads) == 1

        self.cpu.mem_write(0xa380, image[0xa380:0xa381])
        program, mesh = self.matrices + 0xc00, self.matrices + 0x800
        self.put("Q", self.window + 0x78, program)
        self.put("i", program + 4, 19)
        self.put("Q", 0x4a4e80, mesh)
        self.put("I", mesh + 0x24, 73)
        self.put("I", self.window + 0x90, 73)
        for index, (slot, callback) in enumerate((
            (0x4a4fb0, upload_matrix), (0x48d618, draw_elements), (0x48d5a0, lambda *_: None),
        )):
            address = self.exit + 0x600 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, callback)
        self.put("i", self.config + 0x574, 1)
        self.cpu.ctl_flush_tb()

        views = (
            tuple(float(index % 5 == 0) for index in range(16)),
            (0.875, -0.125, 0.3125, 0.0, 0.4375, 0.625, -0.4375, 0.0,
             -0.6875, 0.3125, 0.5625, 0.0, 0.0234375, -0.359375, 0.7734375, 1.0),
        )
        entity_position = entity_case[-1][0][1]
        entity_minimum = tuple(low + (position - initial)
                               for low, position, initial in zip(BOUNDS[:3], entity_position, ENTITY_START))
        cases = ((block_case, CELL, (1.0, 1.0, 1.0)), (entity_case, entity_minimum, (1.0, 2.0, 1.0)))
        for (case, minimum, size), view in product(cases, views):
            self.put("16d", self.matrices, *view)
            uploads.clear()
            marker, _, pose, profile, rows, draws = case
            self.replay(marker, pose, profile, rows, draws[:1], entry=0xc8b40)
            offset = tuple(low - camera for low, camera in zip(minimum, CAMERA))
            expected = tuple(single(view[column * 4 + row] * size[column])
                             for column in range(3) for row in range(4))
            expected += tuple(single(sum(view[axis * 4 + row] * offset[axis] for axis in range(3)) + view[12 + row])
                              for row in range(4))
            assert uploads == [expected], (marker, view, uploads, expected)

    def check_draw_state(self, image, line_case, block_case, entity_case):
        trace = []
        capability_requests, capability_changes, line_counts = [], [], []
        depth, cull = 0xb71, 0xb44
        driver_capabilities = {depth: 0, cull: 0}
        capability_slots = {depth: self.window + 0x178, cull: self.window + 0x17c}
        driver_mask = 0
        driver_function = 0x201
        mask_state = self.window + 0x1a0
        function_state = self.window + 0x198
        blend = 0xbe2
        blend_state = self.window + 0x174
        blend_factors_state = self.window + 0x188
        driver_blend = 0
        driver_factors = (0, 1)

        def append(operation, *values):
            caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
            trace.append((operation, caller, *values))

        def record_draw(operation):
            line = operation in ("line", "expanded line")
            solid = operation in ("solid", "solid leaf")
            assert driver_capabilities == {depth: int(not line), cull: int(solid)}, operation
            assert all(self.get("i", slot) == (driver_capabilities[capability],)
                       for capability, slot in capability_slots.items())
            assert self.get("B", mask_state) == (driver_mask,)
            assert self.get("I", function_state) == (driver_function,)
            assert self.get("i", blend_state) == (driver_blend,) == (1,)
            assert self.get("2i", blend_factors_state) == driver_factors == (0x302, 0x303)
            append(operation, driver_mask, driver_function)

        def write_mask(*_):
            nonlocal driver_mask
            driver_mask = self.reg(UC_X86_REG_RCX) & 0xff
            assert self.get("B", mask_state) == (driver_mask,)
            append("write", driver_mask)

        def write_function(*_):
            nonlocal driver_function
            driver_function = self.reg(UC_X86_REG_RCX)
            assert self.get("I", function_state) == (driver_function,)
            append("function", driver_function)

        def request_capability(*_):
            capability = self.reg(UC_X86_REG_RDX)
            if capability in driver_capabilities:
                capability_requests.append((capability, self.reg(UC_X86_REG_R8) & 0xff))

        def change_capability(enabled):
            nonlocal driver_blend
            capability = self.reg(UC_X86_REG_RCX)
            if capability == blend:
                assert self.get("i", blend_state) == (enabled,)
                assert driver_blend != enabled
                driver_blend = enabled
            if capability in driver_capabilities:
                assert self.get("i", capability_slots[capability]) == (enabled,)
                assert driver_capabilities[capability] != enabled
                driver_capabilities[capability] = enabled
                capability_changes.append((capability, enabled))

        def change_blend_factors(*_):
            nonlocal driver_factors
            factors = (self.reg(UC_X86_REG_RCX), self.reg(UC_X86_REG_RDX))
            assert self.get("2i", blend_factors_state) == factors != driver_factors
            driver_factors = factors

        def draw_arrays(*_):
            mode, first, count = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
            assert first == 0
            line_counts.append((self.local_line, count))
            if mode == 3:
                assert count == len(self.line_points) // 3
                record_draw("line")
            else:
                assert mode == 5 and count % 2 == 0
                record_draw("expanded line")

        def draw_elements(*_):
            caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
            operation, count = {0xdbb85: ("ring", 6), 0xde28f: ("solid", 36)}[caller]
            args = tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
            assert args == (4, count, 0x1403, 0), args
            record_draw(operation)

        # Retain the existing line and ring entry observers while running their native submissions.
        for entry in (0xdcfb0, 0xdba60, 0xe1400, 0xe15a0):
            self.cpu.mem_write(entry, image[entry:entry + 1])
        assert self.get("Q", 0x48d5f8) == self.get("Q", 0x10c9068)  # glDepthMask
        assert self.get("Q", 0x48d5f0) == self.get("Q", 0x10c9060)  # glDepthFunc
        for index, (slot, callback) in enumerate((
            (0x48d5f8, write_mask), (0x48d5f0, write_function), (0x48d610, draw_arrays),
            (0x48d618, draw_elements), (0x48d668, lambda *_: None), (0x48d5a0, change_blend_factors),
            (0x48d620, lambda *_: change_capability(1)), (0x48d600, lambda *_: change_capability(0)),
        )):
            entry = self.exit + 0x500 + index * 0x10
            self.put("Q", slot, entry)
            self.stub(entry, callback)
        self.put("Q", 0x4a4e78, self.context)
        self.cpu.hook_add(UC_HOOK_CODE, request_capability, begin=0xe1400, end=0xe1400)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: append("request", self.reg(UC_X86_REG_RDX) & 0xff),
                          begin=0xe15a0, end=0xe15a0)
        for entry, operation in ((0xdba60, "ring leaf"), (0xde070, "solid leaf")):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, operation=operation: record_draw(operation),
                              begin=entry, end=entry)
        mesh = self.matrices + 0x800
        self.put("Q", 0x4a4e80, mesh)
        for slot, vao in ((0x24, 73), (0x3c, 74), (0x60, 75)):
            self.put("I", mesh + slot, vao)
        self.put("I", self.config + 0x6c4, 1)  # Native GL_LINE_STRIP route.
        self.put("Q", 0x465210, self.window + 0x2f8)
        self.put("i", self.window + 0x2f8, *self.get("i", 0x49e208))
        for entry in (0x30da70, 0xd7e00, 0xd7d00, 0xd7d40):
            self.stub(entry, lambda *_: None)
        self.cpu.ctl_flush_tb()

        # Run the original depth function setter once to prove the GL import is observed.
        self.put("I", function_state, driver_function)
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.window + 0x130)
        self.set(UC_X86_REG_RDX, 0x207)
        self.cpu.emu_start(0xe1580, self.exit, count=16)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert trace == [("function", self.exit, 0x207)]

        for solid, case in ((False, line_case), (False, block_case), (False, entity_case),
                            (True, block_case), (True, entity_case)):
            marker, _, pose, profile, rows, draws = case
            for incoming, comparator in product((0, 1), (0x200, 0x201, 0x204, 0x207)):
                trace.clear()
                driver_mask, driver_function = incoming, comparator
                self.put("B", mask_state, incoming)
                self.put("I", function_state, comparator)
                self.put("i", self.config + 0x574, solid)
                self.replay(marker, pose, profile, rows, draws[:1], entry=0xc8b40)
                expected = [("line", 0xdd16c, incoming, comparator)]
                outgoing = incoming
                if solid:
                    expected.extend((("solid leaf", 0xc9c5e, incoming, comparator),
                                     ("solid", 0xde28f, incoming, comparator)))
                elif marker:
                    expected.append(("request", 0xcaa64, 0))
                    if incoming:
                        expected.append(("write", 0xcaa64, 0))
                    for caller in (0xcabb8, 0xcad0c, 0xcae6b):
                        expected.extend((("ring leaf", caller, 0, comparator), ("ring", 0xdbb85, 0, comparator)))
                    expected.extend((("request", 0xcae7d, 1), ("write", 0xcae7d, 1)))
                    outgoing = 1
                assert trace == expected, (marker, solid, incoming, comparator, trace)
                assert driver_capabilities == {depth: 1, cull: int(solid)}
                assert driver_mask == outgoing and self.get("B", mask_state) == (outgoing,)
                assert driver_function == comparator and self.get("I", function_state) == (comparator,)

        def viewport_uniform(*_):
            assert self.reg(UC_X86_REG_RCX) == 19
            dimensions = tuple(struct.unpack("<f", struct.pack("<I", self.reg(reg) & 0xffffffff))[0]
                               for reg in (UC_X86_REG_XMM1, UC_X86_REG_XMM2))
            append("viewport uniform", *dimensions)

        program = self.matrices + 0xc00
        self.put("Q", self.window + 0xe8, program)
        self.put("i", program + 18 * 4, 19)  # Native expanded-line program's viewport uniform slot.
        self.put("Q", 0x4a4f68, self.exit + 0x580)
        self.stub(self.exit + 0x580, viewport_uniform)
        self.stub(0x4226e0, lambda *_: None)
        self.put("2f", self.window + 0x250, 96.0, 64.0)
        driver_mask, driver_function = 0, 0x201
        self.put("B", mask_state, driver_mask)
        self.put("I", function_state, driver_function)
        marker, _, pose, profile, rows, draws = line_case
        # Keep the physical frame admitted while varying the cached draw rectangle.
        for native, dimensions in product((0, 1), ((0, 0), (0, 3), (3, 0), (4, 4), (96, 64))):
            trace.clear()
            self.put("i", self.config + 0x6c4, native)
            self.put("4i", self.window + 0xcc, 7, 9, *dimensions)
            self.replay(marker, pose, profile, rows, draws[:1], entry=0xc8b40)
            if native:
                expected = [("line", 0xdd16c, driver_mask, driver_function)]
            else:
                expected = [("viewport uniform", 0xdd288, *dimensions),
                            ("expanded line", 0xdd97f, driver_mask, driver_function)]
            assert trace == expected, (native, dimensions, trace)

        suppress_raster = ((cull, 0), (depth, 0))
        local_raster = (*suppress_raster, (depth, 1))
        row = rows[0]
        discarded = (0.0, 0.0, 0.0, 1.0)
        scenarios = (
            ("empty", (), (), True, (), ()),
            ("filtered flight", (), ((discarded,),), True, (), ()),
            ("one flying point", (), ((row,),), True, suppress_raster, ((False, 1),)),
            ("two flights", (), ((row,), (row,)), True, suppress_raster * 2, ((False, 1), (False, 1))),
            ("all local points filtered", (discarded,), (), True, local_raster, ((True, 0),)),
            ("solid without hit", (row,), (), True, (*local_raster, (cull, 1)), ((True, 1),)),
            ("ring without hit", (row,), (), False, (*local_raster, (cull, 0)), ((True, 1),)),
            ("flight then local solid", (row,), ((row,),), True,
             (*suppress_raster, *local_raster, (cull, 1)), ((False, 1), (True, 1))),
            ("flight then filtered local", (discarded,), ((row,),), True,
             (*suppress_raster, *local_raster), ((False, 1), (True, 0))),
        )
        records = self.rows + 0x200
        for (label, local_rows, flights, solid, requests, counts), native, incoming in product(
            scenarios, (0, 1), tuple(product((0, 1), repeat=2))
        ):
            self.put("2Q", self.hud + 0x278, records, records + 0x118 * len(flights))
            for index, points in enumerate(flights):
                record = records + 0x118 * index
                first = self.rows + 0x600 + index * 0x80
                self.put("i", record, 0)
                self.put("2Q", record + 0x60, first, first + 32 * len(points))
                for point_index, point in enumerate(points):
                    self.put("4d", first + 32 * point_index, *point)
            for capability, value in zip((depth, cull), incoming):
                self.put("i", capability_slots[capability], value)
                driver_capabilities[capability] = value
            self.put("i", self.config + 0x6c4, native)
            self.put("i", self.config + 0x574, solid)
            capability_requests.clear()
            capability_changes.clear()
            line_counts.clear()
            trace.clear()
            self.replay(0, pose, profile, local_rows, draws[:1], entry=0xc8b40)
            assert capability_requests == list(requests), (label, native, incoming, capability_requests)
            expected_counts = [(local, count if native else 2 * count) for local, count in counts]
            assert line_counts == expected_counts, (label, native, line_counts)
            assert all(operation in ("viewport uniform", "line", "expanded line") for operation, *_ in trace)

            expected_capabilities = dict(zip((depth, cull), incoming))
            expected_changes = []
            for capability, value in requests:
                if expected_capabilities[capability] != value:
                    expected_capabilities[capability] = value
                    expected_changes.append((capability, value))
            assert capability_changes == expected_changes, (label, native, incoming, capability_changes)
            assert driver_capabilities == expected_capabilities
            assert all(self.get("i", slot) == (expected_capabilities[capability],)
                       for capability, slot in capability_slots.items())
        return len(scenarios) * 8


def cases(modern):
    bow = 832 if modern else 261
    splash = -1
    fireball = 1139 if modern else 385
    row = (4.5, 7.125, 8.0, 0.9900000095367432)
    skip = (0.0, -0.0, 0.0, 123.0)
    wet = (1.0, 5.0, -9.0, 0.6000000238418579)
    reverse = (1.0, 0.0, 0.0, -1.0)
    angled = (112.5, 31.25, 1.625)
    flat = (0.0, 0.0, 1.5)
    yield 0, (bow, 0, 71990, 0), angled, (10, 0, 1, 1.2499999701976776, 0.05, 0.4166666567325592, 0), \
        (row, wet, reverse, row), ((0.125, None), (0.875, None), (0.0, None))
    yield 0, (bow, 0, 0, 1), flat, (-1, 0, 1, 3, 0.05, -1, 0), \
        (row,), ((0.25, None),)
    yield 1, (splash, 1, 0, 0), angled, (-1, -20, 0.4, 0.5, 0.05, -1, 0), \
        (row, skip, wet, skip), ((0.125, (0.5, 2.0, 3.0)), (0.875, None),
                                 (0.0, MISSING), (0.25, None))
    yield 1, (fireball, 0, 0, 0), flat, (-1, 0, 1, 1.5, 0, -1, 1), \
        (skip, row), ((0.5, (5.0, 6.0, 7.0)),)
    yield 2, (fireball, 0, 0, 0), angled, (-1, 0, 1, 1.5, 0, -1, 1), \
        (row, skip, reverse, wet, row), ((0.625, (2.25, 3.5, 4.625)), (0.875, (3.125, 4.0, 4.125)))


def check_trajectory_vertex_initialization(image):
    paths = ((0xda0b2, 0xda268, 0x64, 80000, 40, (3, 3, 3, 1)),
             (0xda268, 0xda352, 0x5c, 24000, 0, (3,)))
    for start, end, slot, capacity, stride, components in paths:
        sample = VertexInitReplay(image)
        actual = sample.run(start, end)
        expected = [("generate VAO", 100), ("bind VAO", 100), ("generate buffer", 101),
                    ("bind buffer", 0x8892, 101), ("upload", 0x8892, capacity, 0x88e8)]
        for index, count in enumerate(components):
            expected.extend((("enable attribute", index), ("attribute", index, count, 0x1406, 0, stride, index * 12)))
        assert actual == expected, (hex(start), actual)
        assert sample.get("2I", sample.objects + slot) == (101, 100)


def capture_marker_mesh(image, first, last, slot):
    sample = VertexInitReplay(image)
    uploads = {}
    address = sample.exit + 0x600
    sample.put("Q", 0x4a4e78, sample.context)
    sample.put("Q", sample.context + 0x10, address)

    def upload(*_):
        target, size, data, usage = (sample.reg(register) for register in
                                     (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        assert usage == 0x88e4  # GL_STATIC_DRAW.
        uploads[target] = bytes(sample.cpu.mem_read(data, size))

    sample.stub(address, upload)
    assert sample.run(first, last) == [
        ("generate VAO", 100), ("bind VAO", 100), ("generate buffer", 101), ("bind buffer", 0x8892, 101),
        ("enable attribute", 0), ("attribute", 0, 3, 0x1406, 0, 0, 0),
        ("generate buffer", 102), ("bind buffer", 0x8893, 102),
    ]
    assert sample.get("3I", sample.objects + slot) == (101, 102, 100)
    return (tuple(struct.iter_unpack("<3f", uploads[0x8892])),
            tuple(index for index, in struct.iter_unpack("<H", uploads[0x8893])))


def check_solid_marker_mesh(image, renderer):
    vertices, indices = capture_marker_mesh(image, 0xd88dc, 0xd8ae8, 0x1c)
    assert set(vertices) == set(product((0.0, 1.0), repeat=3))
    assert len(indices) == 36
    for i in range(0, len(indices), 3):
        a, b, c = (vertices[index] for index in indices[i:i + 3])
        u, v = (tuple(p[axis] - a[axis] for axis in range(3)) for p in (b, c))
        normal = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        assert sum(n * (0.5 - x) for n, x in zip(normal, a)) == 0.5

    # The adapter uses bits 0, 1 and 2 for the X, Y and Z of a unit vertex.
    corner_order = tuple(int(x + 2 * y + 4 * z) for n in indices for x, y, z in (vertices[n],))
    source_indices = re.search(r"box_indices\{([^}]+)\}", renderer)[1]
    assert tuple(map(int, re.findall(r"\d+", source_indices))) == corner_order


def check_ring_geometry(image, vertex_shader, fragment_shader, renderer):
    vertices, indices = capture_marker_mesh(image, 0xd8ccb, 0xd8e73, 0x34)
    assert len(vertices) == 4 and len(indices) == 6
    initializer = re.search(r"ring_vertices\{\{(.*?)\}\};", renderer, re.DOTALL)[1]
    positions = tuple(map(float, re.findall(r"(-?\d+\.\d+)f", initializer)))
    assert positions == tuple(axis for index in indices for axis in vertices[index])
    assert b"gl_Position=projection*modelView*vec4(vertex,1);" in vertex_shader
    assert b"pos=vertex.xy*.5+.5;" in vertex_shader
    assert b"(1.-smoothstep(s-.01,s,f))*smoothstep(r-.01,r,f)*fragColor.w" in fragment_shader
    assert "ring_uv = position.xy * 0.5 + 0.5;" in renderer
    assert "gl.Uniform1i(separate_projection, GL_FALSE);" in renderer
    assert "submit(GL_TRIANGLES, ring_vertices.data(), ring_vertices.size()" in renderer


def perspective_z_coefficients():
    near, far = 0.05, 1000.0
    return single(-(far + near) / (far - near)), single(-2.0 * far * near / (far - near))


def check_native_line_projection(vertex, renderer):
    assert b"vec4 v=modelView*vec4(vertex,1);" in vertex
    assert b"gl_Position=projection*v;" in vertex

    # The horizontal line is parallel to the near plane and inside the X and Y clip bounds.
    scale_z, translate_z = perspective_z_coefficients()
    model_z = 0.1953125
    position_z = single(-0.2453125)
    eye_z = single(position_z + model_z)
    w = -eye_z
    assert abs(single(single(0.8) * single(0.02))) < w  # X limits
    assert abs(single(single(0.8) * single(0.0002))) < w  # Y limits
    assert single(single(scale_z * eye_z) + translate_z) + w == -2**-27
    # Fusing the last multiply and add still yields the same clip decision.
    assert single(scale_z * eye_z + translate_z) + w == -2**-27
    combined_z = single(scale_z * model_z + translate_z)
    assert single(single(scale_z * position_z) + combined_z) + w == 2**-26
    assert single(scale_z * position_z + combined_z) + w == 2**-27

    assert "vec4 eye = model_view * vec4(position, 1.0);" in renderer
    assert "p = projection * eye;" in renderer
    assert "gl.Uniform1i(renderer.separate_projection, settings.use_gl_line);" in renderer
    assert "gl.UniformMatrix4fv(renderer.projection, 1, GL_FALSE, projection.data());" in renderer


def check_expanded_line_projection(vertex, renderer):
    combined = re.search(rb"mat4\s+(\w+)\s*=\s*projection\s*\*\s*modelView\s*;", vertex)
    assert combined is not None
    transformed = re.findall(rb"\b" + combined[1] + rb"\s*\*\s*vec4\((\w+),\s*1\)", vertex)
    assert transformed == [b"previous", b"position", b"next"]

    scale_z, translate_z = perspective_z_coefficients()
    model_z = -0.15646593917694174
    uploaded_z = single(model_z)
    position_z = float.fromhex("0x1.b415ap-4")
    inset_z = single(position_z - single(0.002))
    shader_offsets = (single(scale_z * uploaded_z + translate_z),
                      single(single(scale_z * uploaded_z) + translate_z))
    old_cpu_offset = single(scale_z * model_z + translate_z)

    def signed_near_distances(z, offset):
        w = single(-z - uploaded_z)
        return single(scale_z * z + offset) + w, single(single(scale_z * z) + offset) + w

    # Both endpoints are clipped with either GLSL rounding, so the expanded strip has no pixels.
    for offset in shader_offsets:
        assert max(signed_near_distances(position_z, offset)) < 0
        assert min(signed_near_distances(inset_z, offset)) > 0
    assert min(signed_near_distances(position_z, old_cpu_offset)) > 0

    assert "mat4 view_projection = projection * model_view;" in renderer
    for attribute in ("position", "previous", "next"):
        assert f"view_projection * vec4({attribute}, 1.0)" in renderer


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    renderer = (Path(__file__).resolve().parents[2] / "src/render/visual/trajectories_gl.cpp").read_text()
    for image in args.images:
        sample_image = Image(image)
        image_data = sample_image.data
        InterpolationSample(image_data).check()
        print(f"{image}: position interpolation and cache clear matched")
        frames = tuple(cases(image.parent.name == "1.21.4"))
        blend_cases = ReplaySample(image_data).check_blend_commands(image_data, frames[0])
        ReplaySample(image_data).check_ring_clock(frames[2])
        ReplaySample(image_data).check_ring_clock(frames[-1])
        ReplaySample(image_data).check_ring_matrices(image_data)
        raster_cases = ReplaySample(image_data).check_draw_state(image_data, frames[0], frames[2], frames[-1])
        ReplaySample(image_data).check_solid_marker_matrices(image_data, frames[2], frames[-1])
        check_trajectory_vertex_initialization(image_data)
        check_solid_marker_mesh(image_data, renderer)
        programs = capture(sample_image)
        check_native_line_projection(programs[0x327d4f][0], renderer)
        check_expanded_line_projection(programs[0x32b258][0], renderer)
        check_ring_geometry(image_data, *programs[0x32e398], renderer)
        print(f"{image}: {blend_cases} phase-14 blend traces, ten frame-clock rings, 40 depth state traces, "
              f"{raster_cases} cached cull and depth test traces, 10 viewport extent traces, "
              "2 cold line initializations, 2 marker mesh initializations, "
              "4 solid marker matrices, 16 ring matrices, and line and ring near-plane cases matched")
        sample = ReplaySample(image_data)
        native_input = []
        expected = []
        for marker, item, pose, profile, rows, draws in frames:
            identifier, *item_args = item
            native_input.extend((marker, identifier, int(image.parent.name == "1.21.4"), *item_args, *pose,
                                 *ORIGIN, *CAMERA, len(rows), len(draws)))
            native_input.extend(axis for row in rows for axis in row)
            for fraction, response in draws:
                native_input.extend((fraction, int(response is not None), *(response or MISSING)))
            expected.extend(sample.replay(marker, pose, profile, rows, draws))
        result = subprocess.run([str(args.native.resolve())], text=True, capture_output=True, check=True,
                                input=" ".join(map(str, native_input)) + "\n")
        actual = [tuple(map(float, row.split())) for row in result.stdout.splitlines()]
        for index, (observed, want) in enumerate(zip(actual, expected, strict=True)):
            assert observed == want, (index, observed, want)
        print(f"{image}: {len(expected)} redraws matched ({sum(row[0] for row in expected)} vertices)")


if __name__ == "__main__":
    main()
