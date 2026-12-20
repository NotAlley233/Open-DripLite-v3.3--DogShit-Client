"""Compare module 3 world-line matrix, color and draw submissions in both captures."""

import argparse
import sys
from dataclasses import dataclass, replace
from itertools import product
import math
from pathlib import Path
import random
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDI,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_blur_sample import StencilProbe
from tests.visual.tracers_arrows_sample import ASSOCIATED, FIXED, ROSTER, TEAMMATE, Case as ArrowCase
from tests.visual.player_esp_skeleton_sample import SkeletonSample


VIEW = (1.25, 0.25, 0.125, 0, 0.125, 0.875, -0.25, 0, -0.5, 0, 1, 0, 1.5, -3.25, 7, 1)
UNBOBBED = (0.5, 0.25, 0, 0, 0, 0.875, -0.25, 0, -0.5, 0, 1, 0, -0.5, -1.75, -4, 1)
FLOAT_MAX = 3.4028234663852886e38


@dataclass(frozen=True)
class Case:
    player: ArrowCase = ArrowCase(mode=0)
    view: tuple = VIEW
    unbobbed: tuple = UNBOBBED
    perspective: int = 0
    player_view: int = 1
    bobbing: int = 0
    yaw: float = 37.5
    pitch: float = -13
    phase: float = 3.875
    previous_phase: float = 3.25
    amplitude: float = 0.625
    previous_amplitude: float = 0.3125
    cold_history: int = 0

    def trace(self, version):
        player = self.player
        use_bob = self.player_view and self.bobbing
        legacy_unbobbed = int(version < 24 and use_bob)
        phase = self.phase
        previous_phase = self.previous_phase
        if version >= 53 and self.cold_history:
            phase = 0
            previous_phase = 0
        return (version, self.perspective, use_bob, legacy_unbobbed, player.partial, player.eye, self.yaw, self.pitch,
                phase, previous_phase, self.amplitude, self.previous_amplitude, player.mode, player.limit,
                player.show, player.distance_color, player.pulse, player.hide, player.fixed, player.roster_color,
                player.teammate_color, *self.view, *(self.unbobbed if legacy_unbobbed else ()), *player.position,
                *player.previous, player.sq, player.range_sq, player.body, player.sneaking, player.invisible,
                player.roster, player.teammate, player.associated, *player.dynamic, *FIXED, *ROSTER, *TEAMMATE,
                *ASSOCIATED)


class TracerSample(SkeletonSample):
    wrapper_table = SkeletonSample.base + 0x1A000
    renderer_ref = SkeletonSample.base + 0x1B000
    view_ref = SkeletonSample.base + 0x1C000
    options_ref = SkeletonSample.base + 0x1D000
    local_ref = SkeletonSample.base + 0x1E000
    version = SkeletonSample.base + 0x1F000
    push = SkeletonSample.exit + 0x210
    pop = SkeletonSample.exit + 0x220
    get_matrix = SkeletonSample.exit + 0x230
    camera_setup = SkeletonSample.exit + 0x240
    bob_option = SkeletonSample.exit + 0x250
    current_phase = SkeletonSample.exit + 0x260
    previous_phase = SkeletonSample.exit + 0x270
    current_amplitude = SkeletonSample.exit + 0x280
    previous_amplitude = SkeletonSample.exit + 0x290
    missing_renderer = SkeletonSample.exit + 0x2A0

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x465210, self.version)
        self.put("Q", self.context + 0x18, self.local_ref)
        self.put("Q", self.context + 0x28, self.options_ref)
        self.put("Q", self.window + 0x50, self.renderer_ref)
        self.put("2Q", self.renderer_ref, self.renderer_ref + 0x100, 1)
        self.put("Q", self.renderer_ref + 0x100, self.wrapper_table)
        self.put("Q", self.options_ref, self.options_ref + 0x100)
        self.put("2Q", self.options_ref + 0x100, self.options_ref + 0x500, 2)
        self.put("Q", self.options_ref + 0x500, self.wrapper_table + 0x100)
        self.put("Q", self.local_ref, self.local_ref + 0x100)
        self.put("d", self.local_ref + 0x248, 12.5)
        self.put("Q", self.view_ref, self.view_ref + 0x100)
        self.put("2Q", self.view_ref + 0x100, self.view_ref + 0x500, 3)
        self.put("Q", self.view_ref + 0x500, self.wrapper_table + 0x300)
        self.put("Q", self.wrapper_table + 0x10, self.camera_setup)
        self.put("Q", self.wrapper_table + 0x148, self.bob_option)
        self.put("Q", self.window + 0x300 + 0x110, self.missing_renderer)
        self.put("4Q", self.wrapper_table + 0x5F8, self.current_phase, self.previous_phase,
                 self.current_amplitude, self.previous_amplitude)
        for slot, callback, event in ((0x48D698, self.push, "push"), (0x48D690, self.pop, "pop")):
            self.put("Q", slot, callback)
            self.stub(callback, lambda *_, event=event: self.host_events.append(event))
        self.put("Q", 0x48D640, self.get_matrix)
        self.stub(0xDFB20, lambda *_: None)
        self.stub(0xE15A0, lambda *_: None)
        self.stub(0x464620, lambda *_: self.set(UC_X86_REG_RAX, self.heap))
        self.stub(self.get_matrix, self.capture_matrix)
        self.stub(self.bob_option, self.set_bob_option)
        self.stub(self.camera_setup, lambda *_: self.host_events.append("camera"))
        self.stub(self.missing_renderer, lambda *_: self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0))
        for slot, field in ((self.current_phase, "phase"), (self.previous_phase, "previous_phase"),
                            (self.current_amplitude, "amplitude"), (self.previous_amplitude, "previous_amplitude")):
            self.stub(slot, lambda *_, field=field: self.float_result(getattr(self.case, field)))

    def capture_matrix(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 0xBA6
        self.put("16d", self.reg(UC_X86_REG_RDX), *self.case.unbobbed)
        self.host_events.append("matrix")

    def set_bob_option(self, *_):
        self.host_events.append("bob-on" if self.reg(UC_X86_REG_R8) & 0xFF else "bob-off")

    def draw_box(self, *_):
        assert tuple(self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX,
                                               UC_X86_REG_R8, UC_X86_REG_R9)) == (1, 2, 0x1403, 0)
        narrowed = struct.unpack("<16f", struct.pack("<16f", *self.model))
        self.draws.append((*narrowed, *self.color))

    def run(self, case, version, *, records=1, no_renderer=False):
        self.case = case
        player = case.player
        self.draws = []
        self.host_events = []
        self.put("i", self.version, version)
        self.put("Q", self.window + 0x50, 0 if no_renderer else self.renderer_ref)
        self.put("B", self.options_ref + 0x3B0, case.bobbing)
        self.put("B", self.view_ref + 0x296, case.player_view)
        history = (FLOAT_MAX,) * 4 if case.cold_history else (
            case.phase, case.previous_phase, case.amplitude, case.previous_amplitude)
        self.put("4f", self.view_ref + 0x20C, *history)
        self.put("16d", self.matrix_block, *case.view)
        self.put("ii3Bx3fBB", self.config + 0x33C, player.mode, player.limit, player.show, player.distance_color,
                 player.fixed, *FIXED, player.hide, player.pulse)
        self.put("B", self.config + 0x695, player.roster_color)
        self.put("B", self.config + 0x6AA, player.teammate_color)
        for offset, color in ((0x688, ASSOCIATED), (0x698, ROSTER), (0x6AC, TEAMMATE)):
            self.put("3f", self.config + offset, *color)
        self.put("2Q", self.module + 0x258, self.record, self.record + records * 0x100)
        self.put("3f", self.record + 0x60, *player.dynamic)
        self.put("8d", self.record + 0x70, *player.position, *player.previous, player.sq, player.range_sq)
        self.put("fB", self.record + 0xE8, player.body, player.sneaking)
        self.put("4B", self.record + 0xF2, player.teammate, player.roster, player.associated, player.invisible)
        for offset in range(0x100, records * 0x100, 0x100):
            self.put("3f", self.record + offset + 0x60, 0.05 + offset / 1000, 0.25, 0.875)
            self.put("8d", self.record + offset + 0x70, *player.position, *player.previous, player.sq, player.range_sq)
            self.put("fB", self.record + offset + 0xE8, player.body, player.sneaking)
            self.put("4B", self.record + offset + 0xF2, 0, 0, 0, 0)
        self.put("f", self.context + 0x58, player.partial)
        self.put("3Q", self.stack, self.exit, 0, 0)
        self.put("4f", self.stack + 0x38, case.yaw, 0, case.pitch, 0)
        self.put("fi", self.stack + 0x48, player.eye, 0)
        self.put("i", self.stack + 0x50, case.perspective)
        self.put("2Q", self.stack + 0x28, self.view_ref, self.origin)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, self.render)
        self.set(UC_X86_REG_R9, self.module + 0x258)
        self.cpu.emu_start(0xC3300, self.exit, count=150000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        assert self.get("Q", self.render + 0x28) == (1,)
        assert self.get("16d", self.matrix_block) == case.view
        if not no_renderer and player.mode == 0 and version < 24 and case.player_view and case.bobbing:
            assert self.get("B", self.options_ref + 0x3B0) == (1,)
            assert self.host_events == ["bob-off", "push", "camera", "matrix", "pop", "bob-on"]
        else:
            assert not self.host_events
        return self.draws


class TracerCameraSetupSample(TracerSample):
    view_override = TracerSample.base + 0x21000
    camera_method = 0x12ABC

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x49ED50, self.view_override)
        self.put("Q", self.wrapper_table + 0x10, 0xEFAC0)
        self.put("Q", self.renderer_ref + 0x128, self.camera_method)
        self.stub(0xF05F0, self.call_camera)

    def override_state(self):
        return (self.get("3B", self.view_override + 0x98), self.get("3B", self.view_override + 0xCD),
                self.get("2d", self.view_override + 0xA0), self.get("2i", self.view_override + 0xB0),
                self.get("4f", self.view_override + 0xBC))

    def call_camera(self, *_):
        assert self.reg(UC_X86_REG_RDX) == 1
        assert self.reg(UC_X86_REG_R8) == self.camera_method
        expected_partial = struct.unpack("<Q", struct.pack("<d", self.case.player.partial))[0]
        assert self.reg(UC_X86_REG_R9) == expected_partial
        assert self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28) == (0,)
        assert self.get("B", self.options_ref + 0x3B0) == (0,)
        self.at_camera = self.override_state()
        self.host_events.append("camera")

    def check_rearm(self):
        for selection, enabled, active in product((15, 54), (0, 1), (0, 1)):
            self.put("B", self.view_override + 0x84, enabled)
            self.put("B", self.view_override + 0xCC, active)
            self.put("3B", self.view_override + 0x98, 1, 1, 1)
            self.put("3B", self.view_override + 0xCD, 0, 0, 1)
            self.put("2d", self.view_override + 0xA0, 3.25, 5.125)
            self.put("2i", self.view_override + 0xB0, 48, -26)
            self.put("4f", self.view_override + 0xBC, 35, 12, 62, 28)
            before = self.override_state()
            expected = (before[0], (1, 1, 0), *before[2:]) if selection == 15 and enabled and active else before
            self.at_camera = None
            assert len(self.run(Case(bobbing=1), selection)) == 1
            assert self.at_camera == (expected if selection == 15 else None)
            assert self.override_state() == expected
        return 8


def cases(version):
    for perspective, player_view, bobbing, cold, eye in product(range(3), (0, 1), (0, 1), (0, 1), (0, 1.5)):
        yield Case(ArrowCase(mode=0, eye=eye), perspective=perspective, player_view=player_view,
                   bobbing=bobbing, cold_history=cold)
    for distance, flags, override in product((0, 225, 450, 562.5, 775, 900, 1234), range(8), range(8)):
        player = ArrowCase(mode=0, sq=distance, associated=(flags >> 2) & 1, teammate=(flags >> 1) & 1,
                           roster=flags & 1, teammate_color=(override >> 2) & 1, roster_color=(override >> 1) & 1,
                           distance_color=override & 1, pulse=1, hide=1)
        yield Case(player, perspective=1)
    for mode, limit, distance, show, invisible in product((0, 1, 2), (0, 10, -10, 46341), (0, 100, 100.01),
                                                          (0, 1), (0, 1)):
        yield Case(ArrowCase(mode=mode, limit=limit, range_sq=distance, show=show, invisible=invisible, fixed=1))
    randomizer = random.Random(version)
    for _ in range(80):
        player = ArrowCase(mode=0, partial=randomizer.uniform(0, 1), eye=randomizer.uniform(0, 2),
                           position=tuple(randomizer.uniform(-25, 25) for _ in range(3)),
                           previous=tuple(randomizer.uniform(-25, 25) for _ in range(3)))
        yield Case(player, bobbing=1, yaw=randomizer.uniform(-180, 180), pitch=randomizer.uniform(-89, 89),
                   phase=randomizer.uniform(0, 100), previous_phase=randomizer.uniform(0, 100))


def compare(trace, sample, inputs, path):
    native = subprocess.run([str(trace.resolve())],
                            input="\n".join(" ".join(map(str, case.trace(version))) for case, version in inputs),
                            capture_output=True, text=True, check=True)
    submissions = 0
    for (case, version), line in zip(inputs, native.stdout.splitlines(), strict=True):
        expected = sample.run(case, version)
        marker, *actual = map(float, line.split())
        assert marker == len(expected), (path, version, case, actual, expected)
        if expected:
            assert len(actual) == len(expected[0])
            assert all(math.isclose(a, e, abs_tol=3e-5, rel_tol=3e-6)
                       for a, e in zip(actual, expected[0], strict=True)), (path, version, case, actual, expected)
        submissions += len(expected)
    return submissions


def check_raster_state(image, version):
    sample = TracerSample(image)
    commands = []

    def record(operation):
        first = sample.reg(UC_X86_REG_RCX)
        args = (first,)
        if operation == "factors":
            args += (sample.reg(UC_X86_REG_RDX),)
        elif operation == "depth mask":
            args = (first & 0xFF,)
        commands.append((operation, *args))

    for start, end in ((0xE1400, 0xE153C), (0xE1560, 0xE157F), (0xE15A0, 0xE15B2), (0xD82D0, 0xD82E9)):
        sample.cpu.mem_write(start, image[start:end])
    slots = ((0x48d620, 0x10c9090, "enable"), (0x48d600, 0x10c9070, "disable"),
             (0x48d5a0, 0x10c9010, "factors"), (0x48d5f8, 0x10c9068, "depth mask"),
             (0x48d5d8, 0x10c9048, "cull face"), (0x48d5f0, 0x10c9060, "depth function"))
    for index, (slot, iat, operation) in enumerate(slots):
        assert sample.get("Q", slot) == sample.get("Q", iat)
        callback = sample.exit + 0x310 + index * 0x10
        sample.put("Q", slot, callback)
        sample.stub(callback, lambda *_, op=operation: record(op))
    sample.cpu.hook_add(UC_HOOK_CODE, lambda *_: commands.append(("draw",)), begin=0xC3FDD, end=0xC3FDD)
    for address, event in ((sample.push, "push"), (sample.camera_setup, "camera"),
                           (sample.get_matrix, "matrix"), (sample.pop, "pop")):
        sample.cpu.hook_add(UC_HOOK_CODE, lambda *_, event=event: commands.append((event,)),
                            begin=address, end=address)
    sample.cpu.hook_add(UC_HOOK_CODE, lambda *_: commands.append(("bob", sample.reg(UC_X86_REG_R8) & 0xff)),
                        begin=sample.bob_option, end=sample.bob_option)
    state = sample.render + 0x130
    stencil = StencilProbe(sample)
    stencil.watch_draw(0x48d618)
    sample.cpu.ctl_flush_tb()

    legacy_disable = []
    if version <= 36:
        legacy_disable += [("disable", 0xb50), ("disable", 0xde1)]
    scenarios = (
        ("drawable", Case(), {}, True, 1),
        ("distance rejected", Case(ArrowCase(mode=0, limit=5, range_sq=26)), {}, True, 0),
        ("invisible", Case(ArrowCase(mode=0, invisible=1)), {}, True, 0),
        ("direct empty call", Case(), {"records": 0}, True, 0),
        ("missing renderer", Case(), {"no_renderer": True}, False, 0),
        ("HUD mode", Case(ArrowCase(mode=1)), {}, False, 0),
    )
    for (label, case, options, admitted, draw_count), enabled, bobbing, warm in product(
        scenarios, (False, True), (False, True), (False, True)
    ):
        commands.clear()
        stencil.begin(sample.render, enabled)
        sample.put("i", state + 0x38, 1)
        sample.put("3i", state + 0x44, warm, 1, 1)
        incoming_factors = (0x302, 0x303) if warm else (1, 0)
        sample.put("2i", state + 0x58, *incoming_factors)
        sample.put("i", state + 0x68, 0x204)  # GL_GREATER.
        sample.put("B", state + 0x70, 1)
        sample.put("i", state + 0xB0, 1)
        assert len(sample.run(replace(case, bobbing=bobbing), version, **options)) == draw_count
        expected = []
        if admitted:
            legacy_bob = version < 24 and bobbing
            if legacy_bob:
                expected.extend((("bob", 0), ("push",), ("camera",), ("matrix",)))
            expected.append(("disable", 0xb44))
            if not warm:
                expected.extend((("enable", 0xbe2), ("factors", 0x302, 0x303)))
            expected.extend((*legacy_disable, ("disable", 0xb71), ("depth mask", 0)))
            expected.extend([("draw",)] * draw_count)
            if legacy_bob:
                expected.extend((("pop",), ("bob", 1)))
            expected.extend((("enable", 0xb71), ("depth mask", 1)))
        assert commands == expected, (version, label, enabled, bobbing, warm, commands)
        assert sample.get("3i", state + 0x44) == ((1, 1, 0) if admitted else (warm, 1, 1))
        assert sample.get("2i", state + 0x58) == ((0x302, 0x303) if admitted else incoming_factors)
        assert sample.get("i", state + 0x68) == (0x204,)
        assert sample.get("B", state + 0x70) == (1,)
        fixed_function = int(not admitted or version > 36)
        assert sample.get("i", state + 0x38) == sample.get("i", state + 0xb0) == (fixed_function,)
        stencil.verify(enabled, (1,) * draw_count)
    return len(scenarios) * 8


def check_phase14_dispatch(image):
    sample = TracerSample(image)
    calls = []

    def record_tracers(*_):
        assert sample.reg(UC_X86_REG_R9) == sample.module + 0x258
        calls.append("Tracers")

    for address in (0x3e670, 0xb36d0, 0xb37b0):
        sample.stub(address, lambda *_: None)
    sample.stub(0x3e4d0, lambda *_: sample.set(UC_X86_REG_RAX, sample.module))
    sample.stub(0xa2000, lambda *_: calls.append("Name Tags"))
    sample.stub(0xc3300, record_tracers)
    sample.cpu.ctl_flush_tb()
    stack = sample.stack - 8
    sample.put("iQ", stack + 0x64, 0, sample.config)
    for tags, alternate, tracers, primary in product((0, 1), repeat=4):
        calls.clear()
        sample.put("B", sample.config + 0x23c, tags)
        sample.put("B", sample.config + 0x334, tracers)
        sample.put("2Q", sample.module + 0x258, sample.record, sample.record + primary * 0x100)
        sample.put("2Q", sample.module + 0x270, sample.record, sample.record + alternate * 0x100)
        for register, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_RBX, sample.context),
                                (UC_X86_REG_RCX, sample.config), (UC_X86_REG_RDI, sample.module),
                                (UC_X86_REG_RSI, sample.render)):
            sample.set(register, value)
        sample.cpu.emu_start(0xac8b1, 0xac9a6, count=128)
        assert sample.reg(UC_X86_REG_RIP) == 0xac9a6
        assert calls == [name for name, active in (("Name Tags", tags and alternate),
                                                    ("Tracers", tracers and primary)) if active]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("images", type=Path, nargs=2)
    args = parser.parse_args()
    for version, path in zip((15, 54), args.images, strict=True):
        image = path.read_bytes()
        sample = TracerSample(image)
        inputs = [(case, version) for case in cases(version)]
        active_count = compare(args.trace, sample, inputs, path)
        extra = [(Case(bobbing=bobbing, cold_history=cold, perspective=perspective), selection)
                 for selection, bobbing, cold, perspective in product((13, 17, 23, 24, 25, 30, 31, 53),
                                                                      (0, 1), (0, 1), (0, 2))]
        extra_count = compare(args.trace, sample, extra, path)
        assert sample.run(Case(), version, records=0) == []
        assert sample.run(Case(bobbing=1), version, no_renderer=True) == []
        ordered = sample.run(Case(), version, records=3)
        assert len(ordered) == 3 and ordered[0][-4] > ordered[1][-4] < ordered[2][-4], ordered
        setups = TracerCameraSetupSample(image).check_rearm()
        raster_cases = check_raster_state(image, version)
        check_phase14_dispatch(image)
        print(f"{path}: {len(inputs)} capture-version cases / {active_count} submissions, "
              f"{len(extra)} boundary cases / {extra_count} submissions, 3 ordered draws, "
              f"{setups} camera setups, {raster_cases} GL state traces, and 16 phase-14 dispatch cases")


if __name__ == "__main__":
    main()
