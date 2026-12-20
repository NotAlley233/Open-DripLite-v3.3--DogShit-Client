"""Compare phase-2 chunk requests, block reads, and publications against both images."""

import argparse
from itertools import product
from random import Random
import sys
from pathlib import Path
import struct
import subprocess

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP,
    UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.bed_plates_sample import BedSample, block_key


class PhaseTwo(BedSample):
    allocation_base = BedSample.base + 0x100000
    allocation_size = 0x40000

    def __init__(self, image, version, min_y):
        super().__init__(image, version)
        self.min_y = min_y
        self.block_records = {}
        self.cpu.mem_map(self.allocation_base, self.allocation_size)
        self.next_alloc = self.allocation_base
        self.settings_slot = self.context + 0x118
        self.put("Q", self.context + 0x28, self.settings_slot)
        self.put("i", self.hud + 0x100, -1)
        self.stub(0x66E20, lambda *_: self.set(UC_X86_REG_RAX, min_y & 0xFFFFFFFF))
        self.stub(0x628D0, self.legacy_section)
        self.stub(0x62CD0, self.modern_section)
        self.stub(0x4643C0, self.copy)
        self.stub(0x4643D0, self.copy)

    def take(self, size):
        address = self.next_alloc
        self.next_alloc += (size + 15) & ~15
        assert size > 0 and self.next_alloc <= self.allocation_base + self.allocation_size
        return address

    def copy(self, *_):
        destination = self.reg(UC_X86_REG_RCX)
        source = self.reg(UC_X86_REG_RDX)
        size = self.reg(UC_X86_REG_R8)
        self.cpu.mem_write(destination, bytes(self.cpu.mem_read(source, size)))
        self.set(UC_X86_REG_RAX, destination)

    def chunk_lookup(self, *_):
        x = self.int_arg(UC_X86_REG_R8)
        z = self.int_arg(UC_X86_REG_R9)
        self.chunks.append([x, z, 0, self.min_y])
        self.set(UC_X86_REG_RAX, 1)

    def legacy_section(self, *_):
        (index,) = self.get("i", self.reg(UC_X86_REG_RSP) + 0x30)
        assert self.chunks[-1][2] == index
        self.chunks[-1][2] += 1

    def modern_section(self, *_):
        index, min_y = self.get("i4xi", self.reg(UC_X86_REG_RSP) + 0x38)
        assert self.chunks[-1][2:] == [index, min_y]
        self.chunks[-1][2] += 1

    def set_block(self, position, number, name, color, shell_id):
        block = self.block_records.get(position, self.blocks + len(self.block_records) * 0x70)
        self.cpu.mem_write(block, bytes(0x70))
        if self.version < 17:
            self.put("i", block + 0x28, number)
        else:
            self.put("Q", block + 0x30, block_key(name))
            self.put("i", block + 0x24, shell_id)
        self.put("IBxB", block + 0x38, color or 0, 0, color is not None)
        self.block_records[position] = block

    def seed_candidates(self, positions):
        for index, position in enumerate(positions):
            self.put("3i", self.list + index * 12, *position)
        end = self.list + len(positions) * 12
        self.put("3Q", self.hud + 0x98, self.list, end, end)

    def advance(self, age, position, valid):
        self.chunks = []
        self.queries = []
        self.put("Q", self.settings_slot, valid)
        self.put("i", self.player + 0xD0, age)
        self.put("3d", self.player + 0x140, *position)
        self.run(0x5FB60, self.hud, self.context)
        start, end = self.get("2Q", self.hud + 0xB8)
        snapshot = [len(self.chunks), *(value for chunk in self.chunks for value in chunk),
                    len(self.queries), *(value for query in self.queries for value in query),
                    (end - start) // 56]
        for record in range(start, end, 56):
            material_start, material_end = self.get("2Q", record + 0x20)
            snapshot.extend(self.get("3d", record))
            snapshot.append((material_end - material_start) // 8)
            for material in range(material_start, material_end, 8):
                snapshot.extend(self.get("2I", material))
        return snapshot


def check(image, version, min_y, trace):
    sample = PhaseTwo(image.read_bytes(), version, min_y)
    commands = []
    expected = []

    def command(*fields):
        commands.append(" ".join(str(field) for field in fields))

    def advance(age, y=63, valid=True):
        player = (-0.25, y, 32.75)
        if valid:
            command("T", age, *player, min_y)
        else:
            command("I")
        expected.append(sample.advance(age, player, valid))

    def set_block(position, number, name, color, shell_id=0):
        command("B", *position, number, color if color is not None else -1, shell_id)
        sample.set_block(position, number, name, color, shell_id)

    first, second, unpaired, missing, diagonal = ((0, 0, 0), (16, 0, 0), (32, 0, 0),
                                                  (48, 0, 0), (33, 1, 0))
    first_half, second_half = (-1, 0, 0), (16, 0, -1)
    for position in (first, first_half, first, second, second_half, unpaired, missing, diagonal):
        command("D", *position)
    # Native scans receive both halves. Seed the original phase with the deduplicated result.
    sample.seed_candidates((first, second, unpaired, missing, diagonal))
    blocks = {
        position: (26, "red_bed", None) for position in (first, first_half, second, second_half, unpaired)
    }
    blocks.update({
        (0, 0, -1): (35, "red_wool", None), (0, 1, 0): (20, "glass", None),
        (0, 2, 0): (49, "obsidian", None), (0, 3, 0): (121, "end_stone", None),
        (0, 4, 0): (65, "ladder", None), (0, 5, 0): (1, "stone", 0x123456),
    })
    for position, (number, name, color) in blocks.items():
        if version >= 17 and name == "red_wool":
            set_block(position, 0, "wool_fixture", color, 35)
        else:
            set_block(position, number, name, color)
    fallback_position = (15, 0, 0)
    set_block(fallback_position, 5, "oak_planks", 0x112233, 13 if version >= 17 else 0)

    # Exercise section limits on each side of -16 and 208, and make both publication paths run.
    boundary_y = {7: -80, 8: -16.25, 9: -16, 10: 207.75, 11: 208, 12: 480}
    for index in range(76):
        advance(100 + index, boundary_y.get(index, 63))
    for index in range(17):
        if index == 6:
            command("R", *first)
            sample.block_records.pop(first)
            set_block(fallback_position, 17, "oak_log", 0x223344, 17 if version >= 17 else 0)
        if index == 9:
            set_block(fallback_position, 82, "clay", 0x334455, 82 if version >= 17 else 0)
        advance(176 + index)
    advance(1)
    advance(2, valid=False)
    advance(3)

    compare_trace(image, trace, commands, expected)
    print(f"{image}: {len(expected)} phase-2 frames agree on chunk requests, block reads and publications")


def compare_trace(image, trace, commands, expected):
    observed = subprocess.run([str(trace.resolve())], text=True, input="\n".join(commands) + "\n",
                              capture_output=True, check=True).stdout.splitlines()
    assert len(observed) == len(expected)
    for index, (line, snapshot) in enumerate(zip(observed, expected, strict=True)):
        actual = list(map(float, line.split()))
        assert len(snapshot) == len(actual), (image, index, len(snapshot), len(actual))
        for offset, (want, got) in enumerate(zip(snapshot, actual, strict=True)):
            assert want == got, (image, index, offset, want, got)


def check_last_candidate(image, version, min_y, trace):
    sample = PhaseTwo(image.read_bytes(), version, min_y)
    first, adjacent = (16, 0, 0), (15, 0, 0)
    sample.seed_candidates((first,))
    commands = ["D 16 0 0"]
    expected = []
    for position in (first, adjacent):
        sample.set_block(position, 26, "red_bed", None, 26 if version >= 17 else 0)
        commands.append(f"B {position[0]} 0 0 26 -1 0")
    for age in range(25, 107):
        if age == 101:
            sample.block_records.pop(first)
            commands.append("R 16 0 0")
        if age == 104:
            sample.block_records.pop(adjacent)
            commands.append("R 15 0 0")
        commands.append(f"T {age} 0 63 0 {min_y}")
        snapshot = sample.advance(age, (0, 63, 0), True)
        if 100 <= age <= 105:
            assert sample.queries[0] == first and len(sample.queries) == 146
            assert snapshot[2 + 4 * len(sample.chunks) + 3 * len(sample.queries)] == (age < 105)
        expected.append(snapshot)
    compare_trace(image, trace, commands, expected)
    print(f"{image}: retiring the final candidate preserves its adjacent half until removal")


def check_minimum_y_order(image, trace):
    candidate, adjacent = (16, 64, 0), (15, 64, 0)

    class MutableWorld(PhaseTwo):
        def __init__(self, data):
            super().__init__(data, 54, -64)
            self.calls = []
            self.minimum_y_on_block = None
            self.stub(0x66e20, self.minimum_y)

        def minimum_y(self, *_):
            self.calls.append(("minimum_y", self.min_y))
            self.set(UC_X86_REG_RAX, self.min_y & 0xffffffff)

        def block_lookup(self, *_):
            super().block_lookup()
            if self.minimum_y_on_block is not None:
                assert self.queries[-1] == candidate
                self.calls.append(("candidate", self.min_y))
                self.min_y = self.minimum_y_on_block
                self.minimum_y_on_block = None

    sample = MutableWorld(image.read_bytes())
    sample.seed_candidates((candidate,))
    commands = ["D 16 64 0"]
    for position in (candidate, adjacent):
        sample.set_block(position, 26, "red_bed", None, 0)
        commands.append("B " + " ".join(map(str, position)) + " 26 -1 0")
    player = (0, 64, 0)
    expected = []
    for age in range(76):
        sample.calls.clear()
        commands.append(f"T {age} 0 64 0 -64")
        expected.append(sample.advance(age, player, True))
        assert sample.calls == [("minimum_y", -64)] and sample.chunks[0][2:] == [10, -64]
    start, end = sample.get("2Q", sample.hud + 0xb8)
    assert end - start == 56

    sample.calls.clear()
    sample.minimum_y_on_block = -80
    commands.extend(["M -80", "T 76 0 64 0 -64"])
    expected.append(sample.advance(76, player, True))
    assert sample.calls == [("candidate", -64), ("minimum_y", -80)]
    assert sample.chunks and all(chunk[2:] == [11, -80] for chunk in sample.chunks)
    compare_trace(image, trace, commands, expected)
    print(f"{image}: revalidation changes the minimum Y used by the same modern scan")


def check_player_position_order(image, version, min_y, trace):
    candidate, adjacent = (16, 64, 0), (15, 64, 0)
    initial = (0, 64, 0)
    uncached = (float.fromhex("0x1.fffffffffffffp+1023"),) * 3

    class MovingWorld(PhaseTwo):
        def __init__(self, data):
            super().__init__(data, version, min_y)
            self.host_player = initial
            self.player_x_on_block = None
            self.calls = []
            table = self.base + 0x49200
            self.put("2Q", self.player, table, self.player)
            self.put("Q", table, table)
            for axis, slot in enumerate((0x2c8, 0x2d8, 0x2e8)):
                address = self.exit + 0x700 + axis * 0x10
                self.put("Q", table + slot, address)
                self.stub(address, lambda *_, axis=axis: self.position_axis(axis))

        def position_axis(self, axis):
            assert self.reg(UC_X86_REG_RDX) == self.player
            position = self.host_player[axis]
            self.calls.append(("xyz"[axis], position))
            self.set(UC_X86_REG_XMM0, struct.unpack("<Q", struct.pack("<d", position))[0])

        def block_lookup(self, *_):
            super().block_lookup()
            if self.player_x_on_block is not None:
                assert self.queries[-1] == candidate
                self.calls.append(("candidate", self.host_player[0]))
                self.host_player = (self.player_x_on_block, *self.host_player[1:])
                self.player_x_on_block = None

    data = image.read_bytes()
    for warm in (False, True):
        sample = MovingWorld(data)
        sample.seed_candidates((candidate,))
        commands = ["D 16 64 0"]
        for position in (candidate, adjacent):
            sample.set_block(position, 26, "red_bed", None, 0)
            commands.append("B " + " ".join(map(str, position)) + " 26 -1 0")
        expected = []
        for age in range(76):
            commands.append(f"T {age} 0 64 0 {min_y}")
            expected.append(sample.advance(age, uncached if age == 0 else initial, True))
        assert sample.calls == [("x", 0), ("y", 64), ("z", 0)]
        start, end = sample.get("2Q", sample.hud + 0xb8)
        assert end - start == 56

        sample.calls.clear()
        sample.player_x_on_block = 32
        if warm:
            commands.append("W")
        commands.extend(["X 32", f"T 76 0 64 0 {min_y}"])
        expected.append(sample.advance(76, initial if warm else uncached, True))
        reads = [] if warm else [("x", 32), ("y", 64), ("z", 0)]
        assert sample.calls == [("candidate", 0), *reads]
        assert sample.chunks[0][:2] == [-24 if warm else -22, -24]

        if not warm:
            sample.calls.clear()
            sample.host_player = initial
            sample.player_x_on_block = 32
            commands.extend(["X 32", f"T 77 0 64 0 {min_y}"])
            expected.append(sample.advance(77, uncached, True))
            assert sample.calls == [("x", 0), ("y", 64), ("z", 0), ("candidate", 0)]
            assert sample.chunks[0][:2] == [-21, -24]
        compare_trace(image, trace, commands, expected)
    print(f"{image}: revalidation and publication share the player position cache in the original order")


def sort_cases():
    for count in range(6):
        for keys in product(range(3), repeat=count):
            yield (0, 0, 0), [(key, 0, 0) for key in keys]
    random = Random(0x63520)
    for count in (6, 12, 23, 24, 25, 48, 65, 127, 128, 129, 130, 257, 384):
        for keys in (
            [index % 2 for index in range(count)],
            [min(index, count - 1 - index) for index in range(count)],
            list(range(count)),
            list(reversed(range(count))),
            [random.randrange(24) for _ in range(count)],
            [1] * count,
        ):
            yield (0.25, 63, 0), [(key, 63, 0) for key in keys]
    for _ in range(40):
        count = random.randrange(24, 190)
        positions = [tuple(random.randint(-20, 20) / 2 for _ in range(3)) for _ in range(count)]
        yield (-0.25, 1, 2.75), positions
    yield (1e200, 64, 0), [(x, 64, 0) for x in range(50)]
    yield (0.25, 63, 0), [(min(index, 1023 - index), 63, 0) for index in range(1024)]


def check_sort(image, version, trace):
    sample = BedSample(image.read_bytes(), version)
    start = sample.base + 0x49000
    player = sample.base + 0x48700
    comparator = player + 24
    sample.put("Q", comparator, player)
    sample.put("Q", sample.stack, sample.exit)
    sample.put("B", sample.stack + 0x28, 1)
    branches = set()
    checked_branches = {0x63840, 0x63611, 0x63c70, 0x643aa, 0x65550}
    for address in checked_branches:
        sample.cpu.hook_add(UC_HOOK_CODE, lambda _, address, *_args: branches.add(address), begin=address, end=address)

    commands = []
    expected = []
    for origin, positions in sort_cases():
        count = len(positions)
        command = ("S", count, *origin, *(axis for position in positions for axis in position))
        commands.append(" ".join(map(str, command)))
        sample.put("3d", player, *origin)
        records = b"".join(struct.pack("<3dH30x", *position, index) for index, position in enumerate(positions))
        sample.cpu.mem_write(start, records)
        sample.set(UC_X86_REG_RSP, sample.stack)
        sample.set(UC_X86_REG_RCX, start)
        sample.set(UC_X86_REG_RDX, start + count * 56)
        sample.set(UC_X86_REG_R8, comparator)
        sample.set(UC_X86_REG_R9, 2 * max(0, count.bit_length() - 1))
        sample.cpu.emu_start(0x63520, sample.exit, count=1000000)
        assert sample.reg(UC_X86_REG_RIP) == sample.exit
        result = [sample.get("H", start + index * 56 + 24)[0] for index in range(count)]
        expected.append([count, *result])

    compare_trace(image, trace, commands, expected)
    assert branches == checked_branches, branches
    print(f"{image}: {len(expected)} sort cases agree on label order, including the heap fallback")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("legacy", type=Path)
    parser.add_argument("modern", type=Path)
    parser.add_argument("trace", type=Path)
    args = parser.parse_args()
    check(args.legacy, 15, 0, args.trace)
    check_last_candidate(args.legacy, 15, 0, args.trace)
    check_minimum_y_order(args.legacy, args.trace)
    check_player_position_order(args.legacy, 15, 0, args.trace)
    check_sort(args.legacy, 15, args.trace)
    check(args.modern, 54, -64, args.trace)
    check_last_candidate(args.modern, 54, -64, args.trace)
    check_minimum_y_order(args.modern, args.trace)
    check_player_position_order(args.modern, 54, -64, args.trace)
    check_sort(args.modern, 54, args.trace)


if __name__ == "__main__":
    main()
