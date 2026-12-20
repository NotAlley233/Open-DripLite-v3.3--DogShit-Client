"""Replay original stage-14 association markers and compare their C++ geometry."""

import argparse
import sys
from itertools import product
import math
from pathlib import Path
import random
import struct
import subprocess
from typing import NamedTuple

from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_XMM0, UC_X86_REG_XMM1,
    UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.gl_vertex_init_replay import VertexInitReplay
from tests.visual.notifications_differential import Sample


BASE_COLOR = (0.25, 0.5, 0.75, 1.0)
ROSTER_COLOR = (0.5, 0.75, 0.25, 1.0)
TEAM_COLOR = (0.75, 0.25, 0.5, 1.0)
Position = tuple[float, float, float]


class MarkerInput(NamedTuple):
    mode: int
    legacy: int
    partial: float
    time_ms: int
    target_height: float
    eye_height: float
    yaw: float
    pitch: float
    camera_mode: int
    crouches: int
    has_below_name_score: int
    previous: Position
    current: Position
    camera: Position
    local_player: Position
    free_view_enabled: int
    free_view_yaw: float
    free_view_pitch: float

    def native_input(self):
        return " ".join(str(axis) for field in self for axis in (field if isinstance(field, tuple) else (field,)))


class MarkerReplay(Sample):
    target = Sample.objects
    player = Sample.objects + 0x200
    settings = Sample.objects + 0x400
    scoreboard = Sample.objects + 0x700
    free_view = Sample.objects + 0x800
    world = Sample.objects + 0x900
    distractor = Sample.objects + 0xA00
    matrix_blocks = Sample.heap + 0x1000
    camera_position = Sample.heap + 0x2000
    matrix_stack = Sample.heap + 0x3000
    render_context = Sample.heap + 0x4000
    entity_vtable = Sample.heap + 0x5000
    entity_bridge = entity_vtable + 0x400
    version = Sample.base + 0xF0

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x465210, self.version)
        self.put("Q", 0x49ED50, self.free_view)
        self.put("2Q", self.context + 0x10, self.context + 0x118, self.context + 0x120)
        self.put("Q", self.context + 0x28, self.context + 0x128)
        self.put("Q", self.context + 0x40, self.list)
        self.put("Q", self.target + 0x68, self.scoreboard)
        self.put("2Q", self.window + 8, self.matrix_blocks, self.matrix_blocks + 8)
        self.put("Q", self.matrix_blocks, self.matrix_stack)
        self.put("Q", self.render_context + 0x98, 0x12)
        self.put("2Q", self.distractor, self.entity_bridge, self.context)
        self.put("Q", self.entity_bridge, self.entity_vtable)
        self.put("Q", self.entity_vtable + 0x1C8, self.exit + 0x200)
        self.stub(self.exit + 0x200, lambda *_: self.set(UC_X86_REG_RAX, 13))
        self.stub(0x30E910, lambda *_: self.set(UC_X86_REG_RAX, self.render_context))
        self.stub(0xA010, lambda *_: self.float_result(self.yaw))
        self.stub(0x28940, lambda *_: self.set(UC_X86_REG_RAX, self.listed))
        self.stub(0x42CFB0, self.remainder)
        self.stub(0x42CD30, lambda *_: self.double_result(math.cos(self.double(UC_X86_REG_XMM0))))
        self.stub(0x42D8E0, lambda *_: self.double_result(math.sin(self.double(UC_X86_REG_XMM0))))
        self.stub(0xDBBA0, self.pulse)
        self.stub(0xDC350, self.box)
        for rva in (0x30DB30, 0x30D970, 0xE1400, 0xE1560):
            self.stub(rva, lambda *_: None)

    def double(self, register):
        return struct.unpack("<d", struct.pack("<Q", self.reg(register) & 0xFFFFFFFFFFFFFFFF))[0]

    def single(self, register):
        return struct.unpack("<f", struct.pack("<I", self.reg(register) & 0xFFFFFFFF))[0]

    def double_result(self, value):
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", value))[0])

    def remainder(self, *_):
        self.double_result(math.fmod(self.double(UC_X86_REG_XMM0), self.double(UC_X86_REG_XMM1)))

    def pulse(self, *_):
        stack = self.reg(UC_X86_REG_RSP)
        direction, color = self.get("i4xQ", stack + 0x28)
        center = self.get("3f", self.reg(UC_X86_REG_RDX))
        self.result = (*center, self.single(UC_X86_REG_XMM3), direction)
        self.color = self.get("4f", color)
        assert math.isclose(self.single(UC_X86_REG_XMM2), 0.65, abs_tol=1e-7)

    def box(self, *_):
        self.result = self.get("16d", self.matrix_stack + 0x80)
        stack = self.reg(UC_X86_REG_RSP)
        color, = self.get("Q", stack + 0x38)
        self.color = self.get("4f", color)
        assert self.single(UC_X86_REG_XMM1) == self.single(UC_X86_REG_XMM2) == -2.5
        assert self.single(UC_X86_REG_XMM3) == self.get("f", stack + 0x28)[0] == 5

    def run(self, case, *, interacting=True, slots=(-1, -1, -1, 42, 44, 45), listed=False, same_team=False,
            enabled=True, player_ref=True, settings_ref=True, world_ref=True, entity_count=2, is_player=True,
            seed_pose=True, seed_local_pitch=True):
        self.yaw = case.yaw
        self.listed = int(listed)
        self.put("i", self.version, 15 if case.legacy else 54)
        self.put("B", self.config + 0x67C, enabled)
        self.put("i", self.config + 0x680, case.mode)
        self.put("3f", self.config + 0x688, *BASE_COLOR[:3])
        self.put("B", self.config + 0x695, 1)
        self.put("3f", self.config + 0x698, *ROSTER_COLOR[:3])
        self.put("B", self.config + 0x6AA, 1)
        self.put("3f", self.config + 0x6AC, *TEAM_COLOR[:3])
        self.put("B", self.free_view + 0x84, case.free_view_enabled)
        self.put("2fB", self.free_view + 0xC4, case.free_view_yaw, case.free_view_pitch, 1)
        self.put("B", self.context + 0x64, interacting)
        self.put("Qf", self.context + 0x50, case.time_ms, case.partial)
        self.put("3Q", self.context + 0x118, self.world if world_ref else 0, self.player if player_ref else 0,
                 self.settings if settings_ref else 0)
        self.put("6i", self.hud + 0x94, *reversed(slots))
        self.put("2Q", self.list, self.list + 0x30, self.list + 0x30 + entity_count * 16)
        self.put("4Q", self.list + 0x30, self.distractor, 0, self.target, 0)
        self.put("i", self.distractor + 0xE0, -1)
        self.put("i", self.target + 0xE0, 42)
        self.put("f", self.target + 0x104, case.target_height)
        if seed_pose:
            self.put("f", self.target + 0x108, case.eye_height)
            self.put("B", self.target + 0x18B, case.crouches)
        self.put("B", self.target + 0x196, is_player)
        self.put("B", self.target + 0x19F, same_team)
        self.put("B", self.scoreboard + 0x21, case.has_below_name_score)
        self.put("6d", self.target + 0x140, *case.current, *case.previous)
        if seed_local_pitch:
            self.put("f", self.player + 0x130, case.pitch)
        self.put("3d", self.player + 0x140, *case.local_player)
        self.put("i", self.settings + 0x2AC, case.camera_mode)
        self.put("3d", self.camera_position, *case.camera)
        self.put("2Q", self.window + 0x20, 0, 1)
        self.put("16d", self.matrix_stack, *(float(index % 5 == 0) for index in range(16)))
        self.put("Q", self.stack, self.exit)
        self.result = self.color = None
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, self.window)
        self.set(UC_X86_REG_R9, self.camera_position)
        self.cpu.emu_start(0xC16C0, self.exit, count=50_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert self.get("Q", self.window + 0x28) == (1,)
        return self.result


def inputs():
    random_height = random.Random(43)
    for legacy, mode, camera_mode, scenario, time_ms in product(
            (0, 1), (0, 1, 2), (0, 1, 2), range(3), (0, 750, 2250, 3001)):
        current = (-32.75, 18.125, 7.25)
        distance = (9.5, 10.0, 15.0)[scenario]
        local_player = (current[0] + distance, current[1], current[2])
        yield MarkerInput(
            mode, legacy, (-0.125, 0.5, 1.25)[scenario], time_ms, random_height.choice((0.5, 1.3, 1.75, 3.0)),
            1.625, -80.25, 24.125, camera_mode, int(scenario == 0), int(scenario != 0 or camera_mode == 2),
            (-33.5, 21.5, 6.75), current, (-30.0, 20.0, 12.0), local_player,
            int(time_ms in (750, 3001)), 14.5, -16.75
        )
    for legacy, distance in product((0, 1), (0, 9.5, 10.0, 10.5)):
        yield MarkerInput(1, legacy, 0.25, 123, 1.75, 1.625, 13.5, -38.875, 2, 0, 1,
                          (-1, 0, 1), (1, 0, 1), (3, 0, 2), (1 + distance, 0, 1), 0, 0, 0)


def check_selection_and_color(sample, case):
    gated = (
        {"interacting": False}, {"entity_count": 0}, {"slots": (54, 42, -1, -1, -1, -1)},
        {"slots": (-1,) * 6}, {"enabled": False}, {"player_ref": False}, {"settings_ref": False},
        {"world_ref": False},
    )
    for options in gated:
        assert sample.run(case, **options) is None, options
    for slot in range(6):
        assert sample.run(case, slots=(-1,) * slot + (42,) + (43,) * (5 - slot)) is not None, slot
    for options, color in (({"listed": True, "same_team": True}, ROSTER_COLOR), ({"same_team": True}, TEAM_COLOR)):
        assert sample.run(case, **options) is not None and sample.color == color, options
        assert sample.run(case, **options, is_player=False) is not None and sample.color == BASE_COLOR, options


def check_label_caches(sample, legacy):
    score_bridge, score_table = sample.heap + 0x6000, sample.heap + 0x6100
    score_entry, board_entry, height_entry = (sample.exit + offset for offset in (0x240, 0x250, 0x260))
    sample.put("Q", sample.scoreboard, score_bridge)
    sample.put("Q", score_bridge, score_table)
    sample.put("Q", score_table + 0x10, score_entry)
    sample.put("Q", sample.entity_vtable + 0x40, board_entry)
    sample.put("Q", sample.entity_vtable + 0x1d0, height_entry)
    sample.put("2Q", sample.target, sample.entity_bridge, sample.target)
    sample.put("2Q", sample.target + 0x68, 0, 0)
    events = []

    def read_board(*_):
        events.append("board")
        sample.put("2Q", sample.reg(UC_X86_REG_RCX), sample.scoreboard, 0)

    def read_objective(*_):
        events.append("objective")
        sample.set(UC_X86_REG_RAX, present)

    def read_height(*_):
        events.append("height")
        sample.float_result(height)

    sample.stub(board_entry, read_board)
    sample.stub(score_entry, read_objective)
    sample.stub(height_entry, read_height)
    unread_height, = struct.unpack("<f", struct.pack("<I", 0x7f7fffff))
    label = MarkerInput(1, legacy, 0.5, 750, unread_height, 1.6, 20, 5, 0, 0, 255,
                        (3, 0, 0), (3, 0, 0), (0, 0, 0), (0, 0, 0), 0, 0, 0)
    present, height = 1, 1.25
    ring = label._replace(mode=0)
    original_ring = sample.run(ring)
    cached_height, = sample.get("f", sample.target + 0x104)
    assert cached_height == height and events == ["height"]

    with_score = sample.run(label._replace(target_height=cached_height))
    cached_score, = sample.get("B", sample.scoreboard + 0x21)
    assert cached_score == 1 and events == ["height", "board", "objective"]
    present, height = 0, 2.5
    assert sample.run(label._replace(target_height=cached_height, has_below_name_score=cached_score)) == with_score
    assert events == ["height", "board", "objective"]

    sample.put("Q", sample.stack, sample.exit)
    sample.set(UC_X86_REG_RSP, sample.stack)
    sample.set(UC_X86_REG_RCX, sample.target)
    sample.cpu.emu_start(0x31740, sample.exit, count=5000)
    assert sample.reg(UC_X86_REG_RIP) == sample.exit
    assert sample.get("2Q", sample.target + 0x68) == (0, 0)
    assert sample.get("f", sample.target + 0x104) == (cached_height,)

    assert sample.run(ring._replace(target_height=cached_height)) == original_ring
    without_score = sample.run(label._replace(target_height=cached_height))
    assert without_score[13] < with_score[13]
    assert events == ["height", "board", "objective", "board", "objective"]


def check_marker_pose_cache(sample, legacy):
    sneak_entry, eye_entry = sample.exit + 0x270, sample.exit + 0x280
    sample.put("Q", sample.entity_vtable + 0x130, sneak_entry)
    sample.put("Q", sample.entity_vtable + 0x1d8, eye_entry)
    sample.put("2Q", sample.target, sample.entity_bridge, sample.target)
    events = []

    def read_sneaking(*_):
        events.append("sneaking")
        sample.set(UC_X86_REG_RAX, int(sneaking))

    def read_eye(*_):
        events.append("eye")
        sample.float_result(eye)

    sample.stub(sneak_entry, read_sneaking)
    sample.stub(eye_entry, read_eye)
    case = next(case for case in inputs() if case.mode == 1 and case.legacy == legacy)
    unread, = struct.unpack("<f", struct.pack("<I", 0x7f7fffff))

    def cold():
        sample.put("B", sample.target + 0x18b, 255)
        sample.put("f", sample.target + 0x108, unread)

    def draw():
        return sample.run(case, is_player=False, seed_pose=False)

    cold()
    sneaking, eye = False, 1.25
    original = draw()
    assert original is not None and events == ["sneaking", "eye"]
    sneaking, eye = True, 1.75
    assert draw() == original and events == ["sneaking", "eye"]

    sample.put("Q", sample.stack, sample.exit)
    sample.set(UC_X86_REG_RSP, sample.stack)
    sample.set(UC_X86_REG_RCX, sample.target)
    sample.cpu.emu_start(0x31740, sample.exit, count=5000)
    assert sample.reg(UC_X86_REG_RIP) == sample.exit
    assert sample.get("B", sample.target + 0x18b) == (0,)
    assert sample.get("f", sample.target + 0x108) == (1.25,)
    assert draw() == original and events == ["sneaking", "eye"]

    cold()
    refreshed = draw()
    assert refreshed is not None and refreshed != original
    assert events == ["sneaking", "eye", "sneaking", "eye"]
    assert sample.get("B", sample.target + 0x18b) == (1,)
    assert sample.get("f", sample.target + 0x108) == (1.75,)


def check_local_pitch_cache(sample, legacy):
    sample.put("2Q", sample.player, sample.entity_bridge, sample.player)
    previous, current = 20.0, 60.0
    reads = []
    for slot, address, component in ((0x338, sample.exit + 0x2a0, "previous"),
                                      (0x328, sample.exit + 0x2b0, "current")):
        def read(*_, component=component):
            reads.append(component)
            sample.float_result(previous if component == "previous" else current)

        sample.put("Q", sample.entity_vtable + slot, address)
        sample.stub(address, read)

    unread, = struct.unpack("<f", struct.pack("<I", 0x7f7fffff))
    sample.put("f", sample.player + 0x130, unread)
    case = next(case for case in inputs() if case.mode == 1 and case.legacy == legacy)
    sample.run(case._replace(partial=0.25), is_player=False, seed_local_pitch=False)
    assert reads == ["previous", "current"]
    assert sample.get("f", sample.player + 0x130) == (30.0,)

    previous, current = 40.0, 120.0
    sample.run(case._replace(partial=0.75), is_player=False, seed_local_pitch=False)
    assert reads == ["previous", "current"]
    assert sample.get("f", sample.player + 0x130) == (30.0,)

    sample.put("Q", sample.stack, sample.exit)
    sample.set(UC_X86_REG_RSP, sample.stack)
    sample.set(UC_X86_REG_RCX, sample.player)
    sample.cpu.emu_start(0x31740, sample.exit, count=5000)
    assert sample.reg(UC_X86_REG_RIP) == sample.exit
    assert sample.get("f", sample.player + 0x130) == (unread,)
    sample.run(case._replace(partial=0.75), is_player=False, seed_local_pitch=False)
    assert reads == ["previous", "current", "previous", "current"]
    assert sample.get("f", sample.player + 0x130) == (100.0,)


def check_marker_gl_state(image, legacy, cases):
    sample = MarkerReplay(image)
    state = sample.window + 0x130
    commands = []
    driver_enabled = False
    driver_factors = ()

    def blend_state():
        return (*sample.get("i", state + 0x44), *sample.get("2i", state + 0x58))

    def raster_state():
        return (*sample.get("2i", state + 0x48), *sample.get("i", state + 0x68), *sample.get("B", state + 0x70))

    def record(operation):
        nonlocal driver_enabled, driver_factors
        args = (sample.reg(UC_X86_REG_RCX),)
        if operation == "factors":
            args += (sample.reg(UC_X86_REG_RDX),)
            driver_factors = args * 2
        elif operation in ("enable", "disable") and args == (0xBE2,):
            driver_enabled = operation == "enable"
        commands.append((operation, *args))

    def draw(*_):
        args = tuple(sample.reg(register) for register in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        commands.append(("draw", args, raster_state(), blend_state(), driver_enabled, driver_factors))

    slots = ((0x48D620, "enable"), (0x48D600, "disable"), (0x48D5A0, "factors"),
             (0x48D5D8, "cull face"), (0x48D5F0, "depth function"), (0x48D5F8, "depth mask"))
    for start, end in ((0xE1400, 0xE153C), (0xE1560, 0xE15B2), (0xD82D0, 0xD82E9),
                       (0xDBBA0, 0xDBE12), (0xDC350, 0xDC82D)):
        sample.cpu.mem_write(start, image[start:end])
    for index, (slot, operation) in enumerate(slots):
        callback = sample.exit + 0x210 + index * 0x10
        sample.put("Q", slot, callback)
        sample.stub(callback, lambda *_, op=operation: record(op))
    resources = sample.render_context + 0x100
    sample.put("Q", 0x4A4E80, resources)
    sample.put("I", resources + 0x18, 23)
    sample.put("2I", resources + 0x48, 42, 100)
    sample.put("Q", 0x48D618, sample.exit + 0x270)
    sample.stub(sample.exit + 0x270, draw)
    for address in (0xD7E00, 0x30D940, 0x30D9A0, 0x30D9F0, 0x30DA30, 0x30DA70):
        sample.stub(address, lambda *_: None)
    sample.cpu.ctl_flush_tb()

    straight = (0x302, 0x303)
    premultiplied = (1, 0x303)
    blend_seeds = (
        ((-1, -1), (*straight, 1, 0)),  # The first request writes both pairs even when live RGB matches.
        (straight, (*straight, *straight)),
        (straight, (*straight, 1, 0)),  # A cache hit leaves a different live alpha pair alone.
        (premultiplied, (*premultiplied, *premultiplied)),
    )
    dispositions = (("draw", {}), ("empty", {"entity_count": 0}),
                    ("unmatched", {"entity_count": 1}), ("not interacting", {"interacting": False}),
                    ("disabled", {"enabled": False}), ("missing association", {"slots": (-1,) * 6}),
                    ("missing player", {"player_ref": False}), ("missing world", {"world_ref": False}),
                    ("missing settings", {"settings_ref": False}))
    checked = 0
    for mode in (0, 1):
        case = next(case for case in cases if case.mode == mode and case.legacy == legacy)
        for depth_test, cull, function, write, blend, (cache, factors), (disposition, options) in product(
                range(2), range(2), (0x201, 0x207), range(2), (False, True), blend_seeds, dispositions):
            label = mode, depth_test, cull, function, write, blend, cache, factors, disposition
            incoming = depth_test, cull, function, write
            sample.put("3i", state + 0x44, blend, depth_test, cull)
            sample.put("2i", state + 0x58, *cache)
            sample.put("i", state + 0x68, function)
            sample.put("B", state + 0x70, write)
            driver_enabled, driver_factors = blend, factors
            commands.clear()
            expected = []
            outgoing = incoming
            outgoing_enabled, outgoing_cache, outgoing_factors = blend, cache, factors
            if disposition in ("draw", "empty", "unmatched"):
                if cull:
                    expected.append(("disable", 0xB44))
                if depth_test:
                    expected.append(("disable", 0xB71))
                if not blend:
                    expected.append(("enable", 0xBE2))
                if cache != straight:
                    expected.append(("factors", *straight))
                    outgoing_factors = straight * 2
                outgoing_enabled, outgoing_cache = True, straight
                outgoing = 0, 0, function, write
                if disposition == "draw":
                    if mode == 1:
                        expected.extend((("enable", 0xB44), ("factors", *premultiplied)))
                        outgoing = 0, 1, function, write
                        outgoing_cache, outgoing_factors = premultiplied, premultiplied * 2
                    count = 4 if mode == 1 else 100
                    expected.append(("draw", (5, count, 0x1403, 0), outgoing,
                                     (outgoing_enabled, *outgoing_cache), outgoing_enabled, outgoing_factors))

            assert (sample.run(case, **options) is not None) == (disposition == "draw"), label
            assert commands == expected and raster_state() == outgoing, (label, commands, raster_state())
            assert blend_state() == (outgoing_enabled, *outgoing_cache), (label, blend_state())
            assert (driver_enabled, driver_factors) == (outgoing_enabled, outgoing_factors), label
            checked += 1
    return checked


def check_marker_vertex_initialization(image):
    box = VertexInitReplay(image)
    box.run(0xd8422, 0xd85c6)  # Earlier XY-only VAO creates the shared quad index buffer.
    assert box.calls[-3:] == [("generate buffer", 102), ("bind buffer", 0x8893, 102), ("upload", 0x8893, 8, 0x88e4)]
    assert box.get("I", box.objects + 4) == (102,)
    assert box.get("4H", box.frame + 0x178) == (0, 1, 3, 2)
    box.calls.clear()
    assert box.run(0xd8751, 0xd88dc) == [
        ("generate VAO", 103), ("bind VAO", 103), ("generate buffer", 104),
        ("bind buffer", 0x8892, 104), ("upload", 0x8892, 64, 0x88e4),
        ("enable attribute", 0), ("attribute", 0, 2, 0x1406, 0, 16, 0),
        ("enable attribute", 1), ("attribute", 1, 2, 0x1406, 0, 16, 8), ("bind buffer", 0x8893, 102),
    ], box.calls
    assert box.get("2I", box.objects + 0x14) == (104, 103)
    assert box.get("16f", box.frame + 0x230) == (-1, 1, 0, 1, 1, 1, 1, 1, 1, -1, 1, 0, -1, -1, 0, 0)

    # The pulse block reads completed vectors. Supply three vertices and three indices.
    pulse = VertexInitReplay(image)
    pulse.put("2Q", pulse.frame + 0x40, pulse.heap, pulse.heap + 36)
    pulse.put("Q", pulse.frame + 0x60, pulse.heap + 64)
    pulse.set(UC_X86_REG_RSI, pulse.heap + 70)
    assert pulse.run(0xd9dad, 0xd9f25) == [
        ("generate VAO", 100), ("bind VAO", 100), ("generate buffer", 101),
        ("bind buffer", 0x8892, 101), ("upload", 0x8892, 36, 0x88e4),
        ("enable attribute", 0), ("attribute", 0, 3, 0x1406, 0, 12, 0),
        ("generate buffer", 102), ("bind buffer", 0x8893, 102), ("upload", 0x8893, 6, 0x88e4),
    ], pulse.calls
    assert pulse.get("4I", pulse.objects + 0x40) == (101, 102, 100, 3)

    for sample, start, end, vertex_array, count in ((box, 0xdc7b2, 0xdc7f5, 103, 4),
                                                    (pulse, 0xdbda8, 0xdbdf0, 100, 3)):
        sample.calls.clear()
        sample.put("Q", sample.window + 0x240, sample.context)
        sample.set(UC_X86_REG_RSI, sample.window)
        draw = sample.exit + 0x420
        sample.put("Q", 0x48d618, draw)
        sample.stub(draw, lambda *_, replay=sample: replay.record(
            "draw elements", UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))
        assert sample.run(start, end) == [("bind VAO", vertex_array), ("draw elements", 5, count, 0x1403, 0)], sample.calls
        assert sample.get("I", sample.window + 0x90) == (vertex_array,)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()

    cases = list(inputs())
    process = subprocess.run([str(args.native.resolve())], check=True, text=True, capture_output=True,
                             input="\n".join(case.native_input() for case in cases) + "\n")
    native_rows = [tuple(map(float, line.split())) for line in process.stdout.splitlines()]
    for image in args.images:
        raw = image.read_bytes()
        sample = MarkerReplay(raw)
        for case, native in zip(cases, native_rows, strict=True):
            original = sample.run(case)
            assert original is not None and sample.color == BASE_COLOR, case
            assert all(math.isclose(left, right, rel_tol=3e-15, abs_tol=3e-15)
                       for left, right in zip(original, native, strict=True)), (image, case, original, native)
        check_selection_and_color(sample, cases[0])
        version, = struct.unpack_from("<i", raw, 0x49e208)
        check_label_caches(sample, version < 37)
        check_marker_pose_cache(sample, version < 37)
        check_local_pitch_cache(MarkerReplay(raw), version < 37)
        raster_cases = check_marker_gl_state(raw, version < 37, cases)
        check_marker_vertex_initialization(raw)
        print(f"{image}: {len(cases)} geometry cases, 18 gate, selection and color checks, "
              f"label and pose caches, {raster_cases} GL raster and blend traces, and 2 vertex initialization-to-draw traces matched")


if __name__ == "__main__":
    main()
