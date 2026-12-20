"""Compare Block Highlight's instanced cube and two uploads against both captures."""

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

from tests.visual.block_esp_scan_sample import RECORD
from tests.visual.notifications_differential import Sample


class Record(NamedTuple):
    x: int
    y: int
    z: int
    kind: int = 14
    first: float = 0.0
    second: float = 0.0
    separate: int = 0
    chest: int = 0
    trapped: int = 0
    validated: int = 1


class Settings(NamedTuple):
    mode: int = 0
    validate: int = 0
    validation_mode: int = 0
    effects: int = 0


PALETTE = {
    0: (0.5, 0.5, 0.5, 1.0),
    14: (0.91, -0.11, 0.7, 1.0),
    26: (1.0, 0.0, -0.0, 0.0),
    54: (0.125, 0.25, 0.5, 1.0),
    129: (-0.0, 0.0, -0.0, 1.0),
    130: (0.2, 0.3, 0.4, 1.0),
    146: (0.0, -0.5, 0.0, 1.0),
    254: (0.3, 0.4, 0.5, 1.0),
    255: (float('nan'), 0.0, 0.0, 1.0),
}


def words(data):
    return list(struct.unpack(f'<{len(data) // 4}I', data))


def float_words(*values):
    return words(struct.pack(f'<{len(values)}f', *values))


class MeshSample(Sample):
    module = Sample.base + 0x12000
    records = Sample.base + 0x50000
    allocation_start = Sample.base + 0x60000
    allocation_end = Sample.base + 0xc0000

    def __init__(self, image):
        super().__init__(image)
        self.cpu.mem_map(self.records, self.allocation_end - self.records)
        self.put('Q', 0x465210, 0x49e208)
        self.version, = self.get('i', 0x49e208)
        assert self.version in (15, 54), self.version
        self.put('2I', self.module + 0xa8, 1, 2)
        self.put('Q', self.module + 0xb0, 0x100)
        self.stub(0x422600, self.allocate)
        self.stub(0x4226e0, lambda *_: None)
        self.stub(0xd7d00, self.bind)
        self.stub(0xd7d40, self.upload)

    def allocate(self, *_):
        count = self.reg(UC_X86_REG_RCX)
        address = self.allocation
        self.allocation += (count + 15) & ~15
        assert self.allocation <= self.allocation_end, count
        self.set(UC_X86_REG_RAX, address)

    def bind(self, *_):
        assert self.reg(UC_X86_REG_RDX) == 0x8892
        self.binding = self.reg(UC_X86_REG_R8)

    def upload(self, *_):
        assert self.reg(UC_X86_REG_RDX) == 0x8892 and self.reg(UC_X86_REG_R8) == 0
        assert self.binding in (1, 2) and self.binding not in self.uploads
        count = self.reg(UC_X86_REG_R9)
        address, = self.get('Q', self.reg(UC_X86_REG_RSP) + 0x28)
        assert count % 44 == 0
        self.uploads[self.binding] = [count // 44, *words(self.cpu.mem_read(address, count))]

    def run(self, settings, records):
        self.allocation = self.allocation_start
        self.binding = 0
        self.uploads = {}
        self.put('i', self.config + 0x88, settings.mode)
        self.put('B', self.config + 0x94, settings.validate)
        self.put('B', self.module + 0x1a48, settings.validation_mode)
        for kind, rgba in PALETTE.items():
            self.put('4f', self.module + 0xf8 + kind * 16, *rgba)
        raw = b''.join(RECORD.pack(record.x, record.y, record.z, 0, self.module + 0xf8 + record.kind * 16,
                                   record.first, record.second, record.separate, record.chest, record.trapped,
                                   record.validated) for record in records)
        self.cpu.mem_write(self.records, raw)
        self.put('2Q', self.module + 0x1a20, self.records, self.records + len(raw))
        self.put('Q', self.stack, self.exit)
        self.set(UC_X86_REG_RSP, self.stack)
        self.set(UC_X86_REG_RCX, self.module)
        self.set(UC_X86_REG_R8, settings.effects)
        self.cpu.emu_start(0x6ab80, self.exit, count=250_000)
        assert self.reg(UC_X86_REG_RIP) == self.exit
        layers = [self.uploads[1], self.uploads[2]]
        assert self.get('2Q', self.module + 0xe8) == tuple(layer[0] for layer in layers)
        return layers


def cases():
    yield Settings(), []
    yield Settings(), [Record(2, -8, 5, 14), Record(-35, 9, 16, 0), Record(7, 4, 1, 129)]
    yield Settings(effects=1), [Record(-6, -80, 11, 26, 0.5625, separate=1),
                               Record(3, 7, 5, 14, -0.0, -0.0),
                               Record(12, 0, 1, 14, 0.25, 0.875, 1),
                               Record(16_777_215, -16_777_216, 5, 255)]

    chest = Record(0, -63, 0, 54, second=0.875, separate=1, chest=1)
    east = chest._replace(x=1)
    west = chest._replace(x=-1)
    south = chest._replace(z=1)
    north = chest._replace(z=-1)
    for neighbor in (east, west, south, north):
        yield Settings(), [chest, neighbor]
    yield Settings(), [chest, west, east, north, south]
    yield Settings(), [chest, south._replace(chest=0, trapped=1), north._replace(z=0, y=-62), east]
    yield Settings(), [chest, south._replace(z=65537), west, south._replace(chest=0)]
    yield Settings(), [chest, north._replace(z=65535), east, west]
    yield Settings(), [chest, south._replace(kind=129), west]
    yield Settings(), [chest, south._replace(kind=130, chest=0)]
    yield Settings(), [chest._replace(kind=146, chest=0, trapped=1),
                      east._replace(kind=146, chest=0, trapped=1)]
    yield Settings(), [Record(0, -63, 0, 254), Record(0, -63, 1, 254)]

    pending_chest = south._replace(validated=0)
    chart = [chest, pending_chest, Record(4, 4, 1, validated=0), Record(4, 4, 2)]
    for settings in (Settings(mode=1, validation_mode=1), Settings(mode=0, validation_mode=1),
                     Settings(validate=1, validation_mode=1), Settings(validate=1, validation_mode=0)):
        yield settings, chart


def command(version, settings, records):
    values = [version, *settings, len(records), len(PALETTE)]
    for kind, rgba in PALETTE.items():
        values.extend([kind, *float_words(*rgba)])
    for record in records:
        values.extend([*record[:4], *float_words(*record[4:6]), *record[6:]])
    return ' '.join(map(str, values))


def check(image, native):
    data = image.read_bytes()
    sample = MeshSample(data)
    commands = []
    expected = [words(data[0x468f50:0x4690d0]),
                list(struct.unpack('<36H', data[0x4690d0:0x469110] + data[0x6a563:0x6a56b]))]
    for settings, records in cases():
        commands.append(command(sample.version, settings, records))
        expected.extend(sample.run(settings, records))

    replay = subprocess.run([str(native.resolve())], input='\n'.join(commands) + '\n',
                            capture_output=True, text=True, check=True)
    actual = [list(map(int, line.split())) for line in replay.stdout.splitlines()]
    assert len(actual) == len(expected), (image, len(actual), len(expected))
    for i, (got, want) in enumerate(zip(actual, expected)):
        assert got == want, (image, i, got, want)
    print(f'{image.parent.name}: cube data and both uploads match for {len(commands)} cases')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('images', nargs=2, type=Path)
    parser.add_argument('--native', required=True, type=Path)
    args = parser.parse_args()
    for image in args.images:
        check(image, args.native)


if __name__ == '__main__':
    main()
