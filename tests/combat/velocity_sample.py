"""Replay module #38 stage 1 against both memory captures."""

import argparse
import sys
from dataclasses import dataclass, replace
import math
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_MXCSR, UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
    UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


def bits(value, fmt="f"):
    return int.from_bytes(struct.pack("<" + fmt, value), "little")


def number(value, fmt):
    width = struct.calcsize(fmt)
    return struct.unpack("<" + fmt, (value & ((1 << (8 * width)) - 1)).to_bytes(width, "little"))[0]


@dataclass(frozen=True)
class Candidate:
    x: float
    y: float
    z: float
    excluded: bool = False
    id: int = -1
    hurt: int = 0
    health: float = 20.0
    dead: bool = False

    def position(self):
        return (self.x, self.y, self.z)

    def native_fields(self):
        return (*self.position(), int(self.excluded), self.id, self.hurt, self.health, int(self.dead))


@dataclass(frozen=True)
class Step:
    name: str
    reset: bool = False
    now: int = 1000
    associated_at: int = 0
    references: int = 7
    interactive: bool = True
    left_down: bool = True
    association_enabled: bool = False
    mode: int = 0
    direction_check: bool = False
    require_attack: bool = False
    require_sprinting: bool = False
    target_check: bool = False
    chance: float = 100.0
    lower: float = 35.0
    upper: float = 90.0
    fallback_lower: float = 100.0
    fallback_upper: float = 100.0
    tick_option: int = 2
    hurt: int = 8
    sprinting: bool = True
    on_ground: bool = True
    age: int = 110
    last_hurt: int = 100
    target_id: int = -1
    target_hurt: int = 0
    yaw: float = 0.0
    velocity_x: float = 0.3123456789
    velocity_y: float = 0.25
    velocity_z: float = -0.6172345678
    jump_key: int = 57
    cold: bool = True
    candidates: tuple[Candidate, ...] = ()
    expected_calls: tuple[str, ...] | None = None

    def roster(self):
        if self.target_id == -1:
            return self.candidates
        return (*self.candidates, Candidate(0, 0, 2, id=self.target_id, hurt=self.target_hurt))

    def native_line(self):
        fields = [
            int(self.reset), self.now, self.associated_at, self.references, int(self.interactive),
            int(self.left_down), int(self.association_enabled), self.mode, int(self.direction_check),
            int(self.require_attack), int(self.require_sprinting), int(self.target_check),
            self.chance, self.lower, self.upper, self.fallback_lower, self.fallback_upper, self.tick_option,
            self.hurt, int(self.sprinting), int(self.on_ground), self.age, self.last_hurt, self.yaw,
            self.velocity_x, self.velocity_y, self.velocity_z, self.jump_key, len(self.roster()),
        ]
        for candidate in self.roster():
            fields.extend(candidate.native_fields())
        return " ".join(map(str, fields))


class Module38Sample(Sample):
    module = Sample.heap
    secondary = module + 0x2000
    references = Sample.context + 0x200
    roster = Sample.context + 0x300
    roster_storage = Sample.context + 0x400
    player = Sample.objects
    settings = Sample.objects + 0x500
    entities = tuple(Sample.objects + 0x1000 + i * 0x500 for i in range(3))
    bridge = Sample.vtable + 0x400
    slots = Sample.vtable + 0x600
    reference_slots = Sample.vtable + 0xa00
    window_bridge = Sample.vtable + 0xb00
    window_slots = Sample.vtable + 0xc00
    rng = 0x467628

    def __init__(self, image, seed, indirect):
        super().__init__(image)
        self.seed = seed
        self.indirect = indirect
        self.set(UC_X86_REG_MXCSR, 0x1f80)
        capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        self.put("Q", 0x465210, 0x49e208)
        self.revision, = self.get("i", 0x49e208)
        assert self.revision in (15, 54)
        self.direct_binding = bool(self.get("B", 0x49e214)[0])

        vtable = self.get("Q", 0x4679b8)[0] - capture_base + 0x10
        self.stage = self.get("Q", vtable + 0x38)[0] - capture_base
        assert self.stage == 0xce580
        for slot, entry in ((self.rng, 0x493c0), (self.rng + 0x10, 0x49570)):
            assert self.get("Q", slot)[0] - capture_base == entry
            self.put("Q", slot, entry)

        self.put("Q", 0x49ecb8, self.secondary)
        self.put("Q", 0x4a4ec0, 0x1111)
        self.put("Q", 0x4a4ec8, 0x2222)
        self.put("Q", self.context + 0x38, self.roster)
        self.put("Q", self.references, self.window)
        for index, offset in enumerate((0x18, 0x10, 0x28), 1):
            self.put("Q", self.context + offset, self.references + 8 * index)
        self.put("Q", self.bridge, self.slots)
        self.put("2Q", self.window, self.window_bridge, 0)
        self.put("Q", self.window_bridge, self.window_slots)

        for index, wrapper in enumerate((self.player, self.settings, *self.entities), 1):
            reference = wrapper + 0x250
            self.put("3Q", wrapper, self.bridge, index, reference)
            self.put("B", wrapper + 0x20, indirect)
            self.put("2Q", reference, self.reference_slots, index)

        self.next_stub = self.exit + 0x500
        self.bind(self.reference_slots + 0x20, self.read_reference)
        self.bind(self.window_slots + 0x30, self.refresh_window)
        assert self.get("Q", 0x48d9b8) == self.get("Q", 0x10c93e0)
        assert self.get("Q", 0x48d990) == self.get("Q", 0x10c93b8)
        self.bind(0x48d9b8, self.key_state)
        self.bind(0x48d990, self.window_proc)
        self.bind(0x48da18, self.map_virtual_key)
        for offset, callback in (
            (0x50, self.read_key), (0x58, self.write_binding), (0xa0, self.read_last_hurt),
            (0xc0, self.same_player), (0x110, self.read_sprinting), (0x138, self.read_dead),
            (0x140, self.read_on_ground), (0x198, self.read_age), (0x1a0, self.read_hurt),
            (0x1c8, self.read_id), (0x1e8, self.read_health),
            (0x258, self.read_velocity_x), (0x260, self.read_velocity_y), (0x268, self.read_velocity_z),
            (0x288, self.write_velocity), (0x2c8, self.read_x), (0x2d8, self.read_y),
            (0x2e8, self.read_z), (0x318, self.read_yaw),
        ):
            self.bind(self.slots + offset, callback)

        self.stub(0x42cc20, self.atan2)
        self.stub(0x42dbf0, self.remainder)
        # The selector stays in the image and uses the same wrapper roster as the two angle scans.
        for address, callback in ((0xe8d90, self.begin_target), (0xe94ec, self.end_target)):
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)
        for address, event in ((0xce8fc, "chance"), (0xcf24a, "sample")):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, event=event: self.calls.append(event),
                              begin=address, end=address)
        self.reset()

    def reset(self):
        # Start at the numeric tail of the constructor with a deterministic entropy result.
        self.put("Q", self.module + 0x98, self.rng)
        self.put("I", self.module + 0xa8, self.seed)
        for register, value in ((UC_X86_REG_RAX, self.seed), (UC_X86_REG_RCX, 1),
                                (UC_X86_REG_RDX, 0x2c), (UC_X86_REG_RSI, self.module)):
            self.set(register, value)
        self.cpu.emu_start(0x47a00, 0x47a95, count=10000)
        assert self.reg(UC_X86_REG_RIP) == 0x47a95
        assert self.get("BB2x4i", self.module + 0xa80) == (0, 0, 2, 0, 0, -1)
        self.put("128i", 0x49e230, *([-1] * 128))

    def bind(self, slot, callback):
        address = self.next_stub
        self.next_stub += 0x10
        self.put("Q", slot, address)
        self.stub(address, callback)

    def args(self):
        return tuple(self.reg(register) for register in
                     (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_R9))

    def return_int(self, value):
        self.set(UC_X86_REG_RAX, value & 0xffffffff)

    def return_float(self, value, fmt="d"):
        self.set(UC_X86_REG_XMM0, bits(value, fmt))

    def read_reference(self, *_):
        value, = self.get("Q", self.reg(UC_X86_REG_RCX) + 8)
        self.return_int(value)

    def refresh_window(self, *_):
        assert self.args()[0] == self.window_bridge
        self.host_events.append("refresh")

    def key_state(self, *_):
        assert self.args()[0] == 1
        self.calls.append("left")
        self.return_int(0x8000 if self.step.left_down else 1)

    def map_virtual_key(self, *_):
        assert self.args()[:2] == (0x20, 4)
        self.return_int(0x39)

    def window_proc(self, *_):
        procedure, window, message, key = self.args()
        assert (procedure, window) == (0x2222, 0x1111)
        assert message in (0x100, 0x101) and key == (0 if self.revision == 54 else 0x20)
        down = int(message == 0x100)
        payload, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        assert payload == ((0x390001 if self.revision == 54 else 0x1f0001) | (0 if down else 0xc0000000))
        self.events.extend(("jump", str(down)))
        self.host_events.append("window")

    def read_key(self, *_):
        assert self.args()[:3] == (self.bridge, 2, 6)
        self.host_events.append("read-key")
        self.return_int(self.step.jump_key)

    def write_binding(self, *_):
        bridge, settings, binding, down = self.args()
        assert (bridge, settings, binding) == (self.bridge, 2, 6) and down in (0, 1)
        self.events.extend(("jump", str(down)))
        self.host_events.append("binding")

    def read_sprinting(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.host_events.append("sprinting")
        self.return_int(self.step.sprinting)

    def read_on_ground(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.host_events.append("on-ground")
        self.return_int(self.step.on_ground)

    def read_hurt(self, *_):
        bridge, player, *_ = self.args()
        assert bridge == self.bridge
        self.host_events.append("hurt" if player == 1 else "target-hurt")
        self.return_int(self.step.hurt if player == 1 else self.candidates[player - 3].hurt)

    def read_candidate(self, event):
        bridge, player, *_ = self.args()
        assert bridge == self.bridge
        self.host_events.append(event)
        return self.candidates[player - 3]

    def read_id(self, *_):
        self.return_int(self.read_candidate("target-id").id)

    def read_dead(self, *_):
        self.return_int(self.read_candidate("target-dead").dead)

    def read_health(self, *_):
        self.return_float(self.read_candidate("target-health").health, "f")

    def read_age(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.host_events.append("age")
        self.return_int(self.step.age)

    def read_last_hurt(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.host_events.append("last-hurt")
        self.return_int(self.step.last_hurt)

    def begin_target(self, *_):
        _, frame, *_ = self.args()
        assert frame == self.context
        assert number(self.reg(UC_X86_REG_XMM2), "f") == 45.0
        assert number(self.reg(UC_X86_REG_XMM3), "f") == 8.0
        flags, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        assert self.get("i", flags) == (2,)
        self.calls.append("target")
        self.in_target = True

    def end_target(self, *_):
        self.in_target = False

    def same_player(self, *_):
        bridge, player, candidate, _ = self.args()
        if self.in_target:
            player, candidate = candidate, player
        assert (bridge, player) == (self.bridge, 1)
        index = candidate - 3
        if not self.in_target:
            self.calls.append(f"exclude-{index}")
        self.return_int(self.candidates[index].excluded)

    def read_position(self, coordinate):
        bridge, player, *_ = self.args()
        assert bridge == self.bridge
        self.host_events.append(f"position-{player}-{coordinate}")
        position = self.candidates[player - 3].position() if player != 1 else (0.0, 0.0, 0.0)
        self.return_float(position[coordinate])

    def read_x(self, *_):
        self.read_position(0)

    def read_y(self, *_):
        self.read_position(1)

    def read_z(self, *_):
        self.read_position(2)

    def read_yaw(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.host_events.append("yaw")
        self.return_float(self.step.yaw, "f")

    def read_velocity(self, axis, value):
        assert self.args()[:2] == (self.bridge, 1)
        self.host_events.append(axis)
        self.return_float(value)

    def read_velocity_x(self, *_):
        self.read_velocity("vx", self.step.velocity_x)

    def read_velocity_y(self, *_):
        self.read_velocity("vy", self.step.velocity_y)

    def read_velocity_z(self, *_):
        self.read_velocity("vz", self.step.velocity_z)

    def write_velocity(self, *_):
        assert self.args()[:2] == (self.bridge, 1)
        self.events.extend(("write", *(str(self.reg(register) & 0xffffffffffffffff)
                                      for register in (UC_X86_REG_XMM2, UC_X86_REG_XMM3))))

    def atan2(self, *_):
        self.return_float(math.atan2(number(self.reg(UC_X86_REG_XMM0), "d"),
                                     number(self.reg(UC_X86_REG_XMM1), "d")))

    def remainder(self, *_):
        value = number(self.reg(UC_X86_REG_XMM0), "f")
        divisor = number(self.reg(UC_X86_REG_XMM1), "f")
        self.return_float(math.fmod(value, divisor), "f")

    def prepare(self, step):
        self.step = step
        self.events = []
        self.calls = []
        self.host_events = []
        self.in_target = False
        self.candidates = step.roster()
        self.put("Q", self.context + 0x50, step.now)
        self.put("B", self.context + 0x64, step.interactive)
        self.put("Q", self.secondary + 0x10330, step.associated_at)
        self.put("B", self.config + 0x360, step.association_enabled)
        self.put("i4B5fi", self.config + 0x3b8, step.mode, step.direction_check, step.require_attack,
                 step.require_sprinting, step.target_check, step.chance, step.lower, step.upper,
                 step.fallback_lower, step.fallback_upper, step.tick_option)
        for index, pointer in enumerate((self.player, self.window, self.settings)):
            self.put("Q", self.references + 8 * (index + 1), pointer if step.references & (1 << index) else 0)
        self.put("i", self.settings + 0x3c, -1 if step.cold else step.jump_key)
        self.put("B", self.settings + 0x22a, 0x7f)
        self.put("i", self.player + 0xc8, -1 if step.cold else step.last_hurt)
        self.put("i", self.player + 0xd0, -1 if step.cold else step.age)
        self.put("i", self.player + 0xdc, -1 if step.cold else step.hurt)
        self.put("B", self.player + 0x18a, 0xff if step.cold else step.sprinting)
        self.put("B", self.player + 0x195, 0xff if step.cold else step.on_ground)
        float_max = float.fromhex("0x1.fffffep+127")
        self.put("f", self.player + 0x11c, float_max if step.cold else step.yaw)
        velocity = (step.velocity_x, step.velocity_y, step.velocity_z)
        self.put("3f", self.player + 0x134, *([float_max] * 3 if step.cold else velocity))
        double_max = float.fromhex("0x1.fffffffffffffp+1023")
        self.put("3d", self.player + 0x140, *([double_max] * 3 if step.cold else [0.0] * 3))
        self.put("2Q", self.roster, self.roster_storage, self.roster_storage + 16 * len(self.candidates))
        for index, candidate in enumerate(self.candidates):
            entity = self.entities[index]
            self.put("2Q", self.roster_storage + index * 16, entity, 0)
            self.put("3d", entity + 0x140, *([double_max] * 3 if step.cold else candidate.position()))
            self.put("2i", entity + 0xdc, *([-1, -1] if step.cold else [candidate.hurt, candidate.id]))
            self.put("f", entity + 0xfc, float_max if step.cold else candidate.health)
            self.put("B", entity + 0x18d, 0xff if step.cold else candidate.dead or candidate.health <= 0.0)

    def run(self, step):
        if step.reset:
            self.reset()
        self.prepare(step)
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module),
                                (UC_X86_REG_RDX, self.context), (UC_X86_REG_R8, 0), (UC_X86_REG_R9, 0)):
            self.set(register, value)
        self.cpu.emu_start(self.stage, self.exit, count=5000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        if step.expected_calls is not None:
            assert tuple(self.calls) == step.expected_calls, (step.name, self.calls, step.expected_calls)
        if not step.cold:
            assert not set(self.host_events) - {"refresh", "window", "binding"}, self.host_events
        if "jump" in self.events:
            self.check_jump_writes()
        if "write" in self.events:
            index = self.events.index("write")
            x, z = (number(int(value), "d") for value in self.events[index + 1:index + 3])
            assert self.get("I", self.player + 0x134) == (bits(x),)
            assert self.get("I", self.player + 0x13c) == (bits(z),)
        state = self.get("BB2x4i", self.module + 0xa80)
        fallback = self.get("2I", self.config + 0x3cc)
        return " ".join(map(str, (*state, *fallback, *self.events, "end")))

    def check_jump_writes(self):
        last_jump = len(self.events) - 1 - self.events[::-1].index("jump")
        down = int(self.events[last_jump + 1])
        if self.direct_binding:
            assert self.get("B", self.settings + 0x22a) == (down,)
            assert self.host_events.count("binding") == self.events.count("jump")
        else:
            assert self.get("i", 0x49e230 + 0x20 * 4) == (-1 if down else 2,)
            assert self.host_events.count("window") == self.host_events.count("refresh") == self.events.count("jump")


def cases():
    yield Step("eligible horizontal write", reset=True, expected_calls=("left", "chance", "sample"))
    yield Step("hurt latch blocks second tick", expected_calls=("left",))
    yield Step("hurt latch clears", hurt=7, expected_calls=("left",))
    yield Step("hurt latch arms again", expected_calls=("left", "chance", "sample"))
    for references in (0, 3, 5, 6, 7):
        yield Step(f"frame mask {references}", reset=True, references=references,
                   expected_calls=("left", "chance", "sample") if references == 7 else ())
    for hurt in (8, 9, 10, 11):
        yield Step(f"version default hurt time {hurt}", reset=True, tick_option=0, hurt=hurt)
    for offset, hurt in ((-2, 12), (3, 7), (12, -2)):
        yield Step(f"configured hurt offset {offset}", reset=True, tick_option=offset, hurt=hurt,
                   expected_calls=("left", "chance", "sample"))

    attack = Step("attack eligibility", require_attack=True, left_down=False)
    yield replace(attack, name="left button low bit only", reset=True, expected_calls=("left",))
    yield replace(attack, name="synthetic recent click disabled", associated_at=1000)
    yield replace(attack, name="recent click meets 200 ms boundary", associated_at=800,
                  association_enabled=True, expected_calls=("left", "chance", "sample"))
    yield replace(attack, name="recent click misses 201 ms boundary", associated_at=799,
                  association_enabled=True, expected_calls=("left",))
    yield replace(attack, name="associated timestamp later than frame", associated_at=1001,
                  association_enabled=True)
    yield replace(attack, name="physical click wins", reset=True, left_down=True, association_enabled=True)
    yield replace(attack, name="physical click with module 2 disabled", reset=True, left_down=True,
                  expected_calls=("left", "chance", "sample"))
    yield replace(attack, name="synthetic time difference wraps", reset=True, now=90,
                  associated_at=(1 << 64) - 110, association_enabled=True,
                  expected_calls=("left", "chance", "sample"))
    yield replace(attack, name="native zero timestamp with the source enabled", reset=True, now=200,
                  association_enabled=True, expected_calls=("left", "chance", "sample"))
    yield replace(attack, name="native zero timestamp with the source disabled", reset=True, now=200,
                  expected_calls=("left",))
    yield replace(attack, name="source enabled before hurt starts", reset=True, hurt=7,
                  associated_at=999, association_enabled=True, expected_calls=("left",))
    yield replace(attack, name="disable source before the triggering hurt frame", associated_at=999,
                  expected_calls=("left",))
    yield replace(attack, name="re-enable the source with the same observation", associated_at=999,
                  association_enabled=True, expected_calls=("left", "chance", "sample"))
    yield Step("sprinting gate rejects", reset=True, require_sprinting=True, sprinting=False,
               expected_calls=("left",))
    yield Step("sprinting gate accepts", require_sprinting=True, expected_calls=("left", "chance", "sample"))
    yield Step("zero chance after latch", reset=True, chance=0, expected_calls=("left", "chance"))
    yield Step("chance changes while latch remains", expected_calls=("left",))
    yield Step("unknown mode after chance", reset=True, mode=2, expected_calls=("left", "chance"))

    for lower, upper in ((0, 0), (75, 75), (180, 30), (-55, -30), (-0.0, 0.0)):
        yield Step(f"horizontal endpoints {lower}, {upper}", reset=True, lower=lower, upper=upper)
    yield Step("fallback endpoints raised", reset=True, fallback_lower=43, fallback_upper=52,
               expected_calls=("left", "chance", "sample"))
    yield Step("fallback one endpoint raised", reset=True, fallback_lower=12, fallback_upper=160)
    for index in range(45):
        yield Step(f"seeded sequence {index}", reset=index == 0, hurt=8 - index % 2,
                   chance=33 + index % 3 * 27, lower=index + 0.25, upper=101 - index * 0.75)

    facing = Candidate(0.0, 0.0, 2.0)
    facing_at_limit = Candidate(0.0, 0.0, 6.0)
    too_far = Candidate(0.0, 0.0, 6.0001)
    behind = Candidate(0.0, 0.0, -4.0)
    side = Candidate(4.0, 0.0, 0.0)
    excluded = replace(facing, excluded=True)
    angle = Step("direction", reset=True, direction_check=True, fallback_lower=110, fallback_upper=140)
    scans = (
        ("empty roster", (), ("left", "chance")),
        ("facing candidate", (facing,), ("left", "chance", "exclude-0", "sample")),
        ("excluded candidate twice", (excluded,), ("left", "chance", "exclude-0", "exclude-0")),
        ("excluded then facing", (excluded, facing), ("left", "chance", "exclude-0", "exclude-1", "sample")),
        ("facing at distance limit", (facing_at_limit,), ("left", "chance", "exclude-0", "sample")),
        ("facing beyond distance limit", (too_far,), ("left", "chance", "exclude-0", "exclude-0")),
        ("away fallback", (behind,), ("left", "chance", "exclude-0", "exclude-0", "sample")),
        ("side fallback", (side,), ("left", "chance", "exclude-0", "exclude-0", "sample")),
        ("later facing match", (side, facing, behind), ("left", "chance", "exclude-0", "exclude-1", "sample")),
    )
    for name, candidates, calls in scans:
        yield replace(angle, name=name, candidates=candidates, expected_calls=calls)
    for yaw in (-410.0, -60.0, -51.0, -50.0, -49.0, 49.0, 50.0, 59.0, 60.0, 61.0, 410.0, 765.0):
        yield replace(angle, name=f"yaw wrap and boundaries {yaw}", yaw=yaw, candidates=(facing,))
    yield replace(angle, name="away range with direction option off", direction_check=False, candidates=(behind,),
                  expected_calls=("left", "chance", "exclude-0", "sample"))
    yield replace(angle, name="away disabled by raised bounds", fallback_lower=70, fallback_upper=80,
                  candidates=(behind,), expected_calls=("left", "chance", "exclude-0"))

    jump = Step("jump", mode=1)
    yield replace(jump, name="jump held", reset=True, expected_calls=("left", "chance"))
    yield replace(jump, name="release ordered before repress", expected_calls=("left", "chance"))
    yield replace(jump, name="release with no player reference", references=6, expected_calls=())
    yield replace(jump, name="no pending release", references=6, expected_calls=())
    yield replace(jump, name="jump latch without interactive frame", interactive=False)
    yield replace(jump, name="release suppressed by unavailable settings", references=3, expected_calls=())
    yield replace(jump, name="unbound jump still sets latch", jump_key=0)
    yield replace(jump, name="next tick after unbound jump", jump_key=0, on_ground=False)
    yield replace(jump, name="jump with no matching direction", direction_check=True, candidates=(side,))
    yield replace(jump, name="switch mode releases jump and writes motion", mode=0)
    for name, changes in (
        ("negative vertical motion", {"velocity_y": -0.25}),
        ("positive vertical motion rounds to zero", {"velocity_y": 1e-100}),
        ("airborne", {"on_ground": False}),
        ("standing without sprinting", {"sprinting": False}),
        ("zero chance", {"chance": 0}),
    ):
        yield replace(jump, name=f"jump blocked by {name}", reset=True, **changes)

    target = Step("target", target_check=True, target_id=40)
    yield replace(target, name="first target", reset=True, target_hurt=4,
                  expected_calls=("left", "target", "chance", "sample"))
    yield replace(target, name="same target hurt rises", target_hurt=3, expected_calls=("left", "target"))
    yield replace(target, name="same target hurt decreases", target_hurt=2, expected_calls=("left", "target"))
    yield replace(target, name="same target timeout below threshold", age=115, target_hurt=2)
    yield replace(target, name="same target timeout at threshold", age=116, target_hurt=2)
    yield replace(target, name="new target preserves previous hurt value", target_id=41, target_hurt=1)
    yield replace(target, name="local hurt threshold preserves target", hurt=9, expected_calls=("left",))
    yield replace(target, name="no target clears state", target_id=-1, expected_calls=("left", "target", "chance", "sample"))
    yield replace(target, name="disable target gate", target_check=False)
    yield replace(target, name="target age subtraction wraps", age=-2147483648, last_hurt=2147483647, target_hurt=5)

    selector = replace(target, reset=True, target_id=-1)
    nearest = Candidate(0, 0, 2, id=17)
    farther = Candidate(0, 0, 4, id=18)
    for name, candidates in (
        ("nearest wins", (farther, nearest)),
        ("distance ties retain first", (replace(nearest, id=18), nearest)),
        ("removed candidate skipped", (replace(nearest, dead=True), farther)),
        ("zero-health candidate skipped", (replace(nearest, health=0), farther)),
        ("negative-health candidate skipped", (replace(nearest, health=-1), farther)),
        ("local candidate skipped", (replace(nearest, excluded=True), farther)),
        ("range boundary accepts distance eight", (replace(nearest, z=8),)),
        ("range boundary excludes beyond eight", (replace(nearest, z=8.0001),)),
        ("height contributes to distance", (replace(nearest, y=8),)),
        ("signed angle accepts negative side", (replace(nearest, x=-4, z=0),)),
        ("signed angle rejects positive side", (replace(nearest, x=4, z=0),)),
        ("angle includes positive 45 degrees", (replace(nearest, x=2, z=2),)),
    ):
        yield replace(selector, name=name, candidates=candidates, expected_calls=("left", "target", "chance", "sample"))
    yield replace(selector, name="target and direction use one roster", direction_check=True, candidates=(nearest,),
                  expected_calls=("left", "target", "chance", "exclude-0", "sample"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    steps = tuple(cases())
    for path in args.images:
        raw = path.read_bytes()
        for seed in (0, 0xdeadbeef):
            native_input = "\n".join(step.native_line() for step in steps) + "\n"
            revision, = struct.unpack_from("<i", raw, 0x49e208)
            native = subprocess.run(
                [str(args.native.resolve())], check=True, capture_output=True, text=True,
                input=f"{revision} {seed}\n" + native_input,
            )
            results = native.stdout.splitlines()
            for indirect in (False, True):
                sample = Module38Sample(raw, seed, indirect)
                for index, (step, actual) in enumerate(zip(steps, results, strict=True)):
                    original = sample.run(replace(step, cold=(index % 2 == 0) != indirect))
                    assert actual == original, (path, seed, indirect, step.name, actual, original)
        print(f"{path}: {len(steps)} stage-1 transitions across two seeds and both reference paths")


if __name__ == "__main__":
    main()
