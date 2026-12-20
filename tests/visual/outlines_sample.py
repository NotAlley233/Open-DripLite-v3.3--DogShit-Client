"""Compare player-model CPU matrices and GPU input colors against both original images."""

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
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R14, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX,
    UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM1,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_blur_sample import COLOR_FRAGMENT_CAPABILITIES, CapabilityProbe, StencilProbe
from tests.visual.player_esp_boxes_sample import BoxSample, Case as BoxCase, DYNAMIC_RGB, GpuPackSample, configure
from tests.visual.player_esp_skeleton_sample import (
    ASSOCIATED_RGB, DEFAULT_RGB, Frame, IDENTITY, OPEN_PLANE, ROSTER_RGB, SkeletonDepthSample,
    SkeletonSample, TEAM_RGB,
)


class Case(NamedTuple):
    frame: Frame = Frame()
    fixed_rgb: int = 0
    angles: tuple = (0.875, 0.125, 65.25, 15.125, -17.875, 4.5)
    age: int = 49
    pose_flags: tuple = (0, 0, 0)
    effect: int = 0

    def trace_input(self):
        frame = self.frame
        return (frame.distance_limit, frame.show_invisible, frame.exclusion_enabled & frame.hide_excluded,
                self.fixed_rgb, frame.roster_override, frame.teammate_override,
                *DEFAULT_RGB, *ASSOCIATED_RGB, *ROSTER_RGB, *TEAM_RGB, *DYNAMIC_RGB,
                frame.partial, *frame.origin, *(value for plane in frame.planes for value in plane),
                *frame.position, *frame.previous, frame.distance_squared, *frame.pose, *self.angles,
                self.age, *self.pose_flags, *frame.flags)


def configure_model(sample, case):
    configure(sample, BoxCase(frame=case.frame, effect=case.effect), sample.record)
    sample.put("B", sample.config + 0x2B0, case.fixed_rgb)
    sample.put("3f", sample.config + 0x2B4, *DEFAULT_RGB)
    sample.put("11f", sample.record + 0xB0, *case.frame.pose, *case.angles)
    sample.put("3B", sample.record + 0xEE, *case.pose_flags)
    sample.put("i", sample.record + 0xF8, case.age)


class CpuModelSample(SkeletonSample):
    def __init__(self, image):
        super().__init__(image)
        # Replace only the host errno pointer. The image still runs both its math and matrix helpers.
        self.stub(0x464620, lambda *_: self.set(UC_X86_REG_RAX, self.heap))

    def draw_model(self, case):
        configure_model(self, case)
        self.draws = []
        self.effects = []
        self.put("3d", self.origin, *case.frame.origin)
        self.put("24f", self.planes, *(value for plane in case.frame.planes for value in plane))
        self.put("Q", self.stack, self.exit)
        self.put("Q", self.stack + 0x28, self.origin)
        self.put("f", self.stack + 0x48, case.frame.partial)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.render)
        self.set(UC_X86_REG_R9, self.module + 0x258)
        self.cpu.emu_start(0x87420, 0x874F7, count=150000)
        assert self.reg(UC_X86_REG_RIP) == 0x874F7
        assert self.get("Q", self.render + 0x28) == (1,)
        assert self.get("16d", self.matrix_block) == IDENTITY
        assert self.effects == ["begin-effect"]
        assert len(self.draws) in (0, 6)
        if not self.draws:
            return (0,)
        color = self.draws[0][1]
        assert all(draw[1] == color for draw in self.draws)
        return (6, *color, *(value for draw in self.draws for value in draw[0]))


class GpuModelSample(GpuPackSample):
    def pack_model(self, case):
        configure_model(self, case)
        super().run(BoxCase(frame=case.frame, effect=case.effect))
        expected_angles = struct.unpack("<6f", struct.pack("<6f", *case.angles))
        assert self.get("2f", self.allocated + 0x78) == expected_angles[:2]
        return self.get("4f", self.allocated)


def cases():
    yield Case()
    for flags, switches, effect in product(product(range(2), repeat=3), product(range(2), repeat=3), (0, 1)):
        fixed, roster, teammate = switches
        yield Case(Frame(flags=(0, 0, *flags, 0), roster_override=roster, teammate_override=teammate),
                   fixed_rgb=fixed, effect=effect)
    for flags, switches in product(product(range(2), repeat=3), repeat=2):
        sneaking, excluded, invisible = flags
        show, enabled, hide = switches
        yield Case(Frame(flags=(sneaking, excluded, 0, 0, 0, invisible),
                         show_invisible=show, exclusion_enabled=enabled, hide_excluded=hide))
    for limit, distance in product((0, 3, -3, 46340, 46341, 65537, -(1 << 31), (1 << 31) - 1),
                                   (0, 8.9999, 9, 9.0001, 10, 1e10)):
        yield Case(Frame(distance_limit=limit, distance_squared=distance))
    for index, offset in product(range(6), (-0.000001, 0, 0.000001)):
        for sneaking in (0, 1):
            axis = index // 2
            sign = -1 if index % 2 else 1
            edge = (-1.8 if sign == 1 else 0.0) if axis == 1 else -sign * 0.3
            point = [0.0, sneaking * 0.125, 0.0]
            point[axis] += edge + offset
            plane = [0.0] * 4
            plane[axis] = sign
            planes = [OPEN_PLANE] * 6
            planes[index] = tuple(plane)
            yield Case(Frame(planes=tuple(planes), origin=(0, 0, 0), position=tuple(point), previous=tuple(point),
                             flags=(sneaking, 0, 0, 0, 0, 0)))
    for partial, phase, held in product((-0.25, 0, 0.25, 0.5, 1, 1.25),
                                       ((-9991, -9991), (-9990, -9990), (-9989, -9989),
                                        (-0.25, -0.25), (0, 0), (0.25, 0.25),
                                        (1, 1), (0.125, 0.875), (17.25, 42.125), (90, -180)),
                                       ((0, 0, 0), (0, 1, 1), (1, 0, 0), (1, 1, 1))):
        yield Case(Frame(partial=partial), angles=(*phase, 179, -179, 90, -90), pose_flags=held)
    rng = random.Random(0x86260)
    for _ in range(128):
        yield Case(Frame(partial=rng.random(), position=tuple(rng.uniform(-100, 100) for _ in range(3)),
                         previous=tuple(rng.uniform(-100, 100) for _ in range(3)),
                         origin=tuple(rng.uniform(-100, 100) for _ in range(3)),
                         pose=(*(rng.uniform(-720, 720) for _ in range(3)),
                               rng.uniform(-1.5, 3), rng.uniform(-1.5, 3)),
                         flags=(rng.randrange(2), 0, 0, 0, 0, 0)),
                   angles=(rng.uniform(-120, 120), rng.uniform(-120, 120),
                           rng.uniform(-720, 720), rng.uniform(-720, 720),
                           rng.uniform(-120, 120), rng.uniform(-120, 120)),
                   age=rng.randrange(1000000), pose_flags=tuple(rng.randrange(2) for _ in range(3)))


def verify_box_raster_handoff(image, sample):
    for caller, target in ((0xAC820, 0xAD9B0), (0xAC841, 0xAE2A0), (0xAC8A7, 0x87420)):
        opcode, displacement = struct.unpack_from("<Bi", image, caller)
        assert opcode == 0xE8 and caller + 5 + displacement == target

    boxes = BoxSample(image)
    capabilities = []
    boxes.cpu.hook_add(UC_HOOK_CODE, lambda *_: capabilities.append(boxes.reg(UC_X86_REG_RDX)),
                       begin=0xE1400, end=0xE1400)
    for compute in (False, True):
        for mode, effect, composites in ((2, 1, 0), (3, 1, 1), (2, 0, 2), (3, 0, 2)):
            capabilities.clear()
            boxes.run(BoxCase(mode=mode, effect=effect), compute=compute)
            assert len(boxes.passes) == composites
            assert 0xc11 not in capabilities, capabilities
            assert boxes.raster == [("enable", 0x8037), ("offset", 1.0, -1100000.0), ("cull", 0x404),
                                    ("cull", 0x405), ("offset", 1.0, 1100000.0), ("disable", 0x8037)]

    cull_face_changes = []
    original_offset = (True, 0.375, 134217728.0)
    offset = original_offset
    offsets_at_draw = []

    def record_offset_enable(enabled):
        nonlocal offset
        assert sample.reg(UC_X86_REG_RCX) == 0x8037
        offset = (enabled, *offset[1:])

    def record_offset_parameters():
        nonlocal offset
        parameters = tuple(struct.unpack("<f", struct.pack("<I", sample.reg(reg) & 0xffffffff))[0]
                           for reg in (UC_X86_REG_XMM0, UC_X86_REG_XMM1))
        offset = (offset[0], *parameters)

    for index, (slot, record) in enumerate((
        (0x48D5D8, lambda: cull_face_changes.append(sample.reg(UC_X86_REG_RCX))),
        (0x48D600, lambda: record_offset_enable(False)),
        (0x48D620, lambda: record_offset_enable(True)),
        (0x48D688, record_offset_parameters),
    )):
        callback = sample.exit + 0x280 + index * 0x10
        sample.put("Q", slot, callback)
        sample.stub(callback, lambda *_, record=record: record())
    offset_hook = sample.cpu.hook_add(UC_HOOK_CODE, lambda *_: offsets_at_draw.append(offset),
                                      begin=sample.draw_elements, end=sample.draw_elements)
    for effect in (0, 1):
        assert sample.run(Frame(), effect=effect)[0] == 7
        assert sample.run(Frame(), effect=effect, compute=1)[0] == 0 and "compute" in sample.effects
    sample.put("B", sample.render + 0x12C, 0)
    assert sample.draw_model(Case())[0] == 6
    assert not cull_face_changes
    assert offsets_at_draw == [original_offset] * 20

    # Run the actual box postlude, then draw both consumers with the resulting raster state.
    offsets_at_draw.clear()
    sample.set(UC_X86_REG_RSP, sample.stack - 8)
    sample.cpu.emu_start(0xADB17, 0xADB43, count=30)
    assert sample.reg(UC_X86_REG_RIP) == 0xADB43
    assert sample.run(Frame())[0] == 7
    assert sample.draw_model(Case())[0] == 6
    assert cull_face_changes == [0x405]
    assert offsets_at_draw == [(False, 1.0, 1100000.0)] * 13
    sample.cpu.hook_del(offset_hook)


def verify_model_raster_handoff(image):
    sample = CpuModelSample(image)
    capabilities = []
    sample.cpu.hook_add(UC_HOOK_CODE, lambda *_: capabilities.append(
        (sample.reg(UC_X86_REG_RDX), sample.reg(UC_X86_REG_R8) & 0xff)), begin=0xE1400, end=0xE1400)
    assert sample.draw_model(Case())[0] == 6
    assert all(cap not in (0xbc0, 0xc11) for cap, _ in capabilities), capabilities

    state = sample.render + 0x130
    stack = sample.stack - 8
    sample.put("Q", stack + 0x58, state)
    sample.set(UC_X86_REG_RSI, sample.render)
    sample.set(UC_X86_REG_R14, state)
    for entry, end, enable in ((0x874DB, 0x874F2, 0), (0x87948, 0x87970, 1), (0x87D75, 0x87D9D, 1)):
        capabilities.clear()
        sample.set(UC_X86_REG_RSP, stack)
        sample.cpu.emu_start(entry, end, count=1000)
        assert sample.reg(UC_X86_REG_RIP) == end and capabilities == [(0xbe2, enable)], (entry, capabilities)


class ModelDepthSample(SkeletonDepthSample):
    screen_vao = 73
    clear_callers = {
        0xae4ce: ("skeleton clear", 0x4100), 0x874ce: ("model clear", 0x4100),
        0x87685: ("sharp clear", 0x4000), 0x87742: ("local copy clear", 0x4000),
        0x87897: ("soft clear", 0x4100),
    }

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x49ed68, self.module)  # Stage 14's player module getter.
        self.put("Q", 0x49eda0, self.module)  # Instanced model's published count getter.
        self.put("Q", self.config + 0x800, self.config)
        bindings, page = self.base + 0x2e000, self.base + 0x2f000
        self.put("2Q", self.render + 0xa0, bindings, bindings + 8)
        self.put("Q", bindings, page)
        for index, (slot, depth) in enumerate(((0x110, 1), (0x90, 0), (0xd0, 0), (0x80, 1), (0xa0, 0))):
            target = self.framebuffer + 0x200 + index * 0x100
            self.put("Q", self.framebuffer + slot, target)
            self.put("2i4x2I", target + 0x20, 96, 64, 10 + index, 20 + index)
            self.put("B", target + 0x40, depth)

        # Supply already allocated blur textures and leave the filter and copy draws in the image.
        quad, = self.get("Q", 0x4a4e80)
        self.put("I", quad + 0x10, self.screen_vao)
        self.put("2I", quad + 0x98, 60, 61)
        self.put("2i2f", 0x4a4e90, 96, 64, 48.0, 32.0)
        self.cpu.mem_write(0xd1560, image[0xd1560:0xd163e])
        self.cpu.mem_write(0xd3320, image[0xd3320:0xd3435])
        for address in (0xd8080, 0xd8120, 0xb0130, 0x30dd30):
            self.stub(address, lambda *_: None)
        self.stub(0x464620, lambda *_: self.set(UC_X86_REG_RAX, self.heap))
        for address, name in ((0x87420, "model"), (0xd1ab0, "copy"), (0xdfbe0, "filter")):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, name=name: self.observe(name), begin=address, end=address)
        mask, = self.get("Q", 0x48d5f8)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.observe("write mask"), begin=mask, end=mask)
        self.cpu.hook_add(UC_HOOK_CODE, self.verify_strip, begin=self.draw_elements, end=self.draw_elements)
        self.cpu.ctl_flush_tb()

    def verify_strip(self, *_):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        if caller in (0xd28c6, 0xdba2b, 0xdffb8, 0xe00a8, 0xe0456):
            assert tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX,
                                                   UC_X86_REG_R8, UC_X86_REG_R9)) == (5, 4, 0x1403, 0)
            assert self.get("I", self.render + 0x90) == (self.screen_vao,)

    def begin_effect(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.render

    def clear(self, *_):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        name, bits = self.clear_callers[caller]
        assert self.reg(UC_X86_REG_RCX) == bits
        self.observe(name)

    def read_color(self, *args):
        if self.reg(UC_X86_REG_RCX) == self.shaders + 0x200:
            super().read_color(*args)

    def draw_box(self, *args):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        if caller == 0xdba2b:
            self.observe("copy quad")
        elif caller in (0xdffb8, 0xe00a8, 0xe0456):
            self.observe("filter quad")
        else:
            super().draw_box(*args)

    def stage_model(self, incoming, *, version, skeleton, gpu, extended, disposition, skeleton_gate=(True, True)):
        test, mask, function = incoming
        frame = Frame(distance_limit=1, distance_squared=2.0) if disposition == "CPU culled" else Frame()
        configure_model(self, Case(frame))
        self.composite_depth.begin(mask)
        self.depth_trace.clear()
        self.effects, self.draws = [], []
        self.put("I", self.state + 0x48, test)
        self.put("I", self.state + 0x68, function)
        self.put("I", 0x49e208, version)
        self.put("B", self.config + 0x264, bool(skeleton) and skeleton_gate[0])
        self.put("B", self.config + 0x295, bool(skeleton) and skeleton_gate[1])
        self.put("B", self.config + 0x2a4, disposition != "disabled")
        self.put("B", self.config + 0x2c0, extended)
        self.put("f", self.config + 0x2c4, 4.0)
        self.put("i", self.config + 0x6c4, skeleton == "direct")
        self.put("Q", self.module + 0x260, self.record if disposition == "empty" else self.record + 0x100)
        self.put("Q", self.module + 0x2d0, int(disposition != "GPU empty"))
        self.put("3d", self.origin, *frame.origin)
        self.put("24f", self.planes, *(value for plane in frame.planes for value in plane))
        self.put("B", self.render + 0x12c, gpu)
        self.put("4i", self.render + 0xcc, 0, 0, 96, 64)
        self.put("I", self.render + 0x118, 9)
        self.put("f", self.context + 0x58, frame.partial)
        stack = self.stack - 8
        self.put("Q", stack + 0x68, self.config)
        for reg, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_RBP, self.config + 0x800),
                           (UC_X86_REG_RDI, self.module), (UC_X86_REG_RSI, self.render),
                           (UC_X86_REG_RBX, self.context), (UC_X86_REG_R14, self.origin)):
            self.set(reg, value)
        self.cpu.emu_start(0xac7e5, 0xac8b1, count=150000)
        assert self.reg(UC_X86_REG_RIP) == 0xac8b1


def verify_model_depth_handoff(image):
    sample = ModelDepthSample(image)
    checked = 0
    configurations = product((15, 54), range(2), range(2), (0x200, 0x207), ("", "direct", "outline"),
                             range(2), range(2))
    for version, test, mask, function, skeleton, gpu, extended in configurations:
        no_geometry = "GPU empty" if gpu else "CPU culled"
        for disposition in ("visible", no_geometry, "empty", "disabled"):
            case = (version, test, mask, function, skeleton, gpu, extended, disposition)
            incoming = (test, mask, function)
            sample.stage_model(incoming, version=version, skeleton=skeleton, gpu=gpu, extended=extended,
                               disposition=disposition)
            checked += 1

            expected = []
            pending = incoming
            depth_off = (0, 0, function)
            writes_on = (0, 1, function)
            geometry = "GPU geometry" if gpu else "CPU geometry"

            def contour(previous):
                events = [("composite", previous)]
                if previous[0]:
                    events.append(("disable test", (0, previous[1], function)))
                if previous[1]:
                    events.append(("write mask", depth_off))
                return events + [("outline quad", depth_off), ("write mask", writes_on)]

            copy = [("copy", writes_on), ("write mask", depth_off), ("copy quad", depth_off),
                    ("write mask", writes_on)]
            if skeleton and disposition != "empty":
                expected.append(("skeleton", incoming))
                if skeleton == "outline":
                    expected.extend((("clear depth value", incoming), ("skeleton clear", incoming)))
                if disposition != no_geometry:
                    expected.extend([(geometry, incoming)] * 7)
                if skeleton == "outline":
                    expected.extend(contour(incoming))
                    pending = writes_on

            if disposition not in ("empty", "disabled"):
                expected.extend((("model", pending), ("clear depth value", pending), ("model clear", pending)))
                if disposition != no_geometry:
                    expected.extend([(geometry, pending)] * 6)
                sharp = (1, pending[1], function)
                if not pending[0]:
                    expected.append(("enable test", sharp))
                expected.append(("sharp clear", sharp))
                expected.extend(contour(sharp))
                expected.append(("local copy clear", writes_on))
                expected.extend(copy)
                if extended:
                    expected.extend((("clear depth value", writes_on), ("soft clear", writes_on)))
                    expected.extend(contour(writes_on))
                    expected.extend((("filter", writes_on), ("write mask", depth_off)))
                    expected.extend([("filter quad", depth_off)] * 5)
                    expected.append(("write mask", writes_on))
                else:
                    expected.extend(copy)
                pending = writes_on

            assert sample.depth_trace == expected, (case, sample.depth_trace, expected)
            assert sample.depth_state() == pending, (case, sample.depth_state(), pending)
    return checked


def verify_model_blend_handoff(image):
    sample = ModelDepthSample(image)
    version, = sample.get("i", 0x49e208)
    functions, = sample.get("Q", 0x4a4e70)
    straight, premultiplied, other_factors = (0x302, 0x303), (1, 0x303), (0, 1)
    observed = []
    live = (False, *other_factors)

    def cache():
        return (*sample.get("I", sample.state + 0x44), *sample.get("2I", sample.state + 0x58))

    def observe(name):
        observed.append((name, cache(), live))

    def caller():
        return sample.get("Q", sample.reg(UC_X86_REG_RSP))[0]

    def toggle(_, _address, _size, enabled):
        nonlocal live
        capability = sample.reg(UC_X86_REG_RCX)
        if capability == 0xbe2:
            live = (enabled, *live[1:])
            observe(caller())
        elif capability == 0xb44:
            assert not enabled and caller() == 0xdfcdf
            observe("disable filter cull")

    def factors(*_):
        nonlocal live
        live = (live[0], sample.reg(UC_X86_REG_RCX), sample.reg(UC_X86_REG_RDX))
        observe(caller())

    def draw(*_):
        if sample.reg(UC_X86_REG_RCX) == 4:
            observe("geometry")
        else:
            observe({0xd28c6: "contour", 0xdba2b: "copy draw", 0xdffb8: "expand", 0xe00a8: "compact",
                     0xe0456: "filtered composite"}[caller()])

    for slot, iat, enabled in ((0x48d620, 0x10c9090, True), (0x48d600, 0x10c9070, False)):
        address, = sample.get("Q", slot)
        sample.put("Q", iat, address)
        sample.cpu.hook_add(UC_HOOK_CODE, toggle, enabled, begin=address, end=address)
    address, = sample.get("Q", 0x48d5a0)
    sample.put("Q", 0x10c9010, address)
    sample.cpu.hook_add(UC_HOOK_CODE, factors, begin=address, end=address)
    for slot in (0x48d618, functions + 0x70):
        address, = sample.get("Q", slot)
        sample.cpu.hook_add(UC_HOOK_CODE, draw, begin=address, end=address)
    address, = sample.get("Q", 0x48d5a8)
    sample.cpu.hook_add(UC_HOOK_CODE, lambda *_: observe(sample.clear_callers[caller()][0]),
                       begin=address, end=address)
    for address, name in ((0xae36f, "skeleton targets"), (0xae3bc, "skeleton pop"), (0xdfbe0, "filter")):
        sample.cpu.hook_add(UC_HOOK_CODE, lambda *_, name=name: observe(name), begin=address, end=address)

    checked = 0
    configurations = product((False, True), (straight, premultiplied, other_factors),
                             ("", "direct", "outline"), (False, True), (False, True))
    for enabled, factors_in, skeleton, gpu, extended in configurations:
        no_geometry = "GPU empty" if gpu else "CPU culled"
        for disposition, gate in (("visible", (True, True)), (no_geometry, (True, True)),
                                  ("empty", (True, True)), ("disabled", (True, True)),
                                  ("visible", (False, True)), ("visible", (True, False))):
            incoming = (enabled, *factors_in)
            initial_live = (not enabled, *other_factors)
            sample.put("I", sample.state + 0x44, incoming[0])
            sample.put("I", sample.state + 0x4c, 1)
            sample.put("2I", sample.state + 0x58, *incoming[1:])
            live = initial_live
            observed.clear()
            sample.stage_model((True, True, 0x207), version=version, skeleton=skeleton, gpu=gpu,
                               extended=extended, disposition=disposition, skeleton_gate=gate)

            expected = []
            logical, actual = incoming, initial_live

            def mark(name):
                expected.append((name, logical, actual))

            def expect_enable(enabled, call):
                nonlocal logical, actual
                if logical[0] != enabled:
                    logical = (enabled, *logical[1:])
                    actual = (enabled, *actual[1:])
                    mark(call)

            def expect_factors(pair, call):
                nonlocal logical, actual
                if logical[1:] != pair:
                    logical = (logical[0], *pair)
                    actual = (actual[0], *pair)
                    mark(call)

            if skeleton and all(gate) and disposition != "empty":
                expect_enable(True, 0xae34a)
                expect_factors(straight, 0xae362)
                mark("skeleton targets")
                if skeleton == "outline":
                    mark("skeleton clear")
                if disposition != no_geometry:
                    for _ in range(7):
                        mark("geometry")
                if skeleton == "outline":
                    mark("skeleton pop")
                    expect_factors(premultiplied, 0xae3e9)
                    mark("contour")

            if disposition not in ("empty", "disabled"):
                mark("model clear")
                if gpu:
                    expect_enable(False, 0x874ef)
                if disposition != no_geometry:
                    for _ in range(6):
                        mark("geometry")
                for event in ("sharp clear", "contour", "local copy clear", "copy draw"):
                    mark(event)
                if extended:
                    mark("soft clear")
                    mark("contour")
                    expect_enable(True, 0x87958)
                    expect_factors(premultiplied, 0x87970)
                    mark("filter")
                    expect_enable(False, 0xdfca9)
                    mark("disable filter cull")
                    for event in ("expand", "expand", "compact", "compact"):
                        mark(event)
                    expect_enable(True, 0xe02d1)
                    mark("filtered composite")
                else:
                    expect_enable(True, 0x87d8a)
                    expect_factors(premultiplied, 0x87d9d)
                    mark("copy draw")

            case = incoming, skeleton, gpu, extended, disposition, gate
            assert observed == expected, (case, observed, expected)
            assert (cache(), live) == (logical, actual), case
            checked += 1
    return checked


def verify_model_pass_raster(image):
    sample = ModelDepthSample(image)
    version, = sample.get("i", 0x49e208)
    functions, = sample.get("Q", 0x4a4e70)
    depth_test, cull_face, stencil_test = 0xb71, 0xb44, 0xb90
    capabilities = CapabilityProbe(sample, (depth_test, cull_face, stencil_test))
    observed = []
    strip_callers = {
        0xd28c6: "contour strip", 0xdba2b: "copy strip", 0xdffb8: "expanded filter strip",
        0xe00a8: "compact filter strip", 0xe0456: "filtered composite strip",
    }

    def record(_, _address, _size, event):
        caller, = sample.get("Q", sample.reg(UC_X86_REG_RSP))
        if event == "clear":
            event, _ = sample.clear_callers[caller]
        elif event == "disable cull":
            if sample.reg(UC_X86_REG_RCX) != cull_face:
                return
            assert caller == 0xdfcdf, hex(caller)
        elif sample.reg(UC_X86_REG_RCX) == 5:  # GL_TRIANGLE_STRIP
            assert event == "CPU geometry"
            event = strip_callers[caller]
        observed.append((event, capabilities.states))

    for slot, event in ((0x48d5a8, "clear"), (0x48d618, "CPU geometry"),
                        (functions + 0x70, "GPU geometry"), (0x48d600, "disable cull")):
        address, = sample.get("Q", slot)
        sample.cpu.hook_add(UC_HOOK_CODE, record, event, begin=address, end=address)

    function = 0x204  # GL_GREATER
    clears = draws = 0
    flags = (False, True)
    for gpu, skeleton, cull, stencil, extended in product(flags, ("", "outline"), flags, flags, flags):
        case = gpu, skeleton, cull, stencil, extended
        incoming = (False, cull, stencil)
        filtered = (False, False, stencil)
        observed.clear()
        capabilities.begin(incoming)
        sample.put("I", sample.state + 0x4c, cull)
        sample.put("I", sample.state + 0x54, stencil)
        sample.stage_model((0, 0, function), version=version, skeleton=skeleton, gpu=gpu, extended=extended,
                           disposition="visible")

        clear_depth = [("skeleton clear", 0, 0)] if skeleton else []
        model_write = int(bool(skeleton))
        clear_depth.extend((("model clear", 0, model_write), ("sharp clear", 1, model_write),
                            ("local copy clear", 0, 1)))
        if extended:
            clear_depth.append(("soft clear", 0, 1))
        assert [event for event in sample.depth_trace if event[0].endswith(" clear")] == [
            (name, (test, write, function)) for name, test, write in clear_depth
        ], (case, sample.depth_trace)

        geometry = "GPU geometry" if gpu else "CPU geometry"
        expected = []
        if skeleton:
            expected.extend([("skeleton clear", incoming), *([(geometry, incoming)] * 7),
                             ("contour strip", incoming)])
        expected.extend([("model clear", incoming), *([(geometry, incoming)] * 6),
                         ("sharp clear", (True, cull, stencil)), ("contour strip", incoming),
                         ("local copy clear", incoming), ("copy strip", incoming)])
        disables_cull = extended and cull
        if extended:
            expected.extend([("soft clear", incoming), ("contour strip", incoming)])
            if disables_cull:
                expected.append(("disable cull", filtered))
            expected.extend([("expanded filter strip", filtered)] * 2 + [("compact filter strip", filtered)] * 2)
            expected.append(("filtered composite strip", filtered))
        else:
            expected.append(("copy strip", incoming))
        assert observed == expected, (case, observed)
        assert [change for change in capabilities.changes if change[0] != depth_test] == (
            [(cull_face, False)] if disables_cull else []
        ), (case, capabilities.changes)
        clears += len(clear_depth)
        draws += len(expected) - len(clear_depth) - disables_cull

    return clears, draws


def verify_model_fragment_capabilities(image):
    sample = ModelDepthSample(image)
    version, = sample.get("i", 0x49e208)
    functions, = sample.get("Q", 0x4a4e70)
    probe = StencilProbe(sample)
    probe.watch_draw(0x48d618)
    probe.watch_draw(functions + 0x70)
    capabilities = CapabilityProbe(sample, COLOR_FRAGMENT_CAPABILITIES)
    capabilities.watch_draw(0x48d618)
    capabilities.watch_draw(functions + 0x70)
    cases = product((False, True), ("direct", "outline"), (False, True), (False, True))
    for enabled, skeleton, gpu, extended in cases:
        probe.begin(sample.render, enabled)
        capabilities.begin((enabled, not enabled, enabled))
        sample.stage_model((1, 1, 0x207), version=version, skeleton=skeleton, gpu=gpu, extended=extended,
                           disposition="visible")
        modes = (4,) * 7  # Skeleton geometry.
        if skeleton == "outline":
            modes += (5,)
        modes += (4,) * 6  # Player model geometry.
        modes += (5,) * (8 if extended else 3)  # Model outline, copy and optional filter.
        probe.verify(enabled, modes)
        capabilities.verify(len(modes))


def check(executable, paths):
    frames = tuple(cases())
    inputs = "".join(" ".join(map(str, case.trace_input())) + "\n" for case in frames)
    lines = subprocess.run([str(executable.resolve())], input=inputs, text=True,
                           capture_output=True, check=True).stdout.splitlines()
    assert len(lines) == len(frames)
    for path in paths:
        image = path.read_bytes()
        cpu, gpu = CpuModelSample(image), GpuModelSample(image)
        verify_box_raster_handoff(image, cpu)
        verify_model_raster_handoff(image)
        depth_cases = verify_model_depth_handoff(image)
        blend_cases = verify_model_blend_handoff(image)
        clear_calls, draw_calls = verify_model_pass_raster(image)
        verify_model_fragment_capabilities(image)
        drawn = 0
        for index, (case, line) in enumerate(zip(frames, lines, strict=True)):
            restored = tuple(map(float, line.split()))
            original = cpu.draw_model(case)
            gpu_color = gpu.pack_model(case)
            assert restored[1:5] == gpu_color, (path, index, restored[1:5], gpu_color)
            geometry = (*restored[:1], *restored[5:])
            assert len(geometry) == len(original) and geometry[:5] == original[:5], (
                path, index, geometry[:5], original[:5])
            for component, (left, right) in enumerate(zip(original[5:], geometry[5:], strict=True)):
                assert (math.isnan(left) and math.isnan(right)) or math.isclose(
                    left, right, rel_tol=2e-12, abs_tol=2e-12), (path, index, component, left, right, case)
            drawn += original[0]
        print(f"{path.parent}: {len(frames)} CPU and GPU input cases, {drawn} CPU model matrices; "
              f"box and model raster handoff, {depth_cases} model depth-state cases, {blend_cases} blend cases and "
              f"{clear_calls} target clear and {draw_calls} draw raster states matched with indexed world strips, "
              f"plus 16 fragment capability cases")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs="+", type=Path)
    args = parser.parse_args()
    check(args.executable, args.images)


if __name__ == "__main__":
    main()
