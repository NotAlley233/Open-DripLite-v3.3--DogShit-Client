"""Compare module #39 action routing with the two captured images."""

import argparse
import sys
import math
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RBX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_R14, UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP,
    UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


def bits(value, fmt="f"):
    return int.from_bytes(struct.pack("<" + fmt, value), "little")


def number(value, fmt="f"):
    return struct.unpack("<" + fmt, value.to_bytes(struct.calcsize(fmt), "little"))[0]


class ActionsSample(Sample):
    module = Sample.heap
    player = module + 0x1000
    settings = player + 0x400
    bridge = settings + 0x400
    slots = bridge + 0x100
    version = bridge + 0x600
    hit = bridge + 0x700
    angles = bridge + 0x800
    scheduler = bridge + 0x900
    queue = bridge + 0xA00
    alternate_view = bridge + 0xB00
    phase = bridge + 0xC00

    def __init__(self, image):
        super().__init__(image)
        self.now = 2500
        self.events = []
        self.hit_mode = 0
        self.discard = False
        self.put("Q", 0x465210, self.version)
        self.put("Q", 0x4A4EA0, self.scheduler)
        self.put("3Q", self.scheduler, self.queue, self.queue, self.queue + 0x100)
        self.put("Q", 0x466228, self.version + 8)
        self.put("B", self.version + 8, 1)
        self.put("2Q", self.context + 0x10, self.context + 0x200, self.context + 0x208)
        self.put("Q", self.context + 0x28, self.context + 0x210)
        self.put("3Q", self.context + 0x200, self.bridge, self.player, self.settings)
        self.put("B", self.context + 0x64, 1)
        self.put("Q", self.player, self.bridge)
        self.put("Q", self.settings, self.bridge)
        self.put("Q", self.bridge, self.slots)
        self.put("4f", self.module + 0xB50, 4.0, 5.0, 0.5, 1.0)
        self.put("5f", self.module + 0xB60, 0.0, 1.0, 0.0, 0.0, 0.0)
        self.put("4I", self.module + 0xB70, 123456789, 117, 0x02937BA4, 0x0063D771)
        self.put("3i", self.module + 0x98, -1, -1, -1)
        self.put("3i", self.module + 0xA4, -1, -1, -1)
        self.put("i", self.phase, 1)
        self.stub(0x6D5E0, lambda *_: self.set(UC_X86_REG_RAX, 1))
        self.stub(0x6DF40, lambda *_: None)
        self.stub(0x73F10, lambda *_: None)
        self.stub(0x73BE0, lambda *_: self.events.extend(("restore", self.reg(UC_X86_REG_RDX))))
        self.stub(0x6E770, self.override)
        self.stub(0x6F240, self.advance)
        self.stub(0x3E5F0, lambda *_: self.set(UC_X86_REG_RAX, self.alternate_view))
        # Let the Microsoft variadic math entry points use the fixture's libm.
        for address, function in ((0x42DBB0, math.cos), (0x42DC30, math.sin)):
            self.stub(address, lambda *_, f=function: self.float_result(f(number(self.reg(UC_X86_REG_XMM0) & 0xFFFFFFFF))))
        self.stub(0x42DBF0, self.remainder)
        self.stub(0x42CC20, self.atan2)
        for slot in (0x208, 0x210, 0x218, 0x220, 0x318, 0x320, 0x328, 0x330, 0x338, 0x340, 0x348, 0x350):
            self.bind(slot, lambda *_: self.float_result(0.0))
        self.bind(0x58, self.set_binding)
        self.bind(0x78, self.ray)
        self.bind(0x358, self.turn)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.set(UC_X86_REG_RIP, 0x6CF55), begin=0x6CDE9, end=0x6CDE9)
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.cpu.emu_stop(), begin=0x6E6B5, end=0x6E6B5)

    def bind(self, offset, callback):
        pointer = self.exit + 0x300 + offset
        # Angle setters have no independent state in the bridge fixture.
        self.put("Q", self.slots + offset, pointer)
        self.stub(pointer, callback)

    def advance(self, *_):
        self.discard = True
        self.put("3i", self.module + 0xA4, -1, -1, -1)

    def float_result(self, value):
        self.set(UC_X86_REG_XMM0, bits(value))

    def atan2(self, *_):
        y = number(self.reg(UC_X86_REG_XMM0) & 0xFFFFFFFFFFFFFFFF, "d")
        x = number(self.reg(UC_X86_REG_XMM1) & 0xFFFFFFFFFFFFFFFF, "d")
        self.set(UC_X86_REG_XMM0, bits(math.atan2(y, x), "d"))

    def remainder(self, *_):
        value = number(self.reg(UC_X86_REG_XMM0) & 0xFFFFFFFF)
        divisor = number(self.reg(UC_X86_REG_XMM1) & 0xFFFFFFFF)
        self.float_result(math.fmod(value, divisor))

    def set_binding(self, *_):
        self.events.extend(("key", self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_R9) & 1))

    def override(self, *_):
        if self.get("B", self.config + 0x512)[0]:
            for slot in (2, 4, 3, 5, 6):
                self.events.extend(("override", slot, int(self.reg(UC_X86_REG_R8) == 0)))

    def ray(self, *_):
        yaw = self.get("I", self.player + 0x11C)[0]
        pitch = self.get("I", self.player + 0x124)[0]
        distance = number(self.reg(UC_X86_REG_XMM3) & 0xFFFFFFFFFFFFFFFF, "d")
        partial = self.get("I", self.reg(UC_X86_REG_RSP) + 0x28)[0]
        self.events.extend(("ray", yaw, pitch, f"{distance:g}", partial))
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.hit if self.hit_mode else 0, 0)
        cell = list(self.get("3i", self.module + 0xA4))
        cell[0] += self.hit_mode == 2
        self.put("4i", self.hit + 0x38, *cell, 1)

    def turn(self, *_):
        self.events.extend(("turn", self.reg(UC_X86_REG_XMM2) & 0xFFFFFFFF, self.reg(UC_X86_REG_XMM3) & 0xFFFFFFFF))

    def call(self, address, rcx=0, rdx=0, r8=0, r9=0, fifth=0):
        self.put("Q", self.stack, self.exit)
        self.put("Q", self.stack + 0x28, fifth)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, rcx),
                                (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8), (UC_X86_REG_R9, r9)):
            self.set(register, value)
        self.cpu.emu_start(address, self.exit, count=20000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, hex(self.reg(UC_X86_REG_RIP))
        return self.reg(UC_X86_REG_RAX) & 1

    def stage_one(self, active, suppress):
        self.put("I", self.module + 0x94, 2 if active else 0)
        self.put("B", self.config + 0x512, suppress)
        self.call(0x6CBC0, self.module, self.context, self.phase)

    def frame(self, modern, yaw, pitch, elapsed):
        self.put("i", self.version, 54 if modern else 15)
        self.put("4f", self.player + 0x11C, yaw, yaw, pitch, pitch)
        self.put("d", self.context + 0x70, elapsed)

    def step(self, event):
        self.events.clear()
        operation, *values = event
        if operation == "sensitivity":
            self.put("f", self.settings + 0x2A4, values[0])
            self.stage_one(self.get("B", self.module + 0x164)[0], 0)
        elif operation == "speed":
            self.put("I", self.module + 0x94, 2)
            self.put("f", self.config + 0x514, values[0])
            self.put("3i", self.module + 0xA4, -1, -1, -1)
            self.call(0x6D080, self.module, self.context)
        elif operation == "begin":
            self.put("2d", self.module + 0xD8, 0.0, 0.0)
            self.put("B", self.module + 0x165, 0)
        elif operation == "movement":
            self.stage_one(*values)
        elif operation == "reset":
            self.call(0x6CF80, self.module, self.context)
        elif operation == "center":
            x, z, yaw, mask = values
            self.put("7B", self.settings + 0x224, *((mask >> i) & 1 for i in range(7)))
            self.put("3d", self.angles, x, 0.0, z)
            self.put("3i", self.angles + 0x20, 0, 0, 0)
            self.put("B", self.module + 0x163, 0)
            self.set(UC_X86_REG_XMM2, bits(yaw))
            self.call(0x6EA00, self.module, self.context, 0, self.angles, self.angles + 0x20)
            self.events.extend(("center", self.get("B", self.module + 0x163)[0]))
        elif operation == "use":
            self.set(UC_X86_REG_RSP, self.stack - 8)
            self.set(UC_X86_REG_RSI, self.module)
            self.set(UC_X86_REG_RBX, self.context)
            self.set(UC_X86_REG_R14, self.module + 0xA4)
            self.cpu.emu_start(0x6E66A, self.exit, count=20000)
            end, = self.get("Q", self.scheduler + 8)
            deadline, slot, down, mode = self.get("QIBB", end - 16)
            assert slot == 1 and down == 0 and mode == 0
            self.events.extend(("release", deadline - self.now))
        elif operation == "turn":
            self.frame(*values[:4])
            self.put("2d", self.angles, *values[4:])
            result = self.call(0x6FCC0, self.module, self.context, self.angles)
            self.events.extend(("step", result))
        elif operation == "aim":
            self.frame(*values[:4])
            pending, self.hit_mode, partial, eye = values[4:8]
            self.put("B", self.module + 0x110, pending)
            self.put("f", self.context + 0x58, partial)
            self.put("f", self.player + 0x108, eye)
            self.put("3d", self.player + 0x158, *values[8:11])
            self.put("3d", self.player + 0x140, *values[11:14])
            self.put("3d", self.player + 0x170, *(float.fromhex("0x1.fffffffffffffp+1023"),) * 3)
            self.put("3i", self.module + 0xA4, *values[14:17])
            self.put("3d", self.module + 0xF0, *values[17:20])
            self.put("I", self.module + 0x94, 2)
            self.put("I", self.module + 0xB9C, 0)
            self.discard = False
            self.call(0x6D080, self.module, self.context)
            result = 2 if self.discard else int(self.get("I", self.module + 0xB9C)[0] != 3)
            self.events.extend(("step", result))
        return " ".join(map(str, self.events + ["end"]))


def events():
    yield ("sensitivity", 0.5)
    yield ("speed", 5.0)
    yield ("begin",)
    yield from (("movement", 1, 1), ("movement", 1, 1), ("movement", 0, 1),
                ("movement", 1, 0), ("movement", 0, 0), ("movement", 1, 1))
    yield from (("center", 0.5, 0.5, 0, 0), ("center", 0.5, 0.5, 0, 127),
                ("center", 0.5, 2.0, 0, 127), ("center", 0.5, 0.5, 0, 0))
    for yaw in (0, 45, 90, 173, -31):
        for x, z in ((-0.5, 0.7), (0.4, 5.0), (1, 1), (2, 0.6), (0.55, -1.0)):
            for mask in (0, 127, 22, 84):
                yield ("center", x, z, yaw, mask)
    yield from (("use",), ("reset",), ("reset",), ("use",), ("begin",), ("reset",))
    for modern in (0, 1):
        for sensitivity in (0.5, 0.8, 0.01):
            yield ("sensitivity", sensitivity)
            for speed in (5.0, 20.0, 2.0):
                yield ("speed", speed)
                yield ("begin",)
                for yaw, pitch, target_yaw, target_pitch in ((0, 0, 180, 0), (0, 0, -180, 2),
                        (181, 2, -180, 0), (-179, -3, 180, 0), (0, 0, 1.5, -1.5), (2, 4, 2, 4)):
                    for elapsed in (0.0, 0.0001, 0.01, 0.047, 0.3):
                        yield ("turn", modern, yaw, pitch, elapsed, target_yaw, target_pitch)
        for pending in (0, 1):
            for hit in (0, 1, 2):
                for elapsed in (0.0, 0.02):
                    yield ("aim", modern, 10, 8, elapsed, pending, hit, 0.35, 1.62,
                           1.0, 70.0, 2.0, 1.5, 70.25, 2.5, 1, 69, 1, 0.5, 0.2, 0.7)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    operations = list(events())
    stream = "".join(" ".join(map(str, action)) + "\n" for action in operations)
    native = subprocess.run([str(args.native.resolve())], input=stream, text=True, check=True,
                            capture_output=True).stdout.splitlines()
    assert len(native) == len(operations)
    for image in args.images:
        sample = ActionsSample(image.read_bytes())
        for index, (event, expected) in enumerate(zip(operations, native)):
            original = sample.step(event)
            assert original == expected, (image, index, event, original, expected)
        print(f"{image.parent.name}: {len(operations)} action checkpoints")


if __name__ == "__main__":
    main()
