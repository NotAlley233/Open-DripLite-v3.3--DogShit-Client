"""Compare the module 7 phase 1 tracker with both original memory captures."""

import argparse
import sys
from dataclasses import dataclass, replace
import math
from pathlib import Path
import random
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSI, UC_X86_REG_RSP, UC_X86_REG_XMM0,
    UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


def float_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


@dataclass(frozen=True)
class Frame:
    valid: int = 1
    references: int = 7
    local_hurt: int = 0
    age: int = 115
    last_attack: int = 100
    velocity: float = 0.0
    nearest_hurt: int | None = 3

    def command(self):
        references = tuple(int(bool(self.references & (1 << index))) for index in range(3))
        return ("step", self.valid, *references, self.local_hurt, self.age, self.last_attack,
                float_bits(self.velocity), int(self.nearest_hurt is not None), self.nearest_hurt or 0)


class Module7Sample(Sample):
    module = Sample.heap
    local = module + 0x10400
    nearest = local + 0x400
    owner = nearest + 0x400
    holder = Sample.context + 0x100
    roster = Sample.context + 0x200
    records = Sample.context + 0x230
    stage = Sample.context + 0x280
    bridge = Sample.objects
    jni = bridge + 0x400
    jni_table = Sample.vtable
    reference_table = Sample.vtable + 0x400
    local_handle, nearest_handle = 1, 2

    def __init__(self, data, indirect):
        super().__init__(data)
        capture_base = self.get("Q", 0x465210)[0] - 0x49e208
        self.module_table = self.get("Q", 0x4678e0)[0] - capture_base + 0x10
        assert self.module_table == 0x468068
        for table, slots in (
            (self.module_table, {0x30: 0x58a50, 0x38: 0x55c20}),
            (0x470e30, {0xa0: 0xf2e60, 0xc0: 0xf2f10, 0x198: 0xf3db0, 0x1a0: 0xf3de0, 0x260: 0xf46a0}),
        ):
            for slot, entry in slots.items():
                assert self.get("Q", table + slot)[0] - capture_base == entry
                self.put("Q", table + slot, entry)
        self.put("2Q", self.bridge, 0x470e30, self.jni)
        self.put("Q", self.jni, self.jni_table)
        self.put("Q", self.jni + 0x18, self.jni)
        for slot in (0x1d8, 0x1e0, 0x290):
            self.put("Q", self.bridge + slot, slot)
        for slot, callback in (
            (self.jni_table + 0xc0, self.same_object),
            (self.jni_table + 0x320, self.read_int),
            (self.reference_table + 0x20, self.reference),
        ):
            self.put("Q", slot, self.exit + (slot - self.vtable))
            self.stub(self.exit + (slot - self.vtable), callback)
        for wrapper, handle in ((self.local, self.local_handle), (self.nearest, self.nearest_handle)):
            reference = wrapper + 0x210
            self.put("3Q8xB", wrapper, self.bridge, 0 if indirect else handle, reference, indirect)
            self.put("2Q", reference, self.reference_table, handle)
            self.put("f", wrapper + 0x11c, 0.0)
        self.put("3d", self.local + 0x140, 0.0, 0.0, 0.0)
        self.put("3d", self.nearest + 0x140, 0.0, 0.0, 8.0)
        for index, slot in enumerate((0x18, 0x10, 0x28)):
            self.put("Q", self.context + slot, self.holder + 8 * index)
        self.put("Q", self.context + 0x38, self.roster)
        self.put("4Q", self.records, self.local, 0, self.nearest, self.owner)
        self.put("i", self.stage, 1)
        self.stub(0xf46a0, self.read_velocity)
        self.stub(0x42cc20, lambda *_: self.binary_math(math.atan2))
        self.stub(0x42dbf0, lambda *_: self.binary_math(math.fmod, "f"))
        for address, callback in (
            (0xe8d90, self.select_target), (0x57140, self.verify_selection), (0x56fa0, self.verify_selection),
        ):
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=address, end=address)

    def args(self):
        return tuple(self.reg(register) for register in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))

    def same_object(self, *_):
        jni, left, right = self.args()
        assert jni == self.jni and left in (self.local_handle, self.nearest_handle) and right == self.local_handle
        self.set(UC_X86_REG_RAX, int(left == right))

    def read_int(self, *_):
        jni, handle, slot = self.args()
        assert jni == self.jni
        self.set(UC_X86_REG_RAX, self.fields[handle, slot] & 0xffffffff)

    def reference(self, *_):
        pointer, *_ = self.args()
        assert pointer in (self.local + 0x210, self.nearest + 0x210)
        self.set(UC_X86_REG_RAX, self.get("Q", pointer + 8)[0])

    def read_velocity(self, *_):
        assert self.args()[:2] == (self.bridge, self.local_handle)
        self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", self.frame.velocity))[0])

    def binary_math(self, function, fmt="d"):
        integer_fmt = {"d": "Q", "f": "I"}[fmt]
        mask = (1 << (8 * struct.calcsize(fmt))) - 1
        pair = tuple(struct.unpack("<" + fmt, struct.pack("<" + integer_fmt, self.reg(register) & mask))[0]
                     for register in (UC_X86_REG_XMM0, UC_X86_REG_XMM1))
        result, = struct.unpack("<" + integer_fmt, struct.pack("<" + fmt, function(*pair)))
        self.set(UC_X86_REG_XMM0, result)

    def select_target(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.context
        assert self.reg(UC_X86_REG_XMM2) & 0xffffffff == float_bits(45.0)
        assert self.reg(UC_X86_REG_XMM3) & 0xffffffff == float_bits(8.0)
        assert self.get("i", self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)[0]) == (2,)
        self.output = self.reg(UC_X86_REG_RCX)

    def verify_selection(self, *_):
        _, frame, output = self.args()
        selected = self.frame.references == 7 and self.frame.nearest_hurt is not None
        assert frame == self.context and output == self.output
        assert self.get("2Q", output) == ((self.nearest, self.owner) if selected else (0, 0))
        self.consumers += 1

    def call(self, address, rdx=0, r8=0):
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module),
                                (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8)):
            self.set(register, value)
        self.cpu.emu_start(address, self.exit, count=2000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def store(self, address, end):
        self.set(UC_X86_REG_RSI, self.module)
        self.cpu.emu_start(address, end, count=20)
        assert self.reg(UC_X86_REG_RIP) == end

    def prepare(self, frame, cold):
        self.frame = frame
        self.output = self.consumers = 0
        self.put("B", self.context + 0x64, frame.valid)
        for index, value in enumerate((self.local, 1, 1)):
            self.put("Q", self.holder + 8 * index, value if frame.references & (1 << index) else 0)
        self.put("2Q", self.roster, self.records, self.records + (0x10 if frame.nearest_hurt is None else 0x20))
        self.put("i", self.owner + 8, 0)
        self.fields = {
            (self.local_handle, 0x1d8): frame.local_hurt,
            (self.local_handle, 0x1e0): frame.age,
            (self.local_handle, 0x290): frame.last_attack,
            (self.nearest_handle, 0x1d8): frame.nearest_hurt,
        }
        for wrapper, offset, value in (
            (self.local, 0xc8, frame.last_attack), (self.local, 0xd0, frame.age),
            (self.local, 0xdc, frame.local_hurt), (self.nearest, 0xdc, frame.nearest_hurt),
        ):
            self.put("i", wrapper + offset, -1 if cold or value is None else value)
        self.put("I", self.local + 0x138, 0x7f7fffff if cold else float_bits(frame.velocity))

    def replay(self, operation, index):
        if isinstance(operation, Frame):
            self.prepare(operation, cold=bool(index % 2))
            self.call(self.get("Q", self.module_table + 0x38)[0], self.context, self.stage)
            assert self.consumers == 2 and self.get("i", self.owner + 8) == (0,)
        elif operation == "reset":
            self.put("4B", self.module + 0x10310, 0, 0, 0, 0)
            self.store(0x41250, 0x41287)
        elif operation == "deactivate":
            self.put("B", self.module + 0x10310, 1)
            self.call(self.get("Q", self.module_table + 0x30)[0])
            assert self.get("B", self.module + 0x10310) == (0,)
        elif operation == "clear_cycle_flags":
            self.store(0x56733, 0x5673c)
        elif operation == "clear_fall_wait":
            self.store(0x55e91, 0x55e98)
        else:
            raise ValueError(operation)
        return " ".join(map(str, self.get("Ii2B2xI", self.module + 0x10318)))


def cases():
    default = Frame()
    yield "constructor", "reset"
    yield "ready", default
    yield "detect hurt", replace(default, local_hurt=3, velocity=-2.0)
    yield "deactivate during hurt cycle", "deactivate"
    yield "remain waiting while rising", replace(default, velocity=0.1)
    yield "unordered velocity keeps waiting", replace(default, velocity=math.nan)
    yield "negative zero latches fall", replace(default, velocity=-0.0)
    yield "no candidate leaves attack baseline unset", replace(default, nearest_hurt=None)
    yield "establish attack baseline", default
    yield "changed attack at age difference 40", replace(default, age=141, last_attack=101)
    yield "changed attack at age difference 41", replace(default, age=142, last_attack=101)
    yield "cycle is ready on next call", default
    yield "unchanged attack never clears latch", replace(default, local_hurt=1)
    yield "negative velocity latches fall", replace(default, velocity=-0.1)
    yield "set baseline", default
    yield "same attack at age difference 41", replace(default, age=141)
    yield "phase 5 clears both flags", "clear_cycle_flags"
    yield "hurt re-arms after phase 5 clear", replace(default, local_hurt=1)
    yield "phase 5 clears only fall wait", "clear_fall_wait"
    yield "stale age equality", replace(default, age=140, nearest_hurt=3)
    yield "stale age overruns", replace(default, age=141, nearest_hurt=3)
    yield "wrapped difference 40", replace(default, age=-2147483629, last_attack=2147483627)
    yield "wrapped difference 41", replace(default, age=-2147483628, last_attack=2147483627)
    yield "negative age difference", replace(default, age=98, nearest_hurt=3)
    yield "target hurt below threshold", replace(default, nearest_hurt=2)
    yield "local hurt accepts recent target", replace(default, local_hurt=1)
    yield "missing interaction zeroes both outputs", replace(default, valid=0)
    for missing in (1, 2, 4):
        yield f"rearm before missing holder {missing}", replace(default, local_hurt=1)
        yield f"missing holder {missing}", replace(default, references=7 ^ missing)

    rng = random.Random(7)
    for index in range(192):
        yield f"generated frame {index}", Frame(
            valid=int(index % 29 != 0), references=7 if index % 31 else rng.randrange(7),
            local_hurt=rng.choice((-1, 0, 1, 5)), age=rng.choice((99, 115, 140, 141, 142)),
            last_attack=rng.choice((-1, 100, 101)), velocity=rng.choice((-1.0, 0.0, 0.3, math.nan)),
            nearest_hurt=rng.choice((None, -1, 0, 2, 3, 4, 10)),
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    parser.add_argument("--native", type=Path, required=True)
    args = parser.parse_args()
    operations = tuple(cases())
    commands = (operation.command() if isinstance(operation, Frame) else (operation,) for _, operation in operations)
    script = "\n".join(" ".join(map(str, command)) for command in commands) + "\n"
    native = subprocess.run([str(args.native.resolve())], input=script, check=True, text=True, capture_output=True)
    expected = native.stdout.splitlines()
    for image in args.images:
        data = image.read_bytes()
        for indirect in (False, True):
            sample = Module7Sample(data, indirect)
            for index, ((name, operation), result) in enumerate(zip(operations, expected, strict=True)):
                observed = sample.replay(operation, index + int(indirect))
                assert observed == result, (image, indirect, name, observed, result)
        print(f"{image}: {len(operations)} checkpoints with both reference forms")


if __name__ == "__main__":
    main()
