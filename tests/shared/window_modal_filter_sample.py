"""Replay the original window filter for hotbar mode 4 and cursor mode 3."""

import argparse
import sys
from pathlib import Path
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX
from unicorn.x86_const import UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


class WindowSample(Sample):
    key_table = 0x49e230

    def __init__(self, data):
        super().__init__(data)
        capture_base, = self.get("Q", 0x465210)
        capture_base -= 0x49e208
        pointer, = self.get("Q", 0x465678)
        assert self.get("B", pointer - capture_base) == (0,)
        for address, value in ((0x465678, 0), (0x466230, 1), (0x4708a0, 0), (0x4708a8, 0)):
            pointer = self.context + 0x500 + (address & 0xff)
            self.put("Q", address, pointer)
            self.put("Q", pointer, value)
        self.now = 0
        self.cpu.hook_add(UC_HOOK_CODE, self.forward, begin=0xe8722, end=0xe8722)

    def forward(self, *_):
        self.forwarded = True
        self.set(UC_X86_REG_RIP, self.exit)

    def call(self, entry, this, second=0, third=0, fourth=0):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, this)
        self.set(UC_X86_REG_RDX, second)
        self.set(UC_X86_REG_R8, third)
        self.set(UC_X86_REG_R9, fourth)
        self.cpu.emu_start(entry, self.exit, count=1200)
        assert self.reg(UC_X86_REG_RIP) == self.exit

    def compare_write_and_dispatch(self, entry, source_keys, mode, message, key):
        self.put("128i", self.key_table, *([-1] * 128))
        latch = 1 if mode == -1 else 0
        self.put("9i8xB", self.heap, *source_keys, latch)
        if latch:
            for source in source_keys:
                if source:
                    self.put("i", self.key_table + source % 128 * 4, 4)
        if mode == 3:
            self.put("i", self.key_table + 4, 3)
        else:
            self.call(entry, self.heap, mode & 0xffffffff)
            assert self.reg(UC_X86_REG_RSP) == self.stack + 8
            assert self.get("B", self.heap + 0x2c) == (int(mode != -1),)

        self.put("2i", 0x49e430, 11, 22)
        self.forwarded = False
        self.call(0xe82c0, self.window, message, key, (22 << 16) | 11)
        if not self.forwarded:
            assert self.reg(UC_X86_REG_RSP) == self.stack + 8 and self.reg(UC_X86_REG_RAX) == 0
        value, = self.get("i", self.key_table + key % 128 * 4)
        return f"{value} {int(not self.forwarded)}"


def cases():
    messages = ((0x100, 0x31), (0x101, 0x31), (0x104, 0x31), (0x105, 0x31),
                (0x100, 130), (0x101, 130), (0x202, 1),
                (0x204, 2), (0x205, 2), (0x206, 2), (0x208, 4), (0x200, 1))
    for mode in (-1, 4):
        for stored_key in (1, 2, 4, 0x31, 130, 177):
            for message, key in messages:
                yield stored_key, mode, message, key
    for message, key in messages:
        yield 1, 3, message, key


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    operations = tuple(cases())
    commands = "\n".join(f"{stored % 128} {mode} {message} {key}"
                         for stored, mode, message, key in operations)
    native = subprocess.run([str(args.native.resolve())], input=commands + "\n", text=True,
                            capture_output=True, check=True).stdout.splitlines()
    for image in args.images:
        sample = WindowSample(image.read_bytes())
        for entry in (0x7cc10, 0xbc5d0):
            for (stored, mode, message, key), expected in zip(operations, native, strict=True):
                keys = (0, stored, 0, 0, 0, 0, 0, 0, 0)
                actual = sample.compare_write_and_dispatch(entry, keys, mode, message, key)
                assert actual == expected, (image, hex(entry), stored, mode, hex(message), key, actual, expected)
        print(f"{image}: {len(operations) * 2} window filter comparisons")


if __name__ == "__main__":
    main()
