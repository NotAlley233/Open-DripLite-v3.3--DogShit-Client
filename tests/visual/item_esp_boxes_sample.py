"""Replay the original stage-14 rotating cube and its compositing inputs."""

import argparse
import sys
from itertools import product
from pathlib import Path
import math
import struct
import subprocess
from typing import NamedTuple

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP,
    UC_X86_REG_RSP, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_XMM0,
    UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.block_esp_lifecycle_sample import LifecycleSample
from tests.visual.block_esp_scan_sample import RECORD
from tests.visual.hud_blur_sample import COLOR_FRAGMENT_CAPABILITIES, CapabilityProbe, StencilProbe
from tests.visual.hud_frame_differential import RasterizerDiscardProbe
from tests.visual.item_esp_shaders_sample import Image, capture
from tests.visual.notifications_differential import Sample


IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)


class Case(NamedTuple):
    mode: int
    style: int
    partial: float
    eye: float
    age: float
    phase: float
    low: tuple
    high: tuple
    current: tuple
    previous: tuple
    origin: tuple
    rgb: tuple
    model_view: tuple = IDENTITY

    def native(self, version):
        return (*self[:3], self.eye if version >= 25 else 0.0, *self[4:6], *self.low, *self.high,
                *self.current, *self.previous, *self.origin, *self.rgb, *self.model_view)


class BoxSample(Sample):
    render = Sample.base + 0x12000
    graphics = Sample.base + 0x14000
    player = Sample.base + 0x16000
    matrix_page = Sample.base + 0x18000
    record = Sample.base + 0x1A000
    version_slot = Sample.base + 0x90
    origin = Sample.base + 0xB0
    matrix_map = Sample.base + 0xC8

    def __init__(self, image, version):
        super().__init__(image)
        self.put("Q", 0x465210, self.version_slot)
        self.put("i", self.version_slot, version)
        self.put("Q", self.context + 0x18, self.context + 0x110)
        self.put("Q", self.context + 0x110, self.player)
        self.put("i", self.player + 0xD0, 27)
        self.put("i", self.hud + 0xC0, 27)
        self.put("2Q", self.hud + 0xA8, self.record, self.record + 0x90)
        self.put("Q", self.matrix_map, self.matrix_page)
        self.put("2Q", self.render + 8, self.matrix_map, self.matrix_map + 8)
        self.put("Q", 0x48D618, self.exit + 0x110)
        self.stub(self.exit + 0x110, self.draw)

        for address in (0xE1400, 0xE1560, 0xD1210, 0xD1560, 0xD31D0, 0xDFBB0, 0x30DB30):
            self.stub(address, lambda *_: None)
        for address in (0x30E990, 0x30E910, 0xD3440):
            self.stub(address, lambda *_: self.set(UC_X86_REG_RAX, self.graphics))
        self.stub(0xD34A0, self.cull)
        self.stub(0x30D9F0, self.tint)
        self.configure_matrix_upload()
        self.stub(0x30D970, self.scalar)
        self.stub(0x30D940, self.flag)
        self.stub(0xD2500, self.composite)
        self.stub(0x1C810, self.pop)
        self.stub(0x42DC30, lambda *_: self.float_result(math.sin(self.float_arg(UC_X86_REG_XMM0))))
        self.stub(0x42CD30, lambda *_: self.double_result(math.cos(self.double_arg(UC_X86_REG_XMM0))))
        self.stub(0x42D8E0, lambda *_: self.double_result(math.sin(self.double_arg(UC_X86_REG_XMM0))))

    def configure_matrix_upload(self):
        self.stub(0x30DA70, self.matrix)

    def float_arg(self, register):
        return struct.unpack("<f", self.reg(register).to_bytes(16, "little")[:4])[0]

    def double_arg(self, register):
        return struct.unpack("<d", self.reg(register).to_bytes(16, "little")[:8])[0]

    def float_result(self, value):
        self.set(UC_X86_REG_XMM0, int.from_bytes(struct.pack("<f", value), "little"))

    def double_result(self, value):
        self.set(UC_X86_REG_XMM0, int.from_bytes(struct.pack("<d", value), "little"))

    def cull(self, *_):
        high = tuple(self.double_arg(reg) for reg in (UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        low = self.get("3d", self.reg(UC_X86_REG_RSP) + 0x28)
        self.culls.append((*high, *low))
        self.set(UC_X86_REG_RAX, int(len(self.culls) >= self.visible_on))

    def tint(self, *_):
        assert self.get("I", self.reg(UC_X86_REG_RDX)) == (2,)
        r, g = (self.float_arg(reg) for reg in (UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        b, a = self.get("f4xf", self.reg(UC_X86_REG_RSP) + 0x28)
        self.colors.append((r, g, b, a))

    def matrix(self, *_):
        if self.get("I", self.reg(UC_X86_REG_RDX)) == (1,):
            self.matrices.append(self.get("16d", self.reg(UC_X86_REG_R8)))

    def draw(self, *_):
        args = tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        assert args == (4, 36, 0x1403, 0), args
        self.draws += 1

    def scalar(self, *_):
        (slot,) = self.get("i", self.reg(UC_X86_REG_RDX))
        self.uniforms[slot] = self.float_arg(UC_X86_REG_XMM2)

    def flag(self, *_):
        (slot,) = self.get("i", self.reg(UC_X86_REG_RDX))
        self.uniforms[slot] = self.reg(UC_X86_REG_R8) & 1

    def composite(self, *_):
        self.passes.append(tuple(self.uniforms[slot] for slot in (4, 21, 25, 26)))

    def pop(self, *_):
        address = self.reg(UC_X86_REG_RCX) + 0x28
        (size,) = self.get("Q", address)
        self.put("Q", address, size - 1)

    def run(self, case, visible_on=2):
        self.culls, self.colors, self.matrices, self.passes = [], [], [], []
        self.draws, self.visible_on, self.uniforms = 0, visible_on, {}
        self.put("2Q", self.render + 0x20, 0, 1)
        self.put("16d", self.matrix_page, *case.model_view)
        self.put("f", self.context + 0x58, case.partial)
        self.put("f", self.render + 0x128, case.eye)
        self.put("i", self.config + 0x6C4, case.mode)
        self.put("i", self.config + 0x468, case.style)
        self.put("3d", self.origin, *case.origin)
        self.put("12d2f", self.record, *case.low, *case.high, *case.current, *case.previous, case.age, case.phase)
        self.put("3f", self.record + 0x78, *case.rgb)
        self.put("Q", self.stack, self.exit)
        for reg, value in ((UC_X86_REG_RCX, self.hud), (UC_X86_REG_RDX, self.context),
                           (UC_X86_REG_R8, self.render), (UC_X86_REG_R9, self.origin),
                           (UC_X86_REG_RSP, self.stack)):
            self.set(reg, value)
        self.cpu.emu_start(0x9B590, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert self.draws == len(self.matrices) == len(self.colors)
        return (len(self.passes), *(v for p in self.passes for v in p), *self.colors[0], *self.matrices[0],
                *(v for cull in self.culls for v in cull)) if self.draws else ()

    def restore_raster_bridges(self, image):
        for begin, end in ((0xE1400, 0xE153C), (0xE1560, 0xE157F), (0xD82D0, 0xD82E9)):
            self.cpu.mem_write(begin, image[begin:end])

    def verify_raster(self, image, case):
        commands = []

        def record(operation):
            args = (self.reg(UC_X86_REG_RCX),)
            if operation == "factors":
                args += (self.reg(UC_X86_REG_RDX),)
            commands.append((operation, *args))

        self.restore_raster_bridges(image)
        imports = ((0x48D620, "enable"), (0x48D600, "disable"), (0x48D5A0, "factors"), (0x48D5D8, "cull"))
        for index, (slot, operation) in enumerate(imports):
            callback = self.exit + 0x210 + index * 0x10
            self.put("Q", slot, callback)
            self.stub(callback, lambda *_, op=operation: record(op))
        self.cpu.ctl_flush_tb()
        composite = 0xd2500
        draw = self.exit + 0x110
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: commands.append(("draw",)), begin=draw, end=draw)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: commands.append(("composite",)), begin=composite, end=composite)

        for effect, style, passes in ((1, 0, 0), (1, 1, 1), (0, 0, 2), (0, 1, 2)):
            commands.clear()
            state = self.render + 0x130
            self.put("3i", state + 0x44, int(bool(passes)), 1, 0)
            self.put("2i", state + 0x58, 1, 0)
            self.run(case._replace(mode=effect, style=style, rgb=(1, 0, 0)))
            assert self.draws == 1 and len(self.passes) == passes
            assert self.colors[0][:3] == (0.5 if passes else 1, 0, 0)
            assert math.isclose(self.colors[0][3], 1 if passes else 0.45, abs_tol=1e-7)
            expected = [("enable", 0xB44), ("disable", 0xB71)]
            if passes:
                expected += [("disable", 0xBE2), ("factors", 1, 0x303), ("draw",),
                             ("enable", 0xB71), ("enable", 0xBE2)] + [("composite",)] * passes
            else:
                expected += [("enable", 0xBE2), ("factors", 0x302, 0x303), ("draw",)]
            assert commands == expected, (effect, style, commands)


class MatrixUploadBoxSample(BoxSample):
    def configure_matrix_upload(self):
        program = self.graphics + 0x200
        matrix_upload = self.exit + 0x120
        self.put("Q", self.graphics + 0x78, program)
        self.put("i", program + 4, 19)
        self.put("Q", 0x4A4FB0, matrix_upload)
        self.stub(matrix_upload, self.upload)

    def upload(self, *_):
        args = tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        assert args == (19, 1, 0), args
        assert self.get("Q", self.reg(UC_X86_REG_RSP)) == (0x30DB08,)
        self.matrices.append(self.get("16f", self.reg(UC_X86_REG_R9)))


def verify_cube_initialization(image):
    sample = Sample(image)
    functions, resource = (sample.heap + offset for offset in (0x100, 0x200))
    sample.put("Q", 0x4a4e70, functions)
    sample.put("Q", 0x4a4e80, resource)
    names = iter((37, 51, 52, 38, 53, 54))
    indices = image[0x46f420:0x46f460] + image[0xd897a:0xd8982]
    uploads = iter((image[0x46f360:0x46f3c0], indices, image[0x46f3c0:0x46f420], indices))
    calls = []

    def generate(operation):
        assert sample.reg(UC_X86_REG_RCX) == 1
        name = next(names)
        sample.put("I", sample.reg(UC_X86_REG_RDX), name)
        calls.append((operation, name))

    def upload():
        target, size, data, usage = (sample.reg(reg) for reg in
                                    (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        assert bytes(sample.cpu.mem_read(data, size)) == next(uploads)
        calls.append(("upload", target, size, usage))

    def attribute():
        args = (sample.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        stack = sample.reg(UC_X86_REG_RSP)
        calls.append(("attribute", *args, *sample.get("I4xQ", stack + 0x28)))

    callbacks = (
        (0x28, lambda: generate("generate VAO")),
        (0x38, lambda: calls.append(("bind VAO", sample.reg(UC_X86_REG_RCX)))),
        (0, lambda: generate("generate buffer")),
        (0x20, lambda: calls.append(("bind buffer", sample.reg(UC_X86_REG_RCX), sample.reg(UC_X86_REG_RDX)))),
        (0x10, upload),
        (0x40, lambda: calls.append(("enable attribute", sample.reg(UC_X86_REG_RCX)))),
        (0x50, attribute),
    )
    for index, (slot, callback) in enumerate(callbacks):
        address = sample.exit + 0x210 + index * 0x10
        sample.put("Q", functions + slot, address)
        sample.stub(address, lambda *_, fn=callback: fn())

    sample.set(UC_X86_REG_RSP, sample.stack - 8)
    sample.cpu.emu_start(0xd88dc, 0xd8ccb, count=500)
    assert sample.reg(UC_X86_REG_RIP) == 0xd8ccb
    expected = []
    for vao, vertices, elements in ((37, 51, 52), (38, 53, 54)):
        expected += [("generate VAO", vao), ("bind VAO", vao), ("generate buffer", vertices),
                     ("bind buffer", 0x8892, vertices), ("upload", 0x8892, 96, 0x88e4), ("enable attribute", 0),
                     ("attribute", 0, 3, 0x1406, 0, 0, 0), ("generate buffer", elements),
                     ("bind buffer", 0x8893, elements), ("upload", 0x8893, 72, 0x88e4)]
    assert calls == expected, calls
    assert sample.get("6I", resource + 0x1c) == (51, 52, 37, 53, 54, 38)


def cases():
    for mode, style, partial, origin, phase in product(
            (0, 1, 2), (0, 1, 2), (0.0, 0.3125, 1.0), ((5, 4, 3), (-120, 20, 7)), (-0.35, 1.75)):
        yield Case(mode, style, partial, 1.62, 18, phase, (2.1, 3, 4.125), (2.7, 3.31, 4.5),
                   (2.4, 3.05, 4.25), (2.3, 2.99, 4.2), origin, (0.33, 0.15, 0.79))


def single(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def matrix_cases():
    base = next(cases())._replace(mode=1, style=0)
    first = base._replace(
        model_view=(0.75, 0.25, -0.125, 0.125, -0.125, 0.875, 0.25, 0.125,
                    0.25, -0.5, 0.625, 0.0, -1.25, 0.125, -2.5, 1.0))
    yield first
    yield base._replace(age=0.0, phase=0.0,
                        model_view=(1, 0, -0.0, 0, 0, 1, -0.0, 0, 0, 0, -1, 0, 0, 0, 0, 1))

    # Separate double products straddle a float rounding midpoint.
    width = float.fromhex("0x1.e79e8f66bf96ap-3")
    view_x = single(0.7)
    yield first._replace(age=0.0, phase=0.0, low=(0.0, 3.0, 4.125), high=(width, 3.31, 4.5),
                         model_view=(view_x, *first.model_view[1:]))

    # A front-parallel box has its farthest face just outside the near plane.
    depth = single(0.490625) / 1.5
    yield base._replace(age=0.0, phase=0.0, low=(-0.02, -0.02, -depth / 2), high=(0.02, 0.02, depth / 2),
                        current=(0, 0, 0), previous=(0, 0, 0), origin=(0, single(0.1) + 0.125, 0),
                        model_view=(*IDENTITY[:14], 0.1953125, 1.0))


class CompositeBoxSample(BoxSample):
    def __init__(self, image, version):
        super().__init__(image, version)
        bindings = self.base + 0x2d200
        self.put("2Q", self.render + 0xa0, bindings, bindings + 8)
        self.put("Q", bindings, bindings + 0x100)
        for slot, offset, framebuffer in ((0x110, 0x2d000, 70), (0x60, 0x2d080, 71), (0x70, 0x2d180, 72)):
            target = self.base + offset
            self.put("Q", self.graphics + slot, target)
            self.put("2i", target + 0x20, 96, 64)
            self.put("I", target + 0x2c, framebuffer)
            self.put("B", target + 0x40, 1)
        for begin, end in ((0xd1560, 0xd1610), (0xd31d0, 0xd3319)):
            self.cpu.mem_write(begin, image[begin:end])
        self.stub(0xd8080, lambda *_: None)
        for index, (slot, callback) in enumerate(((0x48d5a8, self.clear), (0x48d5b8, self.clear_depth))):
            address = self.exit + 0x10c0 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, callback)

    def clear(self, *_):
        assert self.get("Q", self.reg(UC_X86_REG_RSP)) == (0x9b750,)
        assert self.get("I", self.render + 0x118) == (70,)
        enabled, = self.get("I", self.render + 0x178)
        write, = self.get("B", self.render + 0x1a0)
        self.source_clear.append(("clear", self.reg(UC_X86_REG_RCX), enabled, write))

    def clear_depth(self, *_):
        assert self.get("Q", self.reg(UC_X86_REG_RSP)) == (0xd32e9,)
        self.source_clear.append(("value", self.reg(UC_X86_REG_XMM0) & 0xffffffffffffffff))

    def matrix(self, *_):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        if caller not in (0xd27dd, 0xd2817):
            super().matrix()

    def run(self, case, visible_on=2):
        self.source_clear = []
        return super().run(case, visible_on)


class CompositeDepthProbe:
    def __init__(self, sample, image, draw_geometry=None):
        self.sample = sample
        self.draw_geometry = draw_geometry
        context = sample.render
        sample.cpu.mem_write(0xd2500, image[0xd2500:0xd253b])
        for index, queue in enumerate((0, 0x30)):
            table = sample.base + 0x2a000 + index * 8
            page = sample.base + 0x2b000 + index * 0x1000
            sample.put("Q", table, page)
            sample.put("2Q", context + queue + 8, table, table + 8)
            sample.put("2Q", context + queue + 0x20, 0, 1)
        sample.put("2f", context + 0x250, 96, 64)
        sample.put("4i", context + 0xcc, 0, 0, 96, 64)
        quad = sample.base + 0x2d100
        sample.put("Q", 0x4a4e80, quad)
        sample.put("I", quad + 0x10, 73)
        for address in (0xa1b0, 0x802d0, 0xd8220, 0xd7e00, 0xd7eb0, 0xd7ed0):
            sample.stub(address, lambda *_: None)
        for index, (slot, callback) in enumerate(((0x48d5f8, self.write_mask), (0x48d618, self.draw))):
            address = sample.exit + 0xc10 + index * 0x10
            sample.put("Q", slot, address)
            sample.stub(address, callback)
        if draw_geometry is not None:
            sample.restore_raster_bridges(image)
            for index, slot in enumerate((0x48d5a0, 0x48d620, 0x48d600)):
                address = sample.exit + 0xc30 + index * 0x10
                sample.put("Q", slot, address)
                sample.stub(address, lambda *_: None)
        self.discard = RasterizerDiscardProbe(sample)
        self.discard.watch_draw(0x48d618)
        if draw_geometry is None:
            functions, = sample.get("Q", 0x4a4e70)
            self.discard.watch_draw(functions + 0x70)
        for slot, enabled in ((0x48d620, 1), (0x48d600, 0)):
            address, = sample.get("Q", slot)
            sample.cpu.hook_add(UC_HOOK_CODE, self.set_depth_test, user_data=enabled, begin=address, end=address)
        sample.cpu.hook_add(UC_HOOK_CODE, self.enter_composite, begin=0xd2500, end=0xd2500)
        sample.cpu.ctl_flush_tb()

    def begin(self, incoming, *, depth_test=None):
        self.mask, self.trace = incoming, []
        self.test_trace, self.composite_states, self.geometry_states = [], [], []
        self.discard.reset()
        self.sample.put("B", self.sample.render + 0x1a0, incoming)
        if depth_test is not None:
            self.sample.put("I", self.sample.render + 0x178, depth_test)

    def depth_state(self):
        enabled, = self.sample.get("I", self.sample.render + 0x178)
        return enabled, self.mask

    def set_depth_test(self, cpu, _address, _size, enabled):
        if cpu.reg_read(UC_X86_REG_RCX) == 0xb71:
            caller, = self.sample.get("Q", self.sample.reg(UC_X86_REG_RSP))
            self.test_trace.append((caller - 5, enabled))

    def enter_composite(self, *_):
        caller, = self.sample.get("Q", self.sample.reg(UC_X86_REG_RSP))
        self.trace.append(("composite", caller - 5, self.mask))
        self.composite_states.append(self.depth_state())

    def write_mask(self, *_):
        self.mask = self.sample.reg(UC_X86_REG_RCX) & 0xff
        assert self.sample.get("B", self.sample.render + 0x1a0) == (self.mask,)
        self.trace.append(("write", self.mask))

    def draw(self, *_):
        sample = self.sample
        caller, = sample.get("Q", sample.reg(UC_X86_REG_RSP))
        if caller == 0xd28c6:
            args = tuple(sample.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
            assert args == (5, 4, 0x1403, 0), args
            assert self.depth_state() == (0, 0)
            self.trace.append(("quad", self.mask))
        else:
            assert self.draw_geometry is not None
            self.geometry_states.append(self.depth_state())
            self.draw_geometry()

    def verify(self, incoming, callers, geometry=0):
        mask, expected = incoming, []
        for caller in callers:
            expected.append(("composite", caller, mask))
            if mask:
                expected.append(("write", 0))
            expected.extend((("quad", 0), ("write", 1)))
            mask = 1
        assert self.trace == expected, (incoming, callers, self.trace)
        assert self.mask == mask and self.sample.get("B", self.sample.render + 0x1a0) == (mask,)
        self.discard.verify(len(callers) + geometry)

    def verify_depth_test(self, incoming_write, callers, changes, outgoing):
        entries = [(1, incoming_write)] + [(0, 1)] * (len(callers) - 1) if callers else []
        assert self.composite_states == entries, (callers, self.composite_states)
        assert self.test_trace == changes and self.depth_state() == outgoing, (self.test_trace, self.depth_state())


def verify_composite_depth_handoff(image, version):
    blocks = LifecycleSample(image)
    block_probe = CompositeDepthProbe(blocks, image)
    source, = blocks.get("Q", blocks.targets + 0x110)
    blocks.put("2i", source + 0x20, 96, 64)

    drops = CompositeBoxSample(image, version)
    drop_probe = CompositeDepthProbe(drops, image, drops.draw)
    box = next(cases())

    for enabled, write in product((0, 1), repeat=2):
        for mode, callers in ((1, (0x6a1a7,)), (0, (0x6a295, 0x6a39d))):
            blocks.put("2Q", blocks.module + 0x1a20, blocks.published, blocks.published)
            block_probe.begin(write, depth_test=enabled)
            blocks.draw(mode, depth_write=write, depth_test=enabled)
            assert not blocks.draw_depth
            block_probe.verify(write, ())
            block_probe.verify_depth_test(write, (), [], (enabled, write))

            blocks.put("2Q", blocks.module + 0x1a20, blocks.published, blocks.published + RECORD.size)
            for ordinary, separate in ((0, 0), (3, 0), (0, 5), (3, 5)):
                blocks.put("2Q", blocks.module + 0xe8, ordinary, separate)
                block_probe.begin(write, depth_test=enabled)
                blocks.draw(mode, depth_write=write, depth_test=enabled)
                counts = [count for count in (ordinary, separate) if count]
                framebuffer = blocks.source_framebuffer
                assert blocks.draw_depth == [("clear", framebuffer, 0x4100, (enabled, write)), *(
                    ("instances", framebuffer, count, (1, write)) for count in counts
                )], blocks.draw_depth
                changes = ([] if enabled else [(0x69ead, 1)]) + [(0xd2829, 0)]
                block_probe.verify(write, callers, geometry=len(counts))
                block_probe.verify_depth_test(write, callers, changes, (0, 1))

        for mode, style, callers in ((1, 0, ()), (1, 1, (0x9bd7e,)),
                                     (0, 0, (0x9be6a, 0x9bf6d)), (0, 1, (0x9be6a, 0x9bf6d))):
            case = box._replace(mode=mode, style=style)
            drops.put("Q", drops.hud + 0xb0, drops.record)
            drop_probe.begin(write, depth_test=enabled)
            drops.run(case)
            assert not drops.source_clear and not drops.draws
            drop_probe.verify(write, ())
            drop_probe.verify_depth_test(write, (), [], (enabled, write))

            drops.put("Q", drops.hud + 0xb0, drops.record + 0x90)
            for visible_on in (2, 3):
                drop_probe.begin(write, depth_test=enabled)
                drops.run(case, visible_on=visible_on)
                assert drops.draws == (visible_on == 2)
                assert drop_probe.geometry_states == [(0, write)] * drops.draws
                changes = [(0x9b6c1, 0)] if enabled else []
                clears = []
                if callers:
                    changes += [(0x9bc89, 1), (0xd2829, 0)]
                    clears = [("value", 0x3ff0000000000000), ("clear", 0x4100, 0, write)]
                assert drops.source_clear == clears, (case, drops.source_clear)
                drop_probe.verify(write, callers, geometry=drops.draws)
                drop_probe.verify_depth_test(write, callers, changes, (0, 1 if callers else write))


def verify_fragment_capability_handoff(image, version):
    blocks = LifecycleSample(image)
    block_depth = CompositeDepthProbe(blocks, image)
    source, = blocks.get("Q", blocks.targets + 0x110)
    blocks.put("2i", source + 0x20, 96, 64)
    blocks.put("2Q", blocks.module + 0x1a20, blocks.published, blocks.published + RECORD.size)
    blocks.put("2Q", blocks.module + 0xe8, 3, 0)
    functions, = blocks.get("Q", 0x4a4e70)
    block_stencil = StencilProbe(blocks)
    block_stencil.watch_draw(functions + 0x70)
    block_stencil.watch_draw(0x48d618)

    # Verify both enable and disable reach the GL driver through the actual capability helper.
    block_stencil.begin(blocks.render, False)
    for enabled in (True, False):
        blocks.invoke(0xe1400, blocks.render + 0x130, 0xb90, enabled)
        assert block_stencil.enabled == enabled
    assert block_stencil.changes == [("enable", True), ("enable", False)]

    block_capabilities = CapabilityProbe(blocks, COLOR_FRAGMENT_CAPABILITIES)
    block_capabilities.watch_draw(functions + 0x70)
    block_capabilities.watch_draw(0x48d618)
    block_capabilities.begin((False, False, False))
    for wrapper, enabled in ((0xd82d0, True), (0xd82e0, False)):
        for capability in COLOR_FRAGMENT_CAPABILITIES:
            blocks.invoke(wrapper, 0, capability)
        assert block_capabilities.states == (enabled,) * len(COLOR_FRAGMENT_CAPABILITIES)
    assert block_capabilities.changes == [
        (capability, enabled) for enabled in (True, False) for capability in COLOR_FRAGMENT_CAPABILITIES
    ]

    drops = CompositeBoxSample(image, version)
    drop_depth = CompositeDepthProbe(drops, image, drops.draw)
    drop_stencil = StencilProbe(drops)
    drop_stencil.watch_draw(0x48d618)
    drop_capabilities = CapabilityProbe(drops, COLOR_FRAGMENT_CAPABILITIES)
    drop_capabilities.watch_draw(0x48d618)
    box = next(cases())

    for sample in (blocks, drops):
        sample.cpu.mem_write(0xd1560, image[0xd1560:0xd1640])
        sample.cpu.ctl_flush_tb()

    for capabilities in product((False, True), repeat=len(COLOR_FRAGMENT_CAPABILITIES)):
        enabled = capabilities[0]
        for effect, callers in ((1, (0x6a1a7,)), (0, (0x6a295, 0x6a39d))):
            block_stencil.begin(blocks.render, enabled)
            block_capabilities.begin(capabilities)
            block_depth.begin(1, depth_test=1)
            blocks.draw(effect, depth_write=1, depth_test=1)
            block_depth.verify(1, callers, geometry=1)
            block_stencil.verify(enabled, (4,) + (5,) * len(callers))
            block_capabilities.verify(1 + len(callers))

        for effect, style, callers in ((1, 0, ()), (1, 1, (0x9bd7e,)), (0, 1, (0x9be6a, 0x9bf6d))):
            drop_stencil.begin(drops.render, enabled)
            drop_capabilities.begin(capabilities)
            drop_depth.begin(1, depth_test=1)
            drops.run(box._replace(mode=effect, style=style))
            drop_depth.verify(1, callers, geometry=1)
            drop_stencil.verify(enabled, (4,) + (5,) * len(callers))
            drop_capabilities.verify(1 + len(callers))


def check_cube_projection(image, matrix):
    vertex, _ = capture(Image(image))[0x327D4F]
    assert b"vec4 v=modelView*vec4(vertex,1);" in vertex and b"gl_Position=projection*v;" in vertex
    renderer = (Path(__file__).resolve().parents[2] / "src/render/world_box_gl.cpp").read_text(encoding="utf-8")
    assert "vec4 eye = model_view * vec4(position + vec3(cube_offset), 1.0);" in renderer
    assert "gl_Position = projection * eye;" in renderer.split("constexpr char cube_fragment", 1)[0]

    near, far = 0.05, 1000.0
    scale = single(-(far + near) / (far - near))
    offset = single(-2.0 * far * near / (far - near))
    face_z = single(-0.5 * matrix[10])
    eye_z = single(face_z + matrix[14])
    w = -eye_z
    assert matrix[2] == matrix[6] == 0 and matrix[10] > 0
    assert abs(single(0.5 * matrix[0])) < w and abs(single(0.5 * matrix[5])) < w
    assert single(scale * eye_z + offset) + w == -2**-27
    assert single(single(scale * eye_z) + offset) + w == -2**-27

    # The farthest face passes the old test even when either multiply-add is fused.
    for combined in (single(scale * matrix[14] + offset), single(single(scale * matrix[14]) + offset)):
        assert single(scale * face_z + combined) + w == 2**-27
        assert single(single(scale * face_z) + combined) + w == 2**-26


def check(image, version, executable):
    data = image.read_bytes()
    sample = MatrixUploadBoxSample(data, version)
    frames = (*cases(), *matrix_cases())
    inputs = "".join(" ".join(map(str, frame.native(version))) + "\n" for frame in frames)
    process = subprocess.run([str(executable.resolve())], input=inputs, text=True, capture_output=True, check=True)
    rows = process.stdout.splitlines()
    assert len(rows) == len(frames)
    for row, frame in zip(rows, frames, strict=True):
        native = tuple(map(float, row.split()))
        original = sample.run(frame)
        assert len(native) == len(original), (frame, native, original)
        actual_matrix, expected_matrix = native[-28:-12], original[-28:-12]
        assert struct.pack("<16f", *actual_matrix) == struct.pack("<16f", *expected_matrix), (
            frame, actual_matrix, expected_matrix)
        for index, (actual, expected) in enumerate(zip(native, original, strict=True)):
            assert math.isclose(actual, expected, rel_tol=2e-13, abs_tol=2e-13), (frame, index, actual, expected)
    midpoint = frames[-2]
    sample.run(midpoint)
    assert sample.matrices[0][0].hex() == "0x1.00000a0000000p-2"
    assert single(midpoint.model_view[0] * (midpoint.high[0] * 1.5)).hex() == "0x1.00000c0000000p-2"
    sample.run(frames[-1])
    check_cube_projection(image, sample.matrices[0])
    assert sample.run(frames[0], visible_on=1)
    assert len(sample.culls) == 1
    assert not sample.run(frames[0], visible_on=3)
    assert len(sample.culls) == 2
    sample.verify_raster(data, frames[0])
    verify_cube_initialization(data)
    verify_composite_depth_handoff(data, version)
    verify_fragment_capability_handoff(data, version)
    print(f"{image}: {len(frames)} float matrix uploads, a near-plane witness, frustum inputs, compositing plans, "
          "four raster traces "
          "and two cube initialization sequences match; 88 Block and Item ESP depth and rasterizer-discard cases match, "
          "40 fragment capability cases match")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("legacy", type=Path)
    parser.add_argument("modern", type=Path)
    parser.add_argument("trace", type=Path)
    args = parser.parse_args()
    check(args.legacy, 15, args.trace)
    check(args.modern, 54, args.trace)


if __name__ == "__main__":
    main()
