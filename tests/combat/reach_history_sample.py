"""Replay module #32 position collection and rendering from both original images."""

import argparse
import sys
import math
from itertools import product
from pathlib import Path
import struct
import subprocess
from typing import NamedTuple

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.movement.fake_lag_sample import Case as TrailCase, IDENTITY, ORIGIN, RGB, TrailSample
from tests.visual.hud_blur_sample import StencilProbe
from tests.visual.item_esp_boxes_sample import CompositeDepthProbe


class Candidate(NamedTuple):
    id: int
    position: tuple[float, float, float]
    local: bool = False
    classified: bool = False
    name_excluded: bool = False
    team_object: bool = False
    team_name: bool = False


class ReachHistorySample(TrailSample):
    allocation_start = TrailSample.base + 0x48000
    allocation_size = 0x40000
    height = 2.0

    def __init__(self, image):
        self.gl = []
        super().__init__(image)
        self.cpu.mem_map(self.allocation_start, self.allocation_size)
        self.next_alloc = self.allocation_start
        self.stub(0x4226E0, lambda *_: None)
        self.stub(0x4643D0, self.move)
        self.stub(0x42DAE0, self.ceil)
        self.stub(0xB6E90, lambda *_: None)
        self.stub(0xE1580, lambda *_: None)
        for slot, field in ((0x1C8, "id"), (0xE8, "team_object"), (0xF0, "team_name")):
            address = self.exit + 0x240 + slot
            self.put("Q", self.player + 0x800 + slot, address)
            self.stub(address, lambda *_, field=field: self.entity(field))
        self.put("f", self.hud + 0xE8, 1.0)
        self.put("B", self.config + 0x2C8, 1)
        self.put("3f", self.config + 0x2F0, *RGB)
        self.put("Q", self.context + 0x38, self.context + 0x1B0)
        self.trace = []
        self.snapshots = []

    def stub(self, address, callback):
        if address in (0xE1400, 0xE1560, 0xE1580, 0xE15A0, 0xD31D0, 0xD1560):
            def log(*args):
                self.gl.append((address, self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8)))
                callback(*args)

            super().stub(address, log)
        else:
            super().stub(address, callback)

    def candidate_flag(self, register, field):
        index = (self.reg(register) - self.candidates) // 16
        self.calls.append((field, index))
        self.set(UC_X86_REG_RAX, int(getattr(self.players[index], field)))

    def entity(self, field):
        index = self.reg(UC_X86_REG_RDX) - 2
        self.calls.append((field, index))
        self.set(UC_X86_REG_RAX, int(getattr(self.players[index], field)) & 0xFFFFFFFF)

    def allocate(self, *_):
        size = self.reg(UC_X86_REG_RCX)
        address = self.next_alloc
        self.next_alloc += (size + 15) & ~15
        assert size and self.next_alloc <= self.allocation_start + self.allocation_size
        self.cpu.mem_write(address, bytes(size))
        self.set(UC_X86_REG_RAX, address)

    def move(self, *_):
        dest, source, size = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        if size:
            self.cpu.mem_write(dest, bytes(self.cpu.mem_read(source, size)))
        self.set(UC_X86_REG_RAX, dest)

    def ceil(self, *_):
        value = math.ceil(self.float_arg(UC_X86_REG_XMM0))
        self.set(UC_X86_REG_XMM0, struct.unpack("<I", struct.pack("<f", value))[0])

    def configure_exclusions(self, classify=False, roster=False, team_object=False, team_name=False):
        for address, enabled in ((0x618, classify), (0x625, classify), (0x6A5, roster),
                                 (0x6B9, team_object or team_name), (0x6A8, team_object), (0x6A9, team_name)):
            self.put("B", self.config + address, enabled)
        self.exclusions = (classify, roster, team_object, team_name)

    def frame_players(self, players, local=(0, 0, 0), missing=-1):
        self.frame(missing)
        self.players = players
        self.calls = []
        self.put("3d", self.player + 0x140, *local)
        self.put("2Q", self.context + 0x1B0, self.candidates, self.candidates + 16 * len(players))
        for index, candidate in enumerate(players):
            wrapper = self.candidates + 0x100 + index * 0x200
            self.put("2Q", self.candidates + 16 * index, wrapper, 0)
            self.put("2Q", wrapper, self.player + 0x500, 1 if candidate.local else index + 2)
            self.put("i", wrapper + 0xE0, -1)
            self.put("B", wrapper + 0x19F, 0xFF)
            self.put("f", wrapper + 0x104, self.height)
            self.put("6d", wrapper + 0x140, *candidate.position, *candidate.position)

    def histories(self):
        node, count = self.get("2Q", self.hud + 0xD8)
        result = {}
        while node:
            ident, = self.get("i", node + 0x10)
            begin, end, capacity = self.get("3Q", node + 0x18)
            assert begin <= end <= capacity and (end - begin) % 24 == 0 and ident not in result
            result[ident] = tuple(self.get("3d", pointer) for pointer in range(begin, end, 24))
            node, = self.get("Q", node)
        assert len(result) == count
        return result

    def remember(self, command, outcome):
        self.trace.append(" ".join(map(str, command)))
        self.snapshots.append(outcome)

    def collect(self, label, expected, *players, local=(0, 0, 0), limit=2, adaptive=False,
                missing=-1, outer=False, enabled=True, selection_range=3.0):
        self.frame_players(players, local, missing)
        self.put("i", self.config + 0x2E8, limit)
        self.put("B", self.config + 0x2EC, adaptive)
        self.put("B", self.config + 0x2C8, enabled)
        self.put("f", self.hud + 0xAF8, selection_range)
        previous = self.get("3d", self.hud + 0xF0)
        self.call(0xB5BF0 if outer else 0xB5E20, self.hud, self.context)
        histories = self.histories()
        assert histories == expected, (label, histories, expected)
        if outer and (missing >= 0 or not enabled):
            self.remember(("C",), histories)
            assert self.get("3d", self.hud + 0xF0) == previous, label
        elif missing >= 0:
            self.remember(("R",), histories)
            assert self.get("3d", self.hud + 0xF0) == (0, 0, 0), label
        else:
            classify, roster, team_object, team_name = self.exclusions
            candidates = (value for p in players for value in (
                p.id, int(not (p.local or (classify and p.classified) or (roster and p.name_excluded) or
                               (team_object and p.team_object) or (team_name and p.team_name))), *p.position
            ))
            self.remember(("S", selection_range, limit, int(adaptive), *local, len(players), *candidates), histories)
            assert self.get("3d", self.hud + 0xF0) == (local if limit > 0 else (0, 0, 0)), label

    def disable(self):
        previous = self.get("3d", self.hud + 0xF0)
        self.call(0xB5AD0, self.hud)
        assert self.histories() == {}
        assert self.get("3d", self.hud + 0xF0) == previous
        assert self.get("f", self.hud + 0xB08) == (3.0,)
        self.remember(("C",), {})

    def draw_histories(self, players, effect=1, gate=None, origin=(0, 0, 0)):
        self.gl = []
        self.draws = self.composites = 0
        self.models, self.colors, self.uniforms = [], [], []
        self.frame_players(players)
        self.put("B", self.context + 0x64, gate != "interactive")
        self.put("Q", self.context + 0x130, 0 if gate == "camera" else self.camera)
        self.put("B", self.config + 0x2ED, gate != "display")
        self.put("i", self.config + 0x2E8, 0 if gate == "length" else 5)
        self.put("i", self.config + 0x6C4, effect)
        self.put("3d", self.origin, *origin)
        self.put("2Q", self.render + 0x20, 0, 1)
        self.put("16d", self.matrix_page, *IDENTITY)
        self.call(0xB9210, self.hud, self.context, self.render, self.origin)
        assert self.draws == len(self.models) == len(self.colors)
        assert self.get("Q", self.render + 0x28) == (1,)
        if gate is None:
            ids = tuple(player.id for player in players if not player.local)
            self.remember(("D", *origin, self.height, len(ids), *ids), self.models)
        return self.models, self.colors, self.composites


def candidate(ident, position, **kwargs):
    xyz = (position, 0, 0) if isinstance(position, (int, float)) else position
    return Candidate(ident, xyz, **kwargs)


def repeated_axis(x, *more):
    return tuple((value, 0, 0) for value in (x, *more))


def near(actual, expected, tolerance=1e-12):
    if math.isnan(expected):
        return math.isnan(actual)
    return math.isclose(actual, expected, rel_tol=tolerance, abs_tol=tolerance)


def assert_near(actual, expected, label, tolerance=1e-12):
    assert len(actual) == len(expected) and all(near(a, b, tolerance) for a, b in zip(actual, expected)), (
        label, actual, expected)


def verify(sample):
    s = sample.collect
    p = candidate
    xyz = repeated_axis
    sample.configure_exclusions()
    s("inclusive distance and self filter", {2: xyz(9), -5: xyz(8)},
      p(2, 9), p(3, 9.000001), p(4, 1, local=True), p(-5, 8))
    s("duplicate write", {2: xyz(9, 8), -5: xyz(8, 8)}, p(2, 8), p(-5, 8))
    s("closer and equal reset", {2: xyz(7), -5: xyz(8)}, p(2, 7), p(-5, 8), adaptive=True)
    s("farther appends and absent ID is erased", {2: xyz(7, 8)}, p(2, 8), adaptive=True)
    s("history at capacity", {2: xyz(7, 8, 9)}, p(2, 9))
    s("drop oldest", {2: xyz(8, 9, 7)}, p(2, 7))
    s("shrink history", {2: xyz(7, 6)}, p(2, 6), limit=1)
    s("previous local participates in reset", {2: xyz(6)}, p(2, 6), local=(1, 0, 0), limit=1, adaptive=True)
    s("empty current list", {}, local=(1, 2, 3))
    s("new record after re-entry", {3: xyz(2)}, p(3, 2), local=(1, 2, 3))
    s("outer guard clears history only", {}, p(3, 2), local=(2, 2, 3), outer=True, missing=0)
    s("inner guard zeros previous local", {}, p(3, 2), local=(2, 2, 3), missing=0)
    s("before lifecycle disable", {3: xyz(2)}, p(3, 2), local=(1, 2, 3))
    sample.disable()
    s("nonpositive length", {}, p(3, 2), local=(2, 2, 3), limit=-1)
    s("feature disabled in outer guard", {}, p(3, 2), local=(2, 2, 3), outer=True, enabled=False)
    s("internal sampled range changes radius", {7: xyz(6)}, p(7, 6), p(8, 6.000001), selection_range=2.0)
    s("repeated ID in one frame", {-2147483648: xyz(2, 3)}, p(-2147483648, 2), p(-2147483648, 3))

    sample.configure_exclusions(classify=True, roster=True, team_object=True, team_name=True)
    s("ordered shared filters", {6: xyz(2)}, p(3, 1, team_object=True), p(4, 1, classified=True),
      p(5, 1, name_excluded=True), p(6, 2), p(9, 1, team_name=True))
    assert sample.calls == [
        ("classified", 0), ("name_excluded", 0), ("team_object", 0), ("team_name", 0),
        ("classified", 1), ("classified", 2), ("name_excluded", 2),
        ("classified", 3), ("name_excluded", 3), ("team_object", 3), ("team_name", 3), ("id", 3),
        ("classified", 4), ("name_excluded", 4), ("team_object", 4), ("team_name", 4),
    ], sample.calls
    sample.configure_exclusions()
    a, b, c = (1, 2, 3), (2, 3, 4), (2, 5, 4)
    x, y = (0, 2, 1), (2, 1, 1)
    first_path, second_path = (a, b, b, c), (x, x, x, y)
    for count, (first, second) in enumerate(zip(first_path, second_path), 1):
        s("render history", {2: first_path[:count], 3: second_path[:count]}, p(2, first), p(3, second), limit=5)
    player_list = p(3, y), p(4, y), p(2, c), p(2, c, local=True)
    origin = (0.5, 1.25, -0.5)
    matrices, colors, count = sample.draw_histories(player_list, origin=origin)
    assert count == 0 and len(matrices) == 3
    assert [(address, a & 0xFFFFFFFF, b & 0xFF) for address, a, b in sample.gl
            if address == 0xE1400] == [
                (0xE1400, 0xDE1, 0), (0xE1400, 0xB44, 0), (0xE1400, 0xB50, 0),
                (0xE1400, 0xB71, 1), (0xE1400, 0xBE2, 1), (0xE1400, 0xB20, 1),
            ]
    assert any(address == 0xE1580 and argument == 0x207 for address, argument, _ in sample.gl)
    assert any(address == 0xE15A0 and argument & 0xFF == 1 for address, argument, _ in sample.gl)
    assert any(address == 0xE1560 and (a, b) == (0x302, 0x303) for address, a, b in sample.gl)
    outlined, outline_colors, count = sample.draw_histories(player_list, effect=0, origin=origin)
    assert count == 1 and matrices == outlined
    assert any(address == 0xE1560 and (a, b) == (1, 0x303) for address, a, b in sample.gl)
    for color, outline_color in zip(colors, outline_colors):
        assert_near(color, (*RGB, 0.5), "direct color", tolerance=1e-7)
        assert_near(outline_color, (*RGB, 1.0), "outline color", tolerance=1e-7)
    segments = ((x, y), (a, b), (b, c))
    box_width = struct.unpack("<f", struct.pack("<f", 0.05))[0]
    for matrix, (start, end) in zip(matrices, segments):
        center = tuple(matrix[i + 12] + (matrix[i] + matrix[i + 4] + matrix[i + 8]) * 0.5 for i in range(3))
        expected = tuple((a + b) * 0.5 - view + (sample.height * 0.5 if i == 1 else 0)
                         for i, (a, b, view) in enumerate(zip(start, end, origin)))
        lengths = tuple(math.hypot(*matrix[i:i + 3]) for i in (0, 4, 8))
        assert_near(center, expected, "camera-relative segment center")
        assert_near(lengths, (box_width, box_width, math.dist(start, end)), "segment dimensions", tolerance=1e-7)
    for gate in ("interactive", "camera", "display", "length"):
        assert sample.draw_histories(player_list, gate=gate) == ([], [], 0) and not sample.gl
    assert sample.draw_histories((), effect=0) == ([], [], 1)
    s("single record draws no box", {2: (a,)}, p(2, a), adaptive=True)
    assert sample.draw_histories((p(2, a),)) == ([], [], 0)
    parallel = (a[0], a[1], a[2] + 1)
    s("pure Z segment", {2: (a, parallel)}, p(2, parallel))
    matrices, _, _ = sample.draw_histories((p(2, parallel),))
    assert len(matrices) == 1 and any(math.isnan(element) for element in matrices[0])


class ReachGraphicsSample(ReachHistorySample):
    def matrix(self, *args):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        if caller not in (0xd27dd, 0xd2817):  # The compositor also uploads its own matrices.
            super().matrix(*args)

    def restore_raster_bridges(self, image):
        for start, end in ((0xe1400, 0xe153c), (0xe1560, 0xe157f), (0xe1580, 0xe1592),
                           (0xe15a0, 0xe15b2), (0xd82d0, 0xd82e9)):
            self.cpu.mem_write(start, image[start:end])


def verify_graphics_state(image):
    version, = struct.unpack_from("<i", image, 0x49e208)
    assert struct.unpack_from("<Q", image, 0x48d5a0) == struct.unpack_from("<Q", image, 0x10c9010)
    sample = ReachGraphicsSample(image)
    sample.put("i", sample.version_slot, version)
    # Populate one retained history directly for the passive renderer.
    buckets, sentinel, node, points = (sample.allocation_start + offset for offset in
                                       (0x1000, 0x1100, 0x1200, 0x1300))
    sample.put("4Q", sample.hud + 0xc8, buckets, 1, node, 1)
    sample.put("Q", buckets, sentinel)
    sample.put("Q", sentinel, node)
    sample.put("2Qi4x3Q", node, 0, 7, 7, points, points + 48, points + 48)

    probe = CompositeDepthProbe(sample, image, sample.draw)
    source, = sample.get("Q", sample.graphics + 0xe0)
    sample.put("2i", source + 0x20, 96, 64)
    for queue in (sample.render, sample.render + 0x30):
        table, = sample.get("Q", queue + 8)
        page, = sample.get("Q", table)
        sample.put("16d", page, *IDENTITY)
    cube, = sample.get("Q", 0x4a4e80)
    sample.put("I", cube + 0x24, 74)

    state = sample.render + 0x130
    straight = (0x302, 0x303)
    premultiplied = (1, 0x303)
    commands = []
    depth_test_trace = []
    depth_test_enabled = False
    composing = False

    def record(operation):
        nonlocal depth_test_enabled
        value = sample.reg(UC_X86_REG_RCX)
        if value == 0xb71 and operation in ("enable", "disable"):
            depth_test_enabled = operation == "enable"
            caller, = sample.get("Q", sample.reg(UC_X86_REG_RSP))
            depth_test_trace.append(("toggle", caller - 5, depth_test_enabled))
        if composing and operation != "factors" and value != 0xbe2:
            return
        args = (value & 0xff if operation == "depth mask" else value,)
        if operation == "factors":
            args += (sample.reg(UC_X86_REG_RDX),)
        commands.append((operation, *args))

    slots = ((0x48d620, "enable"), (0x48d600, "disable"), (0x48d5a0, "factors"),
             (0x48d5f8, "depth mask"), (0x48d5f0, "depth function"))
    sample.put("Q", 0x48d5f0, sample.exit + 0x1000)
    sample.stub(sample.exit + 0x1000, lambda *_: None)
    for slot, operation in slots:
        callback, = sample.get("Q", slot)
        sample.cpu.hook_add(UC_HOOK_CODE, lambda *_, op=operation: record(op), begin=callback, end=callback)

    def blend_state():
        return (*sample.get("i", state + 0x44), *sample.get("2i", state + 0x58))

    def submit(operation):
        nonlocal composing
        commands.append((operation, *sample.get("B", state + 0x70), *blend_state()))
        if operation == "composite":
            composing = True
            depth_test_trace.append(("composite", depth_test_enabled))

    def draw(*_):
        caller, = sample.get("Q", sample.reg(UC_X86_REG_RSP))
        operation = "quad" if caller == 0xd28c6 else "draw"
        if operation == "draw":
            submit(operation)
        else:
            assert blend_state() == (1, *premultiplied)
        assert sample.get("i", state + 0x48) == (depth_test_enabled,)
        depth_test_trace.append((operation, depth_test_enabled))

    draw_entry, = sample.get("Q", 0x48d618)
    sample.cpu.hook_add(UC_HOOK_CODE, draw, begin=draw_entry, end=draw_entry)
    stencil = StencilProbe(sample)
    stencil.watch_draw(0x48d618)
    for address, operation in ((0xd31d0, "bind"), (0xd1560, "restore"), (0xd2500, "composite")):
        sample.cpu.hook_add(UC_HOOK_CODE, lambda *_, op=operation: submit(op), begin=address, end=address)
    sample.trace_depth_requests(commands)
    sample.cpu.ctl_flush_tb()

    gates = ("interactive", "camera", "display", "length")
    dispositions = ("segment", "repeated record", "no players", *gates)
    blend_inputs = ((0, 0, (-1, -1)), (1, 0, straight), (0, 1, straight),
                    (1, 1, premultiplied), (1, 1, (straight[0], 0)),
                    (-1, 0, straight), (-1, 1, straight))
    for effect, incoming_test, case, (enabled, sampled, factors) in product(
        (1, 0), (False, True), dispositions, blend_inputs
    ):
        commands.clear()
        depth_test_trace.clear()
        depth_test_enabled, composing = incoming_test, False
        incoming_mask = int(not incoming_test)
        probe.begin(incoming_mask)
        stencil.begin(sample.render, incoming_test)
        sample.put("2i", state + 0x34, 0, 1)
        sample.put("i", state + 0x18, sampled)
        sample.put("3i", state + 0x44, enabled, incoming_test, 1)
        sample.put("i", state + 0xb0, 1)
        sample.put("2i", state + 0x58, *factors)
        sample.put("I", state + 0x68, 0x201)
        end_x = -0.4 if case == "repeated record" else 0.4
        sample.put("6d", points, -0.4, 0, 0, end_x, 0, 0)
        players = () if case == "no players" else (candidate(7, end_x),)
        gate = case if case in gates else None
        matrices, colors, composites = sample.draw_histories(players, effect=effect, gate=gate)
        label = (version, effect, incoming_test, case, enabled, sampled, factors)
        if gate:
            assert (matrices, colors, composites) == ([], [], 0) and not commands, (label, commands)
            assert not depth_test_trace and not probe.trace, label
            assert sample.get("B", state + 0x70) == (incoming_mask,), label
            assert sample.get("i", state + 0x48) == (incoming_test,), label
            assert blend_state() == (enabled, *factors), label
            stencil.verify(incoming_test, ())
            continue
        geometry = case == "segment"
        assert len(matrices) == int(geometry) and composites == int(effect == 0), label
        if geometry:
            assert_near(colors[0], (*RGB, 0.5 if effect else 1.0), "graphics color", tolerance=1e-7)

        legacy = version <= 36
        expected = [("disable", 0xde1)] if legacy else []
        expected.append(("disable", 0xb44))
        if legacy:
            expected.append(("disable", 0xb50))
        if not incoming_test:
            expected.append(("enable", 0xb71))
        expected.append(("depth request", 0xb9315, 1))
        if not incoming_mask:
            expected.append(("depth mask", 1))
        expected.append(("depth function", 0x207))
        if factors != straight:
            expected.append(("factors", *straight))
        if (sampled if enabled == -1 else enabled) != 1:
            expected.append(("enable", 0xbe2))
        if legacy:
            expected.append(("enable", 0xb20))
        if effect == 0:
            expected.append(("bind", 1, 1, *straight))
        if geometry:
            expected.append(("draw", 1, 1, *straight))
        if effect == 0:
            expected += [("restore", 1, 1, *straight),
                         ("factors", *premultiplied), ("composite", 1, 1, *premultiplied),
                         ("depth request", 0xd2833, 0), ("depth request", 0xd2908, 1)]
        assert commands == expected, (label, commands)
        expected_composite = [] if incoming_mask else [("write", 1)]
        expected_test = [] if incoming_test else [("toggle", 0xb930b, True)]
        if geometry:
            expected_test.append(("draw", True))
        if effect == 0:
            expected_composite += [("composite", 0xb9ded, 1), ("write", 0), ("quad", 0), ("write", 1)]
            expected_test += [("composite", True), ("toggle", 0xd2829, False), ("quad", False)]
        assert probe.trace == expected_composite, (label, probe.trace)
        assert depth_test_trace == expected_test, (label, depth_test_trace)
        assert depth_test_enabled == bool(effect) and sample.get("i", state + 0x48) == (bool(effect),), label
        assert probe.mask == 1 and sample.get("B", state + 0x70) == (1,), label
        assert blend_state() == (1, *(straight if effect else premultiplied)), label
        stencil.verify(incoming_test, (4,) * geometry + (5,) * (effect == 0))

    # Position Trail shares the same cube and outline driver submissions.
    for enabled, effect in product((False, True), (1, 0)):
        depth_test_enabled, composing = True, False
        probe.begin(1, depth_test=1)
        stencil.begin(sample.render, enabled)
        sample.put("Q", sample.render + 0x58, 1)
        trail = TrailCase(1, 1, effect, -1, version, 1.62, (ORIGIN,))
        sample.render_case(trail)
        stencil.verify(enabled, (4,) if effect else (4, 4, 5))
    return 4 * len(dispositions) * len(blend_inputs) + 4


def parse_real(value):
    if value.lower().lstrip("+-").startswith("nan"):
        return float("nan")
    return float(value)


def compare_native(executable, sample):
    completed = subprocess.run([str(executable.resolve())], input="\n".join(sample.trace) + "\n",
                               check=True, capture_output=True, text=True)
    outputs = completed.stdout.splitlines()
    assert len(outputs) == len(sample.snapshots), completed.stdout
    for command, actual, expected in zip(sample.trace, outputs, sample.snapshots, strict=True):
        fields = actual.split()
        if command.startswith("D "):
            assert int(fields[0]) == len(expected), (command, actual, expected)
            values = tuple(parse_real(field) for field in fields[1:])
            assert_near(values, tuple(value for model in expected for value in model), command, tolerance=1e-11)
        else:
            expected_fields = tuple(value for ident, points in sorted(expected.items())
                                    for value in (ident, len(points), *(axis for point in points for axis in point)))
            assert int(fields[0]) == len(expected), (command, actual, expected)
            assert tuple(map(parse_real, fields[1:])) == expected_fields, (command, actual, expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    for image in args.images:
        data = image.read_bytes()
        sample = ReachHistorySample(data)
        verify(sample)
        if args.native:
            compare_native(args.native, sample)
        graphics_cases = verify_graphics_state(data)
        print(f"{image}: {len(sample.snapshots)} collection and rendering snapshots and "
              f"{graphics_cases} GL bridge traces verified")


if __name__ == "__main__":
    main()
