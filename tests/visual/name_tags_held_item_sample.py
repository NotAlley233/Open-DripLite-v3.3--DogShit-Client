"""Compare held-item glyph and color selection with both original images."""

import argparse
import sys
from pathlib import Path
import struct
import subprocess

from unicorn import Uc, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64
from unicorn.x86_const import (
    UC_X86_REG_R13, UC_X86_REG_R15, UC_X86_REG_RAX, UC_X86_REG_RBP,
    UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8, UC_X86_REG_RIP, UC_X86_REG_RSP, UC_X86_REG_XMM0,
)

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tests.visual.hud_font_metrics_differential import Image, bits, load_base


class HeldItemSample:
    stop = 0x600000
    value = stop + 0x100
    bridge = stop + 0x200
    vtable = stop + 0x300
    read_value = stop + 0x400
    underlying_value = stop + 0x500
    stack = stop + 0x3000

    def __init__(self, image):
        self.base = load_base(image)
        self.version, = image.unpack("Q", 0x465210)
        assert self.version == self.base + 0x49e208
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.cpu.mem_map(self.base, len(image.data))
        self.cpu.mem_write(self.base, image.data)
        self.cpu.mem_map(self.stop, 0x4000)
        self.put("2Q", self.value, self.bridge, self.underlying_value)
        self.put("Q", self.bridge, self.vtable)
        for offset in (0x10, 0x30):
            self.put("Q", self.vtable + offset, self.read_value)
        # Both uncached reads receive a pointer to the test integer in RDX.
        self.cpu.mem_write(self.read_value, b"\x8b\x02\xc3")  # mov eax, [rdx]; ret
        accepted = self.base + 0xa47b1
        self.cpu.hook_add(UC_HOOK_CODE, lambda *_: self.cpu.emu_stop(), begin=accepted, end=accepted)

    def put(self, fmt, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + fmt, *values))

    def get(self, fmt, address):
        return struct.unpack("<" + fmt, self.cpu.mem_read(address, struct.calcsize("<" + fmt)))

    def run(self, entry, end, *, sp=None):
        self.cpu.reg_write(UC_X86_REG_RSP, self.stack if sp is None else sp)
        self.cpu.emu_start(self.base + entry, end, count=2048)
        return self.cpu.reg_read(UC_X86_REG_RIP)

    def call(self, rva):
        sp = self.stack - 8
        self.put("Q", sp, self.stop)
        self.cpu.reg_write(UC_X86_REG_RCX, self.value)
        assert self.run(rva, self.stop, sp=sp) == self.stop, hex(rva)
        return self.cpu.reg_read(UC_X86_REG_RAX)

    def set_modern(self, modern):
        self.put("i", self.version, 54 if modern else 15)

    def registry(self, item_id):
        self.put("i", self.value + 0x24, item_id)
        self.put("i", self.underlying_value, item_id)
        self.cpu.mem_write(self.value + 0x55, b"\xff" * 5)
        self.cpu.reg_write(UC_X86_REG_R15, self.value)
        start_wool = self.base + 0xa4f67
        end = self.run(0xa4b4a, start_wool)
        if end == start_wool:
            glyph = 0
        else:
            assert end == self.base + 0xa47b1, hex(end)
            glyph, argb = self.get("B3xI", self.stack + 0x20)
            assert argb == 0xffffffff
        assert self.run(0xa4aea, self.base + 0xa49ab) == self.base + 0xa49ab
        sword, = self.get("I", self.stack + 0x4c)
        wool = self.call(0xa6a00) & 0xff
        return glyph, sword, wool

    def tool_colors(self, speed):
        for start, end, register in (
            (0xa45f4, 0xa4659, UC_X86_REG_RBP),  # Shovel
            (0xa46bc, 0xa4721, UC_X86_REG_RAX),  # Pickaxe
            (0xa4743, 0xa47a8, UC_X86_REG_RAX),  # Hoe
            (0xa481c, 0xa4888, UC_X86_REG_R13),  # Axe
        ):
            self.cpu.reg_write(UC_X86_REG_XMM0, speed)
            assert self.run(start, self.base + end) == self.base + end, hex(start)
            yield self.cpu.reg_read(register) & 0xffffffff

    def metadata(self, value):
        self.put("2i", self.value + 0x44, value, -2)
        self.put("i", self.underlying_value, value)
        return self.call(0xa6af0) & 0xffffffff

    def legacy_efficiency_bridge(self):
        jni_owner, jni, jni_slots, get_float_field = (self.stop + offset for offset in (0x700, 0x800, 0x900, 0xd00))
        self.put("Q", self.vtable + 0xb8, self.base + 0x2dc730)
        self.put("Q", self.bridge + 8, jni_owner)
        self.put("Q", jni_owner + 0x18, jni)
        self.put("Q", jni, jni_slots)
        self.put("Q", jni_slots + 0x330, get_float_field)
        self.cpu.mem_write(get_float_field, b"\xc3")
        self.set_modern(False)
        calls = []

        def read_efficiency(cpu, *_):
            calls.append(tuple(cpu.reg_read(register) for register in (UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R8)))
            cpu.reg_write(UC_X86_REG_XMM0, response)

        hook = self.cpu.hook_add(UC_HOOK_CODE, read_efficiency, begin=get_float_field, end=get_float_field)
        cases = (
            (self.underlying_value, 0x1234, bits(8.0)),
            (self.underlying_value, 0x1234, bits(0.25)),
            (self.underlying_value, 0, bits(8.0)),
            (0, 0x1234, bits(8.0)),
        )
        try:
            for receiver, field, response in cases:
                self.put("Q", self.value + 8, receiver)
                self.put("Q", self.bridge + 0xb0, field)
                self.put("I", self.value + 0x44, 0x7f7fffff)
                calls.clear()
                expected = response if receiver and field else 0
                for _ in range(2):
                    self.call(0xa5560)
                    assert self.cpu.reg_read(UC_X86_REG_XMM0) & 0xffffffff == expected
                    assert self.get("I", self.value + 0x44) == (expected,)
                assert calls == ([(jni, receiver, field)] if receiver and field else [])
        finally:
            self.cpu.hook_del(hook)
            self.put("Q", self.value + 8, self.underlying_value)
        return len(cases)

    def map_color_bridge(self):
        owner, jni, slots, read_color, release = (self.stop + offset
                                                  for offset in (0x700, 0x800, 0x900, 0xd00, 0xd10))
        call_object = self.base + 0xf05b0
        self.put("Q", self.vtable + 0x30, self.base + 0x282bd0)
        self.put("Q", self.bridge + 8, owner)
        self.put("Q", self.bridge + 0x90, 1)
        self.put("Q", owner + 0x18, jni)
        self.put("Q", jni, slots)
        self.put("Q", slots + 0x320, read_color)
        self.put("Q", slots + 0xb8, release)
        calls = []

        def read_object(cpu, *_):
            method = cpu.reg_read(UC_X86_REG_R8)
            calls.append(method)
            cpu.reg_write(UC_X86_REG_RAX, default_state if method == 1 else map_color)

        def read_field(cpu, *_):
            assert cpu.reg_read(UC_X86_REG_RDX) == map_color
            calls.append("color")
            cpu.reg_write(UC_X86_REG_RAX, rgb)

        for target, callback in ((call_object, read_object), (read_color, read_field),
                                 (release, lambda *_: calls.append("release"))):
            self.cpu.mem_write(target, b"\xc3")
            self.cpu.hook_add(UC_HOOK_CODE, callback, begin=target, end=target)

        cases = (
            (0, 7, 3, 4, 0x123456, 0xffffffff),
            (2, 0, 3, 4, 0x123456, 0xffffffff),
            (2, 7, 3, 0, 0x123456, 0xffffffff),
            (2, 7, 3, 4, 0, 0xffffffff),
            (2, 7, 3, 4, 0x123456, 0x123456),
        )
        for modern in (False, True):
            self.set_modern(modern)
            extra = () if modern else ((2, 7, 0, 4, 0x123456, 0xffffffff),)
            for map_method, field, default_state, map_color, rgb, expected in cases + extra:
                calls.clear()
                self.put("2Q", self.bridge + 0xa0, map_method, field)
                self.put("i", self.value + 0x38, -1)
                assert self.call(0xa6b70) & 0xffffffff == expected
                expected_calls = []
                if map_method and field:
                    if not modern:
                        expected_calls.append(1)
                    if modern or default_state:
                        expected_calls.append(2)
                        if map_color:
                            expected_calls.extend(("color", "release"))
                assert calls == expected_calls, (modern, map_method, field, calls)
        return 2 * len(cases) + 1


def tool_speeds():
    for speed in (2.0, 4.0, 6.0, 8.0, 9.0, 12.0):
        for delta in (-1, 0, 1):
            yield bits(speed) + delta
    for speed in (0.0, -0.0, -1.0, 3.25, 5.0, 7.0, 10.0, float("inf"), -float("inf")):
        yield bits(speed)
    yield from (0x00000001, 0x7fc00000, 0x7f800001, 0xffc00000)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("images", nargs=2, type=Path)
    args = parser.parse_args()
    ids = [-(1 << 31), *range(-2, 1501), (1 << 31) - 1]
    speeds = list(tool_speeds())
    metadata = [-(1 << 31), *range(-2, 18), (1 << 31) - 1]
    registry_cases = [f"I {modern} {item_id}" for modern in (0, 1) for item_id in ids]
    cases = registry_cases + [f"T {speed}" for speed in speeds] + [f"W {value}" for value in metadata]
    result = subprocess.run([args.executable.resolve()], input="\n".join(cases) + "\n",
                            capture_output=True, text=True, check=True, timeout=20)
    trace = [tuple(map(int, row.split())) for row in result.stdout.splitlines()]
    assert len(trace) == len(cases)
    registry_trace = trace[:len(registry_cases)]
    tool_trace = trace[len(registry_cases):-len(metadata)]
    metadata_trace = trace[-len(metadata):]
    for path in args.images:
        image = Image(path)
        sample = HeldItemSample(image)
        for index, modern in enumerate((False, True)):
            sample.set_modern(modern)
            for item_id, actual in zip(ids, registry_trace[index * len(ids):(index + 1) * len(ids)], strict=True):
                expected = sample.registry(item_id)
                assert actual == expected, (path, modern, item_id, actual, expected)
        for speed, (actual,) in zip(speeds, tool_trace, strict=True):
            expected = tuple(sample.tool_colors(speed))
            assert (actual,) * 4 == expected, (path, hex(speed), actual, expected)
        sample.set_modern(False)
        for value, actual in zip(metadata, metadata_trace, strict=True):
            argb = sample.metadata(value)
            expected = (0, 0) if argb == 0xffffffff else (1, argb)
            assert actual == expected, (path, value, actual, expected)
        efficiency_cases = sample.legacy_efficiency_bridge()
        map_color_cases = HeldItemSample(image).map_color_bridge()
        print(f"{path}: {2 * len(ids)} registry cases, {4 * len(speeds)} tool color comparisons, "
              f"{len(metadata)} wool metadata cases, {efficiency_cases} legacy efficiency and "
              f"{map_color_cases} map color bridge cases match")


if __name__ == "__main__":
    main()
