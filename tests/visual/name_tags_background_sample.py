"""Replay phase-14 player-tag background routes, layouts and GPU uploads."""

import argparse
import sys
from dataclasses import astuple, dataclass, replace
from itertools import product
import math
from pathlib import Path
import random
import struct
import subprocess
from tempfile import TemporaryDirectory

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R14, UC_X86_REG_R15, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX,
    UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI,
    UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM2, UC_X86_REG_XMM3, UC_X86_REG_XMM6, UC_X86_REG_XMM9,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import Image, Sample, bits, f32
import tests.visual.item_esp_shaders_sample as shaders
from tests.visual.name_tags_sample import Record, Settings, TagSample, WORDS
from tests.visual.player_esp_skeleton_coordinate_sample import restored_shader_sources


IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
OPEN_PLANE = (0, 0, 0, 1)
GPU_VERTICES = (-1, -1, 0, -1, 1, 0, 1, 1, 0, 1, -1, 0)
CPU_VERTICES = (-1, 1, 1, 1, 1, -1, -1, -1)


@dataclass(frozen=True)
class Frame:
    translucent: int = 0
    secondary: int = 1
    gpu: int = 0
    instances: int = 1
    invocations: int = 4
    has_record: int = 1
    partial: float = 0.375
    yaw: float = 31.25
    pitch: float = -12.5
    eye: float = 1.625
    previous_eye: float = 0.875
    perspective: int = 0
    alternate: int = 0
    eye_override: int = 1
    planes: tuple = (OPEN_PLANE,) * 6
    position: tuple = (2.5, -1.75, -7.625)
    previous: tuple = (1.25, -1, -5.5)


def scalar_float(value):
    return struct.unpack("<f", struct.pack("<I", value & 0xffffffff))[0]


class BackgroundSample(TagSample):
    frame = TagSample.memory + 0x6600
    primary = TagSample.module + 0x258
    render = TagSample.memory + 0xc000
    programs = TagSample.memory + 0x8a00
    rectangle = TagSample.memory + 0x8f00
    frustum = TagSample.memory + 0x9000
    view_table = TagSample.memory + 0x9200
    view_block = TagSample.memory + 0x9300
    projection_table = TagSample.memory + 0xa400
    projection_block = TagSample.memory + 0xa500
    host = TagSample.memory + 0xb600
    origin = TagSample.memory + 0xba00

    def __init__(self, image, *, stub_draw_state=True):
        super().__init__(image)
        self.put("Q", self.frame + 8, self.host)
        self.put("Q", self.host, self.host + 0x100)
        self.put("Q", self.host + 0x100, self.host + 0x200)
        self.put("Q", self.host + 0x200, self.host + 0x300)
        self.put("Q", self.host + 0x318, self.memory + 0x80)
        self.put("Q", self.vtable + 0x78, self.memory + 0x90)
        self.put("Q", self.base + 0x4a4e68, self.frustum)
        self.put("Q", self.base + 0x4a4e80, self.rectangle)
        self.put("I", self.rectangle + 8, 13)
        self.put("4Q", self.render + 8, self.view_table, self.view_table + 8, 0, 0)
        self.put("4Q", self.render + 0x38, self.projection_table, self.projection_table + 8, 0, 0)
        self.put("Q", self.view_table, self.view_block)
        self.put("Q", self.projection_table, self.projection_block)
        self.put("Q", self.programs + 0x68, self.programs + 0x300)
        self.put("Q", self.programs + 0x188, self.programs + 0x400)
        self.put("Q", self.programs + 0x198, self.programs + 0x500)
        self.put("2I", self.module + 0x250, 1, 0)
        self.put("I", self.module + 0x28c, 2)
        self.put("I", self.module + 0x2c0, 17)
        dispatch = self.base + 0xa2000
        self.cpu.hook_add(UC_HOOK_CODE, self.observe_dispatch, begin=dispatch, end=dispatch)
        self.stub(self.base + 0x3e690, lambda: self.result(UC_X86_REG_RAX, self.module))
        self.stub(self.base + 0x30e910, lambda: self.result(UC_X86_REG_RAX, self.programs))
        self.stub(self.base + 0xb36d0, self.copy_host)
        self.stub(self.memory + 0x80, lambda: self.record_text(True))
        self.stub(self.memory + 0x90, lambda: self.record_text(False))
        for slot, offset, callback in ((0x48d618, 0xa0, self.draw_cpu), (0x48d670, 0xb0, self.record_gl_matrix),
                                       (0x48d678, 0xc0, self.set_gl_matrix_mode), (0x48d690, 0xd0, lambda: None),
                                       (0x48d698, 0xe0, lambda: None)):
            self.put("Q", self.base + slot, self.memory + offset)
            self.stub(self.memory + offset, callback)
        for rva in (0x30db30, 0x30dd30, 0xd7d00, 0xd7e00, 0xd7eb0, 0xb37b0, 0x30d940, 0x30d970):
            self.stub(self.base + rva, lambda: None)
        if stub_draw_state:
            for rva in (0xe1400, 0xe15a0, 0xe1560, 0xe1600, 0xb0010):
                self.stub(self.base + rva, lambda: None)
        self.stub(self.base + 0x30da70, self.record_matrix)
        self.stub(self.base + 0x30d9f0, self.record_color)
        self.stub(self.base + 0xd7e30, self.draw_gpu)
        self.stub(self.base + 0xd7d40, self.upload_gpu)
        assert image.unpack("12f", 0x46cd30) == GPU_VERTICES
        assert image.unpack("8f", 0x46f2c0) == CPU_VERTICES
        assert image.read(0xd8545, 10) == bytes.fromhex("48b80000010003000200")
        assert image.read(0xafd40, 10) == bytes.fromhex("48b80000010002000000")
        assert image.read(0xafd52, 11) == bytes.fromhex("c78424a800000002000300")

    def copy_host(self):
        destination, = self.registers(UC_X86_REG_RCX)
        self.put("Q", destination, self.host + 0x100)

    def observe_dispatch(self, *_):
        module, render, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RSP)
        assert (module, render) == (self.text_module, self.render)
        assert self.get("Q", stack + 0x28) == (self.primary,)
        self.phase14_dispatches += 1

    def set_gl_matrix_mode(self):
        self.gl_matrix_mode, = self.registers(UC_X86_REG_RCX)

    def record_gl_matrix(self):
        matrix, = self.registers(UC_X86_REG_RCX)
        if self.gl_matrix_mode == 0x1701:
            self.projection_loads.append(self.get("16f", matrix))

    def record_text(self, host):
        stack, word, left = self.registers(UC_X86_REG_RSP, UC_X86_REG_R8, UC_X86_REG_XMM3)
        y, = self.get("f", stack + 0x28)
        assert y == (0 if host else -2)
        if host:
            color, shadow = self.get("I4xB", stack + 0x30)
            assert shadow == 0
        else:
            size, argb = self.get("f4xQ", stack + 0x30)
            assert size == 8
            color, = self.get("I", argb)
            flags = self.get("2B", self.type0 + 0x1299f)
            thickness, = self.get("I", self.type0 + 0x129a8)
            self.font_styles.append((*flags, thickness))
        name = WORDS[(word - self.temporary_text) // 32]
        self.fragments.append((name, scalar_float(left), color))
        if word == self.temporary_text + 3 * 32:
            self.poses.append((int(host), *self.get("16d", self.view_block + 0x80)))

    def record_matrix(self):
        program, uniform, matrix = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)
        if program == self.programs + 0x300:
            assert self.get("i", uniform) == (1,)
            self.background_model = self.get("16d", matrix)

    def record_color(self):
        program, uniform, stack, red, green = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RSP,
                                                            UC_X86_REG_XMM2, UC_X86_REG_XMM3)
        assert program == self.programs + 0x300 and self.get("i", uniform) == (2,)
        self.background_color = (scalar_float(red), scalar_float(green), *self.get("f4xf", stack + 0x28))

    def draw_cpu(self):
        assert tuple(self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9)) == (5, 4, 0x1403, 0)
        self.backgrounds.append((*self.background_model, *self.background_color))

    def draw_gpu(self):
        _, mode, count, kind, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8,
                                                   UC_X86_REG_R9, UC_X86_REG_RSP)
        assert (mode, count, kind) == (4, 6, 0x1403) and self.get("QI", stack + 0x28) == (0, 1)
        self.gpu_draws += 1

    def upload_gpu(self):
        _, target, offset, size, stack = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8,
                                                       UC_X86_REG_R9, UC_X86_REG_RSP)
        assert (target, offset, size) == (0x90d2, 0, 0xb0)
        data, = self.get("Q", stack + 0x28)
        self.input_record = bytes(self.cpu.mem_read(data, size))

    def stage(self, settings, frame, record):
        self.put("iI", self.base + 0x49e208, settings.version, 0 if frame.alternate else 0x7a4eba6d)
        self.put("i", self.config + 0x244, settings.limit)
        for offset, value in ((0x23c, settings.enabled), (0x248, settings.show_invisible),
                              (0x258, settings.legacy_host_text), (0x25a, settings.fixed_scale),
                              (0x25b, settings.show_health), (0x25c, settings.show_distance),
                              (0x260, frame.translucent), (0x261, settings.custom_color),
                              (0x618, settings.exclusions_enabled), (0x624, settings.hide_excluded),
                              (0x695, settings.roster_override), (0x6aa, settings.teammate_override)):
            self.put("B", self.config + offset, value)
        self.stage_record(0, record)
        self.put("6d", self.records + 0x70, *frame.position, *frame.previous)
        self.put("2Q", self.primary, self.records, self.records + (0x100 if frame.has_record else 0))
        self.put("2Q", self.module + 0x270, self.records, self.records + (0x100 if frame.secondary else 0))
        self.put("24f", self.frustum, *(axis for plane in frame.planes for axis in plane))
        self.put("Q", self.module + 0x2d0, frame.instances)
        self.put("I", self.text_module + 0x1b8, frame.invocations)
        self.put("B", self.render + 0x12c, frame.gpu)
        resolved_eye = frame.eye if frame.eye_override else f32(
            f32(frame.previous_eye) + f32(f32(f32(frame.eye) - f32(frame.previous_eye)) * f32(frame.partial)))
        self.put("f", self.render + 0x128, resolved_eye)
        self.put("f", self.frame + 0x58, frame.partial)
        self.put("Q", self.render + 0x28, 1)
        self.put("Q", self.render + 0x58, 1)
        self.put("16d", self.view_block, *IDENTITY)
        self.put("16d", self.projection_block, *IDENTITY)

    def run(self, settings, frame, record):
        self.stage(settings, frame, record)
        self.poses = []
        self.fragments = []
        self.font_styles = []
        self.backgrounds = []
        self.projection_loads = []
        self.gpu_draws = 0
        self.phase14_dispatches = 0
        self.gl_matrix_mode = 0x1700
        stack = self.stack - 8
        self.put("Q", stack + 0x50, self.host + 0x100)
        self.put("i", stack + 0x64, frame.perspective)
        self.put("Q", stack + 0x68, self.config)
        for register, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_RCX, self.config),
                                (UC_X86_REG_RBX, self.frame), (UC_X86_REG_RDI, self.module),
                                (UC_X86_REG_RSI, self.render), (UC_X86_REG_R14, self.origin),
                                (UC_X86_REG_XMM9, bits(frame.yaw)), (UC_X86_REG_XMM6, bits(frame.pitch))):
            self.result(register, value)
        self.cpu.emu_start(self.base + 0xac8b1, self.base + 0xac93e, count=100000)
        assert tuple(self.registers(UC_X86_REG_RIP)) == (self.base + 0xac93e,)
        assert self.phase14_dispatches == int(bool(settings.enabled and frame.secondary))
        invocations, = self.get("I", self.text_module + 0x1b8)
        if self.projection_loads:
            assert len(self.projection_loads) == 1
            assert self.projection_loads[0][14] == scalar_float(bits(0.005))
        return self.gpu_draws, invocations, self.poses, self.backgrounds

    def gpu_record(self, settings, frame, record, effect):
        self.stage(settings, replace(frame, has_record=1), record)
        self.put("i", self.config + 0x6c4, effect)
        self.put("Q", self.stack + 0x28, self.primary)
        self.call(0xaca60, self.module, self.frame, self.render, budget=100000)
        return self.input_record


class BackgroundPublicationSample(BackgroundSample):
    def __init__(self, image):
        super().__init__(image)
        self.input_record = None
        self.upload_count = 0
        self.uniforms = {}
        self.stub(self.base + 0xd3440, lambda: self.result(UC_X86_REG_RAX, self.frustum))
        for rva in (0xd36c0, 0xd3980, 0x30da30, 0x30d9a0):
            self.stub(self.base + rva, lambda: None)
        for slot, address in ((0x4a4e30, self.memory + 0xd000), (0x4a4e38, self.memory + 0xd010)):
            self.put("Q", self.base + slot, address)
            self.stub(address, lambda: None)
        for rva, kind in ((0xad4d0, "I"), (0xad4fc, "f"), (0xad535, "f"), (0xad65c, "f"),
                          (0xad68b, "2f"), (0xad6bd, "2f"), (0xad771, "I"), (0xad7ad, "f"), (0xad82b, "f")):
            address = self.base + rva
            self.cpu.hook_add(UC_HOOK_CODE, self.observe_uniform, kind, begin=address, end=address)

    def observe_uniform(self, _, _address, _size, kind):
        pointer, integer, x, y = self.registers(UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_XMM2, UC_X86_REG_XMM3)
        slot, = self.get("I", pointer)
        if kind == "I":
            self.uniforms[slot] = integer
        elif kind == "f":
            self.uniforms[slot] = scalar_float(x)
        else:
            self.uniforms[slot] = scalar_float(x), scalar_float(y)

    def upload_gpu(self):
        super().upload_gpu()
        self.upload_count += 1

    def stage(self, settings, frame, record):
        count, = self.get("Q", self.module + 0x2d0)
        super().stage(settings, replace(frame, instances=count), record)

    def publish(self, pending):
        self.uniforms.clear()
        self.put("B", self.module + 0x28b, pending)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module),
                                (UC_X86_REG_RDX, self.frame), (UC_X86_REG_R8, self.render)):
            self.result(register, value)
        self.cpu.emu_start(self.base + 0xac070, self.base + 0xac0fc, count=100000)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + 0xac0fc
        assert self.get("B", self.module + 0x28b) == (0,)

    def compute(self, frame):
        self.uniforms.clear()
        for register, value in ((UC_X86_REG_RSP, self.stack - 8), (UC_X86_REG_RBX, self.frame),
                                (UC_X86_REG_RDI, self.module), (UC_X86_REG_RSI, self.render),
                                (UC_X86_REG_XMM9, bits(frame.yaw)), (UC_X86_REG_XMM6, bits(frame.pitch))):
            self.result(register, value)
        self.cpu.emu_start(self.base + 0xac783, self.base + 0xac7e5, count=100000)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + 0xac7e5


class BackgroundDrawStateSample(BackgroundSample):
    state = BackgroundSample.render + 0x130

    def __init__(self, image):
        super().__init__(image, stub_draw_state=False)
        self.blend_calls = []
        # Execute the original state-cache and indexed SSBO wrappers, stopping at the GL API.
        for offset, slot in enumerate((0x48d620, 0x48d600, 0x48d5a0, 0x48d5f8, 0x48d590, 0x48d6b8,
                                       0x4a4e40)):
            address = self.memory + 0xd000 + offset * 0x10
            self.put("Q", self.base + slot, address)
            self.stub(address, self.bind_storage if slot == 0x4a4e40 else lambda slot=slot: self.record_blend(slot))
        self.put("9I", self.module + 0x28c, *range(100, 109))

    def record_blend(self, slot):
        first, second = self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX)
        if slot == 0x48d5a0:
            self.blend_calls.append(("factors", first, second))
        elif first == 0xBE2 and slot in (0x48d620, 0x48d600):
            self.blend_calls.append(("enable" if slot == 0x48d620 else "disable", first))

    def bind_storage(self):
        self.storage_binds.append(tuple(self.registers(UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)))

    def draw_cpu(self):
        super().draw_cpu()
        self.capture_state()

    def draw_gpu(self):
        super().draw_gpu()
        self.capture_state()
        self.gpu_alpha_test = (*self.get("I", self.state + 0x3c), *self.get("I4xf", self.state + 0x74))
        self.gpu_blend_calls = self.blend_calls.copy()

    def capture_state(self):
        self.draw_states.append((self.get("3I", self.state + 0x44), self.get("2I", self.state + 0x58),
                                 self.get("B", self.state + 0x70), self.get("I", self.state + 0x3c)))

    def replay(self, start, end, *registers):
        self.result(UC_X86_REG_RSP, self.stack - 8)
        for register, value in registers:
            self.result(register, value)
        self.cpu.emu_start(self.base + start, self.base + end, count=100000)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == self.base + end

    def phase_entry(self, alpha_enabled):
        self.put("11I", self.state + 0x2c, 0, 0, 0, 0, alpha_enabled, 0, 1, 0, 0, 0, 0)
        self.put("2I", self.state + 0x58, 1, 0)
        self.put("B", self.state + 0x70, 0)
        self.put("3I", self.state + 0x74, 0, 0, 0)
        self.put("I", self.state + 0x84, 0)
        self.replay(0xac6f5, 0xac77e, (UC_X86_REG_RSI, self.render))
        assert self.get("3I", self.state + 0x44) == (0, 1, 1)  # Blend, depth test, cull.
        assert self.get("2I", self.state + 0x58) == (0x302, 0x303)
        assert self.get("B", self.state + 0x70) == (1,)
        if self.image_version < 37:
            assert self.get("I4xf", self.state + 0x74) == (0x206, f32(0.1))
        else:
            assert self.get("I4xf", self.state + 0x74) == (0, 0)


def check_draw_state(sample):
    settings = Settings(version=sample.image_version, legacy_host_text=0, custom_color=0)
    source_alpha = (0x302, 0x303)
    predecessor = (
        (None, 0, source_alpha),
        ((0xae33a, 0xae362, (UC_X86_REG_RBX, sample.state)), 1, source_alpha),  # Direct skeleton.
        ((0x87948, 0x87970, (UC_X86_REG_R14, sample.state)), 1, (1, 0x303)),  # Model composite.
    )
    for gpu, translucent, (sequence, blend, factors) in product(range(2), range(2), predecessor):
        sample.phase_entry(alpha_enabled=translucent)
        if sample.image_version > 36:
            sample.put("I4xf", sample.state + 0x74, 0x200, 0.375)
        alpha_comparison = sample.get("I4xf", sample.state + 0x74)
        if sequence:
            sample.replay(*sequence)
        sample.draw_states, sample.storage_binds = [], []
        sample.blend_calls.clear()
        sample.run(settings, Frame(gpu=gpu, translucent=translucent), Record())
        if gpu:
            assert sample.gpu_alpha_test == (translucent, *alpha_comparison)
            expected_calls = []
            if translucent and not blend:
                expected_calls.append(("enable", 0xBE2))
            if translucent and factors != source_alpha:
                expected_calls.append(("factors", *source_alpha))
            assert sample.gpu_blend_calls == expected_calls, (translucent, blend, factors, sample.gpu_blend_calls)
        if gpu and translucent:
            blend, factors = 1, source_alpha
        expected_flags = (blend if gpu else 1, 1, int(not gpu))
        assert sample.draw_states == [(expected_flags, factors, (1,), (translucent,))], sample.draw_states
        expected_binds = [(0x90d2, i, 100 + i) for i in range(1, 9)] if gpu else []
        assert sample.storage_binds == expected_binds
    return 4 * len(predecessor)


def check_player_box_cull(sample):
    cull_face = sample.memory + 0xd080
    calls = []
    sample.put("Q", sample.base + 0x48d5d8, cull_face)
    sample.stub(cull_face, lambda: calls.extend(sample.registers(UC_X86_REG_RCX)))
    sample.stub(sample.base + 0xaef70, lambda: None)
    sample.put("2Q", sample.primary, sample.records, sample.records)
    for gpu in (0, 1):
        sample.put("B", sample.render + 0x12c, gpu)
        sample.replay(0xadaf4, 0xadb22, (UC_X86_REG_RSI, sample.render), (UC_X86_REG_R14, sample.module))
    assert calls == [0x404, 0x405] * 2  # Front during box geometry, then back for subsequent overlays.
    return 2


class CpuBackgroundSequenceSample(BackgroundDrawStateSample):
    def stage(self, settings, frame, record):
        super().stage(settings, frame, record)
        for index in (1, 2):
            self.stage_record(index, record)
            self.put("6d", self.records + index * 0x100 + 0x70, *frame.position, *frame.previous)
        self.put("Q", self.primary + 8, self.records + 0x300)
        empty_text = self.temporary_text + 0x200
        self.put("B", empty_text, 0)
        self.put("Q", self.words + 0x60 + 3 * 8, empty_text)
        self.put("B", self.type0 + 0x12898, 1)

    def draw_cpu(self):
        super().draw_cpu()
        # For the empty record, execute the original immediate-font entry through its early return.
        font_draw = self.base + 0x143d0 if len(self.backgrounds) == 2 else self.memory + 0x90
        self.put("Q", self.vtable + 0x78, font_draw)

    def record_text(self, host):
        super().record_text(host)
        assert not host
        assert self.get("2I", self.state + 0x58) == (0x302, 0x303)
        # Model the nonempty glyph draw's state update, checked by check_immediate_draw_state.
        self.put("2I", self.state + 0x58, 1, 0x303)


def check_cpu_background_sequence(image):
    sample = CpuBackgroundSequenceSample(image)
    settings = Settings(version=sample.image_version, legacy_host_text=0, custom_color=0,
                        show_health=0, show_distance=0)
    sample.phase_entry(alpha_enabled=0)
    sample.draw_states, sample.storage_binds = [], []
    sample.run(settings, Frame(gpu=0, translucent=1), Record(has_score=0))
    assert len(sample.fragments) == 2
    assert sample.draw_states == [((1, 1, 1), (source, 0x303), (1,), (0,)) for source in (0x302, 1, 0x302)]
    return len(sample.draw_states)


def check_immediate_draw_state(image):
    sample = Sample(image)
    render, glyphs = sample.memory + 0x5800, sample.memory + 0x6000
    state = render + 0x130
    calls = []

    def record(name, *registers):
        return lambda: calls.append((name, *sample.registers(*registers)))

    for rva, name in ((0xd82d0, "enable"), (0xd82e0, "disable"), (0xdb660, "texture")):
        sample.stub(sample.base + rva, record(name, UC_X86_REG_RDX))
    for rva, offset, name in ((0x48d5a0, 0x100, "blend"), (0x48d618, 0x110, "draw")):
        target = sample.memory + offset
        sample.put("Q", sample.base + rva, target)
        sample.stub(target, record(name, UC_X86_REG_RCX, UC_X86_REG_RDX))
    sample.put("I", state + 0x3c, 1)  # Enter with fixed-function alpha enabled.
    sample.put("3I", glyphs + 0x1c, 17, 3, 6)
    for register, value in ((UC_X86_REG_RSP, sample.stack - 8), (UC_X86_REG_RBX, render),
                            (UC_X86_REG_R14, state), (UC_X86_REG_R15, glyphs), (UC_X86_REG_RBP, 3)):
        sample.result(register, value)
    sample.cpu.emu_start(sample.base + 0x15568, sample.base + 0x15630, count=1000)
    assert sample.cpu.reg_read(UC_X86_REG_RIP) == sample.base + 0x15630
    expected = [("enable", 0xb44), ("enable", 0xbe2), ("blend", 1, 0x303)]
    if image.unpack("i", 0x49e208)[0] <= 36:
        expected += [("enable", 0xde1), ("disable", 0xbc0)]
    assert calls == [*expected, ("texture", 17), ("draw", 4, 6)], calls
    return 1


class ImmediateTextSequenceSample(BackgroundDrawStateSample):
    def __init__(self, image):
        super().__init__(image)
        self.custom_entry = self.memory + 0x98
        for address, callback in ((self.custom_entry, self.enter_custom_text),
                                  (self.base + 0x155bb, self.exit_custom_text)):
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def stage(self, settings, frame, record):
        super().stage(settings, frame, record)
        for index in (1, 2):
            self.stage_record(index, replace(record, ready=int(index == 1)))
            self.put("6d", self.records + index * 0x100 + 0x70, *frame.position, *frame.previous)
        self.put("Q", self.primary + 8, self.records + 0x300)
        self.put("Q", self.vtable + 0x78, self.custom_entry)
        self.put("B", self.type0 + 0x12898, 1)
        if self.empty_middle:
            empty_text = self.temporary_text + 0x200
            self.put("B", empty_text, 0)
            self.put("Q", self.words + 0x60 + 3 * 8, empty_text)

    def record_font_state(self, route):
        self.capture_state()
        self.font_states.append((route, self.draw_states.pop()))

    def record_text(self, host):
        assert host
        self.record_font_state("host")

    def enter_custom_text(self, *_):
        self.record_font_state("custom entry")
        text, = self.registers(UC_X86_REG_R8)
        if self.get("B", text) == (0,):
            self.result(UC_X86_REG_RIP, self.base + 0x143d0)
            return
        self.saved_r14, = self.registers(UC_X86_REG_R14)
        self.result(UC_X86_REG_R14, self.state)
        # Run the original draw-state setup. The separate draw check covers the subsequent GL submission.
        self.result(UC_X86_REG_RIP, self.base + 0x15568)

    def exit_custom_text(self, *_):
        self.record_font_state("custom draw")
        stack, = self.registers(UC_X86_REG_RSP)
        self.result(UC_X86_REG_R14, self.saved_r14)
        self.result(UC_X86_REG_RSP, stack + 8)
        self.result(UC_X86_REG_RIP, self.get("Q", stack)[0])


def check_immediate_text_sequence(image):
    sample = ImmediateTextSequenceSample(image)
    settings = Settings(version=sample.image_version, legacy_host_text=0, custom_color=0,
                        show_health=0, show_distance=0)

    def host(cull, source):
        return "host", ((0, 1, cull), (source, 0x303), (1,), (1,))

    def custom(cull):
        return "custom entry", ((1, 1, cull), (0x302, 0x303), (1,), (0,))

    draw = "custom draw", ((1, 1, 1), (1, 0x303), (1,), (0,))
    routes = ((0, 0), (1, 0), (1, 1))
    for (gpu, instances), translucent, empty in product(routes, range(2), (False, True)):
        sample.phase_entry(alpha_enabled=0)
        sample.replay(0x87948, 0x87970, (UC_X86_REG_R14, sample.state))
        sample.font_states, sample.draw_states, sample.storage_binds = [], [], []
        sample.empty_middle = empty
        sample.run(settings, Frame(gpu=gpu, instances=instances, translucent=translucent),
                   Record(ready=0, has_score=0))
        cull = int(not instances)
        if sample.image_version < 37:
            expected = [host(cull, 0x302 if instances and translucent else 1), custom(cull)]
            if not empty:
                expected.append(draw)
            expected.append(host(cull if empty else 1, 0x302 if empty else 1))
        else:
            expected = [custom(cull), draw, custom(1)]
            if not empty:
                expected.append(draw)
            expected.extend((custom(1), draw))
        assert sample.font_states == expected, (gpu, instances, translucent, empty, sample.font_states, expected)
        # The native wrapper does not undo the final host disable or the custom factors.
        final_blend, final_factors = expected[-1][1][0][0], expected[-1][1][1]
        assert sample.get("I", sample.state + 0x44) == (final_blend,)
        assert sample.get("2I", sample.state + 0x58) == final_factors
    return len(routes) * 4


def check_empty_phase14_blend(sample):
    settings = Settings(version=sample.image_version, legacy_host_text=1, custom_color=0)
    counts = (3, 4)  # Before and after the CPU warmup.
    finished = 0
    for gpu, instances, translucent, count, secondary in product(range(2), range(2), range(2), counts, range(2)):
        sample.phase_entry(alpha_enabled=0)
        sample.put("2I", sample.state + 0x58, 1, 0x303)
        sample.blend_calls.clear()
        sample.draw_states, sample.storage_binds = [], []
        sample.run(settings, Frame(gpu=gpu, instances=instances, translucent=translucent, invocations=count,
                                   secondary=secondary, has_record=0), Record())
        gpu_translucent = secondary and gpu and instances and translucent
        cpu_warmed = secondary and count == 4 and (not gpu or sample.image_version < 37)
        expected = [("enable", 0xbe2)] if gpu_translucent or cpu_warmed else []
        factors = (0x302, 0x303) if gpu_translucent else (1, 0x303)
        if gpu_translucent:
            expected.append(("factors", *factors))
        assert sample.blend_calls == expected, (gpu, instances, translucent, count, secondary, sample.blend_calls)
        assert sample.get("I", sample.state + 0x44) == (int(bool(expected)),)
        assert sample.get("2I", sample.state + 0x58) == factors
        finished += 1
    return finished


class Phase14DepthSample(BackgroundDrawStateSample):
    def __init__(self, image):
        super().__init__(image)
        self.depth_events = []
        for rva, event in ((0xac75a, "player test"), (0xac764, "player mask"),
                           (0xa2072, "tag test"), (0xa207c, "tag mask"),
                           (0xa2089, "GPU entry"), (0xa2106, "CPU entry"),
                           (0xa2116, "exit test"), (0xa2120, "exit mask"), (0xa2125, "tag exit")):
            address = self.base + rva
            self.cpu.hook_add(UC_HOOK_CODE, self.capture_depth, user_data=event, begin=address, end=address)
        compare = self.memory + 0xd090
        self.put("Q", self.base + 0x48d5f0, compare)
        self.stub(compare, lambda: self.note_depth("glDepthFunc"))

    def depth(self):
        return (*self.get("I", self.state + 0x48), *self.get("B", self.state + 0x70),
                *self.get("I", self.state + 0x68))

    def seed_depth(self, test, mask, compare):
        self.put("I", self.state + 0x48, test)
        self.put("B", self.state + 0x70, mask)
        self.put("I", self.state + 0x68, compare)
        self.depth_events.clear()

    def note_depth(self, event):
        self.depth_events.append((event, self.depth()))

    def capture_depth(self, _cpu, _address, _size, event):
        self.note_depth(event)

    def record_blend(self, slot):
        super().record_blend(slot)
        value, = self.registers(UC_X86_REG_RCX)
        if slot == 0x48d5f8:
            assert value & 0xff == self.depth()[1]
            self.note_depth("glDepthMask")
        elif value == 0xb71 and slot in (0x48d620, 0x48d600):
            assert self.depth()[0] == (slot == 0x48d620)
            self.note_depth("glEnable" if slot == 0x48d620 else "glDisable")

    def draw_cpu(self):
        super().draw_cpu()
        self.note_depth("CPU draw")

    def draw_gpu(self):
        super().draw_gpu()
        self.note_depth("GPU draw")

    def record_text(self, host):
        super().record_text(host)
        self.note_depth("host font" if host else "custom font")


def check_phase14_depth_routes(sample):
    base = Settings(version=sample.image_version, custom_color=0, show_health=0, show_distance=0)
    legacy = sample.image_version < 37
    seeds = tuple(product(range(2), range(2), (0x200, 0x201, 0x207)))  # NEVER, LESS, ALWAYS
    count = 0
    for enabled, secondary, gpu, instances, primary, warm, force_host, ready, visible in product(range(2), repeat=9):
        settings = replace(base, enabled=enabled, legacy_host_text=force_host)
        frame = Frame(secondary=secondary, gpu=gpu, instances=instances, invocations=3 + warm, has_record=primary)
        record = Record(ready=ready, invisible=1 - visible, has_score=0)
        cpu = not gpu or (legacy and force_host) or (primary and not ready)
        visible_cpu = cpu and primary and warm and visible
        font = "host font" if legacy and (force_host or not ready) else "custom font"
        for test, mask, compare in seeds:
            sample.phase_entry(alpha_enabled=0)
            sample.draw_states, sample.storage_binds = [], []
            sample.blend_calls.clear()
            sample.seed_depth(test, mask, compare)
            sample.run(settings, frame, record)
            incoming = (test, mask, compare)
            on = (1, 1, compare)
            expected = []
            if enabled and secondary:
                expected.append(("tag test", incoming))
                if not test:
                    expected.append(("glEnable", (1, mask, compare)))
                expected.append(("tag mask", (1, mask, compare)))
                if not mask:
                    expected.append(("glDepthMask", on))
                if gpu:
                    expected.append(("GPU entry", on))
                    if instances:
                        expected.append(("GPU draw", on))
                if cpu:
                    expected.append(("CPU entry", on))
                    if visible_cpu:
                        if not gpu:
                            expected.append(("CPU draw", on))
                        expected.append((font, on))
                expected.extend((event, on) for event in ("exit test", "exit mask", "tag exit"))
            label = (settings, frame, record, incoming)
            assert sample.depth_events == expected, (label, sample.depth_events, expected)
            assert sample.depth() == (on if enabled and secondary else incoming), label
            count += 1
    return count


def check_phase14_player_depth_gate(sample):
    frame_roles = (0x18, 0x10, 0x28, 0x20)  # Player, world, settings, view.
    render_roles = (0x50, 0x60, 0x70)  # Renderer, render manager, font.
    available = sample.memory + 0xe000
    sample.stub(sample.base + 0xa010, lambda: sample.result(UC_X86_REG_XMM0, bits(31.25)))
    sample.stub(sample.base + 0x3e5f0, lambda: sample.result(UC_X86_REG_RAX, sample.config))

    def unavailable():
        result, = sample.registers(UC_X86_REG_RCX)
        sample.put("2Q", result, 0, 0)

    for index, slot in enumerate((0x110, 0x118, 0x120)):
        getter = sample.memory + 0xd100 + index * 0x10
        sample.put("Q", sample.host + 0x300 + slot, getter)
        sample.stub(getter, unavailable)
    for rva in (0xac9a6, 0xaca1f):
        address = sample.base + rva
        sample.cpu.hook_add(UC_HOOK_CODE, lambda cpu, *_: cpu.emu_stop(), begin=address, end=address)

    skipped = (*frame_roles, *render_roles)
    for missing, test, mask in product((None, *skipped), range(2), range(2)):
        for index, offset in enumerate(frame_roles):
            ref = sample.frame + 0x100 + index * 0x10
            sample.put("Q", sample.frame + offset, ref)
            sample.put("Q", ref, 0 if missing == offset else available)
        for offset in render_roles:
            sample.put("2Q", sample.host + 0x100 + offset, 0 if missing == offset else available, 0)
        sample.put("11I", sample.state + 0x2c, *([0] * 11))
        sample.put("2I", sample.state + 0x58, 1, 0)
        sample.seed_depth(test, mask, 0x200)
        for register, value in ((UC_X86_REG_RSP, sample.stack - 8), (UC_X86_REG_RBX, sample.frame),
                                (UC_X86_REG_R14, sample.origin), (UC_X86_REG_RSI, sample.render),
                                (UC_X86_REG_RDI, sample.module)):
            sample.result(register, value)
        end = 0xac77e
        sample.cpu.emu_start(sample.base + 0xac2f1, sample.base + end, count=10000)
        destination, = sample.registers(UC_X86_REG_RIP)
        incoming = (test, mask, 0x200)
        if missing is not None:
            end = 0xaca1f if missing in frame_roles[:3] else 0xac9a6
            assert not sample.depth_events and sample.depth() == incoming, (missing, incoming, sample.depth_events)
        else:
            expected = [("player test", incoming)]
            if not test:
                expected.append(("glEnable", (1, mask, 0x200)))
            expected.append(("player mask", (1, mask, 0x200)))
            if not mask:
                expected.append(("glDepthMask", (1, 1, 0x200)))
            assert sample.depth_events == expected and sample.depth() == (1, 1, 0x200), sample.depth_events
        assert destination == sample.base + end, (missing, destination)
    return 4 * (1 + len(skipped))


def check_phase14_depth_after_composite(sample):
    settings = Settings(version=sample.image_version, custom_color=0)
    for enabled, secondary in product(range(2), repeat=2):
        sample.phase_entry(alpha_enabled=0)
        sample.seed_depth(1, 1, 0x201)
        sample.replay(0xd2817, 0xd2838, (UC_X86_REG_RSI, sample.render))
        sample.replay(0xd2903, 0xd290d, (UC_X86_REG_RBX, sample.state))
        assert sample.depth_events == [("glDisable", (0, 1, 0x201)), ("glDepthMask", (0, 0, 0x201)),
                                       ("glDepthMask", (0, 1, 0x201))]
        sample.depth_events.clear()
        sample.draw_states, sample.storage_binds = [], []
        sample.run(replace(settings, enabled=enabled),
                   Frame(secondary=secondary, gpu=1, has_record=0, instances=0), Record())
        assert [event for event, _ in sample.depth_events if event.startswith("gl")] == (
            ["glEnable"] if enabled and secondary else [])
        assert sample.depth() == (int(enabled and secondary), 1, 0x201)
    return 4


def check_phase14_depth_reassertion(sample):
    compare = 0x207
    for test, mask in product(range(2), repeat=2):
        # Supply the state left by a returning draw leaf and run the native epilogue.
        sample.seed_depth(test, mask, compare)
        sample.replay(0xa210b, 0xa212c, (UC_X86_REG_R14, sample.state))
        expected = [("exit test", (test, mask, compare))]
        if not test:
            expected.append(("glEnable", (1, mask, compare)))
        expected.append(("exit mask", (1, mask, compare)))
        if not mask:
            expected.append(("glDepthMask", (1, 1, compare)))
        expected.append(("tag exit", (1, 1, compare)))
        assert sample.depth_events == expected and sample.depth() == (1, 1, compare), sample.depth_events
    return 4


def check_publication_lifecycle(sample):
    frame = Frame(gpu=1)
    settings = Settings(version=sample.image_version, limit=7, custom_color=0)
    unready = Record(ready=0)
    sample.stage(settings, frame, unready)
    sample.put("2f", sample.frame + 0x5c, 1.625, -1)
    sample.publish(1)
    published = sample.input_record
    assert sample.uniforms == {51: settings.version, 38: 1.625, 39: 1.625}
    assert sample.get("Q", sample.module + 0x2d0) == (1,)
    assert struct.unpack_from("<3f", published, 0x30) == frame.position
    assert struct.unpack_from("<3f", published, 0x40) == frame.previous
    half_width, half_height = struct.unpack_from("<2f", published, 0x88)
    assert half_width == 52.5 and half_height > 1
    assert struct.unpack_from("<I", published, 0xa8) == (1,)

    sample.compute(frame)
    assert sample.uniforms == {35: frame.partial, 40: (frame.yaw,) * 2, 41: (frame.pitch,) * 2,
                               46: 1, 49: 49, 52: 1}
    updated = replace(settings, limit=50000, fixed_scale=0, show_health=0, show_distance=0)
    next_frame = replace(frame, translucent=1, position=(11, 12, 13), previous=(2, 3, 4),
                         partial=0.75, yaw=-63, pitch=9.5)
    sample.stage(updated, next_frame, Record())
    sample.put("2f", sample.frame + 0x5c, 6, 7)
    sample.publish(0)
    assert not sample.uniforms
    sample.compute(next_frame)
    live = {35: 0.75, 40: (-63, -63), 41: (9.5, 9.5), 46: 1, 49: -1794967296, 52: 0.5}
    assert sample.uniforms == live
    assert (sample.upload_count, sample.input_record) == (1, published)

    disabled = replace(updated, enabled=0)
    assert sample.run(disabled, next_frame, Record())[:2] == (0, 4)
    sample.compute(next_frame)
    live[46] = 0
    del live[52]
    assert sample.uniforms == live
    updated = replace(updated, limit=0)
    assert sample.run(updated, replace(next_frame, secondary=0), Record())[:2] == (0, 4)
    assert sample.run(updated, replace(next_frame, has_record=0), Record())[:2] == (1, 4)
    draws, invocations, poses, backgrounds = sample.run(updated, next_frame, unready)
    assert (draws, invocations, len(poses), len(backgrounds)) == (1, 5, 1, 0)
    assert poses[0][0] == (settings.version < 37)
    assert (sample.upload_count, sample.input_record) == (1, published)

    sample.stage(disabled, next_frame, unready)
    sample.publish(1)
    assert sample.uniforms == {51: settings.version, 38: 6, 39: 7}
    assert struct.unpack_from("<2f", sample.input_record, 0x88) == (0, half_height)
    assert struct.unpack_from("<3f", sample.input_record, 0x30) == next_frame.position
    assert struct.unpack_from("<3f", sample.input_record, 0x40) == next_frame.previous
    assert struct.unpack_from("<I", sample.input_record, 0xa8) == (0,)
    assert sample.run(updated, next_frame, Record())[:2] == (1, 4)
    assert sample.upload_count == 2


def inputs():
    base = Settings(custom_color=0)
    record = Record(squared_distance=36, squared_range=2.25)
    for enabled, secondary, gpu, instances, present, ready in product(range(2), repeat=6):
        yield replace(base, enabled=enabled), Frame(secondary=secondary, gpu=gpu, instances=instances,
                                                    has_record=present), replace(record, ready=ready)
    for version, legacy, ready, translucent, alternate, invocations in product(
            (15, 16, 17, 25, 26, 36, 37, 54), range(2), range(2), range(2), range(2), (3, 4)):
        yield replace(base, version=version, legacy_host_text=legacy), Frame(
            perspective=2, translucent=translucent, alternate=alternate, invocations=invocations), replace(record, ready=ready)
    for version, legacy, ready, instances in product((15, 54), range(2), range(2), range(2)):
        yield replace(base, version=version, legacy_host_text=legacy), Frame(
            gpu=1, instances=instances, eye_override=0), replace(record, ready=ready)
    for health, distance, score, fixed, sneak, scoreboard in product(range(2), repeat=6):
        yield replace(base, show_health=health, show_distance=distance, fixed_scale=fixed), Frame(), replace(
            record, has_score=score, sneaking=sneak, scoreboard=scoreboard)
    for invisible, excluded, show_invisible, ex_enabled, hide_excluded in product(range(2), repeat=5):
        yield replace(base, show_invisible=show_invisible, exclusions_enabled=ex_enabled,
                      hide_excluded=hide_excluded), Frame(), replace(record, invisible=invisible, excluded=excluded)
    for limit in (0, 5, -5, 46340, 46341, 65536, 65537, -(1 << 31), (1 << 31) - 1):
        for squared in (-1.0, 0.0, 24.99999, 25.0, 25.00001):
            yield replace(base, limit=limit), Frame(), replace(record, squared_range=squared)
    for offset in (-3, -2, -1.99999, 0, 2, 3):
        yield base, Frame(planes=((0, 1, 0, offset), *Frame().planes[1:])), record
    for invocations in (0, 1, 2, 0x7fffffff, 0x80000000, 0xffffffff):
        yield base, Frame(invocations=invocations), record
    for distance in (7.49999, 7.5, 7.50001, 9.99999, 10, 10.00001, 19.99999, 20, 20.00001):
        yield replace(base, limit=5, fixed_scale=0), Frame(eye=0, previous_eye=0, position=(distance, 0, 0),
                                                          previous=(distance, 0, 0)), replace(
            record, sneaking=0, squared_distance=distance * distance)
    rng = random.Random(0xa0e90)
    for _ in range(64):
        yield replace(base, fixed_scale=0), Frame(
            position=tuple(rng.uniform(-32, 32) for _ in range(3)),
            previous=tuple(rng.uniform(-32, 32) for _ in range(3)), partial=rng.random(),
            yaw=rng.uniform(-180, 180), pitch=rng.uniform(-90, 90)), replace(
            record, widths=tuple(rng.uniform(0, 96) for _ in range(7)))


def trace_input(settings, frame, record):
    config = astuple(settings)[:10]
    display, _, _, _, health, score, distance = record.widths
    values = (*config, *astuple(frame)[:14], *(axis for plane in frame.planes for axis in plane),
              record.ready, record.sneaking, record.scoreboard, record.excluded, record.invisible,
              record.squared_distance, record.squared_range, record.height, record.has_score,
              display, health, score, distance, *frame.position, *frame.previous)
    return " ".join(map(str, values))


def require_close(actual, expected, *, tolerance=1e-11):
    assert len(actual) == len(expected)
    for index, (left, right) in enumerate(zip(actual, expected, strict=True)):
        assert math.isclose(left, right, rel_tol=tolerance, abs_tol=tolerance), (index, left, right)


def check_cpu_fragments(sample):
    record = Record(squared_distance=36, squared_range=2.25)
    for version, host in ((15, 1), (54, 0)):
        base = Settings(version=version, legacy_host_text=host, custom_color=0)
        sample.run(base, Frame(), record)
        assert sample.fragments == [(b"HP", -50.5, 0xff996600), (b"Score", -43.5, 0xffffcd00),
                                    (b"LeadAVTail", -20.3125, 0xffffffff), (b"meters", 20.125, 0xffff0000)]
        custom = replace(base, show_distance=0, show_health=0, custom_color=1)
        for roster, team, association, color in ((1, 1, 1, 0xffbf0f42), (0, 1, 1, 0xff44d35f),
                                                  (0, 0, 1, 0xff5f3f7f), (0, 0, 0, 0xff1f4cdf)):
            sample.run(custom, Frame(), replace(record, roster=roster, teammate=team, associated=association))
            assert sample.fragments == [(b"Lead", -19.5, 0xffffffff), (b"AV", -2.5625, color),
                                        (b"Tail", 8.1875, 0xffffffff)]


def check_inherited_shadow(sample):
    settings = Settings(version=sample.image_version, legacy_host_text=0, custom_color=0)
    frame = Frame(gpu=0)
    record = Record()
    cases = list(product(range(2), repeat=2))
    for coverage, shadow in cases:
        sample.put("2B", sample.type0 + 0x1299f, coverage, shadow)
        sample.put("f", sample.type0 + 0x129a8, 0.48)
        sample.run(settings, frame, record)
        assert sample.font_styles == [(1, shadow, bits(0.15))] * 4, sample.font_styles
        assert sample.get("2B", sample.type0 + 0x1299f) == (1, shadow)
        assert sample.get("I", sample.type0 + 0x129a8) == (0,)
    return len(cases)


def gpu_trace_input(settings, frame, packed):
    range_squared = (settings.limit * settings.limit) & 0xffffffff
    if range_squared >= 0x80000000:
        range_squared -= 0x100000000
    values = (settings.version, settings.enabled, range_squared, frame.partial, frame.yaw, frame.pitch,
              frame.eye, frame.previous_eye, 0.5 if frame.translucent else 1,
              *(axis for plane in frame.planes for axis in plane), *struct.unpack("<44I", packed))
    return " ".join(map(str, values))


def check_gpu(executable, image, sample, cases, outputs, packed_records):
    shaders.PROGRAMS = {
        0x32612b: (b"gl_Position=projection*modelView*vec4(vertex,0,1)", b"color=fragColor"),
        0x3549e0: (b"espType==3", b"n.z+=.0051"),
        0x36cc29: (b"tagEnabled", b"tagAlpha", b"tagRange"),
    }
    shaders.UNIFORMS = {}
    programs = shaders.capture(image)
    payload, expected = [], []
    for case, output, packed in zip(cases, outputs, packed_records, strict=True):
        settings, frame, _ = case
        payload.append(gpu_trace_input(settings, frame, packed))
        model = output[44 if output[6] else 7:]
        expected.append(model if model[0] else (*model, 0, 0, 0, 0))

    # Shift one world-space plane across the published-eye-adjusted point.
    settings = Settings(version=54, limit=0, custom_color=0)
    record = Record()
    for world_offset in (1, 0):
        frame = Frame(gpu=1, planes=((0, 1, 0, world_offset), *Frame().planes[1:]))
        packed = sample.gpu_record(settings, frame, record, effect=0)
        payload.append(gpu_trace_input(settings, frame, packed))

    with TemporaryDirectory(prefix="opendrip-player-tag-") as directory:
        sources = {
            "original.comp": programs[0x36cc29][0],
            "original.vert": programs[0x3549e0][0],
            "restored.vert": restored_shader_sources()["skeleton_vertex"].encode(),
        }
        for name, shader in sources.items():
            Path(directory, name).write_bytes(shader)
        result = subprocess.run([executable.resolve(), *sources], cwd=directory, text=True, capture_output=True,
                                input="\n".join(payload) + "\n")
    if result.returncode == 77:
        print("GPU trace skipped because the WGL context cannot run the captured compute and vertex shaders")
        return 77
    if result.returncode:
        raise RuntimeError(result.stderr or f"WGL GPU matrix trace exited {result.returncode}")
    actual = [tuple(map(float, line.split())) for line in result.stdout.splitlines()]
    captured, restored = actual[::2], actual[1::2]
    assert len(captured) == len(restored) == len(payload)
    for index, (original, runtime, model) in enumerate(zip(captured[:len(cases)], restored[:len(cases)],
                                                           expected, strict=True)):
        try:
            require_close(original, model, tolerance=1e-5)
            require_close(runtime, original, tolerance=1e-5)
        except AssertionError as error:
            raise AssertionError((index, cases[index], original, runtime, model)) from error
    assert [value[0] for value in captured[len(cases):]] == [1, 0]
    for original, runtime in zip(captured[len(cases):], restored[len(cases):], strict=True):
        require_close(runtime, original, tolerance=1e-5)
    print(f"{len(cases)} restored compute results match the capture, including "
          f"{sum(value[0] for value in captured[:len(cases)]):g} GPU quads, two published-eye frustum checks, and "
          "indexed quad clip coordinates and colors")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--gpu-trace", type=Path)
    args = parser.parse_args()
    cases = list(inputs())
    trace = subprocess.run([args.executable.resolve()], text=True, check=True, capture_output=True,
                           input="\n".join(trace_input(*case) for case in cases) + "\n")
    outputs = [tuple(map(float, line.split())) for line in trace.stdout.splitlines()]
    status = 0
    for path in args.images:
        image = Image(path)
        check_publication_lifecycle(BackgroundPublicationSample(image))
        draw_state = BackgroundDrawStateSample(image)
        state_cases = (check_draw_state(draw_state) + check_immediate_draw_state(image) +
                       check_player_box_cull(draw_state) + check_cpu_background_sequence(image) +
                       check_immediate_text_sequence(image) + check_empty_phase14_blend(draw_state))
        depth_cases = (check_phase14_depth_routes(Phase14DepthSample(image)) +
                       check_phase14_player_depth_gate(Phase14DepthSample(image)) +
                       check_phase14_depth_after_composite(Phase14DepthSample(image)) +
                       check_phase14_depth_reassertion(Phase14DepthSample(image)))
        sample = BackgroundSample(image)
        check_cpu_fragments(sample)
        shadow_cases = check_inherited_shadow(sample)
        cpu_draws = 0
        gpu_draws = 0
        uploads = 0
        packed_records = []
        for index, (case, output) in enumerate(zip(cases, outputs, strict=True)):
            settings, frame, record = case
            gpu, immediate, cpu, invocations, half_width, half_height, visible = output[:7]
            actual_gpu, actual_invocations, poses, backgrounds = sample.run(*case)
            assert (actual_gpu, actual_invocations) == (gpu, invocations), (path, index, case)
            assert immediate == (settings.enabled and frame.secondary and actual_invocations != frame.invocations and
                                 4 <= frame.invocations <= 0x7fffffff), (path, index, case)
            assert len(poses) == int(bool(immediate and frame.has_record and visible)), (path, index, case, poses)
            assert len(backgrounds) == int(bool(cpu and frame.has_record and visible)), (path, index, case, backgrounds)
            if poses:
                require_close(poses[0], output[7:24])
            if backgrounds:
                require_close(backgrounds[0], output[24:44])
            cpu_draws += len(backgrounds)
            gpu_draws += actual_gpu
            if args.gpu_trace or index % 3 == 0:
                packed = sample.gpu_record(*case, effect=(index // 3) % 3 - 1)
                require_close(struct.unpack_from("2f", packed, 0x88), (half_width, half_height))
                assert struct.unpack_from("3f", packed, 0x30) == tuple(scalar_float(bits(x)) for x in frame.position)
                assert struct.unpack_from("3f", packed, 0x40) == tuple(scalar_float(bits(x)) for x in frame.previous)
                assert struct.unpack_from("fI", packed, 0x90) == (scalar_float(bits(record.height)), record.sneaking)
                assert struct.unpack_from("2I", packed, 0xa4) == (record.scoreboard, settings.fixed_scale)
                uploads += 1
                packed_records.append(packed)
        print(f"{path.parent}: {len(cases)} phase-14 routes, {state_cases} GL state cases, "
              f"{shadow_cases} inherited font cases, {cpu_draws} CPU quads, "
              f"{gpu_draws} GPU draws and {uploads} GPU input records match, including publication transitions")
        print(f"{path.parent}: {depth_cases} phase-14 depth-state cases matched")
        if args.gpu_trace:
            status = max(status, check_gpu(args.gpu_trace, image, sample, cases, outputs, packed_records))
    return status


if __name__ == "__main__":
    raise SystemExit(main())
