"""Replay module 11's native read gate against both original memory images."""

import argparse
from pathlib import Path
import struct
import subprocess
from typing import NamedTuple

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, Uc
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
)


class Candidate(NamedTuple):
    entity_id: int
    x: float = 0
    y: float = 0
    z: float = 4
    hurt: int = 0
    eligible: int = 1


class Case(NamedTuple):
    name: str
    command: tuple
    # Active, tracked ID, activation timestamp, button counter, query result.
    expected: tuple[int, int, int, int, int] | None = None


class ReadGateSample:
    base = 0x2000000
    config = base + 0x1000
    module = base + 0x2000
    frame = base + 0x3000
    holders = base + 0x3100
    vector = base + 0x3200
    entries = base + 0x3300
    player = base + 0x4000
    actors = base + 0x5000
    bridge = base + 0x9000
    methods = base + 0x9100
    permission = base + 0xa000
    phase = base + 0xa010
    click_state = base + 0xc000
    stack = base + 0x20008
    exit = base + 0x21000
    vtable = 0x468678

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.cpu.mem_map(0, (len(image) + 4095) & ~4095)
        self.cpu.mem_write(0, image)
        self.cpu.mem_map(self.base, 0x22000)
        self.reg = self.cpu.reg_read
        self.set = self.cpu.reg_write
        self.put("Q", self.base, self.config)
        self.put("Q", 0x465688, self.base)
        self.put("Q", 0x465678, self.permission)
        self.put("Q", 0x49ecb8, self.click_state)

        capture_base = self.get("Q", self.vtable)[0] - 0x5f9f0
        self.put("Q", self.module, self.vtable)
        for slot, address in ((0x30, 0x5fb20), (0x38, 0x5ecb0)):
            assert self.get("Q", self.vtable + slot)[0] - capture_base == address
            self.put("Q", self.vtable + slot, address)

        for index, offset in enumerate((0x10, 0x18, 0x28)):
            self.put("Q", self.frame + offset, self.holders + index * 8)
        self.put("Q", self.frame + 0x38, self.vector)
        self.put("Q", self.bridge, self.methods)
        self.put("Q", 0x48d9b8, self.exit + 0x10)
        self.put("Q", self.methods + 0xc0, self.exit + 0x20)
        self.put("Q", self.methods + 0x138, self.exit + 0x30)
        self.stub(0x4a820, self.register_phases)
        self.stub(0x523e0, self.read_weapon)
        self.stub(self.exit + 0x10, self.read_button)
        self.stub(self.exit + 0x20, self.is_same_entity)
        self.stub(self.exit + 0x30, self.is_dead)

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def stub(self, address, callback):
        self.cpu.mem_write(address, b"\xc3")
        self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def register_phases(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.module
        assert self.get("I", self.reg(UC_X86_REG_RDX)) == (2,)
        assert self.get("I", self.reg(UC_X86_REG_R8)) == (3,)

    def read_weapon(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.player
        self.set(UC_X86_REG_RAX, self.holds_weapon)

    def read_button(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 1
        self.set(UC_X86_REG_RAX, 0x8000 if self.button_down else 0)

    def is_same_entity(self, *_):
        self.set(UC_X86_REG_RAX, int(self.reg(UC_X86_REG_RDX) == self.reg(UC_X86_REG_R8)))

    def is_dead(self, *_):
        entity = self.reg(UC_X86_REG_RDX)
        assert entity in self.dead
        self.set(UC_X86_REG_RAX, 1)

    def call(self, address, stack=None):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack if stack is None else stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, self.frame)
        self.set(UC_X86_REG_R8, self.phase)
        self.cpu.emu_start(address, self.exit, count=20000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def virtual_call(self, slot):
        vtable, = self.get("Q", self.module)
        address, = self.get("Q", vtable + slot)
        self.call(address)

    def write_frame(self, args):
        (phase, now, duration, ready, available, weapon_required, self.holds_weapon, self.button_down,
         recent_click_gate, last_click, counter_gate, minimum, maximum, yaw, x, y, z, count, *actors) = args
        self.put("I", self.phase, phase)
        self.put("Q", self.frame + 0x50, now)
        self.put("B", self.frame + 0x64, ready)
        self.put("i2f2B", self.config + 0x6c, duration, minimum, maximum, weapon_required, counter_gate)
        self.put("B", self.config + 0x360, recent_click_gate)
        self.put("Q", self.click_state + 0x10330, last_click)
        for index, value in enumerate((self.holders, self.player, self.holders)):
            self.put("Q", self.holders + index * 8, value if available & (1 << index) else 0)
        self.put("2Q", self.player, self.bridge, self.player)
        self.put("f", self.player + 0x11c, yaw)
        self.put("3d", self.player + 0x140, x, y, z)
        self.put("2Q", self.vector, self.entries, self.entries + 0x10 * count)
        self.dead = set()
        for index in range(count):
            entity_id, x, y, z, hurt, eligible = actors[6 * index:6 * (index + 1)]
            entity = self.actors + index * 0x400
            assert entity < self.bridge
            self.put("2Q", entity, self.bridge, entity)
            self.put("2i", entity + 0xdc, hurt, entity_id)
            self.put("3d", entity + 0x140, x, y, z)
            self.put("B", entity + 0x18d, 0 if eligible else 0xff)
            self.put("Q", self.entries + 0x10 * index, entity)
            if not eligible:
                self.dead.add(entity)

    def replay(self, command):
        action, *args = command
        result = 0
        if action == "n":
            # Run the numeric constructor tail with its saved-register frame.
            self.set(UC_X86_REG_RSI, self.module)
            self.call(0x41cc4, self.stack - 0x78)
        elif action == "r":
            self.virtual_call(0x30)
        elif action == "q":
            self.put("B", self.permission, *args)
            self.call(0x5f980)
            result = self.reg(UC_X86_REG_RAX) & 0xff
        else:
            assert action == "p"
            self.write_frame(args)
            self.virtual_call(0x38)
        active, = self.get("B", self.module + 0xa90)
        tracked = self.get("6Q", self.module + 0xa98)
        entity_id, started, counter = self.get("i4xQi", self.module + 0xac8)
        return (active, entity_id, started, counter, result, *tracked)


def stage(name, *candidates, phase=2, now=1000, duration=100, ready=1, available=7,
          weapon_required=0, weapon=1, button=0, recent_click_gate=0, last_click=0,
          counter_gate=0, minimum=2, maximum=6, yaw=0, player=(0, 0, 0), expected=None):
    return Case(name, ("p", phase, now, duration, ready, available, weapon_required, weapon,
                       button, recent_click_gate, last_click, counter_gate, minimum, maximum,
                       yaw, *player, len(candidates), *(item for actor in candidates for item in actor)),
                expected)


def query(name, permission=1, expected=None):
    return Case(name, ("q", permission), expected)


def cases():
    zero = (0, 0, 0, 0, 0)
    new = Case("constructor", ("n",), zero)
    reset = Case("vtable reset", ("r",), zero)
    close = Candidate(5)
    far = close._replace(z=5)
    yield new
    yield query("permission on before activation", expected=zero)
    yield stage("stage 2 tracks first candidate", close, expected=(0, 5, 0, 0, 0))
    yield stage("same position does not activate", close, now=1001, expected=(0, 5, 0, 0, 0))
    yield stage("same ID recedes", far, now=1002, expected=(1, 5, 1002, 0, 0))
    yield query("permission blocks active gate", permission=0, expected=(1, 5, 1002, 0, 0))
    yield query("permission allows active gate", expected=(1, 5, 1002, 0, 1))
    yield stage("unhandled phase leaves active gate", phase=1, now=1200, expected=(1, 5, 1002, 0, 0))
    yield stage("expiry boundary is inclusive", phase=3, now=1102, expected=(1, 5, 1002, 0, 0))
    yield stage("expiry clears gate after boundary", phase=3, now=1103, expected=zero)
    yield query("expired gate remains closed", expected=zero)
    yield reset

    yield stage("counter increments on first idle tick", close, counter_gate=1, expected=(0, 5, 0, 1, 0))
    yield stage("counter increments on second idle tick", far, now=1001, counter_gate=1,
                expected=(1, 5, 1001, 2, 0))
    yield stage("third idle tick clears all state", far, now=1002, counter_gate=1, expected=zero)
    yield stage("counter restarts after clearing", close, now=1003, counter_gate=1, expected=(0, 5, 0, 1, 0))
    yield stage("counter setting can be disabled without clearing count", close, now=1004,
                expected=(0, 5, 0, 1, 0))
    yield stage("button down clears count even when its gate is disabled", close, now=1005, button=1,
                expected=(0, 5, 0, 0, 0))
    yield stage("button down refreshes counter before increment", far, now=1006, counter_gate=1, button=1,
                expected=(1, 5, 1006, 1, 0))
    yield stage("button held preserves initial activation time", far._replace(z=6), now=1007,
                counter_gate=1, button=1, expected=(1, 5, 1006, 1, 0))
    yield stage("stage 3 expiry preserves counter", phase=3, now=1107, expected=(0, 0, 0, 1, 0))
    yield reset

    yield stage("older click does not refresh counter", close, now=1000, counter_gate=1,
                recent_click_gate=1, last_click=799, expected=(0, 5, 0, 1, 0))
    yield stage("future click does not refresh unsigned age", close, now=1001, counter_gate=1,
                recent_click_gate=1, last_click=1002, expected=(0, 5, 0, 2, 0))
    yield stage("recent click at exactly 200 refreshes counter", far, now=1002, counter_gate=1,
                recent_click_gate=1, last_click=802, expected=(1, 5, 1002, 1, 0))
    yield stage("disabled recent-click setting ignores current click", far, now=1003, counter_gate=1,
                last_click=1003, expected=(1, 5, 1002, 2, 0))
    yield stage("recent click across unsigned clock wrap", far, now=0, counter_gate=1,
                recent_click_gate=1, last_click=(1 << 64) - 200, expected=(1, 5, 1002, 1, 0))
    yield reset

    for name, inputs in (
        ("context not ready", {"ready": 0}),
        ("world holder empty", {"available": 6}),
        ("player holder empty", {"available": 5}),
        ("settings holder empty", {"available": 3}),
        ("weapon required and absent", {"weapon_required": 1, "weapon": 0}),
    ):
        yield stage(f"{name} setup", close, button=1, counter_gate=1, weapon_required=1,
                    expected=(0, 5, 0, 1, 0))
        yield stage(f"{name} setup active", far, now=1001, button=1, counter_gate=1, weapon=0,
                    expected=(1, 5, 1001, 1, 0))
        yield stage(name, far, now=1002, counter_gate=1, expected=zero, **inputs)
        yield query(f"{name} leaves query blocked", expected=zero)

    yield stage("activate with zero timestamp setup", close)
    yield stage("zero timestamp is valid activation", far, now=0, expected=(1, 5, 0, 0, 0))
    yield stage("zero duration retains gate at activation", phase=3, now=0, duration=0,
                expected=(1, 5, 0, 0, 0))
    yield stage("zero duration clears on next timestamp", phase=3, now=1, duration=0, expected=zero)
    yield stage("negative duration setup", close)
    yield stage("activate before reading negative duration", far, expected=(1, 5, 1000, 0, 0))
    yield stage("signed negative duration at boundary", phase=3, now=999, duration=-1,
                expected=(1, 5, 1000, 0, 0))
    yield stage("signed negative duration expires", phase=3, now=1000, duration=-1, expected=zero)
    yield stage("wrapped duration setup", close)
    yield stage("activation near clock wrap", far, now=(1 << 64) - 10,
                expected=(1, 5, (1 << 64) - 10, 0, 0))
    yield stage("expiry addition wraps at boundary", phase=3, now=90,
                expected=(1, 5, (1 << 64) - 10, 0, 0))
    yield stage("expiry clears after wrapped boundary", phase=3, now=91, expected=zero)
    yield reset

    near = close._replace(z=2)
    edge = close._replace(z=6)
    alternate = Candidate(8, z=3)
    yield stage("reject too close and too far before first in-band candidate",
                close._replace(z=1), close._replace(z=7), near, alternate,
                expected=(0, 5, 0, 0, 0))
    yield stage("alternate before tracked target and upper range boundary", alternate, edge, now=1001,
                expected=(1, 5, 1001, 0, 0))
    yield stage("valid alternate keeps current target active", alternate, now=1002,
                expected=(1, 5, 1001, 0, 0))
    yield stage("empty frame clears active gate", now=1003, expected=zero)
    yield stage("candidate ID zero leaves gate untracked", close._replace(entity_id=0), expected=zero)
    yield stage("first eligible candidate skips unavailable or hurt entries", close._replace(eligible=0),
                close._replace(hurt=4), alternate._replace(hurt=3), close, expected=(0, 8, 0, 0, 0))
    yield stage("hurt tracked target preserves inactive target ID", alternate._replace(hurt=4),
                expected=(0, 8, 0, 0, 0))
    yield stage("matching geometric rejection clears ID", alternate._replace(z=7), expected=zero)
    yield stage("distance accounts for vertical difference", close._replace(y=5), expected=zero)
    yield stage("empty inactive frame updates local position", player=(1, 2, 3), expected=zero)

    yield stage("yaw exactly positive sixty is allowed", close, yaw=60, expected=(0, 5, 0, 0, 0))
    yield stage("yaw above positive sixty rejects", close, yaw=61, expected=zero)
    yield stage("negative yaw without absolute value is allowed", close, yaw=-61, expected=(0, 5, 0, 0, 0))
    yield stage("positive half turn wraps to negative", close, yaw=180, expected=(0, 5, 0, 0, 0))
    yield stage("one full turn wraps to zero", far, now=1005, yaw=360, expected=(1, 5, 1005, 0, 0))
    yield stage("matching candidate outside angle clears active state", far, yaw=61, expected=zero)
    yield stage("distance squared accepts negative configured endpoints", close, minimum=-2, maximum=-6,
                expected=(0, 5, 0, 0, 0))
    yield stage("reversed endpoints do not admit regular distance", close, minimum=6, maximum=2, expected=zero)
    yield reset

    yield stage("moving local player setup", close, expected=(0, 5, 0, 0, 0))
    yield stage("local moved away but target moved closer", close._replace(z=3), player=(0, 0, -2),
                expected=(0, 5, 0, 0, 0))
    yield stage("target recedes from moved local player", close, player=(0, 0, -2), now=1001,
                expected=(1, 5, 1001, 0, 0))
    yield reset


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("legacy", type=Path)
    parser.add_argument("modern", type=Path)
    parser.add_argument("trace", type=Path)
    args = parser.parse_args()
    steps = tuple(cases())
    commands = "".join(" ".join(map(str, case.command)) + "\n" for case in steps)
    native = subprocess.run([args.trace.resolve()], input=commands, text=True, capture_output=True, check=True)
    actual = [tuple(map(int, line.split())) for line in native.stdout.splitlines()]
    assert len(actual) == len(steps), (len(actual), len(steps))
    for image in (args.legacy, args.modern):
        sample = ReadGateSample(image.read_bytes())
        for case, result in zip(steps, actual, strict=True):
            original = sample.replay(case.command)
            if case.expected is not None:
                assert original[:5] == case.expected, (image, case.name, case.expected, original)
            assert result == original, (image, case.name, original, result)
        print(f"{image.parent.name}: {len(steps)} native read-gate states matched")


if __name__ == "__main__":
    main()
