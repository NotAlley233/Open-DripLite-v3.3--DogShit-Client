"""Compare stage-five sampler construction and draws against both images."""

import argparse
import sys
import math
from pathlib import Path
import random
import struct
import subprocess

from unicorn import UC_ARCH_X86, UC_MODE_64, Uc
from unicorn.x86_const import UC_X86_REG_FPCW, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RSI
from unicorn.x86_const import UC_X86_REG_RSP, UC_X86_REG_XMM0

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


class SamplingSample(Sample):
    module = Sample.heap
    banks = (0xb0, 0x3c28, 0x77a0, 0xb318)

    def __init__(self, image):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.cpu.mem_map(0, (len(image) + 4095) & ~4095)
        self.cpu.mem_write(0, image)
        self.cpu.mem_map(self.base, 0x48000)
        base, = self.get("Q", 0x465210)
        base -= 0x49e208
        for table, entries in ((0x467628, (0x493c0, 0x49560, 0x49570)),
                               (0x467678, (0x493c0, 0x49af0, 0x49ba0)),
                               (0x4676a0, (0x4a2b0, 0x49560, 0x4a2d0))):
            assert tuple(pointer - base for pointer in self.get("3Q", table)) == entries
            self.put("3Q", table, *entries)
        imports = ((0x49e578, self.entropy), (0x4a5da0, self.filetime), (0x48d8b0, self.frequency))
        for index, (slot, function) in enumerate(imports):
            stub = self.exit + 0x100 + 0x10 * index
            self.put("Q", slot, stub)
            self.stub(stub, function)
        self.put("Q", 0x48cd48, 0x42c790)
        self.set(UC_X86_REG_FPCW, 0x37f)

    def entropy(self, *_):
        self.put("I", self.reg(UC_X86_REG_RCX), next(self.seeds))
        self.set(UC_X86_REG_RAX, 0)

    def filetime(self, *_):
        self.put("Q", self.reg(UC_X86_REG_RCX), 116444736000000000 + self.millis * 10000)

    def frequency(self, *_):
        self.put("Q", self.reg(UC_X86_REG_RCX), 10_000_000)
        self.set(UC_X86_REG_RAX, 1)

    def call(self, entry, receiver, count=200_000):
        self.put("Q", self.stack, self.exit)
        self.set(UC_X86_REG_RCX, receiver)
        self.set(UC_X86_REG_RSP, self.stack)
        self.cpu.emu_start(entry, self.exit, count=count)
        assert self.reg(UC_X86_REG_RSP) == self.stack + 8
        return self.reg(UC_X86_REG_XMM0) & ((1 << 64) - 1)

    def construct(self, seeds):
        self.seeds = iter(seeds)
        self.call(0x4ab40, self.module + 0x98, 2_500_000)
        self.set(UC_X86_REG_RSI, self.module)
        self.set(UC_X86_REG_RSP, self.stack - 8)
        self.cpu.emu_start(0x40f39, 0x41137, count=60_000)
        assert next(self.seeds, None) is None
        indices = (0x9d0, 0x13d0, 0x1db0, 0x2790, 0x3170, 0x3b58)
        words = (0x10, 0xa10, 0x13f0, 0x1dd0, 0x27b0, 0x3198)
        for bank_index, bank in enumerate(self.banks):
            assert tuple(self.get("Q", self.module + bank + offset)[0] for offset in indices) == (0,) * 6
            assert tuple(self.get("I", self.module + bank + offset)[0] for offset in words) == \
                seeds[6 * bank_index:6 * bank_index + 6]
        assert self.get("I", self.module + 0xeee0) == seeds[-2:-1]
        assert self.get("I", self.module + 0xf8d8) == seeds[-1:]

    def deadline(self, bank):
        return self.get("Q", self.module + self.banks[bank] + 0x3b70)[0]

    def draw(self, operation):
        match operation.split():
            case ["U"]:
                return self.call(0x493c0, self.module + 0xf8c8)
            case ["H"]:
                return self.call(0x4a2b0, self.module + 0xeed0)
            case ["R", bank, millis]:
                self.millis = int(millis)
                return self.call(0x49ba0, self.module + self.banks[int(bank)])
            case _:
                raise ValueError(operation)


def run(sample):
    commands = []
    expected = []

    def draw(operation):
        commands.append(operation)
        expected.append((operation, sample.draw(operation)))

    for case in range(3):
        rng = random.Random(case)
        seeds = tuple(rng.getrandbits(32) for _ in range(66))
        sample.construct(seeds)
        commands.append("S " + " ".join(map(str, (*seeds[:24], *seeds[-2:]))))
        now = 1_700_000_000_000
        for step in range(635):
            draw("U")
            draw("H")
            for bank in range(4):
                draw(f"R {bank} {now + step}")
        for bank in range(4):
            for _ in range(4):
                deadline = sample.deadline(bank)
                draw(f"R {bank} {deadline - 1}")
                assert sample.deadline(bank) == deadline
                draw(f"R {bank} {deadline}")
                assert 25000 <= sample.deadline(bank) - deadline <= 40000
                draw(f"R {bank} {deadline + 1}")
                draw(f"R {bank} {now}")
    return commands, expected


def as_double(bits):
    return struct.unpack("<d", struct.pack("<Q", bits))[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    for image in args.images:
        commands, expected = run(SamplingSample(image.read_bytes()))
        trace = subprocess.run([str(args.native.resolve())], input="\n".join(commands) + "\n",
                               text=True, capture_output=True, check=True)
        rounded = 0
        for (operation, raw), line in zip(expected, trace.stdout.splitlines(), strict=True):
            native = int(line)
            if native != raw and operation == "H":
                # The image uses x87 logarithms. The host's std::log may round differently.
                assert math.isclose(as_double(native), as_double(raw), rel_tol=0.0, abs_tol=4e-16), \
                    (image, operation, as_double(native), as_double(raw))
                rounded += 1
            else:
                assert native == raw, (image, operation, as_double(native), as_double(raw))
        print(f"{image}: {len(expected)} sampler outputs, {rounded} hold values within log rounding tolerance")


if __name__ == "__main__":
    main()
