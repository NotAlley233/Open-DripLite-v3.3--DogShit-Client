"""Replay module #36 stage 1, configuration and deactivation in both captures."""

import argparse
import sys
from dataclasses import dataclass, replace
from itertools import product
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_MXCSR, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
    UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


TICK, CONFIG, TOGGLE, DISABLE = "p", "c", "t", "d"
FREQUENCY = 1_000_000
MASK64 = (1 << 64) - 1
SCANS = {2: 17, 4: 31}
VKEYS = {2: 0x57, 4: 0x53}
ELIGIBILITY_KEY = 0x7e


def float_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def float32(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


@dataclass(frozen=True)
class Step:
    name: str
    operation: str = TICK
    reset: bool = False
    references: int = 7
    interactive: bool = True
    distance: float = 3.0
    period: int = 0
    now: int = 1000
    end: int | None = None
    eligible: bool = True
    mask: int = 0x14
    configured_enabled: int = 0
    configured_key: int = 0
    enable_transition: bool = False
    frame_time: int = 1000
    selected: bool = True
    final_reference: bool = False
    cold: bool = True
    scans: tuple[int, int] = (17, 31)
    physical: tuple[int, int] = (1, 0x8000)
    bindings: tuple[int, int] = (0, 1)
    hit: bool = False
    local_hurt: int = 8
    age: int = 110
    last_attack: int = 100
    target_id: int = 37
    target_hurt: int = 0

    @property
    def second_time(self):
        return self.now if self.end is None else self.end

    def native_line(self):
        interactive = int(self.interactive and bool(self.references & 4))
        if self.operation == TICK:
            live_frame = int(self.references & 3 == 3)
            command = "step_hit" if self.hit else "step"
            fields = (command, interactive, live_frame, self.distance, self.period, self.now & MASK64,
                      self.second_time & MASK64, int(self.eligible), self.mask)
            if self.hit:
                fields += (self.local_hurt, self.age, self.last_attack, int(self.selected),
                           self.target_id, self.target_hurt)
            return " ".join(map(str, fields))
        if self.operation == DISABLE or (self.operation == TOGGLE and not self.enable_transition):
            return f"deactivate {interactive}"
        return None


class Module36Sample(Sample):
    module = Sample.heap
    settings = module + 0xc00
    target = module + 0x1000
    target_control = module + 0x1200
    player = module + 0x1400
    scheduler = module + 0x1600
    key_entries = module + 0x1700
    mode_entries = module + 0x1800
    holders = Sample.context + 0x200
    methods = Sample.vtable + 0x400
    reference_slots = Sample.vtable + 0x600
    control_slots = Sample.vtable + 0x800
    bridge = Sample.vtable + 0xa00
    reference = settings + 0x300
    rng_table = 0x467628

    def __init__(self, image, seed, indirect):
        super().__init__(image)
        self.seed = seed
        self.indirect = indirect
        self.set(UC_X86_REG_MXCSR, 0x1f80)
        capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        assert self.get("i", 0x49e208)[0] in (15, 54)
        self.module_table = self.get("Q", 0x467970)[0] - capture_base + 0x10
        for table, entries in (
            (self.module_table, {0x20: 0xc1650, 0x28: 0x3e380, 0x30: 0xc1680, 0x38: 0xc0de0}),
            (self.rng_table, {0: 0x493c0, 0x10: 0x49570}),
        ):
            for slot, entry in entries.items():
                assert self.get("Q", table + slot)[0] - capture_base == entry
                self.put("Q", table + slot, entry)

        for index, offset in enumerate((0x18, 0x10, 0x28)):
            self.put("Q", self.context + offset, self.holders + index * 8)
        self.put("Q", self.bridge, self.methods)
        self.put("3Q8xB", self.settings, self.bridge, 0x101, self.reference, indirect)
        self.put("Q", self.reference, self.reference_slots)
        for wrapper, identity in ((self.player, 2), (self.target, 3)):
            reference = wrapper + 0x100
            self.put("3Q8xB", wrapper, self.bridge, 0x100 + identity, reference, indirect)
            self.put("2Q", reference, self.reference_slots, 0x200 + identity)
        self.put("Q", self.reference + 8, 0x201)
        self.put("Q", self.target_control, self.control_slots)
        self.put("Q", 0x4a4ea0, self.scheduler)

        for index, (slot, callback) in enumerate((
            (0x48d8a8, self.clock), (0x48d8b0, self.frequency), (0x48d9b8, self.key_state),
            (self.methods + 0x50, self.read_scan), (self.methods + 0x68, self.read_binding),
            (self.methods + 0xa0, self.read_last_attack), (self.methods + 0x198, self.read_age),
            (self.methods + 0x1a0, self.read_hurt), (self.methods + 0x1c8, self.read_target_id),
            (self.reference_slots + 0x20, self.resolve_reference),
            (self.control_slots + 0x10, self.destroy_target),
        )):
            address = self.exit + 0x100 + index * 0x10
            self.put("Q", slot, address)
            self.stub(address, callback)
        self.stub(0xe8d90, self.select_target)
        self.stub(0xc02c0, self.geometry)
        self.stub(0x4238d0, self.free_target)
        for address, callback in (
            (0x49570, self.random_entry), (0xc11b0, self.set_entry), (0xc1350, self.restore_entry),
            (0xc0a90, self.check_eligible), (0xc0bd0, self.check_recent_hit),
            (0xe68e0, self.request_binding), (0xe6510, self.request_mode),
        ):
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def args(self):
        return tuple(self.reg(register) for register in
                     (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))

    def return_int(self, value):
        self.set(UC_X86_REG_RAX, value & MASK64)

    def frequency(self, *_):
        assert self.reg(UC_X86_REG_RSI) == self.module + 0xa80
        self.put("q", self.args()[0], FREQUENCY)
        self.return_int(1)

    def clock(self, *_):
        assert self.reg(UC_X86_REG_RSI) == self.module + 0xa80
        assert self.reads < 2
        now = (self.step.now, self.step.second_time)[self.reads]
        self.events.append(("clock", self.reads))
        self.reads += 1
        # Keep the supplied timestamp within its millisecond across the floating divide.
        self.put("q", self.args()[0], now * (FREQUENCY // 1000) + (-500 if now < 0 else 500))
        self.return_int(1)

    def random_entry(self, *_):
        assert self.args()[0] == self.module + 0x98
        self.events.append(("random",))

    def select_target(self, *_):
        output, frame, *_ = self.args()
        assert frame == self.context
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == float_bits(45.0)
        distance = self.reg(UC_X86_REG_XMM3) & 0xffffffff
        assert distance == float_bits(float32(self.step.distance) + 2.5)
        flags, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        assert self.get("i", flags) == (6,)
        self.events.append(("select", distance))
        self.selection = output
        target = (self.target, self.target_control) if self.step.selected else (0, 0)
        self.put("2Q", output, *target)
        self.return_int(output)

    def assert_selected(self):
        assert self.selection is not None
        expected = (self.target, self.target_control) if self.step.selected else (0, 0)
        assert self.get("2Q", self.selection) == expected

    def check_eligible(self, *_):
        assert self.args()[:3] == (self.module, self.context, self.selection)
        self.assert_selected()
        self.events.append(("eligible",))
        if not self.step.hit:
            self.return_int(self.step.eligible)
            stack = self.reg(UC_X86_REG_RSP)
            self.set(UC_X86_REG_RSP, stack + 8)
            self.set(UC_X86_REG_RIP, self.get("Q", stack)[0])

    def check_recent_hit(self, *_):
        assert self.step.hit and self.step.eligible
        assert self.args()[0:2] == (self.module, self.context)
        assert self.args()[3] == self.selection
        self.events.append(("hit",))

    def geometry(self, *_):
        assert self.args()[1:3] == (self.context, self.selection)
        self.assert_selected()
        self.events.append(("geometry",))
        self.return_int(self.step.mask)

    def resolve_reference(self, *_):
        address = self.args()[0]
        assert self.indirect and address in (self.reference, self.player + 0x100, self.target + 0x100)
        self.return_int(self.get("Q", address + 8)[0])

    def assert_entity(self, identity):
        assert self.args()[:2] == (self.bridge, (0x200 if self.indirect else 0x100) + identity)

    def read_last_attack(self, *_):
        self.assert_entity(2)
        self.return_int(self.step.last_attack)

    def read_age(self, *_):
        self.assert_entity(2)
        self.return_int(self.step.age)

    def read_target_id(self, *_):
        self.assert_entity(3)
        self.return_int(self.step.target_id)

    def read_hurt(self, *_):
        identity = self.args()[1] & 0xff
        assert identity in (2, 3)
        self.assert_entity(identity)
        self.return_int(self.step.local_hurt if identity == 2 else self.step.target_hurt)

    def read_scan(self, *_):
        bridge, handle, slot, _ = self.args()
        assert (bridge, handle) == (self.bridge, 0x201 if self.indirect else 0x101)
        self.return_int(self.step.scans[tuple(SCANS).index(slot)])

    def read_binding(self, *_):
        bridge, handle, slot, _ = self.args()
        assert (bridge, handle) == (self.bridge, 0x201 if self.indirect else 0x101)
        self.return_int(self.step.bindings[tuple(SCANS).index(slot)])

    def key_state(self, *_):
        key = self.args()[0]
        if key == ELIGIBILITY_KEY:
            assert self.step.hit and not self.step.eligible
            self.return_int(1)
        else:
            self.return_int(self.step.physical[tuple(VKEYS.values()).index(key)])

    def destroy_target(self, *_):
        assert self.args()[0] == self.target_control
        self.cleanup.append("destroy")

    def free_target(self, *_):
        assert self.args()[0] == self.target_control
        self.cleanup.append("free")

    def set_entry(self, *_):
        _, frame, slot, down = self.args()
        return_address, = self.get("Q", self.reg(UC_X86_REG_RSP))
        transient, = self.get("B", self.reg(UC_X86_REG_RSP) + 0x28)
        down &= 0xff
        assert frame == self.context and slot in SCANS and down in (0, 1) and transient in (0, 1)
        self.pending_key = (slot, down, transient)
        if return_address != 0xc14c0:
            self.events.append(("set", *self.pending_key))
        else:
            assert transient == 0

    def restore_entry(self, *_):
        _, frame, slot, _ = self.args()
        assert frame == self.context and slot in SCANS
        self.events.append(("restore", slot))

    def request_binding(self, *_):
        key, down, delay, _ = self.args()
        slot, expected, _ = self.pending_key
        assert (key, down & 0xff, delay) == (VKEYS[slot], expected, 0), (self.step.name, key, down, delay)
        assert self.pending_request is None
        self.pending_request = (slot, down & 0xff)

    def request_mode(self, *_):
        key, mode, delay, _ = self.args()
        slot, down, transient = self.pending_key
        assert (key, mode, delay) == (VKEYS[slot], 2 if transient else 0xffffffff, 0)
        assert self.pending_request == (slot, down)
        self.pending_request = None
        self.requests.append((slot, down, transient))

    def execute(self, entry, state):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.context)
        self.set(UC_X86_REG_R8, state)
        self.cpu.emu_start(entry, self.exit, count=10000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, (self.step.name, hex(self.reg(UC_X86_REG_RIP)))

    def reset(self):
        self.cpu.mem_write(self.module, bytes(0xaa4))
        self.put("Q", self.module, self.module_table)
        self.put("I", self.module + 0xa8, self.seed)
        for register, value in ((UC_X86_REG_RSP, self.stack - 8), (UC_X86_REG_RSI, self.module),
                                (UC_X86_REG_RAX, self.seed), (UC_X86_REG_RCX, 1),
                                (UC_X86_REG_RDX, 0x2c)):
            self.set(register, value)
        # Replay the numeric initialization with the entropy result supplied by the fixture.
        self.cpu.emu_start(0x475a0, 0x47654, count=10000)
        assert self.reg(UC_X86_REG_RIP) == 0x47654
        assert self.get("Q", self.module + 0x98) == (self.rng_table,)
        assert self.get("d3Qi", self.module + 0xa80) == (float(FREQUENCY), 0, 0, 0, -1)

    def run(self, step):
        self.step = step
        self.now = step.frame_time
        self.events, self.cleanup, self.requests = [], [], []
        self.selection = None
        self.pending_key = None
        self.pending_request = None
        self.reads = 0
        if step.reset:
            self.reset()
        self.put("6Q", self.scheduler + 0x18, self.key_entries, self.key_entries, self.key_entries + 0x100,
                 self.mode_entries, self.mode_entries, self.mode_entries + 0x100)
        self.put("3Q", self.holders, *(value if step.references & (1 << index) else 0
                                      for index, value in enumerate((self.player, self.list, self.settings))))
        self.put("Q", self.context + 0x50, step.frame_time)
        self.put("B", self.context + 0x64, step.interactive)
        self.put("B3xi", self.config + 0x31c, step.configured_enabled, step.configured_key)
        self.put("3B", self.config + 0x324, 0, 0, step.hit)
        self.put("fi", self.config + 0x328, step.distance, step.period)
        self.put("i", self.config + 0x330, ELIGIBILITY_KEY if step.hit and not step.eligible else 0)
        self.put("I", self.target_control + 8, int(not step.final_reference))
        for offset, value in ((0xc8, step.last_attack), (0xd0, step.age), (0xdc, step.local_hurt)):
            self.put("i", self.player + offset, -1 if step.cold else value)
        self.put("2i", self.target + 0xdc, *([-1, -1] if step.cold else (step.target_hurt, step.target_id)))
        for index, slot in enumerate(SCANS):
            self.put("i", self.settings + 0x24 + 4 * slot, -1 if step.cold else step.scans[index])
            self.put("B", self.settings + 0x224 + slot, 0xff if step.cold else step.bindings[index])

        slot = {TICK: 0x38, CONFIG: 0x20, TOGGLE: 0x28, DISABLE: 0x30}[step.operation]
        entry, = self.get("Q", self.module_table + slot)
        previous = self.get("QiB", self.module + 0x78)
        previous_delay, previous_start = self.get("2Q", self.module + 0xa88)
        previous_hit = self.get("3i", self.module + 0xa98)
        self.execute(entry, state=step.enable_transition)
        delay, start = self.get("2Q", self.module + 0xa88)
        released = self.selection is not None and step.selected
        expect_count = ((int(not step.final_reference) - released) & 0xffffffff,)
        assert self.get("I", self.target_control + 8) == expect_count
        assert self.cleanup == (["destroy", "free"] if released and step.final_reference else [])
        self.check_lifecycle(previous)
        self.check_timing(previous_delay, previous_start, delay, start)
        self.check_hit_state(previous_hit)
        self.check_requests()
        rendered = []
        for label, *args in self.events:
            if label == "select":
                rendered.append(f"s={float_bits(45.0)}/{args[0]}")
            elif label == "eligible":
                rendered.append("e")
            elif label == "hit":
                rendered.append("h")
            elif label == "geometry":
                rendered.append(f"m={float_bits(step.distance)}")
            elif label == "set":
                rendered.append("k=" + "/".join(map(str, args)))
            elif label == "restore":
                rendered.append(f"r={args[0]}")
        return f"{delay} {start} {','.join(rendered) or '-'}"

    def check_lifecycle(self, previous):
        step = self.step
        transition, key, enabled = previous
        if step.operation == CONFIG:
            key, enabled = step.configured_key, step.configured_enabled
        if step.operation == TOGGLE:
            elapsed = (step.frame_time - transition) & MASK64
            transition = (step.frame_time - max(250 - elapsed, 0)) & MASK64
        assert self.get("QiB", self.module + 0x78) == (transition, key, enabled)

    def check_timing(self, old_delay, old_start, delay, start):
        step = self.step
        active = step.operation == TICK and step.interactive and step.references == 7
        clock_needed = active and step.period > 0
        due = clock_needed and ((old_delay + old_start) & MASK64) <= (step.now & MASK64)
        expected_reads = int(clock_needed) + int(due)
        assert self.reads == expected_reads
        assert self.events.count(("random",)) == int(due)
        if clock_needed:
            assert self.events[0] == ("clock", 0)
        if due:
            assert self.events[-2:] == [("random",), ("clock", 1)]
            assert start == step.second_time & MASK64
        else:
            assert (delay, start) == (old_delay, old_start)

    def check_requests(self):
        step = self.step
        expected = []
        for label, *args in self.events:
            if label == "set":
                slot, pressed, transient = args
            elif label == "restore":
                slot, = args
                index = tuple(SCANS).index(slot)
                pressed, transient = int(bool(step.physical[index] & 0x8000)), 0
            else:
                continue
            index = tuple(SCANS).index(slot)
            if step.scans[index] and bool(step.bindings[index]) != pressed:
                expected.append((slot, pressed, transient))
        assert self.pending_request is None and self.requests == expected, (step.name, self.requests, expected)
        key_end, = self.get("Q", self.scheduler + 0x20)
        mode_end, = self.get("Q", self.scheduler + 0x38)
        keys = [self.get("QiBB2xi", addr) for addr in range(self.key_entries, key_end, 24)]
        modes = [self.get("Qii", addr) for addr in range(self.mode_entries, mode_end, 16)]
        assert keys == [(self.now, VKEYS[slot], pressed, 0, 1) for slot, pressed, _ in expected], step.name
        assert modes == [(self.now, VKEYS[slot], 2 if transient else -1)
                         for slot, _, transient in expected], step.name

    def check_hit_state(self, previous):
        step = self.step
        increases, hurt, identity = previous
        if ("hit",) in self.events:
            age_difference = step.age - step.last_attack
            age_difference = ((age_difference + 2**31) % 2**32) - 2**31
            if step.local_hurt >= 9:
                increases = 0
            elif not step.selected:
                increases, hurt, identity = 0, 0, -1
            elif identity == -1 or step.target_id != identity:
                increases, identity = 0, step.target_id
            elif age_difference >= 16:
                increases = 0
            else:
                increases += int(step.target_hurt > hurt)
                hurt = step.target_hurt
        assert self.get("3i", self.module + 0xa98) == (increases, hurt, identity), step.name


def cases():
    yield Step("initialize and copy the raw enable byte and key", CONFIG, reset=True,
               configured_enabled=0xa5, configured_key=-17)
    yield Step("enable transition skips the stop slot", TOGGLE, enable_transition=True, frame_time=40)
    yield Step("disable transition restores the two keys", TOGGLE, frame_time=150)
    yield Step("missing settings skips the stop slot", TOGGLE, references=3, frame_time=200)
    yield Step("configure disabled without invoking the stop slot", CONFIG, configured_key=0x12345670)
    for interactive, references in product((False, True), range(8)):
        yield Step(f"phase gate {interactive} {references}", interactive=interactive, references=references, period=2)
        yield Step(f"stop gate {interactive} {references}", DISABLE, interactive=interactive, references=references)

    for mask in (*range(32), 0x21, -1):
        yield Step(f"dispatch mask {mask:#x}", mask=mask, final_reference=mask % 2 == 0)
    yield Step("empty selection still checks eligibility and geometry", selected=False, mask=1)
    yield Step("ineligible frame restores and skips geometry", eligible=False, final_reference=True)
    yield Step("range float rounding at a large magnitude", distance=33554432.0)
    yield Step("a negative range passes to both helpers", distance=-4.5)
    yield Step("negative zero is presented unchanged to geometry", distance=-0.0)

    yield Step("period initializes when timestamp is zero", reset=True, now=0, period=1)
    for now in range(35, 66):
        yield Step(f"positive interval deadline at timestamp {now}", now=now, end=now + 7, period=1)
    yield Step("ineligible frame restores before a nonelapsed deadline", now=66, period=1, eligible=False)
    yield Step("zero interval ignores a previous deadline", now=67, period=0)
    yield Step("negative interval holds an existing override while eligible", now=68, period=-1)
    yield Step("negative interval still restores while ineligible", now=69, period=-1, eligible=False)
    yield Step("due ineligible frame samples with a second timestamp", now=2000, end=2041, period=5, eligible=False)
    yield Step("standalone stop preserves the existing deadline", DISABLE, frame_time=2000)
    yield Step("positive interval keeps the old deadline after configuration changes", now=2050, period=1)
    yield Step("due missing target still samples", now=3000, end=3001, period=1, selected=False, mask=1)
    yield Step("largest period uses single precision before truncating", now=5000, end=5001, period=0x7fffffff)
    yield Step("future deadline with new interval", now=5100, period=1)
    yield Step("signed counter converted through the unsigned branch", reset=True, now=-2, end=-3, period=1)
    yield Step("stored deadline wraps through zero", now=100, end=120, period=1)

    hit = Step("initial recent-hit target", hit=True, physical=(0x8000, 0x8000), target_hurt=3)
    yield replace(hit, reset=True)
    yield replace(hit, name="base eligibility skips recent-hit even if target hurt rises", eligible=False)
    yield replace(hit, name="existing recent-hit target crosses the hurt threshold")
    yield replace(hit, name="same hurt count preserves the rise count")
    yield replace(hit, name="falling target hurt preserves the rise count", target_hurt=1)
    yield replace(hit, name="local hurt nine resets recent-hit rise count", local_hurt=9)
    yield replace(hit, name="falling hurt without recorded rise", target_hurt=0)
    yield replace(hit, name="zero interval resumes sampling after a rising hit", target_hurt=1)
    yield replace(hit, name="age difference fifteen stays within recent-hit window", age=115, target_hurt=2)
    yield replace(hit, name="age difference sixteen clears the rise count", age=116, target_hurt=4)
    yield replace(hit, name="rising hit checks run before the positive deadline", now=10, period=1, target_hurt=3)
    yield replace(hit, name="recent-hit state changes before a nonelapsed deadline", now=11, period=1, target_hurt=4)
    yield replace(hit, name="a new target clears the rise counter", target_id=38, target_hurt=5)
    yield replace(hit, name="the new target is compared with the last cached hurt", target_id=38, target_hurt=4)
    yield replace(hit, name="a missing target clears the entire hit state", selected=False)
    yield replace(hit, name="reacquiring a target always clears the rise count", target_hurt=1)
    yield replace(hit, name="signed age difference wraps", age=-2147483648, last_attack=2147483647,
                  target_hurt=2)
    yield replace(hit, name="target ID sentinel is treated as untracked", target_id=-1, target_hurt=5)
    yield replace(hit, name="repeat ID sentinel remains untracked", target_id=-1, target_hurt=6)

    for scan, physical, binding in product((0, 17), (1, 0x8000, 0x8001), (0, 1, 2)):
        inputs = dict(scans=(scan, 31), physical=(physical, 1), bindings=(binding, 1))
        yield Step(f"physical restore {scan} {physical} {binding}", mask=1, **inputs)
        yield Step(f"scheduled suppression {scan} {physical} {binding}", mask=0, **inputs)

    for index in range(320):
        yield Step(f"repeated RNG draws across the state boundary {index}", reset=index == 0,
                   mask=(1, 0xc, 0x12, 0x14)[index % 4], period=index % 19 + 1,
                   now=index * 1400, end=index * 1400 + 1, eligible=index % 3 != 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", type=Path)
    args = parser.parse_args()
    steps = tuple(cases())
    for path in args.images:
        image = path.read_bytes()
        for seed in (0, 0xdeadbeef):
            commands = []
            for step in steps:
                if step.reset:
                    commands.append(f"reset {seed}")
                if (command := step.native_line()) is not None:
                    commands.append(command)
            if args.native is not None:
                native = subprocess.run([str(args.native.resolve())], check=True, text=True, capture_output=True,
                                        input="\n".join(commands) + "\n")
                results = native.stdout.splitlines()
            for indirect in (False, True):
                sample = Module36Sample(image, seed, indirect)
                actual = []
                for index, step in enumerate(steps):
                    result = sample.run(replace(step, cold=(index % 2 == 0) != indirect))
                    if step.native_line() is not None:
                        actual.append((step.name, result))
                if args.native is not None:
                    for (name, original), implementation in zip(actual, results, strict=True):
                        assert implementation == original, (path, seed, indirect, name, implementation, original)
        print(f"{path}: {len(steps)} transitions across two seeds and both reference paths")


if __name__ == "__main__":
    main()
