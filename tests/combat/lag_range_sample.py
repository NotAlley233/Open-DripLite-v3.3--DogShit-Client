"""Compare module 17's stage, reset, and delay query with both memory images."""

import argparse
from pathlib import Path
import struct
import subprocess

from unicorn import UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, Uc
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

class WriteDelaySample:
    base = 0x2000000
    config = base + 0x1000
    module = base + 0x2000
    frame = base + 0x3000
    holder = base + 0x3200
    vector = base + 0x3400
    entries = base + 0x3600
    player = base + 0x4000
    attack_target = base + 0x4400
    actors = base + 0x4800
    bridge = base + 0x8000
    methods = base + 0x8200
    random_methods = base + 0x8600
    output = base + 0x8800
    permission = base + 0x8810
    stack = base + 0xb008
    exit = base + 0xc000

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.cpu.mem_map(0, (len(image) + 4095) & ~4095)
        self.cpu.mem_write(0, image)
        self.cpu.mem_map(self.base, 0xd000)
        self.reg = self.cpu.reg_read
        self.set = self.cpu.reg_write
        self.put("Q", self.base, self.config)
        self.put("Q", 0x465688, self.base)
        self.put("Q", 0x465678, self.permission)
        self.put("Q", self.module + 0xa8, self.random_methods)
        self.put("Q", self.random_methods + 0x10, self.exit + 0x100)
        self.put("Q", self.bridge, self.methods)
        self.put("Q", self.methods + 0x90, self.exit + 0x110)
        self.put("Q", self.methods + 0xc0, self.exit + 0x120)
        self.put("Q", self.frame + 0x10, self.holder)
        self.put("Q", self.frame + 0x18, self.holder + 8)
        self.put("Q", self.frame + 0x28, self.holder + 16)
        self.put("Q", self.frame + 0x38, self.vector)
        self.put("3Q", self.holder, self.holder, self.player, self.holder)
        self.put("2Q", self.player, self.bridge, self.player)
        self.put("B", self.config + 0x6a5, 1)
        self.stub(0x28940, self.is_excluded)
        self.stub(0x4228c0, self.read_clock)
        self.stub(0x523e0, lambda *_: self.set(UC_X86_REG_RAX, self.holds_weapon))
        self.stub(self.exit + 0x100, self.draw)
        self.stub(self.exit + 0x110, self.read_attack_target)
        self.stub(self.exit + 0x120, self.is_same_entity)

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def stub(self, address, callback):
        self.cpu.mem_write(address, b"\xc3")
        self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def read_clock(self, *_):
        self.clock_reads += 1
        self.set(UC_X86_REG_RAX, self.unix_microseconds)

    def draw(self, *_):
        sample = self.samples[self.stage_draws % 2]
        self.stage_draws += 1
        self.draws += 1
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", sample))[0])

    def read_attack_target(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.target_address, 0)

    def is_same_entity(self, *_):
        self.set(UC_X86_REG_RAX, int(self.reg(UC_X86_REG_RDX) == self.reg(UC_X86_REG_R8)))

    def is_excluded(self, *_):
        entry, = self.get("Q", self.reg(UC_X86_REG_RCX))
        self.set(UC_X86_REG_RAX, int(entry in self.excluded))

    def call(self, address, rdx):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_RDX, rdx)
        self.set(UC_X86_REG_R8, self.output)
        self.cpu.emu_start(address, self.exit, count=5000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def replay(self, operation):
        action, *args = operation
        choice = 0
        self.put("i", self.output, -123456)
        if action == "n":
            self.cpu.mem_write(self.module + 0xa90, bytes(0x30))
            self.put("2I", self.module + 0x8c, 0, 0)
            self.put("2I", self.module + 0xab8, *self.get("2I", 0x466cb0))
            self.draws = self.clock_reads = 0
        elif action == "r":
            self.call(0x9de70, 0)
        elif action == "q":
            allowed, delay, self.unix_microseconds = args
            self.put("B", self.permission, allowed)
            self.put("i", self.config + 0x1f0, delay)
            self.call(0x9dae0, 64)
            choice = self.reg(UC_X86_REG_RAX)
        else:
            (ready, weapon_required, self.holds_weapon, age, last_attack, self_hurt, has_target,
             target_hurt, timestamp, near, far, count, *players) = args
            self.put("B", self.frame + 0x64, ready)
            self.put("q", self.frame + 0x50, timestamp)
            self.put("B", self.config + 0x1ec, weapon_required)
            self.put("i", self.player + 0xc8, last_attack)
            self.put("i", self.player + 0xd0, age)
            self.put("i", self.player + 0xdc, self_hurt)
            self.put("i", self.attack_target + 0xdc, target_hurt)
            self.target_address = self.attack_target if has_target else 0
            self.samples = (near, far)
            self.stage_draws = 0
            self.excluded = set()
            self.put("2Q", self.vector, self.entries, self.entries + 16 * count)
            for index in range(count):
                entity_id, eligible, x, y, z = players[5 * index:5 * index + 5]
                entity = self.actors + index * 0x400
                self.put("2Q", entity, self.bridge, entity)
                self.put("i", entity + 0xe0, entity_id)
                self.put("3d", entity + 0x140, x, y, z)
                self.put("Q", self.entries + 16 * index, entity)
                if not eligible:
                    self.excluded.add(entity)
            self.call(0x9cef0, self.frame)
        result, = self.get("i", self.output)
        state = self.get("i4xqiB3xiB3xii2I", self.module + 0xa90)
        colors = self.get("2I", self.module + 0x8c)
        return (*state, *colors, self.draws, self.clock_reads, choice, result)


def stage(*players, ready=1, weapon_required=0, weapon=1, age=100, last_attack=30, self_hurt=0,
          attack_target=None, timestamp=1000, draws=(0, 0)):
    return ("s", ready, weapon_required, weapon, age, last_attack, self_hurt,
            int(attack_target is not None), attack_target or 0, timestamp, *draws, len(players),
            *(value for player in players for value in player))


def query(time=1000000, delay=200, allowed=1):
    return ("q", allowed, delay, time)


def operations():
    new = ("n",)
    reset = ("r",)
    close = (1, 1, 0, 8, 0)
    far = (2, 1, 0, 0, 12)
    excluded = (2, 0, 0, 0, 1)
    distant = (3, 1, 13, 0, 0)
    return [
        new, query(), stage(distant, excluded, close), query(delay=-7), stage(close),
        stage(close, self_hurt=8), query(), stage(close, self_hurt=9, draws=(0.5, 0.75)),
        query(allowed=0), stage(close), query(), query(), stage(close, ready=0), query(),
        query(), query(), query(), stage(close), query(), reset, query(),
        new, stage(far, close), query(999999), query(1001000), query(1250999),
        query(1999999), query(2000000), query(9990000), query(1750000, delay=-7),
        stage(excluded, timestamp=1999), query(),
        new, stage(far), stage(excluded, timestamp=2000), query(2000000),
        stage(excluded, timestamp=999), query(),
        new, stage((0, 1, 12, 0, 0), timestamp=-2), stage((0, 1, 1, 0, 0), timestamp=-1),
        query(-999, delay=1000), query(-1000, delay=1000), query(-2000, delay=1000),
        new, stage(close, weapon_required=1, weapon=0), query(),
        stage(close, weapon_required=1, draws=(-0.5, 1.5)), query(), query(), query(), query(),
        stage(close, weapon_required=1), query(), stage(close, weapon_required=1, weapon=0), query(),
        new, stage(close, age=100, last_attack=99, attack_target=0), query(),
        stage(close, age=100, last_attack=100, attack_target=0),
        stage(close, age=101, last_attack=100, attack_target=1),
        stage(close, age=102, last_attack=100, attack_target=2),
        stage(close, age=103, last_attack=102, attack_target=2),
        stage(close, age=-2147483648, last_attack=2147483647, attack_target=3),
        stage(close, age=103, last_attack=102, attack_target=-2), reset, query(),
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("legacy", type=Path)
    parser.add_argument("modern", type=Path)
    parser.add_argument("trace", type=Path)
    args = parser.parse_args()
    cases = operations()
    commands = "".join(" ".join(map(str, operation)) + "\n" for operation in cases)
    native = subprocess.run([args.trace.resolve()], input=commands, text=True, capture_output=True, check=True)
    actual = [tuple(map(int, line.split())) for line in native.stdout.splitlines()]
    assert len(actual) == len(cases)
    for image in (args.legacy, args.modern):
        sample = WriteDelaySample(image.read_bytes())
        for index, operation in enumerate(cases):
            expected = sample.replay(operation)
            assert actual[index] == expected, (image, index, operation, expected, actual[index])
        print(f"{image.parent.name}: {len(cases)} write-delay states matched")


if __name__ == "__main__":
    main()
