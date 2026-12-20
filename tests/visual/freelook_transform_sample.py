"""Replay the original #21 translation and rotation matchers in both captures."""

import argparse
from itertools import product
import sys
from pathlib import Path
import struct
import subprocess
from typing import NamedTuple

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R14, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RCX,
    UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
    UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample
from tests.visual.freelook_distance_sample import single


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def adjacent(value, step):
    return struct.unpack("<f", struct.pack("<I", bits(value) + step))[0]


class Frame(NamedTuple):
    current: tuple[float, float] = (-31.25, 12.5)
    previous: tuple[float, float] = (-38.75, 7.5)
    physical: tuple[float, float] = (-14.25, 6.25)
    display: tuple[float, float] = (48.25, -22.5)
    distance: tuple[float, float] = (4.0, 5.75)
    partial: float = 0.375
    mouse: tuple[int, int] = (0, 0)
    sensitivity: float = 0.5
    clamp_pitch: bool = False
    active: bool = True
    optional_camera: bool = True
    cold_cache: bool = False

    def host_angle(self, axis):
        previous, current = self.previous[axis], self.current[axis]
        angle = single(single(single(current - previous) * self.partial) + previous)
        return single(angle + 180.0) if axis == 0 else angle


class Observation(NamedTuple):
    flags: tuple[int, ...]
    events: tuple[tuple, ...]
    display: tuple[float, float]
    mouse: tuple[int, int]

    @property
    def writes(self):
        return tuple(event for event in self.events if event[0] not in ("t", "r"))

    @property
    def gl(self):
        return tuple(event for event in self.events if event[0] in ("t", "r"))


class TransformSample(Sample):
    module = Sample.base + 0x10000
    client = Sample.base + 0x11000
    entity = Sample.base + 0x12000
    settings = Sample.base + 0x13000
    graphics = Sample.base + 0x14000
    camera = Sample.base + 0x15000
    version = Sample.base + 0xF0

    def __init__(self, image):
        super().__init__(image)
        self.selection, = struct.unpack_from("<i", image, 0x49E208)
        self.put("Q", 0x465210, self.version)
        self.put("Q", 0x49ED50, self.module)
        for context_slot, obj in ((0x00, self.client), (0x30, self.entity),
                                  (0x40, self.settings), (0x50, self.graphics)):
            self.put("Q", self.context + context_slot, obj)
        for obj in (self.client, self.entity, self.settings, self.graphics, self.camera):
            self.put("2Q", obj, obj + 0x400, obj)
            self.put("Q", obj + 0x400, obj + 0x800)

        self.stub(0xE8D20, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.now = 0
        self.slot(self.client, 0x158, lambda *_: self.float_result(self.frame.partial))
        self.slot(self.client, 0x118, self.lookup_camera)
        self.slot(self.client, 0xC8, lambda *_: self.events.append(("refresh",)))
        self.slot(self.client, 0xD0, self.setter("host_pitch"))
        self.slot(self.client, 0xD8, self.setter("host_yaw"))
        self.slot(self.camera, 0x20, self.setter("camera_pitch"))
        self.slot(self.camera, 0x28, self.setter("camera_yaw"))
        self.slot(self.settings, 0x10, lambda *_: self.float_result(self.frame.sensitivity))

        for slot, axis, previous in ((0x318, 0, False), (0x348, 0, True),
                                     (0x328, 1, False), (0x338, 1, True)):
            self.slot(self.entity, slot, self.getter(axis, previous))
        for slot, name in ((0x320, "entity_yaw"), (0x350, "entity_previous_yaw"),
                           (0x330, "entity_pitch"), (0x340, "entity_previous_pitch")):
            self.slot(self.entity, slot, self.setter(name))

        self.slot(self.graphics, 0xA8, self.rotate_bridge)
        self.slot(self.graphics, 0xB0, self.translate_bridge)
        for pointer, callback, address in ((0x48D6A0, self.rotate_direct, self.exit + 0x1000),
                                           (0x48D6F0, self.translate_direct, self.exit + 0x1010)):
            self.put("Q", pointer, address)
            self.stub(address, callback)

    def slot(self, obj, offset, callback):
        address = obj + 0xC00 + offset
        self.put("Q", obj + 0x800 + offset, address)
        self.stub(address, callback)

    def lookup_camera(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.camera if self.frame.optional_camera else 0, 0)

    def read_float(self, register):
        return struct.unpack("<f", struct.pack("<I", self.reg(register) & 0xFFFFFFFF))[0]

    def getter(self, axis, previous):
        def read(*_):
            self.reads.append((axis, previous))
            rotation = self.frame.previous if previous else self.frame.current
            self.float_result(rotation[axis])
        return read

    def setter(self, name):
        return lambda *_: self.events.append((name, self.read_float(UC_X86_REG_XMM2)))

    def record_gl(self, operation, registers, *tail):
        self.events.append((operation, *(self.read_float(reg) for reg in registers), *tail))

    def rotate_bridge(self, *_):
        z, = self.get("f", self.reg(UC_X86_REG_RSP) + 0x28)
        self.record_gl("r", (UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3), z)

    def translate_bridge(self, *_):
        self.record_gl("t", (UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3))

    def rotate_direct(self, *_):
        self.record_gl("r", (UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3))

    def translate_direct(self, *_):
        self.record_gl("t", (UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2))

    def call(self, entry, *arguments, frame=0):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, frame)
        for register, value in zip((UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3), arguments):
            self.set(register, bits(value))
        if len(arguments) == 4:
            self.put("f", self.stack + 0x28, arguments[3])
        self.cpu.emu_start(entry, self.exit, count=50_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def reset(self, frame=Frame(), version=15):
        self.frame = frame
        self.cpu.mem_write(self.module, bytes(0xD0))
        self.put("i", self.version, version)
        self.put("B", self.module + 0x84, 1)
        self.put("B", self.module + 0xCC, frame.active)
        self.put("2d", self.module + 0xA0, *frame.distance)
        self.put("2i", self.module + 0xB0, *frame.mouse)
        self.put("4f", self.module + 0xBC, *frame.physical, *frame.display)
        angles = tuple(value for axis in range(2) for value in (frame.current[axis], frame.previous[axis]))
        if frame.cold_cache:
            self.put("4I", self.entity + 0x11C, *(0x7F7FFFFF,) * 4)
        else:
            self.put("4f", self.entity + 0x11C, *angles)
        self.put("f", self.settings + 0x2A4, frame.sensitivity)
        self.put("B", self.config + 0x225, frame.clamp_pitch)
        self.put("2Q", self.client + 0x60, 0, 0)
        self.put("Q", self.context + 0x30, self.entity)
        return self.step("f")

    def step(self, action, *arguments):
        self.events, self.reads = [], []
        if action == "a":
            self.set(UC_X86_REG_RSP, self.stack - 8)
            self.cpu.emu_start(0xEFB0C, 0xEFB33, count=20)
            assert self.reg(UC_X86_REG_RIP) == 0xEFB33
        else:
            self.call({"f": 0x83AD0, "r": 0x84170, "t": 0x84BA0}[action], *arguments)
        return Observation(self.get("3B", self.module + 0xCD) + self.get("2B", self.module + 0x98),
                           tuple(self.events), self.get("2f", self.module + 0xC4), self.get("2i", self.module + 0xB0))


class Stage3Sample(Sample):
    module = Sample.objects
    subscriptions = Sample.heap
    entries = Sample.heap + 0x200
    timer = Sample.heap + 0x240
    state_start, state_end = 0x94, 0xD0

    def __init__(self, image):
        super().__init__(image)
        timer_table = 0x466208
        image_base = self.get("Q", timer_table + 0x10)[0] - 0x31F00
        callback = self.get("Q", 0x46A7F0 + 0x38)[0] - image_base
        assert callback == 0x83AD0
        self.stub(0x31F00, lambda *_: self.observe("timer"))
        self.put("Q", 0x49EB08, self.timer)
        self.put("Q", self.timer, timer_table)
        self.put("Q", timer_table + 0x10, 0x31F00)
        self.stub(0xD3440, lambda *_: self.set(UC_X86_REG_RAX, 1))
        self.stub(0x8470, lambda *_: self.observe("draw"))
        self.stub(0xE8D20, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.put("Q", 0x465680, self.context + 0x180)
        self.put("Q", 0x465210, 0x49E208)
        self.put("Q", 0x49EA48, self.subscriptions)
        self.put("B", self.subscriptions + 0x1C8 + 3, 1)

        for index, entry in enumerate((callback, self.exit + 0x100, self.exit + 0x110)):
            obj = self.module + 0x100 * index
            table = self.vtable + 0x100 * (index + 1)
            self.put("Q", obj, table)
            self.put("Q", table + 0x38, entry)
        self.stub(self.exit + 0x100, lambda *_: self.observe_callback("before Freelook"))
        self.stub(self.exit + 0x110, lambda *_: self.observe_callback("after Freelook"))

    def observe(self, action):
        state = bytes(self.cpu.mem_read(self.module + self.state_start, self.state_end - self.state_start))
        self.events.append((action, state))

    def observe_callback(self, action):
        assert self.get("i", self.reg(UC_X86_REG_R8)) == (3,)
        self.observe(action)

    def check_frame(self, version, view, target_blocked, active, subscribed):
        before = bytearray(range(self.state_start, self.state_end))
        before[0xCC - self.state_start] = active
        self.cpu.mem_write(self.module + self.state_start, bytes(before))
        after = before.copy()
        if subscribed and version <= 23:
            for offset, value in ((0x98, 0), (0x99, 0), (0x9A, 0), (0xCD, 1), (0xCE, 1), (0xCF, 0)):
                after[offset - self.state_start] = value

        modules = (self.module + 0x100, self.module, self.module + 0x200) if subscribed else (
            self.module + 0x100, self.module + 0x200)
        self.put(f"{len(modules)}Q", self.entries, *modules)
        self.put("2Q", self.subscriptions + 3 * 24, self.entries, self.entries + 8 * len(modules))
        self.put("i", 0x49E208, version)
        self.put("B", 0x4A5068, target_blocked)
        stack = self.stack + 8
        self.put("Q", stack + 0x60, self.context + 0x100)
        self.put("Q", self.context + 0x100, 0)
        self.set(UC_X86_REG_RSP, stack)
        for register, value in ((UC_X86_REG_RAX, view), (UC_X86_REG_RBX, 1), (UC_X86_REG_RBP, 0),
                                (UC_X86_REG_RDI, 0), (UC_X86_REG_R14, 0)):
            self.set(register, value)
        self.events = []
        self.cpu.emu_start(0x2EB68, 0x2EC1D, count=500)
        assert self.reg(UC_X86_REG_RIP) == 0x2EC1D

        expected = [("draw", before)] if view and not target_blocked else []
        expected.extend((("timer", before), ("before Freelook", before), ("after Freelook", after)))
        assert self.events == expected, (version, view, target_blocked, active, subscribed, self.events)


class TerrainTransformSample(TransformSample):
    bridge = TransformSample.client + 0x400
    jni = Sample.base + 0x16000
    phase = Sample.base + 0x17000
    terrain_object = Sample.base + 0x18000
    terrain_field, pitch_field, yaw_field = 0x10, 0x20, 0x30

    def __init__(self, image):
        super().__init__(image)
        slots = (0x264680, 0x264690, 0x264740)
        pointers = self.get("3Q", 0x471D50 + 0xC8)
        assert tuple(pointer - pointers[0] for pointer in pointers) == tuple(slot - slots[0] for slot in slots)
        assert self.get("B", slots[0]) == (0xC3,)
        self.put("3Q", self.client + 0x800 + 0xC8, *slots)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.events.append(("client_noop",)),
                          begin=slots[0], end=slots[0])
        jni_holder = self.jni + 0x40
        self.put("Q", self.bridge + 8, jni_holder)
        self.put("Q", jni_holder + 0x18, self.jni)
        self.put("Q", self.jni, self.jni + 0x400)
        for slot, callback in ((0x2F8, self.get_object), (0x378, self.set_float), (0xB8, self.delete_reference)):
            entry = self.jni + 0x800 + slot
            self.put("Q", self.jni + 0x400 + slot, entry)
            self.stub(entry, callback)
        for offset, reference in ((0x08, self.client), (0x10, self.entity), (0x18, self.entity),
                                  (0x20, self.entity), (0x28, self.settings)):
            handle = self.phase + 0x100 + offset
            self.put("Q", self.phase + offset, handle)
            self.put("Q", handle, reference)
        self.put("B", self.phase + 0x64, 1)
        self.put("i", self.config + 0x21C, 0x52)
        self.put("Q", 0x48D9B8, self.jni + 0xA0)
        self.stub(self.jni + 0xA0, lambda *_: self.set(UC_X86_REG_RAX, self.key_state))
        self.slot(self.settings, 0x38, lambda *_: self.events.append(("mode", self.reg(UC_X86_REG_R8))))

    def get_object(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.jni
        assert self.reg(UC_X86_REG_RDX) == self.client
        assert self.reg(UC_X86_REG_R8) == self.terrain_field
        self.events.append(("get_terrain_object",))
        self.set(UC_X86_REG_RAX, self.target)

    def set_float(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.jni
        assert self.reg(UC_X86_REG_RDX) == self.terrain_object
        axis = {self.pitch_field: "pitch", self.yaw_field: "yaw"}[self.reg(UC_X86_REG_R8)]
        self.events.append(("set_terrain_" + axis, self.read_float(UC_X86_REG_XMM3)))

    def delete_reference(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.jni
        assert self.reg(UC_X86_REG_RDX) == self.terrain_object
        self.events.append(("delete_terrain_reference",))

    def reset(self, frame=Frame(), version=15):
        self.target = self.terrain_object
        self.key_state = 0
        self.put("Q", self.client + 8, self.client)
        self.put("3Q", self.bridge + 0x1C8, self.terrain_field, self.pitch_field, self.yaw_field)
        self.put("Q", self.phase + 0x120, self.entity)
        self.put("B", self.phase + 0x64, 1)
        self.put("f", self.phase + 0x58, frame.partial)
        self.put("i", self.settings + 0x2AC, frame.active)
        return super().reset(frame, version)


def terrain_writes(sample):
    checked = 0
    for axis, field, coordinates in (("pitch", 0x1D0, (1, 0, 0)), ("yaw", 0x1D8, (0, 1, 0))):
        index = 0 if axis == "yaw" else 1
        for version in sorted({13, 14, 15, 23, 24, sample.selection}):
            for problem in (None, "manager", "field", "axis", "client", "object", "inactive", "translation", "angle"):
                frame = Frame(active=problem != "inactive", optional_camera=problem != "manager")
                sample.reset(frame, version)
                if problem == "field":
                    sample.put("Q", sample.bridge + 0x1C8, 0)
                if problem == "axis":
                    sample.put("Q", sample.bridge + field, 0)
                if problem == "client":
                    sample.put("Q", sample.client + 8, 0)
                if problem == "object":
                    sample.target = 0
                if problem != "translation":
                    sample.step("t", 0, 0, -4)
                angle = frame.host_angle(index)
                if problem == "angle":
                    angle = adjacent(angle, 1)
                result = sample.step("r", angle, *coordinates)
                expected = ()
                if version <= 23 and problem not in ("inactive", "translation", "angle"):
                    display = frame.display[index]
                    physical = frame.physical[index] % 360 if axis == "yaw" else frame.physical[index]
                    manager = (("camera_" + axis, display),) if frame.optional_camera else ()
                    terrain = ()
                    if 14 <= version and problem not in ("field", "axis", "client"):
                        terrain = (("get_terrain_object",),)
                        if problem != "object":
                            terrain += (("set_terrain_" + axis, display), ("delete_terrain_reference",))
                    expected = (("entity_" + axis, physical), ("entity_previous_" + axis, physical),
                                ("r", -angle, *coordinates), *manager, *terrain, ("client_noop",),
                                ("r", display + (180 if axis == "yaw" else 0), *coordinates))
                assert result.events == expected, (axis, version, problem, result.events, expected)
                checked += 1

    for manager in (True, False):
        frame = Frame(optional_camera=manager)
        sample.reset(frame)
        expected = (("camera_pitch", frame.display[1]), ("camera_yaw", frame.display[0]), ("client_noop",)) if manager else ()
        assert sample.step("t", 8, 8, 8).events == expected
        checked += 1

    for transition, version, manager in (
        ("release", 13, True), ("release", 14, True), ("release", 15, True),
        ("release", 15, False), ("release", 23, True), ("screen", 15, True),
        ("entity_missing", 15, True), ("disable", 15, True), ("activate", 15, True),
    ):
        frame = Frame(active=transition != "activate", optional_camera=manager)
        sample.reset(frame, version)
        sample.step("t", 0, 0, -4)
        sample.step("r", frame.host_angle(1), 1, 0, 0)
        if transition == "entity_missing":
            sample.put("Q", sample.phase + 0x120, 0)
        if transition == "screen":
            sample.put("B", sample.phase + 0x64, 0)
        if transition == "activate":
            sample.key_state = 0x8000
        sample.put("i", sample.module + 0x94, 2)
        sample.events.clear()
        entry = 0x83910 if transition == "disable" else 0x83B90
        sample.call(entry, frame=sample.phase)
        entity = (("entity_yaw", frame.physical[0]), ("entity_previous_yaw", frame.physical[0]),
                  ("entity_pitch", frame.physical[1]), ("entity_previous_pitch", frame.physical[1]))
        if transition == "disable":
            expected = (("mode", 2), *entity)
        elif transition == "entity_missing":
            expected = (("mode", 2),)
        elif transition == "activate":
            expected = (("client_noop",), ("mode", 1))
        else:
            terrain = (("get_terrain_object",), ("set_terrain_yaw", frame.physical[0]), ("delete_terrain_reference",),
                       ("get_terrain_object",), ("set_terrain_pitch", frame.physical[1]), ("delete_terrain_reference",))
            cache = (("camera_yaw", frame.physical[0]), ("camera_pitch", frame.physical[1])) if manager else ()
            expected = (("client_noop",), *entity, *(terrain + cache if version >= 14 else ()), ("mode", 2))
        assert tuple(sample.events) == expected, (transition, version, manager, sample.events, expected)
        assert sample.get("B", sample.module + 0xCC) == (int(transition == "activate"),)
        checked += 1
    return checked


class Trace:
    def __init__(self, sample):
        self.sample = sample
        self.commands = []
        self.outputs = []
        self.comparing = True

    def reset(self, frame=Frame(), version=15):
        self.comparing = frame.active and version <= 23
        self.commands.append("e")
        if self.comparing:
            self.commands.append("b")
        return self.sample.reset(frame, version)

    def event(self, operation, *arguments):
        sampled_yaw, sampled_pitch = self.entity_angles() if operation == "r" else (None, None)
        result = self.sample.step(operation, *arguments)
        if not self.comparing:
            return result
        frame = self.sample.frame
        if operation == "t":
            command = (operation, *arguments, 1, *frame.distance)
            sentinel = all(value == 8 for value in arguments)
            response = (int(sentinel), int(bool(result.gl))) + tuple(bits(event[3]) for event in result.gl)
        elif operation == "r":
            command = (operation, *arguments[:3], sampled_yaw, sampled_pitch, *frame.physical, *result.display)
            if result.gl:
                undo, display = result.gl
                axis = 1 if undo[2] == 1 else 2
                write_entity = result.writes[0] if result.writes[0][0].startswith("entity_") else None
                response = (axis, bits(undo[1]), bits(display[1]), int(bool(write_entity)))
                if write_entity:
                    response += (bits(write_entity[1]),)
            else:
                response = (0,)
        else:
            command, response = (("b" if operation == "f" else "a"),), None
        self.commands.append(" ".join(map(str, command)))
        if response is not None:
            self.outputs.append(response)
        return result

    def entity_angles(self):
        frame = self.sample.frame
        angles = self.sample.get("4f", self.sample.entity + 0x11C)
        missing = 0x7F7FFFFF
        actual = tuple(fallback if bits(value) == missing else value for value, fallback in zip(
            angles, (frame.current[0], frame.previous[0], frame.current[1], frame.previous[1]), strict=True))
        return tuple(single(single(single(current - previous) * frame.partial) + previous)
                     for current, previous in (actual[:2], actual[2:]))


def translations(trace):
    boundary = single(0.05)
    frame = Frame(distance=(0.0, 5.75))
    for sign in (-1, 1):
        for residual, accepted in ((0.0, True), (adjacent(boundary, -1), True), (boundary, False),
                                   (adjacent(boundary, 1), False), (float("inf"), False), (float("nan"), False)):
            trace.reset(frame)
            z = residual * sign
            outcome = trace.event("t", -0.0, 0, z)
            expected = (("t", 0.0, 0.0, -z), ("t", 0.0, 0.0, -5.75)) if accepted else ()
            assert outcome.flags == (1, 1, int(accepted), 0, 0)
            assert outcome.gl == expected
            if accepted:
                assert bits(outcome.gl[0][3]) == bits(-z)

    trace.reset()
    for x, y in ((1.0, 0.0), (0.0, 0.125), (0.0, float("nan"))):
        assert trace.event("t", x, y, -4).flags == (1, 1, 0, 0, 0)
    assert trace.event("t", 0, 0, -4).gl == (("t", 0.0, 0.0, 4.0), ("t", 0.0, 0.0, -5.75))
    for z in (0, -5.75, -4, float("nan")):
        outcome = trace.event("t", 0, -0.0, z)
        assert outcome.flags == (1, 1, 1, 0, 0) and not outcome.events
    assert trace.event("t", 0, 1, -4).flags == (1, 1, 0, 0, 0)
    assert trace.event("t", 0, 0, -4).flags == (1, 1, 1, 0, 0)


def rotations(trace, version):
    frame = Frame(cold_cache=True, optional_camera=version >= 14)
    assert trace.reset(frame, version).flags == (1, 1, 0, 0, 0)
    yaw, pitch = frame.host_angle(0), frame.host_angle(1)
    assert not trace.event("r", pitch, 1, 0, 0).events
    trace.event("t", 0, 0, -4)
    for call in ((pitch, adjacent(1.0, -1), 0, 0), (yaw, 0, float("nan"), 0),
                 (pitch, 0, 0, 1), (float("nan"), 1, 0, 0),
                 (adjacent(yaw, 1), 0, 1, 0), (adjacent(pitch, -1), 1, 0, 0),
                 (pitch, 1, 1, 0)):
        outcome = trace.event("r", *call)
        assert outcome.flags == (1, 1, 1, 0, 0) and not outcome.events, (call, outcome)

    outcome = trace.event("r", yaw, 1, 1, 0.5)
    assert outcome.flags == (0, 1, 1, 1, 0)
    yaw_display = (('camera_yaw', 48.25), ('host_yaw', 48.25)) if version >= 14 else ()
    assert outcome.events == (("entity_yaw", 345.75), ("entity_previous_yaw", 345.75),
                              ("r", -yaw, 0, 1, 0), *yaw_display, ("refresh",), ("r", 228.25, 0, 1, 0))
    assert not trace.event("r", yaw, 0, 1, 0).events

    outcome = trace.event("r", pitch, 1, 1, float("nan"))
    assert outcome.flags == (0, 0, 1, 1, 1)
    pitch_display = (("camera_pitch", -22.5), ("host_pitch", -22.5)) if version >= 14 else ()
    assert outcome.events == (("entity_pitch", 6.25), ("entity_previous_pitch", 6.25),
                              ("r", -pitch, 1, 0, 0), *pitch_display, ("refresh",), ("r", -22.5, 1, 0, 0))
    assert not trace.event("r", pitch, 1, 0, 0).events

    assert trace.event("a").flags == (1, 1, 0, 1, 1)
    assert not trace.event("r", pitch, 1, 0, 0).events
    trace.event("t", 0, 0, -4)
    outcome = trace.event("r", 6.25, 1, 0, 0)
    assert outcome.flags == (1, 0, 1, 1, 1)
    assert outcome.events == (("r", -6.25, 1, 0, 0), *pitch_display, ("refresh",), ("r", -22.5, 1, 0, 0))
    outcome = trace.event("r", 525.75, 0, 1, 0)
    assert outcome.flags == (0, 0, 1, 1, 1)
    assert outcome.events == (("r", -525.75, 0, 1, 0), *yaw_display, ("refresh",), ("r", 228.25, 0, 1, 0))
    assert trace.event("f").flags == (1, 1, 0, 0, 0)


def special_and_mouse(trace):
    for optional in (False, True):
        trace.reset(Frame(optional_camera=optional))
        trace.event("t", 0, 0, -4)
        outcome = trace.event("t", 8, 8, adjacent(8, 1))
        assert not outcome.events and outcome.flags == (1, 1, 0, 0, 0)
        trace.event("t", 0, 0, -4)
        outcome = trace.event("t", 8, 8, 8)
        expected = (("camera_pitch", -22.5), ("camera_yaw", 48.25), ("refresh",)) if optional else ()
        assert outcome.events == expected and outcome.flags == (1, 1, 0, 0, 0)

    for clamp, expected_pitch in ((False, 107.0), (True, 90.0)):
        frame = Frame(display=(179, 89), mouse=(120, 120), clamp_pitch=clamp, cold_cache=True)
        trace.reset(frame)
        trace.event("t", 0, 0, -4)
        outcome = trace.event("r", frame.host_angle(0), 0, 1, 0)
        assert outcome.mouse == (0, 120) and outcome.display == (-163, 89)
        assert outcome.gl[1] == ("r", 17, 0, 1, 0)
        assert trace.sample.reads == [(0, True), (0, False)]
        outcome = trace.event("r", frame.host_angle(1), 1, 0, 0)
        assert outcome.mouse == (0, 0) and outcome.display == (-163, expected_pitch)
        assert outcome.gl[1] == ("r", expected_pitch, 1, 0, 0)
        assert trace.sample.reads == [(1, True), (1, False)]


def camera_recompute(trace):
    sample = trace.sample
    frame = Frame(mouse=(17, -8))
    first = len(trace.outputs)
    trace.reset(frame)
    sample.put("B", sample.module + 0x9A, 1)
    translate = (0, 0, -frame.distance[0])
    yaw_axis, pitch_axis = (0, 1, 0), (1, 0, 0)
    world_translation = trace.event("t", *translate)
    world_yaw = trace.event("r", frame.host_angle(0), *yaw_axis)
    world_pitch = trace.event("r", frame.host_angle(1), *pitch_axis)
    assert world_yaw.mouse == (0, -8) and world_pitch.mouse == (0, 0)
    assert world_pitch.flags == (0, 0, 1, 1, 1)
    assert [event[0] for event in (*world_yaw.writes, *world_pitch.writes) if event[0].startswith("entity_")] == [
        "entity_yaw", "entity_previous_yaw", "entity_pitch", "entity_previous_pitch"]

    yaw, pitch = trace.entity_angles()
    yaw += 180
    assert (yaw, pitch) == (525.75, 6.25)
    assert trace.event("a").flags == (1, 1, 0, 1, 1)
    assert sample.get("B", sample.module + 0x9A) == (1,)
    assert sample.get("2d", sample.module + 0xA0) == frame.distance
    assert not trace.event("r", yaw, *yaw_axis).events
    assert trace.event("t", *translate).gl == world_translation.gl
    assert not trace.event("r", frame.host_angle(0), *yaw_axis).events
    assert not trace.event("r", frame.host_angle(1), *pitch_axis).events
    retake_yaw = trace.event("r", yaw, *yaw_axis)
    retake_pitch = trace.event("r", pitch, *pitch_axis)
    assert retake_yaw.gl == (("r", -yaw, *yaw_axis), world_yaw.gl[-1])
    assert retake_pitch.gl == (("r", -pitch, *pitch_axis), world_pitch.gl[-1])
    assert not any(event[0].startswith("entity_") for event in (*retake_yaw.writes, *retake_pitch.writes))
    assert retake_pitch.mouse == (0, 0) and retake_pitch.display == world_pitch.display

    sample.put("Q", 0x465678, sample.version + 4)
    sample.put("B", sample.version + 4, 1)
    sample.set(UC_X86_REG_R8, 24)
    sample.call(0x83B00, frame=-14 & 0xFFFFFFFF)
    assert trace.event("a").mouse == (-14, 24)
    trace.event("t", *translate)
    new_yaw = trace.event("r", yaw, *yaw_axis)
    new_pitch = trace.event("r", pitch, *pitch_axis)
    assert new_yaw.mouse == (0, 24) and new_pitch.mouse == (0, 0)
    assert new_pitch.display != retake_pitch.display
    assert not any(event[0].startswith("entity_") for event in (*new_yaw.writes, *new_pitch.writes))
    assert trace.event("f").flags == (1, 1, 0, 0, 0)
    assert sample.get("B", sample.module + 0x9A) == (0,)
    assert sample.get("2d", sample.module + 0xA0) == frame.distance

    boundary = Frame(current=(180, -10), previous=(180, -10), physical=(180, -10),
                     display=(180, -10), mouse=(40, 80))
    trace.reset(boundary)
    sample.put("B", sample.module + 0x9A, 1)
    trace.event("a")
    trace.event("t", *translate)
    assert trace.event("r", boundary.host_angle(0), *yaw_axis).display == (-174, -10)
    assert trace.event("r", boundary.host_angle(1), *pitch_axis).display == (-174, 2)
    assert trace.entity_angles() == (180, -10)
    return len(trace.outputs) - first


def gates(trace):
    for version in {24, trace.sample.selection} - {15}:
        assert trace.reset(version=version).flags == (0, 0, 0, 0, 0)
        assert not trace.event("t", 0, 0, -4).events
        assert not trace.event("r", 144.0625, 0, 1, 0).events
    assert trace.reset(Frame(active=False)).flags == (1, 1, 0, 0, 0)
    assert not trace.event("t", 0, 0, -4).events
    assert not trace.event("r", 144.0625, 0, 1, 0).events
    trace.reset()
    trace.event("t", 0, 0, -4)
    trace.sample.put("Q", trace.sample.context + 0x30, 0)
    outcome = trace.sample.step("r", 144.0625, 0, 1, 0)
    assert not outcome.events and outcome.flags == (1, 1, 1, 0, 0)


def check_native(executable, trace):
    process = subprocess.run([str(executable.resolve())], input="\n".join(trace.commands) + "\n",
                             check=True, text=True, capture_output=True)
    responses = iter(process.stdout.splitlines())
    for command, expected in zip((line for line in trace.commands if line.startswith(("t ", "r "))),
                                 trace.outputs, strict=True):
        words = next(responses).split()
        if command.startswith("t "):
            actual = (*map(int, words[:2]), *(bits(float(value)) for value in words[2:]))
        elif words == ["0"]:
            actual = (0,)
        else:
            axis, undo, display, write, *physical = words
            actual = (int(axis), bits(float(undo)), bits(float(display)), int(write),
                      *(bits(float(value)) for value in physical))
        assert expected == actual, (command, expected, actual)
    assert next(responses, None) is None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    first_trace = None
    for path in args.images:
        image = path.read_bytes()
        trace = Trace(TransformSample(image))
        translations(trace)
        for version in (13, 14, 15, 23):
            rotations(trace, version)
        special_and_mouse(trace)
        recompute_callbacks = camera_recompute(trace)
        gates(trace)
        if args.native:
            check_native(args.native, trace)
        if first_trace is None:
            first_trace = trace.outputs
        assert first_trace == trace.outputs
        terrain_cases = terrain_writes(TerrainTransformSample(image))
        stage3 = Stage3Sample(image)
        frame_cases = list(product((15, 23, 24, 54), ((1, 0), (0, 0), (1, 1)), (0, 1), (0, 1)))
        for version, (view, target_blocked), active, subscribed in frame_cases:
            stage3.check_frame(version, view, target_blocked, active, subscribed)
        print(f"{path}: {len(trace.outputs)} matching transform callbacks ({recompute_callbacks} camera retake); "
              f"{terrain_cases} terrain ABI cases; {len(frame_cases)} stage-3 dispatch cases")


if __name__ == "__main__":
    main()
