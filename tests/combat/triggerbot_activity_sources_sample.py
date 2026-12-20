"""Replay the visible clock and input paths around module 2's saved activity."""

import argparse
from dataclasses import dataclass
from pathlib import Path
import struct
import sys

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_MODE_64, Uc
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM6,
)

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from image_index import Image
from module_index import collect


OBJECT_SLOT = 0x49ECB8
OBJECT_SIZE = 0x10338
VTABLE = 0x46E958
WALL_MICROS = 1_700_000_012_343_670
WINDOWS_EPOCH = 116_444_736_000_000_000
QPC_FREQUENCY = 10_000_000
QPC_COUNTER = 13_576_541
FORWARD_KEY = 0x57
LEFT_BUTTON = 1
KEY_DOWN = 0x8000


@dataclass(frozen=True)
class ActivityGateCase:
    name: str
    secondary_enabled: bool = True
    require_attack: bool = True
    require_weapon: bool = False
    mode: int = 0
    forward_state: int = KEY_DOWN
    left_state: int = 0
    weapon: bool = False
    recent_hit: bool = False
    latched: bool = False
    now: int = WALL_MICROS // 1000
    activity_offset: int = 0
    accepted: bool = True
    calls: tuple = (FORWARD_KEY, "activity")


ACTIVITY_GATE_CASES = (
    ActivityGateCase("inclusive time boundary", activity_offset=-200),
    ActivityGateCase("expired stamp ignores down left button", activity_offset=-201,
                     left_state=KEY_DOWN, accepted=False),
    ActivityGateCase("future stamp", activity_offset=1, accepted=False),
    ActivityGateCase("unsigned time wrap", now=100, activity_offset=-200),
    ActivityGateCase("zero stamp has no separate rejection", now=200, activity_offset=-200),
    ActivityGateCase("disabled source checks physical left button", secondary_enabled=False,
                     left_state=KEY_DOWN, activity_offset=-201, calls=(FORWARD_KEY, LEFT_BUTTON)),
    ActivityGateCase("disabled source rejects left low bit", secondary_enabled=False, left_state=1,
                     accepted=False, calls=(FORWARD_KEY, LEFT_BUTTON)),
    ActivityGateCase("attack check disabled", require_attack=False, activity_offset=-201, calls=(FORWARD_KEY,)),
    ActivityGateCase("forward high bit required", forward_state=1, left_state=KEY_DOWN,
                     accepted=False, calls=(FORWARD_KEY,)),
    ActivityGateCase("weapon checked before activity", require_weapon=True,
                     left_state=KEY_DOWN, accepted=False, calls=(FORWARD_KEY, "weapon")),
    ActivityGateCase("weapon and recent hit accepted", require_weapon=True, mode=1, weapon=True,
                     recent_hit=True, calls=(FORWARD_KEY, "weapon", "activity", "recent hit")),
    ActivityGateCase("latched hit skips query", mode=1, latched=True),
    ActivityGateCase("recent hit rejected", mode=1, accepted=False, calls=(FORWARD_KEY, "activity", "recent hit")),
)


def object_references(image, instance):
    end = instance + OBJECT_SIZE
    assert instance >> 32 == (end - 1) >> 32
    high_word = struct.pack("<I", instance >> 32)
    offset = image.data.find(high_word, 4)
    while offset != -1:
        address, = image.unpack("Q", offset - 4)
        if instance <= address < end:
            yield offset - 4, address - instance
        offset = image.data.find(high_word, offset + 1)


class Replay:
    scratch = 0x1000000
    frame = scratch + 0x100
    stages = scratch + 0x200
    returned = scratch + 0x300
    stack = scratch + 0x8008

    def __init__(self, image, instance):
        self.image = image
        self.instance = instance
        destructor, = image.unpack("Q", VTABLE)
        self.base = destructor - 0xCE1A0
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.cpu.mem_map(self.base, (len(image.data) + 0xFFF) & ~0xFFF)
        self.cpu.mem_write(self.base, image.data)
        start = instance & ~0xFFF
        end = (instance + OBJECT_SIZE + 0xFFF) & ~0xFFF
        self.cpu.mem_map(start, end - start)
        self.cpu.mem_map(self.scratch, 0x10000)
        self.put("Q", instance, self.base + VTABLE)
        self.put("3Q", instance + 0x60, self.stages, self.stages, self.stages + 4)
        self.calls = []
        self.stub_clock(0x48D8B0, self.scratch + 0x400, QPC_FREQUENCY)
        self.stub_clock(0x48D8A8, self.scratch + 0x410, QPC_COUNTER)
        self.stub_clock(0x4A5DA0, self.scratch + 0x420, WINDOWS_EPOCH + WALL_MICROS * 10)

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def stub_clock(self, slot, address, value):
        def clock(cpu, *_):
            self.calls.append(slot)
            self.put("Q", cpu.reg_read(UC_X86_REG_RCX), value)
            cpu.reg_write(UC_X86_REG_RAX, 1)

        self.put("Q", self.base + slot, address)
        self.cpu.mem_write(address, b"\xc3")
        self.cpu.hook_add(UC_HOOK_CODE, clock, begin=address, end=address)

    def call(self, rva, *, stop=None, rcx=0, rdx=0, r8=0):
        end = self.returned if stop is None else self.base + stop
        self.put("Q", self.stack, self.returned)
        for register, value in (
            (UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, rcx),
            (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8),
        ):
            self.cpu.reg_write(register, value)
        self.cpu.emu_start(self.base + rva, end, count=10_000)
        assert self.cpu.reg_read(UC_X86_REG_RIP) == end
        return self.cpu.reg_read(UC_X86_REG_RAX)

    def check_clocks(self):
        obj = self.instance
        self.put("B", obj + 0x102D4, 1)
        self.put("2Q", obj + 0x102D8, 123, 456)
        self.put("Q", obj + 0x10330, 789)
        self.cpu.reg_write(UC_X86_REG_RSI, obj)
        self.cpu.reg_write(UC_X86_REG_XMM6, 0)
        self.call(0x3FD7F, stop=0x3FDA7)
        assert self.get("d", obj + 0x10288) == (QPC_FREQUENCY,)
        assert self.get("B", obj + 0x102D4) == (1,)
        assert self.get("Q", obj + 0x102D8) == (123,)
        assert self.cpu.reg_read(UC_X86_REG_RDI) == obj + 0x10288
        self.call(0x3FE74, stop=0x3FF4A)
        assert self.get("I", self.stages) == (1,)
        assert self.get("2Q", obj + 0x10290) == (2500, 1000 * QPC_COUNTER // QPC_FREQUENCY)
        assert self.get("B", obj + 0x102D4) == (0,)
        assert self.get("2Q", obj + 0x102D8) == (0, 0)
        assert self.get("Q", obj + 0x10330) == (0,)
        assert self.call(0x4228C0) == WALL_MICROS
        assert self.calls == [0x48D8B0, 0x48D8A8, 0x4A5DA0]

    def check_frame_and_input(self):
        obj = self.instance
        self.put("B", obj + 0x102D4, 1)
        self.put("Q", obj + 0x102D8, 123)
        self.put("Q", obj + 0x10330, 789)
        now = WALL_MICROS // 1000
        self.put("Q", self.frame + 0x50, now)
        for elapsed, result in ((10, now - 240), (250, now)):
            self.put("Q", obj + 0x78, now - elapsed)
            self.call(0x3E380, rcx=obj, rdx=self.frame, r8=1)
            assert self.get("Q", obj + 0x78) == (result,)
            assert self.get("Q", self.frame + 0x50) == (now,)
            assert self.get("B", obj + 0x102D4) == (1,)
            assert self.get("Q", obj + 0x102D8) == (123,)
            assert self.get("Q", obj + 0x10330) == (789,)
        before = self.cpu.mem_read(obj, OBJECT_SIZE)
        for broadcast, slot, target, returns_false in (
            (0xE8509, 0x98, 0x49170, True),
            (0xE85F4, 0x90, 0x49160, True),
            (0xE87A7, 0x70, 0x49120, True),
            (0xE888F, 0x78, 0x49130, True),
            (0xE8A5D, 0x80, 0x49140, False),
            (0xE8B22, 0x88, 0x49150, False),
        ):
            call = bytes((0xFF, 0x50, slot)) if slot < 0x80 else struct.pack("<BBI", 0xFF, 0x90, slot)
            assert self.image.read(broadcast, len(call)) == call
            pointer, = self.image.unpack("Q", VTABLE + slot)
            assert pointer == self.base + target
            result = self.call(target, rcx=obj, rdx=1, r8=1)
            if returns_false:
                assert result == 0
            assert self.cpu.mem_read(obj, OBJECT_SIZE) == before

    def check_unlisted_activity_gate(self):
        table = 0x46ECA0
        event_slot = 0x38
        callback = 0xD0090
        assert self.image.unpack("Q", table + event_slot) == (self.base + callback,)
        assert self.image.read(0xD00BA, 5) == struct.pack("<Bi", 0xE8, 0xCFEC0 - 0xD00BF)
        modules = collect(self.image)
        assert len(modules) == 44
        assert all(module.table != table and module.slots[event_slot // 8] != callback for module in modules)

        config_slot = self.scratch + 0x1000
        config = self.scratch + 0x1100
        frame_refs = self.scratch + 0x2000
        player = self.scratch + 0x2100
        world = self.scratch + 0x2200
        settings = self.scratch + 0x2300
        consumer = self.scratch + 0x3000
        activity_time = self.instance + 0x10330
        self.put("Q", self.base + 0x465688, config_slot)
        self.put("Q", config_slot, config)
        self.put("3Q", frame_refs, world, player, settings)
        self.put("2Q", self.frame + 0x10, frame_refs, frame_refs + 8)
        self.put("Q", self.frame + 0x28, frame_refs + 16)
        self.put("B", self.frame + 0x64, 1)
        self.put("I", settings + 0x2C, 17)
        calls = []

        def stub_return(address, function):
            def call(cpu, *_):
                cpu.reg_write(UC_X86_REG_RAX, function(cpu.reg_read(UC_X86_REG_RCX)))

            self.cpu.mem_write(address, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, call, begin=address, end=address)

        def key_state(key):
            calls.append(key)
            return {FORWARD_KEY: case.forward_state, LEFT_BUTTON: case.left_state}[key]

        def convert_key(scan_code):
            assert scan_code == 17
            return FORWARD_KEY

        def holds_weapon(entity):
            assert entity == player
            calls.append("weapon")
            return case.weapon

        def check_recent_hit(module):
            assert module == consumer
            calls.append("recent hit")
            return case.recent_hit

        def read_activity(_, _access, address, size, *_rest):
            assert (address, size) == (activity_time, 8)
            calls.append("activity")

        key_state_stub = self.scratch + 0x430
        self.put("Q", self.base + 0x48D9B8, key_state_stub)
        stub_return(key_state_stub, key_state)
        stub_return(self.base + 0xE5D50, convert_key)
        stub_return(self.base + 0x58520, holds_weapon)
        stub_return(self.base + 0xCF900, check_recent_hit)
        self.cpu.hook_add(UC_HOOK_MEM_READ, read_activity, begin=activity_time, end=activity_time + 7)

        for case in ACTIVITY_GATE_CASES:
            calls.clear()
            self.put("B", config + 0x360, case.secondary_enabled)
            self.put("BB", config + 0x3E0, case.require_weapon, case.require_attack)
            self.put("I", config + 0x3E4, case.mode)
            self.put("B", consumer + 0xA98, case.latched)
            self.put("Q", self.frame + 0x50, case.now)
            self.put("Q", activity_time, (case.now + case.activity_offset) & 0xFFFFFFFFFFFFFFFF)
            result = self.call(0xCFEC0, rcx=consumer, rdx=self.frame) & 0xFF
            assert result == case.accepted, (case.name, result, case.accepted)
            assert tuple(calls) == case.calls, (case.name, calls, case.calls)
            assert self.get("B", consumer + 0xA98) == (case.latched or case.recent_hit,), case.name


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    for path in parser.parse_args().images:
        image = Image(path)
        instance, = image.unpack("Q", OBJECT_SLOT)
        assert list(object_references(image, instance)) == [(OBJECT_SLOT, 0)]
        replay = Replay(image, instance)
        begin, end, capacity = image.unpack("3Q", 0x49EC98)
        assert end - begin == 44 * 8 and end == capacity
        assert end <= replay.base or begin >= replay.base + len(image.data)
        replay.check_clocks()
        replay.check_frame_and_input()
        replay.check_unlisted_activity_gate()
        print(f"{path.parent.name}: module object boundary, clock destinations and input slots verified, "
              f"{len(ACTIVITY_GATE_CASES)} additional activity gate cases passed")


if __name__ == "__main__":
    main()
