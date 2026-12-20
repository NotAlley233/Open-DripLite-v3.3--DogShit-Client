"""Replay Aim Assist turning and the shared settings sensitivity cache."""

import argparse
import sys
from itertools import product
import math
from pathlib import Path
import random
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RCX,
    UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_R12,
    UC_X86_REG_R14, UC_X86_REG_RIP, UC_X86_REG_XMM0, UC_X86_REG_XMM1,
    UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


FLOAT_MAX = struct.unpack("<f", bytes.fromhex("ffff7f7f"))[0]
DOUBLE_MAX = float.fromhex("0x1.fffffffffffffp+1023")
ANGLE_PER_MOUSE_UNIT = 0.15
CACHE = (7.25, 6.75, -3.25, -3.75, 17.5, 19.5)
VIEW = (179.75, -89.75, 75.0, 25.0)


def f32(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def step_for(sensitivity):
    scaled = f32(f32(sensitivity * f32(0.6)) + f32(0.2))
    return f32(f32(f32(scaled * scaled) * scaled) * 8)


def quantize(pending, step):
    threshold = ANGLE_PER_MOUSE_UNIT * step
    if step == 0.0 or not (pending > threshold or pending < -threshold):
        return pending, 0.0
    quotient = (pending / step) / ANGLE_PER_MOUSE_UNIT
    count = math.trunc(quotient) if math.isfinite(quotient) else -(1 << 31)
    if not -(1 << 31) <= count < (1 << 31):
        count = -(1 << 31)
    mouse = f32(f32(count) * step)
    return pending - f32(mouse * ANGLE_PER_MOUSE_UNIT), mouse


class TurnSample(Sample):
    module = Sample.heap
    player = Sample.heap + 0xc00
    settings = Sample.heap + 0xf00
    view = Sample.heap + 0x1200
    entity_bridge = Sample.heap + 0x1300
    settings_bridge = Sample.heap + 0x1500
    bridge_holder = Sample.heap + 0x1510
    class_holder = Sample.heap + 0x1518
    empty_holder = Sample.heap + 0x1520
    entity_ref = Sample.heap + 0x1530
    class_ref = Sample.heap + 0x1540
    jni_owner = Sample.heap + 0x1550
    jni = Sample.heap + 0x1570
    entity_slots = Sample.heap + 0x1800
    settings_slots = Sample.heap + 0x1c00
    ref_slots = Sample.heap + 0x1d00
    target = Sample.heap + 0x2000
    target_box = Sample.heap + 0x2300
    jni_slots = Sample.heap + 0x2800
    entity_handle, ref_handle, class_handle, method = 0xa101, 0xa102, 0xa103, 0xa104
    yaw_field, pitch_field = 0xa105, 0xa106

    def __init__(self, image):
        super().__init__(image)
        self.version, = struct.unpack_from("<i", image, 0x49e208)
        assert self.version in (15, 54)
        assert self.get("2d", 0x467b30) == (ANGLE_PER_MOUSE_UNIT, -ANGLE_PER_MOUSE_UNIT)
        assert self.get("6f", 0x467b40) == (FLOAT_MAX,) * 6
        self.put("Q", 0x49ed50, self.view)
        self.put("Q", self.context + 0x18, self.context + 0x100)
        self.put("Q", self.context + 0x100, self.player)
        self.put("Q", self.context + 0x28, self.context + 0x108)
        self.put("Q", self.context + 0x108, self.settings)
        self.put("3Q", self.player, self.entity_bridge, self.entity_handle, self.entity_ref)
        self.put("2Q", self.settings, self.settings_bridge, self.settings)
        self.put("2Q", self.entity_bridge, self.entity_slots, self.jni_owner)
        self.put("Q", self.entity_bridge + 0x18, self.jni)
        self.put("Q", self.settings_bridge, self.settings_slots)
        self.put("Q", self.jni_owner + 0x18, self.jni)
        self.put("Q", self.jni, self.jni_slots)
        self.put("Q", self.entity_ref, self.ref_slots)
        self.put("Q", self.class_ref, self.ref_slots)
        self.put("3Q", self.bridge_holder, self.entity_bridge, self.class_ref, 0)
        self.put("Q", self.entity_slots + 0x358, 0xf5590)
        self.put("4Q", self.entity_slots + 0x318, 0xf53b0, 0xf53e0, 0xf5410, 0xf5440)
        self.put("2Q", self.entity_bridge + 0xb8, self.yaw_field, self.pitch_field)
        self.events = []
        self.expected_cache = CACHE
        self.cpu.hook_add(UC_HOOK_CODE, self.observe_turn, begin=0xf5590, end=0xf5590)
        for index, (slot, callback) in enumerate((
            (self.settings_slots + 0x10, self.sensitivity), (self.ref_slots + 0x20, self.resolve_reference),
            (self.jni_slots + 0x108, self.find_method), (self.jni_slots + 0x1f0, self.call_void),
            (self.jni_slots + 0x330, self.read_angle), (self.jni_slots + 0x378, self.write_angle),
        )):
            address = self.exit + 0x200 + 0x10 * index
            self.put("Q", slot, address)
            self.stub(address, callback)

    def float_register(self, register):
        return struct.unpack("<f", struct.pack("<I", self.reg(register) & 0xffffffff))[0]

    def return_float(self, value):
        self.set(UC_X86_REG_XMM0, struct.unpack("<I", struct.pack("<f", value))[0])

    def sensitivity(self, *_):
        assert (self.reg(UC_X86_REG_RCX), self.reg(UC_X86_REG_RDX)) == (self.settings_bridge, self.settings)
        self.events.append(("sensitivity",))
        self.return_float(self.host_sensitivity)

    def resolve_reference(self, *_):
        reference = self.reg(UC_X86_REG_RCX)
        assert reference in (self.entity_ref, self.class_ref)
        self.events.append(("resolve", reference))
        self.set(UC_X86_REG_RAX, self.ref_handle if reference == self.entity_ref else self.class_handle)

    def find_method(self, *_):
        assert (self.reg(UC_X86_REG_RCX), self.reg(UC_X86_REG_RDX)) == (self.jni, self.class_handle)
        name, descriptor = (bytes(self.cpu.mem_read(self.reg(register), 32)).split(b"\0", 1)[0]
                            for register in (UC_X86_REG_R8, UC_X86_REG_R9))
        self.events.append(("lookup", name, descriptor))
        self.set(UC_X86_REG_RAX, self.method)

    def observe_turn(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.entity_bridge
        assert self.get("6f", self.player + 0x11c) == self.expected_cache
        self.events.append(("turn", self.reg(UC_X86_REG_RDX),
                            self.float_register(UC_X86_REG_XMM2), self.float_register(UC_X86_REG_XMM3)))

    def call_void(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.jni and self.reg(UC_X86_REG_R8) == self.method
        axes = self.get("2d", self.reg(UC_X86_REG_R9))
        self.events.append(("jni turn", self.reg(UC_X86_REG_RDX), *axes))

    def read_angle(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.jni
        field = self.reg(UC_X86_REG_R8)
        self.events.append(("read angle", self.reg(UC_X86_REG_RDX), field))
        self.return_float({self.yaw_field: CACHE[0], self.pitch_field: CACHE[2]}[field])

    def write_angle(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.jni
        self.events.append(("write angle", self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8),
                            self.float_register(UC_X86_REG_XMM3)))

    def call(self, address, rcx, rdx):
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, rcx), (UC_X86_REG_RDX, rdx)):
            self.set(register, value)
        self.cpu.emu_start(address, self.exit, count=5000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def check_binding(self):
        self.events.clear()
        self.put("Q", 0x4a50d0, 0)  # Use the original name resolver's unmapped-name path.
        stack = self.stack - 8
        self.put("Q", stack + 0x138, self.bridge_holder)
        self.put("Q", stack + 0x1d8, self.entity_bridge)
        self.put("2Q", stack + 0x1e8, self.class_holder, self.empty_holder)
        self.put("i", stack + 0x210, self.version)
        for register, value in ((UC_X86_REG_RSP, stack), (UC_X86_REG_R12, self.class_holder),
                                (UC_X86_REG_RDI, 0x5c437c7633ba5a06), (UC_X86_REG_RBP, 0xbb16790b143c8565)):
            self.set(register, value)
        legacy = self.version == 15
        stop = 0x11282b if legacy else 0x11228a
        self.cpu.emu_start(0x111ec8, stop, count=2000)
        assert self.reg(UC_X86_REG_RIP) == stop
        expected = (b"func_70082_c", b"(FF)V") if legacy else (b"func_195049_a", b"(DD)V")
        assert self.events == [("resolve", self.class_ref), ("lookup", *expected)], self.events
        assert self.get("Q", self.entity_bridge + 0xd8) == (self.method,)

    def check_sensitivity(self, sensitivity, cache_hit, entry):
        self.events.clear()
        self.host_sensitivity = f32(sensitivity)
        self.put("f", self.settings + 0x2a4, self.host_sensitivity if cache_hit else FLOAT_MAX)
        self.put("f", self.module + 0xb18, -17)
        if entry == 0x50890:
            self.call(entry, self.module, self.context)
        else:
            stop = 0x5023a
            self.set(UC_X86_REG_RSP, self.stack - 8)
            self.set(UC_X86_REG_RSI, self.module)
            self.set(UC_X86_REG_RDI, self.context)
            self.cpu.emu_start(entry, stop, count=2000)
            assert self.reg(UC_X86_REG_RIP) == stop
        assert self.events == ([] if cache_hit else [("sensitivity",)])
        assert self.get("f", self.settings + 0x2a4) == (self.host_sensitivity,)
        assert self.get("f", self.module + 0xb18) == (step_for(self.host_sensitivity),)

    def check_target_point(self, mode, origin, partial, cache_hit):
        minimum, maximum = (-2.5, 1.0, 3.0), (4.0, 6.0, 7.5)
        previous, current = (12.0, 3.5, -20.0), (16.0, 4.75, -8.0)
        eye_height = f32(1.62)
        interpolated = tuple(start + (end - start) * f32(partial) for start, end in zip(previous, current))
        self.put("i", self.config + 0x1c, mode)
        self.put("Q", self.context + 0x110, self.target)
        self.put("f", self.context + 0x58, partial)
        self.put("2Q", self.target + 0x48, self.target_box, 0)
        self.put("6d", self.target_box + 0x58, minimum[0], maximum[0], minimum[1], maximum[1], minimum[2], maximum[2])
        self.put("f", self.target + 0x108, eye_height)
        self.put("6d", self.target + 0x140, *current, *previous)
        self.put("3d", self.target + 0x170, *(interpolated if cache_hit else (DOUBLE_MAX,) * 3))
        self.put("3d", self.context + 0x120, *origin)
        self.put("Q", self.stack + 0x28, self.context + 0x110)
        self.set(UC_X86_REG_R8, self.context)
        self.set(UC_X86_REG_R9, self.context + 0x120)
        result = self.context + 0x140
        self.call(0x51cb0, result, 0)

        if mode == 1:
            expected = tuple(min(hi, max(lo, position)) for lo, hi, position in zip(minimum, maximum, origin))
        else:
            x, y, z = interpolated
            expected = (x, y + eye_height, z)
            assert self.get("3d", self.target + 0x170) == interpolated
        assert self.reg(UC_X86_REG_RAX) == result
        assert self.get("3d", result) == expected, (mode, origin, partial, expected)

    def check_turn(self, step, pending, *, enabled=True, active=True, via_reference=False, has_method=True):
        self.events.clear()
        self.put("2df", self.module + 0xb08, *pending, step)
        self.put("6f", self.player + 0x11c, *CACHE)
        self.put("B", self.player + 0x20, via_reference)
        self.put("B", self.view + 0x84, enabled)
        self.put("4fB", self.view + 0xbc, *VIEW, active)
        self.put("Q", self.entity_bridge + 0xd8, self.method if has_method else 0)
        self.call(0x519c0, self.module, self.context)

        (yaw, mouse_x), (pitch, mouse_y) = (quantize(value, step) for value in pending)
        assert self.get("20s", self.module + 0xb08) == (struct.pack("<2df", yaw, pitch, step),)
        expected = []
        after_view = VIEW
        after_cache = CACHE
        if mouse_x or mouse_y:
            entity = self.ref_handle if via_reference else self.entity_handle
            if via_reference:
                expected.append(("resolve", self.entity_ref))
            expected.append(("turn", entity, mouse_x, mouse_y))
            if has_method:
                expected.append(("jni turn", entity, mouse_x, mouse_y))
            else:
                change = f32(mouse_x * f32(0.15))
                yaw = f32(CACHE[0] + change)
                pitch = min(90.0, max(-90.0, f32(CACHE[2] + change)))
                expected.extend((
                    ("read angle", entity, self.yaw_field), ("write angle", entity, self.yaw_field, yaw),
                    ("read angle", entity, self.pitch_field), ("write angle", entity, self.pitch_field, pitch),
                ))
            after_cache = (FLOAT_MAX,) * 6
            if enabled and active:
                after_view = (f32(VIEW[0] + mouse_x), f32(VIEW[1] - mouse_y), *VIEW[2:])
        assert self.events == expected, (step, pending, self.events, expected)
        assert self.get("6f", self.player + 0x11c) == after_cache
        assert self.get("4fB", self.view + 0xbc) == (*after_view, active)


class SensitivityCacheSample(Sample):
    host = Sample.heap
    client = Sample.heap + 0x200
    client_bridge = Sample.heap + 0x300
    settings_bridge = Sample.heap + 0x500
    bridge_registry = Sample.heap + 0x600
    references = Sample.heap + 0x700
    jni_owner = Sample.heap + 0x800
    jni = Sample.heap + 0x900
    jni_slots = Sample.heap + 0xa00
    aim = Sample.heap + 0x1000
    block = Sample.heap + 0x1c00
    view = Sample.heap + 0x1e00
    client_handle, settings_local, settings_global, option, boxed = range(0xa201, 0xa206)

    def __init__(self, image):
        super().__init__(image)
        version, = self.get("i", 0x49e208)
        assert version in (15, 54)
        self.legacy = version == 15
        capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        self.put("Q", 0x465210, 0x49e208)
        for slot, entry in ((0x471e58, 0x264e70), (0x471988, 0x1d6400), (0x471fd8, 0x266720),
                            (0x469aa0, 0x76690), (0x469ac8, 0x766b0), (0x469ae8, 0x76770),
                            (0x469af8, 0x767a0)):
            assert self.get("Q", slot) == (capture_base + entry,)
            self.put("Q", slot, entry)
        self.put("Q", self.host, self.client)
        self.run_slice(0x31560, 0x31568, ((UC_X86_REG_RAX, self.host), (UC_X86_REG_RSI, self.context)))
        assert self.get("Q", self.context + 0x28) == (self.host + 0x40,)
        self.put("2Q", self.client, self.client_bridge, self.client_handle)
        self.put("2Q", self.client_bridge, 0x471d50, self.jni_owner)
        self.put("Q", self.client_bridge + 0x158, 0x158)
        self.put("Q", 0x4a4ed8, self.bridge_registry)
        self.put("Q", self.bridge_registry + 0x30, self.settings_bridge)
        self.put("2Q", self.settings_bridge, 0x471978, self.jni_owner)
        for offset in (0x30, 0x78, 0x88):
            self.put("Q", self.settings_bridge + offset, offset)
        self.put("4Q", self.jni_owner, self.references, self.references, self.references + 0x100, self.jni)
        self.put("Q", self.jni, self.jni_slots)
        self.next_alloc = self.heap + 0x2000
        self.allocated = set()
        self.reads = []
        self.stub(0x4238d0, self.free_wrapper)
        self.stub(0x4643e0, self.fill)
        for index, (slot, callback) in enumerate((
            (0xa8, self.new_global_ref), (0xb0, self.delete_ref), (0xb8, self.delete_ref),
            (0x2f8, self.read_object), (0x330, self.read_float), (0x338, self.read_double),
        )):
            address = self.exit + 0x200 + 0x10 * index
            self.put("Q", self.jni_slots + slot, address)
            self.stub(address, callback)

    def jni_arguments(self):
        assert self.reg(UC_X86_REG_RCX) == self.jni
        return self.reg(UC_X86_REG_RDX), self.reg(UC_X86_REG_R8)

    def new_global_ref(self, *_):
        assert self.jni_arguments()[0] == self.settings_local
        self.set(UC_X86_REG_RAX, self.settings_global)

    def delete_ref(self, *_):
        assert self.jni_arguments()[0] in (self.settings_local, self.settings_global, self.option, self.boxed)

    def read_object(self, *_):
        handle, field = self.jni_arguments()
        if (handle, field) == (self.client_handle, 0x158):
            self.set(UC_X86_REG_RAX, self.settings_local)
            return
        assert not self.legacy
        self.reads.append((handle, field))
        value = {(self.settings_global, 0x30): self.option, (self.option, 0x78): self.boxed}[handle, field]
        self.set(UC_X86_REG_RAX, value)

    def read_float(self, *_):
        assert self.legacy
        self.reads.append(self.jni_arguments())
        self.float_result(f32(self.host_sensitivity))

    def read_double(self, *_):
        assert not self.legacy
        self.reads.append(self.jni_arguments())
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", self.host_sensitivity))[0])

    def allocate(self, *_):
        size = self.reg(UC_X86_REG_RCX)
        assert size in (0x30, 0x2c8)
        address = self.next_alloc
        self.next_alloc += (size + 15) & ~15
        self.allocated.add(address)
        self.set(UC_X86_REG_RAX, address)

    def free_wrapper(self, *_):
        self.allocated.remove(self.reg(UC_X86_REG_RCX))

    def fill(self, *_):
        address, value, size = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        self.cpu.mem_write(address, bytes([value & 0xff]) * size)
        self.set(UC_X86_REG_RAX, address)

    def run_slice(self, entry, stop, registers, stack_offset=-8):
        self.set(UC_X86_REG_RSP, self.stack + stack_offset)
        for register, value in registers:
            self.set(register, value)
        self.cpu.emu_start(entry, stop, count=5000)
        assert self.reg(UC_X86_REG_RIP) == stop

    def rebuild_settings(self):
        old, old_allocation = self.get("2Q", self.host + 0x40)
        self.run_slice(0x311c6, 0x31275, ((UC_X86_REG_RSI, self.host),))
        wrapper, allocation = self.get("2Q", self.host + 0x40)
        assert wrapper == allocation + 0x10 and wrapper != old
        assert allocation in self.allocated and old_allocation not in self.allocated
        assert self.get("2f", wrapper + 0x2a4) == (FLOAT_MAX, FLOAT_MAX)
        return wrapper

    def clear_frame(self):
        self.put("Q", self.client + 0xc0, self.settings_local)
        self.put("Q", self.stack, self.exit)
        self.run_slice(0x30e70, self.exit, ((UC_X86_REG_RCX, self.host),), stack_offset=0)
        assert self.get("Q", self.client + 0xc0) == (0,)

    def check_caller(self, caller, wrapper, cached, host, miss):
        self.host_sensitivity = host
        self.reads.clear()
        step = step_for(cached)
        if caller == "Aim Assist":
            self.put("f", self.aim + 0xb18, -17)
            self.run_slice(0x501c2, 0x5023a, ((UC_X86_REG_RSI, self.aim), (UC_X86_REG_RDI, self.context)))
            assert self.get("f", self.aim + 0xb18) == (step,)
        elif caller == "Block-In":
            self.put("f", self.block + 0xe8, -17)
            self.run_slice(0x6cd03, 0x6cd81, ((UC_X86_REG_RCX, self.block), (UC_X86_REG_RDX, self.context)))
            assert self.get("f", self.block + 0xe8) == (step,)
        else:
            assert caller == "Freelook"
            # The pitch path follows the version and active-state checks in the outer callback.
            self.put("i", self.view + 0xb4, -5)
            self.put("f", self.view + 0xc8, 6.25)
            self.run_slice(0x846aa, 0x8473f, ((UC_X86_REG_RSI, self.view), (UC_X86_REG_RDI, self.host)))
            pitch = f32(6.25 + f32(-5 * f32(step * f32(0.15))))
            assert self.get("f", self.view + 0xc8) == (pitch,)
            assert self.get("i", self.view + 0xb4) == (0,)
        expected = ([(self.settings_global, 0x30)] if self.legacy else
                    [(self.settings_global, 0x30), (self.option, 0x78), (self.boxed, 0x88)])
        assert self.reads == (expected if miss else []), (caller, self.reads)
        assert self.get("f", wrapper + 0x2a4) == (cached,)

    def check_lifecycle(self):
        callers = ("Aim Assist", "Block-In", "Freelook")
        for index, caller in enumerate(callers):
            wrapper = self.rebuild_settings()
            order = callers[index:] + callers[:index]
            initial = 0.123456789 + index * 0.2
            self.check_caller(caller, wrapper, f32(initial), initial, True)
            self.clear_frame()
            assert self.get("Q", self.host + 0x40) == (wrapper,)
            for consumer in order[1:]:
                self.check_caller(consumer, wrapper, f32(initial), 0.91, False)
            self.put("f", wrapper + 0x2a4, FLOAT_MAX)
            revised = 0.87654321 - index * 0.2
            self.check_caller(order[1], wrapper, f32(revised), revised, True)
            self.check_caller(caller, wrapper, f32(revised), 0.07, False)
        return len(callers) * 5


class MotionSample(TurnSample):
    def __init__(self, image):
        super().__init__(image)
        self.put("Q", 0x465210, 0x49e208)
        self.put("Q", 0x49ee00, self.context + 0x200)
        self.put("Q", self.context + 0x110, self.target)
        self.put("2Q", self.target + 0x48, self.target_box, 0)
        self.put("Q", self.entity_bridge + 0xd8, self.method)
        self.put("Q", 0x467628, 0x493c0)
        self.put("Q", 0x467638, 0x49570)
        self.stub(0x42cc20, self.atan2)
        self.stub(0x42dbf0, self.remainder)

    def atan2(self, *_):
        y, x = (struct.unpack("<d", struct.pack("<Q", self.reg(reg) & ((1 << 64) - 1)))[0]
                for reg in (UC_X86_REG_XMM0, UC_X86_REG_XMM1))
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", math.atan2(y, x)))[0])

    def remainder(self, *_):
        self.return_float(math.fmod(self.float_register(UC_X86_REG_XMM0), self.float_register(UC_X86_REG_XMM1)))

    def settings_for_motion(self, settings):
        point_mode, pitch_correction, horizontal_speed, vertical_speed, deadzone, sensitivity = settings
        self.put("i", self.config + 0x1c, point_mode)
        self.put("B", self.config + 0x20, pitch_correction)
        self.put("2f", self.config + 0x28, horizontal_speed, vertical_speed)
        self.put("f", self.config + 0x38, deadzone)
        self.set(UC_X86_REG_RSI, self.module)
        self.set(UC_X86_REG_R14, self.config)
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.cpu.emu_start(0x4fc32, 0x4fe1c, count=1000)
        assert self.reg(UC_X86_REG_RIP) == 0x4fe1c
        self.check_sensitivity(sensitivity, True, 0x50890)

    def motion_frame(self, available, elapsed, yaw, pitch, *points):
        self.events.clear()
        self.expected_cache = yaw, CACHE[1], pitch, *CACHE[3:]
        self.put("6f", self.player + 0x11c, *self.expected_cache)
        self.put("f", self.player + 0x108, 0.0)
        self.put("f", self.target + 0x108, 0.0)
        self.put("3d", self.player + 0x170, *points[:3])
        self.put("3d", self.target + 0x170, *points[3:])
        self.put("6d", self.target_box + 0x58, *(coord for coord in points[3:] for _ in range(2)))
        self.put("B", self.target + 0x18d, 0 if available else 1)
        self.put("d", self.context + 0x70, elapsed)
        self.set(UC_X86_REG_R8, self.context + 0x110)
        self.call(0x51030, self.module, self.context)
        self.call(0x519c0, self.module, self.context)
        if not self.events:
            return 0.0, 0.0
        _, entity, horizontal, vertical = self.events[0]
        assert self.events == [("turn", entity, horizontal, vertical), ("jni turn", entity, horizontal, vertical)]
        return horizontal, vertical


def turn_cases():
    for step in (step_for(f32(0.1)), 1.0, step_for(f32(0.8))):
        threshold = step * ANGLE_PER_MOUSE_UNIT
        for limit in (threshold, -threshold):
            for pending in (math.nextafter(limit, -math.inf), limit, math.nextafter(limit, math.inf)):
                yield step, (pending, -pending)
                yield step, (0.0, pending)
        yield step, (2.375 * threshold, -4.625 * threshold)
        yield step, (math.nan, -4.625 * threshold)
    for step in (0.0, -0.0, math.nan, math.inf):
        yield step, (2.0, -3.0)
    yield 1.0, (math.inf, -math.inf)
    yield 1.0, (0.15 * ((1 << 31) + 1), 0.15 * (1 << 24))
    rng = random.Random(0x519c0)
    for _ in range(48):
        step = step_for(f32(rng.random()))
        yield step, (rng.uniform(-3.0, 3.0), rng.uniform(-3.0, 3.0))


def check_motion(image, native, version):
    from tests.combat.aim_assist_turn_state_sample import StateSample

    initial = StateSample(image)
    sample = MotionSample(image)
    expected = []
    commands = []
    rng = random.Random(0x51030)
    configurations = (
        (0, 1, 0.0, 0.0, 0.0, 0.5), (1, 1, 6.0, 3.5, 2.5, 0.1),
        (0, 0, 6.0, 3.5, 0.025, 0.8), (1, 0, 2.0, 5.0, -1.5, 0.25),
        (2, 1, 2.0, 5.0, 90.0, 0.0), (3, 1, 7.5, 4.0, 0.1, 1.0),
    )
    for pert, horizontal, vertical in ((12345, 147, 307), (314159, 414, 829)):
        commands.append(f"seed {pert} {horizontal} {vertical}")
        states = ((123456789, horizontal ^ 0x9e3779b9, 0x02937ba4, 0x0063d771),
                  (123456789, vertical ^ 0x85ebca6b, 0x02937ba4, 0x0063d771))
        initial.construct_state((horizontal, vertical), states, entropy=pert)
        blob = initial.cpu.mem_read(initial.module + 0x98, 0xb38 - 0x98)
        sample.cpu.mem_write(sample.module + 0x98, bytes(blob))
        for i in range(360):
            if i % 60 == 0:
                settings = configurations[i // 60]
                commands.append("settings " + " ".join(map(str, settings)))
                sample.settings_for_motion(settings)
            if i in (92, 211, 293):
                commands.append("disable")
                sample.call(0x52cb0, sample.module, 0)
            elapsed = rng.choice((0.0, 0.0012, 0.002, 0.013, 0.052, 0.23, 0.97))
            frame = (int(i % 29 != 0), elapsed, f32(rng.uniform(-360, 360)), f32(rng.uniform(-90, 90)),
                     1.0, 2.0, 3.0, *(rng.uniform(-8, 8) for _ in range(3)))
            commands.append("frame " + " ".join(map(str, frame)))
            expected.append(sample.motion_frame(*frame))
    actual = subprocess.run([str(native), "--turn", "modern" if sample.version >= 25 else "legacy"],
                            input="\n".join(commands) + "\n", capture_output=True, text=True, check=True)
    outputs = [tuple(map(f32, map(float, line.split()))) for line in actual.stdout.splitlines()]
    assert len(outputs) == len(expected)
    for index, (observed, wanted) in enumerate(zip(outputs, expected, strict=True)):
        assert observed == wanted, (version, index, observed, wanted)
    assert any(horizontal for horizontal, _ in expected) and any(vertical for _, vertical in expected)
    print(f"{version}: {len(expected)} matching native and C++ stage-4 movement frames")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    cases = tuple(turn_cases())
    box_origins = tuple(product((-3.0, 0.0, 4.0), (0.0, 1.0, 7.0), (3.0, 5.0, 8.0)))
    eye_cases = tuple(product((0, 2, 3), (-0.25, 0.0, 0.375, 1.0, 1.25), (False, True)))
    sensitivity_cases = tuple(product((0.0, 0.1, 0.5, 0.8, 1.0), (False, True), (0x501c2, 0x50890)))
    variants = tuple(product((False, True), repeat=4))
    fallback_axes = ((0.0, -0.475), (0.425, 0.0), (150.0, -1.0), (-150.0, 1.0))
    for path in args.images:
        image = path.read_bytes()
        sample = TurnSample(image)
        sample.check_binding()
        for origin in box_origins:
            sample.check_target_point(1, origin, 0.375, False)
        for mode, partial, cache_hit in eye_cases:
            sample.check_target_point(mode, (1.0, 2.0, 3.0), partial, cache_hit)
        for case in sensitivity_cases:
            sample.check_sensitivity(*case)
        for case in cases:
            sample.check_turn(*case)
        for enabled, active, via_reference, has_method in variants:
            sample.check_turn(1.0, (0.425, -0.475), enabled=enabled, active=active,
                              via_reference=via_reference, has_method=has_method)
        for pending in fallback_axes:
            sample.check_turn(1.0, pending, has_method=False)
        count = len(cases) + len(variants) + len(fallback_axes)
        print(f"{path.parent.name}: {len(box_origins) + len(eye_cases)} target points, "
              f"{len(sensitivity_cases)} sensitivity updates, {count} turn cases, "
              "and one original JNI method lookup verified")
        cache_checks = SensitivityCacheSample(image).check_lifecycle()
        print(f"{path.parent.name}: {cache_checks} shared settings sensitivity cache checks passed")
        if args.native:
            check_motion(image, args.native.resolve(), path.parent.name)


if __name__ == "__main__":
    main()
