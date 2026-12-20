"""Compare the module #9 trigger and scheduled effects with both captured images."""

import argparse
import sys
from dataclasses import dataclass, replace
import math
from pathlib import Path
import struct
import subprocess

from unicorn.x86_const import UC_X86_REG_R8, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_XMM0

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.shared.scheduled_window_events_sample import WindowSample


def float_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


@dataclass(frozen=True)
class Frame:
    interactable: bool = True
    inventory: bool = True
    mode: int = 0
    key: int = 0x77
    threshold: int = 14
    delay: int = 0
    drop: bool = False
    selected: int = 7
    current: float = 12
    maximum: float = 20
    current_cached: bool = False
    maximum_cached: bool = False
    hotbar: tuple = (0, 0, 1, 0, 2, 1, 0, 0, 0)
    draws: tuple = (0.5, 0.25, 0.75, 0.5)

    def command(self):
        return ("frame", int(self.interactable), int(self.inventory), self.mode, self.key, self.threshold,
                self.delay, int(self.drop), self.selected, float_bits(self.current), float_bits(self.maximum),
                int(self.current_cached), int(self.maximum_cached),
                *self.hotbar, *self.draws)


class StewSample(WindowSample):
    module = WindowSample.heap + 0x4000
    items = WindowSample.heap + 0x5000
    draw_table = WindowSample.vtable + 0x600
    player_table = WindowSample.vtable + 0x700
    milliseconds = 100
    float_cache_empty = 0x7f7fffff

    def __init__(self, image, version):
        super().__init__(image)
        self.stew_id = 282 if version == 15 else 880
        self.put("Q", 0x465210, 0x49e208)
        self.put("i", 0x49e208, version)
        self.put("Q", self.module + 0x98, self.draw_table)
        self.put("Q", self.player, self.player + 0x40)
        self.put("Q", self.player + 0x40, self.player_table)
        self.put("3Q", self.context + 0x200, self.window, self.player, self.settings)
        callbacks = (
            (self.draw_table + 0x10, self.random_unit),
            (self.player_table + 0x60, self.get_inventory),
            (self.player_table + 0x1e0, self.maximum_health),
            (self.player_table + 0x1e8, self.current_health),
            (self.vtable + 0x3d8, self.selected_slot),
        )
        for index, (slot, method) in enumerate(callbacks):
            address = self.exit + 0x100 + 16 * index
            self.put("Q", slot, address)
            self.stub(address, method)
        self.stub(0x3ac80, self.stack_in_slot)
        self.call(0x5db30, self.module)

    def get_inventory(self, *_):
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.inventory if self.frame.inventory else 0, 0)

    def health(self, value, kind):
        self.reads.append(kind)
        self.set(UC_X86_REG_XMM0, float_bits(value))

    def current_health(self, *_):
        self.health(self.frame.current, "current")

    def maximum_health(self, *_):
        self.health(self.frame.maximum, "maximum")

    def selected_slot(self, *_):
        self.reads.append("selected")
        self.set(UC_X86_REG_RAX, self.frame.selected & 0xffffffff)

    def random_unit(self, *_):
        self.reads.append("draw")
        value, = struct.unpack("<Q", struct.pack("<d", next(self.draws)))
        self.set(UC_X86_REG_XMM0, value)

    def stack_in_slot(self, *_):
        # Keep the real 0x5d5c0/0x5d7e0 item ID checks and 0x52e30 weapon cache checks.
        index = self.reg(UC_X86_REG_R8)
        stack_type = self.frame.hotbar[index]
        output = self.reg(UC_X86_REG_RCX)
        if not stack_type:
            self.put("2Q", output, 0, 0)
            return
        stack = self.items + index * 0x100
        item = stack + 0x80
        self.put("2Q", output, stack, 0)
        self.put("Q", stack + 0x28, item)
        self.put("B", stack + 0x57, stack_type == 3)
        self.put("i", item + 0x24, self.stew_id if stack_type in (1, 3) else 1)
        self.put("B", item + 0x49, stack_type == 2)

    def run(self, command):
        self.micros = self.milliseconds * 1000
        self.clock_reads = self.stride = 0
        self.reads, self.events = [], []
        window_end, = self.get("Q", self.scheduler + 0x18)
        logical_end, = self.get("Q", self.scheduler)
        self.put("Q", self.scheduler + 0x20, window_end)
        self.put("Q", self.scheduler + 8, logical_end)
        consumed = 0
        if isinstance(command, Frame):
            self.frame = command
            self.draws = iter(command.draws)
            self.selectable = 1
            self.put("3iB3xi", self.config + 0x384, command.mode, command.key, command.threshold,
                     command.drop, command.delay)
            self.put("B", self.context + 0x64, command.interactable)
            self.put("2Q", self.player + 0x28, 0, 0)
            self.put("2I", self.player + 0xf8,
                     float_bits(command.maximum) if command.maximum_cached else self.float_cache_empty,
                     float_bits(command.current) if command.current_cached else self.float_cache_empty)
            self.put("i", self.inventory + 0x478, -1)
            self.call(0x5cc90, self.module, self.context)
        else:
            operation, *values = command
            if operation == "key":
                mode, binding, key, was_down, pressed = values
                self.put("2i", self.config + 0x384, mode, binding)
                self.call(0x5d780, self.module, key, was_down, pressed)
                consumed = self.reg(UC_X86_REG_RAX) & 255
            else:
                assert operation == "reset"
                self.call(0x5db30, self.module)

        armed, last_stew, saved = self.get("3i", self.module + 0xa80)
        health, = self.get("I", self.module + 0xa98)
        writes = [int(self.events[1])] if self.events else []
        reads = [self.reads.count(kind) for kind in ("selected", "current", "maximum", "draw")]
        windows = [(deadline - self.milliseconds, key, pressed, mode, source)
                   for deadline, key, pressed, mode, source in self.window_events()]
        bindings = [(deadline - self.milliseconds, slot, pressed, mode)
                    for deadline, slot, pressed, mode in self.entries()]
        values = [consumed, armed, saved, last_stew, health, *reads, len(writes), *writes, len(windows)]
        for entry in windows:
            values.extend(entry)
        values.append(len(bindings))
        for entry in bindings:
            values.extend(entry)
        return " ".join(map(str, values))


def cases():
    base = Frame()
    manual = replace(base, mode=1)
    on = ("key", 1, base.key, base.key, 0, 1)
    off = ("key", 1, base.key, base.key, 1, 0)
    repeat = ("key", 1, base.key, base.key, 1, 1)
    reset = ("reset",)
    empty = (0,) * 9
    soup_only = (0, 0, 1, 0, 0, 0, 0, 0, 0)

    yield base
    yield base  # Unchanged health cannot trigger again.
    yield replace(base, current=11, drop=True, delay=3)
    yield replace(base, current=14)  # Strict threshold.
    yield replace(base, current=12, maximum=12)
    yield replace(base, current=10, selected=9)
    yield replace(base, interactable=False)
    yield base

    yield reset
    yield ("key", 0, base.key, base.key, 0, 1)
    yield ("key", 1, base.key, base.key + 1, 0, 1)
    yield manual
    yield on
    yield repeat
    yield manual
    yield on
    yield off
    yield manual
    yield on
    yield replace(manual, inventory=False)
    yield replace(manual, current=14)
    yield replace(manual, hotbar=empty)
    yield replace(manual, threshold=20, current=20, selected=2)
    yield manual
    yield on
    yield replace(manual, interactable=False)
    yield manual

    for draw in (0.0, 0.5, math.nextafter(1.0, 0.0), 1.0):
        yield reset
        yield replace(base, current=10, drop=True, delay=3, selected=6, hotbar=soup_only, draws=(draw,) * 4)
    yield reset
    yield replace(base, current=-3, maximum=math.nan, draws=(0.01,) * 4)
    yield replace(base, current=math.nan, maximum=24, threshold=25)
    yield reset
    yield replace(base, hotbar=(3, 2, 0, 0, 1, 2, 0, 0, 0))  # Empty cache suppresses slot 0.
    yield reset
    yield replace(base, hotbar=empty)
    yield replace(base, hotbar=soup_only)  # Pending automatic request survives an empty hotbar.

    yield reset
    negative = replace(base, threshold=-1, current=-2)
    yield negative  # A fresh negative current health becomes zero.
    yield replace(negative, current_cached=True)
    yield replace(negative, current_cached=True)  # Cached -2 is remembered for deduplication.

    yield reset
    nan_current = replace(base, current=math.nan)
    yield nan_current
    yield replace(nan_current, current_cached=True)
    yield replace(nan_current, current_cached=True)  # The unordered comparison allows another trigger.

    yield reset
    nan_maximum = replace(base, threshold=21, current=20, maximum=math.nan)
    yield nan_maximum
    yield replace(nan_maximum, maximum_cached=True)

    yield reset
    yield on
    yield replace(manual, current=math.nan)
    yield replace(manual, current=math.nan, current_cached=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    commands = tuple(cases())
    text = "".join(" ".join(map(str, command.command() if isinstance(command, Frame) else command)) + "\n"
                   for command in commands)
    native = subprocess.run([str(args.native.resolve())], input=text, capture_output=True, text=True, check=True)
    expected = native.stdout.splitlines()
    assert len(expected) == len(commands), native.stdout + native.stderr
    for path, version in zip(args.images, (15, 54)):
        sample = StewSample(path.read_bytes(), version)
        for index, (command, line) in enumerate(zip(commands, expected)):
            observed = sample.run(command)
            assert observed == line, (path.parent.name, index, command, observed, line)
        print(f"{path.parent.name}: {len(commands)} mushroom stew checkpoints")


if __name__ == "__main__":
    main()
