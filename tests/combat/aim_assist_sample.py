"""Compare tracked association publication in both original images and OpenDrip."""

import argparse
import sys
from dataclasses import dataclass, replace
import math
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP,
    UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM1,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_queue_differential import QueueSample


UINT64_MAX = (1 << 64) - 1
FLOAT_CACHE_MISS = 3.4028234663852886e38


@dataclass(frozen=True)
class Options:
    target_mode: int = 0
    flags: int = 0
    range: float = 6
    angle: float = 180
    retention: float = 100
    reach: float = 3.5


@dataclass(frozen=True)
class Entity:
    id: int
    position: tuple
    flags: int = (1 << 2) | (1 << 9)
    eye_height: float = 1.6
    health: float = 20


@dataclass(frozen=True)
class Frame:
    entities: tuple
    flags: int = 15 | (1 << 6)
    age: int = 100
    now: int = 1000
    other_attack: int = 0
    position: tuple = (0, 0, 0)
    eye_height: float = 1.6
    yaw: float = 0
    pitch: float = 0


def bit(flags, index):
    return bool(flags & (1 << index))


class AssociationSample(QueueSample):
    def __init__(self, image):
        super().__init__(image)
        self.module = self.take(0xB70)
        self.provider = self.take(0xB0)
        self.player = self.take(0x200)
        self.settings = self.take(0x2B0)
        self.hit = self.take(0x60)
        self.bridge = self.take(8)
        self.other_attack = self.take(0x10338)
        self.wrappers = tuple(self.take(0x200) for _ in range(8))
        self.put("Q", 0x49EE00, self.provider)
        self.put("Q", 0x49ECB8, self.other_attack)
        self.put("Q", 0x49ED50, self.take(0xD0))
        self.put("Q", 0x48D9B8, self.exit + 0x100)
        self.stub(self.exit + 0x100, self.attack_key)

        # The fixture supplies host observations and skips the unrelated rotation work.
        self.stub(0x51030, lambda *_: None)
        self.stub(0x519C0, lambda *_: None)
        self.stub(0x51CB0, lambda *_: None)
        self.stub(0x523E0, lambda *_: self.set(UC_X86_REG_RAX, bit(self.frame.flags, 6)))
        self.stub(0x28940, lambda *_: self.read_flag(7, entry=True))
        self.stub(0x535B0, lambda *_: self.read_flag(8, entry=True, register=UC_X86_REG_RDX))
        self.stub(0x4646A0, self.hypot)

        self.put("Q", self.window + 0xC0, self.hit)
        self.put("Q", self.bridge, self.vtable)
        for slot, callback in (
            (0x10, self.no_vehicle),
            (0xC0, lambda *_: self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RDX) == self.reg(UC_X86_REG_R8))),
            (0x100, lambda *_: self.read_flag(9, register=UC_X86_REG_R8)),
            (0x138, lambda *_: self.read_flag(3, register=UC_X86_REG_RDX)),
            (0x1E8, lambda *_: self.float_result(self.entity(self.reg(UC_X86_REG_RDX)).health)),
        ):
            address = self.exit + 0x200 + slot
            self.put("Q", self.vtable + slot, address)
            self.stub(address, callback)

        self.put("Q", self.context + 0x10, self.context + 0x108)
        self.put("Q", self.context + 0x18, self.context + 0x110)
        self.put("Q", self.context + 0x28, self.context + 0x118)
        self.put("2Q", self.context + 0x38, self.context + 0x130, self.context + 0x140)
        self.put("I", self.settings + 0x2A4, 0)
        self.put("2Q", self.player, self.bridge, self.player)
        self.reset()

    def reset(self):
        self.cpu.mem_write(self.module, bytes(0xB70))
        self.put("i", self.provider + 0xA4, -1)
        return -1

    def entity(self, pointer):
        return self.frame.entities[self.wrappers.index(pointer)]

    def read_flag(self, index, *, entry=False, register=UC_X86_REG_RCX):
        pointer = self.reg(register)
        if entry:
            pointer, = self.get("Q", pointer)
        self.set(UC_X86_REG_RAX, bit(self.entity(pointer).flags, index))

    def attack_key(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 1
        self.set(UC_X86_REG_RAX, 0x8000 if bit(self.frame.flags, 4) else 0)

    def no_vehicle(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), 0, 0)

    def hypot(self, *_):
        values = [struct.unpack("<d", struct.pack("<Q", self.reg(register) & 0xFFFFFFFFFFFFFFFF))[0]
                  for register in (UC_X86_REG_XMM0, UC_X86_REG_XMM1)]
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", math.hypot(*values)))[0])

    def configure(self, options, frame):
        self.frame = frame
        self.put("i", self.config + 0x18, options.target_mode)
        self.put("7B", self.config + 0x21, *(bit(options.flags, i) for i in range(7)))
        self.put("2f", self.config + 0x30, options.range, options.angle)
        self.put("f", self.config + 0x3C, options.retention)
        self.put("B", self.config + 0x2C8, bit(options.flags, 7))
        self.put("f", self.config + 0x2DC, options.reach)
        self.put("B", self.config + 0x6B9, bit(options.flags, 8))
        self.put("B", self.config + 0x6A5, bit(options.flags, 9))
        self.put("B", self.config + 0x618, bit(options.flags, 10))
        self.put("B", self.config + 0x625, bit(options.flags, 10))
        self.put("B", self.config + 0x360, bit(frame.flags, 5))
        self.put("Q", self.other_attack + 0x10330, frame.other_attack)
        self.put("3Q", self.context + 0x108, int(bit(frame.flags, 2)),
                 self.player if bit(frame.flags, 1) else 0, self.settings if bit(frame.flags, 3) else 0)
        self.put("B", self.context + 0x64, bit(frame.flags, 0))
        self.put("Q", self.context + 0x50, frame.now)
        self.put("i", self.hit + 0x44, int(bit(frame.flags, 7)))
        self.put("i", self.player + 0xD0, frame.age)
        self.put("f", self.player + 0x108, frame.eye_height)
        self.put("f", self.player + 0x11C, frame.yaw)
        self.put("f", self.player + 0x124, frame.pitch)
        self.put("3d", self.player + 0x140, *frame.position)

        players = []
        vehicle = 0
        for index, entity in enumerate(frame.entities):
            wrapper = self.wrappers[index]
            obj = self.player if bit(entity.flags, 0) else wrapper
            if bit(entity.flags, 1):
                vehicle = wrapper
            if bit(entity.flags, 2):
                players.append(wrapper)
            self.put("2Q", wrapper, self.bridge, obj)
            self.put("i", wrapper + 0xE0, entity.id)
            self.put("f", wrapper + 0xFC, FLOAT_CACHE_MISS)
            self.put("f", wrapper + 0x108, entity.eye_height)
            self.put("3d", wrapper + 0x140, *entity.position)
            self.put("B", wrapper + 0x18D, 0xFF)
            for offset, flag in ((0x189, 4), (0x196, 2), (0x19F, 6), (0x1A0, 5)):
                self.put("B", wrapper + offset, bit(entity.flags, flag))
        self.put("2Q", self.player + 0xB8, vehicle, 0)
        self.put("2Q", self.context + 0x130, self.list, self.list + 16 * len(players))
        self.put("2Q", self.context + 0x140, self.list + 0x100, self.list + 0x100 + 16 * len(frame.entities))
        for index, wrapper in enumerate(players):
            self.put("2Q", self.list + 16 * index, wrapper, 0)
        for index, wrapper in enumerate(self.wrappers[:len(frame.entities)]):
            self.put("2Q", self.list + 0x100 + 16 * index, wrapper, 0)

    def run(self, phase, options, frame):
        if phase == "reset":
            return self.reset()
        if phase != "disable":
            self.configure(options, frame)
        return self.call_phase(phase)

    def call_phase(self, phase):
        if phase != "disable":
            self.put("i", self.context + 0x160, int(phase))
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, self.context + 0x160)
        self.cpu.emu_start(0x52CB0 if phase == "disable" else 0x4F9F0, self.exit, count=20000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        return self.get("i", self.provider + 0xA4)[0]

    def check_attack_state(self):
        observations = []

        def observe_time(_cpu, _access, address, size, _value, _data):
            assert (address, size) == (self.other_attack + 0x10330, 8)
            observations.append((self.reg(UC_X86_REG_RIP), size))

        def observe_state(_cpu, _access, _address, size, value, _data):
            observations.append((self.reg(UC_X86_REG_RIP), size, value & ((1 << (8 * size)) - 1)))

        base = Frame((Entity(41, (0, 0, 2)),))
        enabled = 1 << 5
        held = 1 << 4
        states = (
            # Flags, stamp, prior count and active state, counter write RVA and value, time read.
            (0, 800, 3, 1, 0x4FE6B, 4, False),
            (enabled, 800, 3, 0, 0x4FE52, 0, True),
            (enabled, 799, 0, 1, 0x4FE6B, 1, True),
            (enabled | held, 1001, 3, 0, 0x4FE52, 0, False),
            (0, 800, UINT64_MAX, 0, 0x4FE6B, 0, False),
        )
        stamp = self.other_attack + 0x10330
        counter = self.module + 0xB20
        hooks = (
            self.cpu.hook_add(UC_HOOK_MEM_READ, observe_time, begin=stamp, end=stamp + 7),
            self.cpu.hook_add(UC_HOOK_MEM_WRITE, observe_state, begin=counter, end=counter + 9),
        )
        try:
            for flags, last_attack, prior_count, prior_active, write, count, reads_time in states:
                self.reset()
                self.put("Q2B", counter, prior_count, 1 - prior_active, prior_active)
                observations.clear()
                frame = replace(base, flags=base.flags | flags, other_attack=last_attack)
                assert self.run("6", Options(), frame) == 41
                expected = [(0x4FE42, 8)] if reads_time else []
                active = int(count == 0)
                expected.extend(((write, 8, count), (0x4FE7C, 1, prior_active), (0x4FE85, 1, active)))
                assert observations == expected, (frame, observations, expected)
                assert self.get("Q2B", counter) == (count, prior_active, active)

            self.reset()
            self.put("Q2B", counter, 0, 0, 1)
            observations.clear()
            assert self.run("6", Options(flags=1), base) == -1
            assert observations == [(0x4FE6B, 8, 1), (0x4FE7C, 1, 1), (0x4FE85, 1, 0), (0x4FEBD, 2, 0)]
            assert self.get("Q2B", counter) == (1, 0, 0)
        finally:
            for hook in hooks:
                self.cpu.hook_del(hook)
        return len(states) + 1


class AssociationReadSample(AssociationSample):
    def __init__(self, image):
        super().__init__(image)
        self.reads = []
        for slot, name, register, callback in (
            (0x10, "vehicle", UC_X86_REG_R8, self.vehicle_result),
            (0x100, "visibility", UC_X86_REG_R8, self.visibility_result),
            (0x138, "removed", UC_X86_REG_RDX, lambda *_: self.read_flag(3, register=UC_X86_REG_RDX)),
            (0x148, "player type", UC_X86_REG_RDX, lambda *_: self.read_flag(2, register=UC_X86_REG_RDX)),
            (0x1C8, "id", UC_X86_REG_RDX, lambda p: self.set(UC_X86_REG_RAX, self.entity(p).id)),
            (0x1D8, "eye", UC_X86_REG_RDX, lambda p: self.float_result(self.subject(p).eye_height)),
            (0x1E8, "health", UC_X86_REG_RDX, lambda p: self.float_result(self.entity(p).health)),
            (0x2C8, "x", UC_X86_REG_RDX, lambda p: self.coordinate_result(p, 0)),
            (0x2D8, "y", UC_X86_REG_RDX, lambda p: self.coordinate_result(p, 1)),
            (0x2E8, "z", UC_X86_REG_RDX, lambda p: self.coordinate_result(p, 2)),
            (0x318, "yaw", UC_X86_REG_RDX, lambda *_: self.float_result(self.frame.yaw)),
            (0x328, "pitch", UC_X86_REG_RDX, lambda *_: self.float_result(self.frame.pitch)),
            (0xF8, "invisible to local", UC_X86_REG_RDX, lambda *_: self.read_flag(5, register=UC_X86_REG_RDX)),
            (0x108, "invisible", UC_X86_REG_RDX, lambda *_: self.read_flag(4, register=UC_X86_REG_RDX)),
            (0xE8, "team one", UC_X86_REG_RDX, lambda *_: self.read_flag(6, register=UC_X86_REG_RDX)),
            (0xF0, "team two", UC_X86_REG_RDX, lambda *_: self.set(UC_X86_REG_RAX, 0)),
        ):
            address = self.exit + 0x700 + slot
            self.put("Q", self.vtable + slot, address)
            self.stub(address, self.bridge_read(name, register, callback))

        # Settings and entities use separate implementations of virtual slot +0x10.
        settings_bridge = self.take(8)
        settings_vtable = self.take(0x18)
        self.put("2Q", self.settings, settings_bridge, self.settings)
        self.put("Q", settings_bridge, settings_vtable)
        self.put("Q", settings_vtable + 0x10, self.exit + 0x720)
        self.stub(self.exit + 0x720, self.sensitivity_result)
        self.put("Q", self.vtable + 0xC0, self.exit + 0x7C0)
        self.stub(self.exit + 0x7C0, self.identity_result)

        for address, name, register in (
            (0x28940, "friend", UC_X86_REG_RCX),
            (0x535B0, "module 6", UC_X86_REG_RDX),
        ):
            self.cpu.hook_add(UC_HOOK_CODE, self.observe_entry(name, register), begin=address, end=address)
        self.cpu.hook_add(UC_HOOK_CODE, self.observe_target_point, begin=0x51CB0, end=0x51CB0)

    def subject(self, pointer):
        return self.frame if pointer == self.player else self.entity(pointer)

    def observe(self, name, pointer=None):
        subject = None if pointer in (None, self.player) else self.wrappers.index(pointer)
        self.reads.append((name, subject))

    def bridge_read(self, name, register, callback):
        def read(*_):
            pointer = self.reg(register)
            self.observe(name, pointer)
            callback(pointer)
        return read

    def observe_entry(self, name, register):
        def read(*_):
            pointer, = self.get("Q", self.reg(register))
            self.observe(name, pointer)
        return read

    def observe_target_point(self, *_):
        entry, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        pointer, = self.get("Q", entry)
        self.observe("target point", pointer)

    def identity_result(self, *_):
        first = self.reg(UC_X86_REG_RDX)
        second = self.reg(UC_X86_REG_R8)
        self.observe("local identity" if first == self.player else "vehicle identity", second)
        self.set(UC_X86_REG_RAX, first == second)

    def sensitivity_result(self, *_):
        self.observe("sensitivity")
        self.float_result(0)

    def vehicle_result(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.vehicle, 0)

    def coordinate_result(self, pointer, axis):
        value = self.subject(pointer).position[axis]
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", value))[0])

    def visibility_result(self, pointer):
        caller, = self.get("Q", self.reg(UC_X86_REG_RSP))
        assert caller in (0x5058F, 0x50825)
        flags = self.entity(pointer).flags
        visible = bit(flags, 9) and (caller == 0x5058F or not bit(flags, 10))
        self.set(UC_X86_REG_RAX, visible)

    def make_cache_cold(self):
        self.vehicle, = self.get("Q", self.player + 0xB8)
        self.put("2Q", self.player + 0xB8, 0, 0)
        self.put("f", self.settings + 0x2A4, FLOAT_CACHE_MISS)
        self.put("2B", self.config + 0x6A8, 1, 1)
        for wrapper in (self.player, *self.wrappers[:len(self.frame.entities)]):
            self.put("3d", wrapper + 0x140, *(sys.float_info.max,) * 3)
            for offset in (0x108, 0x11C, 0x124):
                self.put("f", wrapper + offset, FLOAT_CACHE_MISS)
            if wrapper != self.player:
                self.put("i", wrapper + 0xE0, -1)
                for offset in (0x189, 0x196, 0x19F, 0x1A0):
                    self.put("B", wrapper + offset, 0xFF)

    def check_delayed_reads(self):
        def observations(subject, *names):
            return [(name, subject) for name in names]

        def geometry(subject):
            return observations(subject, "x", "y", "eye", "z")

        def liveness(subject):
            return observations(subject, "local identity", "removed", "health", "player type")

        def player_policy(subject):
            return observations(subject, "invisible to local", "team one", "team two", "friend", "module 6")

        checked = 0

        def expect(label, wanted, reads):
            nonlocal checked
            self.reads.clear()
            actual = self.call_phase("6")
            assert actual == wanted, (label, actual, wanted)
            assert self.reads == reads, (label, self.reads, reads)
            checked += 1

        def check(label, options, frame, wanted, reads, *, retained=None):
            self.reset()
            self.configure(options, frame)
            self.make_cache_cold()
            if retained is not None:
                self.put("i", self.module + 0xAF8, retained)
                self.put("B", self.module + 0xB05, 1)
            expect(label, wanted, reads)

        candidate = Entity(41, (0, 0, 2))
        base = Frame((candidate,))
        options = Options(flags=(1 << 6) | (1 << 8) | (1 << 9) | (1 << 10))
        sensitivity = observations(None, "sensitivity")
        fresh_prefix = sensitivity + geometry(None) + observations(None, "yaw", "vehicle")
        fresh_filter = liveness(0) + player_policy(0) + observations(0, "visibility")
        check("interaction denied", options, replace(base, flags=base.flags & ~1), -1, [])
        check("empty new scan", options, Frame(()), -1, fresh_prefix)
        check("local identity", options, Frame((replace(candidate, flags=candidate.flags | 1),)), -1,
              fresh_prefix + observations(None, "local identity"))
        check("removed", options, Frame((replace(candidate, flags=candidate.flags | (1 << 3)),)), -1,
              fresh_prefix + observations(0, "local identity", "removed"))
        check("health zero", options, Frame((replace(candidate, health=0),)), -1,
              fresh_prefix + observations(0, "local identity", "removed", "health"))
        check("player type rejected", replace(options, target_mode=1), base, -1, fresh_prefix + liveness(0))
        check("invisibility rejected", options, Frame((replace(candidate, flags=candidate.flags | (1 << 5)),)), -1,
              fresh_prefix + liveness(0) + player_policy(0)[:1])
        check("team rejected", options, Frame((replace(candidate, flags=candidate.flags | (1 << 6)),)), -1,
              fresh_prefix + liveness(0) + player_policy(0)[:3])
        check("friend rejected", options, Frame((replace(candidate, flags=candidate.flags | (1 << 7)),)), -1,
              fresh_prefix + liveness(0) + player_policy(0)[:4])
        check("module 6 rejected", options, Frame((replace(candidate, flags=candidate.flags | (1 << 8)),)), -1,
              fresh_prefix + liveness(0) + player_policy(0))
        invisible_mob = replace(candidate, flags=(candidate.flags & ~(1 << 2)) | (1 << 4))
        check("non-player invisibility rejected", replace(options, target_mode=1), Frame((invisible_mob,)), -1,
              fresh_prefix + liveness(0) + observations(0, "invisible"))
        check("first visibility rejected", options, Frame((replace(candidate, flags=1 << 2),)), -1,
              fresh_prefix + fresh_filter)
        check("second visibility rejected", options, Frame((replace(candidate, flags=candidate.flags | (1 << 10)),)),
              -1, fresh_prefix + fresh_filter + geometry(0) + observations(None, "pitch") + observations(0, "visibility"))
        check("minimum distance rejected", replace(options, flags=options.flags | (1 << 5)), base, -1,
              fresh_prefix + fresh_filter + geometry(0))

        duplicate = replace(candidate, flags=candidate.flags | (1 << 3))
        farther = Entity(42, (0, 0, 3))
        retained_frame = Frame((farther, candidate, duplicate))
        retained_ids = [("id", 0), ("id", 1)]
        retained_filter = liveness(1) + player_policy(1) + observations(1, "visibility")
        check("retained first matching id", options, retained_frame, 41,
              retained_ids + retained_filter + geometry(None) + geometry(1) + observations(None, "yaw", "pitch")
              + observations(1, "visibility") + sensitivity, retained=41)
        expect("warm retained caches", 41, observations(1, "local identity", "friend", "module 6", "visibility", "visibility"))
        check("retained distance before yaw and pitch", replace(options, range=1), retained_frame, 41,
              retained_ids + retained_filter + geometry(None) + geometry(1) + sensitivity, retained=41)
        check("retained angle before second visibility", replace(options, angle=1), replace(retained_frame, yaw=90), 41,
              retained_ids + retained_filter + geometry(None) + geometry(1) + observations(None, "yaw", "pitch")
              + sensitivity, retained=41)
        check("expired target enters fresh scan with its removal cached", replace(options, retention=0),
              Frame((duplicate, farther)), 42,
              observations(0, "id", "local identity", "removed") + fresh_prefix + observations(0, "local identity")
              + retained_filter + geometry(1) + observations(None, "pitch")
              + observations(1, "visibility", "target point", "id"), retained=41)

        vehicle = Entity(40, (0, 0, 1), candidate.flags | (1 << 1))
        tie = Entity(43, (0, 0, -2))
        frame = Frame((vehicle, candidate, farther, tie))
        reads = fresh_prefix.copy()
        for index in range(len(frame.entities)):
            reads += liveness(index) + player_policy(index) + observations(index, "visibility") + geometry(index)
            if index == 0:
                reads += observations(None, "pitch")
            reads += observations(index, "visibility", "vehicle identity")
            if index in (1, 3):
                reads += observations(index, "target point", "id")
        check("scan all entries and read ids only for accepted scores", options, frame, 43, reads)
        assert [self.get("i", wrapper + 0xE0)[0] for wrapper in self.wrappers[:4]] == [-1, 41, -1, 43]
        return checked


def trace_input(phase, options, frame):
    if phase in ("disable", "reset"):
        return phase
    values = [phase, options.target_mode, options.flags, options.range, options.angle, options.retention,
              options.reach, frame.flags, frame.age, frame.now, frame.other_attack,
              *frame.position, frame.eye_height, frame.yaw, frame.pitch, len(frame.entities)]
    for entity in frame.entities:
        values += [entity.id, entity.flags, *entity.position, entity.eye_height, entity.health]
    return " ".join(str(value) for value in values)


def cases():
    basic = Options()
    near = Entity(41, (0, 0, 2))
    far = Entity(42, (0, 0, 3))
    tie = Entity(43, (0, 0, -2))
    default = Frame((near, far))
    attacking = replace(default, flags=default.flags | (1 << 4))
    angle_fail = replace(basic, angle=10)
    held = replace(basic, flags=1 << 1)
    blocked = replace(basic, flags=1 << 2)
    hold_retained = replace(basic, flags=1 << 3, retention=0)
    mob = replace(far, flags=1 << 9)

    def step(phase, expected, frame=default, options=basic):
        return phase, options, frame, expected

    def group(*steps):
        return (step("reset", -1), *steps)

    yield from group(step("6", 43, replace(default, entities=(near, far, tie))),
                     step("4", -1), step("6", 43), step("6", 43), step("6", 41))
    yield from group(step("6", 42, options=replace(basic, target_mode=1), frame=Frame((near, mob))),
                     step("6", 42, options=replace(basic, target_mode=2), frame=Frame((near, mob))))
    yield from group(step("6", 41, options=replace(basic, target_mode=2), frame=Frame((near, mob))))
    yield from group(step("6", 41), step("4", 41),
                     step("6", -1, replace(default, flags=default.flags & ~1)),
                     step("6", 41, Frame((far, near))), step("6", -1, replace(default, age=99)),
                     step("6", 42, replace(default, age=99, entities=(far,))),
                     step("disable", -1), step("4", -1))
    for flag in (1, 2, 3):
        yield from group(step("6", 41), step("4", -1, replace(default, flags=default.flags & ~(1 << flag))),
                         step("6", -1, replace(default, flags=default.flags & ~(1 << flag))),
                         step("6", 42, replace(default, entities=(far,))))
    yield from group(step("6", 41), step("6", -1, replace(default, flags=default.flags & ~(1 << 6)), held),
                     step("4", -1, options=held), step("6", 41, options=held))
    yield from group(step("6", 41, replace(default, flags=default.flags | (1 << 7)), blocked),
                     step("6", -1, replace(attacking, flags=attacking.flags | (1 << 7)), blocked),
                     step("6", 41, attacking, blocked))
    click = replace(basic, flags=1)
    recent = replace(default, flags=default.flags | (1 << 5))
    recent_on_block = replace(recent, flags=recent.flags | (1 << 7), other_attack=800)
    yield from group(step("6", 41, recent, blocked), step("6", -1, recent_on_block, blocked),
                     step("4", -1, recent_on_block, blocked),
                     step("6", 41, replace(recent_on_block, other_attack=799), blocked),
                     step("6", 41, replace(recent, other_attack=800), blocked))
    yield from group(step("6", -1, options=click), step("6", 41, attacking, click),
                     step("6", 41, replace(recent, other_attack=800), click),
                     step("6", -1, replace(recent, other_attack=799), click),
                     step("6", -1, replace(recent, other_attack=1001), click))
    activity_times = (
        (default, 1000, 800, -1),                        # Disabled and recent.
        (attacking, 1000, 800, 41),                      # Physical press while disabled.
        (replace(attacking, flags=attacking.flags | (1 << 5)), 1000, 1001, 41),
        (recent, 1000, 1000, 41),                        # Difference zero.
        (recent, 0, 0, 41),                              # Timestamp zero is an ordinary value.
        (recent, 200, 0, 41),
        (recent, 201, 0, -1),
        (recent, 0, UINT64_MAX, 41),                     # Age one across the wrap.
        (recent, 100, UINT64_MAX - 99, 41),               # Age 200 across the wrap.
        (recent, 100, UINT64_MAX - 100, -1),              # Age 201 across the wrap.
        (recent, UINT64_MAX, 0, -1),                     # An apparently negative signed age is stale.
        (recent, UINT64_MAX, 1, -1),
    )
    yield from group(*(step("6", expected, replace(frame, now=now, other_attack=stamp), click)
                       for frame, now, stamp, expected in activity_times))
    for flag in (0, 1, 3, 5):
        yield from group(step("6", 42, replace(default, entities=(replace(near, flags=near.flags | (1 << flag)), far))))
    for candidate_flag, option_flag in ((5, 4), (6, 8), (7, 9), (8, 10)):
        test = replace(default, entities=(replace(near, flags=near.flags | (1 << candidate_flag)), far))
        enabled = replace(basic, flags=1 << option_flag)
        yield from group(step("6", 41 if option_flag == 4 else 42, test, enabled))
    yield from group(step("6", 42, replace(default, entities=(replace(near, health=0), far))))
    yield from group(step("6", 42, replace(default, entities=(replace(near, health=-1), far))))
    yield from group(step("6", 41, replace(default, entities=(replace(near, flags=near.flags | (1 << 4)), far))))
    yield from group(step("6", -1, Frame((replace(mob, flags=mob.flags | (1 << 4)),)),
                          replace(basic, target_mode=1)))
    yield from group(step("6", 42, replace(default, entities=(replace(near, flags=1 << 2), far)),
                          replace(basic, flags=1 << 6)))
    yield from group(step("6", 41, replace(default, entities=(near,)), replace(basic, range=2)),
                     step("6", -1, replace(default, entities=(far,)), replace(basic, range=2, retention=0)))
    yield from group(step("6", 41, replace(default, entities=(tie, near)), angle_fail),
                     step("4", 41, options=angle_fail),
                     step("6", 41, replace(default, yaw=90), angle_fail),
                     step("4", -1, options=angle_fail),
                     step("6", 41, replace(default, yaw=350), angle_fail),
                     step("4", 41, options=angle_fail))
    minimum = replace(basic, flags=1 << 5)
    yield from group(step("6", 42, options=minimum), step("6", 42), step("reset", -1), step("6", 41),
                     step("6", 41, options=minimum),
                     step("4", -1, options=minimum))
    for x, expected in ((2.75, -1), (3.25, 41)):
        threshold = replace(minimum, flags=minimum.flags | (1 << 7))
        frame = Frame((replace(near, position=(0, 0, x)),))
        yield from group(step("6", expected, frame, threshold), step("reset", -1), step("6", 41, frame),
                         step("6", 41, frame, threshold),
                         step("4", expected, frame, threshold))
    yield from group(step("6", 41, attacking, hold_retained),
                     step("6", 41, replace(attacking, entities=(replace(near, position=(0, 0, 7)), far)),
                          hold_retained),
                     step("4", 41, options=hold_retained),
                     step("6", 42, replace(default, entities=(replace(near, position=(0, 0, 7)), far)), hold_retained))
    out_of_range = replace(recent, entities=(replace(near, position=(0, 0, 7)), far))
    yield from group(step("6", 41, attacking, hold_retained),
                     step("6", 41, replace(out_of_range, other_attack=800), hold_retained),
                     step("6", 41, replace(out_of_range, other_attack=799, flags=out_of_range.flags | (1 << 4)),
                          hold_retained),
                     step("6", 42, replace(out_of_range, other_attack=799), hold_retained))
    yield from group(step("6", 41, attacking, hold_retained),
                     step("6", 42, replace(attacking, entities=(replace(near, flags=near.flags | (1 << 3)), far)),
                          hold_retained))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    steps = list(cases())
    expected = [step[3] for step in steps]
    for path in args.images:
        image = path.read_bytes()
        sample = AssociationSample(image)
        updates = sample.check_attack_state()
        for index, (phase, options, frame, wanted) in enumerate(steps, 1):
            result = sample.run(phase, options, frame)
            assert result == wanted, (path, index, phase, options, frame, wanted, result)
        delayed_reads = AssociationReadSample(image).check_delayed_reads()
        print(f"{path.parent.name}: {len(steps)} publication observations, {updates} attack state update sequences, "
              f"and {delayed_reads} host read sequences")
    trace = "\n".join(trace_input(phase, options, frame) for phase, options, frame, _ in steps) + "\n"
    output = subprocess.run([str(args.native.resolve())], input=trace, check=True, capture_output=True, text=True)
    actual = [int(line) for line in output.stdout.splitlines()]
    assert len(actual) == len(expected), (len(actual), len(expected))
    for index, (wanted, result) in enumerate(zip(expected, actual), 1):
        assert result == wanted, (index, steps[index - 1], wanted, result)
    print(f"C++ trace: {len(steps)} matching publication observations")


if __name__ == "__main__":
    main()
