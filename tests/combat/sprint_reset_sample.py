"""Replay module 1's key modes and module 35 handoff in both memory captures."""

import argparse
import sys
from dataclasses import dataclass, replace
from pathlib import Path
import random
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0,
    UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


MASK64 = (1 << 64) - 1
SCANS = {2: 17, 4: 31, 7: 42}
KEYS = {2: 0x57, 4: 0x53, 7: 0xa0}
EXTENDED = {2: 0x11, 4: 0xe01f, 7: 0x2a}
MODE_SLOTS = (2, 4, 7)
ID_OFFSETS = (0xa8, 0xa4, 0xa0, 0x9c, 0x98, 0x94)


@dataclass(frozen=True)
class Step:
    name: str
    mode: int = 0
    time: int = 1000
    end_time: int | None = None
    first: int = 20
    second: int = 12
    seed: int = 5489
    operation: str = "tick"
    interactive: bool = True
    references: int = 7
    sprinting: bool = True
    sprint_down: bool = True
    warm: bool = False
    physical: int = 0x8000
    scan: int = SCANS[2]
    weapon_only: bool = False
    weapon: bool = True
    age: int = 100
    last_attack: int = 98
    identifiers: tuple[int, ...] = (-1,) * 6
    roster: tuple[tuple[int, int], ...] = ((10, 2), (20, 4))
    selected: int = 0
    consumer: bool = False

    @property
    def second_time(self):
        return self.time if self.end_time is None else self.end_time


@dataclass(frozen=True)
class Result:
    phase: int
    start_clock: int
    start_delay: int
    end_clock: int
    end_delay: int
    hurt: int
    latched: int
    blocked_before_consumer: int
    module35: int
    actions: tuple
    observations: tuple
    consumer_actions: tuple


class Module1Sample(Sample):
    module = Sample.heap
    module35 = Sample.heap + 0x1000
    associated = Sample.heap + 0x1200
    player = Sample.heap + 0x2000
    settings = Sample.heap + 0x2400
    candidates = (Sample.heap + 0x2800, Sample.heap + 0x2c00, Sample.heap + 0x3000)
    item = Sample.heap + 0x3400
    stack_item = Sample.heap + 0x3500
    inventory = Sample.heap + 0x3600
    holders = Sample.context + 0x200
    roster = Sample.context + 0x240
    roster_items = Sample.context + 0x280
    bridge = Sample.vtable + 0x400
    methods = Sample.vtable + 0x600
    reference_methods = Sample.vtable + 0xa00
    random_table = 0x467628

    def __init__(self, image, indirect):
        super().__init__(image)
        capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        self.put("Q", 0x465210, 0x49e208)
        self.modern = self.get("i", 0x49e208)[0] == 54
        assert self.get("i", 0x49e208) == ((54 if self.modern else 15),)
        assert self.get("4i", 0x46d904) == tuple(
            address - 0x46d904 for address in (0xbfd56, 0xbfd71, 0xbfd61, 0xbfd6c))

        for table, slots in (
            (0x46d930, {0x00: 0xc00f0, 0x08: 0xc0260, 0x20: 0xc0280, 0x28: 0x3e380,
                        0x30: 0xc02b0, 0x38: 0xbfd30}),
            (0x470e30, {0xa0: 0xf2e60, 0x110: 0xf3310, 0x120: 0xf3380,
                        0x198: 0xf3db0, 0x1a0: 0xf3de0, 0x1c8: 0xf3fb0}),
            (0x471978, {0x50: 0x1d6c40, 0x58: 0x1d6df0, 0x68: 0x1d70d0}),
            (self.random_table, {0x00: 0x493c0, 0x08: 0x49560, 0x10: 0x49570}),
        ):
            for slot, entry in slots.items():
                assert self.get("Q", table + slot)[0] - capture_base == entry, (hex(table), hex(slot))
                self.put("Q", table + slot, entry)

        for stub, iat in ((0x48d9b8, 0x10c93e0), (0x48d990, 0x10c93b8)):
            assert self.get("Q", stub) == self.get("Q", iat)
        for index, offset in enumerate((0x18, 0x10, 0x28)):
            self.put("Q", self.context + offset, self.holders + index * 8)
        self.put("Q", self.context + 0x38, self.roster)
        self.put("Q", 0x49ee00, self.associated)
        self.put("Q", 0x49edc0, self.module35)
        self.put("Q", 0x4a4ec0, 0x1234)
        self.put("Q", 0x4a4ec8, 0x2345)
        self.put("Q", self.bridge, self.methods)
        for index, address in enumerate((self.player, self.settings, *self.candidates), 1):
            reference = address + 0x280
            self.put("3Q8xB", address, self.bridge, index, reference, indirect)
            self.put("2Q", reference, self.reference_methods, index)
        self.put("Q", self.player + 0x28, self.inventory)
        self.put("Q", self.inventory + 0x28, self.stack_item)
        self.put("Q", self.stack_item + 0x28, self.item)

        for index, (slot, action) in enumerate((
            (self.reference_methods + 0x20, self.reference),
            (self.methods + 0x50, self.read_key),
            (self.methods + 0x58, self.write_binding),
            (self.methods + 0x68, self.read_binding),
            (self.methods + 0xa0, self.read_last_attack),
            (self.methods + 0x110, self.read_sprinting),
            (self.methods + 0x120, self.sprint_action),
            (self.methods + 0x128, self.set_sprint),
            (self.methods + 0x198, self.read_age),
            (self.methods + 0x1a0, self.read_hurt),
            (self.methods + 0x1c8, self.read_id),
            (0x48d8a8, self.clock),
            (0x48d8b0, self.frequency),
            (0x48d9b8, self.key_state),
            (0x48d990, self.window_message),
            (0x48da18, self.map_key),
        )):
            address = self.exit + 0x100 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, action)
        self.stub(0xe8d90, self.select_target)
        self.cpu.hook_add(UC_HOOK_CODE, self.random_value, begin=0x49570, end=0x49570)
        self.cpu.hook_add(UC_HOOK_CODE, self.action_entry, begin=0xbf810, end=0xbf810)
        self.cpu.hook_add(UC_HOOK_CODE, self.sprint_handoff, begin=0xbfc0a, end=0xbfc0a)

    def args(self):
        return tuple(self.reg(register) for register in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))

    def return_int(self, value):
        self.set(UC_X86_REG_RAX, value & 0xffffffff)

    def reference(self, *_):
        self.return_int(self.get("Q", self.args()[0] + 8)[0])

    def read_key(self, *_):
        bridge, handle, slot, _ = self.args()
        assert (bridge, handle) == (self.bridge, 2)
        self.observations.append(("scan", slot))
        self.return_int(self.step.scan if slot == 2 else SCANS[slot])

    def write_binding(self, *_):
        bridge, handle, slot, down = self.args()
        assert (bridge, handle) == (self.bridge, 2) and slot in (7, 8)
        self.actions.append(("binding", slot, down & 0xff))

    def read_binding(self, *_):
        bridge, handle, slot, _ = self.args()
        assert (bridge, handle, slot) == (self.bridge, 2, 8)
        self.observations.append(("sprint-binding",))
        self.return_int(self.step.sprint_down)

    def read_last_attack(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.observations.append(("last-attack",))
        self.return_int(self.step.last_attack)

    def read_age(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.observations.append(("age",))
        self.return_int(self.step.age)

    def read_sprinting(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.observations.append(("sprinting",))
        self.return_int(self.step.sprinting)

    def sprint_action(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.actions.append(("sprint-action", self.args()[2] & 0xff))

    def set_sprint(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.actions.append(("set-sprint", self.args()[2] & 0xff))

    def read_id(self, *_):
        bridge, handle, *_ = self.args()
        assert bridge == self.bridge
        self.observations.append(("id", handle - 3))
        self.return_int(self.step.roster[handle - 3][0])

    def read_hurt(self, *_):
        bridge, handle, *_ = self.args()
        assert bridge == self.bridge
        self.observations.append(("hurt", handle - 3))
        self.return_int(self.step.roster[handle - 3][1])

    def random_value(self, *_):
        assert self.args()[0] == self.module + 0x98
        self.observations.append(("random",))

    def frequency(self, *_):
        self.put("Q", self.args()[0], 1_000_000)
        self.return_int(1)

    def clock(self, *_):
        offset = self.reg(UC_X86_REG_RSI) - self.module
        assert offset in (0xa80, 0xa98)
        self.observations.append(("clock", int(offset == 0xa98)))
        millis = self.step.time if offset == 0xa80 else self.step.second_time
        self.put("Q", self.args()[0], millis * 1000 + 500)
        self.return_int(1)

    def key_state(self, *_):
        key = self.args()[0]
        self.observations.append(("physical", key))
        self.return_int(self.step.physical)

    def map_key(self, *_):
        key, kind, *_ = self.args()
        if kind == 4:
            slot = next(slot for slot, vkey in KEYS.items() if key == vkey)
            self.return_int(EXTENDED[slot])
        else:
            assert kind == 3
            self.return_int(0)

    def window_message(self, *_):
        procedure, window, message, key = self.args()
        assert (procedure, window) == (0x2345, 0x1234) and message in (0x100, 0x101)
        payload, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        self.actions.append(("window", message, key, payload))
        self.return_int(0)

    def select_target(self, *_):
        out, frame, *_ = self.args()
        assert frame == self.context
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == 0x42340000
        assert self.reg(UC_X86_REG_XMM3) & 0xffffffff == 0x40e00000
        flags, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        assert self.get("i", flags) == (2,)
        self.observations.append(("select",))
        selected = self.step.selected
        candidate = self.candidates[selected] if 0 <= selected < len(self.step.roster) else 0
        self.put("2Q", out, candidate, 0)
        self.set(UC_X86_REG_RAX, out)

    def action_entry(self, *_):
        _, frame, slot, down = self.args()
        assert frame == self.context
        remaining, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        self.observations.append(("action", slot, down & 0xff, remaining))

    def sprint_handoff(self, *_):
        assert self.get("i", self.module35 + 0x94) == (1,)
        self.actions.append(("module35", 1))

    def execute(self, entry, instance=None, arg=0):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module if instance is None else instance)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, arg)
        self.cpu.emu_start(entry, self.exit, count=5000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, (self.step.name, hex(self.reg(UC_X86_REG_RIP)))

    def virtual_call(self, slot):
        self.execute(self.get("Q", 0x46d930 + slot)[0])

    def reset(self, seed):
        self.cpu.mem_write(self.module, bytes(0xaf8))
        self.put("Q", self.module, 0x46d930)
        self.put("I", self.module + 0xa8, seed)
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.set(UC_X86_REG_RSI, self.module)
        self.set(UC_X86_REG_RAX, seed)
        self.set(UC_X86_REG_RCX, 1)
        self.set(UC_X86_REG_RDX, 0x2c)
        self.cpu.emu_start(0x3e920, 0x3e9e7, count=10000)
        assert self.reg(UC_X86_REG_RIP) == 0x3e9e7
        assert self.get("Q", self.module + 0x98) == (self.random_table,)
        assert self.get("ddd", self.module + 0xa80) == (1_000_000.0, 0.0, 0.0)
        assert self.get("d2QI", self.module + 0xa98) == (1_000_000.0, 0, 0, 0)
        self.put("i", 0x49e218, -1)
        self.put("B", 0x4a4e48, 0)
        self.put("i", self.module35 + 0x94, 0)

    def run(self, step):
        self.step = step
        self.actions, self.observations = [], []
        if step.operation == "reset":
            self.reset(step.seed)
        self.put("3Q", self.holders, *(address if step.references & (1 << index) else 0
                                      for index, address in enumerate((self.player, self.objects, self.settings))))
        self.put("B", self.context + 0x64, step.interactive)
        self.put("Q", self.context + 0x50, step.time)
        self.put("i", self.config + 0x608, step.mode)
        self.put("B3x2i", self.config + 0x60c, step.weapon_only, step.first, step.second)
        self.put("B", self.player + 0x18a, step.sprinting if step.warm else 0xff)
        self.put("B", self.player + 0x18c, 0xff)
        self.put("i4xi", self.player + 0xc8, *(step.last_attack, step.age) if step.warm else (-1, -1))
        self.put("B", self.item + 0x4d, step.weapon)
        self.put("B", self.settings + 0x22c, step.sprint_down if step.warm else 0xff)
        self.put("B", self.settings + 0x22b, 0xff)
        for slot, scan in SCANS.items():
            self.put("i", self.settings + 0x24 + slot * 4, (step.scan if slot == 2 else scan) if step.warm else -1)
        for offset, identifier in zip(ID_OFFSETS, step.identifiers, strict=True):
            self.put("i", self.associated + offset, identifier)
        self.put("2Q", self.roster, self.roster_items, self.roster_items + 16 * len(step.roster))
        for index, (identifier, hurt) in enumerate(step.roster):
            candidate = self.candidates[index]
            self.put("2Q", self.roster_items + index * 16, candidate, 0)
            self.put("2i", candidate + 0xdc, *(hurt, identifier) if step.warm else (-1, -1))

        if step.operation == "tick":
            self.virtual_call(0x38)
        elif step.operation == "disable":
            self.put("B3xi", self.config + 0x600, 0, 0x12340000)
            self.virtual_call(0x20)
            assert self.get("iB", self.module + 0x80) == (0x12340000, 0)
            self.virtual_call(0x28)
        else:
            assert step.operation == "reset"

        if any(action[:2] == ("binding", 7) for action in self.actions):
            assert self.get("B", self.settings + 0x22b) == (self.actions[-1][2],)
        if ("sprint-action", 1) in self.actions:
            assert self.get("B", self.player + 0x18c) == (1,)

        module_actions, self.actions = tuple(self.actions), []
        module_observations, self.observations = tuple(self.observations), []
        blocked_before_consumer, = self.get("i", self.module35 + 0x94)
        if step.consumer:
            self.execute(0xbf090, instance=self.module35)
        return Result(
            self.get("i", self.module + 0xab0)[0],
            self.get("Q", self.module + 0xa90)[0], self.get("Q", self.module + 0xa88)[0],
            self.get("Q", self.module + 0xaa8)[0], self.get("Q", self.module + 0xaa0)[0],
            self.get("i", 0x49e218)[0], self.get("B", 0x4a4e48)[0],
            blocked_before_consumer, self.get("i", self.module35 + 0x94)[0],
            module_actions, module_observations, tuple(self.actions),
        )


def f32(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def target_index(step):
    identifier = next((identifier for identifier in step.identifiers if identifier != -1), None)
    if identifier is None:
        return step.selected if 0 <= step.selected < len(step.roster) else None
    return next((index for index, entry in enumerate(step.roster) if entry[0] == identifier), None)


class Reference:
    def __init__(self, modern):
        self.modern = modern

    def delay(self, configured, observations):
        first, second = (self.rng.getrandbits(32) for _ in range(2))
        unit = (second * 2**32 + first) * 2**-64
        observations.append(("random",))
        multiplier = min(max(f32(unit * 0.75 + 0.75), 0.75), 1.5)
        return int(f32(f32(configured) * multiplier)) & MASK64

    def reset(self, seed):
        words = [seed]
        for index in range(1, 624):
            previous = words[-1]
            words.append((1812433253 * (previous ^ (previous >> 30)) + index) & 0xffffffff)
        self.rng = random.Random()
        self.rng.setstate((3, (*words, 624), None))
        self.phase = self.start_clock = self.start_delay = self.end_clock = self.end_delay = 0
        self.latched = self.module35 = 0
        self.hurt = -1

    def run(self, step):
        observations, actions, consumer_actions = [], [], []
        scanned = set()

        def observe(name, *args):
            observations.append((name, *args))

        def scan(slot):
            if not step.warm and slot not in scanned:
                observe("scan", slot)
                scanned.add(slot)
            return step.scan if slot == 2 else SCANS[slot]

        def key_action(slot, down, remaining=0):
            observe("action", slot, down, remaining)
            if not self.modern and slot == 7:
                actions.append(("binding", slot, down))
            elif scan(slot) > 0:
                payload = ((EXTENDED[slot] << 16) | 1) if self.modern else 1
                if payload & (1 << 31):
                    payload |= 0xffffffff00000000
                payload |= 0 if down else 0xc0000000
                actions.append(("window", 0x100 if down else 0x101, 0 if self.modern else KEYS[slot], payload))

        def start_allowed():
            if not step.interactive or step.references != 7:
                return False
            if not step.warm:
                observe("sprinting")
            if not step.sprinting or scan(2) <= 0:
                return False
            observe("physical", KEYS[2])
            if not step.physical or (step.weapon_only and not step.weapon):
                return False
            index = target_index(step)
            if all(identifier == -1 for identifier in step.identifiers):
                observe("select")
            elif not step.warm:
                count = len(step.roster) if index is None else index + 1
                for candidate in range(count):
                    observe("id", candidate)
            if index is None:
                return False
            if not step.warm:
                observe("last-attack")
                observe("age")
                observe("hurt", index)
            hurt = step.roster[index][1]
            if hurt > self.hurt:
                self.latched = 0
            self.hurt = hurt
            since = ((step.age - step.last_attack + 0x80000000) & 0xffffffff) - 0x80000000
            if since < 3 and not self.latched:
                self.latched = 1
                return True
            if since >= 16:
                self.latched = 0
            return False

        if step.operation == "reset":
            self.reset(step.seed)
        elif step.operation == "tick" and 0 <= step.mode <= 3:
            if self.phase == 0 and start_allowed():
                self.start_delay = self.delay(step.first, observations)
                if step.mode != 3:
                    self.end_delay = (self.start_delay + self.delay(step.second, observations)) & MASK64
                observe("clock", 0)
                self.start_clock = step.time
                if step.mode != 3:
                    observe("clock", 1)
                    self.end_clock = step.second_time
                self.phase = 1
            elif self.phase == 1:
                observe("clock", 0)
                if step.time >= ((self.start_clock + self.start_delay) & MASK64):
                    if step.mode == 3:
                        self.module35 = 1
                        actions.append(("module35", 1))
                        if not step.warm:
                            observe("sprint-binding")
                        if step.sprint_down:
                            actions.append(("binding", 8, 0))
                        if not step.warm:
                            observe("sprinting")
                        if step.sprinting:
                            actions.append(("sprint-action", 1))
                        self.phase = 0
                    else:
                        observe("clock", 1)
                        elapsed = (step.second_time - self.end_clock - self.end_delay) & MASK64
                        key_action(MODE_SLOTS[step.mode], int(step.mode != 0), elapsed)
                        self.phase = 2
            elif self.phase == 2 and step.mode != 3:
                observe("clock", 1)
                if step.second_time >= ((self.end_clock + self.end_delay) & MASK64):
                    if step.mode != 0:
                        key_action(MODE_SLOTS[step.mode], 0)
                    elif scan(2) <= 0:
                        key_action(2, 1)
                    else:
                        observe("physical", KEYS[2])
                        if step.physical & 0x8000:
                            key_action(2, 1)
                    self.phase = 0

        blocked_before_consumer = self.module35
        if step.consumer and step.interactive:
            if self.module35 > 0:
                self.module35 -= 1
            else:
                consumer_actions.append(("binding", 8, 1))
                if step.sprinting:
                    consumer_actions.append(("set-sprint", 1))
        return Result(self.phase, self.start_clock, self.start_delay, self.end_clock, self.end_delay,
                      self.hurt, self.latched, blocked_before_consumer, self.module35,
                      tuple(actions), tuple(observations), tuple(consumer_actions))


def cases(seed):
    def reset(name):
        return Step(name, seed=seed, operation="reset")

    yield reset("initialize and exercise the idle gates")
    yield Step("closed interaction", interactive=False)
    for bit in range(3):
        yield Step(f"missing reference {bit}", references=7 ^ (1 << bit))
    yield Step("not sprinting", sprinting=False)
    yield Step("forward binding unassigned", scan=0)
    yield Step("forward has no physical virtual key", scan=-2)
    yield Step("forward physical state clear", physical=0)
    yield Step("weapon required and unavailable", weapon_only=True, weapon=False)
    yield Step("no geometric target", selected=-1)
    yield Step("first associated ID absent without fallback", identifiers=(30, 10, -1, -1, -1, -1))
    yield Step("first matching ID wins and not yet at attack age", identifiers=(20, 10, -1, -1, -1, -1),
               roster=((10, 3), (20, 7), (20, 9)), last_attack=97)
    yield Step("low physical state bit starts the sequence", physical=1, weapon_only=True, time=1020, end_time=1027,
               identifiers=(-1, 10, 20, -1, -1, -1), first=0, second=0)
    yield Step("before first deadline disallows action", time=1019, end_time=1032)
    yield Step("disable callback leaves deadlines and state intact", operation="disable", time=1020)
    yield Step("first deadline is inclusive, even with closed interaction", time=1020, end_time=1026, interactive=False)
    yield Step("second deadline uses its independent clock", time=5000, end_time=1026)
    yield Step("end time equality reasserts forward on the physical high bit", time=1027)
    yield Step("the same hurt timer and recent attack remain latched")
    yield Step("fifteen ticks preserves the latch", last_attack=85)
    yield Step("exactly sixteen ticks clears the latch without action", last_attack=84, warm=True)
    yield Step("negative signed age difference is recent", age=-0x80000000, last_attack=-0x7fffffff,
               first=0, second=0, time=1030)
    yield Step("reach state 2 with no configured delay", time=1030)
    yield Step("low bit only at restore does not reassert", time=1030, physical=1)

    for mode in (0, 1, 2):
        yield reset(f"start mode {mode}")
        yield Step(f"arm mode {mode} using both random draws", mode=mode, time=1100, end_time=1105)
        yield Step(f"mode {mode} first deadline already overdue", mode=mode, time=1200, end_time=1205, warm=True)
        yield Step(f"mode {mode} second deadline", mode=mode, time=1210, scan=0 if mode == 0 else 17)

    yield reset("switch modes at every state")
    yield Step("out-of-range mode", mode=-1)
    yield Step("arm in forward", first=0, second=0)
    yield Step("leave armed when a new mode is out of range", mode=4)
    yield Step("use the current mode, sneak, at the first deadline", mode=2)
    yield Step("mode 3 leaves state 2 unchanged", mode=3, time=1100)
    yield Step("new back mode sends release at the second deadline", mode=1, time=1100)
    yield Step("a larger target hurt value resets the shared latch", mode=3, first=0, time=1100, roster=((10, 6),))
    yield Step("mode 3 hands off to module 35 before sprint actions", mode=3, time=1100, consumer=True)
    yield Step("module 35 resumes on next eligible step", mode=4, time=1150, consumer=True)

    yield reset("mode 3 with sprint state changes while armed")
    yield Step("arm mode 3 and draw once", mode=3, time=1100)
    yield Step("mode 3 has a pending deadline", mode=3, time=1100)
    yield Step("closed interaction preserves skip marker after cold state queries", mode=3, time=1200,
               interactive=False, sprinting=False, sprint_down=False, consumer=True)
    yield Step("first valid consumer phase consumes marker", mode=4, time=1220, consumer=True)
    yield Step("next consumer phase writes sprint binding", mode=4, time=1240, consumer=True)
    yield Step("new target injury allows another trigger", mode=3, first=0, time=1250, roster=((20, 8),))
    yield Step("cached false sprint and true binding", mode=3, time=1250, sprinting=False, warm=True)

    yield reset("change to a key mode after mode 3 arms")
    yield Step("mode 3 only seeds first clock", mode=3, first=0)
    yield Step("back mode reads unchanged second deadline", mode=1)
    yield Step("back restores one tick after press", mode=1)

    yield reset("negative settings keep the unsigned storage and comparison")
    yield Step("negative start delay wraps", mode=2, first=-2, second=-2, time=100, end_time=105)
    yield Step("wrapped first deadline is already due", mode=2, time=100, end_time=105)
    yield Step("wrapped second deadline is already due", mode=2, time=100, end_time=105)


def native_input(step, phase):
    if step.operation == "reset":
        return f"reset {step.seed}"
    if step.operation == "disable":
        return "deactivate"
    target = target_index(step)
    physical = step.physical if step.physical < 0x8000 else step.physical - 0x10000
    clock = step.second_time if phase == 2 else step.time
    return "step " + " ".join(map(str, (
        step.mode, step.first, step.second, int(step.weapon_only), int(step.interactive and step.references == 7),
        int(step.sprinting), physical if step.scan > 0 else 0, int(step.weapon), int(target is not None),
        step.age, step.last_attack, step.roster[target][1] if target is not None else 0, clock, step.second_time,
        int(step.scan <= 0 or bool(step.physical & 0x8000)), int(step.sprint_down),
    )))


def native_result(result):
    actions = [f"{item[1]}={item[2]}" for item in result.observations if item[0] == "action"]
    actions.extend("8=0" for action in result.actions if action == ("binding", 8, 0))
    actions.extend("collision=1" for action in result.actions if action == ("sprint-action", 1))
    return f"{result.blocked_before_consumer} {','.join(actions) or '-'}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    steps = tuple(step for seed in (5489, 42) for step in cases(seed))
    native_steps = tuple(replace(step, consumer=False) for step in steps)
    trace = None
    if args.native:
        # The native trace runs module 1 in isolation and leaves the module 35 marker pending.
        reference = Reference(False)
        phase, commands = 0, []
        for step in native_steps:
            commands.append(native_input(step, phase))
            phase = reference.run(step).phase
        completed = subprocess.run([str(args.native.resolve())], check=True, capture_output=True, text=True,
                                   input="\n".join(commands) + "\n")
        trace = completed.stdout.splitlines()

    for path in args.images:
        raw = path.read_bytes()
        for indirect in (False, True):
            source = Module1Sample(raw, indirect)
            reference = Reference(source.modern)
            for step in steps:
                result, expected = source.run(step), reference.run(step)
                assert result == expected, (path, indirect, step.name, result, expected)
            if trace is not None:
                original = [(step.name, source.run(step)) for step in native_steps]
                transitions = (entry for entry, step in zip(original, native_steps, strict=True)
                               if step.operation != "reset")
                for (name, result), actual in zip(transitions, trace, strict=True):
                    wanted = native_result(result)
                    assert actual == wanted, (path, indirect, name, actual, wanted)
        print(f"{path}: {2 * len(steps)} original key mode and handoff checkpoints")
    if trace is not None:
        print(f"{args.native}: {len(trace)} module 1 transitions matched each capture and reference form")


if __name__ == "__main__":
    main()
