"""Compare the timed window messages and hotbar events with both memory images."""

import argparse
import sys
from pathlib import Path
import random
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX,
                              UC_X86_REG_RDX, UC_X86_REG_RSP)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.shared.scheduled_bindings_sample import ScheduledBindingsSample


class WindowSample(ScheduledBindingsSample):
    inventory = ScheduledBindingsSample.player + 0x100
    inventory_bridge = inventory + 0x500

    def __init__(self, image):
        super().__init__(image)
        for address in (0xE6765, 0xE7D48):
            self.cpu.hook_add(UC_HOOK_CODE, self.clock, begin=address, end=address)

        message_callback = self.base + 0x35100
        select_callback = self.base + 0x35110
        self.put("Q", 0x4A4EC8, message_callback)
        self.put("Q", 0x48D990, message_callback)
        self.stub(message_callback, self.message)
        self.put("Q", self.inventory, self.inventory_bridge)
        self.put("Q", self.inventory_bridge, self.vtable + 0x380)
        self.put("Q", self.vtable + 0x3E0, select_callback)
        self.stub(select_callback, self.select_hotbar)

    def clock(self, *_):
        super().clock()
        self.micros += self.stride
        self.clock_reads += 1

    def cursor_position(self, *_):
        self.put("2i", self.reg(UC_X86_REG_RCX), self.cursor_x, self.cursor_y)
        self.set(UC_X86_REG_RAX, 1)

    def message(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.base + 0x35100 and self.reg(UC_X86_REG_RDX) == 1
        message = self.reg(UC_X86_REG_R8)
        wparam = self.reg(UC_X86_REG_R9)
        lparam, = self.get("Q", self.reg(UC_X86_REG_RSP) + 0x28)
        self.events.extend(("message", str(message), str(wparam), str(lparam)))

    def select_hotbar(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.inventory_bridge
        self.selected = self.reg(UC_X86_REG_R8)
        self.events.extend(("selected", str(self.selected), str(self.selectable)))
        self.set(UC_X86_REG_RAX, self.selectable)

    def window_events(self):
        begin, end = self.get("2Q", self.scheduler + 0x18)
        return [self.get("QiBB2xi", address) for address in range(begin, end, 24)]

    def enqueue(self, micros, delay, key, pressed, source):
        self.put("i", self.stack + 0x28, source)
        before = self.window_events()
        self.call(0xE6740, self.scheduler, key, pressed, delay)
        millis = micros // 1000 if micros >= 0 else -(-micros // 1000)
        assert self.window_events() == before + [((millis + delay) & self.mask, key, pressed, 0, source)]

    def step(self, operation, micros, *values):
        self.events = []
        self.clock_reads = 0
        self.micros = micros
        if operation == "enqueue":
            self.stride = 0
            self.enqueue(micros, *values)
            assert self.clock_reads == 1
        elif operation == "batch":
            count, *entries = values
            assert len(entries) == 4 * count
            self.stride = 0
            for index in range(0, len(entries), 4):
                self.enqueue(micros, *entries[index:index + 4])
            assert self.clock_reads == count
        else:
            self.stride, self.gates, self.cursor_x, self.cursor_y, self.selectable = values
            self.selected = None
            for index, address in enumerate((self.window, self.player, self.settings)):
                self.put("Q", self.context + 0x200 + index * 8, address if self.gates & (2 << index) else 0)
            for index, offset in enumerate((0x64, 0x67, 0x68)):
                self.put("B", self.context + offset, bool(self.gates & (16 << index)))
            self.call(0xE6EE0, self.context)
            if self.selected is not None:
                assert self.get("i", self.inventory + 0x478) == (self.selected,)
            self.events.extend(("clock", str(self.clock_reads)))
        self.events.extend(("pending", str(int(bool(self.window_events())))))
        return " ".join(self.events)


def events():
    def dispatch(millis, gates=31, stride=0, cursor=(-5, -10), selectable=1):
        return "dispatch", millis * 1000, stride, gates, *cursor, selectable

    # Two click pairs followed by the original hotbar digit.
    for pressed, delay in ((1, 0), (0, 1), (1, 20), (0, 21)):
        yield "enqueue", 100_999, delay, 2, pressed, 1
    yield "enqueue", 100_999, 121, 0x37, 1, 1
    yield dispatch(100)
    yield dispatch(119, 47)
    yield dispatch(121, 79, cursor=(65537, 32768))
    yield dispatch(221, 47)
    yield dispatch(270)
    yield dispatch(271)

    # All four mode-0 mouse branches, with the wheel independent of the cursor.
    for millis, pressed, cursor in ((275, 1, (320, -240)), (276, 0, (-70000, 65537))):
        for key in (1, 2, 4, -2):
            yield "enqueue", millis * 1000, 0, key, pressed, 1
        yield dispatch(millis, cursor=cursor)

    # Digit release follows the same decision path. A failed slot write consumes it.
    yield "enqueue", 300_000, 0, 0x31, 0, -1
    yield "enqueue", 300_000, 0, 0x39, 1, 3
    yield dispatch(300, selectable=0)
    yield dispatch(350)

    # Keep future originals ordered ahead of retries. Retry uses a fresh clock read.
    yield "enqueue", 400_000, 57, 0x39, 1, 1
    yield "enqueue", 400_000, 0, 0x33, 1, 1
    yield "enqueue", 400_000, 0, 2, 1, 1
    yield "enqueue", 400_000, 6, 2, 0, 1
    yield dispatch(400, 47, stride=2000)
    yield dispatch(455, 79)
    yield dispatch(457, 79)
    yield dispatch(508, 47)
    yield dispatch(509, 47)

    # Append the full bucket action group behind an existing entry.
    yield "enqueue", 550_000, 0, 0x32, 1, 1
    yield "batch", 550_000, 5, 0, 2, 1, 1, 1, 2, 0, 1, 8, 2, 1, 1, 9, 2, 0, 1, 15, 0x38, 1, 1
    yield dispatch(550)
    yield dispatch(559)
    yield dispatch(565)
    yield "batch", 566_000, 0

    # Missing prerequisites clear all entries, including future ones.
    for gates in (15, 30, 29, 27, 23):
        yield "enqueue", 600_000, 0, 2, 1, 1
        yield "enqueue", 600_000, 20, 0x32, 1, 1
        yield dispatch(600, gates)
        yield dispatch(625)

    # Alternate pending and due deadlines, repeated keys and mixed dispatch gates.
    rng = random.Random(0xE6740)
    now = 700_000
    for _ in range(160):
        if rng.randrange(4) < 3:
            yield "enqueue", now, rng.randrange(40), rng.choice((2, 0x31, 0x35, 0x39)), rng.randrange(2), rng.randrange(5)
        else:
            yield ("dispatch", now, rng.randrange(300), rng.choice((31, 47, 79, 127)),
                   rng.randrange(-90000, 90000), rng.randrange(-90000, 90000), rng.randrange(2))
        now += rng.randrange(3000)
    yield dispatch(now // 1000 + 200)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    commands = tuple(events())
    trace = "".join(" ".join(map(str, command)) + "\n" for command in commands)
    result = subprocess.run([str(args.native.resolve())], input=trace, text=True, capture_output=True, check=True)
    native = [line.strip() for line in result.stdout.splitlines()]
    assert len(native) == len(commands)
    for path in args.images:
        sample = WindowSample(path.read_bytes())
        for index, (command, expected) in enumerate(zip(commands, native)):
            observed = sample.step(*command)
            assert observed == expected, (path.parent, index, command, observed, expected)
        print(f"{path.parent.name}: {len(native)} window event checkpoints")


if __name__ == "__main__":
    main()
