"""Compare both original block-highlight section decoders with the native decoder."""

import argparse
import sys
from pathlib import Path
import struct
import subprocess
from typing import NamedTuple

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
    UC_X86_REG_RIP, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.bed_plates_sample import block_key
from tests.visual.notifications_differential import Sample


RECORD = struct.Struct("<3i4xQQ2I4B4x")
SECTION_SIZE = 4096
PALETTE = (
    (0, "air", 0), (1, "red_bed", 26), (2, "chest", 54), (3, "trapped_chest", 146),
    (4, "barrel", 254), (5, "diamond_ore", 56), (6, "gold_ore", 14),
    (7, "stone", 0), (31, "obsidian", 49), (255, "ancient_debris", 255),
)


class Case(NamedTuple):
    name: str
    layout: str
    entries: tuple
    mode: int = 0
    air: float = 0.5
    bits: int = 0
    palette: tuple = PALETTE
    x: int = -160
    z: int = 80
    section: int = 3
    min_y: int = -64

    @property
    def origin(self):
        return self.x, self.section * 16 + (self.min_y if self.layout in "CP" else 0), self.z


def float_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def materials_for(air):
    materials = [(0., 0., 0., 0., 0., 0)] * 256
    for index in (1, 2, 3, 7, 14, 26, 49, 54, 146, 254, 255):
        materials[index] = (0., -1., 0.5, 0., 0., 0)
    materials[0] = (air, -0., 0., 0.125, 0.25, 1)
    materials[26] = (0.5, 0., 0., 0.5625, 0., 1)
    materials[54] = (0., 0.5, 0., 0., 0.875, 1)
    materials[56] = (float("nan"), -0., -1., 0., 0., 1)
    materials[146] = (0., 0.5, 0., 0., 0.875, 1)
    return materials


class SectionSample(Sample):
    module = Sample.base + 0x12000
    bridge = Sample.objects
    section = Sample.objects + 0x100
    storage = Sample.objects + 0x200
    world = Sample.objects + 0x300
    raw = Sample.base + 0x50000
    pending = raw + 0x5000
    capacity = 8192

    def __init__(self, image):
        super().__init__(image)
        self.cpu.mem_map(self.raw, 0x65000)
        self.put("Q", self.context + 0x10, self.context + 0x100)
        self.put("Q", self.context + 0x100, self.world)
        self.put("Q", self.world, self.bridge)
        self.put("Q", self.bridge, self.vtable)
        for slot, callback in (
            (0x20, self.get_section), (0x28, self.fill_palette), (0x30, self.get_storage),
            (0x38, self.get_words), (0x40, self.release_words), (0x48, self.get_section),
            (0x50, self.get_states), (0x58, self.get_states), (0x60, self.release_states),
        ):
            address = self.exit + 0x200 + slot * 4
            self.put("Q", self.vtable + slot, address)
            self.stub(address, callback)
        self.stub(0x4643B0, self.compare)
        self.stub(0x4643E0, self.fill)

    def get_section(self, *_):
        assert self.reg(UC_X86_REG_R8) == self.case.section
        self.set(UC_X86_REG_RAX, self.section)

    def get_states(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.section
        self.acquired = True
        self.set(UC_X86_REG_RAX, self.raw)

    def release_states(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.section
        assert self.reg(UC_X86_REG_R8) == self.raw
        self.released = True

    def fill_palette(self, *_):
        address = self.reg(UC_X86_REG_R8)
        assert self.reg(UC_X86_REG_RDX) == self.section
        assert self.reg(UC_X86_REG_R9) == 0
        assert self.get("256Q", address) == (0,) * 256
        eligible = False
        for index, name, class_id in self.case.palette:
            if class_id:
                self.put("Q", address + 8 * index, block_key(name))
                eligible = True
        self.set(UC_X86_REG_RAX, eligible)

    def get_storage(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.section
        assert self.reg(UC_X86_REG_R8) == self.storage
        self.put("Qiii", self.storage, self.raw, len(self.case.entries), SECTION_SIZE, self.case.bits)
        self.set(UC_X86_REG_RAX, 1)

    def get_words(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.raw
        self.acquired = True
        self.set(UC_X86_REG_RAX, self.raw)

    def release_words(self, *_):
        assert self.reg(UC_X86_REG_RDX) == self.raw
        assert self.reg(UC_X86_REG_R8) == self.raw
        self.released = True

    def compare(self, *_):
        count = self.reg(UC_X86_REG_R8)
        assert count == 4096
        lhs = bytes(self.cpu.mem_read(self.reg(UC_X86_REG_RCX), count))
        rhs = bytes(self.cpu.mem_read(self.reg(UC_X86_REG_RDX), count))
        self.set(UC_X86_REG_RAX, int(lhs != rhs))

    def fill(self, *_):
        address, value, count = (self.reg(reg) for reg in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        assert address == self.module + 0x1a60 and value == 0 and count == 2048
        self.cpu.mem_write(address, bytes(count))
        self.set(UC_X86_REG_RAX, address)

    def run(self, case):
        self.case = case
        self.acquired = self.released = False
        self.cpu.mem_write(self.module + 0x1a60, b"\xff" * 2048)
        self.put("3Q", self.module + 0x1a08, self.pending, self.pending, self.pending + self.capacity * RECORD.size)
        self.put("i", self.config + 0x88, case.mode)
        for index, (r, g, b, height, extent, layer) in enumerate(materials_for(case.air)):
            self.put("4f", self.module + 0xf8 + index * 16, r, g, b, 1.)
            self.put("B", self.module + 0x10f8 + index, layer)
            self.put("f", self.module + 0x11f8 + index * 4, height)
            self.put("f", self.module + 0x15f8 + index * 4, extent)
        if case.layout in "BL":
            self.put(str(SECTION_SIZE) + ("B" if case.layout == "B" else "H"), self.raw, *case.entries)
            entry, r8, r9 = 0x68340, 0, case.x
            arguments = case.z, case.section, int(case.layout == "B")
        else:
            if case.entries:
                self.put(f"{len(case.entries)}Q", self.raw, *case.entries)
            entry, r8, r9 = 0x68700, self.storage, 0
            arguments = case.x, case.z, case.section, case.min_y, int(case.layout == "C")
        for index, arg in enumerate(arguments):
            self.put("i", self.stack + 0x28 + 8 * index, arg)
        self.put("Q", self.stack, self.exit)
        for reg, value in ((UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module),
                           (UC_X86_REG_RDX, self.context), (UC_X86_REG_R8, r8), (UC_X86_REG_R9, r9)):
            self.set(reg, value)
        self.cpu.emu_start(entry, self.exit, count=500_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit, case.name
        assert self.acquired == self.released, case.name
        end, = self.get("Q", self.module + 0x1a10)
        raw = self.cpu.mem_read(self.pending, end - self.pending) if end > self.pending else b""
        records = []
        for x, y, z, position_key, material, first, second, *flags in RECORD.iter_unpack(raw):
            packed_position = (x & 0xffff) | ((y & 0xffff) << 16) | ((z & 0xffff) << 32)
            assert position_key == packed_position
            class_id, remainder = divmod(material - (self.module + 0xf8), 16)
            assert 0 <= class_id <= 255 and remainder == 0
            records.append((x, y, z, class_id, first, second, *flags))
        return records


class PackedHostSample(SectionSample):
    palette_ref, state, block, description_ref, storage_ref, raw_ref = range(2, 8)
    palette_field, storage_field, palette_count, palette_slot, block_getter, description_getter, width, raw_getter, size = range(10, 19)

    def __init__(self, image):
        super().__init__(image)
        host, env, table, self.chars = (self.raw + offset for offset in (0x4300, 0x4400, 0x4500, 0x4d00))
        self.put("Q", self.bridge + 8, host)
        self.put("Q", host + 0x18, env)
        self.put("Q", env, table)
        self.put("Q", self.world + 8, 1)
        self.put("Q", 0x465210, 0x49e208)
        self.put("i", 0x49e208, 54)
        for offset, binding in (
            (0x118, self.palette_field), (0x110, self.storage_field), (0x120, self.palette_count),
            (0x128, self.palette_slot), (0x28, self.block_getter), (0x178, self.description_getter),
            (0x1a0, self.width), (0x198, self.raw_getter), (0x1b0, self.size),
        ):
            self.put("Q", self.bridge + offset, binding)
        self.put("i", self.bridge + 0x1d0, 16)
        self.stub(0x66e20, self.read_int)
        self.stub(0xf05b0, self.read_object)
        for slot, callback in (
            (0x2f8, self.read_field), (0x520, lambda *_: self.result(len(self.name))),
            (0x700, lambda *_: self.result(self.chars)), (0x708, lambda *_: None),
            (0x558, lambda *_: self.array("raw_length", len(self.case.entries))),
            (0x6f0, lambda *_: self.array("elements", self.raw)),
            (0x6f8, lambda *_: self.array("release")),
        ):
            address = self.exit + 0x900 + slot * 4
            self.put("Q", table + slot, address)
            self.stub(address, callback)
        self.put("Q", self.vtable + 0x18, self.exit + 0x800)
        self.stub(self.exit + 0x800, lambda *_: self.result(9))
        for slot, address in ((0x28, 0x1ac420), (0x30, 0x1ac7c0), (0x38, 0x1ac8d0), (0x40, 0x1ac8f0)):
            self.put("Q", self.vtable + slot, address)

    def result(self, value):
        self.set(UC_X86_REG_RAX, value)

    def arguments(self):
        return self.reg(UC_X86_REG_R8), self.reg(UC_X86_REG_RDX)

    def read_int(self, *_):
        method, receiver = self.arguments()
        if method == self.palette_count:
            assert receiver == self.palette_ref
            self.result(1)
        else:
            assert receiver == self.storage_ref and method in (self.width, self.size)
            is_width = method == self.width
            self.calls.append("width" if is_width else "logical_size")
            self.result(self.case.bits if is_width else 0)

    def read_object(self, *_):
        method, receiver = self.arguments()
        if method == self.raw_getter:
            self.calls.append("raw")
        self.result({
            (self.palette_slot, self.palette_ref): self.state,
            (self.block_getter, self.state): self.block,
            (self.description_getter, self.block): self.description_ref,
            (self.raw_getter, self.storage_ref): self.raw_ref if self.has_raw else 0,
        }[method, receiver])

    def read_field(self, *_):
        field, receiver = self.arguments()
        assert receiver == self.section
        self.result({self.palette_field: self.palette_ref, self.storage_field: self.storage_ref}[field])

    def array(self, method, value=0):
        reference = self.reg(UC_X86_REG_RDX)
        assert reference == (self.raw_ref if self.has_raw else 0), (method, reference)
        assert self.has_raw or method == "release"
        self.calls.append(method)
        self.result(value)

    def reset_host(self, name, bits, entries, has_raw=True):
        self.name = "block.minecraft." + name
        self.cpu.mem_write(self.chars, self.name.encode("utf-16-le"))
        self.case = Case(name, "P", entries, bits=bits)
        self.has_raw = has_raw
        self.calls = []

    def revalidate(self, coordinates):
        self.reset_host("air", 4, (0,) * 256)
        self.cpu.mem_write(self.raw, bytes(256 * 8))
        self.cpu.mem_write(self.module + 0x1a60, bytes(2048))
        end = self.pending + len(coordinates) * RECORD.size
        self.put("3Q", self.module + 0x1a20, self.pending, end, end)
        self.put("Q", self.module + 0x1a40, 0)
        material = self.module + 0xf8 + 26 * 16
        for index, position in enumerate(coordinates):
            record = RECORD.pack(*position, 0, material, 0, 0, 0, 0, 0, 0)
            self.cpu.mem_write(self.pending + index * RECORD.size, record)
        self.put("Q", self.stack, self.exit)
        for register, value in (
            (UC_X86_REG_RSP, self.stack), (UC_X86_REG_RCX, self.module), (UC_X86_REG_RDX, self.context),
            (UC_X86_REG_R8, self.case.min_y & 0xffffffff), (UC_X86_REG_R9, len(coordinates)),
        ):
            self.set(register, value)
        self.cpu.emu_start(0x692f0, self.exit, count=500_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        return tuple(self.get("B", self.pending + index * RECORD.size + 0x2b)[0]
                     for index in range(len(coordinates)))


class MutablePackedHostSample(PackedHostSample):
    def __init__(self, image, change_on_section_lookup):
        super().__init__(image)
        self.change_on_section_lookup = change_on_section_lookup

    def reset_host(self, name, bits, entries, has_raw=True):
        super().reset_host("red_bed", bits, entries, has_raw)

    def get_section(self, *_):
        if self.change_on_section_lookup and self.reg(UC_X86_REG_R8) == 4:
            self.name = "block.minecraft.stone"
            self.cpu.mem_write(self.chars, self.name.encode("utf-16-le"))
            self.cpu.mem_write(self.raw, bytes(256 * 8))
            self.result(self.section)
        else:
            super().get_section()

    def array(self, method, value=0):
        if method == "elements":
            if "elements" not in self.calls:
                self.cpu.mem_write(self.raw, bytes([0x11]) * (256 * 8))
            elif not self.change_on_section_lookup:
                self.cpu.mem_write(self.raw, bytes(256 * 8))
        super().array(method, value)


def check_packed_host(image):
    sample = PackedHostSample(image)
    descriptor = ["width", "raw", "logical_size"]
    acquire = ["elements", "release"]
    full = descriptor + ["raw_length"] + acquire
    for name, bits, has_raw, expected, count in (
        ("air", 4, True, [], 0),
        ("red_bed", 0, True, ["width"], 0),
        ("red_bed", 4, False, descriptor + ["release"], 0),
        ("red_bed", 4, True, full, 1),
    ):
        sample.reset_host(name, bits, (0x1111111111111110,), has_raw)
        records = sample.run(sample.case)
        assert sample.calls == expected and len(records) == count, (name, bits, has_raw, sample.calls, records)

    for coordinates, expected in (
        (((1, -15, 1),), full),
        (((1, -15, 1), (2, -15, 1)), full + acquire),
        (((1, -15, 15),), full * 2),
    ):
        assert sample.revalidate(coordinates) == (1,) * len(coordinates), coordinates
        assert sample.calls == expected, (coordinates, sample.calls)

    for change_on_section_lookup, second in ((False, (2, -15, 1)), (True, (2, 1, 1))):
        mutable = MutablePackedHostSample(image, change_on_section_lookup)
        assert mutable.revalidate(((1, -15, 1), second)) == (1, 0), second
        assert mutable.calls == full + acquire, (second, mutable.calls)


def legacy_states(updates):
    states = [0] * SECTION_SIZE
    for index, state in updates:
        states[index] = state
    return tuple(states)


def packed_words(bits, word_count, updates, contiguous=False):
    words = [0] * word_count
    for index, palette_index in updates:
        if contiguous:
            word, shift = divmod(index * bits, 64)
        else:
            word, shift = divmod(index, 64 // bits)
            shift *= bits
        field = palette_index << shift
        words[word] |= field & 0xffffffffffffffff
        if field >> 64:
            words[word + 1] |= field >> 64
    return tuple(words)


def cases():
    updates = ((0, 0x10), (1, 0x11), (2, 0x20), (3, 0x21), (4, 0x30), (5, 0x31), (6, 0x70),
               (7, 0x71), (8, 1), (15, 0x1a5), (16, 0x365), (255, 0x929), (256, 0xfe2),
               (511, 0x380), (2048, 0x1a7), (4095, 0xfff))
    wide = legacy_states(updates)
    upper = legacy_states(((2048, 0x1a7),))
    narrow = legacy_states((index, state >> 4) for index, state in updates)
    yield Case("legacy-short-normal", "L", wide)
    yield Case("legacy-short-gray-air", "L", wide, mode=1)
    yield Case("legacy-short-mode1-disabled-gray", "L", wide, mode=1, air=-0.0)
    yield Case("legacy-short-NaN-gray", "L", wide, mode=1, air=float("nan"))
    yield Case("legacy-short-empty-first-half", "L", upper, mode=1)
    yield Case("legacy-byte-normal", "B", narrow)
    yield Case("legacy-byte-empty-first-half", "B", legacy_states(((2048, 26),)), mode=1)

    padded = packed_words(9, 586, ((0, 257), (1, 2), (2, 3), (6, 255), (7, 256), (8, 4),
                                  (9, 5), (12, 1), (13, 6), (260, 3), (4096, 2), (4101, 1)))
    yield Case("modern-padded-index-above-255", "P", padded, bits=9)
    yield Case("modern-padded-mode1-shared-path", "P", padded, bits=9, mode=1)
    yield Case("modern-padded-word-padding", "P", (0xf000000000000002, 3, 0x8000000000000004), bits=5)
    yield Case("modern-padded-width-32", "P", (0xffffffffffffffff,), bits=32, palette=((0, "barrel", 254),))
    yield Case("modern-padded-wrapped-section-coordinates", "P", packed_words(4, 257, ((4096, 2),)), bits=4)
    yield Case("modern-empty-storage", "P", (), bits=9)
    yield Case("modern-no-classified-material", "P", (1,), bits=9, palette=((1, "stone", 0),))

    contiguous = packed_words(5, 320, ((0, 1), (7, 5), (12, 18), (13, 2), (16, 4),
                                       (29, 3), (255, 6), (256, 2), (513, 4), (4095, 31)), contiguous=True)
    yield Case("modern-contiguous-crossing-and-permutation", "C", contiguous, bits=5)
    yield Case("modern-contiguous-gray-air", "C", contiguous, bits=5, mode=1)
    yield Case("modern-contiguous-mode1-disabled-gray", "C", contiguous, bits=5, mode=1, air=-0.0)


def command_for(case):
    command = [case.layout, *case.origin, case.mode]
    for *values, layer in materials_for(case.air):
        command.extend(float_bits(value) for value in values)
        command.append(layer)
    if case.layout in "CP":
        classes = {index: class_id for index, _, class_id in case.palette}
        command.extend((case.bits, len(case.entries), *(classes.get(index, 0) for index in range(256))))
    command.extend(case.entries)
    return " ".join(map(str, command))


def check(image, native):
    image_bytes = image.read_bytes()
    sample = SectionSample(image_bytes)
    observations = list(cases())
    commands = "\n".join(command_for(case) for case in observations) + "\n"
    replay = subprocess.run([str(native.resolve())], input=commands, capture_output=True, text=True, check=True)
    lines = replay.stdout.splitlines()
    assert len(lines) == len(observations), (image, len(lines), len(observations))
    count = 0
    for case, line in zip(observations, lines):
        expected = sample.run(case)
        size, *values = map(int, line.split())
        assert size == len(expected) and len(values) == 10 * size, (image, case.name, size, len(expected))
        for index, want in enumerate(expected):
            got = tuple(values[index * 10:(index + 1) * 10])
            assert got == want, (image, case.name, index, got, want)
        count += size
    check_packed_host(image_bytes)
    print(f"{image.parent.name}: {len(observations)} section cases, {count} matching records and packed host read order")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", nargs=2, type=Path)
    parser.add_argument("--native", required=True, type=Path)
    args = parser.parse_args()
    for image in args.images:
        check(image, args.native)


if __name__ == "__main__":
    main()
