"""Compare stage-14 boxes and replay stage-6 sampling and player caches in both captures."""

import argparse
import sys
from itertools import product
import math
from pathlib import Path
import struct
import subprocess
from typing import NamedTuple

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


ORIGIN = (14.5, 62.25, -166.75)
ANCHOR = (13.5, 63.875, -167.3125)
RGB = (0.2, 0.5, 0.8)
IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
SENTINEL = float.fromhex("0x1.fffffffffffffp+1023")


class Case(NamedTuple):
    active: int
    show: int
    mode: int
    missing: int
    selection: int
    height: float
    points: tuple

    def native(self):
        height = 1.8 if self.height < 0.0 else self.height
        return (*self[:3], int(self.missing < 0), self.selection, height, len(self.points),
                *RGB, *ORIGIN, *ANCHOR, *(coord for point in self.points for coord in point))


class CaptureSettings(NamedTuple):
    key: int = 42
    mode: int = 1
    limit: int = 400
    show: bool = True
    weapon: bool = False
    alternate: bool = False
    recent_attack: bool = False
    damage: bool = False
    damage_delay: int = 0
    names: bool = False
    classified: bool = False

    def native(self):
        return ("C", *self[:3], *(int(flag) for flag in self[3:8]), int(self.damage_delay > 0))


class CaptureCandidate(NamedTuple):
    position: tuple
    same: bool = False
    name_excluded: bool = False
    classified: bool = False

    def eligible(self, settings):
        return not (self.same or (settings.names and self.name_excluded) or (settings.classified and self.classified))


class CaptureFrame(NamedTuple):
    times: tuple = (1000000,)
    position: tuple = ANCHOR
    missing: int = -1
    weapon: bool = False
    age: int = 10
    last_attacker_age: int = 0
    hurt_time: int = 0
    random: float = 0.0
    candidates: tuple = ()
    position_fallback: int = 7
    integer_fallback: int = 7
    expected_axis_reads: tuple | None = None
    expected_integer_reads: tuple | None = None

    def native(self, settings):
        candidates = (coordinate for candidate in self.candidates
                      for coordinate in (int(candidate.eligible(settings)), *candidate.position))
        return ("S", int(self.missing < 0), int(self.weapon), self.age, self.last_attacker_age,
                self.hurt_time, self.random, self.position_fallback, self.integer_fallback,
                len(self.times), len(self.candidates), *self.position, *self.times,
                *candidates)


class TrailSample(Sample):
    render = Sample.base + 0x12000
    graphics = Sample.base + 0x14000
    player = Sample.base + 0x16000
    camera = Sample.base + 0x17000
    matrix_page = Sample.base + 0x18000
    positions = Sample.base + 0x1A000
    origin = Sample.base + 0xB0
    matrix_map = Sample.base + 0xC8
    version_slot = Sample.base + 0x90
    candidates = Sample.base + 0x1B000
    release_gate = Sample.base + 0x98
    random_table = Sample.base + 0x200

    def __init__(self, image):
        super().__init__(image)
        self.accesses = []
        self.candidate_searches = self.candidates_visited = 0
        self.put("Q", 0x465210, self.version_slot)
        self.put("Q", self.window + 0x60, self.graphics)
        self.put("Q", self.context + 0x20, self.context + 0x130)
        self.put("Q", self.context + 0x130, self.camera)
        self.put("Q", self.matrix_map, self.matrix_page)
        self.put("2Q", self.render + 8, self.matrix_map, self.matrix_map + 8)
        self.put("Q", 0x4A4E80, self.graphics)
        self.put("i", self.graphics + 0x24, 1)
        self.put("i", self.render + 0x90, 1)
        self.put("2Q", self.graphics + 0x78, self.graphics + 0x800, 0)
        self.put("Q", self.graphics + 0xE0, self.graphics + 0x900)
        self.put("Q", self.graphics + 0x148, self.graphics + 0xA00)
        self.put("Q", 0x48D618, self.exit + 0x110)
        self.stub(self.exit + 0x110, self.draw)
        self.put("Q", self.player, self.player + 0x500)
        self.put("Q", self.player + 0x500, self.player + 0x800)
        self.put("Q", self.player + 0x9D0, self.exit + 0x120)
        self.stub(self.exit + 0x120, lambda *_: self.float_result(self.height))

        for address in (0xE1400, 0xE1560, 0xE15A0, 0xD1560, 0xD31D0, 0x30DB30):
            self.stub(address, lambda *_: None)
        for address in (0x30E990, 0x30E910):
            self.stub(address, lambda *_: self.set(UC_X86_REG_RAX, self.graphics))
        self.stub(0x30DA70, self.matrix)
        self.stub(0x30D9F0, self.tint)
        self.stub(0x30D970, self.uniform_scalar)
        self.stub(0x30D940, self.uniform_flag)
        self.stub(0xD2500, self.composite)
        self.stub(0x464360, lambda *_: self.math_result(math.acos))
        self.stub(0x42CD30, lambda *_: self.math_result(math.cos))
        self.stub(0x42D8E0, lambda *_: self.math_result(math.sin))
        self.put("Q", 0x465678, self.release_gate)
        self.put("Q", self.random_table + 0x10, self.exit + 0x140)
        self.stub(self.exit + 0x140, self.random_sample)
        self.stub(0x523E0, self.read_weapon)
        self.stub(0x28940, lambda *_: self.candidate_flag(UC_X86_REG_RCX, "name_excluded"))
        self.stub(0x535B0, lambda *_: self.candidate_flag(UC_X86_REG_RDX, "classified"))
        self.stub(0x3E500, lambda *_: self.set(UC_X86_REG_RAX, self.objects))
        self.put("Q", self.player + 8, 1)
        self.put("Q", self.player + 0x8C0, self.exit + 0x150)
        self.stub(self.exit + 0x150, self.same_entity)
        self.cpu.hook_add(UC_HOOK_CODE, self.search_candidates, begin=0x7F004, end=0x7F004)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.accesses.append("c"), begin=0x7F02F, end=0x7F02F)
        for index, slot in enumerate((0x2C8, 0x2D8, 0x2E8)):
            address = self.exit + 0x160 + index * 16
            self.put("Q", self.player + 0x800 + slot, address)
            self.stub(address, lambda *_, index=index: self.read_position_axis(index))
        for index, slot in enumerate((0x198, 0xA0, 0x1A0)):
            address = self.exit + 0x190 + index * 16
            self.put("Q", self.player + 0x800 + slot, address)
            self.stub(address, lambda *_, index=index: self.read_player_integer(index))

    def stub(self, address, callback):
        super().stub(address, self.read_clock if address == 0x4228C0 else callback)

    def read_clock(self, *_):
        self.accesses.append("t")
        value = self.clock_times[min(self.clock_reads, len(self.clock_times) - 1)]
        self.clock_reads += 1
        self.set(UC_X86_REG_RAX, value & ((1 << 64) - 1))

    def double_result(self, value):
        self.set(UC_X86_REG_XMM0, int.from_bytes(struct.pack("<d", value), "little"))

    def random_sample(self, *_):
        self.accesses.append("r")
        self.double_result(self.capture_frame.random)

    def read_weapon(self, *_):
        self.accesses.append("w")
        self.set(UC_X86_REG_RAX, int(self.capture_frame.weapon))

    def read_position_axis(self, index):
        self.accesses.append("xyz"[index])
        self.axis_reads.append(index)
        self.double_result(self.capture_frame.position[index])

    def read_player_integer(self, index):
        self.accesses.append("abh"[index])
        self.integer_reads.append(index)
        value = (self.capture_frame.age, self.capture_frame.last_attacker_age, self.capture_frame.hurt_time)[index]
        self.set(UC_X86_REG_RAX, value & 0xFFFFFFFF)

    def candidate_flag(self, register, attribute):
        index = (self.reg(register) - self.candidates) // 16
        self.set(UC_X86_REG_RAX, int(getattr(self.capture_frame.candidates[index], attribute)))

    def same_entity(self, *_):
        self.accesses.append("v")
        self.candidates_visited += 1
        self.set(UC_X86_REG_RAX, int(self.reg(UC_X86_REG_RDX) == self.reg(UC_X86_REG_R8)))

    def search_candidates(self, *_):
        self.accesses.append("s")
        self.candidate_searches += 1

    def math_result(self, function):
        argument = struct.unpack("<d", (self.reg(UC_X86_REG_XMM0) & ((1 << 64) - 1)).to_bytes(8, "little"))[0]
        value = function(argument)
        self.set(UC_X86_REG_XMM0, int.from_bytes(struct.pack("<d", value), "little"))

    def float_arg(self, register):
        return struct.unpack("<f", (self.reg(register) & 0xFFFFFFFF).to_bytes(4, "little"))[0]

    def draw(self, *_):
        args = tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        assert args == (4, 36, 0x1403, 0), args
        self.draws += 1

    def tint(self, *_):
        assert self.get("i", self.reg(UC_X86_REG_RDX)) == (2,)
        r, g = (self.float_arg(reg) for reg in (UC_X86_REG_XMM2, UC_X86_REG_XMM3))
        b, a = self.get("f4xf", self.reg(UC_X86_REG_RSP) + 0x28)
        self.colors.append((r, g, b, a))

    def matrix(self, *_):
        assert self.get("i", self.reg(UC_X86_REG_RDX)) == (1,)
        self.models.append(self.get("16d", self.reg(UC_X86_REG_R8)))

    def uniform_scalar(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.graphics + 0xA00
        assert self.get("i", self.reg(UC_X86_REG_RDX)) == (25,)
        assert self.float_arg(UC_X86_REG_XMM2) == 0.5
        self.uniforms.append(25)

    def uniform_flag(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.graphics + 0xA00
        assert self.get("i", self.reg(UC_X86_REG_RDX)) == (26,)
        assert self.reg(UC_X86_REG_R8) == 1
        self.uniforms.append(26)

    def composite(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.graphics + 0x900
        assert self.reg(UC_X86_REG_RDX) == self.graphics + 0x148
        assert self.uniforms == [25, 26]
        self.composites += 1

    def frame(self, missing=-1):
        for index, (offset, value) in enumerate(((0x10, self.objects), (0x18, self.player), (0x28, self.list))):
            wrapper = self.context + 0x180 + index * 16
            self.put("Q", self.context + offset, wrapper)
            self.put("Q", wrapper, 0 if index == missing else value)

    def call(self, address, rcx, rdx=0, r8=0, r9=0):
        self.put("Q", self.stack, self.exit)
        for reg, value in ((UC_X86_REG_RCX, rcx), (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8),
                           (UC_X86_REG_R9, r9), (UC_X86_REG_RSP, self.stack)):
            self.set(reg, value)
        self.cpu.emu_start(address, self.exit, count=100000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def render_case(self, case):
        self.draws = self.composites = 0
        self.models, self.colors, self.uniforms = [], [], []
        self.frame(case.missing)
        self.put("i", self.version_slot, case.selection)
        self.put("i", self.config + 0x6C4, case.mode)
        self.put("B", self.config + 0x1CD, case.show)
        self.put("3f", self.config + 0x1D0, *RGB)
        self.put("B", self.hud + 0xAF5, case.active)
        self.put("3d", self.hud + 0xB00, *ANCHOR)
        self.put("2Q", self.hud + 0xB18, self.positions, self.positions + 24 * len(case.points))
        for index, point in enumerate(case.points):
            self.put("3d", self.positions + index * 24, *point)
        self.put("3d", self.origin, *ORIGIN)
        self.height = 1.8 if case.height < 0.0 else case.height
        self.put("f", self.player + 0x104, 3.4028234663852886e38 if case.height < 0.0 else case.height)
        self.put("2Q", self.render + 0x20, 0, 1)
        self.put("16d", self.matrix_page, *IDENTITY)
        self.call(0x7F300, self.hud, self.context, self.render, self.origin)
        assert self.draws == len(self.models) == len(self.colors)
        assert self.get("Q", self.render + 0x28) == (1,)
        return (self.composites, self.draws, *(coord for color, model in zip(self.colors, self.models)
                                               for coord in (*color, *model)))

    def trace_depth_requests(self, commands):
        def request(*_):
            caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
            commands.append(("depth request", caller - 5, self.reg(UC_X86_REG_RDX) & 0xFF))

        self.cpu.hook_add(UC_HOOK_CODE, request, begin=0xE15A0, end=0xE15A0)

    def verify_raster(self, image, selection):
        commands = []
        state = self.render + 0x130
        straight = (0x302, 0x303)
        premultiplied = (1, 0x303)

        def depth_state():
            return (*self.get("I", state + 0x48), *self.get("B", state + 0x70), *self.get("I", state + 0x68))

        def blend_state():
            return (*self.get("i", state + 0x44), *self.get("2i", state + 0x58))

        def raster_state():
            return (*depth_state(), *blend_state())

        def record(operation):
            value = self.reg(UC_X86_REG_RCX)
            args = (value & 0xFF if operation == "depth" else value,)
            if operation == "factors":
                args += (self.reg(UC_X86_REG_RDX),)
            if operation == "clear":
                args += raster_state()
            commands.append((operation, *args))

        for begin, end in ((0xE1400, 0xE153C), (0xE1560, 0xE157E), (0xE15A0, 0xE15B2),
                           (0xE1580, 0xE1592), (0xD31D0, 0xD3319)):
            self.cpu.mem_write(begin, image[begin:end])
        assert self.get("Q", 0x48d5a0) == self.get("Q", 0x10c9010)  # OPENGL32!glBlendFunc.
        imports = ((0x48D620, "enable"), (0x48D600, "disable"), (0x48D5A0, "factors"),
                   (0x48D5F8, "depth"), (0x48D5F0, "depth function"),
                   (0x48D5B8, "clear depth value"), (0x48D5A8, "clear"))
        for index, (slot, operation) in enumerate(imports):
            callback = self.exit + 0x210 + index * 0x10
            self.put("Q", slot, callback)
            self.stub(callback, lambda *_, op=operation: record(op))
        for address, operation in ((0x30E990, "targets"), (0xD31D0, "bind"), (self.exit + 0x110, "draw"),
                                   (0xD1560, "restore"), (0xD2500, "composite")):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, op=operation: commands.append((op, *raster_state())),
                              begin=address, end=address)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: commands.append(
            ("depth test request", self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8) & 0xFF)),
                          begin=0x7F743, end=0x7F743)
        self.trace_depth_requests(commands)
        self.cpu.ctl_flush_tb()

        active = Case(1, 1, 1, -1, selection, 1.62, (ORIGIN,))
        dispositions = ((active, True, True), (active._replace(points=(ANCHOR, ANCHOR)), True, False),
                        (active._replace(points=()), False, False),
                        (active._replace(active=0), False, False), (active._replace(show=0), False, False),
                        *((active._replace(missing=index), False, False) for index in range(3)))
        blend_inputs = ((0, 0, (-1, -1)), (1, 0, straight), (0, 1, straight),
                        (1, 1, premultiplied), (1, 1, (straight[0], 0)),
                        (-1, 0, straight), (-1, 1, straight))
        configurations = product((1, 0), (0, 1), (0, 1), (0x204, 0x207), dispositions, blend_inputs)
        for effect, test, write, function, (case, admitted, geometry), (enabled, sampled, factors) in configurations:
            commands.clear()
            self.put("i", state + 0x18, sampled)
            self.put("3i", state + 0x44, enabled, test, 1)
            self.put("i", state + 0x38, 1)
            self.put("i", state + 0xB0, 1)
            self.put("2i", state + 0x58, *factors)
            self.put("I", state + 0x68, function)
            self.put("B", state + 0x70, write)
            self.render_case(case._replace(mode=effect))
            label = (case, test, write, function, effect, enabled, sampled, factors)
            if not admitted:
                assert (self.draws, self.composites) == (0, 0) and not commands, (label, commands)
                assert raster_state() == (test, write, function, enabled, *factors), label
                continue

            expected = [("disable", 0xB44)]
            if (sampled if enabled == -1 else enabled) != 1:
                expected.append(("enable", 0xBE2))
            if factors != straight:
                expected.append(("factors", *straight))
            if selection == 15:
                expected += [("disable", 0xB50), ("disable", 0xDE1)]
            expected.append(("depth test request", 0xB71, 0))
            if test:
                expected.append(("disable", 0xB71))
            expected.append(("depth request", 0x7F752, 0))
            if write:
                expected.append(("depth", 0))
            active_depth = (0, 0, function)
            direct = (*active_depth, 1, *straight)
            expected.append(("targets", *direct))
            draws = 0
            if effect == 0:
                offscreen = (*active_depth, 0, *straight)
                expected += [("disable", 0xBE2), ("bind", *offscreen), ("clear", 0x4000, *offscreen)]
                if geometry:
                    draws = 2
                    expected += [("draw", *offscreen)] * draws
                expected += [("restore", *offscreen), ("enable", 0xBE2), ("factors", *premultiplied),
                             ("composite", *active_depth, 1, *premultiplied)]
            elif geometry:
                draws = 1
                expected.append(("draw", *direct))
            expected += [("depth request", 0x7FEAA, 1), ("depth", 1)]
            assert (self.draws, self.composites) == (draws, int(effect == 0)), label
            assert commands == expected, (label, commands)
            assert depth_state() == (0, 1, function), label
            assert blend_state() == (1, *(straight if effect else premultiplied)), label
        return 16 * len(dispositions) * len(blend_inputs)

    def tick(self, now, position):
        self.clock_times = (now * 1000,)
        self.clock_reads = 0
        self.put("3d", self.player + 0x140, *position)
        self.call(0x7E720, self.hud, self.context)

    def local_player_cache(self):
        counters = ((0x9EF0, 0xD0), (0x800E0, 0xC8), (0x80130, 0xDC))
        output = self.base + 0xE0
        self.accesses, self.axis_reads, self.integer_reads = [], [], []

        self.stub(0xEB0B0, lambda *_: self.set(UC_X86_REG_RAX, self.player + 0x500))
        self.call(0x76410, self.player, 1)
        assert self.get("3d", self.player + 0x140) == (SENTINEL,) * 3
        assert all(self.get("i", self.player + offset) == (-1,) for _, offset in counters)

        def check_counters(values, reads):
            self.integer_reads.clear()
            for (getter, offset), value in zip(counters, values, strict=True):
                self.call(getter, self.player)
                assert self.reg(UC_X86_REG_RAX) & 0xFFFFFFFF == value & 0xFFFFFFFF
                assert self.get("i", self.player + offset) == (value,)
            assert self.integer_reads == reads

        self.capture_frame = CaptureFrame(age=-1, last_attacker_age=-1, hurt_time=-1, position=ORIGIN)
        self.put("3d", self.player + 0x140, ANCHOR[0], SENTINEL, ANCHOR[2])
        self.call(0x5C2B0, output, self.player)
        position = (ANCHOR[0], ORIGIN[1], ANCHOR[2])
        assert self.get("3d", output) == self.get("3d", self.player + 0x140) == position
        assert self.axis_reads == [1]
        check_counters((-1, -1, -1), [0, 1, 2])

        values = (-2, 0, 8)
        self.capture_frame = self.capture_frame._replace(age=values[0], last_attacker_age=values[1], hurt_time=values[2])
        check_counters(values, [0, 1, 2])

        self.capture_frame = CaptureFrame(age=40, last_attacker_age=20, hurt_time=4, position=(1.0, 2.0, 3.0))
        self.put("3d", self.player + 0x170, *self.capture_frame.position)
        self.call(0x31740, self.player)
        assert self.get("3d", self.player + 0x170) == (SENTINEL,) * 3
        self.axis_reads.clear()
        self.call(0x5C2B0, output, self.player)
        assert self.get("3d", output) == self.get("3d", self.player + 0x140) == position
        assert self.axis_reads == []
        check_counters(values, [])

    def path(self):
        begin, end = self.get("2Q", self.hud + 0xB18)
        return tuple(self.get("3d", address) for address in range(begin, end, 24))

    def reset_capture(self, mode, show):
        self.frame()
        self.cpu.mem_write(self.hud, bytes(0xB70))
        self.cpu.mem_write(self.config + 0x1B8, bytes(0x30))
        self.put("2i", 0x4A4E20, 0, 0)
        self.put("i", self.config + 0x1C0, 42)
        self.put("i", self.config + 0x1C4, mode)
        self.put("B", self.config + 0x1CD, show)
        self.put("i", self.config + 0x1DC, 399)
        self.put("B", self.context + 0x64, 1)
        self.put("Q", self.hud + 0xF8, self.random_table)
        self.put("3Q", self.hud + 0xB18, self.positions, self.positions, self.positions + 24 * 64)

    def apply_capture_settings(self, settings):
        self.put("2i", self.config + 0x1C0, settings.key, settings.mode)
        self.put("6B", self.config + 0x1C8, settings.recent_attack, settings.damage, settings.weapon, settings.alternate,
                 0, settings.show)
        self.put("2i", self.config + 0x1DC, settings.limit, settings.damage_delay)
        self.put("B", self.config + 0x6A5, settings.names)
        self.put("B", self.config + 0x618, settings.classified)
        self.put("B", self.config + 0x625, settings.classified)

    def stage6(self, frame):
        self.capture_frame = frame
        self.clock_times, self.clock_reads = frame.times, 0
        self.axis_reads, self.integer_reads = [], []
        self.frame(frame.missing)
        self.put("B", self.context + 0x64, frame.missing != 0x64)
        self.put("3d", self.player + 0x140, *(SENTINEL if frame.position_fallback & (1 << i) else axis
                                              for i, axis in enumerate(frame.position)))
        for index, (offset, value) in enumerate(((0xD0, frame.age), (0xC8, frame.last_attacker_age),
                                                 (0xDC, frame.hurt_time))):
            self.put("i", self.player + offset, -1 if frame.integer_fallback & (1 << index) else value)
        self.put("Q", self.context + 0x38, self.context + 0x1B0)
        self.put("2Q", self.context + 0x1B0, self.candidates, self.candidates + len(frame.candidates) * 16)
        for index, candidate in enumerate(frame.candidates):
            wrapper = self.candidates + 0x100 + index * 0x200
            self.put("2Q", self.candidates + index * 16, wrapper, 0)
            self.put("2Q", wrapper, self.player + 0x500, 1 if candidate.same else index + 2)
            self.put("3d", wrapper + 0x140, *candidate.position)
        self.call(0x7E720, self.hud, self.context)
        if frame.expected_axis_reads is not None:
            assert tuple(self.axis_reads) == frame.expected_axis_reads, (frame, self.axis_reads)
        if frame.expected_integer_reads is not None:
            assert tuple(self.integer_reads) == frame.expected_integer_reads, (frame, self.integer_reads)

    def replay_capture(self, steps):
        self.reset_capture(1, True)
        yield "N", ("-", 0, 0, 0, 0, 0, 0, 0, 0.0, 0.0, 0.0)
        settings = CaptureSettings()
        for step in steps:
            self.accesses = []
            self.clock_reads = 0
            self.candidate_searches = self.candidates_visited = 0
            delay_mode = delay = 0
            if isinstance(step, CaptureSettings):
                settings = step
                self.apply_capture_settings(settings)
                command = step.native()
            elif isinstance(step, CaptureFrame):
                self.stage6(step)
                command = step.native(settings)
            else:
                command = step
                if step[0] == "K":
                    self.call(0x7F1B0, self.hud, *step[1:])
                elif step[0] == "R":
                    command = (*step, settings.damage_delay, -12345)
                    self.put("B", self.release_gate, step[1])
                    output = self.base + 0xE0
                    self.put("i", output, command[-1])
                    self.call(0x7F230, self.hud, 0, output)
                    delay_mode = self.reg(UC_X86_REG_RAX) & 0xFFFFFFFF
                    delay, = self.get("i", output)
                elif step[0] == "B":
                    self.put("B", self.release_gate, step[1])
                    self.put("B", self.config + 0x1CC, step[2])
                    self.call(0x7F2A0, self.hud)
                    delay_mode = self.reg(UC_X86_REG_RAX) & 0xFF
                elif step[0] == "D":
                    self.call(0x806C0, self.hud)
                else:
                    raise ValueError(step)
            active, = self.get("B", self.hud + 0xAF5)
            anchor = self.get("3d", self.hud + 0xB00)
            path = self.path()
            yield " ".join(map(str, command)), ("".join(self.accesses) or "-", self.clock_reads,
                                                 self.candidate_searches, self.candidates_visited, active,
                                                 len(path), delay_mode, delay, *anchor,
                                                 *(coordinate for point in path for coordinate in point))

    def capture_sequence(self, show):
        self.reset_capture(1, show)
        self.call(0x7F1B0, self.hud, 41, 0, 1)
        assert self.get("B", self.hud + 0xAF6) == (0,)
        self.call(0x7F1B0, self.hud, 42, 1, 1)
        assert self.get("B", self.hud + 0xAF6) == (0,)
        self.call(0x7F1B0, self.hud, 42, 0, 1)
        assert self.get("B", self.hud + 0xAF6) == (1,)
        self.tick(1000, ANCHOR)
        assert self.path() == (ANCHOR,)
        assert self.get("3d", self.hud + 0xB00) == ANCHOR
        assert self.get("Q", self.hud + 0xB30) == (1000,)
        assert self.get("B", self.hud + 0xAF5) == (1,)
        second = (17.5, 62.5, -174.0)
        self.tick(1249, second)
        assert self.path() == (ANCHOR,)
        self.tick(1250, second)
        assert self.path() == ((ANCHOR, second) if show else (ANCHOR,))
        self.tick(1499, second)
        assert self.path() == ((ANCHOR, second) if show else (ANCHOR,))
        self.tick(1500, second)
        assert self.path() == ((ANCHOR, second, second) if show else (ANCHOR,))
        assert self.get("Q", self.hud + 0xB30) == ((1500,) if show else (1000,))
        self.call(0x7F1B0, self.hud, 42, 0, 0)
        assert self.get("B", self.hud + 0xAF6) == (0,)
        self.tick(1501, second)
        assert self.path() == ()
        assert self.get("3d", self.hud + 0xB00) == (0.0, 0.0, 0.0)
        assert self.get("B", self.hud + 0xAF5) == (0,)

    def capture_timeout(self, maximum):
        self.reset_capture(1, True)
        self.call(0x7F1B0, self.hud, 42, 0, 1)
        self.tick(2000, ANCHOR)
        self.put("i", self.config + 0x1DC, maximum)
        expiry = min(400, maximum)
        self.put("Q", self.hud + 0xAE0, expiry - 1)
        self.tick(2001, ANCHOR)
        assert self.path() == (ANCHOR,)
        self.tick(2002, ANCHOR)
        assert self.path() == ()
        assert self.get("B", self.hud + 0xAF5) == (0,)
        assert self.get("i", self.hud + 0xAF8) == (10,)

    def capture_toggle_reset(self, invalid):
        self.reset_capture(2, True)
        self.call(0x7F1B0, self.hud, 42, 0, 1)
        self.tick(1000, ANCHOR)
        assert self.path() == (ANCHOR,)
        assert self.get("B", self.hud + 0xAFD) == (1,)
        self.call(0x7F1B0, self.hud, 42, 0, 0)
        self.tick(1200, ANCHOR)
        assert self.path() == (ANCHOR,)
        self.call(0x7F1B0, self.hud, 42, 1, 1)
        self.tick(1250, ORIGIN)
        assert self.path() == (ANCHOR, ORIGIN)
        if invalid == 0x64:
            self.put("B", self.context + 0x64, 0)
        elif invalid >= 0:
            self.frame(invalid)
        else:
            self.call(0x7F1B0, self.hud, 42, 0, 1)
        self.tick(1251, ORIGIN)
        assert self.path() == ()
        assert self.get("B", self.hud + 0xAF5) == (0,)
        assert self.get("B", self.hud + 0xAFD) == (0,)


def cases(selection):
    candidates = (
        (), (ANCHOR,), (ANCHOR, ANCHOR),
        (ANCHOR, (14.25, 63.875, -167.3125), (14.25, 63.875, -167.3125),
         (15.0, 66.25, -168.5), (14.0, 65.0, -169.0), ANCHOR),
        ((13.5, 64.75, -167.3125), (13.5, 60.0, -167.3125)),
        ((13.5, 63.875, -165.0), (13.5, 63.875, -170.0)),
        ((12.99, 64.05, -167.7), (14.125, 64.05, -167.7), (14.125, 64.05, -166.25)),
    )
    for version, effect, height, points in product((selection, 13), (0, 1, 2), (0.0, 1.5, -1.0), candidates):
        yield Case(1, 1, effect, -1, version, height, points)
    for missing in range(3):
        yield Case(1, 1, 0, missing, selection, 1.62, candidates[-1])
    for active, show in ((0, 1), (1, 0), (0, 0)):
        yield Case(active, show, 0, -1, selection, 1.62, candidates[-1])


def capture_cases():
    press = ("K", 42, 0, 1)
    repeated = ("K", 42, 1, 1)
    release = ("K", 42, 1, 0)
    release_event = ("R", 1)
    reset = ("D",)
    start = CaptureFrame()

    def at(milliseconds, **fields):
        return CaptureFrame((milliseconds * 1000,), **fields)

    for show in (False, True):
        yield (f"hold-show-{show}", (CaptureSettings(show=show), ("K", 41, 0, 1), repeated, start, press,
               at(1000, position_fallback=7, expected_axis_reads=(0, 1, 2)), press, at(1249, position=ORIGIN),
               at(1250, position=ORIGIN, position_fallback=5, expected_axis_reads=(0, 2) if show else ()),
               at(1500, position=ORIGIN), release, at(1501, position=ORIGIN), release))

    yield "raw-clock", (CaptureSettings(), press,
                        CaptureFrame((-1999, -1998)), CaptureFrame((248999,), position=ORIGIN),
                        CaptureFrame((249001, 300002), position=ORIGIN), CaptureFrame((549999,)),
                        CaptureFrame((550000, 560001)), CaptureFrame((-1001,), position=ORIGIN),
                        CaptureFrame((-1,)), release, start)
    yield "begin-and-append", (CaptureSettings(), press, CaptureFrame((1000000, 1250000, 1300000)),
                              at(1549, position=ORIGIN), at(1550, position=ORIGIN))

    for limit in (4, 500, -1):
        expiry = max(0, min(limit, 400))
        yield (f"hold-limit-{limit}", (CaptureSettings(limit=limit), press, start,
               *((start,) * (expiry + 1)), release, press, start, ("R", 0), *([release_event] * 9),
               start, release_event, at(1500, position=ORIGIN), reset, press, at(1501, position=ORIGIN)))

    yield ("hold-cooldown-survives-reset", (CaptureSettings(limit=0), press, start, start, reset, press, start,
           *((release_event,) * 9), start, release_event, at(1200, position=ORIGIN)))

    for missing in (-1, 0, 1, 2, 0x64):
        end = press if missing == -1 else at(1260, missing=missing)
        yield (f"toggle-invalidate-{missing}", (CaptureSettings(mode=2), press, start, release,
               repeated, at(1250, position=ORIGIN), end, at(1270, position=ORIGIN), press,
               at(1280, position=ORIGIN)))

    yield ("toggle-bypasses-release", (CaptureSettings(mode=2, limit=0), press, start, start,
           at(1200, position=ORIGIN), release, start, reset, start))
    yield ("mode-zero-keeps-existing-capture", (CaptureSettings(mode=0), press, start,
           CaptureSettings(mode=2), press, start, CaptureSettings(mode=0), release,
           at(1250, position=ORIGIN), reset, start))

    near = CaptureCandidate((ANCHOR[0], ANCHOR[1] + 7.0, ANCHOR[2]))
    far = CaptureCandidate((ANCHOR[0], ANCHOR[1] + 7.001, ANCHOR[2]))
    excluded = (near._replace(same=True), near._replace(name_excluded=True), near._replace(classified=True), far)
    yield ("mode-three-distance-and-damage", (CaptureSettings(mode=3, names=True, classified=True), start, press,
           at(1010, candidates=excluded), at(1020, candidates=(*excluded, near, far)),
           at(1270, position=ORIGIN, candidates=(near,)),
           at(1300, hurt_time=1, candidates=(near,), integer_fallback=4, expected_integer_reads=(2,)),
           at(1320, candidates=(near,)), release_event, release_event, at(1340, candidates=(near,)),
           release_event, at(1350, candidates=(near,))))
    yield ("mode-three-host-filter-options", (CaptureSettings(mode=3, names=True), start,
           at(1100, candidates=(near._replace(name_excluded=True),)),
           at(1200, candidates=(near._replace(classified=True),))))
    yield ("mode-three-earlier-gates", (CaptureSettings(mode=3, limit=0, weapon=True, recent_attack=True),
           at(1000, missing=0x64, candidates=(near,)), at(1010, candidates=(near,)),
           at(1020, age=1, weapon=True, candidates=(near,)), *((release_event,) * 5),
           at(1030, weapon=True, candidates=(near,)), at(1040, weapon=True, candidates=(near,)),
           at(1050, weapon=True, candidates=(near,)), *((release_event,) * 10),
           at(1060, weapon=True, candidates=(near,))))

    yield ("mode-four-age-and-hurt-edges", (CaptureSettings(mode=4, damage=True, damage_delay=2),
           at(1000, hurt_time=4, age=50, last_attacker_age=47, integer_fallback=7,
              expected_integer_reads=(2, 1, 0)),
           at(1010, hurt_time=4, age=51, last_attacker_age=47), at(1020, hurt_time=5, age=52, last_attacker_age=47),
           at(1270, hurt_time=4, position=ORIGIN), at(1300, hurt_time=6, age=53, last_attacker_age=50),
           at(1310, hurt_time=6), at(1320, hurt_time=7), reset, at(1330, hurt_time=7), at(1340, hurt_time=8)))
    yield ("mode-four-after-recent-attack", (CaptureSettings(mode=4, recent_attack=True),
           at(1000, age=1, hurt_time=4, expected_integer_reads=(0, 1)),
           at(1010, age=9, hurt_time=4, expected_integer_reads=(0, 1, 2)),
           at(1020, age=10, last_attacker_age=-1, hurt_time=5, expected_integer_reads=(0, 1, 2, 1))))

    yield ("weapon-latch-and-loss", (CaptureSettings(mode=2, weapon=True), press, start, at(1100, weapon=True),
           at(1350, position=ORIGIN, weapon=True), start, at(1450, weapon=True), press, at(1500, weapon=True)))
    yield ("recent-attack-and-signed-wrap", (CaptureSettings(mode=1, recent_attack=True), press,
           at(1000, age=2, last_attacker_age=1, integer_fallback=3, expected_integer_reads=(0, 1)),
           start, *((release_event,) * 5), at(1100, age=3, last_attacker_age=1),
           at(1400, age=-2147483648, last_attacker_age=2147483647), start))
    yield ("damage-option-delay-gate", (CaptureSettings(damage=True, damage_delay=-2), press,
           at(1000, hurt_time=3), at(1100, hurt_time=2), CaptureSettings(damage=True, damage_delay=2),
           *((release_event,) * 3), at(1200, hurt_time=2), at(1250), *((release_event,) * 3), at(1300)))

    for random_value, length in ((0.0, 5), (0.61, 8), (1.5, 10), (1e90, 5)):
        yield (f"alternating-{length}-{random_value}", (CaptureSettings(mode=2, alternate=True), press,
               at(1000, random=random_value), *((at(1100),) * (length - 1)), at(1300, position=ORIGIN),
               at(1450), at(1550), reset, press, at(1800, position=ORIGIN)))

    yield ("write-delay-query", (CaptureSettings(mode=2, alternate=True, damage_delay=125),
           ("R", 0), release_event, press, start, release_event, *((start,) * 5),
           ("R", 0), *((release_event,) * 6), CaptureSettings(mode=2, damage_delay=-10), release_event,
           reset, release_event))

    read_allowed = ("B", 1, 1)
    yield ("read-query-overrides", (CaptureSettings(mode=2, limit=0), read_allowed, press, start,
           ("B", 0, 1), ("B", 1, 0), read_allowed, start, read_allowed, start, read_allowed))
    yield ("read-query-mode-four", (CaptureSettings(mode=4), ("B", 1, 0),
           at(1000, age=40, last_attacker_age=20, hurt_time=3), ("B", 1, 0), ("B", 0, 1)))
    yield ("read-query-alternate", (CaptureSettings(mode=2, alternate=True), press, start,
           read_allowed, *((start,) * 5), read_allowed, start, start, read_allowed))


def check_capture(sample, executable):
    scenarios = tuple(capture_cases())
    inputs, results = [], []
    for name, steps in scenarios:
        for index, (command, expected) in enumerate(sample.replay_capture(steps)):
            inputs.append(command)
            results.append((name, index, expected))
    process = subprocess.run([str(executable.resolve()), "--capture"], input="\n".join(inputs) + "\n",
                             text=True, capture_output=True, check=True)
    rows = process.stdout.splitlines()
    assert len(rows) == len(results)
    for row, command, (name, index, expected) in zip(rows, inputs, results, strict=True):
        accesses, *values = row.split()
        actual = (accesses, *map(float, values))
        assert actual == expected, (name, index, command, actual, expected)
    return len(scenarios), len(results)


def check(image, executable):
    data = image.read_bytes()
    selection, = struct.unpack_from("<i", data, 0x49E208)
    assert selection in (15, 54)
    sample = TrailSample(data)
    all_cases = tuple(cases(selection))
    inputs = "".join(" ".join(map(str, case.native())) + "\n" for case in all_cases)
    process = subprocess.run([str(executable.resolve())], input=inputs, text=True, capture_output=True, check=True)
    rows = process.stdout.splitlines()
    assert len(rows) == len(all_cases)
    for row, case in zip(rows, all_cases, strict=True):
        expected = sample.render_case(case)
        actual = tuple(map(float, row.split()))
        assert len(actual) == len(expected), (case, len(actual), len(expected))
        for index, (a, b) in enumerate(zip(actual, expected, strict=True)):
            assert math.isclose(a, b, rel_tol=2e-13, abs_tol=2e-13) or (math.isnan(a) and math.isnan(b)), (
                case, index, a, b)
    for show in (False, True):
        sample.capture_sequence(show)
    sample.capture_timeout(4)
    sample.capture_timeout(500)
    for invalid in (-1, 0, 1, 2, 0x64):
        sample.capture_toggle_reset(invalid)
    sequences, commands = check_capture(sample, executable)
    sample.local_player_cache()
    raster_cases = sample.verify_raster(data, selection)
    print(f"{image}: {len(all_cases)} trail frames, {raster_cases} raster replays, ten direct replays and "
          f"{sequences} native capture sequences ({commands} checkpoints) passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("legacy", type=Path)
    parser.add_argument("modern", type=Path)
    parser.add_argument("trace", type=Path)
    args = parser.parse_args()
    for image in (args.legacy, args.modern):
        check(image, args.trace)


if __name__ == "__main__":
    main()
