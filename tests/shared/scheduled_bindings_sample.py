"""Compare the delayed binding queue with the two captured dispatchers."""

import argparse
import sys
from pathlib import Path
import random
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
    UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


class ScheduledBindingsSample(Sample):
    scheduler = Sample.heap
    settings = scheduler + 0x100
    bridge = settings + 0x600
    player = bridge + 0x100
    allocation = 0x2200000
    allocation_size = 0x200000
    mask = (1 << 64) - 1

    def __init__(self, image):
        super().__init__(image)
        self.cpu.mem_map(self.allocation, self.allocation_size)
        self.next_alloc = self.allocation
        self.codes = {}
        self.now = 0
        self.clock_stride = None
        self.put("Q", 0x4A4EA0, self.scheduler)
        self.put("Q", 0x465678, 0x49EC93)
        self.put("Q", self.settings, self.bridge)
        self.put("Q", self.bridge, self.vtable + 0x100)
        self.put("Q", self.player + 0x28, self.player + 0x100)
        for index, offset in enumerate((0x10, 0x18, 0x28)):
            self.put("Q", self.context + offset, self.context + 0x200 + index * 8)
        for address, callback in (
            (0xE81C0, self.window_handle),
            (0x4226E0, lambda *_: None),
            (0x4643D0, self.copy),
            (0x4643E0, self.fill),
        ):
            self.stub(address, callback)
        callbacks = (
            (0x48D9D0, self.cursor_position),
            (0x48DA40, self.send_input),
            (self.vtable + 0x150, self.scan_code),
            (self.vtable + 0x158, self.set_binding),
            (self.vtable + 0x170, self.capability),
        )
        for index, (slot, callback) in enumerate(callbacks):
            entry = self.base + 0x35000 + index * 16
            self.put("Q", slot, entry)
            self.stub(entry, callback)
        for address in (0xE6B8D, 0xE6D4D, 0xE7EE8):
            self.cpu.hook_add(UC_HOOK_CODE, self.clock, begin=address, end=address)

    def allocate(self, *_):
        size = self.reg(UC_X86_REG_RCX)
        address = self.next_alloc
        self.next_alloc += (size + 15) & ~15
        assert self.next_alloc <= self.allocation + self.allocation_size
        self.cpu.mem_write(address, bytes(size))
        self.set(UC_X86_REG_RAX, address)

    def fill(self, *_):
        destination = self.reg(UC_X86_REG_RCX)
        value = self.reg(UC_X86_REG_RDX) & 255
        size = self.reg(UC_X86_REG_R8)
        self.cpu.mem_write(destination, bytes([value]) * size)
        self.set(UC_X86_REG_RAX, destination)

    def copy(self, *_):
        destination = self.reg(UC_X86_REG_RCX)
        source = self.reg(UC_X86_REG_RDX)
        size = self.reg(UC_X86_REG_R8)
        self.cpu.mem_write(destination, bytes(self.cpu.mem_read(source, size)))
        self.set(UC_X86_REG_RAX, destination)

    def clock(self, *_):
        self.set(UC_X86_REG_RAX, self.micros & self.mask)
        if self.clock_stride is not None:
            millis = self.micros // 1000 if self.micros >= 0 else -(-self.micros // 1000)
            self.events.extend(("clock", str(millis)))
            self.micros += self.clock_stride

    def window_handle(self, *_):
        self.set(UC_X86_REG_RAX, 1 if self.gates & 1 else 0)

    def cursor_position(self, *_):
        self.put("2i", self.reg(UC_X86_REG_RCX), 0, 0)
        self.set(UC_X86_REG_RAX, 1)

    def capability(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.bridge
        self.set(UC_X86_REG_RAX, self.capable)

    def slot(self):
        return struct.unpack("<i", struct.pack("<I", self.reg(UC_X86_REG_R8) & 0xFFFFFFFF))[0]

    def scan_code(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.bridge
        self.set(UC_X86_REG_RAX, self.codes.get(self.slot(), 0) & 0xFFFFFFFF)

    def set_binding(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.bridge
        self.events.extend(("direct", str(self.slot()), str(self.reg(UC_X86_REG_R9) & 0xFF)))

    def send_input(self, *_):
        count = self.reg(UC_X86_REG_RCX)
        begin = self.reg(UC_X86_REG_RDX)
        size = self.reg(UC_X86_REG_R8)
        assert count > 0 and size == 40
        self.events.extend(("scan", str(count)))
        for offset in range(0, count * size, size):
            entry = begin + offset
            kind, = self.get("I", entry)
            key, scan, flags, time, extra = self.get("HHII4xQ", entry + 8)
            assert kind == 1 and key == 0 and time == 0 and extra == 0 and flags in (8, 10)
            self.events.extend((str(scan), str(int(flags == 8))))
        self.set(UC_X86_REG_RAX, count)

    def call(self, entry, rcx=0, rdx=0, r8=0, r9=0):
        self.cpu.mem_write(self.stack - 0x1000, bytes(0x1000))
        self.put("Q", self.stack, self.exit)
        for register, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, rcx),
                                (UC_X86_REG_RDX, rdx), (UC_X86_REG_R8, r8), (UC_X86_REG_R9, r9)):
            self.set(register, value)
        self.cpu.emu_start(entry, self.exit, count=1000000)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def entries(self):
        begin, end = self.get("2Q", self.scheduler)
        return [self.get("QiBB", address) for address in range(begin, end, 16)]

    def step(self, operation, *values):
        if operation == "code":
            slot, code = values
            self.codes[slot] = code
            return None
        self.events = []
        self.micros = values[0]
        self.clock_stride = values[4] if operation == "dispatch_clock" else None
        if operation == "enqueue":
            _, delay, slot, pressed, mode = values
            before = self.entries()
            self.call(0xE6D30 if mode else 0xE6B70, self.scheduler, slot & 0xFFFFFFFF, pressed, delay)
            millis = self.micros // 1000 if self.micros >= 0 else -(-self.micros // 1000)
            assert self.entries() == before + [((millis + delay) & self.mask, slot, pressed, mode)]
        else:
            _, self.gates, direct, self.capable = values[:4]
            for index, address in enumerate((self.window, self.player, self.settings)):
                self.put("Q", self.context + 0x200 + index * 8, address if self.gates & (2 << index) else 0)
            for index, offset in enumerate((0x64, 0x67, 0x68)):
                self.put("B", self.context + offset, bool(self.gates & (16 << index)))
            self.put("B", 0x49EC93, direct)
            self.cpu.mem_write(self.settings + 0x24, b"\xff" * 0x200)
            self.call(0xE6EE0, self.context)
        self.events.extend(("pending", str(int(bool(self.entries())))))
        return " ".join(self.events)


def events():
    yield from (("code", 1, 28), ("code", 2, 0), ("code", 3, 65), ("code", 127, 65536),
                ("code", 128, 74565), ("code", -1, -5))
    # A future entry before earlier deadlines, two modes, and a duplicate slot.
    yield from (("enqueue", 100_999, 20, 1, 0, 0), ("enqueue", 100_000, 5, 3, 1, 1),
                ("enqueue", 100_001, 5, 1, 1, 0), ("enqueue", 100_999, 5, 2, 0, 1),
                ("enqueue", 100_000, 5, 128, 0, 1), ("enqueue", 100_000, 5, -1, 1, 1),
                ("enqueue", 100_000, 5, 127, 0, 1), ("enqueue", 100_000, 5, 3, 0, 0),
                ("dispatch", 104_999, 31, 1, 1), ("dispatch", 105_000, 31, 1, 1),
                ("dispatch", 119_999, 31, 1, 1), ("code", 1, 32), ("dispatch", 120_000, 31, 0, 1))
    # Independently test missing prerequisites and the alternate interaction flags.
    for gates in (15, 30, 29, 27, 23, 47, 79):
        yield from (("enqueue", 200_123, 0, 1, 1, 0), ("enqueue", 200_123, 40, 3, 0, 1),
                    ("dispatch", 200_999, gates, 1, 0), ("dispatch", 240_000, 31, 1, 1))
    # Signed clock truncation and wrapped unsigned deadlines.
    yield from (("enqueue", -999, 0, 1, 1, 0), ("enqueue", -1001, 0, 3, 0, 1),
                ("dispatch", 0, 31, 1, 1), ("dispatch", -1000, 31, 1, 1))
    randomizer = random.Random(0xE6B70)
    now = 300_000
    for _ in range(140):
        if randomizer.randrange(4) < 3:
            yield ("enqueue", now, randomizer.randrange(24), randomizer.choice((-1, 1, 2, 3, 127, 128, 255)),
                   randomizer.randrange(2), randomizer.randrange(2))
        else:
            yield ("dispatch", now, randomizer.choice((31, 47, 79, 127)),
                   randomizer.randrange(2), randomizer.randrange(2))
        now += randomizer.randrange(1000)
    yield ("dispatch", now + 30_000, 127, 1, 1)

    # Equal deadlines can straddle the clock boundary. Extract the whole due batch
    # before touching any bindings, then submit scans in their original order.
    yield "code", 1, 28
    yield from (("enqueue", 500_000, 1, 1, 1, 0), ("enqueue", 500_000, 1, 3, 0, 1),
                ("enqueue", 500_000, 1, 1, 1, 1), ("enqueue", 500_000, 1, 3, 1, 0),
                ("dispatch_clock", 500_000, 31, 1, 1, 1000),
                ("dispatch_clock", 501_000, 31, 1, 1, 1000),
                ("dispatch_clock", 502_000, 31, 1, 1, 1000),
                ("enqueue", 503_000, 0, 1, 0, 0),
                ("dispatch_clock", 503_000, 15, 1, 1, 1000))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    commands = tuple(events())
    trace = "".join(" ".join(map(str, command)) + "\n" for command in commands)
    result = subprocess.run([str(args.native.resolve())], input=trace, text=True, capture_output=True, check=True)
    native = iter(result.stdout.splitlines())
    expected = {index: next(native).strip() for index, command in enumerate(commands) if command[0] != "code"}
    assert next(native, None) is None
    for image in args.images:
        sample = ScheduledBindingsSample(image.read_bytes())
        for index, command in enumerate(commands):
            observed = sample.step(*command)
            assert observed == expected.get(index), (image.parent, index, command, observed, expected.get(index))
        print(f"{image.parent.name}: {len(expected)} delayed binding checkpoints")


if __name__ == "__main__":
    main()
