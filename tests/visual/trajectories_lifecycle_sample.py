"""Replay trajectory phase 2 and its association slot in both original images."""

import argparse
import sys
import math
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RBX, UC_X86_REG_RCX,
    UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0,
    UC_X86_REG_XMM11, UC_X86_REG_XMM12, UC_X86_REG_XMM13,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.trajectories_steps_sample import TrajectorySample, double_register


MISSING = (-1.0, -1.0, -1.0)
STAGE2 = 0xC56C0
SHARED_TICK = 0x49EAE4


class LifecycleSample(TrajectorySample):
    def __init__(self, image):
        super().__init__(image)
        self.slot = self.take(0xA4) + 0x9C
        self.settings_ref = self.take(8)
        self.projectile = self.take(0x200)
        self.projectiles = self.take(0x18)
        self.client = self.take(0xE0)
        self.bridge = self.take(0x238)
        self.gui = self.take(4)
        self.env_owner = self.take(0x20)
        self.jni = self.take(8)
        self.jni_vtable = self.take(0x328)
        self.module_vtable = self.take(0x80)
        self.radar = self.take(8)
        self.buckets = self.take(0x200)
        self.subscribers = self.take(16)
        self.calls = []

        self.put("Q", 0x49EE00, self.slot - 0x9C)
        self.put("i", self.slot, -1)
        self.put("Q", 0x49EA48, self.buckets)
        self.put("Q", 0x465680, self.take(1))
        self.put("i", SHARED_TICK, 0)
        self.put("Q", self.context + 0x28, self.settings_ref)
        self.put("Q", self.settings_ref, 1)
        self.put("Q", self.context + 0x48, self.projectiles)
        self.put("3Q", self.projectiles, self.list, self.list + 16, self.list + 16)
        self.put("2Q", self.list, self.projectile, 0)
        self.put("2Q", self.projectile, self.bridge, 2)
        self.put("i", self.projectile + 0xE0, 91)
        self.put("3d", self.projectile + 0x140, 3, 4, 5)
        self.put("B", self.projectile + 0x199, 1)
        self.put("2Q", self.player, self.bridge, 3)
        self.put("3d", self.player + 0x140, 3, 4, 5)
        self.put("f", self.player + 0x108, 1.62)
        self.put("3d", self.hud + 0xC8, *MISSING)
        self.put("d", self.hud + 0x140, -1)
        self.put("i", self.hud + 0x1E8, -1)
        self.put("f", self.hud + 0x270, 1)
        self.put("B", self.config + 0x5C0, 1)

        self.put("2Q", self.client, self.bridge, self.client)
        self.put("Q", self.context + 0x100, self.client)
        self.put("2Q", self.bridge, self.vtable, self.env_owner)
        self.put("Q", self.env_owner + 0x18, self.jni)
        self.put("Q", self.jni, self.jni_vtable)
        self.put("2Q", self.bridge + 0x228, 1, 2)
        self.put("Q", self.vtable + 0x48, 0x263520)
        self.put("Q", self.vtable + 0x198, self.exit + 0x250)
        self.stub(self.exit + 0x250, lambda *_: self.set(UC_X86_REG_RAX, self.age))
        for index, offset in enumerate((0x258, 0x260, 0x268)):
            address = self.exit + 0x260 + index * 16
            self.put("Q", self.vtable + offset, address)
            self.stub(address, lambda *_, axis=index: self.set_double(self.velocity[axis]))
        for index, (slot, callback) in enumerate(((0x2F8, self.read_gui), (0x320, self.read_tick),
                                                   (0xB8, lambda *_: None))):
            address = self.exit + 0x2A0 + index * 16
            self.put("Q", self.jni_vtable + slot, address)
            self.stub(address, callback)

        self.put("Q", self.radar, self.module_vtable + 0x40)
        self.put("Q", self.module_vtable + 0x78, self.exit + 0x2D0)
        self.stub(self.exit + 0x2D0, lambda *_: self.calls.append(("radar", self.get("i", self.slot)[0])))
        self.put("Q", self.hud, self.module_vtable)
        self.put("2Q", self.module_vtable + 0x30, 0xCB9E0, STAGE2)
        self.put("2Q", self.subscribers, self.radar, self.hud)
        self.put("Q", self.buckets + 2 * 24, self.subscribers)
        self.put("B", self.buckets + 0x1CA, 1)
        self.enable(True)

        for address in (0x30E70, 0x30F90):
            self.stub(address, lambda *_: None)
        self.stub(0xE8D20, lambda *_: self.set(UC_X86_REG_RAX, self.context))
        self.stub(0x31530, self.copy_frame)
        self.stub(0xC85B0, self.held_profile)
        self.stub(0xC70E0, self.flight_profile)
        self.stub(0xC7460, self.integrate)
        self.stub(0x4643E0, self.fill)
        self.stub(0x42D8E0, lambda *_: self.set_double(math.sin(double_register(self, UC_X86_REG_XMM0))))
        for address, trig in ((0x42DBB0, math.cos), (0x42DC30, math.sin)):
            self.stub(address, lambda *_, trig=trig: self.float_result(
                trig(struct.unpack("<f", struct.pack("<I", self.reg(UC_X86_REG_XMM0) & 0xFFFFFFFF))[0])))
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.calls.append("trajectory"), begin=STAGE2, end=STAGE2)

    def set_double(self, value):
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", value))[0])

    def read_gui(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.client and self.reg(UC_X86_REG_R8) == 1
        self.set(UC_X86_REG_RAX, self.gui)

    def read_tick(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.gui and self.reg(UC_X86_REG_R8) == 2
        self.set(UC_X86_REG_RAX, self.get("I", self.gui)[0])

    def copy_frame(self, *_):
        self.cpu.mem_write(self.reg(UC_X86_REG_RCX), bytes(self.cpu.mem_read(self.context, 0x78)))

    def fill(self, *_):
        target = self.reg(UC_X86_REG_RCX)
        value = self.reg(UC_X86_REG_RDX) & 0xFF
        self.cpu.mem_write(target, bytes([value]) * self.reg(UC_X86_REG_R8))
        self.set(UC_X86_REG_RAX, target)

    def held_profile(self, *_):
        self.calls.append("held")
        self.put("i4x4d", self.reg(UC_X86_REG_RCX), -1, 0 if self.held else -1, 0.4, 1.5, 0.03)

    def flight_profile(self, *_):
        self.calls.append("flight")
        self.put("i4x4d", self.reg(UC_X86_REG_RCX), -1, 0, 0.4, 1.5, 0.03)

    def integrate(self, *_):
        result = self.reg(UC_X86_REG_RCX)
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        assert caller in (0xC66C8, 0xC6F82)
        held = caller == 0xC6F82
        self.calls.append("integrate-held" if held else "integrate-flight")
        self.cpu.mem_write(result, bytes(0x118))
        points = self.take(64)
        self.put("8d", points, 3, 4, 5, 0.99, 3, 4, 6, 0.99)
        self.put("3Q", result + 0x60, points, points + 64, points + 64)
        self.put("i", result + 0xB0, self.hit if held else -1)
        self.put("3d", result + 0xD0, (3 if self.hit_position else -1) if held else -1,
                 -1, -1)

    def enable(self, enabled):
        self.put("Q", self.buckets + 2 * 24 + 8, self.subscribers + (16 if enabled else 8))
        if not enabled:
            self.invoke(0xCB9E0)

    def invoke(self, address):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.hud)
        self.set(UC_X86_REG_RDX, self.context)
        self.cpu.emu_start(address, self.exit, count=50000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def phase(self, tick, *, age=20, velocity=(0, 0, 1), held=True, hit=41, hit_position=True):
        self.calls = []
        self.age, self.velocity = age, velocity
        self.held, self.hit, self.hit_position = held, hit, hit_position
        if self.gui:
            self.put("i", self.gui, tick)
        else:
            assert tick == 0
        self.put("i", self.client + 0xD0, tick)
        self.put("i", self.player + 0xD0, -1)
        self.put("3f", self.projectile + 0x134, *(float.fromhex("0x1.fffffep+127"),) * 3)
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.set(UC_X86_REG_RAX, self.client)
        self.set(UC_X86_REG_RBX, self.bridge)
        self.set(UC_X86_REG_RBP, 1)
        self.set(UC_X86_REG_RSI, self.context)
        self.set(UC_X86_REG_RDI, 1)
        self.cpu.emu_start(0x2DF54, 0x2E0EA, count=50000)
        assert self.reg(UC_X86_REG_RIP) == 0x2E0EA
        assert self.get("i", SHARED_TICK) == (tick,)
        return tuple(self.calls), self.snapshot()

    def snapshot(self):
        slot, = self.get("i", self.slot)
        first, last = self.get("2Q", self.hud + 0x278)
        cache_size, = self.get("Q", self.hud + 0x268)
        flight_indices = tuple(self.get("i", row)[0] for row in range(first, last, 0x118))
        start, end = self.get("2Q", self.hud + 0x2F8)
        return slot, (end - start) // 32, flight_indices, cache_size


def verify(sample):
    empty = (-1, 0, (), 0)
    assert sample.phase(0) == ((), empty)
    initialized = (41, 2, (0,), 1)
    both = ("trajectory", "flight", "integrate-flight", "held", "integrate-held")
    assert sample.phase(11) == ((("radar", -1), *both), initialized)

    for index, offset in enumerate((0x18, 0x10, 0x28), 12):
        reference, = sample.get("Q", sample.context + offset)
        old, = sample.get("Q", reference)
        sample.put("Q", reference, 0)
        assert sample.phase(index, held=False) == ((), initialized)
        sample.put("Q", reference, old)
        assert sample.phase(index, held=False) == ((), initialized)

    # World and GUI replacement with the same integer do not clear any stage 2 output.
    sample.put("Q", sample.context + 0x110, sample.world + 0x80)
    sample.gui = sample.take(4)
    assert sample.phase(14, age=30, held=False) == ((), initialized)
    assert sample.phase(15, age=30, hit=42) == (
        (("radar", 41), "trajectory", "held", "integrate-held"), (42, 2, (1,), 1))

    sample.enable(False)
    frozen = (-1, 2, (1,), 1)
    assert sample.snapshot() == frozen
    assert sample.phase(16, held=False) == ((("radar", -1),), frozen)
    sample.enable(True)
    assert sample.phase(16, held=False) == ((), frozen)

    # A lower player age clears the ID-keyed cache before this stage scans flights.
    assert sample.phase(17, age=1, velocity=(0, 0, 0), hit_position=False) == (
        (("radar", -1), "trajectory", "flight", "held", "integrate-held"), (-1, 2, (), 1))
    assert sample.phase(1017, age=2, held=False) == (
        (("radar", -1), "trajectory", "held"), (-1, 0, (), 1))
    assert sample.phase(1018, age=3, held=False) == (
        (("radar", -1), "trajectory", "held"), empty)
    assert sample.phase(1019, age=4, hit=53) == ((("radar", -1), *both), (53, 2, (0,), 1))
    # Missing GUI falls back to zero and signed absolute expiry preserves the flight after tick rollback.
    sample.gui = 0
    assert sample.phase(0, age=5, held=False) == (
        (("radar", 53), "trajectory", "held"), (-1, 0, (1,), 1))
    sample.gui = sample.take(4)
    assert sample.phase(0, age=6) == ((), (-1, 0, (1,), 1))
    assert sample.phase(1119, age=6, held=False) == (
        (("radar", -1), "trajectory", "held"), (-1, 0, (2,), 1))
    assert sample.phase(1120, age=7, hit=53) == ((("radar", -1), *both), (53, 2, (0,), 1))
    sample.put("B", sample.config + 0x5C0, 0)
    assert sample.phase(1121, age=7, held=False) == (
        (("radar", 53), "trajectory", "held"), (-1, 0, (), 1))
    sample.put("B", sample.config + 0x5C0, 1)
    assert sample.phase(1121, age=7, held=False) == ((), (-1, 0, (), 1))
    assert sample.phase(1122, age=7, hit=53) == (
        (("radar", -1), "trajectory", "held", "integrate-held"), (53, 2, (1,), 1))

    # Wrapped expiry drops the cache record without removing its just-copied draw output.
    assert sample.phase(2**31 - 1, age=8, hit=55) == ((("radar", 53), *both), (55, 2, (0,), 0))
    sample.put("Q", sample.settings_ref, 0)
    sample.invoke(STAGE2)
    assert sample.snapshot() == empty
    assert sample.get("i", sample.hud + 0x290) == (8,)


def verify_shared_player(sample):
    reads = []
    positions = []
    warm_player = None
    entity_ref, = sample.get("Q", sample.player + 8)

    def seed_cached_player(*_):
        if warm_player:
            age, position = warm_player
            sample.put("i", sample.player + 0xD0, age)
            sample.put("3d", sample.player + 0x140, *position)

    def read_age(*_):
        if sample.reg(UC_X86_REG_RDX) == entity_ref:
            reads.append("age")

    def read_coordinate(axis):
        assert sample.reg(UC_X86_REG_RDX) == entity_ref
        reads.append("xyz"[axis])
        sample.set_double(10 * (axis + 1))

    def capture_position(*_):
        registers = (UC_X86_REG_XMM11, UC_X86_REG_XMM12, UC_X86_REG_XMM13)
        positions.append(tuple(double_register(sample, register) for register in registers))

    # The earlier subscriber's fixture supplies the already-populated phase 2 player wrapper.
    for address, callback in ((sample.exit + 0x2D0, seed_cached_player), (sample.exit + 0x250, read_age),
                              (0xC6E07, capture_position)):
        sample.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)
    for axis, slot in enumerate((0x2C8, 0x2D8, 0x2E8)):
        address = sample.exit + 0x370 + axis * 0x10
        sample.put("Q", sample.vtable + slot, address)
        sample.stub(address, lambda *_, axis=axis: read_coordinate(axis))

    sample.put("3d", sample.player + 0x140, *((sys.float_info.max,) * 3))
    sample.phase(11, age=25)
    assert reads == ["age", "x", "y", "z"], reads
    assert positions == [(10, 20, 30)] and sample.get("i", sample.hud + 0x290) == (25,), positions

    reads.clear()
    warm_player = (26, (100, 200, 300))
    sample.phase(12, age=1)
    assert not reads, reads
    assert positions == [(10, 20, 30), (100, 200, 300)], positions
    assert sample.get("i", sample.hud + 0x290) == (26,)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs="+", type=Path)
    for image in parser.parse_args().images:
        sample = image.read_bytes()
        verify(LifecycleSample(sample))
        verify_shared_player(LifecycleSample(sample))
        print(f"{image.parent.name}: phase 2 trajectory lifecycle and association passed, "
              "shared player reads 4 cold and 0 warm")
