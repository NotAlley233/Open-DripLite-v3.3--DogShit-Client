"""Replay block highlight subscriptions, scan state and phase 14 in both captures."""

import argparse
import struct
import sys
from itertools import product
from pathlib import Path

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX,
    UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
    UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.block_esp_scan_sample import RECORD, ScanSample, Tick


class LifecycleSample(ScanSample):
    stage2 = 0x67590
    stage14 = 0x69a30
    depth_target = 0x55a5c0
    source_framebuffer = 47

    def __init__(self, image):
        super().__init__(image)
        self.next_address = self.base + 0x16000
        self.now = 100
        self.client = self.take(0x48)
        self.client_bridge = self.take(0x238)
        self.client_vtable = self.take(0x50)
        self.gui = self.take(4)
        jni = self.take(8)
        jni_vtable = self.take(0x328)
        callback = self.take(0x24)
        self.bucket = self.take(0x200) + 2 * 24
        self.subscriber = self.take(8)
        module_vtable = self.take(0x48)
        self.targets = self.take(0x120)
        self.render = self.take(0x268)
        self.origin = self.take(24)
        self.stage2_calls = 0

        self.put("Q", self.context, self.client)
        self.put("2Q", self.client, self.client_bridge, self.client)
        self.put("2Q", self.client_bridge, self.client_vtable, self.client_bridge)
        self.put("Q", self.client_bridge + 0x18, jni)
        self.put("2Q", self.client_bridge + 0x228, 1, 2)
        self.put("Q", self.client_vtable + 0x48, 0x263520)
        self.put("Q", jni, jni_vtable)
        for index, (offset, handler) in enumerate(((0x2f8, self.read_gui), (0x320, self.read_tick),
                                                   (0xb8, lambda *_: None))):
            stub = self.exit + 0x250 + index * 16
            self.put("Q", jni_vtable + offset, stub)
            self.stub(stub, handler)
        self.put("I", callback + 0x20, 0x2c981288)
        self.put("Q", 0x49ead8, callback)
        self.put("Q", 0x49eb58, self.depth_target)
        self.put("B", 0x49eb60, 1)
        self.put("i", 0x49eae4, 0)
        self.put("B", self.config + 0x6c1, 0)
        self.put("Q", 0x465680, self.take(1))
        self.put("Q", 0x49ea48, self.bucket - 2 * 24)
        self.put("Q", self.subscriber, self.module)
        self.put("Q", self.module, module_vtable)
        slots = self.get("9Q", 0x468e40)
        image_base = slots[7] - self.stage2
        virtuals = tuple(value - image_base for value in slots)
        assert virtuals[2:9] == (0x49070, 0x67520, 0x6c010, 0x3e380, 0x490a0, self.stage2, self.stage14)
        self.put("9Q", module_vtable, *virtuals)
        self.put("i", self.module + 0x19f8, 20)
        self.put("i", self.module + 0x1a4c, -1)
        self.put("Q", self.context + 0x28, self.take(8))
        self.put("Q", self.context + 0x20, self.take(16))
        self.set_ref(0x28, 1)
        self.set_ref(0x20, 1)

        for address in (0x30e70, 0x30f90):
            self.stub(address, lambda *_: None)
        self.stub(0xe8d20, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.stub(0x31530, self.copy_frame)
        self.stub(0x30e900, lambda *_: self.set(UC_X86_REG_RAX, 0))
        self.cpu.hook_add(UC_HOOK_CODE, self.count_stage2, begin=self.stage2, end=self.stage2)

        for slot in (8, 0x38):
            table = self.take(8)
            self.put("Q", table, self.take(0x400))
            self.put("Q", self.render + slot, table)
        self.put("Q", self.render + 0x10, self.get("Q", self.render + 8)[0] + 8)
        self.put("Q", self.render + 0x58, 1)
        for offset in (0x60, 0x70, 0xd0):
            self.put("Q", self.targets + offset, self.take(8))
        source = self.take(0x48)
        self.put("Q", self.targets + 0x110, source)
        self.put("I", source + 0x2c, self.source_framebuffer)
        self.put("B", source + 0x40, 1)
        bindings = self.take(8)
        self.put("Q", bindings, self.take(4))
        self.put("2Q", self.render + 0xa0, bindings, bindings + 8)
        gl = self.take(0xa0)
        self.put("Q", 0x4a4e70, gl)
        for address in (0x30e910, 0x30e990, 0xd3440):
            self.stub(address, lambda *_: self.set(UC_X86_REG_RAX, self.targets))
        for address in (0xa380, 0xd36c0, 0xd3980, 0x30db30, 0x30d970, 0x30d940,
                        0x30da70, 0x30da30, 0x30d9f0, 0x1c810, 0xd1560, 0xd7eb0, 0xd7ed0, 0xa940):
            self.stub(address, lambda *_: None)
        assert self.get("Q", 0x48d5d8) == self.get("Q", 0x10c9048)  # glCullFace
        assert self.get("Q", 0x48d688) == self.get("Q", 0x10c90f8)  # glPolygonOffset
        for index, (slot, handler) in enumerate(((0x48d620, self.enable_capability),
                                                (0x48d600, self.disable_capability),
                                                (0x48d5a0, self.blend_factors),
                                                (0x48d5f8, self.depth_mask),
                                                (0x48d618, self.postprocess_quad),
                                                (0x48d688, self.set_polygon_offset),
                                                (0x48d5b8, lambda *_: None),
                                                (0x48d5a8, self.clear_source),
                                                (0x48d5d8, self.set_cull_face),
                                                (0x48d6b0, self.set_scissor_box),
                                                (gl + 0x90, self.bind_framebuffer),
                                                (gl + 0x70, self.submit_instances))):
            stub = self.exit + 0x280 + index * 16
            self.put("Q", slot, stub)
            self.stub(stub, handler)
        self.stub(0x6a420, lambda *_: self.draws.append("init"))
        self.stub(0x6ab80, lambda *_: self.draws.append(("build", self.reg(UC_X86_REG_R8) & 0xff)))
        self.stub(0xd7e00, lambda *_: None)
        self.stub(0xd1210, self.select_target)
        self.stub(0xd2500, self.composite)

    def take(self, size):
        start = self.next_address
        self.next_address += (size + 15) & ~15
        return start

    def read_gui(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.client and self.reg(UC_X86_REG_R8) == 1
        self.set(UC_X86_REG_RAX, self.gui)

    def read_tick(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.gui and self.reg(UC_X86_REG_R8) == 2
        self.set(UC_X86_REG_RAX, self.get("I", self.gui)[0])

    def copy_frame(self, *_):
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), bytes(self.cpu.mem_read(self.context, 0x78)))

    def count_stage2(self, *_):
        self.stage2_calls += 1

    def select_target(self, *_):
        for offset in (0x70, 0x60):
            if self.get("Q", self.targets + offset) == (self.reg(UC_X86_REG_RCX),):
                self.draws.append(offset)
                return
        raise AssertionError("unexpected composite target")

    def enable_capability(self, *_):
        self.set_capability(True)

    def disable_capability(self, *_):
        self.set_capability(False)

    def set_capability(self, enabled):
        capability = self.int_arg(UC_X86_REG_RCX)
        if capability == 0xbe2:
            self.blend = enabled
            self.blend_trace.append(enabled)
        elif capability == 0x8037:
            self.offset_state = (enabled, *self.offset_state[1:])
            self.offset_trace.append(("enable", enabled))
        elif capability == 0xb44:
            self.cull_state = (enabled, *self.cull_state[1:])
            self.cull_trace.append(("enable", enabled))
        elif capability == 0xc11:
            self.scissor_state = (enabled, self.scissor_state[1])

    def set_cull_face(self, *_):
        face = self.int_arg(UC_X86_REG_RCX)
        enabled, _, winding = self.cull_state
        self.cull_state = (enabled, face, winding)
        self.cull_trace.append(("face", face))

    def set_scissor_box(self, *_):
        box = tuple(self.int_arg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        self.scissor_state = (self.scissor_state[0], box)

    def set_polygon_offset(self, *_):
        values = tuple(self.reg(reg) & 0xffffffff for reg in (UC_X86_REG_XMM0, UC_X86_REG_XMM1))
        factor, units = struct.unpack("<2f", struct.pack("<2I", *values))
        self.offset_state = (self.offset_state[0], factor, units)
        self.offset_trace.append(("offset", factor, units))

    def blend_factors(self, *_):
        self.factors = (self.int_arg(UC_X86_REG_RCX), self.int_arg(UC_X86_REG_RDX))
        self.blend_trace.append(self.factors)

    def composite(self, *_):
        self.draws.append("composite")
        self.blend_trace.append((self.blend, self.factors))

    def postprocess_quad(self, *_):
        assert tuple(self.int_arg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)) == (5, 4, 0x1403)
        self.blend_trace.append((self.blend, self.factors))

    def depth_mask(self, *_):
        self.depth_write = self.reg(UC_X86_REG_RCX) & 0xff
        self.depth_trace.append(self.depth_write)

    def bind_framebuffer(self, *_):
        assert self.int_arg(UC_X86_REG_RCX) == 0x8d40
        self.framebuffer = self.int_arg(UC_X86_REG_RDX)

    def clear_source(self, *_):
        self.draw_depth.append(("clear", self.framebuffer, self.int_arg(UC_X86_REG_RCX), self.depth_state()))

    def depth_state(self):
        enabled, = self.get("I", self.render + 0x178)
        return enabled, self.depth_write

    def submit_instances(self, *_):
        assert tuple(self.int_arg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)) == (4, 36, 0x1403)
        instances, = self.get("I", self.reg(UC_X86_REG_RSP) + 0x28)
        self.draws.append("instances")
        self.draw_depth.append(("instances", self.framebuffer, instances, self.depth_state()))
        self.offset_trace.append(("draw", instances, self.offset_state))
        self.instance_raster.append((instances, self.cull_state, self.scissor_state))

    def postprocess(self, blend, factors):
        self.blend, self.factors, self.blend_trace = blend, factors, []
        self.depth_trace = []
        self.put("i", self.render + 0x148, blend)
        self.put("i", self.render + 0x174, -1)
        self.put("2i", self.render + 0x188, *factors)
        self.put("B", self.render + 0x1a0, 0)
        self.put("Q", 0x4a4e80, self.targets)
        self.put("Q", self.stack + 0x38, self.targets + 0x110)
        self.put("Q", self.stack + 0xd8, self.origin)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RSI, self.render),
                                (UC_X86_REG_RBX, self.targets), (UC_X86_REG_RBP, 0)):
            self.set(register, value)
        self.cpu.emu_start(0xe0282, 0xe04f1, count=5000)
        assert self.reg(UC_X86_REG_RIP) == 0xe04f1
        assert self.depth_trace == [1] and self.get("B", self.render + 0x1a0) == (1,)
        return self.blend_trace

    def set_ref(self, offset, value):
        self.put("Q", self.get("Q", self.context + offset)[0], value)

    def invoke(self, address, rcx, rdx, r8=0, r9=0):
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, rcx), (UC_X86_REG_RDX, rdx),
                                (UC_X86_REG_R8, r8), (UC_X86_REG_R9, r9)):
            self.set(register, value)
        self.cpu.emu_start(address, self.exit, count=250_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def enable(self, value):
        before = self.snapshot()
        self.put("B", self.config + 0x7c, value)
        self.invoke(0x6c010, self.module, 0)
        self.invoke(0x49070, self.module, 0)
        assert self.reg(UC_X86_REG_RAX) & 0xff == value
        self.invoke(0x3e380, self.module, self.context, value)
        assert self.snapshot() == before
        self.put("2Q", self.bucket, self.subscriber, self.subscriber + 8 * bool(value))
        self.put("B", self.bucket - 2 * 24 + 0x1ca, bool(value))

    def phase(self, gui_tick, scan, *, new_frame=True, mask=0x100):
        if new_frame:
            self.put("i", 0x49eae0, 0)
        if self.gui:
            self.put("i", self.gui, gui_tick)
        else:
            assert gui_tick == 0
        self.tick, self.chunks, self.validations = scan, [], []
        self.put("3d", self.player + 0x140, scan.x, scan.y, scan.z)
        self.put("2i", self.config + 0x88, scan.mode, scan.span)
        self.put("B", self.config + 0x94, scan.validate)
        before = self.stage2_calls
        self.invoke(0x2de20, self.depth_target, mask)
        return self.stage2_calls - before, len(self.chunks), self.validations

    def draw(self, effect_mode, *, depth_write=0, depth_test=0, polygon_offset=(False, 0.0, 0.0),
             cull=(False, 0x405, 0x901), scissor=(False, (0, 0, 0, 0))):
        self.put("i", self.config + 0x6c4, effect_mode)
        self.put("Q", self.render + 0x28, 1)
        self.put("Q", self.render + 0xc0, 0)
        self.put("I", self.render + 0x118, 0)
        self.put("B", self.render + 0x261, 0)
        state = self.render + 0x130
        self.blend, self.factors = True, (0x302, 1)
        self.put("i", state + 0x44, self.blend)
        self.put("2i", state + 0x58, *self.factors)
        self.blend_trace = []
        self.draws = []
        self.depth_trace = []
        self.draw_depth = []
        self.offset_trace = []
        self.offset_state = polygon_offset
        self.cull_trace = []
        self.instance_raster = []
        self.cull_state, self.scissor_state = cull, scissor
        self.put("i", state + 0x20, cull[0])
        self.put("i", state + 0x48, depth_test)
        self.put("i", state + 0x4c, cull[0])
        self.depth_write, self.framebuffer = depth_write, 0
        self.put("B", state + 0x70, depth_write)
        self.invoke(self.stage14, self.module, self.context, self.render, self.origin)
        return self.draws, self.get("B", self.render + 0x261)[0]

    def record_count(self, offset):
        first, end = self.get("2Q", self.module + offset)
        return (end - first) // RECORD.size

    def snapshot(self):
        return (self.get("i", self.module + 0x19f8)[0], self.get("Q", self.module + 0x1a00)[0],
                self.record_count(0x1a08), self.record_count(0x1a20), self.get("2B", self.module + 0x1a58))


def verify_bloom(image):
    # Supply a single, already published instance. Follow the original draw's
    # pending bit into the frame compositor before it calls the world filter.
    sample = LifecycleSample(image)
    sample.put("Q", sample.module + 0x1a28, sample.published + RECORD.size)
    sample.put("2Q", sample.module + 0xe8, 1, 0)
    sample.put("B", sample.module + 0x1a58, 1)
    sample.put("f", sample.config + 0x90, 1.25)
    uniforms = []

    def capture_uniform(_cpu, address, *_):
        slot, = sample.get("i", sample.reg(UC_X86_REG_RDX))
        if address == 0x30d970:
            bits = sample.reg(UC_X86_REG_XMM2) & 0xffffffff
            value, = struct.unpack("<f", struct.pack("<I", bits))
        else:
            value = sample.int_arg(UC_X86_REG_R8)
        uniforms.append((slot, value))

    for hook in (0x30d970, 0x30d940):
        sample.cpu.hook_add(UC_HOOK_CODE, capture_uniform, begin=hook, end=hook)

    for style, strength, mode in product((0, 1), (0.0, 0.375, 0.5, 1.0), (1, 0)):
        sample.put("i", sample.config + 0x84, style)
        sample.put("f", sample.config + 0x6c8, strength)
        # 0x69cb5..0x69ce1 caches the block program's alpha across frames.
        previous_alpha, = sample.get("f", 0x4a1e10)
        alpha = 1.0 if style else 0.5
        uniforms.clear()
        events, pending = sample.draw(mode)
        expected = [] if previous_alpha == alpha else [(4, alpha)]
        expected.extend(((54, 0), (4, 0.25), (21, 1.0), (25, 1.25), (26, style)))
        if mode == 0:
            expected.extend(((4, 1.0), (21, 0.5), (26, 1)))
        assert uniforms == expected, (mode, style, uniforms)
        assert pending == (mode == 0)
        assert events[events.index("instances") + 1:] == (
            ["composite"] if mode else [0x70, "composite", 0x60, "composite"])

        # The main frame's render context starts at RSP+0x240.
        stack = sample.stack - 8
        sample.put("B", stack + 0x240 + 0x261, pending)
        sample.set(UC_X86_REG_RSP, stack)
        end = 0x7b6a if mode else 0x7b4a
        sample.cpu.emu_start(0x7ad8, end, count=35)
        assert sample.reg(UC_X86_REG_RIP) == end
        if pending:
            assert sample.reg(UC_X86_REG_RDX) == sample.targets + 0x70
            assert sample.reg(UC_X86_REG_R8) == sample.targets + 0x60
            assert sample.reg(UC_X86_REG_R9) == 2
            assert sample.get("f", stack + 0x20) == (1.0,)
            blend, = sample.get("Q", stack + 0x28)
            assert sample.get("4f", blend) == (strength,) * 4


def verify_polygon_offset(sample):
    for effect_mode in (0, 1):
        for enabled in (False, True):
            incoming = (enabled, 2.5, 375.0)
            for ordinary, separate in ((0, 0), (3, 0), (0, 5), (3, 5)):
                sample.put("2Q", sample.module + 0xe8, ordinary, separate)
                sample.draw(effect_mode, polygon_offset=incoming)
                expected = [("draw", count, incoming) for count in (ordinary, separate) if count]
                retained = incoming
                if ordinary and separate:
                    expected = [
                        ("draw", ordinary, incoming),
                        ("enable", True),
                        ("offset", 1.0, -1100000.0),
                        ("draw", separate, (True, 1.0, -1100000.0)),
                        ("offset", 1.0, 1100000.0),
                        ("enable", False),
                    ]
                    retained = (False, 1.0, 1100000.0)
                assert sample.offset_trace == expected, (effect_mode, enabled, ordinary, separate, sample.offset_trace)
                assert sample.offset_state == retained


def verify_instance_culling(sample):
    cull_faces = (0x404, 0x405, 0x408)  # FRONT, BACK, FRONT_AND_BACK
    front_faces = (0x900, 0x901)  # CW, CCW
    scissors = ((False, (13, 17, 21, 25)), (True, (13, 17, 0, 25)))
    lists = ((0, 0), (3, 0), (0, 5), (3, 5))
    for effect, enabled, face, winding, scissor, counts in product(
            (0, 1), (False, True), cull_faces, front_faces, scissors, lists):
        sample.put("2Q", sample.module + 0xe8, *counts)
        incoming = (enabled, face, winding)
        sample.draw(effect, cull=incoming, scissor=scissor)
        expected_cull = (True, face, winding)
        expected_trace = [] if enabled else [("enable", True)]
        expected_draws = [(count, expected_cull, scissor) for count in counts if count]
        case = (effect, incoming, scissor, counts)
        assert sample.cull_trace == expected_trace, (case, sample.cull_trace)
        assert sample.instance_raster == expected_draws, (case, sample.instance_raster)
        assert (sample.cull_state, sample.scissor_state) == (expected_cull, scissor), case


def verify(sample):
    no_stage = (0, 0, [])
    span = Tick(7)
    sample.enable(255)
    assert sample.phase(0, span) == no_stage
    assert sample.phase(1, span, mask=0x4100) == no_stage
    sample.set_ref(0x28, 0)
    assert sample.phase(1, span, new_frame=False) == no_stage
    sample.set_ref(0x28, 1)
    assert sample.phase(1, span) == no_stage
    assert sample.draw(0) == ([], 0)

    first_size, steps = (25, 2) if sample.version == 15 else (13, 4)
    assert sample.phase(2, span._replace(count=1, first_x=80)) == (1, first_size, [])
    assert sample.snapshot() == (0, 1, 1, 0, (1, 0))
    assert sample.phase(3, span, new_frame=False) == no_stage
    sample.enable(0)
    assert sample.phase(3, span) == no_stage
    assert sample.get("i", 0x49eae4) == (3,)
    sample.enable(128)
    assert sample.phase(3, span) == no_stage

    # A replacement world can continue a partial scan. Its age and the tick delta are irrelevant.
    new_world = sample.take(16)
    sample.put("2Q", new_world, sample.bridge, 2)
    sample.set_ref(0x10, new_world)
    sample.put("i", sample.player + 0xd0, 1)
    assert sample.phase(3, span) == no_stage
    for index in range(1, steps):
        assert sample.phase(100 + index, span) == (1, first_size - 1, [])
    assert sample.snapshot() == (steps - 1, 0, 0, 1, (1, 0))
    assert sample.get("i", sample.published) == (80,)

    # Stage 14 handles the cached geometry without waiting for the next tick.
    assert sample.draw(1) == (["init", ("build", 0), "composite"], 0)
    direct_blend = [False, (1, 0x303), True, (True, (1, 0x303))]
    assert sample.blend_trace == direct_blend, sample.blend_trace
    assert sample.draw(2) == (["composite"], 0)
    sample.set_ref(0x18, 0)
    assert sample.draw(0) == ([], 0)
    sample.set_ref(0x18, sample.player)
    sample.set_ref(0x20, 0)
    assert sample.draw(0) == ([], 0)
    sample.set_ref(0x20, 1)
    assert sample.draw(0) == ([("build", 1), 0x70, "composite", 0x60, "composite"], 1)
    assert sample.blend_trace == direct_blend + [(True, (1, 0x303))], sample.blend_trace
    assert sample.draw(0) == ([0x70, "composite", 0x60, "composite"], 1)
    assert sample.draw(1) == ([("build", 0), "composite"], 0)

    # Seed cached counts for both lists. Mask changes made by the separate
    # fullscreen compositor are outside this source-target replay.
    sample.put("2Q", sample.module + 0xe8, 1, 2)
    source = sample.source_framebuffer
    for effect_mode, depth_test, depth_write in product((0, 1), repeat=3):
        sample.draw(effect_mode, depth_write=depth_write, depth_test=depth_test)
        assert sample.draw_depth == [
            ("clear", source, 0x4100, (depth_test, depth_write)),
            ("instances", source, 1, (1, depth_write)),
            ("instances", source, 2, (1, depth_write)),
        ], (effect_mode, depth_test, depth_write, sample.draw_depth)
        assert not sample.depth_trace and sample.depth_state() == (1, depth_write)
    verify_polygon_offset(sample)
    verify_instance_culling(sample)
    sample.put("2Q", sample.module + 0xe8, 0, 0)
    assert sample.postprocess(False, (0x302, 1)) == [True, (1, 0x303), (True, (1, 0x303))]
    assert sample.postprocess(True, (1, 0x303)) == [(True, (1, 0x303))]

    # A missing GUI reads as zero. One accepted stage changes the span and replaces the old list.
    sample.gui = 0
    assert sample.phase(0, Tick(1)) == (1, 1, [])
    assert sample.snapshot()[1:] == (0, 0, 0, (1, 0))
    assert sample.draw(0) == ([], 0)
    assert sample.snapshot()[-1] == (1, 0)

    # A changed scan key resets the cursor and keeps records from the abandoned batches.
    sample.gui = sample.take(4)
    assert sample.phase(0, span) == no_stage
    assert sample.phase(1, span._replace(count=1, first_x=120)) == (1, first_size, [])
    assert sample.phase(2, Tick(1, count=1, first_x=130)) == (1, 1, [])
    assert sample.snapshot()[1:] == (0, 0, 2, (1, 0))
    assert sample.get("i", sample.published) == (120,)
    assert sample.get("i", sample.published + RECORD.size) == (130,)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    for image in parser.parse_args().images:
        data = image.read_bytes()
        verify(LifecycleSample(data))
        verify_bloom(data)
        print(f"{image.parent.name}: block subscriptions, scan continuity, phase 14 depth, instance culling, "
              "polygon offset, composite blend and 16 bloom cases passed")
