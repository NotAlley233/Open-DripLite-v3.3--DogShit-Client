"""Follow the model swing fields from the captured entity vtable to the player SSBO."""

import argparse
import struct
import sys
from pathlib import Path

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R15, UC_X86_REG_RAX,
    UC_X86_REG_RBX, UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_RIP,
    UC_X86_REG_RSI, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.player_esp_boxes_sample import GpuPublicationSample


class SwingSample(GpuPublicationSample):
    bridge = GpuPublicationSample.base + 0x18000
    owner = bridge + 0x800
    jni = owner + 0x100
    methods = jni + 0x100
    living = methods + 0x800
    entry = living + 0x100
    entity = entry + 0x100

    def execute(self, start, end):
        self.cpu.emu_start(start, end, count=10000)
        assert self.reg(UC_X86_REG_RIP) == end

    def string(self, address):
        return bytes(self.cpu.mem_read(address, 32)).split(b"\0", 1)[0]

    def lookup(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.jni
        assert self.reg(UC_X86_REG_RDX) == self.living
        assert self.string(self.reg(UC_X86_REG_R9)) == b"F"
        self.names.append(self.string(self.reg(UC_X86_REG_R8)))
        self.set(UC_X86_REG_RAX, len(self.names))

    def read_float(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.jni
        assert self.reg(UC_X86_REG_RDX) == self.entity
        field = self.reg(UC_X86_REG_R8)
        self.reads.append(field)
        self.float_result(self.values[field])

    def copy_record(self, *_):
        dst, src, size = (self.reg(r) for r in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8))
        assert (dst, src, size) == (self.record + 0x60, self.stack - 8 + 0xf0, 0x9c)
        self.cpu.mem_write(dst, bytes(self.cpu.mem_read(src, size)))

    def check(self, image, version):
        stack = self.stack - 8
        self.set(UC_X86_REG_RSP, stack)
        self.set(UC_X86_REG_RSI, self.bridge)
        self.execute(0xfd8c1, 0xfd8cb)
        table, = self.get("Q", self.bridge)
        assert table == 0x470e30
        # Derive the load base from the captured version pointer, before fixture substitutions.
        base = struct.unpack_from("<Q", image, 0x465210)[0] - 0x49e208
        for slot, expected in ((0x208, 0xf41b0), (0x218, 0xf4210), (0x230, 0xf42a0), (0x238, 0xf42d0)):
            target = self.get("Q", table + slot)[0] - base
            assert target == expected
            self.put("Q", table + slot, target)

        # Keep the original version branch, string decoding, GetFieldID calls and field stores.
        # The external mapping table is absent. Return the pre-mapping names unchanged.
        self.names = []
        self.put("Q", self.bridge + 8, self.owner)
        self.put("Q", self.owner + 0x18, self.jni)
        self.put("Q", self.jni, self.methods)
        self.put("Q", self.bridge + 0x18, self.living)
        self.put("Q", self.living, self.living + 8)
        self.put("Q", self.living + 8 + 0x20, self.exit + 0x100)
        self.put("Q", self.methods + 0x2f0, self.exit + 0x110)
        self.put("Q", self.methods + 0x330, self.exit + 0x120)
        self.stub(self.exit + 0x100, lambda *_: self.set(UC_X86_REG_RAX, self.living))
        self.stub(self.exit + 0x110, self.lookup)
        self.stub(self.exit + 0x120, self.read_float)
        self.stub(0x3b26b0, lambda *_: self.set(UC_X86_REG_RAX, self.reg(UC_X86_REG_RCX)))
        self.stub(0x4643c0, self.copy_record)
        self.put("Q", stack + 0x138, self.bridge + 8)
        self.put("Q", stack + 0x1d8, self.bridge)
        self.put("i", stack + 0x210, version)
        self.execute(0x105775, 0x105789)
        self.execute(0x101a67, 0x101a73)
        self.set(UC_X86_REG_RSI, self.bridge)
        self.execute(0x1057cd, 0x106580 if version < 37 else 0x106025)
        expected = ([(b"field_70732_aI", b"prevSwingProgress"), (b"field_70733_aJ", b"swingProgress")]
                    if version < 37 else [(b"f_20920_", b"oAttackAnim"), (b"f_20921_", b"attackAnim")])
        assert self.names == [name for name, _ in expected], self.names
        assert all(name + b"\0" + alias + b"\0" in image for name, alias in expected)
        assert self.get("2Q", self.bridge + 0x318) == (2, 1)

        self.put("Q", self.entry, self.entity)
        self.put("2Q", self.entity, self.bridge, self.entity)
        self.put("2Q", self.bridge + 0x218, 3, 4)
        for now, previous, yaw, old_yaw in ((0.75, 0.125, -4, -7), (0.75, 0.125, 90, 45), (0.0, 0.875, 90, 45)):
            self.values = {1: previous, 2: now, 3: yaw, 4: old_yaw}
            self.reads = []
            self.set(UC_X86_REG_RSP, stack)
            self.set(UC_X86_REG_R15, self.entry)
            self.execute(0xa9bd4, 0xa9c3e)
            assert self.reads == [2, 1]
            assert self.get("2f", stack + 0x154) == (now, previous)
            self.set(UC_X86_REG_RBX, self.record)
            self.execute(0xaa294, 0xaa2ab)
            assert self.get("2f", self.record + 0xc4) == (now, previous)
            self.consume(1)
            assert self.get("2f", self.allocated + 0x78) == (now, previous)
        print(f"protocol {version}: {self.names}, 3 record and GPU packing cases matched")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    for path in parser.parse_args().images:
        image = path.read_bytes()
        version, = struct.unpack_from("<i", image, 0x49e208)
        SwingSample(image, version).check(image, version)


if __name__ == "__main__":
    main()
