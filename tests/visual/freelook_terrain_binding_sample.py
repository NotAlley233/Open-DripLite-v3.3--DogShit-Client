"""Replay the #21 terrain field binding blocks from the original captures."""

import argparse
import sys
from pathlib import Path
from struct import unpack_from

from unicorn.x86_const import (
    UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_R15, UC_X86_REG_RAX,
    UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RDX, UC_X86_REG_RIP,
    UC_X86_REG_RSI, UC_X86_REG_RSP,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.notifications_differential import Sample


class TerrainBindingSample(Sample):
    bridge = Sample.heap
    java = bridge + 0x1000
    jni_env = java + 0x100
    jni_table = java + 0x200
    minecraft_wrapper = java + 0x600
    render_global_wrapper = java + 0x700
    wrappers_table = java + 0x800
    minecraft_class = 0x101
    render_global_class = 0x102

    def __init__(self, image):
        super().__init__(image)
        self.put("Q", self.bridge + 0x18, self.minecraft_wrapper)
        self.put("Q", self.bridge + 0x800, self.java)
        self.put("Q", self.java + 0x18, self.jni_env)
        self.put("Q", self.jni_env, self.jni_table)
        self.put("Q", self.minecraft_wrapper, self.wrappers_table)
        self.put("Q", self.render_global_wrapper, self.wrappers_table + 0x40)

        wrappers = self.wrappers_table
        self.put("Q", wrappers + 0x20, wrappers + 0x100)
        self.put("Q", wrappers + 0x60, wrappers + 0x110)
        self.put("Q", self.jni_table + 0x2F0, wrappers + 0x120)
        self.put("Q", self.jni_table + 0xB8, wrappers + 0x130)
        self.stub(wrappers + 0x100, lambda *_: self.set(UC_X86_REG_RAX, self.minecraft_class))
        self.stub(wrappers + 0x110, lambda *_: self.set(UC_X86_REG_RAX, self.render_global_class))
        self.stub(wrappers + 0x120, self.lookup)
        self.stub(wrappers + 0x130, self.delete)
        self.stub(0x3B26B0, self.convert)
        self.stub(0x3A8AF0, self.load_class)
        self.stub(0xF87F0, self.wrap_class)

    def string(self, address):
        return bytes(self.cpu.mem_read(address, 80)).split(b"\0", 1)[0].decode("ascii")

    def convert(self, *_):
        address = self.reg(UC_X86_REG_RCX)
        self.converted.append(self.string(address))
        self.set(UC_X86_REG_RAX, address)

    def load_class(self, *_):
        self.loaded.append(self.string(self.reg(UC_X86_REG_RDX)))
        self.set(UC_X86_REG_RAX, self.render_global_class)

    def wrap_class(self, *_):
        assert self.reg(UC_X86_REG_R8) == self.render_global_class
        self.put("2Q", self.reg(UC_X86_REG_RCX), self.render_global_wrapper, 0)

    def lookup(self, *_):
        assert self.reg(UC_X86_REG_RCX) == self.jni_env
        owner = self.reg(UC_X86_REG_RDX)
        name = self.string(self.reg(UC_X86_REG_R8))
        descriptor = self.string(self.reg(UC_X86_REG_R9))
        self.lookups.append((owner, name, descriptor))
        self.set(UC_X86_REG_RAX, 0xA00 + len(self.lookups))

    def delete(self, *_):
        self.deleted.append(self.reg(UC_X86_REG_RDX))

    def run(self, selection):
        legacy = selection == 15
        self.converted, self.loaded, self.lookups, self.deleted = [], [], [], []
        self.put("3Q", self.bridge + 0x1C8, 0, 0, 0)
        self.put("Q", self.bridge + 0x250, 0)
        stack = self.stack - 8
        self.put("Q", stack + 0x148, self.bridge + 0x800)
        self.put("I", stack + 0x1E0, selection)
        self.set(UC_X86_REG_RAX, 0x123)  # Previous constructor field lookup succeeded.
        self.set(UC_X86_REG_RSI, self.bridge)
        self.set(UC_X86_REG_RDI, self.bridge + 0x800)
        self.set(UC_X86_REG_R15, 0)
        self.set(UC_X86_REG_RSP, stack)

        begin, end = (0x21ED89, 0x222668) if legacy else (0x21F0BD, 0x21FFE2)
        self.cpu.emu_start(begin, end, count=2500)
        assert self.reg(UC_X86_REG_RIP) == end
        if legacy:
            assert self.lookups == [
                (self.minecraft_class, "field_71438_f", "Lnet/minecraft/client/renderer/RenderGlobal;"),
                (self.render_global_class, "field_175000_K", "D"),
                (self.render_global_class, "field_174994_L", "D"),
            ]
            assert self.loaded == ["net.minecraft.client.renderer.RenderGlobal"]
            assert self.deleted == [self.render_global_class]
            assert self.get("3Q", self.bridge + 0x1C8) == (0xA01, 0xA02, 0xA03)
            assert self.get("Q", self.bridge + 0x250) == (0,)
        else:
            assert self.lookups == [(self.minecraft_class, "f_91067_", "Lnet/minecraft/client/MouseHandler;")]
            assert self.loaded == self.deleted == []
            assert self.get("3Q", self.bridge + 0x1C8) == (0, 0, 0)
            assert self.get("Q", self.bridge + 0x250) == (0xA01,)
        assert self.converted == [value for lookup in self.lookups for value in lookup[1:]]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("images", type=Path, nargs=2)
    args = parser.parse_args()
    for path in args.images:
        image = path.read_bytes()
        selection, = unpack_from("<i", image, 0x49E208)
        assert selection in (15, 54)
        sample = TerrainBindingSample(image)
        for candidate in (15, 54):
            sample.run(candidate)
        print(f"{path}: terrain constructor replay passed for selectors 15 and 54 (capture {selection})")


if __name__ == "__main__":
    main()
