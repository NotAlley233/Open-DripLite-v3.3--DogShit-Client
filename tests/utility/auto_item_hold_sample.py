"""Compare the #8 held right button with both original images."""

import argparse
import sys
from dataclasses import dataclass, replace
import math
from pathlib import Path
import random
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R15, UC_X86_REG_RAX,
                              UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP,
                              UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0, UC_X86_REG_XMM1)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.utility.block_in_inventory_sample import InventorySample


def float_bits(kind, value):
    return int.from_bytes(struct.pack("<" + kind, value), "little")


def f32(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


@dataclass(frozen=True)
class Frame:
    window: bool = True
    enabled: bool = True
    inventory: bool = True
    weapon: bool = True
    offhand: int = 1214
    duration: int = 350
    current: int = 100
    last_attack: int = 100
    aim: bool = True
    coordinates: tuple = (0.0, 0.0, 0.0, -1.0)
    yaw: float = 0.0

    def line(self, version):
        eligible = self.inventory and self.weapon if version == 15 else self.offhand == 1214
        values = (int(self.window), int(self.inventory), int(self.enabled), self.duration, int(eligible), self.current,
                  self.last_attack, int(self.aim), *(float_bits("d", value) for value in self.coordinates),
                  float_bits("f", self.yaw))
        return "frame " + " ".join(map(str, values))


class HoldSample(InventorySample):
    target = InventorySample.base + 0x12000

    def __init__(self, image, version):
        super().__init__(image, version)
        self.install(self.player_bridge, 0x90, self.get_attacked_entity)
        self.install(self.player_bridge, 0xA0, self.get_attack_timestamp)
        self.install(self.player_bridge, 0x198, self.get_age)
        self.put("2Q", self.context + 0x118, self.config, 0)
        self.put("Q", self.context + 0x28, self.context + 0x118)
        self.put("Q", 0x48D9D0, self.base + 0x35000)
        self.put("Q", 0x48DA38, self.base + 0x35010)
        self.stub(self.base + 0x35000, self.cursor)
        self.stub(self.base + 0x35010, self.post)
        self.stub(0x42CC20, self.atan2)
        self.stub(0x42DBF0, self.fmod)
        for addr, name in ((0x5B710, "eligibility"), (0x5B9E8, "ages")):
            self.cpu.hook_add(UC_HOOK_CODE, lambda *_, name=name: self.record(name), begin=addr, end=addr)
        self.call(0x5CA30, self.module)

    def record(self, name):
        self.reads.append(name)

    def get_attacked_entity(self, *_):
        self.record("aim")
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.target if self.input.aim else 0, 0)

    def get_attack_timestamp(self, *_):
        self.set(UC_X86_REG_RAX, self.input.last_attack & 0xFFFFFFFF)

    def get_age(self, *_):
        self.set(UC_X86_REG_RAX, self.input.current & 0xFFFFFFFF)

    def cursor(self, *_):
        self.put("2i", self.reg(UC_X86_REG_RCX), -5, -10)
        self.set(UC_X86_REG_RAX, 1)

    def post(self, *_):
        assert self.reg(UC_X86_REG_RCX) == 1 and self.reg(UC_X86_REG_R8) == 2
        assert self.reg(UC_X86_REG_R9) == 0xFFF6FFFB
        message = self.reg(UC_X86_REG_RDX)
        assert message in (0x204, 0x205)
        self.posts.append(message - 0x203)
        self.set(UC_X86_REG_RAX, 0)

    def xmm(self, kind, register):
        size = struct.calcsize(kind)
        return struct.unpack("<" + kind, self.reg(register).to_bytes(16, "little")[:size])[0]

    def atan2(self, *_):
        value = math.atan2(self.xmm("d", UC_X86_REG_XMM0), self.xmm("d", UC_X86_REG_XMM1))
        self.set(UC_X86_REG_XMM0, float_bits("d", value))

    def fmod(self, *_):
        try:
            value = math.fmod(self.xmm("f", UC_X86_REG_XMM0), self.xmm("f", UC_X86_REG_XMM1))
        except ValueError:
            value = math.nan
        self.set(UC_X86_REG_XMM0, float_bits("f", value))

    def load_frame(self, frame):
        self.input = frame
        self.frame(frame.inventory, 0, 1, 0, 0, 0, 0, *(0,) * 9)
        main, = self.get("Q", self.inventory + 0x28)
        if main:
            item, = self.get("Q", main + 0x28)
            self.put("B", item + 0x4D, frame.weapon)
        self.offhand = self.stack_at(1, 0, frame.offhand)
        self.put("i", self.player + 0xD0, frame.current)
        self.put("i", self.player + 0xC8, frame.last_attack)
        px, pz, tx, tz = frame.coordinates
        self.put("3d", self.player + 0x140, px, 60.0, pz)
        self.put("3d", self.target + 0x140, tx, 60.0, tz)
        self.put("f", self.player + 0x108, 1.62)
        self.put("f", self.target + 0x108, 1.62)
        self.put("f", self.target + 0x11C, frame.yaw)
        self.put("B", self.config + 0x41C, frame.enabled)
        self.put("i", self.config + 0x420, frame.duration)

    def fragment(self, start, end):
        for register, value in ((UC_X86_REG_RSP, self.stack - 8), (UC_X86_REG_RSI, self.module),
                                (UC_X86_REG_RDI, self.context), (UC_X86_REG_RDX, self.context),
                                (UC_X86_REG_R15, self.config)):
            self.set(register, value)
        self.cpu.emu_start(start, end, count=30000)
        assert self.reg(UC_X86_REG_RIP) == end

    def step(self, operation, item):
        self.reads = []
        self.posts = []
        self.put("Q", 0x4A4EC0, item.window if operation == "frame" else item)
        before, = self.get("B", self.module + 0xAA0)
        if operation == "frame":
            self.load_frame(item)
            self.put("2Q", self.stack - 8 + 0x40, self.inventory if item.inventory else 0, 0)
            self.fragment(0x58FDF, 0x58FFF if item.inventory else 0x59362)
        elif operation == "loss":
            self.fragment(0x58C8A, 0x58EA4)
        elif operation == "interlock":
            self.fragment(0x58DEB, 0x58EA4)
        elif operation == "inventory":
            self.fragment(0x59036, 0x59362)
        elif operation == "reset":
            self.call(0x5CA30, self.module)
        else:
            raise ValueError(operation)
        held, = self.get("B", self.module + 0xAA0)
        age, = self.get("i", self.module + 0xA9C)
        intent = 0 if held == before else 1 if held else 2
        assert len(self.posts) <= 1
        return (intent, held, age, *(self.reads.count(name) for name in ("eligibility", "ages", "aim")),
                self.posts[0] if self.posts else 0)


def events():
    base = Frame()
    yield "reset", 1
    yield "frame", base
    yield "frame", replace(base, current=102, aim=False)
    yield "frame", replace(base, current=106, aim=False)
    yield "frame", replace(base, current=107, aim=False)
    yield "frame", replace(base, current=108, last_attack=107)
    yield "loss", 1
    yield "frame", replace(base, current=109, last_attack=107, aim=False)
    yield "frame", replace(base, current=110, last_attack=109, yaw=76)
    yield "frame", replace(base, current=111, last_attack=110, window=False)
    yield "frame", replace(base, current=112, last_attack=111, enabled=False)
    yield "frame", replace(base, current=113, last_attack=112)
    yield "interlock", 1
    yield "frame", replace(base, inventory=False)
    yield "inventory", 0
    yield "frame", replace(base, weapon=False)
    yield "frame", replace(base, offhand=1213)
    yield "frame", replace(base, offhand=0)
    yield "reset", 1

    for duration in (-2**31, -51, -50, -49, 0, 49, 50, 51, 99, 100, 101, 149, 150, 2**31 - 1):
        yield "frame", replace(base, duration=duration)
        yield "frame", replace(base, current=102, duration=duration, aim=False)
        yield "frame", replace(base, current=103, duration=duration, aim=False)
        yield "reset", 0

    for current, previous in ((101, 102), (0, -1), (-1, -1), (-2**31, 2**31 - 1), (2**31 - 1, -2**31)):
        yield "frame", replace(base, current=current, last_attack=previous)
        yield "frame", replace(base, current=7, last_attack=-10)
        yield "reset", 1

    yield "frame", replace(base, current=2**31 - 3, last_attack=2**31 - 3)
    yield "frame", replace(base, current=-2**31 + 3, last_attack=2**31 - 3, aim=False)
    yield "frame", replace(base, current=-2**31 + 4, last_attack=2**31 - 3, aim=False)

    edge = float_bits("f", 75)
    yaws = (75.0, *(struct.unpack("<f", value.to_bytes(4, "little"))[0] for value in (edge - 1, edge + 1)),
            180.0, -180.0, 285.0, -285.0, 435.0, -435.0, math.nan, math.inf, -math.inf)
    for yaw in (*yaws, *(-value for value in yaws)):
        yield "frame", replace(base, yaw=yaw)
        yield "reset", 1

    rng = random.Random(0x5BB00)
    for _ in range(100):
        px, pz, tx, tz = (rng.uniform(-8, 8) for _ in range(4))
        heading = f32(f32(math.atan2(pz - tz, px - tx) * 180 / math.pi) - 90)
        yaw = f32(heading + rng.choice((-435, -75, 75, 435)))
        bits = float_bits("f", yaw)
        adjusted, = struct.unpack("<f", (bits + rng.choice((-1, 0, 1))).to_bytes(4, "little"))
        yield "frame", replace(base, coordinates=(px, pz, tx, tz), yaw=adjusted)
    yield "frame", replace(base, coordinates=(math.nan, 1.0, 0.0, 0.0))
    yield "frame", replace(base, coordinates=(math.inf, math.inf, 0.0, 0.0), yaw=-45.0)
    yield "frame", replace(base, aim=False)
    yield "reset", 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    steps = tuple(events())
    for path in args.images:
        image = path.read_bytes()
        version, = struct.unpack_from("<i", image, 0x49E208)
        assert version in (15, 54)
        lines = [item.line(version) if operation == "frame" else f"{operation} {item}" for operation, item in steps]
        output = subprocess.run([str(args.native.resolve())], input="\n".join(lines) + "\n", text=True,
                                capture_output=True, check=True)
        native = [tuple(map(int, line.split())) for line in output.stdout.splitlines()]
        assert len(native) == len(steps)
        sample = HoldSample(image, version)
        for index, (step, expected) in enumerate(zip(steps, native)):
            observed = sample.step(*step)
            assert observed == expected, (path.parent, index, step, observed, expected)
        print(f"{path.parent.name}: {len(steps)} held-right-button checkpoints")


if __name__ == "__main__":
    main()
